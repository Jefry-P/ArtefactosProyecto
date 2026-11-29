#include "include/dns_cache.hpp"
#include <cstdlib>
#include <cstring>
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#endif
namespace sentinel::sanitizador {
namespace {
uint8_t *allocate(size_t n) {
#if defined(ESP_PLATFORM)
  // La RAM interna queda para Wi-Fi/BLE/TLS; si no hay PSRAM, se omite.
  return static_cast<uint8_t *>(
      heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
  return static_cast<uint8_t *>(malloc(n));
#endif
}
void release(uint8_t *p) {
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  free(p);
#endif
}
} // namespace

DnsCache::Entry *DnsCache::find(const DnsQuestion &q) {
  for (auto &e : items)
    if (e.data && e.qtype == q.qtype && e.qclass == q.qclass &&
        !strcmp(e.name, q.name))
      return &e;
  return nullptr;
}

bool DnsCache::get(const DnsQuestion &q, uint16_t id, uint64_t now,
                   uint8_t *out, size_t capacity, size_t &len) {
  Entry *e = find(q);
  if (!e)
    return false;
  if (now >= e->expires_ms) { // vencida: se libera, nunca se entrega
    release(e->data);
    *e = Entry{};
    return false;
  }
  if (e->len > capacity)
    return false;
  memcpy(out, e->data, e->len);
  uint32_t elapsed = uint32_t((now - e->stored_ms) / 1000);
  if (!dns_rewrite(out, e->len, id, elapsed))
    return false;
  len = e->len;
  return true;
}

void DnsCache::put(const DnsQuestion &q, const uint8_t *response, size_t len,
                   uint32_t ttl, uint64_t now) {
  if (!ttl || !response || len < DnsHeaderBytes || len > DnsMaxResponse)
    return;
  if (ttl > MaxTtl)
    ttl = MaxTtl;
  Entry *slot = find(q);
  if (!slot)
    for (auto &e : items)
      if (!e.data || now >= e.expires_ms) {
        slot = &e;
        break;
      }
  if (!slot) { // llena: se sustituye la que vence antes
    slot = &items[0];
    for (auto &e : items)
      if (e.expires_ms < slot->expires_ms)
        slot = &e;
  }
  uint8_t *copy = allocate(len);
  if (!copy)
    return; // sin memoria: simplemente no se cachea
  memcpy(copy, response, len);
  if (slot->data)
    release(slot->data);
  *slot = Entry{};
  strcpy(slot->name, q.name);
  slot->qtype = q.qtype;
  slot->qclass = q.qclass;
  slot->len = uint16_t(len);
  slot->stored_ms = now;
  slot->expires_ms = now + uint64_t(ttl) * 1000;
  slot->data = copy;
}

void DnsCache::clear() {
  for (auto &e : items) {
    if (e.data)
      release(e.data);
    e = Entry{};
  }
}

size_t DnsCache::size(uint64_t now) const {
  size_t n = 0;
  for (auto &e : items)
    n += e.data && now < e.expires_ms;
  return n;
}
} // namespace sentinel::sanitizador
