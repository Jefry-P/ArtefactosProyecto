#pragma once
#include "esp_netif.h"
#include <cstdint>

struct mdns_search_once_s;

namespace sentinel {
class MqttDiscovery {
  mdns_search_once_s *query = nullptr;
  bool initialized = false, cancelled = false;

public:
  struct Endpoint {
    char host[16] = {};
    uint16_t port = 0;
  };
  bool start();
  bool pending() const { return query != nullptr; }
  void cancel() { cancelled = true; }
  // A completed search can have no usable endpoint. Poll even after cancellation
  // to release the SDK-owned query and result list.
  bool poll(esp_netif_t *sta, Endpoint &);
};
} // namespace sentinel
