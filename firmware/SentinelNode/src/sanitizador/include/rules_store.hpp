#pragma once
// Persistencia de reglas DNS (encargo C, tarea 1.2). Mismo patrón que
// upstream/ap: registro de tamaño fijo con cabecera de versión, commit antes
// de confirmar, nunca formatea ni borra ante corrupción.
#include "rules.hpp"
namespace sentinel::sanitizador {
enum class RulesLoad { Loaded, Missing, Error };
RulesLoad load_rules(RuleSet &out);
bool save_rules(const RuleSet &); // true solo tras nvs_commit correcto
} // namespace sentinel::sanitizador
