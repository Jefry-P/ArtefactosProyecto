#pragma once
// Persistencia de la red de salida del Sanitizador (tarea 1.2). Sigue el
// patrón del helper NVS del Escudo: registro acotado con cabecera de versión,
// commit antes de confirmar y sin almacén propio paralelo al NVS oficial.
#include "../../sentinel_api/include/module_api.hpp"
namespace sentinel::sanitizador {
enum class UpstreamLoad { Loaded, Missing, Error };
bool upstream_valid(const UpstreamConfig &);
UpstreamLoad load_upstream(UpstreamConfig &out);
// true solo después de nvs_commit correcto.
bool save_upstream(const UpstreamConfig &);
// Para deshacer una configuración nueva cuando no había otra anterior.
bool erase_upstream();
} // namespace sentinel::sanitizador
