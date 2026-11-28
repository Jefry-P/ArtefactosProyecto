#include "include/mqtt_discovery.h"
#include "mdns.h"
#include <cstdio>
#include <strings.h>

namespace sentinel {
namespace {
constexpr uint32_t SearchMs = 2000;
constexpr uint8_t MaxResults = 16;

bool sentinel_tag(const mdns_result_t &result) {
  bool found = false;
  for (size_t i = 0; result.txt && i < result.txt_count; ++i) {
    auto &entry = result.txt[i];
    if (!entry.key || strcasecmp(entry.key, "sentinel"))
      continue;
    if (found || !entry.value || !result.txt_value_len ||
        result.txt_value_len[i] != 1 || entry.value[0] != '1')
      return false;
    found = true;
  }
  return found;
}

MqttDiscovery::Endpoint select_endpoint(const mdns_result_t *results,
                                        esp_netif_t *sta) {
  const mdns_result_t *match = nullptr;
  uint32_t ipv4 = 0;
  for (auto r = results; r; r = r->next) {
    if (r->esp_netif != sta || !r->ttl || !r->instance_name ||
        !*r->instance_name || !r->hostname || !*r->hostname || !r->port ||
        !sentinel_tag(*r))
      continue;
    for (auto a = r->addr; a; a = a->next) {
      if (a->addr.type != ESP_IPADDR_TYPE_V4)
        continue;
      const auto &ip = a->addr.u_addr.ip4;
      const unsigned first = esp_ip4_addr1(&ip);
      if (!first || first == 127 || first >= 224)
        continue;
      if (match && (ipv4 != ip.addr || match->port != r->port ||
                    strcasecmp(match->instance_name, r->instance_name) ||
                    strcasecmp(match->hostname, r->hostname)))
        return {};
      match = r;
      ipv4 = ip.addr;
    }
  }
  MqttDiscovery::Endpoint endpoint;
  if (match) {
    esp_ip4_addr_t ip = {ipv4};
    snprintf(endpoint.host, sizeof(endpoint.host), IPSTR, IP2STR(&ip));
    endpoint.port = match->port;
  }
  return endpoint;
}
} // namespace

bool MqttDiscovery::start() {
  if (query)
    return false;
  if (!initialized) {
    if (mdns_init() != ESP_OK)
      return false;
    initialized = true;
  }
  cancelled = false;
  query = mdns_query_async_new(nullptr, "_mqtt", "_tcp", MDNS_TYPE_PTR,
                               SearchMs, MaxResults, nullptr);
  return query;
}

bool MqttDiscovery::poll(esp_netif_t *sta, Endpoint &endpoint) {
  mdns_result_t *results = nullptr;
  uint8_t count = 0;
  if (!query || !mdns_query_async_get_results(query, 0, &results, &count))
    return false;
  mdns_query_async_delete(query);
  query = nullptr;
  // At the cap, the answer set may have been truncated or the query ended early.
  endpoint = !cancelled && sta && count < MaxResults
                 ? select_endpoint(results, sta)
                 : Endpoint{};
  mdns_query_results_free(results);
  return true;
}
} // namespace sentinel
