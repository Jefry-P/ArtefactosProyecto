#include "../../SentinelConfig.h"
#include "driver/uart.h"
#include "include/test_display.h"
#include "include/test_diagnostics.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "include/arduino_environment.h"
#include "include/module_runtime.h"
#include "include/network.h"
#include "include/oled_view.h"
#include "include/protocol_v2.h"
#include "include/sentinel.h"
#include "include/tls_memory.h"
#include "include/wire.h"
#include "nvs.h"
#include "runtime_storage.h"
#include "runtime_time.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <memory>
#include <ctime>
#include <sys/time.h>
namespace sentinel {
uint64_t monotonic_ms() { return esp_timer_get_time() / 1000; }
static char device_id[65] = {}, boot_id[65] = {};
// Estado mutable del supervisor. Los callbacks usan requests/module_outputs;
// snapshot y el pool tienen su propia sincronización para los lectores externos.
static Runtime runtime;
static Profile previous_profile = Profile::Idle;
static bool button_transition_pending = false;
static Network network;
// The 32-entry command cache needs about 58 KiB. Keep application data in
// PSRAM so the official BLE controller and task stacks retain internal RAM.
static CommandGate *gate = nullptr;
static std::atomic<uint64_t> dropped_messages{0};
static ModuleSupervisor modules(runtime, network);
static ModuleOutputQueue module_outputs;
static std::atomic<uint32_t> utc_revision{0};
class CoreContext : public ModuleContext {
  Profile mode;
  ModuleLease lease;

public:
  explicit CoreContext(Profile p) : mode(p), lease(modules, p, network) {}
  uint32_t utc_revision() const override { return sentinel::utc_revision.load(); }
  uint64_t now_ms() const override { return monotonic_ms(); }
  ModuleResources &resources() override { return lease; }
  bool emit_event(const char *name, const char *severity, const char *details,
                  bool simulated) override {
    if (!modules.active(mode) || !name || !severity || !details ||
        strlen(name) >= 40 || strlen(severity) >= 12 ||
        strlen(details) > ModuleJsonBytes)
      return false;
    ModuleOutput out;
    out.mode = mode;
    out.simulated = simulated;
    strcpy(out.name, name);
    strcpy(out.severity, severity);
    strcpy(out.json, details);
    return module_outputs.push(out);
  }
  bool publish_metrics(uint32_t interval, const char *values) override {
    if (!modules.active(mode) || !values || strlen(values) > ModuleJsonBytes)
      return false;
    ModuleOutput out;
    out.mode = mode;
    out.metric = true;
    out.interval_ms = interval;
    strcpy(out.json, values);
    return module_outputs.push(out);
  }
};
static CoreContext escudo_context(Profile::Escudo),
    sanitizador_context(Profile::Sanitizador), cebo_context(Profile::Cebo);
static bool registration_open = false;
bool register_module(Mode mode, Module &m) {
  if (!registration_open)
    return false;
  auto &ctx = mode == Profile::Escudo        ? escudo_context
              : mode == Profile::Sanitizador ? sanitizador_context
                                             : cebo_context;
  bool ok = modules.add(mode, m, ctx);
  if (!ok)
    runtime.error = "resource_error";
  return ok;
}
static struct TransitionCommand {
  bool pending = false;
  Result result;
  Channel channel = Channel::Ble;
  uint32_t session = 0;
  uint8_t digest[32] = {};
} transition_command;
static bool has_oled = false, has_button = false;
static std::atomic<uint64_t> message_seq{0};
static OledView oled_view;
static uint64_t passkey_until = 0;
static uint32_t passkey_session = 0, next_passkey_ticket = 0;
static OledPasskey pending_pair;
static const char *screen_action_error = nullptr;
static uint64_t action_error_until = 0;

static void screen_action(const char *error) {
  screen_action_error = error;
  action_error_until = monotonic_ms() + 8000;
}
static void screen_transition(Profile target, const char *error) {
  screen_action(target == Profile::Cebo && error &&
                        !strcmp(error, "invalid_state") &&
                        !network.connectivity_configured()
                    ? "connectivity_required"
                    : error);
}
static void restored_alert(const cJSON &record, uint64_t sequence) {
  oled_view.observe(record, sequence, false);
}
static void confirmed_alert(const cJSON &record, uint64_t sequence) {
  oled_view.observe(record, sequence, true);
}
static bool serial_display_write(const char *line, size_t n) {
#if SENTINEL_SERIAL_TEST_DISPLAY
  // Require initialized UART0 and driver acceptance. UART cannot acknowledge
  // that a person has opened/read the monitor; keep it open before pairing.
  return uart_is_driver_installed(UART_NUM_0) &&
         uart_write_bytes(UART_NUM_0, line, n) == static_cast<int>(n);
#else
  (void)line; (void)n; return false;
#endif
}
static TestDisplay test_display(SENTINEL_SERIAL_TEST_DISPLAY, serial_display_write);

static SemaphoreHandle_t snapshot_lock;
static char snapshot[257] = {};
static NvsStore store;
static Journal journal(store);
struct Request {
  bool command = false;
  uint8_t slot = 0;
  Channel channel = Channel::Ble;
  bool authorized = false, retained = false;
  uint32_t session = 0;
  Signal signal = {Kind::ShortPress};
};
static QueueHandle_t requests, busy_results;
struct BusyResult {
  Result result;
  Channel channel;
  uint32_t session;
  bool cache = false, lookup_only = false;
  uint64_t expiry = 0;
  char operation[32] = {};
  uint8_t digest[32] = {};
  const char *status = "rejected";
};
struct Slot {
  size_t size = 0;
  char bytes[MaxMessage + 1] = {};
};
static Slot slots[QueueSize];
static PendingCommands pending;
static portMUX_TYPE pool_lock = portMUX_INITIALIZER_UNLOCKED;
static Envelope context(char timestamp[33]) {
  Envelope e{device_id, boot_id, ++message_seq, monotonic_ms()};
  if (utc_revision.load()) {
    timeval tv = {};
    gettimeofday(&tv, nullptr);
    tm utc = {};
    gmtime_r(&tv.tv_sec, &utc);
    int year = utc.tm_year + 1900;
    if (year >= 1 && year <= 9999 &&
        strftime(timestamp + 4, 29, "-%m-%dT%H:%M:%SZ", &utc)) {
      timestamp[0] = '0' + year / 1000;
      timestamp[1] = '0' + (year / 100) % 10;
      timestamp[2] = '0' + (year / 10) % 10;
      timestamp[3] = '0' + year % 10;
      e.timestamp = timestamp;
      e.quality = "app_sync";
    }
  }
  e.version = 2;
  return e;
}
static bool send_raw(Channel ch, const char *json, size_t n, uint32_t session,
                     const char *suffix) {
  return ch == Channel::Ble
             ? ble_send(json, n, session)
             : network.publish(suffix, json, n, 1, !strcmp(suffix, "state"));
}
static bool send_payload(Channel ch, const char *type, cJSON *p,
                         uint32_t session = 0) {
  char timestamp[33], json[MaxMessage + 1];
  bool ok = serialize(envelope(context(timestamp), type, p), json);
  if (ok)
    ok = send_raw(ch, json, strlen(json), session,
                  !strcmp(type, "ack")       ? "acks"
                  : !strcmp(type, "event")   ? "events"
                  : !strcmp(type, "metrics") ? "metrics"
                                             : "state");
  return ok;
}
static void update_snapshot() {
  if (!snapshot_lock)
    return;
  xSemaphoreTake(snapshot_lock, portMAX_DELAY);
  snprintf(snapshot, sizeof(snapshot),
           "{\"version\":2,\"device_id\":\"%s\",\"boot_id\":\"%s\","
           "\"revision\":%llu,\"uptime_ms\":%llu,\"max_message_bytes\":2048}",
           device_id, boot_id,
           static_cast<unsigned long long>(runtime.revision),
           static_cast<unsigned long long>(monotonic_ms()));
  xSemaphoreGive(snapshot_lock);
}
bool metadata(char *out, size_t n) {
  if (!snapshot_lock)
    return false;
  xSemaphoreTake(snapshot_lock, portMAX_DELAY);
  size_t size = strlen(snapshot);
  bool ok = size && size < n;
  if (ok)
    memcpy(out, snapshot, size + 1);
  xSemaphoreGive(snapshot_lock);
  return ok;
}
bool post(Signal s) {
  if (!requests)
    return false;
  Request r;
  r.signal = s;
  bool ok = xQueueSend(requests, &r, 0) == pdTRUE;
  if (!ok)
    ++dropped_messages;
  return ok;
}
static void busy(Channel ch, const char *data, size_t n, bool authorized,
                 bool retained, uint32_t session) {
  if (!authorized || retained)
    return;
  Command c;
  if (c.parse_v2(data, n))
    return;
  char json[257];
  if (!metadata(json, sizeof(json)))
    return;
  auto meta = cJSON_Parse(json);
  uint64_t rev = number(meta, "revision");
  cJSON_Delete(meta);
  auto p = cJSON_GetObjectItemCaseSensitive(c.root, "payload");
  uint64_t now = monotonic_ms();
  if (strcmp(str(c.root, "device_id"), device_id) ||
      strcmp(str(c.root, "boot_id"), boot_id) ||
      strcmp(str(p, "target_boot_id"), boot_id) || c.expiry <= now ||
      c.expiry - now > 30000)
    return;
  // This callback can run on NimBLE's host stack. Only the queue copy
  // retains the bounded result; no large reply lives on the callback stack.
  std::unique_ptr<BusyResult> report(new (std::nothrow) BusyResult);
  if (!report)
    return;
  strcpy(report->result.id, c.id);
  report->result.error = "busy";
  report->result.revision = rev;
  report->channel = ch;
  report->session = session;
  report->expiry = c.expiry;
  strcpy(report->operation, c.operation);
  report->cache = digest_command(c, report->digest);
  if (busy_results)
    xQueueSend(busy_results, report.get(), 0);
}
bool submit(Channel ch, const char *json, size_t n, bool auth, bool retained,
            uint32_t session) {
  if (!requests || !n || n > MaxMessage)
    return false;
  Command c;
  const char *validation = c.parse_v2(json, n);
  uint8_t hash[32] = {};
  bool identified = !validation && auth && !retained;
  auto payload = cJSON_GetObjectItemCaseSensitive(c.root, "payload");
  uint64_t now = monotonic_ms();
  if (identified)
    identified = !strcmp(str(c.root, "device_id"), device_id) &&
                 !strcmp(str(c.root, "boot_id"), boot_id) &&
                 !strcmp(str(payload, "target_boot_id"), boot_id) &&
                 c.expiry > now && c.expiry - now <= 30000 &&
                 digest_command(c, hash);
  int slot = -1;
  portENTER_CRITICAL(&pool_lock);
  slot = pending.admit(identified ? c.id : nullptr, hash, ch, session,
                       ble_session());
  portEXIT_CRITICAL(&pool_lock);
  if (slot == -2 || slot == -3) {
    std::unique_ptr<BusyResult> report(new (std::nothrow) BusyResult);
    if (!report) {
      wipe(hash, sizeof(hash));
      ++dropped_messages;
      return false;
    }
    strcpy(report->result.id, c.id);
    report->channel = ch;
    report->session = session;
    report->expiry = c.expiry;
    strcpy(report->operation, c.operation);
    report->lookup_only = slot == -2;
    memcpy(report->digest, hash, 32);
    report->status = slot == -2 ? "accepted" : "rejected";
    report->result.error = slot == -3 ? "id_conflict" : nullptr;
    xQueueSend(busy_results, report.get(), 0);
    wipe(hash, sizeof(hash));
    return true;
  }
  wipe(hash, sizeof(hash));
  if (slot < 0) {
    ++dropped_messages;
    busy(ch, json, n, auth, retained, session);
    return false;
  }
  auto &s = slots[slot];
  memcpy(s.bytes, json, n);
  s.bytes[n] = 0;
  s.size = n;
  Request r;
  r.command = true;
  r.slot = slot;
  r.channel = ch;
  r.authorized = auth;
  r.retained = retained;
  r.session = session;
  if (xQueueSend(requests, &r, 0) == pdTRUE)
    return true;
  wipe(s.bytes, sizeof(s.bytes));
  portENTER_CRITICAL(&pool_lock);
  pending.release(slot);
  portEXIT_CRITICAL(&pool_lock);
  ++dropped_messages;
  busy(ch, json, n, auth, retained, session);
  return false;
}
static cJSON *current_state_payload(bool cebo_button = false) {
  Runtime visible = runtime;
  if (network.configuration_error()) {
    visible.error = "resource_error";
    if (!network.connectivity_configured())
      visible.phase = "error";
  } else if (!visible.error && !strcmp(network.mqtt_state, "error"))
    visible.error = "resource_error";
  return module_state_payload(visible, modules, ble_status(),
                              network.wifi_state, network.mqtt_state, has_oled,
                              has_button, store.ready && !journal.degraded,
                              cebo_button, network.mqtt_discovery_state(),
                              network.cebo_lan_ipv4());
}
static bool state(Channel ch, uint32_t session = 0) {
  return send_payload(ch, "state", current_state_payload(), session);
}
static void publish_state() {
  if (network.connected())
    state(Channel::Mqtt);
}
static void event(const char *name, const char *code = nullptr) {
  if (!store.ready) {
    runtime.error = "resource_error";
    return;
  }
  char timestamp[33], json[MaxMessage + 1];
  uint64_t cursor = journal.highest + 1;
  char details[96];
  snprintf(details, sizeof(details), "{\"previous_profile\":\"%s\"}",
           profile_name(previous_profile));
  if (!serialize(
          envelope(context(timestamp), "event",
                   module_event_payload(
                       cursor, name, runtime.profile, code,
                       !strcmp(name, "system.error")
                           ? "{\"resource\":\"system\"}"
                       : !strcmp(name, "system.profile_changed") ? details
                                                                 : "{}",
                       code ? "error" : "info")),
          json) ||
      !journal.append(json, strlen(json), cursor)) {
    runtime.error = "resource_error";
    return;
  }
  ble_send(json, strlen(json));
  network.publish("events", json, strlen(json), 1, false);
}
static bool page(Channel ch, const Result &r, uint32_t session) {
  if (!r.page)
    return true;
  for (size_t i = 0; i < r.count; ++i) {
    char json[MaxMessage + 1];
    size_t len = sizeof(json);
    if (!journal.read(r.cursors[i], json, &len) ||
        !send_raw(ch, json, len, session, "events"))
      return false;
  }
  return true;
}
static void handle(Request &r) {
  auto &slot = slots[r.slot];
  Command c;
  const char *error = c.parse_v2(slot.bytes, slot.size);
  Result result;
  result.revision = runtime.revision;
  if (!*c.id) { // Sin ID de correlación solo publicamos un diagnóstico saneado.
    ESP_LOGW("sentinel", "invalid_message: uncorrelated input");
    return;
  }
  strcpy(result.id, c.id);
  if (error) {
    result.error = error;
    send_payload(r.channel, "ack", module_ack_payload(result, "rejected"),
                 r.session);
    return;
  }
  if (r.channel == Channel::Ble && r.session != ble_session())
    return;
  uint8_t hash[32] = {};
  if (!digest_command(c, hash)) {
    result.error = "resource_error";
    send_payload(r.channel, "ack", module_ack_payload(result, "rejected"),
                 r.session);
    return;
  }
  const Result *cached = nullptr;
  const char *channel_error =
      v2::admission(c, r.channel, runtime.profile, true, false);
  error = gate->check(c, device_id, boot_id, runtime.revision, monotonic_ms(),
                     r.authorized, r.retained, hash, &cached, channel_error);
  if (!error &&
      (!strcmp(c.operation, "configure_connectivity") ||
       !strcmp(c.operation, "set_time")) &&
      r.channel != Channel::Ble)
    error = "unauthorized";
  if (error) {
    result.error = error;
    if (!strcmp(error, "revision_conflict"))
      gate->remember(c, hash, result);
    send_payload(r.channel, "ack", module_ack_payload(result, "rejected"),
                 r.session);
    return;
  }
  if (transition_command.pending &&
      !strcmp(c.id, transition_command.result.id)) {
    result.error =
        memcmp(hash, transition_command.digest, 32) ? "id_conflict" : nullptr;
    send_payload(
        r.channel, "ack",
        module_ack_payload(result, result.error ? "rejected" : "accepted"),
        r.session);
    wipe(hash, sizeof(hash));
    return;
  }
  if (cached) {
    if (cached->page && !page(r.channel, *cached, r.session))
      return;
    if (!strcmp(c.operation, "get_state"))
      state(r.channel, r.session);
    send_payload(
        r.channel, "ack",
        module_ack_payload(*cached, cached->error ? "rejected" : "applied"),
        r.session);
    return;
  }
  error = modules.transitioning() ? "busy" : nullptr;
  if (error) {
    result.error = error;
    gate->remember(c, hash, result);
    send_payload(r.channel, "ack", module_ack_payload(result, "rejected"),
                 r.session);
    return;
  }
  send_payload(r.channel, "ack", module_ack_payload(result, "accepted"),
               r.session);
  if (!strcmp(c.operation, "set_mode")) {
    const char *mode = str(c.args, "mode");
    Profile target;
    if (!strcmp(mode, "sanitizador"))
      target = Profile::Sanitizador;
    else
      error = requested_profile(mode, &target);
    if (!error) {
      previous_profile = runtime.profile;
      error = modules.transition(target, monotonic_ms());
      screen_transition(target, error);
      if (!error && modules.transitioning()) {
        transition_command.pending = true;
        transition_command.result = result;
        transition_command.channel = r.channel;
        transition_command.session = r.session;
        memcpy(transition_command.digest, hash, 32);
        wipe(hash, sizeof(hash));
        return;
      }
      if (!error) {
        strcpy(runtime.last_command, c.id);
        event("system.profile_changed");
      } else
        event("system.error", error);
    }
  } else if (!strcmp(c.operation, "configure_connectivity")) {
    error = network.configure(c.args);
    screen_action(error && !strcmp(error, "invalid_message")
                      ? "configuration_rejected"
                      : error);
    if (!error) {
      ++runtime.revision;
      strcpy(runtime.last_command, c.id);
    }
  } else if (!strcmp(c.operation, "cebo.retry_mqtt")) {
    error = strcmp(runtime.phase, "ready") ? "invalid_state"
                                            : network.retry_mqtt();
    screen_action(error ? "mqtt_retry_rejected" : nullptr);
    if (!error) {
      ++runtime.revision;
      strcpy(runtime.last_command, c.id);
    }
  } else if (!strcmp(c.operation, "set_time")) {
    timeval tv = command_timeval(str(c.args, "timestamp"));
    if (settimeofday(&tv, nullptr))
      error = "resource_error";
    else {
      ++utc_revision;
      ++runtime.revision;
      strcpy(runtime.last_command, c.id);
    }
  } else if (!strcmp(c.operation, "get_state")) {
    state(r.channel, r.session);
    result.state = true;
  } else if (!strcmp(c.operation, "read_events")) {
    uint64_t cursors[8];
    size_t n = 0;
    result = journal.page(number(c.args, "after_cursor"),
                          number(c.args, "limit"), cursors, &n);
    strcpy(result.id, c.id);
    if (!store.ready)
      error = "resource_error";
    for (size_t i = 0; !error && i < n; ++i) {
      char json[MaxMessage + 1];
      size_t len = sizeof(json);
      if (!journal.read(cursors[i], json, &len))
        error = "resource_error";
      else if (!send_raw(r.channel, json, len, r.session, "events"))
        error = "busy";
    }
  } else {
    ModuleReply reply;
    error = modules.dispatch(c, reply);
    if (!error) {
      if (reply.job)
        snprintf(result.body, sizeof(result.body),
                 "{\"kind\":\"job\",\"job_id\":\"%s\"}", c.id);
      else
        snprintf(result.body, sizeof(result.body), "%s", reply.result);
      if (strcmp(c.operation, "escudo.networks") &&
          strcmp(c.operation, "sanitizador.clients") &&
          strcmp(c.operation, "sanitizador.rules.list") &&
          strcmp(c.operation, "sanitizador.audit_result") &&
          strcmp(c.operation, "cebo.stats"))
        ++runtime.revision;
      strcpy(runtime.last_command, c.id);
    }
  }
  result.error = error;
  result.revision = runtime.revision;
  gate->remember(c, hash, result);
  wipe(hash, sizeof(hash));
  update_snapshot();
  send_payload(r.channel, "ack",
               module_ack_payload(result, error ? "rejected" : "applied"),
               r.session);
  if (!strcmp(c.operation, "configure_connectivity"))
    state(r.channel, r.session);
  publish_state();
}
static bool identity() {
  if (sentinel_arduino_nvs_status() != ESP_OK)
    return false; // Nunca borrar identidad/vínculos como recuperación automática.
  nvs_handle_t nvs;
  if (nvs_open("identity", NVS_READWRITE, &nvs) != ESP_OK)
    return false;
  size_t n = sizeof(device_id);
  esp_err_t err = nvs_get_str(nvs, "device_id", device_id, &n);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(device_id, sizeof(device_id), "node-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    err = nvs_set_str(nvs, "device_id", device_id);
    if (err == ESP_OK)
      err = nvs_commit(nvs);
  }
  nvs_close(nvs);
  return err == ESP_OK && id_valid(device_id);
}
// Los callbacks solo depositan solicitudes/salidas acotadas. El supervisor
// conserva la propiedad del gate, las transiciones, el journal y sus
// respuestas.
static bool process_busy_result() {
  BusyResult rejected;
  if (xQueueReceive(busy_results, &rejected, 0) == pdTRUE) {
    rejected.result.revision = runtime.revision;
    const Result *known = nullptr;
    if (rejected.channel == Channel::Ble && rejected.session != ble_session())
      return false;
    if (rejected.expiry <= monotonic_ms()) {
      rejected.result.error = "expired";
      rejected.status = "rejected";
      rejected.cache = rejected.lookup_only = false;
    }
    if (rejected.expiry > monotonic_ms()) {
      Command c;
      strcpy(c.operation, rejected.operation);
      if (auto denied = v2::admission(c, rejected.channel, runtime.profile,
                                      true, false)) {
        rejected.result.error = denied;
        rejected.status = "rejected";
        rejected.cache = rejected.lookup_only = false;
      }
    }
    if ((rejected.cache || rejected.lookup_only) &&
        transition_command.pending &&
        !strcmp(rejected.result.id, transition_command.result.id)) {
      rejected.result.error =
          memcmp(rejected.digest, transition_command.digest, 32) ? "id_conflict"
                                                                 : nullptr;
      rejected.status = rejected.result.error ? "rejected" : "accepted";
      rejected.cache = rejected.lookup_only = false;
    }
    if (rejected.cache || rejected.lookup_only) {
      const char *conflict =
          gate->lookup(rejected.result.id, rejected.digest, &known);
      if (conflict)
        rejected.result.error = conflict;
      else if (!known && rejected.cache)
        gate->remember_id(rejected.result.id, rejected.digest, rejected.result);
    }
    if (known) {
      bool sent =
          !known->page || page(rejected.channel, *known, rejected.session);
      if (known->state)
        state(rejected.channel, rejected.session);
      if (sent)
        send_payload(
            rejected.channel, "ack",
            module_ack_payload(*known, known->error ? "rejected" : "applied"),
            rejected.session);
    } else
      send_payload(rejected.channel, "ack",
                   module_ack_payload(rejected.result, rejected.status),
                   rejected.session);
  }
  return true;
}
static void finish_passkey(bool displayed) {
  ble_passkey(pending_pair.connection, pending_pair.session,
              pending_pair.value, displayed);
  passkey_until = displayed ? ble_deadline() : 0;
  passkey_session = displayed ? pending_pair.session : 0;
  wipe(&pending_pair, sizeof(pending_pair));
}
static void handle_signal(const Signal &signal) {
  switch (signal.kind) {
  case Kind::ShortPress: {
    if (modules.transitioning())
      break;
    auto target = modules.next();
    previous_profile = runtime.profile;
    const char *e = modules.transition(target, monotonic_ms());
    screen_transition(target, e);
    button_transition_pending = modules.transitioning();
    if (!button_transition_pending)
      event(e ? "system.error" : "system.profile_changed", e);
    update_snapshot();
    if (target == Profile::Cebo && signal.value != 0 &&
        signal.value == ble_session()) {
      send_payload(Channel::Ble, "state", current_state_payload(true), signal.value);
    }
    state(Channel::Ble);
    publish_state();
    break;
  }
  case Kind::PairWindow:
    if (oled_available() || test_display.active()) {
      if (pending_pair.ticket)
        finish_passkey(false);
      ble_window(monotonic_ms() + 120000);
      passkey_until = 0;
      if (test_display.active())
        test_display.status("BLE PAIR WINDOW", "OPEN FOR 120S", "CONNECT FROM ANDROID", "CODE ON CONNECT");
    }
    break;
  case Kind::Passkey: {
    const auto now = monotonic_ms();
    if (signal.session != ble_session())
      break;
    if (pending_pair.ticket || now >= ble_deadline() || signal.value > 999999) {
      ble_passkey(signal.connection, signal.session, signal.value, false);
      break;
    }
    if (++next_passkey_ticket == 0)
      ++next_passkey_ticket;
    pending_pair = {std::min(now + OledPasskey::RenderTimeoutMs, ble_deadline()),
                    next_passkey_ticket, signal.value, signal.session,
                    signal.connection};
    if (oled_available())
      oled_submit_passkey(pending_pair.ticket, pending_pair.value,
                          pending_pair.session, pending_pair.deadline);
    break;
  }
  case Kind::PairComplete:
    if (signal.session == passkey_session)
      passkey_until = 0;
    break;
  case Kind::BleDown:
  case Kind::BleUp:
    break;
  case Kind::WifiUp:
    network.wifi_up();
    break;
  case Kind::WifiDown:
    network.wifi_down();
    break;
  case Kind::WifiLostIp:
    network.wifi_lost_ip();
    break;
  }
}
static void process_request() {
  Request r;
  if (xQueueReceive(requests, &r, pdMS_TO_TICKS(20)) == pdTRUE) {
    if (r.command) {
      handle(r);
      auto &s = slots[r.slot];
      wipe(s.bytes, sizeof(s.bytes));
      s.size = 0;
      portENTER_CRITICAL(&pool_lock);
      pending.release(r.slot);
      portEXIT_CRITICAL(&pool_lock);
    } else {
      handle_signal(r.signal);
      if (r.signal.kind == Kind::Passkey)
        wipe(&r.signal.value, sizeof(r.signal.value));
    }
  }
}
// Una transición aceptada solo se confirma como aplicada tras observar la
// parada y el arranque reales. Botón y órdenes conservan sus confirmaciones
// separadas.
static void complete_transitions(uint64_t now) {
  modules.tick(now);
  if (button_transition_pending && !modules.transitioning()) {
    button_transition_pending = false;
    event(runtime.error ? "system.error" : "system.profile_changed",
          runtime.error);
    state(Channel::Ble);
    publish_state();
  }
  if (transition_command.pending && !modules.transitioning()) {
    auto &t = transition_command;
    t.result.error = runtime.error;
    t.result.revision = runtime.revision;
    if (!runtime.error)
      strcpy(runtime.last_command, t.result.id);
    event(runtime.error ? "system.error" : "system.profile_changed",
          runtime.error);
    gate->remember_id(t.result.id, t.digest, t.result);
    send_payload(
        t.channel, "ack",
        module_ack_payload(t.result, t.result.error ? "rejected" : "applied"),
        t.session);
    wipe(t.digest, sizeof(t.digest));
    t.pending = false;
    state(Channel::Ble);
    publish_state();
  }
}
static void deliver_module_output() {
  ModuleOutput output;
  if (module_outputs.pop(output)) {
    char timestamp[33], json[MaxMessage + 1];
    if (output.metric) {
      auto payload = cJSON_CreateObject();
      cJSON_AddStringToObject(payload, "scope", profile_name(output.mode));
      cJSON_AddNumberToObject(payload, "interval_ms", output.interval_ms);
      cJSON_AddItemToObject(payload, "values",
                            v2::parse(output.json, strlen(output.json)));
      if (serialize(envelope(context(timestamp), "metrics", payload), json)) {
        ble_send(json, strlen(json));
        network.publish("metrics", json, strlen(json), 0, false);
      } else
        runtime.error = "invalid_message";
    } else if (auto error = persist_module_event(journal, output,
                                                 context(timestamp), json,
                                                 confirmed_alert))
      runtime.error = error;
    else {
      ble_send(json, strlen(json));
      network.publish("events", json, strlen(json), 1, false);
    }
  }
}
// La retransmisión lee el JSON persistido: no crea identidad ni evento nuevos.
// Se mantiene el límite de un registro por vuelta para atender también control.
static bool synchronize_network(uint64_t now, bool &was_online,
                                uint64_t &replay, uint64_t &last_state) {
  bool online = network.connected();
  if (online && !was_online) {
    replay = journal.first();
    publish_state();
    last_state = now;
  }
  was_online = online;
  if (online && now - last_state >= 5000) {
    publish_state();
    last_state = now;
  }
  if (online && replay && replay <= journal.highest) {
    char json[MaxMessage + 1];
    size_t n = sizeof(json);
    if (journal.read(replay, json, &n)) {
      if (network.publish("events", json, n, 1, false))
        ++replay;
    } else
      ++replay;
  }
  return online;
}
static void publish_system_metrics(uint64_t now, bool online,
                                   uint64_t &last_metrics) {
  if ((online || !strcmp(ble_status(), "connected")) &&
      now - last_metrics >= 5000) {
    auto p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "scope", "system");
    cJSON_AddNumberToObject(p, "interval_ms", 5000);
    auto values = cJSON_AddObjectToObject(p, "values");
    cJSON_AddNumberToObject(values, "free_heap_bytes",
                            esp_get_free_heap_size());
    cJSON_AddNumberToObject(values, "min_free_heap_bytes",
                            esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(values, "journal_count", journal.count());
    cJSON_AddNumberToObject(values, "queue_count",
                            uxQueueMessagesWaiting(requests));
    cJSON_AddNumberToObject(values, "dropped_messages",
                            dropped_messages.load() + network.dropped());
    cJSON_AddNumberToObject(values, "dropped_events", module_outputs.dropped());
    char timestamp[33], json[MaxMessage + 1];
    if (serialize(envelope(context(timestamp), "metrics", p), json)) {
      ble_send(json, strlen(json));
      network.publish("metrics", json, strlen(json), 0, false);
    }
    last_metrics = now;
  }
}
static void poll_passkey(uint64_t now) {
  if (!pending_pair.ticket)
    return;
  const bool window_open = now < ble_deadline();
  switch (pending_pair.decision(now, ble_session(), window_open,
                                oled_available(),
                                oled_passkey_shown(pending_pair.ticket))) {
  case OledPasskey::Decision::Wait:
    return;
  case OledPasskey::Decision::Discard:
    wipe(&pending_pair, sizeof(pending_pair));
    return;
  case OledPasskey::Decision::ConfirmOled:
    finish_passkey(true);
    return;
  case OledPasskey::Decision::TrySerial: {
    const bool displayed = test_display.passkey(pending_pair.value, window_open);
    finish_passkey(displayed);
    if (!displayed)
      ble_window(0);
    return;
  }
  }
}
static void refresh_screen(uint64_t now) {
  static uint64_t last_screen = 0;
  static OledFrame last_frame;
  static bool frame_set = false;
  if (has_oled && !oled_available()) {
    has_oled = false;
    ESP_LOGE("sentinel", "resource_error: OLED write failed");
    if (!test_display.active()) {
      ble_window(0);
      runtime.error = "resource_error";
    }
  }
  poll_passkey(now);
  if (passkey_until && (now >= passkey_until || now >= ble_deadline() ||
                        passkey_session != ble_session()))
    passkey_until = 0;
  const bool pairing_code = pending_pair.ticket || passkey_until;
  if (pairing_code) {
    // El siguiente cuadro normal debe reemplazar el código aunque su
    // contenido coincida con el cuadro previo al emparejamiento.
    frame_set = false;
    last_screen = 0;
    oled_view.show_alert(now, true);
    return;
  }
  if ((!has_oled && !test_display.active()) ||
      (last_screen && now - last_screen < 500))
    return;
  last_screen = now;
  ModuleSnapshot snapshot;
  cJSON *module = nullptr;
  if (auto m = modules.get(runtime.profile)) {
    m->snapshot(snapshot);
    module = v2::parse(snapshot.state,
                       strnlen(snapshot.state, sizeof(snapshot.state)));
    const char *kind = str(module, "kind");
    if (!kind || strcmp(kind, profile_name(runtime.profile))) {
      cJSON_Delete(module);
      module = nullptr;
    }
  }
  OledStatus status{runtime};
  status.module = module;
  status.ble = ble_status();
  status.wifi = network.wifi_state;
  status.mqtt = network.mqtt_state;
  status.discovery = network.mqtt_discovery_state();
  status.action_error = now < action_error_until ? screen_action_error : nullptr;
  status.cebo_lan_ipv4 = network.cebo_lan_ipv4();
  status.cebo_available = modules.available(Profile::Cebo);
  status.configured = network.connectivity_configured();
  status.configuration_error = network.configuration_error();
  status.journal_degraded = journal.degraded;
  status.pair_window = now < ble_deadline();
  oled_view.show_alert(now, false);
  const auto frame = oled_view.frame(status, now);
  cJSON_Delete(module);
  if (frame_set && !memcmp(&last_frame, &frame, sizeof(frame)))
    return;
  last_frame = frame;
  frame_set = true;
  if (has_oled)
    oled_submit(frame);
  const auto &line = frame.lines;
  const auto serial_ok = test_display.status(line[0], line[1], line[2], line[3]);
  if (!has_oled && !serial_ok) {
    ble_window(0);
    runtime.error = "resource_error";
    frame_set = false;
  }
}
static void supervisor(void *) {
  Button button;
  uint64_t last_state = 0, last_metrics = 0, replay = 0;
  bool was_online = false;
  const char *last_wifi = nullptr, *last_mqtt = nullptr, *last_discovery = nullptr;
  uint32_t last_ble_session = 0, last_cebo_lan_ipv4 = 0;
  for (;;) {
    if (!process_busy_result())
      continue;
    process_request();
    uint64_t now = monotonic_ms();
    if (has_button) {
      int action = button.update(button_down(), now);
      // Keep the attempt tied to the BLE session present at the physical press.
      const auto session = action == 1 && !strcmp(ble_status(), "connected")
                               ? ble_session()
                               : 0;
      if (action &&
          !post({action == 2 ? Kind::PairWindow : Kind::ShortPress, session}))
        runtime.error = "busy";
    }
    complete_transitions(now);
    deliver_module_output();
    network.tick(now, utc_revision.load() != 0);
    update_snapshot();
    const auto session = ble_session();
    const auto discovery = network.mqtt_discovery_state();
    const auto cebo_lan_ipv4 = network.cebo_lan_ipv4();
    if (ble_output_ready() &&
        (!last_discovery || session != last_ble_session ||
         cebo_lan_ipv4 != last_cebo_lan_ipv4 ||
         strcmp(network.wifi_state, last_wifi) ||
         strcmp(network.mqtt_state, last_mqtt) ||
         strcmp(discovery, last_discovery)) &&
        state(Channel::Ble, session)) {
      last_ble_session = session;
      last_cebo_lan_ipv4 = cebo_lan_ipv4;
      last_wifi = network.wifi_state;
      last_mqtt = network.mqtt_state;
      last_discovery = discovery;
    }
    bool online = synchronize_network(now, was_online, replay, last_state);
    publish_system_metrics(now, online, last_metrics);
    refresh_screen(monotonic_ms());
#if SENTINEL_SERIAL_TEST_DISPLAY
    static uint64_t last_diagnostics = 0;
    if (now - last_diagnostics >= 5000) {
      char line[96];
      int n = snprintf(line, sizeof(line), "[P1 CAPTURE] detector_input_total=%lu\n",
                       static_cast<unsigned long>(detector_inputs()));
      if (n > 0 && size_t(n) < sizeof(line)) serial_display_write(line, size_t(n));
      last_diagnostics = now;
    }
#endif
  }
}
static void report_memory(const char *stage) {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  printf("Sentinel memory stage=%s internal_free=%u internal_largest=%u psram_free=%u\n",
         stage, static_cast<unsigned>(heap_caps_get_free_size(caps)),
         static_cast<unsigned>(heap_caps_get_largest_free_block(caps)),
         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}
void start() {
  static std::atomic<bool> started{false};
  if (started.exchange(true))
    return;
  void *cache = heap_caps_malloc(sizeof(CommandGate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!cache) {
    ESP_LOGE("sentinel", "resource_error: command cache PSRAM allocation");
    return;
  }
  gate = new (cache) CommandGate();
  requests = xQueueCreate(QueueSize, sizeof(Request));
  busy_results = xQueueCreate(QueueSize, sizeof(BusyResult));
  snapshot_lock = xSemaphoreCreateMutex();
  if (!requests || !busy_results || !snapshot_lock) {
    ESP_LOGE("sentinel", "resource_error: queue allocation");
    return;
  }
  uint32_t random[4];
  esp_fill_random(random, sizeof(random));
  snprintf(boot_id, sizeof(boot_id), "boot-%08lx%08lx%08lx%08lx",
           static_cast<unsigned long>(random[0]),
           static_cast<unsigned long>(random[1]),
           static_cast<unsigned long>(random[2]),
           static_cast<unsigned long>(random[3]));
  bool identity_ok = identity();
  if (!identity_ok) {
    runtime.healthy = false;
    runtime.phase = "error";
    runtime.error = "resource_error";
    ESP_LOGE("sentinel", "resource_error: identity NVS; no erase performed");
    return;
  }
  uint32_t flash = 0;
  esp_err_t flash_status = esp_flash_get_size(nullptr, &flash);
  size_t psram = esp_psram_get_size();
  if (flash_status != ESP_OK || flash != 16 * 1024 * 1024 ||
      psram != 8 * 1024 * 1024) {
    runtime.healthy = false;
    runtime.phase = "error";
    runtime.error = "resource_error";
  }
  printf("Sentinel %s device=%s boot=%s flash=%lu psram=%u profile=idle "
         "revision=0\n",
         SENTINEL_VERSION, device_id, boot_id,
         static_cast<unsigned long>(flash), static_cast<unsigned>(psram));
  has_oled = oled_init();
  has_button = button_init();
  if (!has_oled) {
    if (test_display.active())
      test_display.status("OLED ABSENT", "SERIAL TEST DISPLAY", "115200 baud", "PHYSICAL BUTTON REQUIRED");
    else {
      runtime.error = "resource_error";
      ESP_LOGE("sentinel", "resource_error: OLED unavailable; new pairing disabled");
    }
  }
  if (!store.init()) {
    journal.degraded = true;
    runtime.error = "resource_error";
  } else
    journal.recover(restored_alert);
  report_memory("before_network");
  if (!network.init(device_id)) {
    runtime.healthy = false;
    runtime.phase = "error";
    runtime.error = "resource_error";
  }
  if (network.configuration_error())
    ESP_LOGE("sentinel", "resource_error: connectivity NVS; no erase performed");
  registration_open = true;
  register_optional_modules();
  registration_open = false;
  update_snapshot();
  report_memory("before_ble");
  if (!ble_init()) {
    runtime.healthy = false;
    runtime.phase = "error";
    runtime.error = "resource_error";
    ESP_LOGE("sentinel", "resource_error: BLE initialization failed");
  }
  report_memory("after_ble");
  // TLS (auditoría/DoH del Sanitizador) reserva en PSRAM desde aquí; el
  // arranque de BLE ya ocurrió con el asignador original.
  if (!configure_tls_memory())
    ESP_LOGE("sentinel", "resource_error: TLS allocator unchanged");
  event("system.booted");
  if (xTaskCreate(supervisor, "supervisor", 24576, nullptr, 5, nullptr) != pdPASS) {
    runtime.healthy = false;
    runtime.phase = "error";
    runtime.error = "resource_error";
    update_snapshot();
    ESP_LOGE("sentinel", "resource_error: supervisor task allocation; button unavailable");
  }
  report_memory("after_supervisor");
}
} // namespace sentinel
