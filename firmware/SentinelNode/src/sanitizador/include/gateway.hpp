#pragma once
// Pasarela del Sanitizador (encargo B). Lógica portátil, probada en host:
// validación del AP, subredes, tabla de clientes y JSON del contrato v2.
// Las observaciones reales (contadores en la netif, RSSI, IP por DHCP) viven
// en traffic_probe.cpp (solo ESP32).
#include "../../sentinel_api/include/module_api.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
namespace sentinel::sanitizador {
// ---- Direcciones (uint32_t en orden de red, como lwIP/ApConfig) ----
bool parse_ipv4(const char *text, uint32_t &out_network_order);
void format_ipv4(uint32_t network_order, char out[16]);
bool valid_netmask(uint32_t network_order, unsigned &prefix);
bool subnets_overlap(uint32_t ip_a, uint32_t mask_a, uint32_t ip_b,
                     uint32_t mask_b);
// Copia y valida sanitizador.configure_ap: SSID 1–32, clave 8–63 (WPA2),
// IPv4 privada (RFC 1918), máscara contigua /16–/30, IP de host válida.
bool parse_ap_config(const cJSON *args, ApConfig &out);

// ---- Clientes del AP ----
// Hasta 8 entradas (el AP admite 4 asociaciones). Los contadores se escriben
// desde los hooks de la netif (otras tareas): atómicos; el resto, solo desde
// el hilo del supervisor.
struct ClientEntry {
  std::atomic<bool> used{false};
  uint8_t mac[6] = {};
  uint32_t ipv4 = 0;           // 0 = aún sin lease DHCP
  int8_t rssi = 0;
  bool rssi_known = false;
  uint64_t seen_uptime_ms = 0;
  std::atomic<uint64_t> upload{0}, download{0}; // bytes IPv4
};
constexpr size_t MaxClients = 8;
struct ClientTable {
  ClientEntry entries[MaxClients];
  ClientEntry *find(const uint8_t mac[6]);
  ClientEntry *add(const uint8_t mac[6], uint64_t now_ms);
  void remove(const uint8_t mac[6]);
  void clear();
  size_t count() const;
  uint64_t total_upload() const, total_download() const;
  // Llamados desde los hooks de la netif: solo leen MAC y suman.
  void count_upload(const uint8_t src_mac[6], uint32_t bytes);
  void count_download(const uint8_t dst_mac[6], uint32_t bytes);
};
// Suma los bytes IPv4 de una trama Ethernet II (cabecera de 14 bytes).
// Devuelve 0 si no es IPv4 o la trama es demasiado corta.
uint32_t ipv4_frame_bytes(const uint8_t *frame, size_t length);
void format_mac(const uint8_t mac[6], char out[18]);

// Página V2ClientsPage (1–4 por página; `after` = MAC del último devuelto).
// Solo incluye clientes con IPv4 asignada: el contrato no admite IP nula.
bool clients_page_json(const ClientTable &, const char *after, unsigned limit,
                       char *out, size_t capacity);
// Valores V2SanitizadorMetricValues (DNS en 0/null hasta el encargo C).
struct DnsStats;
bool gateway_metrics_json(const ClientTable &, const DnsStats &, char *out,
                         size_t capacity);
} // namespace sentinel::sanitizador
