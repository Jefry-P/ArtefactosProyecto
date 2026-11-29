#pragma once
// Caché DNS transitoria (encargo C, tarea 1.3): respeta TTL, nunca entrega
// una respuesta vencida y nunca se persiste. Las respuestas viven en PSRAM.
#include "dns_message.hpp"
namespace sentinel::sanitizador {
class DnsCache {
public:
  static constexpr size_t Entries = 32;
  static constexpr uint32_t MaxTtl = 3600; // s; limita respuestas obsoletas
  DnsCache() = default;
  DnsCache(const DnsCache &) = delete;
  DnsCache &operator=(const DnsCache &) = delete;
  ~DnsCache() { clear(); }
  // Copia la respuesta con ID y TTL restantes. false si no hay o venció.
  bool get(const DnsQuestion &, uint16_t id, uint64_t now_ms, uint8_t *out,
           size_t capacity, size_t &len);
  // ttl_s = 0 no guarda. Reemplaza la entrada vencida o la más próxima a vencer.
  void put(const DnsQuestion &, const uint8_t *response, size_t len,
           uint32_t ttl_s, uint64_t now_ms);
  void clear();
  size_t size(uint64_t now_ms) const; // entradas vigentes

private:
  struct Entry {
    char name[DnsMaxName + 1] = {};
    uint16_t qtype = 0, qclass = 0, len = 0;
    uint64_t stored_ms = 0, expires_ms = 0;
    uint8_t *data = nullptr; // nullptr = libre
  };
  Entry items[Entries];
  Entry *find(const DnsQuestion &);
};
} // namespace sentinel::sanitizador
