// DNS local del Sanitizador (encargo C): reglas por BLE con persistencia,
// servidor ligado al ciclo de la pasarela y eventos/métricas del motor.
#include "include/dns_server.hpp"
#include "include/psram.hpp"
#include "include/rules_store.hpp"
#include "include/sanitizador.hpp"
#include <cstdio>
#include <cstring>
namespace sentinel::sanitizador {
Sanitizador::~Sanitizador() {
  dns_server_stop();
  psram_delete(dns);
  psram_delete(rules);
  psram_delete(doh);
}

void Sanitizador::start_dns() {
  if (!dns) {
    dns_state = Dns::Error;
    report("resource_error", "dns");
    return;
  }
  dns->set_rules(*rules);
  if (dns_server_start(*dns, ap.ipv4, ap.netmask)) {
    dns_state = dns_server_running() ? Dns::Running : Dns::Starting;
    return;
  }
  // La pasarela sigue (NAT) pero sin DNS filtrado: se informa, no se oculta.
  dns_server_stop();
  dns_state = Dns::Error;
  report("resource_error", "dns");
}

void Sanitizador::stop_dns() {
  dns_server_stop(); // la tarea cierra sockets; stopped() espera su salida
  dns_state = Dns::Stopped;
}

void Sanitizador::rules_put(const ModuleCommand &cmd, ModuleReply &reply) {
  Rule rule;
  if (!rules || !parse_rule(cmd.args, rule)) {
    reply.error = rules ? "invalid_args" : "resource_error";
    return;
  }
  // Candidato fuera de la pila (~9 KB); solo se adopta tras el commit.
  RuleSet *next = psram_new<RuleSet>(*rules);
  if (!next) {
    reply.error = "resource_error";
    return;
  }
  auto put = next->put(rule);
  if (put == RuleSet::Put::Full)
    reply.error = "capacity_exceeded";
  else if (put == RuleSet::Put::Invalid)
    reply.error = "invalid_args";
  else if (!save_rules(*next))
    reply.error = "resource_error"; // se conservan las reglas anteriores
  else {
    *rules = *next;
    if (dns)
      dns->set_rules(*rules);
  }
  psram_delete(next);
  if (reply.error)
    return;
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador.rule");
  cJSON_AddItemToObject(j, "rule", rule_json(rule));
  if (!cJSON_PrintPreallocated(j, reply.result, sizeof(reply.result), false))
    reply.error = "resource_error";
  cJSON_Delete(j);
}

void Sanitizador::rules_remove(const ModuleCommand &cmd, ModuleReply &reply) {
  auto id = cJSON_GetObjectItemCaseSensitive(cmd.args, "rule_id");
  if (!rules || !cJSON_IsString(id) || !valid_rule_id(id->valuestring)) {
    reply.error = rules ? "invalid_args" : "resource_error";
    return;
  }
  RuleSet *next = psram_new<RuleSet>(*rules);
  if (!next) {
    reply.error = "resource_error";
    return;
  }
  if (!next->remove(id->valuestring))
    reply.error = "invalid_args"; // no existe esa regla
  else if (!save_rules(*next))
    reply.error = "resource_error";
  else {
    *rules = *next;
    if (dns)
      dns->set_rules(*rules);
  }
  psram_delete(next);
  if (reply.error)
    return;
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador.rule_removed");
  cJSON_AddStringToObject(j, "rule_id", id->valuestring);
  if (!cJSON_PrintPreallocated(j, reply.result, sizeof(reply.result), false))
    reply.error = "resource_error";
  cJSON_Delete(j);
}

void Sanitizador::rules_list(const ModuleCommand &cmd, ModuleReply &reply) {
  auto after = cJSON_GetObjectItemCaseSensitive(cmd.args, "after");
  auto limit = cJSON_GetObjectItemCaseSensitive(cmd.args, "limit");
  if (!rules || !cJSON_IsNumber(limit) || limit->valuedouble < 1 ||
      limit->valuedouble > 4 ||
      !(cJSON_IsNull(after) ||
        (cJSON_IsString(after) && valid_rule_id(after->valuestring)))) {
    reply.error = rules ? "invalid_args" : "resource_error";
    return;
  }
  // Si la página no cabe en el mensaje se reduce, sin truncar campos.
  const char *cursor = cJSON_IsString(after) ? after->valuestring : nullptr;
  for (unsigned n = unsigned(limit->valuedouble); n >= 1; --n)
    if (rules->page_json(cursor, n, reply.result, sizeof(reply.result)))
      return;
  reply.result[0] = 0;
  reply.error = "resource_error";
}

void Sanitizador::flush_dns_events() {
  if (!dns)
    return;
  DnsEvent e;
  // Pocos por tick: la cola común y BLE no deben saturarse con DNS.
  for (int i = 0; i < 2 && dns->pop_event(e); ++i) {
    char ip[16];
    format_ipv4(e.client_ipv4, ip);
    auto j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "outcome", e.outcome);
    cJSON_AddStringToObject(j, "domain", e.domain);
    cJSON_AddStringToObject(j, "client_ipv4", ip);
    cJSON_AddBoolToObject(j, "cache_hit", e.cache_hit);
    cJSON_AddBoolToObject(j, "doh", e.doh);
    cJSON_AddNumberToObject(j, "latency_ms", double(e.latency_ms));
    cJSON_AddStringToObject(j, "reason", e.reason);
    char text[ModuleJsonBytes + 1];
    if (cJSON_PrintPreallocated(j, text, sizeof(text), false))
      context->emit_event("sanitizador.dns",
                          strcmp(e.outcome, "failed") ? "info" : "warning",
                          text);
    cJSON_Delete(j);
  }
}
} // namespace sentinel::sanitizador
