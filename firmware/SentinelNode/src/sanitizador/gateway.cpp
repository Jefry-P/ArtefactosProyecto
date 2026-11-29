#include "include/gateway.hpp"
#include "include/dns_engine.hpp"
#include <cstdio>
#include <cstring>
namespace sentinel::sanitizador {
namespace {
uint32_t to_host(uint32_t n) {
  const auto *b = reinterpret_cast<const uint8_t *>(&n);
  return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 |
         b[3];
}
uint32_t to_network(uint32_t h) {
  uint32_t n;
  auto *b = reinterpret_cast<uint8_t *>(&n);
  b[0] = uint8_t(h >> 24);
  b[1] = uint8_t(h >> 16);
  b[2] = uint8_t(h >> 8);
  b[3] = uint8_t(h);
  return n;
}
bool copy_text(const cJSON *item, char *out, size_t capacity, size_t min) {
  if (!cJSON_IsString(item) || !item->valuestring)
    return false;
  size_t n = strnlen(item->valuestring, capacity);
  if (n < min || n >= capacity)
    return false;
  memcpy(out, item->valuestring, n);
  out[n] = 0;
  return true;
}
bool private_ipv4(uint32_t h) {
  return (h >> 24) == 10 || (h & 0xfff00000u) == 0xac100000u ||
         (h & 0xffff0000u) == 0xc0a80000u;
}
} // namespace

bool parse_ipv4(const char *text, uint32_t &out) {
  if (!text)
    return false;
  unsigned parts[4];
  char tail;
  if (sscanf(text, "%3u.%3u.%3u.%3u%c", &parts[0], &parts[1], &parts[2],
             &parts[3], &tail) != 4)
    return false;
  uint32_t h = 0;
  for (unsigned p : parts) {
    if (p > 255)
      return false;
    h = h << 8 | p;
  }
  out = to_network(h);
  return true;
}

void format_ipv4(uint32_t n, char out[16]) {
  uint32_t h = to_host(n);
  snprintf(out, 16, "%u.%u.%u.%u", unsigned(h >> 24), unsigned(h >> 16 & 255),
           unsigned(h >> 8 & 255), unsigned(h & 255));
}

bool valid_netmask(uint32_t n, unsigned &prefix) {
  uint32_t h = to_host(n);
  uint32_t inverted = ~h;
  if (inverted & (inverted + 1)) // ceros seguidos de unos: no contigua
    return false;
  prefix = 0;
  for (uint32_t m = h; m; m <<= 1)
    ++prefix;
  return true;
}

bool subnets_overlap(uint32_t ip_a, uint32_t mask_a, uint32_t ip_b,
                     uint32_t mask_b) {
  uint32_t common = to_host(mask_a) & to_host(mask_b); // la más amplia
  return (to_host(ip_a) & common) == (to_host(ip_b) & common);
}

bool parse_ap_config(const cJSON *args, ApConfig &out) {
  ApConfig c;
  char ip_text[16], mask_text[16];
  if (!copy_text(cJSON_GetObjectItemCaseSensitive(args, "ssid"), c.ssid,
                 sizeof(c.ssid), 1) ||
      !copy_text(cJSON_GetObjectItemCaseSensitive(args, "wifi_password"),
                 c.password, sizeof(c.password), 8) ||
      !copy_text(cJSON_GetObjectItemCaseSensitive(args, "ipv4"), ip_text,
                 sizeof(ip_text), 7) ||
      !copy_text(cJSON_GetObjectItemCaseSensitive(args, "netmask"), mask_text,
                 sizeof(mask_text), 7) ||
      !parse_ipv4(ip_text, c.ipv4) || !parse_ipv4(mask_text, c.netmask))
    return false;
  unsigned prefix;
  if (!valid_netmask(c.netmask, prefix) || prefix < 16 || prefix > 30)
    return false;
  uint32_t ip = to_host(c.ipv4), mask = to_host(c.netmask);
  uint32_t host = ip & ~mask;
  // IP privada y de host: ni dirección de red ni de broadcast.
  if (!private_ipv4(ip) || host == 0 || host == (~mask))
    return false;
  out = c;
  return true;
}

// ---------------------------------------------------------------- clientes
ClientEntry *ClientTable::find(const uint8_t mac[6]) {
  for (auto &e : entries)
    if (e.used.load(std::memory_order_acquire) && !memcmp(e.mac, mac, 6))
      return &e;
  return nullptr;
}
ClientEntry *ClientTable::add(const uint8_t mac[6], uint64_t now_ms) {
  if (auto e = find(mac)) {
    e->seen_uptime_ms = now_ms;
    return e;
  }
  for (auto &e : entries)
    if (!e.used.load(std::memory_order_relaxed)) {
      memcpy(e.mac, mac, 6);
      e.ipv4 = 0;
      e.rssi = 0;
      e.rssi_known = false;
      e.seen_uptime_ms = now_ms;
      e.upload.store(0, std::memory_order_relaxed);
      e.download.store(0, std::memory_order_relaxed);
      e.used.store(true, std::memory_order_release); // visible a los hooks
      return &e;
    }
  return nullptr; // tabla llena
}
void ClientTable::remove(const uint8_t mac[6]) {
  if (auto e = find(mac))
    e->used.store(false, std::memory_order_release);
}
void ClientTable::clear() {
  for (auto &e : entries)
    e.used.store(false, std::memory_order_release);
}
size_t ClientTable::count() const {
  size_t n = 0;
  for (auto &e : entries)
    n += e.used.load(std::memory_order_acquire);
  return n;
}
uint64_t ClientTable::total_upload() const {
  uint64_t n = 0;
  for (auto &e : entries)
    if (e.used.load(std::memory_order_acquire))
      n += e.upload.load(std::memory_order_relaxed);
  return n;
}
uint64_t ClientTable::total_download() const {
  uint64_t n = 0;
  for (auto &e : entries)
    if (e.used.load(std::memory_order_acquire))
      n += e.download.load(std::memory_order_relaxed);
  return n;
}
void ClientTable::count_upload(const uint8_t mac[6], uint32_t bytes) {
  for (auto &e : entries)
    if (e.used.load(std::memory_order_acquire) && !memcmp(e.mac, mac, 6)) {
      e.upload.fetch_add(bytes, std::memory_order_relaxed);
      return;
    }
}
void ClientTable::count_download(const uint8_t mac[6], uint32_t bytes) {
  for (auto &e : entries)
    if (e.used.load(std::memory_order_acquire) && !memcmp(e.mac, mac, 6)) {
      e.download.fetch_add(bytes, std::memory_order_relaxed);
      return;
    }
}

uint32_t ipv4_frame_bytes(const uint8_t *f, size_t length) {
  // Ethernet II: dst(6) src(6) type(2) | IPv4: ... total_length en bytes 2–3.
  if (!f || length < 14 + 20 || f[12] != 0x08 || f[13] != 0x00)
    return 0;
  if ((f[14] >> 4) != 4)
    return 0;
  uint32_t total = uint32_t(f[16]) << 8 | f[17];
  return total >= 20 ? total : 0;
}

void format_mac(const uint8_t m[6], char out[18]) {
  snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3],
           m[4], m[5]);
}

