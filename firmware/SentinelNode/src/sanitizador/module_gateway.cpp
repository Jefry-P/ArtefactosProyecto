// Pasarela del Sanitizador (encargo B): AP autenticado, DHCP, NAT IPv4,
// clientes y contadores. La radio y las netifs son del gestor del núcleo:
// aquí solo se piden y se observan mediante ModuleResources.
#include "include/ap_store.hpp"
#include "include/dns_server.hpp"
#include "include/doh_transport.hpp"
#include "include/dns_engine.hpp"
#include "include/sanitizador.hpp"
#include "include/traffic.hpp"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
constexpr uint64_t RefreshMs = 2000, MetricsMs = 10000;
void wipe(ApConfig &c) {
  volatile auto *p = reinterpret_cast<volatile char *>(&c);
  for (size_t i = 0; i < sizeof(c); ++i)
    p[i] = 0;
}
} // namespace

bool Sanitizador::conflicts_with_upstream(const ApConfig &c) const {
  // Sin IP upstream todavía no hay con qué comparar: se vuelve a comprobar
  // al obtenerla, antes de activar NAT.
  return sta_ip && sta_mask &&
         subnets_overlap(c.ipv4, c.netmask, sta_ip, sta_mask);
}

void Sanitizador::configure_ap(const ModuleCommand &cmd, ModuleReply &reply) {
  if (gateway_active()) {
    reply.error = "busy"; // no se cambia el AP con la pasarela en marcha
    return;
  }
  ApConfig next;
  if (!parse_ap_config(cmd.args, next)) {
    wipe(next);
    reply.error = "invalid_args";
    return;
  }
  if (conflicts_with_upstream(next)) {
    wipe(next);
    reply.error = "subnet_conflict";
    return;
  }
  // Commit en NVS antes de confirmar; si falla, se conserva la anterior.
  if (!save_ap(next)) {
    wipe(next);
    reply.error = "resource_error";
    return;
  }
  wipe(ap);
  ap = next;
  has_ap = true;
  wipe(next);
}

void Sanitizador::gateway_start(ModuleReply &reply) {
  if (gateway_active())
    return; // ya en marcha: aplicada sin cambios
  if (!dns_server_stopped() || !doh_transport_stopped()) {
    reply.error = "busy";
    return;
  }
  if (!has_ap) {
    reply.error = "invalid_state"; // primero sanitizador.configure_ap
    return;
  }
  if (!has_upstream) {
    reply.error = "upstream_unavailable";
    return;
  }
  if (audit == Audit::WaitingLink || audit == Audit::Running) {
    reply.error = "busy";
    return;
  }
  if (conflicts_with_upstream(ap)) {
    reply.error = "subnet_conflict";
    return;
  }
  auto &radio = context->resources();
  if (gateway == Gateway::Error && !radio.stop_ap()) {
    reply.error = "resource_error";
    return;
  }
  if (!radio.configure_ap(ap)) { // AP WPA2 + DHCP en la subred elegida
    gateway = Gateway::Error;
    reply.error = "resource_error";
    return;
  }
  clients.clear();
  if (!traffic_attach(radio.ap_netif(), clients))
    report("resource_error", "ap"); // sin contadores; la pasarela sigue
  start_dns(); // DNS local en la IP del AP; si falla se informa como error
  start_doh(); // resolvedor cifrado; sin configurar queda en error visible
  if (strcmp(link, "connected") && strcmp(link, "connecting") &&
      !request_sta(upstream)) {
    stop_doh();
    stop_dns();
    traffic_detach();
    gateway = radio.stop_ap() ? Gateway::Stopped : Gateway::Error;
    reply.error = "resource_error";
    return;
  }
  nat_on = false;
  gateway = Gateway::Starting;
  next_refresh = next_metrics = context->now_ms();
}

void Sanitizador::close_gateway() {
  stop_doh();
  stop_dns();
  traffic_detach();
  clients.clear();
  nat_on = false;
  gateway = Gateway::Stopped;
}

void Sanitizador::gateway_stop(ModuleReply &reply) {
  if (gateway == Gateway::Stopped)
    return;
  auto &radio = context->resources();
  radio.napt(false);
  stop_doh();
  stop_dns();
  traffic_detach();
  bool ap_down = radio.stop_ap(); // apaga AP y DHCP; STA sigue para auditar
  clients.clear();
  nat_on = false;
  gateway = ap_down ? Gateway::Stopped : Gateway::Error;
  if (!ap_down) {
    report("resource_error", "ap");
    reply.error = "resource_error";
  }
}

void Sanitizador::list_clients(const ModuleCommand &cmd, ModuleReply &reply) {
  auto after = cJSON_GetObjectItemCaseSensitive(cmd.args, "after");
  auto limit = cJSON_GetObjectItemCaseSensitive(cmd.args, "limit");
  if (!cJSON_IsNumber(limit) || limit->valuedouble < 1 ||
      limit->valuedouble > 4 ||
      !(cJSON_IsNull(after) || cJSON_IsString(after))) {
    reply.error = "invalid_args";
    return;
  }
  if (!clients_page_json(clients,
                         cJSON_IsString(after) ? after->valuestring : nullptr,
                         unsigned(limit->valuedouble), reply.result,
                         sizeof(reply.result)))
    reply.error = "resource_error";
}

void Sanitizador::tick_gateway(uint64_t now) {
  if (!gateway_active())
    return;
  auto &radio = context->resources();
  bool up = !strcmp(link, "connected");
  if (up && conflicts_with_upstream(ap)) {
    radio.napt(false);
    close_gateway();
    radio.stop_ap();
    gateway = Gateway::Error;
    report("subnet_conflict", "ap");
    return;
  }
  if (gateway == Gateway::Starting || gateway == Gateway::Degraded) {
    if (up && sta_ip) {
      if (!nat_on) {
        nat_on = radio.napt(true); // solo IPv4 saliente; sin port forwarding
        if (!nat_on) {
          close_gateway();
          radio.stop_ap();
          gateway = Gateway::Error;
          report("resource_error", "nat");
          return;
        }
      }
      gateway = Gateway::Running;
    }
  } else if (gateway == Gateway::Running && !up) {
    gateway = Gateway::Degraded; // AP sigue; sin salida hasta reconectar
  }
  if (now >= next_refresh) {
    refresh_clients(radio.ap_netif(), clients, now);
    next_refresh = now + RefreshMs;
  }
  if (now >= next_metrics) {
    char values[ModuleJsonBytes + 1];
    DnsStats stats = dns ? dns->take_stats() : DnsStats{};
    if (gateway_metrics_json(clients, stats, values, sizeof(values)) &&
        context->publish_metrics(MetricsMs, values))
      next_metrics = now + MetricsMs;
  }
}
} // namespace sentinel::sanitizador
