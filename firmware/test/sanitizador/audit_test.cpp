// Prueba de host de la tarea 1.3: clasificación de respuestas y errores con
// fixtures focalizados, y ciclo del trabajo asíncrono (job, timeout de
// conexión, cancelación). No acredita red, TLS ni hardware reales.
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include "audit_stub.hpp"
#include "../../SentinelNode/src/sanitizador/include/certificate_time.hpp"
#include "stubs/nvs.h"
#include <cstdio>
#include <cstring>
#include <string>
using namespace sentinel;
using namespace sentinel::sanitizador;
using K = HttpOutcome::Kind;

static int failures = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);         \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

static bool is(const AuditCheck &c, CheckStatus s, uint16_t ev, bool has_ms) {
  return c.status == s && c.evidence == ev && (c.response_ms >= 0) == has_ms;
}
static DnsOutcome dns(bool resolved, uint32_t ms, bool reserved = false) {
  DnsOutcome o;
  o.ran = true;
  o.resolved = resolved;
  o.elapsed_ms = ms;
  o.reserved_address = reserved;
  return o;
}
static HttpOutcome http(K kind, int status = 0, uint32_t ms = 40,
                        size_t body = 0) {
  HttpOutcome o;
  o.kind = kind;
  o.status = status;
  o.elapsed_ms = ms;
  o.body_bytes = body;
  return o;
}

