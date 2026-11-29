#pragma once
// DoH (encargo D): configuración, salud con reintentos 1–30 s y cola de
// trabajos para el resolvedor cifrado. Lógica pura; la E/S TLS está en
// doh_transport (solo ESP32). Nunca hay plan B en claro: si DoH no está
// listo, el motor DNS responde SERVFAIL.
#include "dns_engine.hpp"
#include <cJSON.h>
#include <mutex>
namespace sentinel::sanitizador {
constexpr size_t DohMaxEndpoint = 256, DohMaxCa = 1536;
constexpr uint32_t DohTimeoutMs = 5000;
constexpr uint32_t DohMinRetryMs = 1000, DohMaxRetryMs = 30000;

struct DohConfig {
  char endpoint[DohMaxEndpoint + 1] = {};
  char ca[DohMaxCa + 1] = {};
};
// https://host[:puerto][/ruta], sin usuario, query ni fragmento.
bool doh_endpoint_valid(const char *url);
// PEM con al menos un certificado; en placa además lo analiza mbedTLS.
bool doh_ca_valid(const char *pem);
bool parse_doh_config(const cJSON *args, DohConfig &out);
// "application/dns-message" (sin distinguir mayúsculas, parámetros admitidos).
bool doh_content_type_ok(const char *value);
// Reloj monotónico en ms (esp_timer en placa; controlable en host).
uint64_t doh_now_ms();
// Implementado por doh_transport: valida el PEM con mbedTLS (host: true).
bool doh_ca_parses(const char *pem);
// Despierta a los trabajadores TLS cuando hay un trabajo nuevo.
void doh_transport_wake();

class DohCore final : public Resolver {
public:
  static constexpr size_t QueueSize = DnsEngine::MaxPending + 1; // + sondeo
  static constexpr uint32_t ProbeTicket = 0; // el motor nunca usa ticket 0
  enum class Health { Starting, Running, Error };
  struct Job {
    uint32_t ticket = 0, generation = 0;
    bool probe = false;
    uint8_t query[DnsMaxQuery] = {};
    size_t len = 0;
    uint64_t queued_ms = 0;
  };

  DohCore() = default;
  DohCore(const DohCore &) = delete;
  DohCore &operator=(const DohCore &) = delete;

  // Configuración aceptada (tras commit). Reinicia la salud a Starting.
  void configure(const DohConfig &);
  bool configured() const;
  // Con la pasarela: acepta trabajos y sondea. stop vacía la cola.
  void start();
  void stop();
  bool running() const;

  // Resolver (tarea del servidor DNS).
  bool ready() const override;
  bool submit(uint32_t ticket, const uint8_t *query, size_t len) override;

  // Trabajadores TLS: siguiente trabajo y copia de la configuración vigente.
  bool take(Job &, DohConfig &cfg, uint32_t &generation);
  bool finish(const Job &, UpstreamStatus, uint64_t now_ms);

  // Supervisor: programa sondeos y publica transiciones de salud. Usa el
  // mismo reloj que ready()/finish() (doh_now_ms) para no mezclar relojes.
  void tick();
  Health health() const;
  // true si cambió entre sano/fallido desde la última llamada.
  bool take_transition(bool &healthy);
  uint32_t retry_ms() const; // espera actual tras el último fallo

private:
  mutable std::mutex lock;
  DohConfig config;
  bool has_config = false, active = false;
  uint32_t generation = 0;
  Health state = Health::Starting;
  uint64_t retry_at = 0, last_probe = 0;
  uint32_t backoff = DohMinRetryMs;
  bool probe_outstanding = false, reported_healthy = true;
  Job jobs[QueueSize];
  bool used[QueueSize] = {};
  bool enqueue(uint32_t ticket, bool probe, const uint8_t *q, size_t len,
               uint64_t now);
};
// Consulta de sondeo ". IN NS" con ID 0 (cualquier resolvedor contesta).
size_t doh_probe_query(uint8_t *out, size_t capacity);
} // namespace sentinel::sanitizador
