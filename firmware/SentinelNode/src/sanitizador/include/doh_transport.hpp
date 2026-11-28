#pragma once
// Trabajadores TLS del DoH (encargo D, tareas 1.1–1.3). Solo E/S: hasta dos
// tareas toman trabajos de DohCore, hacen POST RFC 8484 con la CA
// configurada (cadena, nombre y vigencia verificados) y entregan el
// resultado al servidor DNS. En host se enlaza un stub.
#include "doh.hpp"
namespace sentinel::sanitizador {
constexpr unsigned DohWorkers = 2; // máximo de trabajos TLS simultáneos
bool doh_transport_start(DohCore &); // true si arrancó al menos un trabajador
void doh_transport_stop();           // pide parada; cierran su conexión TLS
bool doh_transport_stopped();        // todos terminados y liberados
} // namespace sentinel::sanitizador
