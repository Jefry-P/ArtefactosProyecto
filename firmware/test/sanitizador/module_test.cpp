// Prueba de host de la tarea 1.1 del Sanitizador. Usa solo la API pública y
// un contexto falso: no acredita radio, BLE ni hardware.
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace sentinel;

static int failures = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);         \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

struct FakeResources final : ModuleResources {
  int upstream_calls = 0;
  bool accept = true;
  UpstreamConfig last = {};
  RadioEvent queue[8];
  size_t head = 0, tail = 0;
  void push(RadioEvent::Kind k) {
    queue[tail].kind = k;
    tail = (tail + 1) % 8;
  }
  bool set_channel(uint8_t) override { return false; }
  bool scan_passive() override { return false; }
  size_t scan_results(ScanNetwork *, size_t) override { return 0; }
  bool capture(bool) override { return false; }
  bool configure_upstream(const UpstreamConfig &c) override {
    ++upstream_calls;
    last = c;
    return accept;
  }
  bool configure_ap(const ApConfig &) override { return false; }
  bool napt(bool) override { return false; }
  esp_netif_obj *sta_netif() const override { return nullptr; }
  esp_netif_obj *ap_netif() const override { return nullptr; }
  bool poll(RadioEvent &e) override {
    if (head == tail)
      return false;
    e = queue[head];
    head = (head + 1) % 8;
    return true;
  }
  uint64_t dropped() const override { return 0; }
};
struct FakeContext final : ModuleContext {
  FakeResources radio;
  uint64_t now_ms() const override { return 1000; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *, const char *, const char *, bool) override {
    return true;
  }
  bool publish_metrics(uint32_t, const char *) override { return true; }
};

static const char *upstream_of(const ModuleSnapshot &s) {
  static char value[32];
  auto j = cJSON_Parse(s.state);
  auto u = cJSON_GetObjectItemCaseSensitive(j, "upstream");
  std::snprintf(value, sizeof(value), "%s",
                cJSON_IsString(u) ? u->valuestring : "?");
  cJSON_Delete(j);
  return value;
}
static ModuleReply command(Module &m, const char *op, const char *args) {
  ModuleReply r;
  auto a = cJSON_Parse(args);
  m.handle({op, a, "command-test"}, r);
  cJSON_Delete(a);
  return r;
}

int main(int argc, char **argv) {
  FakeContext ctx;
  Module &m = *sentinel_sanitizador_module();
  CHECK(m.init(ctx));
  CHECK(m.stopped());
  CHECK(ctx.radio.upstream_calls == 0); // init no adquiere radio

  // Fuera de modo se rechaza cualquier orden.
  auto r = command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"LAB\",\"wifi_password\":\"x\"}");
  CHECK(r.error && !strcmp(r.error, "invalid_state"));

  CHECK(m.start());
  CHECK(!m.stopped());
  CHECK(ctx.radio.upstream_calls == 0); // sin red aceptada no pide STA

  // Límites del contrato.
  r = command(m, "sanitizador.configure_upstream",
              "{\"ssid\":\"\",\"wifi_password\":\"x\"}");
  CHECK(r.error && !strcmp(r.error, "invalid_args"));
  r = command(m, "sanitizador.configure_upstream",
              "{\"ssid\":\"123456789012345678901234567890123\","
              "\"wifi_password\":\"x\"}");
  CHECK(r.error && !strcmp(r.error, "invalid_args"));

  // Configuración válida: petición STA al gestor y resultado null.
  r = command(m, "sanitizador.configure_upstream",
              "{\"ssid\":\"LAB-EXAMPLE\",\"wifi_password\":\"example-only\"}");
  CHECK(!r.error && !r.result[0]);
  CHECK(ctx.radio.upstream_calls == 1);
  CHECK(!strcmp(ctx.radio.last.ssid, "LAB-EXAMPLE"));
  ModuleSnapshot s;
  m.snapshot(s);
  CHECK(!strcmp(upstream_of(s), "connecting"));
  CHECK(!std::strstr(s.state, "example-only")); // sin secretos en estado
  CHECK(!s.capabilities.sanitizador);

  // Eventos de radio actualizan el enlace.
  ctx.radio.push(RadioEvent::Kind::Connected);
  ctx.radio.push(RadioEvent::Kind::GotIp);
  m.tick(1000);
  m.snapshot(s);
  CHECK(!strcmp(upstream_of(s), "connected"));
  ctx.radio.push(RadioEvent::Kind::Disconnected);
  m.tick(1000);
  m.snapshot(s);
  CHECK(!strcmp(upstream_of(s), "connecting"));

  // Fallo del gestor: error sin perder la red anterior.
  ctx.radio.accept = false;
  r = command(m, "sanitizador.configure_upstream",
              "{\"ssid\":\"OTRA\",\"wifi_password\":\"\"}");
  CHECK(r.error && !strcmp(r.error, "resource_error"));
  ctx.radio.accept = true;

  // Operaciones de otros incrementos.
  r = command(m, "sanitizador.audit", "{}");
  CHECK(r.error && !strcmp(r.error, "not_implemented"));

  // Parada y reentrada: vuelve a pedir STA con la red anterior (LAB-EXAMPLE).
  m.request_stop();
  CHECK(m.stopped());
  CHECK(m.start());
  CHECK(ctx.radio.upstream_calls == 3);
  CHECK(!strcmp(ctx.radio.last.ssid, "LAB-EXAMPLE"));

  // Guarda el snapshot para validarlo contra el schema v2.
  if (argc > 1) {
    m.snapshot(s);
    if (auto f = std::fopen(argv[1], "w")) {
      std::fputs(s.state, f);
      std::fclose(f);
    }
  }
  std::puts(failures ? "sanitizador module_test: FAIL"
                     : "sanitizador module_test: PASS");
  return failures ? 1 : 0;
}