bool clients_page_json(const ClientTable &table, const char *after,
                       unsigned limit, char *out, size_t capacity) {
  if (limit < 1 || limit > 4)
    return false;
  // Orden estable: por MAC, para que el cursor sea determinista.
  const ClientEntry *sorted[MaxClients];
  size_t n = 0;
  for (auto &e : table.entries)
    if (e.used.load(std::memory_order_acquire) && e.ipv4)
      sorted[n++] = &e;
  for (size_t i = 1; i < n; ++i)
    for (size_t j = i; j && memcmp(sorted[j - 1]->mac, sorted[j]->mac, 6) > 0;
         --j) {
      auto t = sorted[j];
      sorted[j] = sorted[j - 1];
      sorted[j - 1] = t;
    }
  size_t start = 0;
  if (after) {
    char mac[18];
    while (start < n) {
      format_mac(sorted[start]->mac, mac);
      ++start;
      if (!strcmp(mac, after))
        break;
    }
  }
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador.clients");
  auto list = cJSON_AddArrayToObject(j, "clients");
  size_t end = start + limit < n ? start + limit : n;
  char mac[18], ip[16];
  for (size_t i = start; i < end; ++i) {
    auto &e = *sorted[i];
    auto c = cJSON_CreateObject();
    format_mac(e.mac, mac);
    format_ipv4(e.ipv4, ip);
    cJSON_AddStringToObject(c, "mac", mac);
    cJSON_AddStringToObject(c, "ipv4", ip);
    if (e.rssi_known && e.rssi <= 0) {
      cJSON_AddNumberToObject(c, "rssi", e.rssi);
      cJSON_AddNullToObject(c, "rssi_reason");
    } else {
      cJSON_AddNullToObject(c, "rssi");
      cJSON_AddStringToObject(c, "rssi_reason", "not_available");
    }
    cJSON_AddNumberToObject(c, "ipv4_upload_bytes",
                            double(e.upload.load(std::memory_order_relaxed)));
    cJSON_AddNumberToObject(c, "ipv4_download_bytes",
                            double(e.download.load(std::memory_order_relaxed)));
    cJSON_AddNumberToObject(c, "seen_uptime_ms", double(e.seen_uptime_ms));
    cJSON_AddItemToArray(list, c);
  }
  bool more = end < n;
  if (more) {
    format_mac(sorted[end - 1]->mac, mac);
    cJSON_AddStringToObject(j, "next", mac);
  } else
    cJSON_AddNullToObject(j, "next");
  cJSON_AddBoolToObject(j, "more", more);
  bool ok = cJSON_PrintPreallocated(j, out, int(capacity), false);
  cJSON_Delete(j);
  return ok;
}

bool gateway_metrics_json(const ClientTable &t, const DnsStats &dns, char *out,
                          size_t capacity) {
  auto j = cJSON_CreateObject();
  cJSON_AddNumberToObject(j, "clients", double(t.count()));
  cJSON_AddNumberToObject(j, "ipv4_upload_bytes", double(t.total_upload()));
  cJSON_AddNumberToObject(j, "ipv4_download_bytes", double(t.total_download()));
  cJSON_AddNumberToObject(j, "dns_queries", double(dns.queries));
  cJSON_AddNumberToObject(j, "dns_blocked", double(dns.blocked));
  cJSON_AddNumberToObject(j, "dns_cache_hits", double(dns.cache_hits));
  cJSON_AddNumberToObject(j, "dns_failures", double(dns.failures));
  if (dns.latency_known) // media del intervalo; null sin resoluciones
    cJSON_AddNumberToObject(j, "dns_latency_ms", double(dns.latency_ms));
  else
    cJSON_AddNullToObject(j, "dns_latency_ms");
  bool ok = cJSON_PrintPreallocated(j, out, int(capacity), false);
  cJSON_Delete(j);
  return ok;
}
} // namespace sentinel::sanitizador
