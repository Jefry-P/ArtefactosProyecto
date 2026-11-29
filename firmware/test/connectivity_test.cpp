#include "../SentinelNode/src/sentinel/include/network.h"
#include "../SentinelNode/src/sentinel/include/module_runtime.h"
#include "../SentinelNode/src/sentinel/include/mqtt_diagnostics.h"
#include "../SentinelNode/src/sentinel/include/oled_view.h"
#include "../SentinelNode/src/sentinel/include/sentinel.h"
#include "../SentinelNode/src/sentinel/include/wire.h"
#include "http_parser.h"
#include "mdns.h"
#include "nvs.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <new>
#include <string>
#include <vector>

struct mdns_search_once_s {};

namespace {
std::vector<unsigned char> committed, pending;
bool namespace_exists = false, fail_open = false, fail_read = false,
     fail_write = false, fail_commit = false, short_read = false;
unsigned writes = 0, commits = 0, starts = 0, connects = 0, stops = 0,
         mqtt_starts = 0;
wifi_mode_t mode = WIFI_MODE_NULL;
wifi_config_t applied;
bool mqtt_stopped = true, mqtt_connected = false, mqtt_stop_deferred = false;
bool reject_mqtt_uri = false, fail_radio_init = false;
std::string mqtt_uart, mqtt_host;
uint16_t mqtt_port = 0;
esp_netif_t netif, ap_netif;
uint32_t wifi_address = 1;
mdns_search_once_t mdns_query;
bool query_pending = false, results_ready = false, fail_query = false;
mdns_result_t *query_results = nullptr;
uint8_t result_count = 0;
unsigned queries = 0, query_deletes = 0, result_frees = 0;

struct Announcement {
  uint8_t length = 1;
  mdns_txt_item_t tag = {"sentinel", "1"};
  mdns_ip_addr_t address = {};
  mdns_result_t result;

