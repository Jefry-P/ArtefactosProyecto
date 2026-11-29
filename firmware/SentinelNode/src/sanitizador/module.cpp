#include "include/sanitizador.hpp"
#include "include/upstream_store.hpp"
#include <cstdio>
#if SENTINEL_SANITIZADOR_SELFTEST
#include <sys/time.h>
#include <ctime>
#endif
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
  if (worker_busy)
    return false; // la auditoría anterior aún no ha liberado su tarea
  active = true;
  link = "disconnected";
  diagnostic = nullptr;
  audit = Audit::Idle;
  job_id[0] = 0;
  cancel = false;
  event_pending = false;
#if SENTINEL_SANITIZADOR_SELFTEST
  selftest_step = 0;
  std::printf("[SANITIZADOR SELFTEST] modo activo; iniciando autoprueba\n");
#endif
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
#if SENTINEL_SANITIZADOR_SELFTEST
  if (audit == Audit::WaitingLink || audit == Audit::Running)
    std::printf("[SANITIZADOR SELFTEST] salida durante auditoria %s: "
                "cancelando\n", job_id);
#endif
  // Cancela la auditoría en curso. stopped() sigue en false hasta que la
  // tarea worker termina su prueba actual (como mucho ~5 s) y suelta sus
  // sockets; después el supervisor libera STA. Nunca se arranca AP aquí.
  cancel = true;
  audit = Audit::Idle;
  event_pending = false;
  active = false;
  link = "disconnected";
  diagnostic = nullptr;
}

