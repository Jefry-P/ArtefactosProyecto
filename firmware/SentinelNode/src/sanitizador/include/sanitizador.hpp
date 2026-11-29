#pragma once
// Sanitizador (Persona 2). Encargo A — sentinel-sanitizador-auditoria.
// 1.1: módulo con los siete hooks y petición STA al gestor del núcleo.
// 1.2: red de salida persistida en NVS oficial, restaurada sin conectar.
// 1.3: auditoría DNS/HTTPS/portal asíncrona con timeout y cancelación.
// Encargo B — sentinel-sanitizador-pasarela: AP autenticado, DHCP, NAT IPv4,
// clientes con RSSI y contadores.
// Encargo C — sentinel-sanitizador-dns: DNS local en la IP del AP con reglas
// persistentes, caché TTL y contadores. Sin resolvedor cifrado responde
// SERVFAIL: nunca reenvía DNS plano.
// Encargo D — sentinel-sanitizador-doh: resolución cifrada RFC 8484 con la CA
// configurada, fallo cerrado y reintentos 1–30 s. La pasarela solo se
// anuncia "running" (protegida) con upstream, AP/NAT, DNS y DoH operativos.
#include "../../sentinel_api/include/module_api.hpp"
#include "audit.hpp"
#include "dns_engine.hpp"
#include "doh.hpp"
#include "gateway.hpp"
#include "selftest.hpp"
#include <atomic>
namespace sentinel::sanitizador {
class Sanitizador final : public Module {
  ModuleContext *context = nullptr;
  bool active = false;
  // Copia propia y acotada de la última red aceptada (RAM + NVS).
  UpstreamConfig upstream = {};
  bool has_upstream = false;
  const char *link = "disconnected"; // V2LinkState
  // system.status pendiente de publicar (p. ej. error de lectura NVS).
  const char *diagnostic = nullptr, *diagnostic_resource = "system";
  void report(const char *code, const char *resource) {
    diagnostic = code;
    diagnostic_resource = resource;
  }

  // ---- Auditoría ----
  enum class Audit { Idle, WaitingLink, Running, Complete, Error };
  Audit audit = Audit::Idle;
  char job_id[65] = {};
  void invalidate_audit();
  uint32_t sta_gateway = 0;
  uint8_t sta_bssid[6] = {};
  uint32_t audit_clock = 0;
  uint64_t radio_drops = 0;
  uint64_t link_deadline = 0;
  AuditTargets targets;
  AuditProbes probes;            // escrito solo por la tarea worker
  std::atomic<bool> cancel{false}, worker_busy{false}, worker_done{false};
  AuditResult last;              // último resultado retenido
  bool has_last = false, event_pending = false;
  // ---- Pasarela (encargo B) ----
  enum class Gateway { Stopped, Starting, Running, Degraded, Error };
  Gateway gateway = Gateway::Stopped;
  ApConfig ap = {};
  bool has_ap = false, nat_on = false;
  uint32_t sta_ip = 0, sta_mask = 0; // subred upstream observada (GotIp)
  ClientTable clients;               // transitorio: nunca se persiste
  uint64_t next_refresh = 0, next_metrics = 0;
  bool gateway_active() const {
    return gateway == Gateway::Starting || gateway == Gateway::Running ||
           gateway == Gateway::Degraded;
  }
  bool conflicts_with_upstream(const ApConfig &) const;
  void configure_ap(const ModuleCommand &, ModuleReply &);
  void gateway_start(ModuleReply &);
  void gateway_stop(ModuleReply &);
  void list_clients(const ModuleCommand &, ModuleReply &);
  void tick_gateway(uint64_t now);
  void close_gateway();
  // ---- DNS local (encargo C) ----
  DnsEngine *dns = nullptr; // PSRAM; lo usa la tarea del servidor DNS
  RuleSet *rules = nullptr; // reglas aceptadas y persistidas (PSRAM)
  enum class Dns { Stopped, Starting, Running, Error };
  Dns dns_state = Dns::Stopped;
  void start_dns();
  void stop_dns();
  void rules_put(const ModuleCommand &, ModuleReply &);
  void rules_remove(const ModuleCommand &, ModuleReply &);
  void rules_list(const ModuleCommand &, ModuleReply &);
  void flush_dns_events();
  // ---- DoH (encargo D) ----
  DohCore *doh = nullptr; // PSRAM; compartido con los trabajadores TLS
  bool doh_started = false;
  void configure_doh(const ModuleCommand &, ModuleReply &);
  void start_doh();
  void stop_doh();
  void tick_doh(uint64_t now);
  const char *doh_status() const;
  bool dns_running() const;
#if SENTINEL_SANITIZADOR_SELFTEST
  int selftest_step = 0; // 0 configurar, 1 audit OK, 2 audit BAD, 3 fin
  void selftest_tick();
#endif

  bool request_sta(const UpstreamConfig &);
  void restore();
  void configure_upstream(const ModuleCommand &, ModuleReply &);
  void start_audit(const ModuleCommand &, ModuleReply &);
  void audit_result(const ModuleCommand &, ModuleReply &);
  bool launch_worker();
  void finish_audit(const AuditResult &);
  void tick_audit(uint64_t now);
  static void worker(void *);
  void radio_event(const RadioEvent &);
  void flush_events();

public:
  Sanitizador() = default;
  Sanitizador(const Sanitizador &) = delete;
  Sanitizador &operator=(const Sanitizador &) = delete;
  ~Sanitizador() override; // en placa es estático; libera en pruebas de host
  bool init(ModuleContext &) override;
  bool start() override;
  void request_stop() override;
  bool stopped() const override;
  void handle(const ModuleCommand &, ModuleReply &) override;
  void tick(uint64_t) override;
  void snapshot(ModuleSnapshot &) const override;
};
} // namespace sentinel::sanitizador
extern "C" sentinel::Module *sentinel_sanitizador_module();
