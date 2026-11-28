#include "include/sanitizador.hpp"
#include "include/upstream_store.hpp"
#include <cstdio>
#include <cstring>
#include <initializer_list>
namespace sentinel::sanitizador {
// Borra copias de la contraseña: nunca deben quedar en buffers temporales.
static void wipe(UpstreamConfig &c) {
  volatile auto *p = reinterpret_cast<volatile char *>(&c);
  for (size_t i = 0; i < sizeof(c); ++i)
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

void Sanitizador::restore() {
  UpstreamConfig loaded;
  switch (load_upstream(loaded)) {
  case UpstreamLoad::Loaded:
    wipe(upstream);
    upstream = loaded;
    has_upstream = true;
    break;
  case UpstreamLoad::Missing:
    break; // no configurado
  case UpstreamLoad::Error:
    // Una red válida ya aceptada en este arranque no se descarta por un fallo
    // transitorio de lectura. El error se informa sin borrar ni formatear.
    diagnostic = "resource_error";
    break;
  }
  wipe(loaded);
}

bool Sanitizador::start() {
  if (!context)
    return false;
  active = true;
  link = "disconnected";
  diagnostic = nullptr;
  // Se recupera la configuración, pero no se inicia STA, AP, NAT, DNS ni DoH:
  // la conexión la pide una orden explícita (configure_upstream o, en 1.3,
  // sanitizador.audit).
  restore();
  return true;
}

bool Sanitizador::request_sta(const UpstreamConfig &c) {
  if (!context->resources().configure_upstream(c))
    return false;
  link = "connecting";
  return true;
}

void Sanitizador::request_stop() {
  // Todavía no hay tareas, sockets ni servicios propios que esperar. El
  // supervisor libera STA después de que stopped() devuelva true. Cuando
  // existan trabajos de auditoría (1.3), aquí se cancelan y stopped() seguirá
  // en false hasta que terminen.
  active = false;
  link = "disconnected";
  diagnostic = nullptr;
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
  // 1) Commit en NVS antes de confirmar. Si falla, nada cambia.
  if (!save_upstream(next)) {
    wipe(next);
    reply.error = "resource_error";
    return;
  }
  // 2) Pedir STA con la red nueva. Si el gestor la rechaza, se deshace el
  //    guardado para que NVS siga reflejando la configuración anterior.
  if (!request_sta(next)) {
    bool rolled_back = has_upstream ? save_upstream(upstream) : erase_upstream();
    if (!rolled_back)
      diagnostic = "resource_error";
    wipe(next);
    link = "error";
    reply.error = "resource_error";
    return;
  }
  wipe(upstream);
  upstream = next;
  has_upstream = true;
  wipe(next);
  // Resultado null: la app comprueba el subestado real con get_state.
}

void Sanitizador::handle(const ModuleCommand &cmd, ModuleReply &reply) {
  if (!active) {
    reply.error = "invalid_state";
    return;
  }
  // El gate del núcleo ya exige BLE autorizado para sanitizador.*; MQTT nunca
  // llega aquí con estas operaciones.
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
    // El gestor reintenta con backoff mientras la red siga configurada.
    if (strcmp(link, "disconnected"))
      link = "connecting";
    break;
  default:
    // Frames, scans y clientes AP no pertenecen a este incremento.
    break;
  }
}

void Sanitizador::flush_event() {
  if (!diagnostic)
    return;
  char details[96];
  snprintf(details, sizeof(details),
           "{\"status_code\":\"%s\",\"resource\":\"system\"}", diagnostic);
  // Si la cola común está llena se reintenta en el siguiente tick.
  if (context->emit_event("system.status", "warning", details))
    diagnostic = nullptr;
}

void Sanitizador::tick(uint64_t) {
  if (!active)
    return;
  RadioEvent event;
  for (size_t i = 0; i < RadioQueueSize && context->resources().poll(event);
       ++i)
    radio_event(event);
  flush_event();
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
