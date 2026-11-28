// Límite de red falso de la pasarela para pruebas de host.
#include "../../SentinelNode/src/sanitizador/include/traffic.hpp"
#include "traffic_stub.hpp"
namespace traffic_stub {
bool attach_ok = true, attached = false;
int refreshes = 0;
sentinel::sanitizador::ClientTable *table = nullptr;
uint32_t lease_ipv4 = 0; // IP que "asigna" el DHCP en refresh
int8_t rssi = -48;
} // namespace traffic_stub
namespace sentinel::sanitizador {
bool traffic_attach(esp_netif_obj *, ClientTable &t) {
  traffic_stub::table = &t;
  traffic_stub::attached = traffic_stub::attach_ok;
  return traffic_stub::attach_ok;
}
void traffic_detach() {
  traffic_stub::attached = false;
  traffic_stub::table = nullptr;
}
void refresh_clients(esp_netif_obj *, ClientTable &t, uint64_t now) {
  ++traffic_stub::refreshes;
  for (auto &e : t.entries)
    if (e.used) {
      e.ipv4 = traffic_stub::lease_ipv4;
      e.rssi = traffic_stub::rssi;
      e.rssi_known = true;
      e.seen_uptime_ms = now;
    }
}
} // namespace sentinel::sanitizador
