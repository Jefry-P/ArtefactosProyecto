#pragma once
// Sanitizador (Persona 2). Encargo A — sentinel-sanitizador-auditoria.
// 1.1: módulo con los siete hooks y petición STA al gestor del núcleo.
// 1.2: red de salida persistida en NVS oficial, restaurada sin conectar.
// 1.3: auditoría DNS/HTTPS/portal asíncrona con timeout y cancelación.
// Pasarela/NAT, DNS local y DoH llegan en sus encargos; mientras tanto el
// estado los anuncia como no disponibles.
#include "../../sentinel_api/include/module_api.hpp"
#include "audit.hpp"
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
  const char *diagnostic = nullptr;

  // ---- Auditoría ----
  enum class Audit { Idle, WaitingLink, Running, Complete, Error };
  Audit audit = Audit::Idle;
  char job_id[65] = {};
  uint64_t link_deadline = 0;
  AuditTargets targets;
  AuditProbes probes;            // escrito solo por la tarea worker
  std::atomic<bool> cancel{false}, worker_busy{false}, worker_done{false};
  AuditResult last;              // último resultado retenido
  bool has_last = false, event_pending = false;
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
  bool init(ModuleContext &) override;
  bool start() override;
  void request_stop() override;
  bool stopped() const override { return !active && !worker_busy; }
  void handle(const ModuleCommand &, ModuleReply &) override;
  void tick(uint64_t) override;
  void snapshot(ModuleSnapshot &) const override;
};
} // namespace sentinel::sanitizador
extern "C" sentinel::Module *sentinel_sanitizador_module();
