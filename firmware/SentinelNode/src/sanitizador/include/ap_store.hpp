#pragma once
// Persistencia de la configuración del AP (encargo B, tarea 1.2). Mismo
// patrón que upstream_store: registro acotado con cabecera de versión,
// commit antes de confirmar y sin almacén propio paralelo al NVS oficial.
#include "../../sentinel_api/include/module_api.hpp"
namespace sentinel::sanitizador {
enum class ApLoad { Loaded, Missing, Error };
ApLoad load_ap(ApConfig &out);
bool save_ap(const ApConfig &); // true solo tras nvs_commit correcto
} // namespace sentinel::sanitizador
