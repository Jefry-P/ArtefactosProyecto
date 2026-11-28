#pragma once
// Límite con la red real de la pasarela (ESP32: traffic_probe.cpp; host:
// stub de test). Observa sin modificar el framework instalado.
#include "gateway.hpp"
namespace sentinel::sanitizador {
// Envuelve input/linkoutput de la netif del AP para contar bytes IPv4 por
// MAC en `table`. Idempotente. false si la netif no está disponible.
bool traffic_attach(esp_netif_obj *ap, ClientTable &table);
// Restaura las funciones originales. Seguro aunque no se haya enlazado.
void traffic_detach();
// Rellena IPv4 (lease DHCP) y RSSI (driver) de los clientes de la tabla.
void refresh_clients(esp_netif_obj *ap, ClientTable &table, uint64_t now_ms);
} // namespace sentinel::sanitizador
