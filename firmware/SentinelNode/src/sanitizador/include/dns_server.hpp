#pragma once
// Servidor DNS del AP (encargo C, tarea 1.1). Solo E/S: sockets UDP/TCP 53
// atados a la IP del AP (no atiende la red de salida) y una tarea propia que
// alimenta el DnsEngine. En host se enlaza un stub.
#include "dns_engine.hpp"
namespace sentinel::sanitizador {
// IPs en orden de red. Acepta el arranque; running() confirma los sockets.
bool dns_server_start(DnsEngine &, uint32_t ap_ipv4, uint32_t ap_netmask);
void dns_server_stop();      // pide parada; la tarea cierra sockets y sale
bool dns_server_running();   // sockets atados y atendiendo
bool dns_server_stopped();   // tarea terminada y sockets liberados
// Desde las tareas del resolvedor: entrega el resultado a la tarea del
// servidor (única dueña de sockets y motor). Copia los bytes.
void dns_server_complete(uint32_t ticket, UpstreamStatus, const uint8_t *data,
                         size_t len);
} // namespace sentinel::sanitizador
