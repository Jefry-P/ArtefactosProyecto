#include "include/audit.hpp"
#include <cstdio>
#include <cstring>
namespace sentinel::sanitizador {
namespace {
// Orden = enum V2AuditEvidence del contrato.
constexpr const char *EvidenceNames[] = {
    "dns_answer",     "dns_timeout",        "dns_mismatch",
    "https_valid",    "tls_invalid",        "https_timeout",
    "portal_redirect", "portal_content_mismatch", "portal_unreachable",
    "no_upstream",    "not_run"};
constexpr const char *StatusNames[] = {"ok", "warning", "failed",
                                       "inconclusive"};

// PENDIENTE DE CONTRATO: V2AuditEvidence no tiene un código para "portal
// ausente / respuesta esperada". Hasta que P1 lo añada, un portal correcto se
// informa con status "ok" y esta evidencia provisional. Ver
// docs/modules/sanitizador-audit.md.
constexpr uint16_t PortalClearEvidence = NotRun;

bool copy_bounded(const cJSON *item, char *out, size_t capacity) {
  if (!cJSON_IsString(item) || !item->valuestring)
    return false;
  size_t n = strnlen(item->valuestring, capacity);
  if (n == 0 || n >= capacity)
    return false;
  memcpy(out, item->valuestring, n);
  out[n] = 0;
  return true;
}
bool starts_with(const char *s, const char *prefix) {
  return !strncmp(s, prefix, strlen(prefix));
}
bool has_space(const char *s) {
  for (; *s; ++s)
    if (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
      return true;
  return false;
}
AuditCheck check(CheckStatus status, uint16_t evidence, int64_t ms) {
  AuditCheck c;
  c.status = status;
  c.evidence = evidence;
  c.response_ms = ms;
  return c;
}
bool failed_or_unreachable(const AuditCheck &c) {
  return c.status == CheckStatus::Failed ||
         (c.evidence & (PortalUnreachable | NoUpstream));
}
} // namespace

bool parse_audit_targets(const cJSON *args, AuditTargets &out) {
  AuditTargets t;
  if (!copy_bounded(cJSON_GetObjectItemCaseSensitive(args, "dns_name"),
                    t.dns_name, sizeof(t.dns_name)) ||
      !copy_bounded(cJSON_GetObjectItemCaseSensitive(args, "https_url"),
                    t.https_url, sizeof(t.https_url)) ||
      !copy_bounded(cJSON_GetObjectItemCaseSensitive(args, "portal_url"),
                    t.portal_url, sizeof(t.portal_url)))
    return false;
  // El núcleo ya valida el schema; aquí se repite lo mínimo para no depender
  // de ello: esquema correcto, sin espacios ni credenciales embebidas.
  if (!starts_with(t.https_url, "https://") ||
      !(starts_with(t.portal_url, "http://") ||
        starts_with(t.portal_url, "https://")) ||
      has_space(t.dns_name) || has_space(t.https_url) ||
      has_space(t.portal_url) || strchr(t.https_url, '@') ||
      strchr(t.portal_url, '@'))
    return false;
  out = t;
  return true;
}

AuditCheck classify_dns(const DnsOutcome &o) {
  if (!o.ran)
    return check(CheckStatus::Inconclusive, NotRun, -1);
  if (!o.resolved)
    return o.elapsed_ms >= AuditTimeoutMs
               ? check(CheckStatus::Failed, DnsTimeout, -1)
               // Respuesta negativa/inesperada antes del timeout.
               : check(CheckStatus::Failed, DnsMismatch, o.elapsed_ms);
  if (o.elapsed_ms >= AuditTimeoutMs)
    return check(CheckStatus::Failed, DnsTimeout, -1);
  // Una dirección privada/reservada para un nombre propio puede ser sinkhole o
  // DNS interno legítimo: indicio, no veredicto.
  if (o.reserved_address)
    return check(CheckStatus::Warning, DnsAnswer | DnsMismatch, o.elapsed_ms);
  return check(CheckStatus::Ok, DnsAnswer, o.elapsed_ms);
}

AuditCheck classify_https(const HttpOutcome &o) {
  using K = HttpOutcome::Kind;
  switch (o.kind) {
  case K::NotRun:
  case K::ResourceError: // fallo local (memoria), no del certificado
    return check(CheckStatus::Inconclusive, NotRun, -1);
  case K::ClockUnknown:
    // Sin hora válida no se puede comprobar la vigencia: nunca "ok".
    return check(CheckStatus::Inconclusive, NotRun, -1);
  case K::TlsError:
    return check(CheckStatus::Failed, TlsInvalid, o.elapsed_ms);
  case K::Timeout:
  case K::ConnectError:
    return check(CheckStatus::Failed, HttpsTimeout, -1);
  case K::Response:
    break;
  }
  if (o.elapsed_ms >= AuditTimeoutMs)
    return check(CheckStatus::Failed, HttpsTimeout, -1);
  // TLS validado (cadena, nombre, fecha); el código HTTP solo matiza.
  if (o.status >= 200 && o.status < 400)
    return check(CheckStatus::Ok, HttpsValid, o.elapsed_ms);
  return check(CheckStatus::Warning, HttpsValid, o.elapsed_ms);
}

AuditCheck classify_portal(const HttpOutcome &o) {
  using K = HttpOutcome::Kind;
  switch (o.kind) {
  case K::NotRun:
  case K::ClockUnknown:
  case K::ResourceError:
    return check(CheckStatus::Inconclusive, NotRun, -1);
  case K::Timeout:
  case K::ConnectError:
    return check(CheckStatus::Inconclusive, PortalUnreachable, -1);
  case K::TlsError:
    // URL de portal HTTPS alterada: indicio, no MITM confirmado.
    return check(CheckStatus::Warning, TlsInvalid, o.elapsed_ms);
  case K::Response:
    break;
  }
  if (o.elapsed_ms >= AuditTimeoutMs)
    return check(CheckStatus::Inconclusive, PortalUnreachable, -1);
  // Respuesta esperada del destino del equipo: 204 sin cuerpo (o 2xx vacío).
  if (o.status == 204 || (o.status >= 200 && o.status < 300 && !o.body_bytes))
    return check(CheckStatus::Ok, PortalClearEvidence, o.elapsed_ms);
  if (o.status >= 300 && o.status < 400)
    return check(CheckStatus::Warning, PortalRedirect, o.elapsed_ms);
  return check(CheckStatus::Warning, PortalContentMismatch, o.elapsed_ms);
}

const char *summarize_connectivity(const AuditCheck &dns,
                                   const AuditCheck &https,
                                   const AuditCheck &portal) {
  if ((dns.evidence | https.evidence | portal.evidence) & NoUpstream)
    return "offline";
  if (failed_or_unreachable(dns) && failed_or_unreachable(https) &&
      failed_or_unreachable(portal))
    return "offline";
  if (portal.status == CheckStatus::Warning ||
      (https.evidence & TlsInvalid))
    return "limited";
  if (dns.status != CheckStatus::Failed &&
      (https.status == CheckStatus::Ok || portal.status == CheckStatus::Ok))
    return "online";
  if (dns.status == CheckStatus::Failed || https.status == CheckStatus::Failed)
    return "limited";
  return "unknown";
}

AuditResult no_upstream_result(const char *job_id, uint64_t now_ms) {
  AuditResult r;
  snprintf(r.job_id, sizeof(r.job_id), "%s", job_id);
  r.dns = r.https = r.portal = check(CheckStatus::Inconclusive, NoUpstream, -1);
  r.connectivity = "offline";
  r.completed_uptime_ms = now_ms;
  return r;
}

static cJSON *check_json(const AuditCheck &c) {
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "status", StatusNames[int(c.status)]);
  auto list = cJSON_AddArrayToObject(j, "evidence");
  uint16_t bits = c.evidence ? c.evidence : uint16_t(NotRun); // minItems 1
  for (size_t i = 0; i < sizeof(EvidenceNames) / sizeof(*EvidenceNames); ++i)
    if (bits & (1u << i))
      cJSON_AddItemToArray(list, cJSON_CreateString(EvidenceNames[i]));
  if (c.response_ms < 0)
    cJSON_AddNullToObject(j, "response_ms");
  else
    cJSON_AddNumberToObject(j, "response_ms", double(c.response_ms));
  return j;
}

cJSON *audit_result_json(const AuditResult &r) {
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "job_id", r.job_id);
  cJSON_AddItemToObject(j, "dns", check_json(r.dns));
  cJSON_AddItemToObject(j, "https", check_json(r.https));
  cJSON_AddItemToObject(j, "portal", check_json(r.portal));
  cJSON_AddStringToObject(j, "connectivity", r.connectivity);
  cJSON_AddNumberToObject(j, "completed_uptime_ms",
                          double(r.completed_uptime_ms));
  return j;
}

bool audit_resource_error(const HttpOutcome &https, const HttpOutcome &portal) {
  return https.kind == HttpOutcome::Kind::ResourceError ||
         portal.kind == HttpOutcome::Kind::ResourceError;
}

const char *audit_severity(const AuditResult &r) {
  return r.dns.status == CheckStatus::Ok && r.https.status == CheckStatus::Ok &&
                 r.portal.status == CheckStatus::Ok
             ? "info"
             : "warning";
}
} // namespace sentinel::sanitizador