  explicit Announcement(const char *instance, uint8_t last_octet) {
    const uint8_t ipv4[] = {192, 0, 2, last_octet};
    memcpy(&address.addr.u_addr.ip4.addr, ipv4, sizeof(ipv4));
    result.esp_netif = &netif;
    result.ttl = 15;
    result.instance_name = instance;
    result.hostname = "fixture-broker";
    result.port = 2883;
    result.txt = &tag;
    result.txt_value_len = &length;
    result.txt_count = 1;
    result.addr = &address;
  }
};
void finish_query(mdns_result_t *results = nullptr, uint8_t count = 0) {
  assert(query_pending && !results_ready);
  query_results = results;
  result_count = count;
  results_ready = true;
}
void reset_io() { fail_open = fail_read = fail_write = fail_commit = short_read = false; }
std::string read(const char *path) {
  std::ifstream stream(path); assert(stream);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
cJSON *args(const char *ssid = "own-lab") {
  auto j = cJSON_CreateObject();
  for (auto pair : {std::pair{"ssid", ssid}, {"wifi_password", "fixture-wifi"},
       {"mqtt_uri", "mqtt://broker.example:1883"}})
    cJSON_AddStringToObject(j, pair.first, pair.second);
  return j;
}
void replace(cJSON *j, const char *key, const std::string &value) {
  if (cJSON_GetObjectItemCaseSensitive(j,key))
    assert(cJSON_ReplaceItemInObjectCaseSensitive(j, key, cJSON_CreateString(value.c_str())));
  else cJSON_AddStringToObject(j,key,value.c_str());
}
void expect_error(const char *error, const char *expected) {
  assert(error && !strcmp(error, expected));
}
// Lifecycle fixtures only; no Cebo/Sanitizador services are implemented here.
struct Context : sentinel::ModuleContext {
  sentinel::Network &network;
  explicit Context(sentinel::Network &n) : network(n) {}
  uint64_t now_ms() const override { return 100; }
  sentinel::ModuleResources &resources() override { return network; }
  bool emit_event(const char *, const char *, const char *, bool) override { return true; }
  bool publish_metrics(uint32_t, const char *) override { return true; }
};
struct LifecycleFixture : sentinel::Module {
  std::string snapshot_json;
  unsigned starts = 0, stops = 0;
  explicit LifecycleFixture(const char *fixture) {
    auto document = cJSON_Parse(read(fixture).c_str()); assert(document);
    auto module = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(document, "payload"), "module");
    auto json = cJSON_PrintUnformatted(module); assert(json);
    snapshot_json = json; cJSON_free(json); cJSON_Delete(document);
  }
  bool init(sentinel::ModuleContext &) override { return true; }
  bool start() override { ++starts; return true; }
  void request_stop() override { ++stops; }
  bool stopped() const override { return true; }
  void handle(const sentinel::ModuleCommand &, sentinel::ModuleReply &) override {}
  void tick(uint64_t) override {}
  void snapshot(sentinel::ModuleSnapshot &out) const override { strcpy(out.state, snapshot_json.c_str()); }
};
void expect_provisioned(const sentinel::Runtime &state,
                        const sentinel::ModuleSupervisor &supervisor,
                        const sentinel::Network &network, bool expected) {
  auto payload = sentinel::module_state_payload(
      state, supervisor, "connected", network.wifi_state, network.mqtt_state,
      false, true, true, false, network.mqtt_discovery_state());
  auto field = cJSON_GetObjectItemCaseSensitive(payload, "connectivity_configured");
  assert(cJSON_IsBool(field) && cJSON_IsTrue(field) == expected);
  assert(!strcmp(sentinel::str(payload, "mqtt_discovery"), network.mqtt_discovery_state()));
  auto message = sentinel::envelope({"fixture-node", "fixture-boot", 1, 100,
                                     nullptr, "unknown", 2}, "state", payload);
  auto serialized = cJSON_PrintUnformatted(payload);
  assert(serialized && !strstr(serialized, "fixture-wifi") &&
         !strstr(serialized, "broker.example") && !strstr(serialized, "own-lab"));
  cJSON_free(serialized);
  char wire[sentinel::MaxMessage + 1];
  assert(sentinel::serialize(message, wire));
}
uint32_t ipv4_wire_order(uint8_t first, uint8_t second, uint8_t third,
                         uint8_t fourth) {
  const uint8_t bytes[] = {first, second, third, fourth};
  uint32_t address;
  memcpy(&address, bytes, sizeof(address));
  return address;
}
void expect_lan_ipv4(const sentinel::Runtime &state,
                     const sentinel::ModuleSupervisor &supervisor,
                     const sentinel::Network &network, const char *expected,
                     const char *expected_screen = nullptr) {
  auto payload = sentinel::module_state_payload(
      state, supervisor, "connected", network.wifi_state, network.mqtt_state,
      false, true, true, false, network.mqtt_discovery_state(),
      network.cebo_lan_ipv4());
  const auto module = cJSON_GetObjectItemCaseSensitive(payload, "module");
  const auto address = cJSON_GetObjectItemCaseSensitive(module, "lan_ipv4");
  if (expected)
    assert(cJSON_IsString(address) && !strcmp(address->valuestring, expected));
  else if (state.profile == sentinel::Profile::Cebo)
    assert(cJSON_IsNull(address));
  else
    assert(!address && !network.cebo_lan_ipv4());
  if (expected_screen) {
    sentinel::OledStatus status{state};
    status.module = module;
    status.wifi = network.wifi_state;
    status.mqtt = network.mqtt_state;
    status.discovery = network.mqtt_discovery_state();
    status.configured = network.connectivity_configured();
    status.cebo_lan_ipv4 = network.cebo_lan_ipv4();
    const auto frame = sentinel::OledView{}.frame(status, 0);
    assert(!strcmp(frame.lines[3], expected_screen));
  }
  const auto message = sentinel::envelope(
      {"fixture-node", "fixture-boot", 1, 100, nullptr, "unknown", 2}, "state",
      payload);
  char wire[sentinel::MaxMessage + 1];
  assert(sentinel::serialize(message, wire));
}
}

