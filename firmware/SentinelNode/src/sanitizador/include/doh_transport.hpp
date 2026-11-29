#pragma once
// Trabajadores TLS del DoH (encargo D, tareas 1.1–1.3). Solo E/S: hasta dos
// tareas toman trabajos de DohCore, hacen POST RFC 8484 con la CA
// configurada (cadena, nombre y vigencia verificados) y entregan el
// resultado al servidor DNS. En host se enlaza un stub.
#include "doh.hpp"
namespace sentinel { class ModuleContext; }
namespace sentinel::sanitizador {
// Un trabajador TLS (el diseño admite hasta 2). En placa, con AP+STA+NAT y
// BLE, dos sesiones a la vez agotaban la RAM interna DMA que usa el AES de
// mbedTLS ("esp-aes: Failed to allocate memory"). Con conexión persistente
// una basta para el DNS de los clientes.
constexpr unsigned DohWorkers = 1;
bool doh_transport_start(DohCore &, const ModuleContext &); // true si arrancó al menos un trabajador
void doh_transport_stop();           // pide parada; cierran su conexión TLS
bool doh_transport_stopped();        // todos terminados y liberados
} // namespace sentinel::sanitizador
