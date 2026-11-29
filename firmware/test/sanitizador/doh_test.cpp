// Prueba de host del encargo D (DoH): validación de endpoint/CA, persistencia,
// salud con reintentos 1–30 s, cola de trabajos, integración con el motor DNS
// y estado de protección del módulo. No acredita TLS, red ni placa.
#include "../../SentinelNode/src/sanitizador/include/doh_store.hpp"
#include "../../SentinelNode/src/sanitizador/include/gateway.hpp"
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include "dns_server_stub.hpp"
#include "audit_stub.hpp"
#include "doh_transport_stub.hpp"
#include "stubs/nvs.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace sentinel;
using namespace sentinel::sanitizador;
namespace fake_nvs {
extern bool fail_commit, fail_open;
void reset();
void corrupt();
} // namespace fake_nvs

static int failures = 0;
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c);         \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

static const char *Ca = "-----BEGIN CERTIFICATE-----\nEXAMPLE-ONLY\n"
                        "-----END CERTIFICATE-----\n";
using Bytes = std::vector<uint8_t>;
static void put16(Bytes &b, uint16_t v) {
  b.push_back(uint8_t(v >> 8));
  b.push_back(uint8_t(v));
}
static void name(Bytes &b, const char *n) {
  while (*n) {
    const char *dot = strchr(n, '.');
    size_t len = dot ? size_t(dot - n) : strlen(n);
    b.push_back(uint8_t(len));
    b.insert(b.end(), n, n + len);
    n += len + (dot ? 1 : 0);
  }
  b.push_back(0);
}
static Bytes query(uint16_t id, const char *qname) {
  Bytes b;
  put16(b, id);
  put16(b, 0x0100);
  put16(b, 1);
  put16(b, 0);
  put16(b, 0);
  put16(b, 0);
  name(b, qname);
  put16(b, 1);
  put16(b, 1);
  return b;
}
static Bytes answer(const char *qname, uint32_t ttl) {
  Bytes b;
  put16(b, 0);
  put16(b, 0x8180);
  put16(b, 1);
  put16(b, 1);
  put16(b, 0);
  put16(b, 0);
  name(b, qname);
  put16(b, 1);
  put16(b, 1);
  put16(b, 0xC00C);
  put16(b, 1);
  put16(b, 1);
  put16(b, uint16_t(ttl >> 16));
  put16(b, uint16_t(ttl));
  put16(b, 4);
  b.insert(b.end(), {192, 0, 2, 7});
  return b;
}
static uint16_t id_of(const uint8_t *p) { return uint16_t(p[0] << 8 | p[1]); }
static uint8_t rcode_of(const uint8_t *p) { return p[3] & 0x0F; }

static DohConfig config(const char *endpoint) {
  DohConfig c;
  strcpy(c.endpoint, endpoint);
  strcpy(c.ca, Ca);
  return c;
}
static void save(const char *dir, const char *file, const std::string &text) {
  if (!dir)
    return;
  std::string path = std::string(dir) + "/" + file;
  if (FILE *f = fopen(path.c_str(), "w")) {
    fputs(text.c_str(), f);
    fclose(f);
  }
}