esp_err_t mdns_init() { return ESP_OK; }
mdns_search_once_t *mdns_query_async_new(const char *name, const char *service,
                                        const char *proto, uint16_t type,
                                        uint32_t timeout, size_t cap,
                                        mdns_query_notify_t notifier) {
  assert(!query_pending && !name && !notifier);
  assert(!strcmp(service, "_mqtt") && !strcmp(proto, "_tcp") && type == MDNS_TYPE_PTR);
  assert(timeout == 2000 && cap == 16);
  ++queries;
  if (fail_query)
    return nullptr;
  query_pending = true;
  return &mdns_query;
}
bool mdns_query_async_get_results(mdns_search_once_t *query, uint32_t wait,
                                  mdns_result_t **results, uint8_t *count) {
  assert(query == &mdns_query && query_pending && wait == 0);
  if (!results_ready)
    return false;
  *results = query_results;
  *count = result_count;
  return true;
}
esp_err_t mdns_query_async_delete(mdns_search_once_t *query) {
  assert(query == &mdns_query && query_pending && results_ready);
  query_pending = results_ready = false;
  ++query_deletes;
  return ESP_OK;
}
void mdns_query_results_free(mdns_result_t *results) {
  assert(results == query_results);
  query_results = nullptr;
  ++result_frees;
}

int nvs_open(const char *name, int access, nvs_handle_t *out) {
  assert(!strcmp(name, "connectivity")); // Cannot touch bonds/identity/journal.
  if (fail_open) return ESP_FAIL;
  if (!namespace_exists && access == NVS_READONLY) return ESP_ERR_NVS_NOT_FOUND;
  namespace_exists = true; *out = 1; return ESP_OK;
}
void nvs_close(nvs_handle_t h) { assert(h == 1); pending.clear(); }
int nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *size) {
  assert(h == 1 && !strcmp(key, "config"));
  if (fail_read) return ESP_FAIL;
  if (committed.empty()) return ESP_ERR_NVS_NOT_FOUND;
  if (!out) { *size = committed.size(); return ESP_OK; }
  if (*size < committed.size()) return ESP_ERR_NVS_INVALID_LENGTH;
  *size = committed.size() - (short_read ? 1 : 0);
  memcpy(out, committed.data(), *size); return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t size) {
  assert(h == 1 && !strcmp(key, "config")); ++writes;
  if (fail_write) return ESP_FAIL;
  pending.assign(static_cast<const unsigned char *>(data),
                 static_cast<const unsigned char *>(data) + size);
  return ESP_OK;
}
int nvs_commit(nvs_handle_t h) {
  assert(h == 1); ++commits;
  if (fail_commit) return ESP_FAIL;
  committed = pending; return ESP_OK;
}
esp_event_base_t WIFI_EVENT = "wifi", IP_EVENT = "ip";
QueueHandle_t xQueueCreate(unsigned, unsigned) { return reinterpret_cast<QueueHandle_t>(1); }
int xQueueSend(QueueHandle_t, const void *, unsigned) { return pdTRUE; }
int xQueueReceive(QueueHandle_t, void *, unsigned) { return 0; }
void xQueueReset(QueueHandle_t) {}
int esp_netif_init() { return ESP_OK; }
int esp_event_loop_create_default() { return ESP_OK; }
esp_netif_t *esp_netif_create_default_wifi_sta() { return &netif; }
esp_netif_t *esp_netif_create_default_wifi_ap() { return &ap_netif; }
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *) { return &netif; }
int esp_event_handler_register(esp_event_base_t, int, EventHandler, void *) { return ESP_OK; }
int esp_wifi_init(const wifi_init_config_t *cfg) {
  assert(!cfg->nvs_enable);
  return fail_radio_init ? ESP_FAIL : ESP_OK;
}
int esp_wifi_set_storage(int value) { assert(value == WIFI_STORAGE_RAM); return ESP_OK; }
int esp_wifi_set_mode(wifi_mode_t value) { mode = value; return ESP_OK; }
int esp_wifi_get_mode(wifi_mode_t *value) { *value = mode; return ESP_OK; }
int esp_wifi_set_config(int, wifi_config_t *value) { applied = *value; return ESP_OK; }
int esp_wifi_start() { ++starts; return ESP_OK; }
int esp_wifi_stop() { ++stops; return ESP_OK; }
int esp_wifi_connect() { ++connects; return ESP_OK; }
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *) { return ESP_OK; }
int esp_wifi_set_promiscuous(bool) { return ESP_OK; }
int esp_wifi_set_channel(uint8_t, int) { return ESP_OK; }
int esp_wifi_scan_start(wifi_scan_config_t *, bool) { return ESP_OK; }
int esp_wifi_scan_get_ap_records(uint16_t *, wifi_ap_record_t *) { return ESP_OK; }
int esp_wifi_clear_ap_list() { return ESP_OK; }
int esp_wifi_get_country(wifi_country_t *) { return ESP_OK; }
int esp_wifi_set_promiscuous_rx_cb(void (*)(void *, wifi_promiscuous_pkt_type_t)) { return ESP_OK; }
int esp_wifi_set_promiscuous_filter(wifi_promiscuous_filter_t *) { return ESP_OK; }
int esp_netif_dhcps_stop(esp_netif_t *) { return ESP_OK; }
int esp_netif_dhcps_start(esp_netif_t *) { return ESP_OK; }
int esp_netif_dhcps_get_status(esp_netif_t *, esp_netif_dhcp_status_t *status) {
  *status = ESP_NETIF_DHCP_STOPPED; return ESP_OK;
}
int esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *info) { info->ip.addr = wifi_address; return ESP_OK; }
int esp_netif_set_ip_info(esp_netif_t *, esp_netif_ip_info_t *) { return ESP_OK; }
int esp_netif_napt_enable(esp_netif_t *) { return ESP_OK; }
int esp_netif_napt_disable(esp_netif_t *) { return ESP_OK; }
int http_parser_parse_url(const char *uri, size_t, int, http_parser_url *out) {
  assert(!strcmp(uri, "mqtt://broker.example:1883"));
  if (reject_mqtt_uri) return 1;
  out->field_set = 3; out->port = 1883;
  out->field_data[UF_HOST] = {7, 14}; return 0;
}
#if SENTINEL_SERIAL_TEST_DISPLAY
bool uart_is_driver_installed(int port) { return port == UART_NUM_0; }
int uart_write_bytes(int port, const void *data, size_t size) {
  assert(port == UART_NUM_0);
  mqtt_uart.append(static_cast<const char *>(data), size);
  return size;
}
size_t heap_caps_get_largest_free_block(uint32_t) {
  assert(false); // URI failures never inspect heap state.
  return 0;
}
#endif
namespace sentinel {
uint64_t monotonic_ms() { return 100; }
bool post(Signal) { return true; }
bool submit(Channel, const char *, size_t, bool, bool, uint32_t) { return true; }
bool MqttTransport::init(StateCallback, MessageCallback) { return true; }
bool MqttTransport::start(const Config &cfg) {
  mqtt_host = cfg.host;
  mqtt_port = cfg.port;
  assert(mqtt_stopped && !mqtt_connected);
  ++mqtt_starts; mqtt_stopped = false; return true;
}
void MqttTransport::request_stop() {
  if (!mqtt_stop_deferred)
    mqtt_stopped = true;
  mqtt_connected = false;
}
bool MqttTransport::stopped() const { return mqtt_stopped; }
bool MqttTransport::stopping() const { return !mqtt_stopped; }
bool MqttTransport::connected() const { return mqtt_connected; }
bool MqttTransport::enqueue(const char *, const char *, size_t, int, bool) { return true; }
}

