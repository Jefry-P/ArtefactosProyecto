#include "include/sanitizador.hpp"
#include "include/ap_store.hpp"
#include "include/dns_server.hpp"
#include "include/doh_store.hpp"
#include "include/doh_transport.hpp"
#include "include/psram.hpp"
#include "include/rules_store.hpp"
#include "include/traffic.hpp"
#include "include/upstream_store.hpp"
#include <cstdio>
#if SENTINEL_SANITIZADOR_SELFTEST
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#endif
#endif
#include <cstring>
#include <initializer_list>
#include <utility>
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
  // Motor DNS y reglas (~35 KB) en PSRAM, una sola vez por arranque.
  if (!rules)
    rules = psram_new<RuleSet>();
  if (!dns)
    dns = psram_new<DnsEngine>();
  if (!doh)
    doh = psram_new<DohCore>();
  if (dns)
    dns->set_resolver(doh); // único resolvedor: DoH; nunca DNS plano
  return rules && dns && doh;
}

bool Sanitizador::stopped() const {
  // También espera a que la tarea DNS cierre sus sockets.
  return !active && !worker_busy && dns_server_stopped() &&
         doh_transport_stopped();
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
    report("resource_error", "system");
    break;
  }
  wipe(loaded);
  ApConfig saved_ap;
  switch (load_ap(saved_ap)) {
  case ApLoad::Loaded:
    ap = saved_ap;
    has_ap = true;
    break;
  case ApLoad::Missing:
    break;
  case ApLoad::Error:
    report("resource_error", "ap"); // sin borrar ni formatear
    break;
  }
  volatile auto *b = reinterpret_cast<volatile char *>(&saved_ap);
  for (size_t i = 0; i < sizeof(saved_ap); ++i)
    b[i] = 0;
  // Reglas DNS aceptadas: se recuperan sin arrancar el servidor DNS.
  if (rules)
    switch (load_rules(*rules)) {
    case RulesLoad::Loaded:
    case RulesLoad::Missing:
      break;
    case RulesLoad::Error:
      report("resource_error", "dns"); // se conservan las de RAM; sin borrar
      break;
    }
  // Endpoint y CA DoH aceptados: se recuperan sin conectar.
  if (doh) {
    DohConfig *saved = psram_new<DohConfig>();
    if (saved) {
      switch (load_doh(*saved)) {
      case DohLoad::Loaded:
        doh->configure(*saved);
        break;
      case DohLoad::Missing:
        break;
      case DohLoad::Error:
        report("resource_error", "doh"); // sin borrar ni formatear
        break;
      }
      psram_delete(saved);
    }
  }
}

bool Sanitizador::start() {
  if (!context)
    return false;
  if (!stopped())
    return false;
  radio_drops = context->resources().dropped();
  active = true;
  link = "disconnected";
  diagnostic = nullptr;
  audit = Audit::Idle;
  job_id[0] = 0;
  cancel = false;
  event_pending = false;
  gateway = Gateway::Stopped;
  nat_on = false;
  sta_ip = sta_mask = 0;
  clients.clear();
  dns_state = Dns::Stopped;
  doh_started = false;
#if SENTINEL_SANITIZADOR_SELFTEST
  selftest_step = 0;
  std::printf("[SANITIZADOR SELFTEST] modo activo; iniciando autoprueba\n");
#endif
  // Se recupera la configuración, pero no se inicia STA, AP, NAT, DNS ni DoH:
  // la conexión la pide una orden explícita (configure_upstream,
  // sanitizador.audit o sanitizador.gateway_start).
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
  // El supervisor libera AP/DHCP/NAT/STA al salir; aquí se sueltan los
  // hooks de la netif y la tabla transitoria de clientes.
  close_gateway();
  active = false;
  link = "disconnected";
  diagnostic = nullptr;
}

