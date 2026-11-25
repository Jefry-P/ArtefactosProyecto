#include "include/sanitizador.hpp"
#include <cstring>
#include <initializer_list>
namespace sentinel::sanitizador {
// Borra la copia de la contraseña: nunca debe quedar en buffers temporales.
static void wipe(UpstreamConfig &c) {
  volatile char *p = c.password;
  for (size_t i = 0; i < sizeof(c.password); ++i)
    p[i] = 0;
}
// Copia un string del contrato con límite de bytes y sin NUL interno.
static bool copy_text(const cJSON *item, char *out, size_t capacity,
                      size_t min_length) {
  if (!cJSON_IsString(item) || !item->valuestring)
    return false;
  size_t n = strnlen(item->valuestring, capacity);
  if (n >= capacity || n < min_length)
    return false;
  memcpy(out, item->valuestring, n);
  out[n] = 0;
  return true;
}

bool Sanitizador::init(ModuleContext &c) {
  // Solo se prepara el estado: la radio pertenece al gestor y se concede al
  // entrar en el modo.
  context = &c;
  return true;
}

bool Sanitizador::start() {
  if (!context)
    return false;
  active = true;
  link = "disconnected";
  // Entrar al modo es una orden explícita; si ya se aceptó una red en este
  // arranque se vuelve a pedir STA. Nunca se inicia AP, NAT, DNS ni DoH aquí.
  if (has_upstream && !request_sta())
    link = "error";
  return true;
}

bool Sanitizador::request_sta() {
  if (!context->resources().configure_upstream(upstream))
    return false;
  link = "connecting";
  return true;
}

void Sanitizador::request_stop() {
  // Todavía no hay tareas, sockets ni servicios propios que esperar. El
  // supervisor libera STA después de que stopped() devuelva true. Cuando
  // existan trabajos de auditoría (tarea 1.3), aquí se cancelan y stopped()
  // seguirá en false hasta que terminen.
  active = false;
  link = "disconnected";
}

void Sanitizador::configure_upstream(const ModuleCommand &cmd,
                                     ModuleReply &reply) {
  UpstreamConfig next = {};
  // Límites del contrato: ssid 1–32 bytes, wifi_password 0–63 bytes.
  if (!copy_text(cJSON_GetObjectItemCaseSensitive(cmd.args, "ssid"),
                 next.ssid, sizeof(next.ssid), 1) ||
      !copy_text(cJSON_GetObjectItemCaseSensitive(cmd.args, "wifi_password"),
                 next.password, sizeof(next.password), 0)) {
    wipe(next);
    reply.error = "invalid_args";
    return;
  }
  // TODO(1.2): guardar y hacer commit en NVS oficial ANTES de confirmar;
  // ante fallo responder resource_error y conservar la configuración anterior.
  UpstreamConfig previous = upstream;
  bool had_previous = has_upstream;
  upstream = next;
  has_upstream = true;
  wipe(next);
  if (!request_sta()) {
    wipe(upstream);
    upstream = previous;
    has_upstream = had_previous;
    wipe(previous);
    link = "error";
    reply.error = "resource_error";
    return;
  }
  wipe(previous);
  // Resultado null: la app comprueba el subestado real con get_state.
}

void Sanitizador::handle(const ModuleCommand &cmd, ModuleReply &reply) {
  if (!active) {
    reply.error = "invalid_state";
    return;
  }
  if (!strcmp(cmd.operation, "sanitizador.configure_upstream"))
    configure_upstream(cmd, reply);
  else
    // audit/audit_result (1.3–1.4), configure_ap, gateway_*, clients,
    // configure_doh y rules.* llegan en sus encargos.
    reply.error = "not_implemented";
}

void Sanitizador::radio_event(const RadioEvent &event) {
  switch (event.kind) {
  case RadioEvent::Kind::Connected:
    // Asociado, pero sin IPv4 todavía no hay salida útil.
    link = "connecting";
    break;
  case RadioEvent::Kind::GotIp:
    link = "connected";
    break;
  case RadioEvent::Kind::Disconnected:
    link = has_upstream ? "connecting" : "disconnected";
    break;
  default:
    // Frames, scans y clientes AP no pertenecen a este incremento.
    break;
  }
}

void Sanitizador::tick(uint64_t) {
  if (!active)
    return;
  RadioEvent event;
  for (size_t i = 0; i < RadioQueueSize && context->resources().poll(event);
       ++i)
    radio_event(event);
}

void Sanitizador::snapshot(ModuleSnapshot &out) const {
  // Objeto exacto V2SanitizadorModule. Los servicios no implementados se
  // anuncian como no disponibles: no se promete protección inexistente.
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador");
  cJSON_AddStringToObject(j, "upstream", link);
  cJSON_AddStringToObject(j, "audit_status", "idle");
  cJSON_AddNullToObject(j, "audit_job_id");
  cJSON_AddStringToObject(j, "gateway_status", "stopped");
  for (const char *name : {"ap", "dhcp", "nat", "dns", "doh"}) {
    auto s = cJSON_AddObjectToObject(j, name);
    cJSON_AddBoolToObject(s, "available", false);
    cJSON_AddStringToObject(s, "status", "unavailable");
  }
  cJSON_AddNumberToObject(j, "client_count", 0);
  cJSON_AddNumberToObject(j, "rule_count", 0);
  if (!j || !cJSON_PrintPreallocated(j, out.state, sizeof(out.state), false))
    out.state[0] = 0;
  cJSON_Delete(j);
  // Ninguna capacidad real todavía: la pasarela protegida llega con DoH.
  out.capabilities = {};
  out.target_selected = false;
}
} // namespace sentinel::sanitizador

extern "C" sentinel::Module *sentinel_sanitizador_module() {
  static sentinel::sanitizador::Sanitizador module;
  return &module;
}