int main() {
  using namespace sentinel;
  ConnectivityConfig restored;
  assert(load_connectivity(restored) == ConnectivityLoad::Missing);
  namespace_exists = true; // Existing namespace but no key is also normal.
  assert(load_connectivity(restored) == ConnectivityLoad::Missing);
  auto original = args(), replacement = args("own-new-lab");
  Network network;
  assert(network.init("fixture-node") && !network.configuration_error());
  Runtime state;
  ModuleSupervisor supervisor(state, network);
  Context context(network);
  LifecycleFixture cebo("contracts/fixtures/v2/states/cebo.valid.json"),
      escudo("contracts/fixtures/v2/states/escudo.valid.json");
  assert(supervisor.add(Profile::Cebo, cebo, context));
  assert(supervisor.add(Profile::Escudo, escudo, context));
  assert(state.profile == Profile::Idle && mode == WIFI_MODE_NULL && starts == 0);
  expect_provisioned(state, supervisor, network, false);
  expect_error(supervisor.transition(Profile::Cebo, 96), "invalid_state");
  assert(state.profile == Profile::Idle && !strcmp(state.phase, "idle") &&
         state.revision == 0 && !supervisor.transitioning());
  assert(!network.start_profile(Profile::Cebo) && !network.start_cebo());
  assert(starts == 0 && cebo.starts == 0 && mqtt_starts == 0);
  assert(!supervisor.transition(Profile::Escudo, 97));
  unsigned escudo_stops = escudo.stops, wifi_stops = stops;
  auto current_revision = state.revision;
  // The physical button uses next() and this same transition path.
  assert(supervisor.next() == Profile::Cebo);
  expect_error(supervisor.transition(supervisor.next(), 98), "invalid_state");
  assert(state.profile == Profile::Escudo && !strcmp(state.phase, "ready") &&
         !state.error && state.revision == current_revision &&
         supervisor.active(Profile::Escudo));
  assert(escudo.stops == escudo_stops && stops == wifi_stops && cebo.starts == 0);
  assert(!supervisor.transition(Profile::Idle, 99));
  fail_commit = true;
  expect_error(network.configure(original), "resource_error");
  expect_provisioned(state, supervisor, network, false);
  expect_error(supervisor.transition(Profile::Cebo, 99), "invalid_state");
  assert(committed.empty() && !network.active());
  reset_io();
  auto before_commits = commits;
  assert(!network.configure(original));
  assert(commits == before_commits + 1 && !network.active());
  expect_provisioned(state, supervisor, network, true);
  assert(!strcmp(network.mqtt_state, "disconnected"));
  const auto valid_blob = committed;
  assert(load_connectivity(restored) == ConnectivityLoad::Loaded);
  assert(!strcmp(restored.ssid, "own-lab"));
  assert(!supervisor.transition(Profile::Cebo, 100));
  assert(network.active() && !memcmp(applied.sta.ssid, "own-lab", 7));
  for (bool *failure : {&fail_open, &fail_write, &fail_commit}) {
    auto before_stops = stops, before_starts = starts;
    *failure = true;
    expect_error(network.configure(replacement), "resource_error");
    assert(network.configuration_error() && network.active());
    expect_provisioned(state, supervisor, network, true);
    assert(stops == before_stops && starts == before_starts && committed == valid_blob);
    assert(!memcmp(applied.sta.ssid, "own-lab", 7));
    reset_io();
    assert(!supervisor.transition(Profile::Idle, 101));
    assert(!supervisor.transition(Profile::Cebo, 102));
    assert(!memcmp(applied.sta.ssid, "own-lab", 7)); // Previous RAM config survives.
  }
  mqtt_stopped = false;
  auto before_writes = writes;
  expect_error(network.configure(replacement), "busy");
  assert(writes == before_writes);
  mqtt_stopped = true;
  assert(!network.configure(replacement) && !network.configuration_error());
  assert(!memcmp(applied.sta.ssid, "own-new-lab", 11));
  assert(!supervisor.transition(Profile::Idle, 103));
  assert(!supervisor.transition(Profile::Escudo, 104));
  before_writes = writes;
  expect_error(network.configure(original), "invalid_state");
  auto before_connects = connects;
  network.tick(10000, true);
  assert(connects == before_connects && writes == before_writes && mqtt_starts == 0);
  assert(!supervisor.transition(Profile::Idle, 105));

  // Recovery uses the production Network::init, not a storage-only stand-in.
  committed = valid_blob;
  committed[4] = 3; // Same fixed layout from the previous manual-only firmware.
  fail_radio_init = true;
  Network unavailable_radio;
  assert(!unavailable_radio.init("fixture-node") &&
         unavailable_radio.connectivity_configured() && !unavailable_radio.active());
  fail_radio_init = false;
  Network reboot;
  before_connects = connects;
  auto before_starts = starts;
  assert(reboot.init("fixture-node") && !reboot.configuration_error());
  Runtime reboot_state;
  ModuleSupervisor reboot_supervisor(reboot_state, reboot);
  Context reboot_context(reboot);
  assert(reboot_supervisor.add(Profile::Cebo, cebo, reboot_context));
  reboot.tick(50000, true);
  assert(reboot_state.profile == Profile::Idle && !reboot.active());
  assert(mode == WIFI_MODE_NULL && starts == before_starts && connects == before_connects);
  expect_provisioned(reboot_state, reboot_supervisor, reboot, true);
  assert(!reboot_supervisor.transition(Profile::Cebo, 106));
  reject_mqtt_uri = true;
  reboot.tick(100, false);
  assert(mqtt_starts == 0 && !strcmp(reboot.mqtt_state, "error"));
  expect_provisioned(reboot_state, reboot_supervisor, reboot, true);
  reject_mqtt_uri = false;
  reboot.tick(1099, false);
  assert(mqtt_starts == 0);
#if SENTINEL_SERIAL_TEST_DISPLAY
  assert(mqtt_uart == "[P1 MQTT] stage=uri code=258\n");
#else
  assert(mqtt_uart.empty());
#endif
  reboot.tick(1100, false); // MQTT retries with unknown UTC after restart.
  assert(mqtt_starts == 1 && !strcmp(reboot.mqtt_state, "connecting"));
  assert(!strcmp(reboot.mqtt_discovery_state(), "manual") && queries == 0);
  assert(mqtt_host == "broker.example" && mqtt_port == 1883);
  reboot.tick(1101, true);
  assert(mqtt_starts == 1);
  mqtt_stop_deferred = true;
  assert(!reboot_supervisor.transition(Profile::Idle, 1102));
  assert(reboot_supervisor.transitioning());
  mqtt_stop_deferred = false;
  // Worker finishes after the supervisor's transition step, before its network tick.
  mqtt_stopped = true;
  reboot.tick(1102, true);
  assert(mqtt_starts == 1);
  reboot_supervisor.tick(1103);
  assert(!reboot_supervisor.transitioning() && reboot.network_released());

  for (unsigned fault = 0; fault < 9; ++fault) {
    reset_io(); committed = valid_blob;
    if (fault == 0) committed.pop_back();
    if (fault == 1) committed.push_back(0);
    if (fault == 2) committed[0] ^= 1;
    if (fault == 3) committed[4] = 1; // Unsupported format, no migration.
    if (fault == 4) std::fill(committed.begin() + 8, committed.begin() + 41, 'x'); // No NUL.
    if (fault == 5) committed[8] = 0; // Empty SSID.
    if (fault == 6) fail_open = true;
    if (fault == 7) fail_read = true;
    if (fault == 8) short_read = true;
    auto damaged = committed;
    before_writes = writes; before_starts = starts;
    assert(load_connectivity(restored) == ConnectivityLoad::Error);
    assert(!strcmp(restored.ssid, "own-lab")); // Do not expose partial reads.
    Network broken;
    assert(broken.init("fixture-node") && broken.configuration_error());
    assert(!broken.active() && starts == before_starts && writes == before_writes);
    Runtime blocked_state;
    ModuleSupervisor blocked(blocked_state, broken);
    Context blocked_context(broken);
    assert(blocked.add(Profile::Cebo, cebo, blocked_context));
    expect_error(blocked.transition(Profile::Cebo, 200), "invalid_state");
    expect_provisioned(blocked_state, blocked, broken, false);
    assert(!broken.start_profile(Profile::Cebo) && !broken.active());
    assert(committed == damaged);
  }
  reset_io(); committed = valid_blob;
  Network validator;
  assert(validator.init("fixture-node"));
  for (auto test : {std::pair{"ssid", std::string(33, 's')},
       {"wifi_password", std::string(64, 'w')}, {"mqtt_username", std::string(65, 'u')},
       {"mqtt_password", std::string(129, 'p')}, {"mqtt_uri", std::string("mqtts://broker.example")},
       {"mqtt_uri", std::string("auto")}, {"mqtt_uri", std::string()},
       {"mqtt_username", std::string("\xc0\xaf")}}) {
    auto invalid = args(); replace(invalid, test.first, test.second);
    before_writes = writes;
    expect_error(validator.configure(invalid), "invalid_message");
    assert(writes == before_writes && committed == valid_blob);
    cJSON_Delete(invalid);
  }
  // An old MQTT/TLS command must be rejected without touching current storage.
  auto legacy = args();
  cJSON_AddStringToObject(legacy, "ca_certificate", "obsolete-public-ca");
  before_writes = writes;
  expect_error(validator.configure(legacy), "invalid_message");
  assert(writes == before_writes && committed == valid_blob);
  cJSON_Delete(legacy);
  // Even correctly-sized blobs must pass content validation on restore.
  ConnectivityConfig invalid;
  assert(invalid.from_args(original));
  for (auto target : {invalid.uri, invalid.ssid}) {
    assert(invalid.from_args(original));
    target[0] = '\xff';
    memcpy(committed.data() + 8, &invalid, sizeof(invalid));
    assert(load_connectivity(restored) == ConnectivityLoad::Error);
  }
  for (auto content : {std::pair{"mqtt_uri", std::string("mqtts://broker.example")},
       {"ssid", std::string("\xc0\xaf")}}) {
    // Build a correctly sized but semantically corrupt blob, bypassing save validation.
    assert(invalid.from_args(original));
    char *destination = !strcmp(content.first, "mqtt_uri") ? invalid.uri
        : invalid.ssid;
    strcpy(destination, content.second.c_str());
    memcpy(committed.data() + 8, &invalid, sizeof(invalid));
    assert(load_connectivity(restored) == ConnectivityLoad::Error);
  }
  alignas(ConnectivityConfig) unsigned char temporary[sizeof(ConnectivityConfig)];
  auto sensitive = new (temporary) ConnectivityConfig;
  assert(sensitive->from_args(original));
  sensitive->~ConnectivityConfig();
  assert(std::all_of(std::begin(temporary), std::end(temporary), [](auto byte) { return byte == 0; }));

  auto automatic = args();
  cJSON_DeleteItemFromObjectCaseSensitive(automatic, "mqtt_uri");
  assert(!validator.configure(automatic));
  const auto auto_blob = committed;
  assert(load_connectivity(restored) == ConnectivityLoad::Loaded && restored.automatic());
  committed[4] = 3;
  assert(load_connectivity(restored) == ConnectivityLoad::Error);
  committed = auto_blob;
  before_writes = writes;
  Network automatic_reboot;
  Runtime automatic_state;
  ModuleSupervisor automatic_supervisor(automatic_state, automatic_reboot);
  Context automatic_context(automatic_reboot);
  assert(automatic_reboot.init("fixture-node"));
  assert(automatic_supervisor.add(Profile::Escudo, escudo, automatic_context));
  assert(automatic_supervisor.add(Profile::Cebo, cebo, automatic_context));
  expect_error(automatic_reboot.retry_mqtt(), "invalid_state");
  automatic_reboot.tick(1999, false);
  assert(queries == 0 && !strcmp(automatic_reboot.mqtt_discovery_state(), "idle"));
  assert(!automatic_supervisor.transition(Profile::Escudo, 2000));
  assert(automatic_supervisor.next() == Profile::Cebo);
  assert(!automatic_supervisor.transition(automatic_supervisor.next(), 2001));
  wifi_address = 0;
  automatic_reboot.tick(2002, false);
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot, nullptr, "");
  assert(queries == 0 && !strcmp(automatic_reboot.mqtt_discovery_state(), "idle"));
  wifi_address = ipv4_wire_order(192, 0, 2, 17);
  fail_query = true;
  automatic_reboot.tick(2003, false);
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot, "192.0.2.17");
  assert(queries == 1 && !strcmp(automatic_reboot.mqtt_discovery_state(), "failed"));
  fail_query = false;
  assert(!automatic_reboot.retry_mqtt());
  automatic_reboot.tick(2004, false);
  assert(query_pending && !strcmp(automatic_reboot.mqtt_discovery_state(), "searching"));
  expect_provisioned(automatic_state, automatic_supervisor, automatic_reboot, true);
  finish_query(); // The SDK completed its deadline with no results.
  automatic_reboot.tick(4004, false);
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "failed"));
  automatic_reboot.tick(5003, false);
  assert(!query_pending);
  automatic_reboot.tick(5004, false);
  assert(query_pending); // Timed retry does not depend on BLE or UTC.

  Announcement first("Sentinel one", 11), second("Sentinel two", 12);
  first.result.next = &second.result;
  finish_query(&first.result, 2);
  automatic_reboot.tick(7004, false);
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "failed"));
  assert(mqtt_starts == 1);
  first.result.next = nullptr;
  uint64_t now = 7005;
  auto start_search = [&] {
    assert(!automatic_reboot.retry_mqtt());
    automatic_reboot.tick(now++, false);
    assert(query_pending && !strcmp(automatic_reboot.mqtt_discovery_state(), "searching"));
  };
  for (unsigned fault = 0; fault < 7; ++fault) {
    Announcement invalid("Invalid announcement", 20);
    uint8_t count = 1;
    switch (fault) {
    case 0: invalid.tag.key = "other"; break;
    case 1: invalid.tag.value = "0"; break;
    case 2: invalid.tag.value = "1\0x"; invalid.length = 3; break;
    case 3: invalid.result.esp_netif = &ap_netif; break;
    case 4: invalid.result.ttl = 0; break;
    case 5: invalid.address.addr.type = ESP_IPADDR_TYPE_V6; break;
    case 6: count = 16; break; // Truncated result set may mask ambiguity.
    }
    start_search();
    finish_query(&invalid.result, count);
    automatic_reboot.tick(now++, false);
    assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "failed") && mqtt_starts == 1);
  }

  start_search();
  // Reprovision is not required for a new IP or mode entry. A late result
  // from the old IP must not be used, even if a broker is still announced.
  wifi_address = ipv4_wire_order(198, 51, 100, 209);
  finish_query(&first.result, 1);
  automatic_reboot.tick(now++, false); // No processed Wi-Fi event yet.
  assert(!query_pending && mqtt_starts == 1);
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot,
                  "198.51.100.209", "IP 198.51.100.209");
  automatic_reboot.tick(now++, false);
  assert(query_pending && mqtt_starts == 1);
  Announcement repeated("sENTINEL TWO", 12);
  second.result.next = &repeated.result;
  finish_query(&second.result, 2);
  automatic_reboot.tick(now++, false);
  assert(mqtt_starts == 2 && mqtt_host == "192.0.2.12" && mqtt_port == 2883);
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "found"));
  assert(!automatic_reboot.connected() && !strcmp(automatic_reboot.mqtt_state, "connecting"));
  mqtt_stopped = true; // Worker could not establish TCP/MQTT/subscription.
  automatic_reboot.tick(now++, false);
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "failed"));
  assert(!automatic_reboot.connected() && !strcmp(automatic_reboot.mqtt_state, "error"));
  expect_provisioned(automatic_state, automatic_supervisor, automatic_reboot, true);
  start_search();
  finish_query(&first.result, 1);
  automatic_reboot.tick(now++, false);
  assert(mqtt_starts == 3 && mqtt_host == "192.0.2.11");
  mqtt_connected = true; // Only after successful CONNACK and SUBACK.
  automatic_reboot.tick(now++, false);
  assert(automatic_reboot.connected() && !strcmp(automatic_reboot.mqtt_state, "connected"));
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "found"));
  automatic_reboot.wifi_up(); // Renewal with the same IPv4 keeps the MQTT session.
  assert(automatic_reboot.connected());
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot, "198.51.100.209");
  wifi_address = ipv4_wire_order(203, 0, 113, 17);
  automatic_reboot.wifi_up(); // A changed lease stops the previous MQTT session.
  assert(!automatic_reboot.connected() && mqtt_stopped);
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot,
                  "203.0.113.17", "IP 203.0.113.17");
  wifi_address = 0;
  automatic_reboot.wifi_lost_ip();
  assert(!automatic_reboot.connected() && mqtt_stopped);
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot,
                  nullptr, "REINTENTANDO WIFI");
  wifi_address = ipv4_wire_order(203, 0, 113, 27);
  automatic_reboot.wifi_up();
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot,
                  "203.0.113.27", "IP 203.0.113.27");
  automatic_reboot.tick(now++, false);
  assert(query_pending); // STA has another valid lease in the host fixture.
  automatic_reboot.wifi_down();
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot, nullptr);
  assert(!automatic_supervisor.transition(Profile::Idle, now++));
  assert(query_pending && automatic_reboot.network_released()); // No synchronous DNS wait.
  expect_lan_ipv4(automatic_state, automatic_supervisor, automatic_reboot, nullptr);
  assert(!strcmp(automatic_reboot.mqtt_discovery_state(), "idle"));
  finish_query(&first.result, 1);
  automatic_reboot.tick(now++, false);
  assert(!query_pending && mqtt_starts == 3 && queries == query_deletes + 1);
  assert(query_deletes == result_frees && writes == before_writes && committed == auto_blob);
  cJSON_Delete(automatic);
  cJSON_Delete(original); cJSON_Delete(replacement);
  std::cout << "Production network: NVS v3/v4, rollback, privacy, Cebo DNS-SD, retries and cancellation PASS (host doubles)\n";
}
