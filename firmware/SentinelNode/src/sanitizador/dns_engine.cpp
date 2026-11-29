#include "include/dns_engine.hpp"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
const char *reason_of(UpstreamStatus s) {
  switch (s) {
  case UpstreamStatus::Timeout:
    return "timeout";
  case UpstreamStatus::InvalidResponse:
    return "invalid_response";
  case UpstreamStatus::TlsError:
    return "tls_error";
  default:
    return "unavailable";
  }
}
constexpr uint64_t RepeatWindowMs = 10000; // mismo evento repetido: silencio
} // namespace

size_t dns_udp_limit(const DnsQuery &q) {
  if (!q.edns_udp)
    return DnsMaxUdpPlain;
  return q.edns_udp > DnsMaxQuery ? DnsMaxQuery : q.edns_udp;
}

void DnsEngine::set_rules(const RuleSet &r) {
  std::lock_guard<std::mutex> g(lock);
  rules = r;
}

void DnsEngine::record_event(const char *outcome, const char *reason,
                             const DnsQuery &q, uint32_t client, bool doh,
                             uint32_t latency, uint64_t now) {
  // Solo bloqueos y fallos: una resolución normal no genera evento (sin
  // historial de navegación). Nombres fuera del contrato solo cuentan.
  if (!dns_contract_domain(q.question.name))
    return;
  for (auto &r : recent)
    if (r.outcome == outcome && r.client == client &&
        now - r.at < RepeatWindowMs && !strcmp(r.domain, q.question.name))
      return;
  Recent *slot = &recent[0];
  for (auto &r : recent)
    if (r.at < slot->at)
      slot = &r;
  strcpy(slot->domain, q.question.name);
  slot->outcome = outcome;
  slot->client = client;
  slot->at = now;
  if (event_count == EventQueue) { // llena: se pierde el más antiguo
    event_head = (event_head + 1) % EventQueue;
    --event_count;
  }
  DnsEvent &e = events[(event_head + event_count++) % EventQueue];
  e = DnsEvent{};
  e.outcome = outcome;
  e.reason = reason;
  strcpy(e.domain, q.question.name);
  e.client_ipv4 = client;
  e.doh = doh;
  e.latency_ms = latency;
}

size_t DnsEngine::finish(const uint8_t *query, const DnsQuery &q,
                         const uint8_t *body, size_t body_len,
                         size_t max_reply, uint8_t *out, size_t capacity) {
  if (body_len > max_reply) // no cabe por UDP: TC para que repita por TCP
    return dns_build_truncated(query, q, out, capacity);
  if (body_len > capacity)
    return 0;
  if (body != out)
    memcpy(out, body, body_len);
  return body_len;
}

size_t DnsEngine::fail(const uint8_t *query, const DnsQuery &q, uint8_t *out,
                       size_t capacity, uint32_t client, const char *reason,
                       bool doh, uint64_t now) {
  {
    std::lock_guard<std::mutex> g(lock);
    ++totals.failures;
    record_event("failed", reason, q, client, doh, 0, now);
  }
  return dns_build_error(query, q.question.end, &q, RcodeServFail, out,
                         capacity);
}

DnsEngine::Result DnsEngine::query(const uint8_t *msg, size_t len,
                                   uint32_t client, uint64_t transport,
                                   bool tcp, uint64_t now, uint8_t *out,
                                   size_t capacity, size_t &out_len) {
  out_len = 0;
  DnsQuery q;
  auto parsed = dns_parse_query(msg, len, q);
  if (parsed == DnsParse::Short || parsed == DnsParse::NotQuery)
    return Result::Drop; // sin cabecera completa o es una respuesta
  if (parsed == DnsParse::Malformed) {
    std::lock_guard<std::mutex> g(lock);
    ++totals.queries;
    ++totals.failures;
    out_len = dns_build_error(msg, len, nullptr, RcodeFormErr, out, capacity);
    return out_len ? Result::Reply : Result::Drop;
  }
  size_t max_reply = tcp ? DnsMaxResponse : dns_udp_limit(q);
  RuleAction action;
  {
    std::lock_guard<std::mutex> g(lock);
    ++totals.queries;
    action = rules.match(q.question.name);
    if (action == RuleAction::Block) {
      ++totals.blocked;
      record_event("blocked", "rule_block", q, client, false, 0, now);
    }
  }
  if (action == RuleAction::Block) {
    out_len = dns_build_error(msg, len, &q, RcodeNxDomain, out, capacity);
    return out_len ? Result::Reply : Result::Drop;
  }
  // Solo clase IN; otras clases no se reenvían.
  if (q.question.qclass != 1) {
    out_len = dns_build_error(msg, len, &q, RcodeNotImp, out, capacity);
    return out_len ? Result::Reply : Result::Drop;
  }
  size_t cached = 0;
  if (cache.get(q.question, q.id, now, out, capacity, cached)) {
    {
      std::lock_guard<std::mutex> g(lock);
      ++totals.cache_hits;
    }
    out_len = finish(msg, q, out, cached, max_reply, out, capacity);
    return out_len ? Result::Reply : Result::Drop;
  }
  // Sin resolvedor cifrado listo no hay plan B: SERVFAIL, jamás DNS plano.
  if (!resolver || !resolver->ready()) {
    out_len = fail(msg, q, out, capacity, client, "unavailable", false, now);
    return out_len ? Result::Reply : Result::Drop;
  }
  Pending *slot = nullptr;
  for (auto &p : slots)
    if (!p.used) {
      slot = &p;
      break;
    }
  if (!slot) {
    out_len =
        fail(msg, q, out, capacity, client, "capacity_exceeded", false, now);
    return out_len ? Result::Reply : Result::Drop;
  }
  unsigned index = unsigned(slot - slots);
  generation = (generation + 1) & 0xFFFFFF;
  *slot = Pending{};
  slot->used = true;
  slot->ticket = generation << 8 | index;
  memcpy(slot->query, msg, len);
  slot->len = len;
  slot->parsed = q;
  slot->client = client;
  slot->transport = transport;
  slot->started = now;
  slot->tcp = tcp;
  slot->max_reply = max_reply;
  // RFC 8484 §4.1: ID 0 en DoH; el ID del cliente se restituye al responder.
  uint8_t wire[DnsMaxQuery];
  memcpy(wire, msg, len);
  wire[0] = wire[1] = 0;
  if (!resolver->submit(slot->ticket, wire, len)) {
    slot->used = false;
    out_len = fail(msg, q, out, capacity, client, "unavailable", true, now);
    return out_len ? Result::Reply : Result::Drop;
  }
  return Result::Pending;
}

