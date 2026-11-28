#pragma once
// Persistencia del endpoint DoH y su CA (encargo D, tarea 1.1). Mismo
// patrón que upstream/ap/reglas: registro fijo versionado, commit antes de
// confirmar, nunca formatea ni borra ante corrupción.
#include "doh.hpp"
namespace sentinel::sanitizador {
enum class DohLoad { Loaded, Missing, Error };
DohLoad load_doh(DohConfig &out);
bool save_doh(const DohConfig &); // true solo tras nvs_commit correcto
} // namespace sentinel::sanitizador
