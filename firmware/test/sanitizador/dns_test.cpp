// Prueba de host del encargo C (DNS local): parser y límites, reglas con
// precedencia y persistencia, caché TTL, motor sin DNS plano, órdenes BLE.
// No acredita sockets, clientes reales del AP ni resolución upstream.
#include "../../SentinelNode/src/sanitizador/include/dns_engine.hpp"
#include "../../SentinelNode/src/sanitizador/include/rules_store.hpp"
#include "../../SentinelNode/src/sanitizador/include/sanitizador.hpp"
#include "dns_server_stub.hpp"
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

using Bytes = std::vector<uint8_t>;
static void put16(Bytes &b, uint16_t v) {
  b.push_back(uint8_t(v >> 8));
  b.push_back(uint8_t(v));
}
static void put32(Bytes &b, uint32_t v) {
  put16(b, uint16_t(v >> 16));
  put16(b, uint16_t(v));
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
// Consulta de cliente; edns>0 añade una OPT con ese tamaño UDP.
static Bytes query(uint16_t id, const char *qname, uint16_t qtype = 1,
                   uint16_t edns = 0) {
  Bytes b;
  put16(b, id);
  put16(b, 0x0100); // RD
  put16(b, 1);
  put16(b, 0);
  put16(b, 0);
  put16(b, edns ? 1 : 0);
  name(b, qname);
  put16(b, qtype);
  put16(b, 1);
  if (edns) {
    b.push_back(0);
    put16(b, 41);
    put16(b, edns);
    put32(b, 0);
    put16(b, 0);
  }
  return b;
}
// Respuesta upstream con ID 0, `answers` registros A comprimidos y TTL.
static Bytes answer(const char *qname, uint32_t ttl, unsigned answers = 1,
                    uint8_t rcode = 0, uint16_t id = 0) {
  Bytes b;
  put16(b, id);
  put16(b, uint16_t(0x8180 | rcode));
  put16(b, 1);
  put16(b, uint16_t(answers));
  put16(b, 0);
  put16(b, 0);
  name(b, qname);
  put16(b, 1);
  put16(b, 1);
  for (unsigned i = 0; i < answers; ++i) {
    put16(b, 0xC00C); // puntero a la pregunta
    put16(b, 1);
    put16(b, 1);
    put32(b, ttl + i);
    put16(b, 4);
    b.insert(b.end(), {93, 184, 216, uint8_t(i)});
  }
  return b;
}
static uint16_t id_of(const uint8_t *p) { return uint16_t(p[0] << 8 | p[1]); }
static uint8_t rcode_of(const uint8_t *p) { return p[3] & 0x0F; }
static uint32_t first_ttl(const uint8_t *p, size_t len) {
  size_t off = 12;
  dns_skip_name(p, len, off);
  off += 4;
  dns_skip_name(p, len, off);
  off += 4;
  return uint32_t(p[off]) << 24 | uint32_t(p[off + 1]) << 16 |
         uint32_t(p[off + 2]) << 8 | p[off + 3];
}

struct FakeResolver final : Resolver {
  bool is_ready = true, accept = true;
  int submits = 0;
  uint32_t ticket = 0;
  Bytes last;
  bool ready() const override { return is_ready; }
  bool submit(uint32_t t, const uint8_t *q, size_t n) override {
    ++submits;
    ticket = t;
    last.assign(q, q + n);
    return accept;
  }
};

static Rule rule(const char *id, const char *domain, bool block, bool sub) {
  Rule r;
  strcpy(r.id, id);
  strcpy(r.domain, domain);
  r.block = block;
  r.subdomains = sub;
  return r;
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

// ---- Contexto mínimo para el módulo ----
struct FakeResources final : ModuleResources {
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
  bool poll(RadioEvent &) override { return false; }
  uint64_t dropped() const override { return 0; }
};
struct FakeContext final : ModuleContext {
  FakeResources radio;
  uint64_t now = 1000;
  std::vector<std::string> events, details, severities;
  std::string last_metrics;
  uint64_t now_ms() const override { return now; }
  ModuleResources &resources() override { return radio; }
  bool emit_event(const char *n, const char *s, const char *d, bool) override {
    events.push_back(n);
    severities.push_back(s);
    details.push_back(d);
    return true;
  }
  bool publish_metrics(uint32_t, const char *v) override {
    last_metrics = v;
    return true;
  }
};
static ModuleReply command(Module &m, const char *op, const char *args) {
  ModuleReply r;
  auto a = cJSON_Parse(args);
  m.handle({op, a, "cmd-dns"}, r);
  cJSON_Delete(a);
  return r;
}
static bool is(const ModuleReply &r, const char *e) {
  return r.error && !strcmp(r.error, e);
}
static std::string state(const Module &m) {
  ModuleSnapshot s;
  m.snapshot(s);
  return s.state;
}

int main(int argc, char **argv) {
  const char *out = argc > 1 ? argv[1] : nullptr;
  uint8_t buf[DnsMaxResponse + 64];

  // ================================================= 1.1 parser y límites
  {
    auto q = query(0x1234, "WWW.Example.COM", 28, 1232);
    DnsQuery p;
    CHECK(dns_parse_query(q.data(), q.size(), p) == DnsParse::Ok);
    CHECK(p.id == 0x1234 && !strcmp(p.question.name, "www.example.com") &&
          p.question.qtype == 28 && p.edns_udp == 1232 &&
          p.recursion_desired);
    // Truncada: cabecera incompleta se descarta; pregunta cortada → FORMERR.
    CHECK(dns_parse_query(q.data(), 11, p) == DnsParse::Short);
    CHECK(dns_parse_query(q.data(), q.size() - 13, p) == DnsParse::Malformed);
    // Respuesta recibida como consulta: no se contesta.
    auto r = answer("a.example", 60);
    CHECK(dns_parse_query(r.data(), r.size(), p) == DnsParse::NotQuery);
    // Dos preguntas, bytes sobrantes, TC, OPCODE != 0: rechazadas.
    auto two = query(1, "a.example");
    two[5] = 2;
    CHECK(dns_parse_query(two.data(), two.size(), p) == DnsParse::Malformed);
    auto extra = query(1, "a.example");
    extra.push_back(0);
    CHECK(dns_parse_query(extra.data(), extra.size(), p) ==
          DnsParse::Malformed);
    auto tc = query(1, "a.example");
    tc[2] |= 0x02;
    CHECK(dns_parse_query(tc.data(), tc.size(), p) == DnsParse::Malformed);
    auto op = query(1, "a.example");
    op[2] |= 0x10;
    CHECK(dns_parse_query(op.data(), op.size(), p) == DnsParse::Malformed);
    // Mayor que 1232 bytes: rechazada.
    Bytes big = query(1, "a.example");
    big.resize(DnsMaxQuery + 1);
    CHECK(dns_parse_query(big.data(), big.size(), p) == DnsParse::Malformed);
    // Ciclo de compresión: puntero a sí mismo y bucle entre dos punteros.
    Bytes loop = {0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0xC0, 12, 0, 1, 0, 1};
    CHECK(dns_parse_query(loop.data(), loop.size(), p) == DnsParse::Malformed);
    Bytes fwd = {0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                 0xC0, 14, 0xC0, 12, 0, 1, 0, 1};
    CHECK(dns_parse_query(fwd.data(), fwd.size(), p) == DnsParse::Malformed);
    // Etiqueta con punto o control: nombre ambiguo, rechazado.
    Bytes dot = query(1, "a.example");
    dot[13] = '.';
    CHECK(dns_parse_query(dot.data(), dot.size(), p) == DnsParse::Malformed);
    // Nombre de más de 255 octetos.
    std::string longname;
    for (int i = 0; i < 5; ++i)
      longname += std::string(60, 'a') + ".";
    longname += "com";
    auto lq = query(1, longname.c_str());
    CHECK(dns_parse_query(lq.data(), lq.size(), p) == DnsParse::Malformed);

    // Respuesta upstream: compresión hacia atrás válida, TTL mínimo.
    uint8_t rc = 9;
    uint32_t ttl = 0;
    auto good = answer("a.example", 300, 3);
    DnsQuestion want;
    strcpy(want.name, "a.example");
    want.qtype = want.qclass = 1;
    CHECK(dns_check_response(good.data(), good.size(), 0, want, rc, ttl) &&
          rc == 0 && ttl == 300);
    CHECK(!dns_check_response(good.data(), good.size(), 7, want, rc, ttl));
    DnsQuestion other = want;
    strcpy(other.name, "b.example"); // pregunta distinta
    CHECK(!dns_check_response(good.data(), good.size(), 0, other, rc, ttl));
    auto cut = good;
    cut.resize(cut.size() - 2); // RDATA cortada
    CHECK(!dns_check_response(cut.data(), cut.size(), 0, want, rc, ttl));
    CHECK(dns_contract_domain("a-b.example") && !dns_contract_domain("_x.y") &&
          !dns_contract_domain("-a.example") && !dns_contract_domain(""));
  }

  // ================================================= 1.2 reglas
  {
    RuleSet rs;
    CHECK(rs.put(rule("r1", "bad.example", true, true)) == RuleSet::Put::Added);
    CHECK(rs.put(rule("r2", "ok.bad.example", false, false)) ==
          RuleSet::Put::Added);
    CHECK(rs.put(rule("r3", "exact.example", true, false)) ==
          RuleSet::Put::Added);
    CHECK(rs.match("bad.example") == RuleAction::Block);
    CHECK(rs.match("x.y.bad.example") == RuleAction::Block);
    CHECK(rs.match("ok.bad.example") == RuleAction::Allow); // excepción allow
    CHECK(rs.match("x.ok.bad.example") == RuleAction::Block); // allow exacto
    CHECK(rs.match("evil-bad.example") == RuleAction::None); // sin frontera
    CHECK(rs.match("notbad.example") == RuleAction::None);
    CHECK(rs.match("exact.example") == RuleAction::Block);
    CHECK(rs.match("www.exact.example") == RuleAction::None);
    // Empate en el mismo dominio: gana allow explícito.
    CHECK(rs.put(rule("r4", "tie.example", true, true)) == RuleSet::Put::Added);
    CHECK(rs.put(rule("r5", "tie.example", false, false)) ==
          RuleSet::Put::Added);
    CHECK(rs.match("tie.example") == RuleAction::Allow);
    CHECK(rs.match("a.tie.example") == RuleAction::Block);
    // Mismo rule_id reemplaza; inválidos rechazados.
    CHECK(rs.put(rule("r3", "exact.example", false, false)) ==
          RuleSet::Put::Replaced);
    CHECK(rs.match("exact.example") == RuleAction::Allow);
    CHECK(rs.put(rule("bad id", "x.example", true, false)) ==
          RuleSet::Put::Invalid);
    CHECK(rs.put(rule("r9", "UPPER.example", true, false)) ==
          RuleSet::Put::Invalid); // sin normalizar
    char norm[DnsMaxName + 1];
    CHECK(normalize_domain("Mixed.Example.", norm) &&
          !strcmp(norm, "mixed.example"));
    CHECK(!normalize_domain("bad_domain.example", norm));
    // Límite de 32.
    RuleSet full;
    for (int i = 0; i < 32; ++i) {
      char id[8], d[32];
      snprintf(id, sizeof(id), "id%02d", i);
      snprintf(d, sizeof(d), "d%02d.example", i);
      CHECK(full.put(rule(id, d, true, false)) == RuleSet::Put::Added);
    }
    CHECK(full.put(rule("id99", "x.example", true, false)) ==
          RuleSet::Put::Full);
    // Paginación ordenada por rule_id con cursor.
    char page[ModuleJsonBytes + 1];
    CHECK(full.page_json(nullptr, 4, page, sizeof(page)) &&
          std::strstr(page, "\"rule_id\":\"id00\"") &&
          std::strstr(page, "\"next\":\"id03\"") &&
          std::strstr(page, "\"more\":true"));
    save(out, "rules_page1.json", page);
    CHECK(full.page_json("id30", 4, page, sizeof(page)) &&
          std::strstr(page, "\"rule_id\":\"id31\"") &&
          std::strstr(page, "\"more\":false") &&
          std::strstr(page, "\"next\":null"));
    save(out, "rules_page2.json", page);
    CHECK(!full.page_json(nullptr, 5, page, sizeof(page)));

    // Persistencia: commit antes de confirmar, fallo conserva, corrupción.
    fake_nvs::reset();
    RuleSet loaded;
    CHECK(load_rules(loaded) == RulesLoad::Missing);
    CHECK(save_rules(rs));
    CHECK(load_rules(loaded) == RulesLoad::Loaded &&
          loaded.count() == rs.count() &&
          loaded.match("ok.bad.example") == RuleAction::Allow);
    fake_nvs::fail_commit = true;
    CHECK(!save_rules(full));
    fake_nvs::fail_commit = false;
    CHECK(load_rules(loaded) == RulesLoad::Loaded &&
          loaded.count() == rs.count()); // la anterior sigue
    fake_nvs::corrupt();
    RuleSet kept = rs;
    CHECK(load_rules(kept) == RulesLoad::Error && kept.count() == rs.count());

    // Espacio real: NVS de 24 KB compartida. Con 12 KB libres, 32 reglas
    // caben y reemplazar o borrar una solo reescribe esa clave.
    fake_nvs::reset();
    fake_nvs::budget = 12 * 1024;
    CHECK(save_rules(full));
    RuleSet changed = full;
    CHECK(changed.put(rule("id05", "changed.example", false, true)) ==
          RuleSet::Put::Replaced);
    CHECK(save_rules(changed));
    CHECK(load_rules(loaded) == RulesLoad::Loaded && loaded.count() == 32 &&
          loaded.match("changed.example") == RuleAction::Allow &&
          loaded.match("d05.example") == RuleAction::None);
    changed.remove("id07");
    CHECK(save_rules(changed) && load_rules(loaded) == RulesLoad::Loaded &&
          loaded.count() == 31 && loaded.match("d07.example") == RuleAction::None);
    // Una sola regla reemplazada una y otra vez nunca agota el espacio.
    fake_nvs::reset();
    fake_nvs::budget = 4 * 1024;
    RuleSet one;
    one.put(rule("selftest-block", "example.org", true, true));
    for (int i = 0; i < 5; ++i)
      CHECK(save_rules(one));
    CHECK(fake_nvs::used() < 400);

    // Formato anterior (un registro de 9 KB): se lee y se retira al guardar.
    fake_nvs::reset();
    {
      struct Entry {
        char id[33];
        char domain[254];
        uint8_t flags;
      };
      struct Legacy {
        uint8_t header[8];
        uint8_t count;
        Entry entries[32];
      };
      static Legacy old;
      memset(&old, 0, sizeof(old));
      const uint8_t h[8] = {'S', 'N', 'R', 'L', 1, 0, 0, 0};
      memcpy(old.header, h, 8);
      old.count = 1;
      strcpy(old.entries[0].id, "selftest-block");
      strcpy(old.entries[0].domain, "example.org");
      old.entries[0].flags = 3;
      nvs_handle_t nh;
      nvs_open("sanitiz_dns", NVS_READWRITE, &nh);
      nvs_set_blob(nh, "rules", &old, sizeof(old));
      nvs_commit(nh);
      nvs_close(nh);
    }
    CHECK(fake_nvs::used() > 9000);
    RuleSet migrated;
    CHECK(load_rules(migrated) == RulesLoad::Loaded && migrated.count() == 1 &&
          migrated.match("www.example.org") == RuleAction::Block);
    fake_nvs::budget = 9800; // casi lleno: borrar el legado primero
    CHECK(save_rules(migrated) && fake_nvs::used() < 400);
    CHECK(load_rules(migrated) == RulesLoad::Loaded && migrated.count() == 1);
    fake_nvs::budget = 0;
  }

  // ================================================= 1.3 caché y motor
  {
    DnsEngine engine;
    RuleSet rs;
    rs.put(rule("blk", "blocked.example", true, true));
    rs.put(rule("alw", "ok.blocked.example", false, false));
    engine.set_rules(rs);
    const uint32_t client = 0x0232A8C0; // 192.168.50.2 en orden de red
    size_t len = 0;
    uint64_t now = 10000;

    // Sin resolvedor: permitido → SERVFAIL; jamás se reenvía en plano.
    auto q = query(0x0101, "allowed.example");
    CHECK(engine.query(q.data(), q.size(), client, 1, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply);
    CHECK(rcode_of(buf) == RcodeServFail && id_of(buf) == 0x0101);
    // Bloqueado → NXDOMAIN con la pregunta original.
    auto qb = query(0x0202, "ads.blocked.example");
    CHECK(engine.query(qb.data(), qb.size(), client, 1, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply);
    CHECK(rcode_of(buf) == RcodeNxDomain && len == qb.size());
    // Excepción allow sigue la ruta permitida (aquí: SERVFAIL sin DoH).
    auto qa = query(0x0303, "ok.blocked.example");
    engine.query(qa.data(), qa.size(), client, 1, false, now, buf, sizeof(buf),
                 len);
    CHECK(rcode_of(buf) == RcodeServFail);
    // Malformada → FORMERR; truncada → descartada sin respuesta.
    auto bad = query(0x0404, "a.example");
    bad.push_back(1);
    CHECK(engine.query(bad.data(), bad.size(), client, 1, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == RcodeFormErr);
    CHECK(engine.query(bad.data(), 5, client, 1, false, now, buf, sizeof(buf),
                       len) == DnsEngine::Result::Drop);
    auto stats = engine.take_stats();
    CHECK(stats.queries == 4 && stats.blocked == 1 && stats.failures == 3 &&
          !stats.latency_known);
    DnsEvent e;
    std::vector<DnsEvent> evs;
    while (engine.pop_event(e))
      evs.push_back(e);
    CHECK(evs.size() == 3); // fallo, bloqueo, fallo (sin "resolved")
    CHECK(!strcmp(evs[1].outcome, "blocked") &&
          !strcmp(evs[1].reason, "rule_block") &&
          !strcmp(evs[1].domain, "ads.blocked.example"));
    CHECK(!strcmp(evs[0].reason, "unavailable") && !evs[0].doh);
    // Repetición inmediata del mismo bloqueo: cuenta, pero sin nuevo evento.
    engine.query(qb.data(), qb.size(), client, 1, false, now + 100, buf,
                 sizeof(buf), len);
    CHECK(!engine.pop_event(e) && engine.take_stats().blocked == 2);

    // Con resolvedor: pendiente, ID 0 hacia arriba, respuesta con ID cliente.
    FakeResolver resolver;
    engine.set_resolver(&resolver);
    auto q1 = query(0xBEEF, "www.example.com", 1, 1232);
    CHECK(engine.query(q1.data(), q1.size(), client, 77, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Pending);
    CHECK(resolver.submits == 1 && id_of(resolver.last.data()) == 0 &&
          engine.pending() == 1);
    auto resp = answer("www.example.com", 120, 2);
    DnsEngine::Delivery d;
    CHECK(engine.complete(resolver.ticket, UpstreamStatus::Ok, resp.data(),
                          resp.size(), now + 40, buf, sizeof(buf), d));
    CHECK(d.transport == 77 && !d.tcp && d.len == resp.size() &&
          id_of(buf) == 0xBEEF && rcode_of(buf) == 0);
    CHECK(!engine.complete(resolver.ticket, UpstreamStatus::Ok, resp.data(),
                           resp.size(), now, buf, sizeof(buf), d)); // ya usado
    // Caché: segunda consulta sin upstream, TTL descontado, ID nuevo.
    auto q2 = query(0x0BAD, "WWW.EXAMPLE.COM");
    CHECK(engine.query(q2.data(), q2.size(), client, 1, false, now + 30040,
                       buf, sizeof(buf), len) == DnsEngine::Result::Reply);
    CHECK(resolver.submits == 1 && id_of(buf) == 0x0BAD &&
          first_ttl(buf, len) == 90);
    stats = engine.take_stats();
    CHECK(stats.cache_hits == 1 && stats.latency_known &&
          stats.latency_ms == 40);
    // Expirada: no se entrega vencida; vuelve a pedir upstream.
    CHECK(engine.query(q2.data(), q2.size(), client, 1, false, now + 121000,
                       buf, sizeof(buf), len) == DnsEngine::Result::Pending &&
          resolver.submits == 2);
    // Resultado DoH con ID distinto o pregunta ajena: SERVFAIL, sin caché.
    auto wrong = answer("other.example", 60);
    CHECK(engine.complete(resolver.ticket, UpstreamStatus::Ok, wrong.data(),
                          wrong.size(), now + 121010, buf, sizeof(buf), d) &&
          rcode_of(buf) == RcodeServFail && id_of(buf) == 0x0BAD);
    // Fallo TLS del resolvedor: SERVFAIL, evento failed/tls_error doh=true.
    auto q3 = query(0x3333, "tls.example");
    engine.query(q3.data(), q3.size(), client, 2, false, now, buf, sizeof(buf),
                 len);
    CHECK(engine.complete(resolver.ticket, UpstreamStatus::TlsError, nullptr,
                          0, now + 10, buf, sizeof(buf), d) &&
          rcode_of(buf) == RcodeServFail);
    bool tls_event = false;
    while (engine.pop_event(e))
      tls_event |= !strcmp(e.reason, "tls_error") && e.doh &&
                   !strcmp(e.domain, "tls.example");
    CHECK(tls_event);
    // Respuesta grande para UDP sin EDNS: TC=1 para repetir por TCP.
    auto q4 = query(0x4444, "big.example");
    engine.query(q4.data(), q4.size(), client, 3, false, now, buf, sizeof(buf),
                 len);
    auto bigresp = answer("big.example", 60, 40); // > 512 bytes
    CHECK(bigresp.size() > 512);
    CHECK(engine.complete(resolver.ticket, UpstreamStatus::Ok, bigresp.data(),
                          bigresp.size(), now + 5, buf, sizeof(buf), d) &&
          (buf[2] & 0x02) && d.len == q4.size());
    // Por TCP la misma respuesta (ya en caché) sale completa.
    auto q5 = query(0x5555, "big.example");
    CHECK(engine.query(q5.data(), q5.size(), client, 9, true, now + 10, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          len == bigresp.size() && !(buf[2] & 0x02));
    // Saturación: 4 pendientes como máximo, la quinta → SERVFAIL inmediato.
    for (uint16_t i = 0; i < 4; ++i) {
      char n[32];
      snprintf(n, sizeof(n), "p%u.example", unsigned(i));
      auto qp = query(uint16_t(0x6000 + i), n);
      CHECK(engine.query(qp.data(), qp.size(), client, i, false, now, buf,
                         sizeof(buf), len) == DnsEngine::Result::Pending);
    }
    auto q6 = query(0x6666, "p9.example");
    CHECK(engine.query(q6.data(), q6.size(), client, 9, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == RcodeServFail);
    // Timeout: las pendientes vencidas reciben SERVFAIL; un resultado tardío
    // se ignora.
    uint32_t late = resolver.ticket;
    int expired = 0;
    while (engine.expire(now + DnsEngine::PendingTimeoutMs, buf, sizeof(buf),
                         d))
      expired += rcode_of(buf) == RcodeServFail;
    CHECK(expired == 4 && engine.pending() == 0);
    CHECK(!engine.complete(late, UpstreamStatus::Ok, resp.data(), resp.size(),
                           now, buf, sizeof(buf), d));
    // Resolvedor no listo o que rechaza el trabajo: SERVFAIL, sin plano.
    resolver.is_ready = false;
    auto q7 = query(0x7777, "down.example");
    CHECK(engine.query(q7.data(), q7.size(), client, 1, false, now, buf,
                       sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == RcodeServFail);
    resolver.is_ready = true;
    resolver.accept = false;
    CHECK(engine.query(q7.data(), q7.size(), client, 1, false, now + 20000,
                       buf, sizeof(buf), len) == DnsEngine::Result::Reply &&
          rcode_of(buf) == RcodeServFail && engine.pending() == 0);
    // Clase distinta de IN: NOTIMP, no se reenvía.
    auto qc = query(0x8888, "chaos.example");
    qc[qc.size() - 1] = 3;
    resolver.accept = true;
    int before = resolver.submits;
    engine.query(qc.data(), qc.size(), client, 1, false, now, buf, sizeof(buf),
                 len);
    CHECK(rcode_of(buf) == RcodeNotImp && resolver.submits == before);
    engine.reset();
    CHECK(engine.cache_size(now) == 0 && engine.pending() == 0);

    // Caché directa: TTL 0 no se guarda; límite de entradas.
    DnsCache cache;
    DnsQuestion cq;
    strcpy(cq.name, "z.example");
    cq.qtype = cq.qclass = 1;
    auto zr = answer("z.example", 0);
    cache.put(cq, zr.data(), zr.size(), 0, now);
    CHECK(cache.size(now) == 0);
    for (int i = 0; i < 40; ++i) {
      snprintf(cq.name, sizeof(cq.name), "c%d.example", i);
      auto cr = answer(cq.name, 100);
      cache.put(cq, cr.data(), cr.size(), uint32_t(100 + i), now);
    }
    CHECK(cache.size(now) == DnsCache::Entries);
  }

  // ================================================= órdenes BLE y estado
  {
    fake_nvs::reset();
    FakeContext ctx;
    Sanitizador m;
    CHECK(m.init(ctx) && m.start());
    auto r = command(m, "sanitizador.rules.put",
                     "{\"rule_id\":\"rule-ads\",\"domain\":\"Ads.Example\","
                     "\"action\":\"block\",\"include_subdomains\":true}");
    CHECK(!r.error && std::strstr(r.result, "\"domain\":\"ads.example\"") &&
          std::strstr(r.result, "\"kind\":\"sanitizador.rule\""));
    save(out, "rule_result.json", r.result);
    CHECK(std::strstr(state(m).c_str(), "\"rule_count\":1"));
    CHECK(is(command(m, "sanitizador.rules.put",
                     "{\"rule_id\":\"x\",\"domain\":\"bad_name\","
                     "\"action\":\"block\",\"include_subdomains\":true}"),
             "invalid_args"));
    CHECK(is(command(m, "sanitizador.rules.put",
                     "{\"rule_id\":\"x\",\"domain\":\"a.example\","
                     "\"action\":\"drop\",\"include_subdomains\":true}"),
             "invalid_args"));
    // Fallo de commit: no se confirma y se conservan las anteriores.
    fake_nvs::fail_commit = true;
    CHECK(is(command(m, "sanitizador.rules.put",
                     "{\"rule_id\":\"r2\",\"domain\":\"b.example\","
                     "\"action\":\"allow\",\"include_subdomains\":false}"),
             "resource_error"));
    fake_nvs::fail_commit = false;
    CHECK(std::strstr(state(m).c_str(), "\"rule_count\":1"));
    r = command(m, "sanitizador.rules.list", "{\"after\":null,\"limit\":4}");
    CHECK(!r.error && std::strstr(r.result, "\"rule_id\":\"rule-ads\"") &&
          std::strstr(r.result, "\"more\":false"));
    save(out, "rules_result.json", r.result);
    CHECK(is(command(m, "sanitizador.rules.list",
                     "{\"after\":null,\"limit\":0}"),
             "invalid_args"));
    // Recuperación tras reinicio: nuevo módulo, mismas reglas, sin servicios.
    {
      FakeContext ctx2;
      Sanitizador again;
      CHECK(again.init(ctx2) && again.start());
      std::string s = state(again);
      CHECK(std::strstr(s.c_str(), "\"rule_count\":1") &&
            std::strstr(s.c_str(),
                        "\"dns\":{\"available\":true,\"status\":\"stopped\"}"));
      CHECK(!dns_server_stub::alive);
    }
    // Bloqueo real del motor del módulo tras gateway_start (stub de sockets).
    CHECK(!command(m, "sanitizador.configure_ap",
                   "{\"ssid\":\"Sentinel_Secure\",\"wifi_password\":"
                   "\"example-only-key\",\"ipv4\":\"192.168.50.1\","
                   "\"netmask\":\"255.255.255.0\"}")
               .error);
    CHECK(!command(m, "sanitizador.configure_upstream",
                   "{\"ssid\":\"LAB\",\"wifi_password\":\"example-only\"}")
               .error);
    CHECK(!command(m, "sanitizador.gateway_start", "{}").error);
    CHECK(dns_server_stub::alive && dns_server_stub::engine);
    std::string s = state(m);
    CHECK(std::strstr(s.c_str(),
                      "\"dns\":{\"available\":true,\"status\":\"running\"}"));
    save(out, "state_dns.json", s);
    size_t len = 0;
    auto qb = query(0x0909, "tracker.ads.example");
    dns_server_stub::engine->query(qb.data(), qb.size(), 0x0232A8C0, 1, false,
                                   ctx.now, buf, sizeof(buf), len);
    CHECK(rcode_of(buf) == RcodeNxDomain);
    m.tick(ctx.now);
    CHECK(!ctx.events.empty() && ctx.events.back() == "sanitizador.dns" &&
          ctx.severities.back() == "info" &&
          std::strstr(ctx.details.back().c_str(), "\"reason\":\"rule_block\"") &&
          std::strstr(ctx.details.back().c_str(),
                      "\"client_ipv4\":\"192.168.50.2\""));
    save(out, "dns_event.json", ctx.details.back());
    // Borrado: confirma tras commit y deja de bloquear.
    r = command(m, "sanitizador.rules.remove", "{\"rule_id\":\"rule-ads\"}");
    CHECK(!r.error && std::strstr(r.result, "\"kind\":\"sanitizador.rule_removed\""));
    save(out, "rule_removed_result.json", r.result);
    CHECK(is(command(m, "sanitizador.rules.remove", "{\"rule_id\":\"nope\"}"),
             "invalid_args"));
    dns_server_stub::engine->query(qb.data(), qb.size(), 0x0232A8C0, 1, false,
                                   ctx.now, buf, sizeof(buf), len);
    CHECK(rcode_of(buf) == RcodeServFail); // permitido, sin DoH: SERVFAIL
    // Métricas con contadores DNS reales.
    ctx.now += 20000;
    m.tick(ctx.now);
    CHECK(std::strstr(ctx.last_metrics.c_str(), "\"dns_queries\":2") &&
          std::strstr(ctx.last_metrics.c_str(), "\"dns_blocked\":1"));
    save(out, "dns_metrics.json", ctx.last_metrics);
    // Salir del modo libera la tarea/sockets DNS.
    m.request_stop();
    CHECK(!dns_server_stub::alive && m.stopped());
  }

  std::printf("sanitizador dns_test: %s\n", failures ? "FAIL" : "PASS");
  return failures ? 1 : 0;
}
