// Prueba de host de las tareas 1.1 y 1.2 del Sanitizador. Usa la API pública,
// un contexto falso y un NVS falso en memoria: no acredita radio, BLE, flash
// real ni hardware.
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include "../../SentinelNode/src/sanitizador/include/upstream_store.hpp"
#include "stubs/nvs.h"
#include <cstdio>
#include <cstring>
using namespace sentinel;
using namespace sentinel::sanitizador;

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
    strcpy(queue[tail].upstream_ssid, "LAB-EXAMPLE");
    queue[tail].ipv4 = 1;
    queue[tail].netmask = 0xffffff;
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
  int events = 0;
  char last_event[128] = {}, last_details[256] = {};
  uint64_t now_ms() const override { return 1000; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *name, const char *, const char *details,
                  bool) override {
    ++events;
    std::snprintf(last_event, sizeof(last_event), "%s", name);
    std::snprintf(last_details, sizeof(last_details), "%s", details);
    return true;
  }
  bool publish_metrics(uint32_t, const char *) override { return true; }
};

static const char *upstream_of(const Module &m) {
  static char value[32];
  ModuleSnapshot s;
  m.snapshot(s);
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
static bool is(const char *error, const char *expected) {
  return error && !strcmp(error, expected);
}
static const char *Lab =
    "{\"ssid\":\"LAB-EXAMPLE\",\"wifi_password\":\"example-only\"}";

int main(int argc, char **argv) {
  fake_nvs::reset();
  FakeContext ctx;
  Module &m = *sentinel_sanitizador_module();

  // ---- 1.1: ciclo de vida y petición STA ----
  CHECK(m.init(ctx));
  CHECK(m.stopped());
  CHECK(ctx.radio.upstream_calls == 0); // init no adquiere radio
  CHECK(is(command(m, "sanitizador.configure_upstream", Lab).error,
           "invalid_state")); // fuera de modo

  CHECK(m.start());
  CHECK(!m.stopped());
  CHECK(ctx.radio.upstream_calls == 0); // sin red no pide STA

  CHECK(is(command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"\",\"wifi_password\":\"x\"}")
               .error,
           "invalid_args"));
  CHECK(is(command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"123456789012345678901234567890123\","
                   "\"wifi_password\":\"x\"}")
               .error,
           "invalid_args"));
  CHECK(ctx.radio.upstream_calls == 0); // argumentos inválidos: sin efectos

  auto r = command(m, "sanitizador.configure_upstream", Lab);
  CHECK(!r.error && !r.result[0]);
  CHECK(ctx.radio.upstream_calls == 1);
  CHECK(!strcmp(ctx.radio.last.ssid, "LAB-EXAMPLE"));
  CHECK(!strcmp(upstream_of(m), "connecting"));
  ModuleSnapshot s;
  m.snapshot(s);
  CHECK(!std::strstr(s.state, "example-only")); // sin secretos en estado
  CHECK(s.capabilities.sanitizador); // modo y órdenes disponibles
  CHECK(std::strstr(s.state, "\"gateway_status\":\"stopped\"")); // sin protección anunciada

  ctx.radio.push(RadioEvent::Kind::Connected);
  ctx.radio.push(RadioEvent::Kind::GotIp);
  m.tick(1000);
  CHECK(!strcmp(upstream_of(m), "connected"));
  ctx.radio.push(RadioEvent::Kind::Disconnected);
  m.tick(1000);
  CHECK(!strcmp(upstream_of(m), "connecting"));

  CHECK(is(command(m, "sanitizador.audit", "{}").error, "invalid_args"));
  CHECK(is(command(m, "sanitizador.gateway_start", "{}").error,
           "invalid_state")); // sin AP configurado
  CHECK(is(command(m, "sanitizador.rules.list", "{}").error,
           "invalid_args")); // encargo C: exige {after,limit}
  CHECK(is(command(m, "sanitizador.configure_doh", "{}").error,
           "invalid_args")); // encargo D: exige endpoint y CA

  // ---- 1.2: persistencia ----
  // Commit antes de confirmar: la red aceptada ya está en NVS.
  UpstreamConfig stored;
  CHECK(load_upstream(stored) == UpstreamLoad::Loaded);
  CHECK(!strcmp(stored.ssid, "LAB-EXAMPLE"));

  // Fallo de commit: resource_error, sin pedir STA y NVS conserva la anterior.
  fake_nvs::fail_commit = true;
  int calls = ctx.radio.upstream_calls;
  CHECK(is(command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"OTRA\",\"wifi_password\":\"\"}")
               .error,
           "resource_error"));
  fake_nvs::fail_commit = false;
  CHECK(ctx.radio.upstream_calls == calls);
  CHECK(load_upstream(stored) == UpstreamLoad::Loaded);
  CHECK(!strcmp(stored.ssid, "LAB-EXAMPLE"));

  // El gestor rechaza la red nueva: se deshace el guardado.
  ctx.radio.accept = false;
  CHECK(is(command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"OTRA\",\"wifi_password\":\"\"}")
               .error,
           "resource_error"));
  ctx.radio.accept = true;
  CHECK(load_upstream(stored) == UpstreamLoad::Loaded);
  CHECK(!strcmp(stored.ssid, "LAB-EXAMPLE"));

  m.request_stop();
  CHECK(m.stopped());

  // Simula reinicio: un módulo nuevo restaura al entrar, pero NO conecta.
  {
    sanitizador::Sanitizador boot;
    CHECK(boot.init(ctx));
    calls = ctx.radio.upstream_calls;
    CHECK(boot.start());
    CHECK(ctx.radio.upstream_calls == calls); // restaurar no inicia STA
    CHECK(!strcmp(upstream_of(boot), "disconnected"));
    boot.tick(1000);
    CHECK(ctx.events == 0); // lectura correcta: ningún diagnóstico
    boot.request_stop();
  }

  // NVS corrupta: se informa system.status sin borrar nada.
  fake_nvs::corrupt();
  {
    sanitizador::Sanitizador boot;
    CHECK(boot.init(ctx));
    CHECK(boot.start());
    boot.tick(1000);
    boot.request_stop();
  }
  CHECK(ctx.events == 1);
  CHECK(!strcmp(ctx.last_event, "system.status"));
  CHECK(!strcmp(ctx.last_details,
                "{\"status_code\":\"resource_error\",\"resource\":\"system\"}"));
  CHECK(load_upstream(stored) == UpstreamLoad::Error); // no se formateó

  // Sin configuración previa y el gestor rechaza: se borra lo recién guardado.
  fake_nvs::reset();
  {
    sanitizador::Sanitizador boot;
    CHECK(boot.init(ctx));
    CHECK(boot.start());
    ctx.radio.accept = false;
    CHECK(is(command(boot, "sanitizador.configure_upstream", Lab).error,
             "resource_error"));
    ctx.radio.accept = true;
    CHECK(load_upstream(stored) == UpstreamLoad::Missing);
    boot.request_stop();
  }
  CHECK(m.start());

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
