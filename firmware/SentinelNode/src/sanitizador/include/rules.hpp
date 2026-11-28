#pragma once
// Reglas DNS (encargo C, tarea 1.2). Lógica pura: normalización, precedencia
// y paginación. La persistencia vive en rules_store.
#include "dns_message.hpp"
#include <cJSON.h>
namespace sentinel::sanitizador {
constexpr size_t MaxRules = 32;
constexpr size_t MaxRuleId = 32;
struct Rule {
  char id[MaxRuleId + 1] = {};
  char domain[DnsMaxName + 1] = {};
  bool block = true;
  bool subdomains = false;
};
enum class RuleAction { None, Allow, Block };
// rule_id del contrato: [A-Za-z0-9._:-]{1,32}.
bool valid_rule_id(const char *id);
// Minúsculas, sin punto final y LDH del contrato. false si no cumple.
bool normalize_domain(const char *in, char out[DnsMaxName + 1]);
bool parse_rule(const cJSON *args, Rule &out); // args de rules.put
cJSON *rule_json(const Rule &);

class RuleSet {
  Rule items[MaxRules];
  size_t used = 0;

public:
  enum class Put { Added, Replaced, Full, Invalid };
  Put put(const Rule &);           // mismo rule_id reemplaza
  bool remove(const char *id);
  size_t count() const { return used; }
  const Rule &at(size_t i) const { return items[i]; }
  void clear() { used = 0; }
  // Regla más específica (dominio más largo) gana; a igual dominio, allow.
  // Exacta solo coincide con el nombre; con subdominios exige frontera ".".
  RuleAction match(const char *name) const;
  // {kind:"sanitizador.rules",rules,next,more} ordenado por rule_id.
  bool page_json(const char *after, unsigned limit, char *out,
                 size_t capacity) const;
};
} // namespace sentinel::sanitizador