void Sanitizador::configure_upstream(const ModuleCommand &cmd,
                                     ModuleReply &reply) {
  if (audit == Audit::WaitingLink || audit == Audit::Running ||
      gateway_active()) {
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
  invalidate_audit();
  sta_ip = sta_mask = 0;
  if (!request_sta(next)) {
    bool rolled_back = has_upstream ? save_upstream(upstream) : erase_upstream();
    if (!rolled_back)
      report("resource_error", "system");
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
  audit_clock = context->utc_revision();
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
  run_audit_probes(self->probes, self->cancel, *self->context);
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
      report("resource_error", "audit");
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
  else if (!strcmp(cmd.operation, "sanitizador.configure_ap"))
    configure_ap(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.gateway_start"))
    gateway_start(reply);
  else if (!strcmp(cmd.operation, "sanitizador.gateway_stop"))
    gateway_stop(reply);
  else if (!strcmp(cmd.operation, "sanitizador.clients"))
    list_clients(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.rules.put"))
    rules_put(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.rules.remove"))
    rules_remove(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.rules.list"))
    rules_list(cmd, reply);
  else if (!strcmp(cmd.operation, "sanitizador.configure_doh"))
    configure_doh(cmd, reply);
  else
    reply.error = "not_implemented";
}

void Sanitizador::invalidate_audit() {
  if (audit == Audit::Running) {
    cancel = true;
    audit = Audit::Error;
  } else if (audit == Audit::Complete) {
    audit = Audit::Idle;
    job_id[0] = 0;
  }
}

void Sanitizador::radio_event(const RadioEvent &event) {
  switch (event.kind) {
  case RadioEvent::Kind::Connected:
    invalidate_audit();
    sta_ip = sta_mask = 0;
    // Asociado, pero sin IPv4 todavía no hay salida útil.
    link = "connecting";
    break;
  case RadioEvent::Kind::GotIp:
    if (!has_upstream || strcmp(upstream.ssid, event.upstream_ssid) ||
        !event.ipv4 || !event.netmask) {
      invalidate_audit();
      link = "connecting";
      sta_ip = sta_mask = 0;
      break;
    }
    if (sta_ip != event.ipv4 || sta_mask != event.netmask ||
        sta_gateway != event.gateway || memcmp(sta_bssid, event.peer, sizeof(sta_bssid)))
      invalidate_audit();
    sta_gateway = event.gateway;
    memcpy(sta_bssid, event.peer, sizeof(sta_bssid));
    link = "connected";
    sta_ip = event.ipv4; // subred upstream para detectar solapamiento
    sta_mask = event.netmask;
    break;
  case RadioEvent::Kind::Disconnected:
    invalidate_audit();
    sta_ip = sta_mask = 0;
    // El gestor reintenta con backoff mientras la red siga configurada.
    if (strcmp(link, "disconnected"))
      link = "connecting";
    break;
  case RadioEvent::Kind::ApClientConnected:
    if (gateway_active() && !clients.add(event.peer, context->now_ms()))
      report("capacity_exceeded", "ap");
    break;
  case RadioEvent::Kind::ApClientDisconnected:
    clients.remove(event.peer);
    break;
  default:
    break; // frames y scans pertenecen al Escudo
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
           "{\"status_code\":\"%s\",\"resource\":\"%s\"}", diagnostic,
           diagnostic_resource);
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
  auto drops = context->resources().dropped();
  if (drops != radio_drops) {
    radio_drops = drops;
    invalidate_audit();
    link = "connecting";
    sta_ip = sta_mask = 0;
  }
  if ((audit == Audit::Complete || audit == Audit::Running) &&
      audit_clock != context->utc_revision())
    invalidate_audit();
  if (dns_state == Dns::Starting || dns_state == Dns::Running) {
    if (dns_server_running())
      dns_state = Dns::Running;
    else if (dns_server_stopped()) {
      dns_state = Dns::Error;
      report("resource_error", "dns");
    }
  }
  if (!gateway_active()) {
    dns_server_stopped();
    doh_transport_stopped();
  }
  tick_audit(context->now_ms());
  tick_gateway(context->now_ms());
  tick_doh(context->now_ms());
  flush_events();
  flush_dns_events();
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
  // Contrato: "running" exige upstream conectado y AP/DHCP/NAT/DNS/DoH en
  // marcha. Si falta cualquiera (p. ej. DoH caído), la pasarela con NAT se
  // anuncia "degraded": enruta, pero no está protegida.
  bool audit_ok = audit == Audit::Complete && audit_clock &&
                  audit_clock == context->utc_revision() &&
                  last.dns.status == CheckStatus::Ok &&
                  last.https.status == CheckStatus::Ok &&
                  last.portal.status == CheckStatus::Ok;
  bool dns_protection = audit_ok && !strcmp(link, "connected") &&
                        dns_running() && !strcmp(doh_status(), "running");
  const char *gw = gateway == Gateway::Starting ? "starting"
                   : gateway == Gateway::Running
                       ? (dns_protection ? "running" : "degraded")
                   : gateway == Gateway::Degraded ? "degraded"
                   : gateway == Gateway::Error    ? "error"
                                                  : "stopped";
  cJSON_AddStringToObject(j, "gateway_status", gw);
  // AP y DHCP existen desde gateway_start; NAT solo cuando hay salida.
  const char *ap_status = gateway_active()           ? "running"
                          : gateway == Gateway::Error ? "error"
                                                      : "stopped";
  const char *nat_status = nat_on                       ? "running"
                           : gateway == Gateway::Starting ? "starting"
                           : gateway == Gateway::Error    ? "error"
                                                          : "stopped";
  for (auto [name, value] : {std::pair{"ap", ap_status},
                             std::pair{"dhcp", ap_status},
                             std::pair{"nat", nat_status}}) {
    auto s = cJSON_AddObjectToObject(j, name);
    cJSON_AddBoolToObject(s, "available", true);
    cJSON_AddStringToObject(s, "status", value);
  }
  // DNS local (encargo C): estado real de la tarea y sus sockets.
  auto d = cJSON_AddObjectToObject(j, "dns");
  cJSON_AddBoolToObject(d, "available", dns != nullptr);
  cJSON_AddStringToObject(
      d, "status",
      !dns                                                  ? "unavailable"
      : dns_running()                                       ? "running"
      : dns_state == Dns::Starting                            ? "starting"
      : dns_state == Dns::Error ||
              (dns_state == Dns::Running && !dns_server_running())
          ? "error"
          : "stopped");
  // DoH (encargo D): salud real del resolvedor cifrado.
  auto doh_state = cJSON_AddObjectToObject(j, "doh");
  cJSON_AddBoolToObject(doh_state, "available", doh != nullptr);
  cJSON_AddStringToObject(doh_state, "status", doh_status());
  cJSON_AddNumberToObject(j, "client_count", double(clients.count()));
  cJSON_AddNumberToObject(j, "rule_count", rules ? double(rules->count()) : 0);
  if (!j || !cJSON_PrintPreallocated(j, out.state, sizeof(out.state), false))
    out.state[0] = 0;
  cJSON_Delete(j);
  // Auditoría y pasarela reales. DNS/DoH siguen "unavailable": la capacidad
  // indica que el modo y sus órdenes están disponibles, no protección DNS.
  out.capabilities = {};
  out.capabilities.sanitizador = true;
  out.target_selected = false;
}

#if SENTINEL_SANITIZADOR_SELFTEST
// Solo laboratorio: recorre configure_upstream → audit (HTTPS válido) →
// audit (HTTPS inválido) usando el mismo handle() que las órdenes BLE.
void Sanitizador::selftest_tick() {
  // Pasos: 0 upstream, 1 audit OK, 2 audit BAD, 3 configure_ap, 4 gateway,
  // 5 en marcha (lista clientes cada 10 s), 6 fin. Los pasos 3–5 solo existen
  // si sanitizador_selftest.h define SELFTEST_AP_SSID/SELFTEST_AP_PASSWORD.
#if defined(SELFTEST_AP_SSID) && defined(SELFTEST_AP_PASSWORD)
  constexpr int Last = 6;
#else
  constexpr int Last = 3;
#endif
  if (!active || selftest_step >= Last || audit == Audit::WaitingLink ||
      audit == Audit::Running)
    return;
  // El laboratorio confirma UTC mediante set_time por BLE en este arranque.
  if (!context->utc_confirmed())
    return;
  static uint64_t next_clients = 0;
  ModuleReply reply;
  cJSON *args = cJSON_CreateObject();
  if (selftest_step == 0) {
    cJSON_AddStringToObject(args, "ssid", SELFTEST_SSID);
    cJSON_AddStringToObject(args, "wifi_password", SELFTEST_PASSWORD);
    handle({"sanitizador.configure_upstream", args, "selftest-config"}, reply);
    std::printf("[SANITIZADOR SELFTEST] configure_upstream: %s\n",
                reply.error ? reply.error : "applied");
  } else if (selftest_step <= 2) {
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
#if defined(SELFTEST_AP_SSID) && defined(SELFTEST_AP_PASSWORD)
  else if (selftest_step == 3) {
    cJSON_AddStringToObject(args, "ssid", SELFTEST_AP_SSID);
    cJSON_AddStringToObject(args, "wifi_password", SELFTEST_AP_PASSWORD);
    cJSON_AddStringToObject(args, "ipv4", "192.168.50.1");
    cJSON_AddStringToObject(args, "netmask", "255.255.255.0");
    handle({"sanitizador.configure_ap", args, "selftest-ap"}, reply);
    std::printf("[SANITIZADOR SELFTEST] configure_ap: %s\n",
                reply.error ? reply.error : "applied");
#ifdef SELFTEST_BLOCK_DOMAIN
    // Encargo C: regla de bloqueo de laboratorio (con subdominios).
    if (!reply.error) {
      cJSON *rule = cJSON_CreateObject();
      cJSON_AddStringToObject(rule, "rule_id", "selftest-block");
      cJSON_AddStringToObject(rule, "domain", SELFTEST_BLOCK_DOMAIN);
      cJSON_AddStringToObject(rule, "action", "block");
      cJSON_AddBoolToObject(rule, "include_subdomains", true);
      ModuleReply put;
      handle({"sanitizador.rules.put", rule, "selftest-rule"}, put);
      cJSON_Delete(rule);
      std::printf("[SANITIZADOR SELFTEST] rules.put %s: %s\n",
                  SELFTEST_BLOCK_DOMAIN, put.error ? put.error : "applied");
    }
#endif
#if defined(SELFTEST_DOH_ENDPOINT) && defined(SELFTEST_DOH_CA)
    // Encargo D: endpoint DoH autorizado y su CA raíz (PEM).
    if (!reply.error) {
      cJSON *cfg = cJSON_CreateObject();
      cJSON_AddStringToObject(cfg, "endpoint", SELFTEST_DOH_ENDPOINT);
      cJSON_AddStringToObject(cfg, "ca_certificate", SELFTEST_DOH_CA);
      ModuleReply set;
      handle({"sanitizador.configure_doh", cfg, "selftest-doh"}, set);
      cJSON_Delete(cfg);
      std::printf("[SANITIZADOR SELFTEST] configure_doh: %s\n",
                  set.error ? set.error : "applied");
    }
#endif
  } else if (selftest_step == 4) {
    handle({"sanitizador.gateway_start", args, "selftest-gateway"}, reply);
    std::printf("[SANITIZADOR SELFTEST] gateway_start: %s (conecta un "
                "cliente al AP)\n", reply.error ? reply.error : "applied");
    next_clients = 0;
  } else if (selftest_step == 5) {
    uint64_t now = context->now_ms();
    if (now >= next_clients) {
      next_clients = now + 10000;
      ModuleSnapshot snap;
      snapshot(snap);
      std::printf("[SANITIZADOR SELFTEST] estado %s\n", snap.state);
#if defined(ESP_PLATFORM)
      std::printf("[SANITIZADOR SELFTEST] memoria interna libre=%u mayor=%u "
                  "psram=%u\n",
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                  unsigned(heap_caps_get_largest_free_block(
                      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
#endif
      cJSON_AddNullToObject(args, "after");
      cJSON_AddNumberToObject(args, "limit", 4);
      handle({"sanitizador.clients", args, "selftest-clients"}, reply);
      std::printf("[SANITIZADOR SELFTEST] clientes %s\n",
                  reply.error ? reply.error : reply.result);
    }
    cJSON_Delete(args);
    if (!gateway_active() && gateway != Gateway::Starting)
      selftest_step = Last; // pasarela detenida o en error: fin
    return;                 // se queda listando mientras dure el modo
  }
#endif
  cJSON_Delete(args);
  // Un error detiene la secuencia para no repetir en bucle.
  selftest_step = reply.error ? Last : selftest_step + 1;
  if (selftest_step == Last)
    std::printf("[SANITIZADOR SELFTEST] secuencia terminada\n");
}
#endif
} // namespace sentinel::sanitizador

extern "C" sentinel::Module *sentinel_sanitizador_module() {
  static sentinel::sanitizador::Sanitizador module;
  return &module;
}
