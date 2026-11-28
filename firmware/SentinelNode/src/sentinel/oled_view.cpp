#include "include/oled_view.h"
#include "include/wire.h"
#include "cJSON.h"
#include <cstdio>
#include <cstring>

namespace sentinel {
OledPasskey::Decision OledPasskey::decision(uint64_t now, uint32_t active_session,
                                            bool window_open, bool oled_ready,
                                            bool shown) const {
  if (session != active_session)
    return Decision::Discard;
  if (!window_open || now >= deadline || !oled_ready)
    return Decision::TrySerial;
  return shown ? Decision::ConfirmOled : Decision::Wait;
}
static bool is(const char *actual, const char *expected) {
  return actual && !strcmp(actual, expected);
}
static const cJSON *field(const cJSON *json, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(json, key);
}
struct Label {
  const char *value, *text;
};
template <size_t N>
static const char *label(const char *value, const Label (&entries)[N],
                         const char *fallback) {
  for (const auto &entry : entries)
    if (is(value, entry.value))
      return entry.text;
  return fallback;
}
static const char *alert_type(const char *name, const cJSON *details) {
  if (is(name, "escudo.detection")) {
    const Label detectors[] = {{"deauth_burst", "RAFAGA DEAUTH"},
                               {"suspicious_disconnect", "DESCONEX. SOSPECHOSA"},
                               {"evil_twin", "EVIL TWIN"},
                               {"karma_indication", "INDICIO KARMA"}};
    return label(str(details, "detector"), detectors, "DETECCION");
  }
  if (is(name, "cebo.interaction")) {
    const Label interactions[] = {{"connect", "CONEXION"},
                                  {"access", "ACCESO"},
                                  {"auth_attempt", "INTENTO DE ACCESO"},
                                  {"input", "ENTRADA"},
                                  {"disconnect", "DESCONEXION"}};
    return label(str(details, "interaction"), interactions, "INTERACCION");
  }
  const Label sanitizer[] = {{"sanitizador.audit", "AUDITORIA"},
                             {"sanitizador.clients", "CLIENTES"},
                             {"sanitizador.rules", "REGLAS"},
                             {"sanitizador.dns", "EVENTO DNS"}};
  return label(name, sanitizer, nullptr);
}
void OledView::observe(const cJSON &record, uint64_t sequence, bool live) {
  if (sequence <= cursor)
    return;
  const auto payload = field(&record, "payload");
  const auto severity = str(payload, "severity");
  if (!is(str(payload, "origin"), "real") ||
      !(is(severity, "warning") || is(severity, "error") ||
        is(severity, "critical")))
    return;
  const char *event_type =
      alert_type(str(payload, "name"), field(payload, "details"));
  const Label origins[] = {{"escudo", "ESCUDO"}, {"cebo", "CEBO"},
                           {"sanitizador", "SANITIZADOR"}};
  const auto event_origin = label(str(payload, "profile"), origins, nullptr);
  if (!event_type || !event_origin)
    return;
  cursor = sequence;
  type = event_type;
  origin = event_origin;
  uptime = number(&record, "uptime_ms");
  current_boot = live;
  new_alert = live;
  utc[0] = '\0';
  if (const auto stamp = str(&record, "timestamp"))
    // Fecha y hora completas de un registro validado, con precisión de segundos.
    snprintf(utc, sizeof(utc), "%.10s %.8sZ", stamp, stamp + 11);
}
bool OledView::show_alert(uint64_t now, bool pairing_code) {
  if (pairing_code) {
    alert_view = false;
    until = 0;
    return false;
  }
  if (new_alert) {
    new_alert = false;
    alert_view = true;
    until = now + AlertMs;
  } else if (!until) {
    until = now + StatusMs;
  } else if (now >= until) {
    alert_view = !alert_view;
    until = now + (alert_view ? AlertMs : StatusMs);
  }
  return alert_view;
}
static const char *link(const char *state) {
  const Label entries[] = {{"connected", "OK"},       {"connecting", "BUSC"},
                           {"disconnected", "NO"},   {"error", "ERR"},
                           {"advertising", "LISTO"}, {"stopped", "NO"}};
  return label(state, entries, "-");
}
static const char *cebo_link(const char *state) {
  return is(state, "error") ? "REINT" : link(state);
}
static const char *service(const cJSON *module, const char *name) {
  const Label entries[] = {{"running", "OK"},    {"starting", "INI"},
                           {"stopped", "PAR"},  {"degraded", "DEG"},
                           {"error", "ERR"},    {"unavailable", "-"}};
  return label(str(field(module, name), "status"), entries, "-");
}
static const char *diagnostic(const OledStatus &s) {
  const bool mqtt_connected = is(s.mqtt, "connected");
  const char *action = s.action_error;
  if ((s.configured && is(action, "connectivity_required")) ||
      (mqtt_connected && is(action, "mqtt_retry_rejected")))
    action = nullptr;
  const char *error = s.runtime.error ? s.runtime.error : action;
  if (is(error, "timeout"))
    return "FALLO DE TRANSICION";
  if (s.configuration_error)
    return "FALLO GUARDADO CONFIG";
  if (is(action, "connectivity_required"))
    return "CONFIGURE WIFI Y MQTT";
  if (is(action, "configuration_rejected"))
    return "CONFIG INVALIDA";
  if (s.runtime.profile == Profile::Cebo) {
    if (!s.configured)
      return "CONFIGURE WIFI Y MQTT";
    if (is(s.wifi, "error"))
      return "REINTENTANDO WIFI";
    if (is(s.mqtt, "error"))
      return is(s.discovery, "failed") ? "REINTENTO BUSQ. MQTT"
                                        : "REINTENTANDO MQTT";
    if (is(service(s.module, "http"), "ERR") ||
        is(service(s.module, "telnet"), "ERR"))
      return "FALLO DE SERVICIO";
  }
  if (s.runtime.profile == Profile::Sanitizador) {
    if (is(str(s.module, "upstream"), "error"))
      return "FALLO WIFI DE ORIGEN";
    if (is(service(s.module, "doh"), "ERR"))
      return "FALLO DE DOH";
    if (is(service(s.module, "dns"), "ERR"))
      return "FALLO DE DNS";
  }
  if (s.runtime.profile == Profile::Escudo &&
      is(str(s.module, "capture_status"), "error"))
    return "FALLO DE CAPTURA";
  if (s.journal_degraded)
    return "FALLO DE HISTORIAL";
  const Label errors[] = {{"resource_error", "FALLO DE RECURSOS"},
                          {"invalid_state", "ESTADO INCOMPATIBLE"},
                          {"mqtt_retry_rejected", "ESTADO INCOMPATIBLE"},
                          {"invalid_message", "DATOS INVALIDOS"},
                          {"not_implemented", "MODO NO DISPONIBLE"},
                          {"busy", "SISTEMA OCUPADO"}};
  return label(error, errors, error ? "ERROR DEL SISTEMA" : "");
}
OledFrame OledView::frame(const OledStatus &s, uint64_t now) const {
  OledFrame frame;
  auto &lines = frame.lines;
  const auto diag = diagnostic(s);
  const char *hint = *diag ? diag : s.pair_window ? "BLE EMPAREJAR" : "";
  if (alert_view) {
    if (origin) {
      snprintf(lines[0], sizeof(lines[0]), "ALERTA %s", origin);
      snprintf(lines[1], sizeof(lines[1]), "%s", type);
      if (*utc)
        snprintf(lines[2], sizeof(lines[2]), "%s", utc);
      else if (current_boot && now >= uptime) {
        const auto seconds = static_cast<unsigned long long>((now - uptime) / 1000);
        if (seconds >= 86400)
          snprintf(lines[2], sizeof(lines[2]), "HACE %llu D", seconds / 86400);
        else
          snprintf(lines[2], sizeof(lines[2]), "HACE %llu S", seconds);
      } else
        snprintf(lines[2], sizeof(lines[2]), "HORA DESCONOCIDA");
    } else {
      snprintf(lines[0], sizeof(lines[0]), "%s",
               s.journal_degraded ? "SIN ALERTAS LEIDAS" : "SIN ALERTAS");
    }
    snprintf(lines[3], sizeof(lines[3]), "%s", hint);
    return frame;
  }
  const Label phases[] = {{"idle", "REPOSO"}, {"ready", "LISTO"},
                          {"transitioning", "CAMBIO"}, {"error", "ERROR"}};
  snprintf(lines[0], sizeof(lines[0]), "%s %s",
           s.runtime.profile == Profile::Idle ? "SENTINEL" : profile_name(s.runtime.profile),
           label(s.runtime.phase, phases, "-"));
  switch (s.runtime.profile) {
  case Profile::Escudo: {
    const Label states[] = {{"running", "ACTIVA"}, {"starting", "INICIO"},
                            {"paused", "PAUSA"}, {"stopped", "PARADA"},
                            {"error", "ERROR"}};
    const auto coverage = field(s.module, "coverage");
    const auto capture = str(s.module, "capture_status");
    snprintf(lines[1], sizeof(lines[1]), "CAPTURA %s", label(capture, states, "-"));
    const auto channel = number(coverage, "channel");
    if (channel >= 1 && channel <= 14)
      snprintf(lines[2], sizeof(lines[2]), "CANAL %u BLE %s",
               static_cast<unsigned>(channel), link(s.ble));
    else
      snprintf(lines[2], sizeof(lines[2]), "CANAL - BLE %s", link(s.ble));
    if (!*hint) {
      const Label reasons[] = {{"ble_sync", "PAUSA POR BLE"},
                               {"channel_hop", "CAMBIO DE CANAL"},
                               {"target_change", "CAMBIO DE OBJETIVO"},
                               {"resource_error", "FALLO DE CAPTURA"}};
      hint = label(str(coverage, "pause_reason"), reasons, "");
    }
    break;
  }
  case Profile::Cebo:
    snprintf(lines[1], sizeof(lines[1]), "WIFI %s MQTT %s", cebo_link(s.wifi),
             is(s.mqtt, "disconnected") && is(s.discovery, "searching")
                 ? "BUSC"
                 : cebo_link(s.mqtt));
    snprintf(lines[2], sizeof(lines[2]), "HTTP %s TELNET %s",
             service(s.module, "http"), service(s.module, "telnet"));
    if (!*hint && s.cebo_lan_ipv4 && is(s.wifi, "connected")) {
      char address[Ipv4TextSize];
      format_ipv4(s.cebo_lan_ipv4, address);
      snprintf(lines[3], sizeof(lines[3]), "IP %s", address);
    }
    break;
  case Profile::Sanitizador: {
    const Label gateway[] = {{"stopped", "PARADA"}, {"starting", "INICIO"},
                             {"running", "ACTIVA"}, {"degraded", "DEGRAD"},
                             {"error", "ERROR"}};
    snprintf(lines[1], sizeof(lines[1]), "PASARELA %s",
             label(str(s.module, "gateway_status"), gateway, "-"));
    const auto clients = field(s.module, "client_count");
    const auto upstream = link(str(s.module, "upstream"));
    if (integer(clients)) {
      const auto count = static_cast<unsigned long long>(clients->valuedouble);
      if (count <= 99999)
        snprintf(lines[2], sizeof(lines[2]), "WIFI %s CLI %llu", upstream, count);
      else
        snprintf(lines[2], sizeof(lines[2]), "WIFI %s CLI >99999", upstream);
    } else
      snprintf(lines[2], sizeof(lines[2]), "WIFI %s CLI -", upstream);
    break;
  }
  case Profile::Idle:
    snprintf(lines[1], sizeof(lines[1]), "BLE %s", link(s.ble));
    if (s.cebo_available && !s.configured)
      snprintf(lines[2], sizeof(lines[2]), "CEBO SIN CONFIG");
    break;
  }
  if (*hint)
    snprintf(lines[3], sizeof(lines[3]), "%s", hint);
  return frame;
}
} // namespace sentinel
