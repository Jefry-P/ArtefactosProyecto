#pragma once
#include "esp_netif.h"

using esp_ip4_addr_t = ip4_addr_t;
#define esp_ip4_addr_byte(ipaddr, index) (reinterpret_cast<const uint8_t *>(&(ipaddr)->addr)[index])
#define esp_ip4_addr1(ipaddr) esp_ip4_addr_byte(ipaddr, 0)
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(ipaddr) esp_ip4_addr1(ipaddr), esp_ip4_addr_byte(ipaddr, 1), \
                      esp_ip4_addr_byte(ipaddr, 2), esp_ip4_addr_byte(ipaddr, 3)

constexpr uint8_t ESP_IPADDR_TYPE_V4 = 0, ESP_IPADDR_TYPE_V6 = 6;
constexpr uint16_t MDNS_TYPE_PTR = 12;
struct mdns_txt_item_t { const char *key; const char *value; };
struct mdns_ip_addr_t {
  struct {
    struct { esp_ip4_addr_t ip4; } u_addr;
    uint8_t type;
  } addr;
  mdns_ip_addr_t *next = nullptr;
};
struct mdns_result_t {
  mdns_result_t *next = nullptr;
  esp_netif_t *esp_netif = nullptr;
  uint32_t ttl = 0;
  const char *instance_name = nullptr, *hostname = nullptr;
  uint16_t port = 0;
  mdns_txt_item_t *txt = nullptr;
  uint8_t *txt_value_len = nullptr;
  size_t txt_count = 0;
  mdns_ip_addr_t *addr = nullptr;
};
struct mdns_search_once_s;
using mdns_search_once_t = mdns_search_once_s;
using mdns_query_notify_t = void (*)(mdns_search_once_t *);
esp_err_t mdns_init();
mdns_search_once_t *mdns_query_async_new(const char *, const char *, const char *,
                                        uint16_t, uint32_t, size_t, mdns_query_notify_t);
bool mdns_query_async_get_results(mdns_search_once_t *, uint32_t, mdns_result_t **, uint8_t *);
esp_err_t mdns_query_async_delete(mdns_search_once_t *);
void mdns_query_results_free(mdns_result_t *);