// ---- Contexto mínimo ----
struct FakeResources final : ModuleResources {
  RadioEvent queue[16];
  size_t head = 0, tail = 0;
  void push(RadioEvent e) {
    queue[tail] = e;
    tail = (tail + 1) % 16;
  }
  bool set_channel(uint8_t) override { return false; }
  bool scan_passive() override { return false; }
  size_t scan_results(ScanNetwork *, size_t) override { return 0; }
  bool capture(bool) override { return false; }
  bool configure_upstream(const UpstreamConfig &) override { return true; }
  bool configure_ap(const ApConfig &) override { return true; }
  bool napt(bool) override { return true; }
  bool stop_ap() override { return true; }
  esp_netif_obj *sta_netif() const override { return nullptr; }
  esp_netif_obj *ap_netif() const override { return nullptr; }
  bool poll(RadioEvent &e) override {
    if (head == tail)
      return false;
    e = queue[head];
    head = (head + 1) % 16;
    return true;
  }
  uint64_t dropped() const override { return 0; }
};
struct FakeContext final : ModuleContext {
  uint32_t clock_revision = 1;
  uint32_t utc_revision() const override { return clock_revision; }
  FakeResources radio;
  uint64_t now = 1000;
  std::vector<std::string> events, details;
  uint64_t now_ms() const override { return now; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *n, const char *, const char *d, bool) override {
    events.push_back(n);
    details.push_back(d);
    return true;
  }
  bool publish_metrics(uint32_t, const char *) override { return true; }
};
static ModuleReply command(Module &m, const char *op, const std::string &args) {
  ModuleReply r;
  auto a = cJSON_Parse(args.c_str());
  m.handle({op, a, "cmd-doh"}, r);
  cJSON_Delete(a);
  return r;
}
static bool is(const ModuleReply &r, const char *e) {
  return r.error && !strcmp(r.error, e);
}
static std::string field(const Module &m, const char *a,
                         const char *b = nullptr) {
  ModuleSnapshot s;
  m.snapshot(s);
  auto j = cJSON_Parse(s.state);
  auto v = cJSON_GetObjectItemCaseSensitive(j, a);
  if (b)
    v = cJSON_GetObjectItemCaseSensitive(v, b);
  std::string out = cJSON_IsString(v) ? v->valuestring : "";
  cJSON_Delete(j);
  return out;
}
static std::string doh_args(const char *endpoint, const char *ca = Ca) {
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "endpoint", endpoint);
  cJSON_AddStringToObject(j, "ca_certificate", ca);
  char *t = cJSON_PrintUnformatted(j);
  std::string s = t;
  cJSON_free(t);
  cJSON_Delete(j);
  return s;
}
static bool has_status(const FakeContext &c, const char *code) {
  for (size_t i = 0; i < c.events.size(); ++i)
    if (c.events[i] == "system.status" &&
        c.details[i].find(std::string("\"") + code + "\"") != std::string::npos &&
        c.details[i].find("\"doh\"") != std::string::npos)
      return true;
  return false;
}

