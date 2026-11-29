#pragma once
// Motor DNS local (encargo C, tareas 1.1–1.4). Sin sockets: recibe bytes de
// una consulta y decide responder (bloqueo, caché, error) o pedir resolución
// al resolvedor cifrado. Nunca reenvía DNS plano: sin resolvedor → SERVFAIL.
// Lo usa una sola tarea (el servidor); reglas, contadores y eventos se
// comparten con el supervisor bajo mutex.
#include "dns_cache.hpp"
#include "rules.hpp"
#include <mutex>
namespace sentinel::sanitizador {
enum class UpstreamStatus { Ok, Timeout, InvalidResponse, TlsError, Unavailable };

// Interfaz del resolvedor asíncrono (lo implementa el cliente DoH, encargo D).
class Resolver {
public:
  virtual ~Resolver() = default;
  // Configurado y fuera de espera de reintento.
  virtual bool ready() const = 0;
  // Consulta en formato wire con ID 0. El resultado vuelve por
  // DnsEngine::complete(ticket, ...) desde la tarea del servidor.
  virtual bool submit(uint32_t ticket, const uint8_t *query, size_t len) = 0;
};

struct DnsStats {
  uint64_t queries = 0, blocked = 0, cache_hits = 0, failures = 0;
  bool latency_known = false; // media del intervalo, solo resoluciones upstream
  uint32_t latency_ms = 0;
};

struct DnsEvent {
  const char *outcome = "failed"; // resolved|blocked|failed
  const char *reason = "unavailable";
  char domain[DnsMaxName + 1] = {};
  uint32_t client_ipv4 = 0; // orden de red
  bool cache_hit = false, doh = false;
  uint32_t latency_ms = 0;
};

class DnsEngine {
public:
  static constexpr size_t MaxPending = 4;
  static constexpr uint32_t PendingTimeoutMs = 6000; // DoH 5 s + margen
  static constexpr size_t EventQueue = 8;
  enum class Result { Drop, Reply, Pending };
  struct Delivery { // respuesta lista para un cliente pendiente
    size_t len = 0;
    uint64_t transport = 0;
    bool tcp = false;
  };

  DnsEngine() = default;
  DnsEngine(const DnsEngine &) = delete;
  DnsEngine &operator=(const DnsEngine &) = delete;
  void set_resolver(Resolver *r) { resolver = r; }
  void set_rules(const RuleSet &);
  // `transport` es opaco (puerto/fd del servidor); vuelve en Delivery.
  Result query(const uint8_t *msg, size_t len, uint32_t client_ipv4,
               uint64_t transport, bool tcp, uint64_t now_ms, uint8_t *out,
               size_t capacity, size_t &out_len);
  // Resultado del resolvedor. false si el ticket ya no existe (venció).
  bool complete(uint32_t ticket, UpstreamStatus, const uint8_t *response,
                size_t len, uint64_t now_ms, uint8_t *out, size_t capacity,
                Delivery &);
  // Una pendiente vencida → SERVFAIL. Llamar en bucle hasta false.
  bool expire(uint64_t now_ms, uint8_t *out, size_t capacity, Delivery &);
  // Al parar: pendientes y caché fuera. Reglas y contadores se conservan.
  void reset();
  size_t pending() const;
  // Totales acumulados y latencia media del intervalo (se reinicia).
  DnsStats take_stats();
  bool pop_event(DnsEvent &);
  size_t cache_size(uint64_t now_ms) const { return cache.size(now_ms); }

private:
  struct Pending {
    bool used = false;
    uint32_t ticket = 0;
    uint8_t query[DnsMaxQuery] = {};
    size_t len = 0;
    DnsQuery parsed;
    uint32_t client = 0;
    uint64_t transport = 0, started = 0;
    bool tcp = false;
    size_t max_reply = 0;
  };
  Resolver *resolver = nullptr;
  DnsCache cache;
  Pending slots[MaxPending];
  uint32_t generation = 0;
  // Compartido con el supervisor:
  mutable std::mutex lock;
  RuleSet rules;
  DnsStats totals;
  uint64_t latency_sum = 0, latency_count = 0;
  DnsEvent events[EventQueue];
  size_t event_head = 0, event_count = 0;
  struct Recent {
    char domain[DnsMaxName + 1] = {};
    const char *outcome = nullptr;
    uint32_t client = 0;
    uint64_t at = 0;
  } recent[4];

  size_t finish(const uint8_t *query, const DnsQuery &, const uint8_t *body,
                size_t body_len, size_t max_reply, uint8_t *out,
                size_t capacity);
  size_t fail(const uint8_t *query, const DnsQuery &, uint8_t *out,
              size_t capacity, uint32_t client, const char *reason, bool doh,
              uint64_t now);
  void record_event(const char *outcome, const char *reason,
                    const DnsQuery &, uint32_t client, bool doh,
                    uint32_t latency, uint64_t now);
};
// Tamaño máximo por UDP para el cliente: 512 sin EDNS, su EDNS hasta 1232.
size_t dns_udp_limit(const DnsQuery &);
} // namespace sentinel::sanitizador