void Sanitizador::configure_upstream(const ModuleCommand &cmd,
                                     ModuleReply &reply) {
  if (audit == Audit::WaitingLink || audit == Audit::Running) {
    reply.error = "busy"; // no se cambia la red bajo una auditoría
    return;
  }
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

// ---------------------------------------------------------------- auditoría
void Sanitizador::start_audit(const ModuleCommand &cmd, ModuleReply &reply) {
  if (audit == Audit::WaitingLink || audit == Audit::Running || worker_busy) {
    reply.error = "busy";
    return;
  }
  AuditTargets next;
  if (!parse_audit_targets(cmd.args, next) || !cmd.command_id ||
      strnlen(cmd.command_id, sizeof(job_id)) >= sizeof(job_id)) {
    reply.error = "invalid_args";
    return;
  }
  if (!has_upstream) {
    reply.error = "upstream_unavailable"; // primero configure_upstream
    return;
  }
  // Conexión para auditar: STA sí, AP/NAT/DNS/DoH no.
  if (strcmp(link, "connected") && strcmp(link, "connecting") &&
      !request_sta(upstream)) {
    reply.error = "resource_error";
    return;
  }
  targets = next;
  snprintf(job_id, sizeof(job_id), "%s", cmd.command_id);
  cancel = false;
  audit = Audit::WaitingLink;
  link_deadline = context->now_ms() + AuditConnectTimeoutMs;
  if (!strcmp(link, "connected") && !launch_worker()) {
    audit = Audit::Error;
    reply.error = "resource_error";
    return;
  }
  // applied = trabajo iniciado; el núcleo devuelve {kind:"job",job_id}.
  reply.job = true;
}

bool Sanitizador::launch_worker() {
  probes = {};
  probes.targets = targets;
  worker_done = false;
  worker_busy = true;
  if (!spawn_audit_task(worker, this)) {
    worker_busy = false;
    return false;
  }
  audit = Audit::Running;
#if SENTINEL_SANITIZADOR_SELFTEST
  std::printf("[SANITIZADOR SELFTEST] auditoria %s EN CURSO "
              "(para 2.2: pulsa el boton ahora)\n", job_id);
#endif
  return true;
}

void Sanitizador::worker(void *arg) {
  auto self = static_cast<Sanitizador *>(arg);
  run_audit_probes(self->probes, self->cancel);
  self->worker_done = true;
  self->worker_busy = false; // último acceso de la tarea al módulo
}

void Sanitizador::finish_audit(const AuditResult &r) {
  last = r;
  has_last = true;
  audit = Audit::Complete;
  event_pending = true;
#if SENTINEL_SANITIZADOR_SELFTEST
  if (auto j = audit_result_json(r)) {
    char text[ModuleJsonBytes + 1];
    if (cJSON_PrintPreallocated(j, text, sizeof(text), false))
      std::printf("[SANITIZADOR SELFTEST] resultado %s\n", text);
    cJSON_Delete(j);
  }
#endif
}

void Sanitizador::tick_audit(uint64_t now) {
  if (audit == Audit::WaitingLink) {
    if (!strcmp(link, "connected")) {
      if (!launch_worker())
        audit = Audit::Error;
    } else if (now >= link_deadline) {
      finish_audit(no_upstream_result(job_id, now));
    }
  } else if (audit == Audit::Running && worker_done) {
    AuditResult r;
    snprintf(r.job_id, sizeof(r.job_id), "%s", job_id);
    r.dns = classify_dns(probes.dns);
    r.https = classify_https(probes.https);
    r.portal = classify_portal(probes.portal);
    r.connectivity = summarize_connectivity(r.dns, r.https, r.portal);
    r.completed_uptime_ms = now;
    // Una prueba que no pudo ejecutarse por memoria se informa también como
    // diagnóstico del sistema, sin culpar al destino.
    if (audit_resource_error(probes.https, probes.portal))
      diagnostic = "resource_error";
    finish_audit(r);
  }
}

void Sanitizador::audit_result(const ModuleCommand &cmd, ModuleReply &reply) {
  auto id = cJSON_GetObjectItemCaseSensitive(cmd.args, "job_id");
  if (!cJSON_IsString(id) || !id->valuestring) {
    reply.error = "invalid_args";
    return;
  }
  auto body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "kind", "sanitizador.audit");
  // Solo se retiene la última auditoría. null = en curso o no retenida; el
  // estado (audit_status/audit_job_id) distingue ambos casos.
  if (has_last && audit == Audit::Complete && !strcmp(last.job_id, id->valuestring))
    cJSON_AddItemToObject(body, "audit", audit_result_json(last));
  else
    cJSON_AddNullToObject(body, "audit");
  if (!cJSON_PrintPreallocated(body, reply.result, sizeof(reply.result), false))
    reply.error = "resource_error";
  cJSON_Delete(body);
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
  else if (!strcmp(cmd.operation, "sanitizador.audit"))
    start_audit(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.audit_result"))
    audit_result(cmd, reply);
  else
    // configure_ap, gateway_*, clients, configure_doh y rules.* llegan en
    // sus encargos.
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

void Sanitizador::flush_events() {
  if (event_pending) {
    auto details = audit_result_json(last);
    char text[ModuleJsonBytes + 1];
    bool printed = details && cJSON_PrintPreallocated(details, text,
                                                      sizeof(text), false);
    cJSON_Delete(details);
    // Si la cola común está llena se reintenta en el siguiente tick.
    if (!printed ||
        context->emit_event("sanitizador.audit", audit_severity(last), text))
      event_pending = false;
  }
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
  tick_audit(context->now_ms());
  flush_events();
#if SENTINEL_SANITIZADOR_SELFTEST
  selftest_tick();
#endif
}

void Sanitizador::snapshot(ModuleSnapshot &out) const {
  // Objeto exacto V2SanitizadorModule. Los servicios no implementados se
  // anuncian como no disponibles: no se promete protección inexistente.
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador");
  cJSON_AddStringToObject(j, "upstream", link);
  const char *status = audit == Audit::WaitingLink || audit == Audit::Running
                           ? "running"
                       : audit == Audit::Complete ? "complete"
                       : audit == Audit::Error    ? "error"
                                                  : "idle";
  cJSON_AddStringToObject(j, "audit_status", status);
  if (job_id[0])
    cJSON_AddStringToObject(j, "audit_job_id", job_id);
  else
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
  // El módulo Sanitizador es real (auditoría). La pasarela aún responde
  // not_implemented y su estado/servicios siguen "unavailable": la capacidad
  // no anuncia protección, solo que el modo y sus órdenes están disponibles.
  out.capabilities = {};
  out.capabilities.sanitizador = true;
  out.target_selected = false;
}

#if SENTINEL_SANITIZADOR_SELFTEST
// Solo laboratorio: recorre configure_upstream → audit (HTTPS válido) →
// audit (HTTPS inválido) usando el mismo handle() que las órdenes BLE.
void Sanitizador::selftest_tick() {
  if (!active || selftest_step >= 3 || audit == Audit::WaitingLink ||
      audit == Audit::Running)
    return;
  // Hora de laboratorio solo si nadie ha fijado una válida con set_time.
  if (std::time(nullptr) < 1735689600) {
    timeval tv = {};
    tv.tv_sec = time_t(SELFTEST_EPOCH);
    settimeofday(&tv, nullptr);
  }
  ModuleReply reply;
  cJSON *args = cJSON_CreateObject();
  if (selftest_step == 0) {
    cJSON_AddStringToObject(args, "ssid", SELFTEST_SSID);
    cJSON_AddStringToObject(args, "wifi_password", SELFTEST_PASSWORD);
    handle({"sanitizador.configure_upstream", args, "selftest-config"}, reply);
    std::printf("[SANITIZADOR SELFTEST] configure_upstream: %s\n",
                reply.error ? reply.error : "applied");
  } else {
    cJSON_AddStringToObject(args, "dns_name", SELFTEST_DNS);
    cJSON_AddStringToObject(args, "https_url", selftest_step == 1
                                                   ? SELFTEST_HTTPS_OK
                                                   : SELFTEST_HTTPS_BAD);
    cJSON_AddStringToObject(args, "portal_url", SELFTEST_PORTAL);
    const char *id = selftest_step == 1 ? "selftest-https-ok" : "selftest-https-bad";
    handle({"sanitizador.audit", args, id}, reply);
    std::printf("[SANITIZADOR SELFTEST] audit %s: %s\n", id,
                reply.error ? reply.error : "job aceptado");
  }
  cJSON_Delete(args);
  // Un error detiene la secuencia para no repetir en bucle.
  selftest_step = reply.error ? 3 : selftest_step + 1;
  if (selftest_step == 3)
    std::printf("[SANITIZADOR SELFTEST] secuencia terminada\n");
}
#endif
} // namespace sentinel::sanitizador

extern "C" sentinel::Module *sentinel_sanitizador_module() {
  static sentinel::sanitizador::Sanitizador module;
  return &module;
}
