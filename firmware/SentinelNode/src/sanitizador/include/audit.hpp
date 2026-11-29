#pragma once
// Auditoría del Sanitizador (tarea 1.3). Separa:
//  - la clasificación y el JSON del contrato (portátil, probada en host), y
//  - las pruebas reales de red (audit_probe.cpp, solo en ESP32).
#include "cJSON.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
namespace sentinel { class ModuleContext; }
namespace sentinel::sanitizador {
// Límites iniciales del diseño: 5 s por prueba. La conexión STA previa tiene
// su propio margen porque el gestor reintenta con backoff.
constexpr uint32_t AuditTimeoutMs = 5000, AuditConnectTimeoutMs = 15000;

struct AuditTargets {
  char dns_name[254] = {};
  char https_url[257] = {};
  char portal_url[257] = {};
};
// Copia y valida los argumentos de sanitizador.audit (límites del schema).
bool parse_audit_targets(const cJSON *args, AuditTargets &out);

// Códigos V2AuditEvidence como bits.
enum Evidence : uint16_t {
  DnsAnswer = 1u << 0,
  DnsTimeout = 1u << 1,
  DnsMismatch = 1u << 2,
  HttpsValid = 1u << 3,
  TlsInvalid = 1u << 4,
  HttpsTimeout = 1u << 5,
  PortalRedirect = 1u << 6,
  PortalContentMismatch = 1u << 7,
  PortalUnreachable = 1u << 8,
  PortalClear = 1u << 9,
  NoUpstream = 1u << 10,
  NotRun = 1u << 11,
};
enum class CheckStatus { Ok, Warning, Failed, Inconclusive };
struct AuditCheck {
  CheckStatus status = CheckStatus::Inconclusive;
  uint16_t evidence = NotRun;
  int64_t response_ms = -1; // -1 = null
};

// Observaciones crudas de cada prueba (sin cuerpos, cabeceras ni URLs).
struct DnsOutcome {
  bool ran = false, resolved = false, reserved_address = false;
  uint32_t elapsed_ms = 0;
};
struct HttpOutcome {
  // ResourceError: el dispositivo no pudo preparar la conexión (p. ej. sin
  // memoria para TLS). No dice nada del destino: nunca es tls_invalid.
  enum class Kind { NotRun, Response, TlsError, Timeout, ConnectError, ClockUnknown, ResourceError };
  Kind kind = Kind::NotRun;
  int status = 0;
  bool location = false;
  size_t body_bytes = 0;
  uint32_t elapsed_ms = 0;
};

AuditCheck classify_dns(const DnsOutcome &);
AuditCheck classify_https(const HttpOutcome &);
AuditCheck classify_portal(const HttpOutcome &);
const char *summarize_connectivity(const AuditCheck &dns,
                                   const AuditCheck &https,
                                   const AuditCheck &portal);

struct AuditResult {
  char job_id[65] = {};
  AuditCheck dns, https, portal;
  const char *connectivity = "unknown";
  uint64_t completed_uptime_ms = 0;
};
AuditResult no_upstream_result(const char *job_id, uint64_t now_ms);
// Objeto exacto V2AuditResult. El llamador libera con cJSON_Delete.
cJSON *audit_result_json(const AuditResult &);
// "info" si las tres pruebas son ok; "warning" en otro caso.
const char *audit_severity(const AuditResult &);
// true si alguna prueba no pudo ejecutarse por falta de recursos locales.
bool audit_resource_error(const HttpOutcome &https, const HttpOutcome &portal);

// ---- Límite con la red real (ESP32: audit_probe.cpp; host: stub de test) ----
struct AuditProbes {
  AuditTargets targets;
  DnsOutcome dns;
  HttpOutcome https, portal;
};
// Ejecuta DNS → HTTPS → portal con timeout. Entre pruebas consulta `cancel`;
// las pendientes quedan NotRun. Bloquea: solo se llama desde la tarea worker.
void run_audit_probes(AuditProbes &, const std::atomic<bool> &cancel, const ModuleContext &);
// Lanza `entry(arg)` en una tarea propia. false si no hay memoria.
bool spawn_audit_task(void (*entry)(void *), void *arg);
} // namespace sentinel::sanitizador