// ---------------------------------------------------------------- contexto
struct FakeResources final : ModuleResources {
  int upstream_calls = 0;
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
  bool configure_upstream(const UpstreamConfig &) override {
    ++upstream_calls;
    return true;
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
  uint64_t now = 1000;
  int events = 0;
  std::string last_name, last_severity, last_details;
  uint64_t now_ms() const override { return now; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *n, const char *s, const char *d, bool) override {
    ++events;
    last_name = n;
    last_severity = s;
    last_details = d;
    return true;
  }
  bool publish_metrics(uint32_t, const char *) override { return true; }
};
static ModuleReply command(Module &m, const char *op, const char *args,
                           const char *id = "cmd-1") {
  ModuleReply r;
  auto a = cJSON_Parse(args);
  m.handle({op, a, id}, r);
  cJSON_Delete(a);
  return r;
}
static std::string field(const Module &m, const char *name) {
  ModuleSnapshot s;
  m.snapshot(s);
  auto j = cJSON_Parse(s.state);
  auto v = cJSON_GetObjectItemCaseSensitive(j, name);
  std::string out = cJSON_IsString(v) ? v->valuestring : cJSON_IsNull(v) ? "null" : "?";
  cJSON_Delete(j);
  return out;
}
static void save(const char *dir, const char *name, const std::string &text) {
  if (!dir)
    return;
  std::string path = std::string(dir) + "/" + name;
  if (auto f = std::fopen(path.c_str(), "w")) {
    std::fputs(text.c_str(), f);
    std::fclose(f);
  }
}
static const char *Targets =
    "{\"dns_name\":\"test.example\",\"https_url\":\"https://test.example/"
    "health\",\"portal_url\":\"http://portal.example/check\"}";

int main(int argc, char **argv) {
  // A plausible RTC after reset is insufficient. Bound both ends of every
  // presented certificate, including intermediate certificates.
  struct Date { int year, mon, day, hour, min, sec; };
  CertificateWindow window;
  const auto now = utc_stamp(true, 1767225600); // 2026-01-01 00:00:00 UTC
  CHECK(!window.valid(now));
  window.include(Date{2025,1,1,0,0,0}, Date{2027,1,1,0,0,0});
  CHECK(window.valid(now) && !window.valid(utc_stamp(false, 1767225600)));
  CHECK(!window.valid(utc_stamp(true, 0)));
  auto expired = window, future = window;
  expired.include(Date{2024,1,1,0,0,0}, Date{2025,12,31,23,59,59});
  future.include(Date{2026,1,1,0,0,1}, Date{2028,1,1,0,0,0});
  CHECK(!expired.valid(now) && !future.valid(now));
  window.include(Date{2026,1,1,0,0,0}, Date{2026,1,1,0,0,0});
  CHECK(window.valid(now));
  const char *out = argc > 1 ? argv[1] : nullptr;

  // ------------------------------------------------ clasificación DNS
  CHECK(is(classify_dns(dns(true, 12)), CheckStatus::Ok, DnsAnswer, true));
  CHECK(is(classify_dns(dns(true, 12, true)), CheckStatus::Warning,
           DnsAnswer | DnsMismatch, true));
  CHECK(is(classify_dns(dns(false, 5000)), CheckStatus::Failed, DnsTimeout,
           false));
  CHECK(is(classify_dns(dns(false, 30)), CheckStatus::Failed, DnsMismatch,
           true));
  CHECK(is(classify_dns(dns(true, 6000)), CheckStatus::Failed, DnsTimeout,
           false)); // respuesta tardía = timeout
  CHECK(is(classify_dns(DnsOutcome{}), CheckStatus::Inconclusive, NotRun,
           false));

  // ------------------------------------------------ clasificación HTTPS
  CHECK(is(classify_https(http(K::Response, 200)), CheckStatus::Ok,
           HttpsValid, true));
  CHECK(is(classify_https(http(K::Response, 301)), CheckStatus::Ok,
           HttpsValid, true));
  CHECK(is(classify_https(http(K::Response, 503)), CheckStatus::Warning,
           HttpsValid, true));
  CHECK(is(classify_https(http(K::TlsError)), CheckStatus::Failed, TlsInvalid,
           true));
  CHECK(is(classify_https(http(K::Timeout)), CheckStatus::Failed,
           HttpsTimeout, false));
  CHECK(is(classify_https(http(K::ConnectError)), CheckStatus::Failed,
           HttpsTimeout, false));
  // Sin memoria para TLS: fallo local, nunca tls_invalid.
  CHECK(is(classify_https(http(K::ResourceError)), CheckStatus::Inconclusive,
           NotRun, false));
  CHECK(is(classify_portal(http(K::ResourceError)), CheckStatus::Inconclusive,
           NotRun, false));
  // Reloj desconocido: nunca ok ni https_valid.
  CHECK(is(classify_https(http(K::ClockUnknown)), CheckStatus::Inconclusive,
           NotRun, false));

  // ------------------------------------------------ clasificación portal
  CHECK(is(classify_portal(http(K::Response, 204)), CheckStatus::Ok,
           PortalClear, true));
  CHECK(classify_portal(http(K::Response, 200, 40, 0)).status ==
        CheckStatus::Ok);
  CHECK(is(classify_portal(http(K::Response, 302)), CheckStatus::Warning,
           PortalRedirect, true));
  CHECK(is(classify_portal(http(K::Response, 200, 40, 120)),
           CheckStatus::Warning, PortalContentMismatch, true));
  CHECK(is(classify_portal(http(K::Timeout)), CheckStatus::Inconclusive,
           PortalUnreachable, false));
  CHECK(is(classify_portal(http(K::TlsError)), CheckStatus::Warning,
           TlsInvalid, true));

  // ------------------------------------------------ conectividad
  auto ok_dns = classify_dns(dns(true, 12));
  auto ok_https = classify_https(http(K::Response, 200));
  auto ok_portal = classify_portal(http(K::Response, 204));
  CHECK(!strcmp(summarize_connectivity(ok_dns, ok_https, ok_portal), "online"));
  CHECK(!strcmp(summarize_connectivity(
                    ok_dns, ok_https, classify_portal(http(K::Response, 302))),
                "limited"));
  CHECK(!strcmp(summarize_connectivity(classify_dns(dns(false, 5000)),
                                       classify_https(http(K::Timeout)),
                                       classify_portal(http(K::Timeout))),
                "offline"));

  // ------------------------------------------------ argumentos
  {
    AuditTargets t;
    auto a = cJSON_Parse(Targets);
    CHECK(parse_audit_targets(a, t));
    cJSON_Delete(a);
    a = cJSON_Parse("{\"dns_name\":\"x\",\"https_url\":\"http://plain\","
                    "\"portal_url\":\"http://p\"}");
    CHECK(!parse_audit_targets(a, t)); // https_url debe ser https://
    cJSON_Delete(a);
    a = cJSON_Parse("{\"dns_name\":\"x\",\"https_url\":\"https://u@h\","
                    "\"portal_url\":\"http://p\"}");
    CHECK(!parse_audit_targets(a, t)); // sin credenciales embebidas
    cJSON_Delete(a);
  }

  // ------------------------------------------------ ciclo del trabajo
  fake_nvs::reset();
  FakeContext ctx;
  Sanitizador m;
  CHECK(m.init(ctx));
  CHECK(m.start());

  // Sin red configurada: rechazo explícito, sin job.
  auto r = command(m, "sanitizador.audit", Targets);
  CHECK(r.error && !strcmp(r.error, "upstream_unavailable"));
  CHECK(!r.job);

  CHECK(!command(m, "sanitizador.configure_upstream",
                 "{\"ssid\":\"LAB-EXAMPLE\",\"wifi_password\":\"example-only\"}")
             .error);
  int sta_calls = ctx.radio.upstream_calls;

  // Auditoría: applied como job; espera la conexión STA (sin AP).
  audit_stub::dns = dns(true, 12);
  audit_stub::https = http(K::Response, 200, 30);
  audit_stub::portal = http(K::TlsError, 0, 18); // portal HTTPS alterado
  r = command(m, "sanitizador.audit", Targets, "audit-job-1");
  CHECK(!r.error && r.job);
  CHECK(field(m, "audit_status") == "running");
  CHECK(field(m, "audit_job_id") == "audit-job-1");
  CHECK(field(m, "gateway_status") == "stopped"); // nunca afirma protección
  CHECK(!strcmp(command(m, "sanitizador.audit", Targets, "audit-job-2").error,
                "busy"));
  CHECK(!strcmp(command(m, "sanitizador.configure_upstream",
                        "{\"ssid\":\"OTRA\",\"wifi_password\":\"\"}")
                    .error,
                "busy"));

  // Resultado consultado antes de terminar: null.
  r = command(m, "sanitizador.audit_result", "{\"job_id\":\"audit-job-1\"}");
  CHECK(!r.error && std::string(r.result) ==
                        "{\"kind\":\"sanitizador.audit\",\"audit\":null}");

  // Llega IP → corre el worker → resultado y evento.
  ctx.radio.push(RadioEvent::Kind::GotIp);
  m.tick(ctx.now);
  CHECK(audit_stub::runs == 1);
  m.tick(ctx.now);
  CHECK(field(m, "audit_status") == "complete");
  CHECK(ctx.events == 1 && ctx.last_name == "sanitizador.audit");
  CHECK(ctx.last_severity == "warning");
  save(out, "audit_event.json", ctx.last_details);
  r = command(m, "sanitizador.audit_result", "{\"job_id\":\"audit-job-1\"}");
  CHECK(!r.error && std::strstr(r.result, "\"tls_invalid\""));
  CHECK(!std::strstr(r.result, "example-only")); // sin secretos
  save(out, "audit_result.json", r.result);
  r = command(m, "sanitizador.audit_result", "{\"job_id\":\"otro\"}");
  CHECK(std::string(r.result) ==
        "{\"kind\":\"sanitizador.audit\",\"audit\":null}");
  CHECK(ctx.radio.upstream_calls == sta_calls); // ya conectando: no repite

  // Sin memoria para TLS: resultado sin culpar al destino + system.status.
  audit_stub::https = http(K::ResourceError);
  audit_stub::portal = http(K::Response, 204, 20);
  r = command(m, "sanitizador.audit", Targets, "audit-job-mem");
  CHECK(!r.error && r.job);
  m.tick(ctx.now); // enlace ya conectado: el worker corre en el mismo tick
  m.tick(ctx.now);
  r = command(m, "sanitizador.audit_result", "{\"job_id\":\"audit-job-mem\"}");
  CHECK(!std::strstr(r.result, "tls_invalid"));
  CHECK(ctx.last_name == "system.status" &&
        std::strstr(ctx.last_details.c_str(), "resource_error"));
  audit_stub::https = http(K::Response, 200, 30);

  // Timeout de conexión: resultado no_upstream.
  ctx.radio.push(RadioEvent::Kind::Disconnected);
  m.tick(ctx.now);
  // Fuerza un enlace caído (el gestor reintenta, pero nunca obtiene IP).
  m.request_stop();
  CHECK(m.start());
  r = command(m, "sanitizador.audit", Targets, "audit-job-3");
  CHECK(!r.error && r.job);
  ctx.now += AuditConnectTimeoutMs;
  m.tick(ctx.now);
  m.tick(ctx.now);
  CHECK(field(m, "audit_status") == "complete");
  CHECK(std::strstr(ctx.last_details.c_str(), "\"no_upstream\"") &&
        std::strstr(ctx.last_details.c_str(), "\"offline\""));
  save(out, "audit_no_upstream.json", ctx.last_details);

  // Cancelación: salir del modo con la tarea en curso.
  audit_stub::defer = true;
  r = command(m, "sanitizador.audit", Targets, "audit-job-4");
  CHECK(!r.error);
  ctx.radio.push(RadioEvent::Kind::GotIp);
  m.tick(ctx.now);
  CHECK(field(m, "audit_status") == "running");
  int events = ctx.events;
  m.request_stop();
  CHECK(!m.stopped());  // espera a que la tarea suelte sus recursos
  CHECK(!m.start());    // no se reentra con la tarea viva
  audit_stub::finish_deferred();
  CHECK(m.stopped());
  m.tick(ctx.now);
  CHECK(ctx.events == events); // un trabajo cancelado no publica resultado
  audit_stub::defer = false;
  CHECK(m.start());
  CHECK(field(m, "audit_status") == "idle");

  std::puts(failures ? "sanitizador audit_test: FAIL"
                     : "sanitizador audit_test: PASS");
  return failures ? 1 : 0;
}
