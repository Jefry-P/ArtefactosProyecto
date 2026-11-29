// Límite de red falso para pruebas de host: resultados inyectados y tarea
// "worker" síncrona. Sustituye a audit_probe.cpp (solo ESP32).
#include "../../SentinelNode/src/sanitizador/include/audit.hpp"
#include "audit_stub.hpp"
namespace audit_stub {
sentinel::sanitizador::DnsOutcome dns;
sentinel::sanitizador::HttpOutcome https, portal;
bool spawn_ok = true, defer = false;
int runs = 0;
void (*pending_entry)(void *) = nullptr;
void *pending_arg = nullptr;
void finish_deferred() {
  if (pending_entry) {
    auto e = pending_entry;
    pending_entry = nullptr;
    e(pending_arg);
  }
}
} // namespace audit_stub
namespace sentinel::sanitizador {
void run_audit_probes(AuditProbes &p, const std::atomic<bool> &cancel, const ModuleContext &) {
  ++audit_stub::runs;
  p.dns = {};
  p.https = {};
  p.portal = {};
  if (cancel)
    return;
  p.dns = audit_stub::dns;
  p.https = audit_stub::https;
  p.portal = audit_stub::portal;
}
bool spawn_audit_task(void (*entry)(void *), void *arg) {
  if (!audit_stub::spawn_ok)
    return false;
  if (audit_stub::defer) { // simula una tarea aún en ejecución
    audit_stub::pending_entry = entry;
    audit_stub::pending_arg = arg;
    return true;
  }
  entry(arg);
  return true;
}
} // namespace sentinel::sanitizador
