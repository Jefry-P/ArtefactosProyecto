// Observación real de la pasarela. Solo ESP32; en host se enlaza un stub.
#if defined(ESP_PLATFORM)
#include "include/traffic.hpp"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include <atomic>
#include <cstring>
// esp_netif_get_netif_impl vive en esp_netif_net_stack.h; el SDK precompilado
// de Arduino no siempre expone esa cabecera, pero sí el símbolo.
#if __has_include("esp_netif_net_stack.h")
#include "esp_netif_net_stack.h"
#else
extern "C" void *esp_netif_get_netif_impl(esp_netif_t *esp_netif);
#endif
namespace sentinel::sanitizador {
namespace {
// Una sola netif de AP: estado estático, como el resto de la pasarela.
struct netif *hooked = nullptr;
netif_input_fn original_input = nullptr;
netif_linkoutput_fn original_linkoutput = nullptr;
std::atomic<ClientTable *> counters{nullptr};

// Copia solo la cabecera necesaria (Ethernet 14 + IPv4 4) del primer pbuf.
bool frame_header(const pbuf *p, uint8_t out[18]) {
  if (!p || p->len < 18)
    return false;
  memcpy(out, p->payload, 18);
  return true;
}
uint32_t frame_ipv4_bytes(const uint8_t h[18]) {
  if (h[12] != 0x08 || h[13] != 0x00 || (h[14] >> 4) != 4)
    return 0;
  uint32_t total = uint32_t(h[16]) << 8 | h[17];
  return total >= 20 ? total : 0;
}
// Trama recibida desde un cliente del AP: subida (MAC origen).
err_t counting_input(pbuf *p, struct netif *n) {
  uint8_t h[18];
  if (auto t = counters.load(std::memory_order_acquire))
    if (frame_header(p, h))
      if (uint32_t bytes = frame_ipv4_bytes(h))
        t->count_upload(h + 6, bytes);
  return original_input(p, n);
}
// Trama enviada a un cliente del AP: bajada (MAC destino).
err_t counting_linkoutput(struct netif *n, pbuf *p) {
  uint8_t h[18];
  if (auto t = counters.load(std::memory_order_acquire))
    if (frame_header(p, h))
      if (uint32_t bytes = frame_ipv4_bytes(h))
        t->count_download(h, bytes);
  return original_linkoutput(n, p);
}
} // namespace

bool traffic_attach(esp_netif_obj *ap, ClientTable &table) {
  counters.store(&table, std::memory_order_release);
  if (hooked)
    return true;
  auto n = static_cast<struct netif *>(esp_netif_get_netif_impl(ap));
  if (!n || !n->input || !n->linkoutput)
    return false;
  original_input = n->input;
  original_linkoutput = n->linkoutput;
  hooked = n;
  n->input = counting_input;
  n->linkoutput = counting_linkoutput;
  return true;
}

void traffic_detach() {
  counters.store(nullptr, std::memory_order_release);
  if (!hooked)
    return;
  // Solo se restaura si nadie más cambió los punteros entretanto.
  if (hooked->input == counting_input)
    hooked->input = original_input;
  if (hooked->linkoutput == counting_linkoutput)
    hooked->linkoutput = original_linkoutput;
  hooked = nullptr;
}

void refresh_clients(esp_netif_obj *ap, ClientTable &table, uint64_t now_ms) {
  // RSSI desde el driver (lectura; no cambia el modo ni la configuración).
  wifi_sta_list_t stations = {};
  bool have_rssi = esp_wifi_ap_get_sta_list(&stations) == ESP_OK;
  for (auto &e : table.entries) {
    if (!e.used.load(std::memory_order_acquire))
      continue;
    e.rssi_known = false;
    if (have_rssi)
      for (int i = 0; i < stations.num; ++i)
        if (!memcmp(stations.sta[i].mac, e.mac, 6)) {
          e.rssi = stations.sta[i].rssi;
          e.rssi_known = true;
          e.seen_uptime_ms = now_ms;
        }
    // IPv4 asignada por el servidor DHCP del AP.
    esp_netif_pair_mac_ip_t pair = {};
    memcpy(pair.mac, e.mac, 6);
    if (ap && esp_netif_dhcps_get_clients_by_mac(ap, 1, &pair) == ESP_OK &&
        pair.ip.addr)
      e.ipv4 = pair.ip.addr;
  }
}
} // namespace sentinel::sanitizador
#endif