int main(int argc, char **argv) {
  const char *out = argc > 1 ? argv[1] : nullptr;
  uint8_t buf[DnsMaxResponse + 64];
  using doh_transport_stub::now;

  // ================================================= 1.1 configuración
  CHECK(doh_endpoint_valid("https://dns.example/dns-query"));
  CHECK(doh_endpoint_valid("https://192.0.2.10/dns-query"));
  CHECK(doh_endpoint_valid("https://[2001:db8::1]:8443/dns-query"));
  CHECK(doh_endpoint_valid("https://resolver.example:443"));
  CHECK(!doh_endpoint_valid("http://dns.example/dns-query")); // sin TLS
  CHECK(!doh_endpoint_valid("https://user:pw@dns.example/q")); // credenciales
  CHECK(!doh_endpoint_valid("https://dns.example/q?dns=AAAB")); // query
  CHECK(!doh_endpoint_valid("https://dns.example/q#frag"));
  CHECK(!doh_endpoint_valid("https://dns.example:0/q"));
  CHECK(!doh_endpoint_valid("https://dns.example:70000/q"));
  CHECK(!doh_endpoint_valid("https:///q"));
  CHECK(!doh_endpoint_valid("https://dns example/q"));
  CHECK(!doh_endpoint_valid("https://-bad.example/q"));
  std::string long_url = "https://dns.example/" + std::string(240, 'a');
  CHECK(!doh_endpoint_valid(long_url.c_str())); // > 256
  CHECK(doh_ca_valid(Ca));
  CHECK(!doh_ca_valid("no es un certificado"));
  std::string big_ca = std::string(Ca) + std::string(1600, 'A');
  CHECK(!doh_ca_valid(big_ca.c_str())); // > 1536
  doh_transport_stub::ca_ok = false; // mbedTLS no la analiza
  CHECK(!doh_ca_valid(Ca));
  doh_transport_stub::ca_ok = true;
  CHECK(doh_content_type_ok("application/dns-message"));
  CHECK(doh_content_type_ok("Application/DNS-Message; charset=binary"));
  CHECK(!doh_content_type_ok("application/json"));
  CHECK(!doh_content_type_ok("application/dns-messagex"));
  CHECK(!doh_content_type_ok(nullptr));

  // Persistencia: commit antes de confirmar, fallo conserva, corrupción.
  fake_nvs::reset();
  DohConfig loaded;
  CHECK(load_doh(loaded) == DohLoad::Missing);
  CHECK(save_doh(config("https://dns.example/dns-query")));
  CHECK(load_doh(loaded) == DohLoad::Loaded &&
        !strcmp(loaded.endpoint, "https://dns.example/dns-query") &&
        !strcmp(loaded.ca, Ca));
  fake_nvs::fail_commit = true;
  CHECK(!save_doh(config("https://other.example/dns-query")));
  fake_nvs::fail_commit = false;
  CHECK(load_doh(loaded) == DohLoad::Loaded &&
        !strcmp(loaded.endpoint, "https://dns.example/dns-query"));
  CHECK(!save_doh(config("http://plain.example/"))); // inválido: no se guarda
  fake_nvs::corrupt();
  CHECK(load_doh(loaded) == DohLoad::Error);

  // ================================================= 1.2/1.3 salud y cola
  {
    DohCore core;
    uint8_t q[32];
    size_t qn = doh_probe_query(q, sizeof(q));
    CHECK(qn == 17);
    CHECK(!core.ready() && !core.submit(300, q, qn)); // sin configurar
    core.configure(config("https://dns.example/dns-query"));
    CHECK(!core.ready()); // configurado pero sin pasarela
    core.start();
    CHECK(core.ready() && core.health() == DohCore::Health::Starting);
    CHECK(!core.submit(DohCore::ProbeTicket, q, qn)); // ticket reservado
    int wakes = doh_transport_stub::wakes;
    CHECK(core.submit(300, q, qn) && doh_transport_stub::wakes == wakes + 1);
    // Sondeo al arrancar, sin duplicados.
    core.tick();
    core.tick();
    DohCore::Job job;
    DohConfig cfg;
    uint32_t gen = 0;
    int probes = 0, jobs = 0;
    while (core.take(job, cfg, gen)) {
      probes += job.probe;
      jobs += !job.probe;
      CHECK(!strcmp(cfg.endpoint, "https://dns.example/dns-query") && gen);
    }
    CHECK(probes == 1 && jobs == 1);
    // Cola acotada: 5 trabajos como máximo.
    for (uint32_t t = 0; t < DohCore::QueueSize; ++t)
      CHECK(core.submit(400 + t, q, qn));
    CHECK(!core.submit(500, q, qn));
    // Fallo: degradado, espera 1 s, luego 2, 4… hasta 30 s.
    job.probe = true;
    core.finish(job, UpstreamStatus::TlsError, now);
    CHECK(core.health() == DohCore::Health::Error && !core.ready());
    bool healthy = true;
    CHECK(core.take_transition(healthy) && !healthy);
    CHECK(!core.take_transition(healthy)); // sin cambios nuevos
    now += 999;
    CHECK(!core.ready());
    now += 1;
    CHECK(core.ready());
    core.finish(job, UpstreamStatus::Timeout, now);
    CHECK(!core.ready() && core.retry_ms() == 4000);
    for (int i = 0; i < 6; ++i)
      core.finish(job, UpstreamStatus::Unavailable, now);
    CHECK(core.retry_ms() == DohMaxRetryMs);
    now += DohMaxRetryMs;
    core.tick(); // sondeo tras la espera
    core.stop();
    CHECK(!core.take(job, cfg, gen) && !core.ready()); // stop vacía la cola
    core.start();
    CHECK(!core.finish(job, UpstreamStatus::Ok, now));
    CHECK(core.health() == DohCore::Health::Starting);
    core.tick();
    CHECK(core.take(job, cfg, gen) && job.probe);
    CHECK(core.finish(job, UpstreamStatus::Ok, now));
    CHECK(core.health() == DohCore::Health::Running &&
          core.retry_ms() == DohMinRetryMs && core.ready());
    // Reconfigurar: generación nueva para recrear el cliente TLS.
    uint32_t old = gen;
    core.configure(config("https://dns2.example/dns-query"));
    core.submit(600, q, qn);
    CHECK(core.take(job, cfg, gen) && gen != old &&
          !strcmp(cfg.endpoint, "https://dns2.example/dns-query") &&
          core.health() == DohCore::Health::Starting);
  }

  // ================================================= motor + DoH
  {
    DnsEngine engine;
    DohCore core;
    engine.set_resolver(&core);
    core.configure(config("https://dns.example/dns-query"));
    core.start();
    const uint32_t client = 0x0232A8C0;
    size_t len = 0;
    auto q = query(0x1111, "www.example.com");
    CHECK(engine.query(q.data(), q.size(), client, 5, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Pending);
    DohCore::Job job;
    DohConfig cfg;
    uint32_t gen;
    CHECK(core.take(job, cfg, gen) && !job.probe && id_of(job.query) == 0);
    auto resp = answer("www.example.com", 300);
    core.finish(job, UpstreamStatus::Ok, now + 25);
    DnsEngine::Delivery d;
    CHECK(engine.complete(job.ticket, UpstreamStatus::Ok, resp.data(),
                          resp.size(), now + 25, buf, sizeof(buf), d) &&
          id_of(buf) == 0x1111 && rcode_of(buf) == 0 && d.transport == 5);
    // DoH caído (certificado inválido): SERVFAIL; en la espera, SERVFAIL
    // inmediato sin intentar nada en claro.
    auto q2 = query(0x2222, "other.example");
    engine.query(q2.data(), q2.size(), client, 6, false, now, buf, sizeof(buf),
                 len);
    CHECK(core.take(job, cfg, gen));
    core.finish(job, UpstreamStatus::TlsError, now);
    CHECK(engine.complete(job.ticket, UpstreamStatus::TlsError, nullptr, 0,
                          now, buf, sizeof(buf), d) &&
          rcode_of(buf) == RcodeServFail);
    auto q3 = query(0x3333, "third.example");
    CHECK(engine.query(q3.data(), q3.size(), client, 7, false, now + 10, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == RcodeServFail && !core.take(job, cfg, gen));
    // La caché sigue sirviendo lo ya resuelto por DoH.
    auto q4 = query(0x4444, "www.example.com");
    CHECK(engine.query(q4.data(), q4.size(), client, 8, false, now + 20, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == 0 && id_of(buf) == 0x4444);
  }

  // ================================================= módulo y protección
  {
    fake_nvs::reset();
    FakeContext ctx;
    Sanitizador m;
    CHECK(m.init(ctx) && m.start());
    CHECK(field(m, "doh", "status") == "stopped");
    CHECK(is(command(m, "sanitizador.configure_doh",
                     doh_args("http://dns.example/dns-query")),
             "invalid_args"));
    CHECK(is(command(m, "sanitizador.configure_doh",
                     doh_args("https://dns.example/q?x=1")),
             "invalid_args"));
    CHECK(is(command(m, "sanitizador.configure_doh",
                     doh_args("https://dns.example/dns-query", "PEM?")),
             "invalid_args"));
    fake_nvs::fail_commit = true;
    CHECK(is(command(m, "sanitizador.configure_doh",
                     doh_args("https://dns.example/dns-query")),
             "resource_error"));
    fake_nvs::fail_commit = false;
    auto r = command(m, "sanitizador.configure_doh",
                     doh_args("https://dns.example/dns-query"));
    CHECK(!r.error && !r.result[0]); // applied, result null
    DohConfig stored;
    CHECK(load_doh(stored) == DohLoad::Loaded);
    // Reinicio: se recupera sin conectar ni arrancar trabajadores.
    {
      FakeContext ctx2;
      Sanitizador again;
      int starts = doh_transport_stub::starts;
      CHECK(again.init(ctx2) && again.start());
      CHECK(doh_transport_stub::starts == starts &&
            field(again, "doh", "status") == "stopped");
    }
    // Pasarela completa: AP, upstream, NAT, DNS y DoH.
    CHECK(!command(m, "sanitizador.configure_ap",
                   "{\"ssid\":\"Sentinel_Secure\",\"wifi_password\":"
                   "\"example-only-key\",\"ipv4\":\"192.168.50.1\","
                   "\"netmask\":\"255.255.255.0\"}")
               .error);
    CHECK(!command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"LAB\",\"wifi_password\":\"example-only\"}")
               .error);
    CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
    CHECK(doh_transport_stub::alive && doh_transport_stub::core);
    CHECK(field(m, "doh", "status") == "starting");
    RadioEvent up;
    up.kind = RadioEvent::Kind::GotIp;
    strcpy(up.upstream_ssid, "LAB");
    parse_ipv4("192.168.1.20", up.ipv4);
    parse_ipv4("255.255.255.0", up.netmask);
    ctx.radio.push(up);
    m.tick(ctx.now);
    // NAT y DNS en marcha, DoH aún sin confirmar: no se anuncia protegida.
    CHECK(field(m, "gateway_status") == "degraded");
    // El sondeo DoH acredita únicamente el resolvedor.
    DohCore &core = *doh_transport_stub::core;
    DohCore::Job job;
    DohConfig cfg;
    uint32_t gen;
    CHECK(core.take(job, cfg, gen) && job.probe);
    core.finish(job, UpstreamStatus::Ok, now);
    CHECK(field(m, "gateway_status") == "degraded");
    const char *targets = R"({"dns_name":"lab.example","https_url":"https://lab.example/","portal_url":"http://lab.example/"})";
    audit_stub::dns = {true, true, false, 10};
    audit_stub::https.kind = audit_stub::portal.kind = HttpOutcome::Kind::Response;
    audit_stub::https.status = 200;
    audit_stub::portal.status = 302;
    CHECK(command(m, "sanitizador.audit", targets).job);
    m.tick(ctx.now);
    CHECK(field(m, "audit_status") == "complete" && field(m, "gateway_status") == "degraded");
    audit_stub::portal.status = 204;
    CHECK(command(m, "sanitizador.audit", targets).job);
    m.tick(ctx.now);
    CHECK(field(m, "doh", "status") == "running" &&
          field(m, "gateway_status") == "running");
    {
      ModuleSnapshot s;
      m.snapshot(s);
      save(out, "state_protected.json", s.state);
    }
    ++ctx.clock_revision;
    CHECK(field(m, "gateway_status") == "degraded");
    m.tick(ctx.now);
    CHECK(command(m, "sanitizador.audit", targets).job);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "running");
    // Consulta de cliente por la ruta completa: DNS → DoH → respuesta.
    size_t len = 0;
    auto q = query(0x5151, "www.example.com");
    CHECK(dns_server_stub::engine->query(q.data(), q.size(), 0x0232A8C0, 3,
                                         false, now, buf, sizeof(buf), len) ==
          DnsEngine::Result::Pending);
    CHECK(core.take(job, cfg, gen) && !job.probe);
    auto resp = answer("www.example.com", 60);
    core.finish(job, UpstreamStatus::Ok, now);
    DnsEngine::Delivery d;
    CHECK(dns_server_stub::engine->complete(job.ticket, UpstreamStatus::Ok,
                                            resp.data(), resp.size(), now + 30,
                                            buf, sizeof(buf), d) &&
          id_of(buf) == 0x5151);
    // Corte del DoH: degradada, evento de fallo; recuperación visible.
    core.finish(job, UpstreamStatus::Timeout, now);
    m.tick(ctx.now);
    CHECK(field(m, "doh", "status") == "error" &&
          field(m, "gateway_status") == "degraded");
    CHECK(has_status(ctx, "upstream_unavailable"));
    {
      ModuleSnapshot s;
      m.snapshot(s);
      save(out, "state_doh_error.json", s.state);
    }
    now += DohMinRetryMs;
    ctx.now += DohMinRetryMs;
    m.tick(ctx.now); // sondeo tras la espera
    CHECK(core.take(job, cfg, gen) && job.probe);
    core.finish(job, UpstreamStatus::Ok, now);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "running" &&
          has_status(ctx, "recovered"));
    ++up.gateway;
    ctx.radio.push(up);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "degraded");
    CHECK(command(m, "sanitizador.audit", targets).job);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "running");
    // Upstream caído: aunque DoH esté sano, no se anuncia protegida.
    RadioEvent down;
    down.kind = RadioEvent::Kind::Disconnected;
    ctx.radio.push(down);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "degraded");
    RadioEvent wrong = up;
    strcpy(wrong.upstream_ssid, "OTRA");
    ctx.radio.push(wrong);
    m.tick(ctx.now);
    CHECK(field(m, "upstream") != "connected");
    ctx.radio.push(up);
    m.tick(ctx.now);
    CHECK(field(m, "upstream") == "connected" && field(m, "gateway_status") == "degraded");
    CHECK(command(m, "sanitizador.audit", targets).job);
    ctx.radio.push(down);
    ctx.radio.push(up);
    m.tick(ctx.now);
    CHECK(field(m, "gateway_status") == "degraded" && field(m, "audit_status") == "error");
    // Reconfigurar DoH con la pasarela en marcha: vuelve a "starting".
    CHECK(!command(m, "sanitizador.configure_doh",
                   doh_args("https://dns2.example/dns-query"))
               .error);
    CHECK(field(m, "doh", "status") == "starting");
    // Parada: trabajadores TLS liberados.
    CHECK(!command(m, "sanitizador.gateway_stop", "{}").error);
    CHECK(!doh_transport_stub::alive && field(m, "doh", "status") == "stopped");
    CHECK(command(m, "sanitizador.audit", targets).job);
    m.tick(ctx.now);
    CHECK(field(m, "audit_status") == "complete");
    CHECK(!command(m, "sanitizador.configure_upstream",
                   R"({"ssid":"LAB-2","wifi_password":"example-only"})").error);
    CHECK(field(m, "audit_status") == "idle");
    ctx.radio.push(up); // evento atrasado de LAB
    m.tick(ctx.now);
    CHECK(field(m, "upstream") == "connecting");
    strcpy(up.upstream_ssid, "LAB-2");
    ctx.radio.push(up);
    m.tick(ctx.now);
    CHECK(field(m, "upstream") == "connected");
    // Los dobles mantienen viva primero la tarea DNS y luego la tarea TLS.
    dns_server_stub::alive = true;
    doh_transport_stub::alive = true;
    int starts = dns_server_stub::starts;
    CHECK(is(command(m, "sanitizador.gateway_start", "{}"), "busy"));
    dns_server_stub::alive = false;
    CHECK(is(command(m, "sanitizador.gateway_start", "{}"), "busy"));
    CHECK(dns_server_stub::starts == starts);
    doh_transport_stub::alive = false;
    CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
    CHECK(dns_server_stub::running && doh_transport_stub::alive);
    CHECK(!command(m, "sanitizador.gateway_stop", "{}").error);
    dns_server_stub::start_ok = doh_transport_stub::start_ok = false;
    CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
    m.tick(ctx.now);
    CHECK(field(m, "dns", "status") == "error" && field(m, "doh", "status") == "error");
    CHECK(field(m, "gateway_status") == "degraded");
    CHECK(!command(m, "sanitizador.gateway_stop", "{}").error);
    dns_server_stub::start_ok = doh_transport_stub::start_ok = true;
    dns_server_stub::bind_pending = true;
    CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
    CHECK(field(m, "dns", "status") == "starting");
    dns_server_stub::running = true;
    m.tick(ctx.now);
    CHECK(field(m, "dns", "status") == "running");
    dns_server_stub::running = dns_server_stub::alive = false;
    m.tick(ctx.now);
    CHECK(field(m, "dns", "status") == "error");
    dns_server_stub::bind_pending = false;
    m.request_stop();
    CHECK(m.stopped());
  }

  std::printf("sanitizador doh_test: %s\n", failures ? "FAIL" : "PASS");
  return failures ? 1 : 0;
}