bool DnsEngine::complete(uint32_t ticket, UpstreamStatus status,
                         const uint8_t *response, size_t len, uint64_t now,
                         uint8_t *out, size_t capacity, Delivery &d) {
  unsigned index = ticket & 0xFF;
  if (index >= MaxPending || !slots[index].used ||
      slots[index].ticket != ticket)
    return false; // ya respondida por timeout
  Pending &p = slots[index];
  p.used = false;
  d = Delivery{};
  d.transport = p.transport;
  d.tcp = p.tcp;
  uint32_t latency = uint32_t(now - p.started);
  uint8_t rcode = 0;
  uint32_t ttl = 0;
  if (status == UpstreamStatus::Ok &&
      (len > capacity ||
       !dns_check_response(response, len, 0, p.parsed.question, rcode, ttl)))
    status = UpstreamStatus::InvalidResponse; // ID/pregunta/estructura
  if (status != UpstreamStatus::Ok) {
    d.len = fail(p.query, p.parsed, out, capacity, p.client,
                 reason_of(status), true, now);
    return d.len > 0;
  }
  // Solo respuestas definitivas se cachean (NOERROR/NXDOMAIN con TTL).
  if (rcode == RcodeNoError || rcode == RcodeNxDomain)
    cache.put(p.parsed.question, response, len, ttl, now);
  memcpy(out, response, len);
  if (!dns_rewrite(out, len, p.parsed.id, 0)) {
    d.len = fail(p.query, p.parsed, out, capacity, p.client,
                 "invalid_response", true, now);
    return d.len > 0;
  }
  {
    std::lock_guard<std::mutex> g(lock);
    latency_sum += latency;
    ++latency_count;
  }
  d.len = finish(p.query, p.parsed, out, len, p.max_reply, out, capacity);
  return d.len > 0;
}

bool DnsEngine::expire(uint64_t now, uint8_t *out, size_t capacity,
                       Delivery &d) {
  for (auto &p : slots) {
    if (!p.used || now - p.started < PendingTimeoutMs)
      continue;
    p.used = false; // un resultado tardío del resolvedor se ignora
    d = Delivery{};
    d.transport = p.transport;
    d.tcp = p.tcp;
    d.len = fail(p.query, p.parsed, out, capacity, p.client, "timeout", true,
                 now);
    return true;
  }
  return false;
}

void DnsEngine::reset() {
  for (auto &p : slots)
    p.used = false;
  cache.clear();
}

size_t DnsEngine::pending() const {
  size_t n = 0;
  for (auto &p : slots)
    n += p.used;
  return n;
}

DnsStats DnsEngine::take_stats() {
  std::lock_guard<std::mutex> g(lock);
  DnsStats s = totals;
  s.latency_known = latency_count > 0;
  s.latency_ms = latency_count ? uint32_t(latency_sum / latency_count) : 0;
  latency_sum = latency_count = 0;
  return s;
}

bool DnsEngine::pop_event(DnsEvent &out) {
  std::lock_guard<std::mutex> g(lock);
  if (!event_count)
    return false;
  out = events[event_head];
  event_head = (event_head + 1) % EventQueue;
  --event_count;
  return true;
}
} // namespace sentinel::sanitizador
