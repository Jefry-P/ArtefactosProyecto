#include "cJSON.h"
#include "module_runtime.h"
#include "oled_view.h"
#include "wire.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

using namespace sentinel;

namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
Json json(const std::string &text) {
  Json result(cJSON_Parse(text.c_str()), cJSON_Delete);
  assert(result);
  return result;
}
Json fixture(const char *name) {
  std::ifstream input(std::string("contracts/fixtures/v2/events/") + name +
                      ".valid.json");
  assert(input);
  return json(std::string(std::istreambuf_iterator<char>(input), {}));
}
struct MemoryStore : Store {
  std::string slots[4];
  bool fail = false, absent = false;
  bool read(size_t i, char *out, size_t *n) override {
    absent = slots[i].empty();
    if (absent || *n < slots[i].size())
      return false;
    *n = slots[i].size();
    memcpy(out, slots[i].data(), *n);
    return true;
  }
  bool write(size_t i, const char *data, size_t n) override {
    if (fail)
      return false;
    slots[i].assign(data, n);
    return true;
  }
  bool missing() const override { return absent; }
};
OledView live, previous;
void confirm(const cJSON &record, uint64_t cursor) {
  live.observe(record, cursor, true);
}
void recover(const cJSON &record, uint64_t cursor) {
  previous.observe(record, cursor, false);
}
const char *persist(Journal &journal, const char *name, Profile profile,
                    const char *stamp = nullptr, bool simulated = false) {
  auto event = fixture(name);
  const auto payload = cJSON_GetObjectItemCaseSensitive(event.get(), "payload");
  ModuleOutput output;
  output.mode = profile;
  output.simulated = simulated;
  strcpy(output.name, str(payload, "name"));
  strcpy(output.severity, str(payload, "severity"));
  assert(cJSON_PrintPreallocated(
      cJSON_GetObjectItemCaseSensitive(payload, "details"), output.json,
      sizeof(output.json), false));
  Envelope env{"sentinel-oled-test", "boot-oled-test", journal.highest + 1,
               1000, stamp, stamp ? "app_sync" : "unknown", 2};
  char data[MaxMessage + 1];
  return persist_module_event(journal, output, env, data, confirm);
}
void expect(const OledFrame &frame, size_t line, const char *text) {
  if (strcmp(frame.lines[line], text))
    fprintf(stderr, "OLED line %zu: expected [%s], got [%s]\n", line + 1, text,
            frame.lines[line]);
  assert(!strcmp(frame.lines[line], text));
  for (const auto &row : frame.lines)
    assert(strnlen(row, sizeof(row)) <= OledFrame::Columns);
}
void status_views() {
  OledView view;
  Runtime runtime;
  OledStatus status{runtime};
  status.ble = "advertising";
  expect(view.frame(status, 0), 0, "SENTINEL REPOSO");
  expect(view.frame(status, 0), 1, "BLE LISTO");
  assert(!view.show_alert(1, false));
  assert(view.show_alert(1 + OledView::StatusMs, false));
  expect(view.frame(status, 0), 0, "SIN ALERTAS");
  status.journal_degraded = true;
  expect(view.frame(status, 0), 0, "SIN ALERTAS LEIDAS");
  status.journal_degraded = false;
  assert(!view.show_alert(1 + OledView::StatusMs + OledView::AlertMs, false));

  runtime.profile = Profile::Escudo;
  runtime.phase = "ready";
  status.ble = "connected";
  auto escudo = json(R"({"capture_status":"paused",
                         "coverage":{"channel":11,"pause_reason":"ble_sync"}})");
  status.module = escudo.get();
  expect(view.frame(status, 0), 1, "CAPTURA PAUSA");
  expect(view.frame(status, 0), 2, "CANAL 11 BLE OK");
  expect(view.frame(status, 0), 3, "PAUSA POR BLE");
  status.module = nullptr;
  expect(view.frame(status, 0), 2, "CANAL - BLE OK");

  runtime.profile = Profile::Cebo;
  auto cebo = json(R"({"http":{"status":"running"},"telnet":{"status":"error"}})");
  status.module = cebo.get();
  expect(view.frame(status, 0), 3, "CONFIGURE WIFI Y MQTT");
  status.configured = true;
  status.wifi = "error";
  status.mqtt = "disconnected";
  expect(view.frame(status, 0), 1, "WIFI REINT MQTT NO");
  expect(view.frame(status, 0), 3, "REINTENTANDO WIFI");
  status.wifi = "connected";
  status.discovery = "searching";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT BUSC");
  expect(view.frame(status, 0), 3, "FALLO DE SERVICIO");
  status.discovery = "failed";
  status.mqtt = "error";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT REINT");
  expect(view.frame(status, 0), 3, "REINTENTO BUSQ. MQTT");
  status.discovery = "manual";
  expect(view.frame(status, 0), 3, "REINTENTANDO MQTT");

  auto cebo_ready = json(R"({"http":{"status":"running"},"telnet":{"status":"running"}})");
  status.module = cebo_ready.get();
  status.mqtt = "connecting";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT BUSC");
  expect(view.frame(status, 0), 3, "");
  status.action_error = "mqtt_retry_rejected";
  expect(view.frame(status, 0), 3, "ESTADO INCOMPATIBLE");
  status.discovery = "failed";
  status.mqtt = "connected";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT OK");
  expect(view.frame(status, 0), 3, "");
  status.action_error = "connectivity_required";
  expect(view.frame(status, 0), 3, "");
  status.action_error = nullptr;
  status.discovery = "searching";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT OK");
  status.module = cebo.get();
  expect(view.frame(status, 0), 2, "HTTP OK TELNET ERR");
  expect(view.frame(status, 0), 3, "FALLO DE SERVICIO");

  runtime.profile = Profile::Sanitizador;
  auto sanitario = json(R"({"gateway_status":"degraded","upstream":"connected",
                             "client_count":0,"doh":{"status":"error"}})");
  status.module = sanitario.get();
  expect(view.frame(status, 0), 1, "PASARELA DEGRAD");
  expect(view.frame(status, 0), 2, "WIFI OK CLI 0");
  expect(view.frame(status, 0), 3, "FALLO DE DOH");
  status.module = nullptr;
  expect(view.frame(status, 0), 2, "WIFI - CLI -");
  runtime.error = "timeout";
  expect(view.frame(status, 0), 3, "FALLO DE TRANSICION");
}
void cebo_ipv4_view() {
  OledView view;
  Runtime runtime;
  runtime.profile = Profile::Cebo;
  runtime.phase = "ready";
  OledStatus status{runtime};
  status.configured = true;
  status.wifi = "connecting";
  status.mqtt = "disconnected";
  expect(view.frame(status, 0), 3, "");

  const uint8_t longest[] = {192, 168, 100, 200};
  memcpy(&status.cebo_lan_ipv4, longest, sizeof(longest));
  expect(view.frame(status, 0), 3, ""); // Wi-Fi has to be connected.
  status.wifi = "connected";
  status.discovery = "searching";
  expect(view.frame(status, 0), 1, "WIFI OK MQTT BUSC");
  expect(view.frame(status, 0), 3, "IP 192.168.100.200");
  status.mqtt = "connecting";
  expect(view.frame(status, 0), 3, "IP 192.168.100.200");
  status.pair_window = true;
  expect(view.frame(status, 0), 3, "BLE EMPAREJAR");
  status.mqtt = "error";
  expect(view.frame(status, 0), 3, "REINTENTANDO MQTT");
  status.pair_window = false;
  status.mqtt = "connected";
  expect(view.frame(status, 0), 3, "IP 192.168.100.200");

  status.wifi = "disconnected";
  expect(view.frame(status, 0), 3, "");
  status.wifi = "connected";
  status.cebo_lan_ipv4 = 0;
  expect(view.frame(status, 0), 3, "");
}
void alert_views() {
  Runtime runtime;
  OledStatus status{runtime};
  MemoryStore storage;
  Journal journal(storage, 4);
  assert(!persist(journal, "escudo.deauth_burst", Profile::Escudo));
  assert(live.show_alert(3000, false));
  expect(live.frame(status, 3000), 0, "ALERTA ESCUDO");
  expect(live.frame(status, 3000), 1, "RAFAGA DEAUTH");
  expect(live.frame(status, 3000), 2, "HACE 2 S");
  assert(!live.show_alert(8000, false));

  storage.fail = true;
  assert(persist(journal, "cebo.http-repeated-auth", Profile::Cebo));
  assert(!live.show_alert(8100, false));
  storage.fail = false;
  assert(!persist(journal, "cebo.http-repeated-auth", Profile::Cebo, nullptr, true));
  assert(!persist(journal, "cebo.http-benign", Profile::Cebo));
  assert(!live.show_alert(8200, false));

  runtime.profile = Profile::Cebo;
  status.configured = true;
  status.wifi = "connected";
  const uint8_t address[] = {192, 0, 2, 17};
  memcpy(&status.cebo_lan_ipv4, address, sizeof(address));
  expect(live.frame(status, 8200), 3, "IP 192.0.2.17");
  constexpr char stamp[] = "2026-11-28T20:15:10.456Z";
  assert(!persist(journal, "cebo.http-repeated-auth", Profile::Cebo, stamp));
  assert(!live.show_alert(9000, true));
  assert(!live.show_alert(15000, true));
  assert(live.show_alert(15001, false));
  expect(live.frame(status, 15001), 0, "ALERTA CEBO");
  expect(live.frame(status, 15001), 1, "INTENTO DE ACCESO");
  expect(live.frame(status, 15001), 2, "2026-11-28 20:15:10Z");
  expect(live.frame(status, 15001), 3, "");
  assert(!live.show_alert(15001 + OledView::AlertMs, false));
  expect(live.frame(status, 15001 + OledView::AlertMs), 3, "IP 192.0.2.17");
  assert(!persist(journal, "system.status", Profile::Escudo));
  assert(!persist(journal, "cebo.http-benign", Profile::Cebo));

  Journal reboot(storage, 4);
  reboot.recover(recover);
  assert(reboot.highest == 6);
  assert(!previous.show_alert(100, false));
  assert(previous.show_alert(100 + OledView::StatusMs, false));
  expect(previous.frame(status, 12100), 0, "ALERTA CEBO");
  expect(previous.frame(status, 12100), 2, "2026-11-28 20:15:10Z");
  assert(!persist(journal, "escudo.karma_indication", Profile::Escudo));
  reboot.recover(recover);
  expect(previous.frame(status, 12100), 1, "INDICIO KARMA");
  expect(previous.frame(status, 12100), 2, "HORA DESCONOCIDA");
}
void pairing_decisions() {
  using Decision = OledPasskey::Decision;
  OledPasskey pending;
  pending.session = 2;
  pending.deadline = 1000;
  assert(pending.decision(999, 2, true, true, false) == Decision::Wait);
  assert(pending.decision(999, 2, true, true, true) == Decision::ConfirmOled);
  assert(pending.decision(999, 3, true, true, true) == Decision::Discard);
  assert(pending.decision(1000, 2, true, true, true) == Decision::TrySerial);
  assert(pending.decision(999, 2, false, true, true) == Decision::TrySerial);
  assert(pending.decision(999, 2, true, false, true) == Decision::TrySerial);
}
} // namespace

int main() {
  status_views();
  cebo_ipv4_view();
  alert_views();
  pairing_decisions();
  puts("OLED contextual views, Cebo IPv4, priority and confirmed alert recovery: PASS");
}
