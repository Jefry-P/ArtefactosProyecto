#include "include/rules_store.hpp"
#include "nvs.h"
#include <cstdio>
#include <cstring>
#include <memory>
namespace sentinel::sanitizador {
namespace {
// Una clave por regla ("r00".."r31", ~300 bytes cada una). La partición NVS
// es de 24 KB y NVS escribe el valor nuevo antes de liberar el anterior: un
// único registro de 9 KB no cabe al reemplazarlo. Así, cambiar una regla
// solo escribe esa regla.
constexpr uint8_t Header[] = {'S', 'N', 'R', 'U', 1, 0, 0, 0};
constexpr const char *Namespace = "sanitiz_dns";
// Formato anterior (un solo registro de 9 KB): se lee y se retira al guardar.
constexpr uint8_t LegacyHeader[] = {'S', 'N', 'R', 'L', 1, 0, 0, 0};
constexpr const char *LegacyKey = "rules";
struct Entry { // solo bytes: sin relleno ABI
  char id[MaxRuleId + 1];
  char domain[DnsMaxName + 1];
  uint8_t flags; // bit0 block, bit1 subdominios
};
struct Stored {
  uint8_t header[8];
  Entry entry;
};
struct Legacy {
  uint8_t header[8];
  uint8_t count;
  Entry entries[MaxRules];
};
static_assert(sizeof(Entry) == 33 + 254 + 1, "entrada de regla fija");
static_assert(sizeof(Stored) == 8 + sizeof(Entry), "registro fijo");
static_assert(sizeof(Legacy) == 9 + MaxRules * sizeof(Entry), "legado fijo");

void key_of(size_t i, char out[4]) { snprintf(out, 4, "r%02u", unsigned(i)); }

bool to_rule(Entry &e, Rule &out) {
  e.id[MaxRuleId] = 0;
  e.domain[DnsMaxName] = 0;
  if (e.flags & ~3u)
    return false;
  Rule r;
  strcpy(r.id, e.id);
  strcpy(r.domain, e.domain);
  r.block = e.flags & 1;
  r.subdomains = e.flags & 2;
  out = r;
  return true;
}
void to_entry(const Rule &r, Entry &e) {
  memset(&e, 0, sizeof(e));
  strncpy(e.id, r.id, MaxRuleId);
  strncpy(e.domain, r.domain, DnsMaxName);
  e.flags = uint8_t((r.block ? 1 : 0) | (r.subdomains ? 2 : 0));
}
bool same(const Rule &a, const Rule &b) {
  return !strcmp(a.id, b.id) && !strcmp(a.domain, b.domain) &&
         a.block == b.block && a.subdomains == b.subdomains;
}
// Lee la clave i. 1 = regla válida, 0 = no existe, -1 = corrupta/error.
int read_slot(nvs_handle_t h, size_t i, Rule &out) {
  char key[4];
  key_of(i, key);
  Stored s;
  size_t size = sizeof(s);
  auto status = nvs_get_blob(h, key, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return 0;
  if (status != ESP_OK || size != sizeof(s))
    return -1;
  status = nvs_get_blob(h, key, &s, &size);
  if (status != ESP_OK || memcmp(s.header, Header, sizeof(Header)) ||
      !to_rule(s.entry, out))
    return -1;
  return 1;
}
// Formato anterior. true si no existe o se leyó bien.
bool read_legacy(nvs_handle_t h, RuleSet &out, bool &found) {
  found = false;
  size_t size = 0;
  auto status = nvs_get_blob(h, LegacyKey, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return true;
  found = true;
  std::unique_ptr<Legacy> r(new (std::nothrow) Legacy());
  if (!r || status != ESP_OK || size != sizeof(Legacy))
    return false;
  if (nvs_get_blob(h, LegacyKey, r.get(), &size) != ESP_OK ||
      memcmp(r->header, LegacyHeader, sizeof(LegacyHeader)) ||
      r->count > MaxRules)
    return false;
  for (unsigned i = 0; i < r->count; ++i) {
    Rule rule;
    if (!to_rule(r->entries[i], rule) || out.put(rule) != RuleSet::Put::Added)
      return false;
  }
  return true;
}
} // namespace

RulesLoad load_rules(RuleSet &out) {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READONLY, &handle);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return RulesLoad::Missing;
  if (status != ESP_OK)
    return RulesLoad::Error;
  std::unique_ptr<RuleSet> next(new (std::nothrow) RuleSet());
  if (!next) {
    nvs_close(handle);
    return RulesLoad::Error;
  }
  bool ok = true, any = false;
  for (size_t i = 0; ok && i < MaxRules; ++i) {
    Rule rule;
    int r = read_slot(handle, i, rule);
    // Duplicado o inválido (put lo valida): registro corrupto.
    if (r < 0 || (r > 0 && next->put(rule) != RuleSet::Put::Added))
      ok = false;
    any |= r > 0;
  }
  bool legacy = false;
  if (ok && !any) // solo hay formato anterior (o nada)
    ok = read_legacy(handle, *next, legacy);
  nvs_close(handle);
  if (!ok)
    return RulesLoad::Error; // nunca formatea ni borra
  if (!any && !legacy)
    return RulesLoad::Missing;
  out = *next;
  return RulesLoad::Loaded;
}

bool save_rules(const RuleSet &rules) {
  if (rules.count() > MaxRules)
    return false;
  nvs_handle_t handle;
  esp_err_t status = nvs_open(Namespace, NVS_READWRITE, &handle);
  if (status != ESP_OK)
    return false;
  // Estado actual por clave: qué regla ocupa cada una (~9 KB, en heap).
  std::unique_ptr<Rule[]> stored(new (std::nothrow) Rule[MaxRules]);
  if (!stored) {
    nvs_close(handle);
    return false;
  }
  bool occupied[MaxRules] = {};
  for (size_t i = 0; i < MaxRules; ++i) {
    int r = read_slot(handle, i, stored[i]);
    occupied[i] = r != 0; // una clave corrupta se reescribe o se retira
    if (r < 0)
      stored[i] = Rule{};
  }
  // 1) Retirar lo que ya no está (y el formato anterior): libera espacio
  // antes de escribir.
  for (size_t i = 0; status == ESP_OK && i < MaxRules; ++i) {
    if (!occupied[i])
      continue;
    bool keep = false;
    for (size_t j = 0; j < rules.count(); ++j)
      keep |= stored[i].id[0] && !strcmp(rules.at(j).id, stored[i].id);
    if (!keep) {
      char key[4];
      key_of(i, key);
      status = nvs_erase_key(handle, key);
      occupied[i] = false;
    }
  }
  if (status == ESP_OK) {
    auto legacy = nvs_erase_key(handle, LegacyKey);
    if (legacy != ESP_OK && legacy != ESP_ERR_NVS_NOT_FOUND)
      status = legacy;
  }
  // 2) Escribir solo reglas nuevas o cambiadas, en su clave o en una libre.
  for (size_t j = 0; status == ESP_OK && j < rules.count(); ++j) {
    const Rule &rule = rules.at(j);
    size_t slot = MaxRules;
    for (size_t i = 0; i < MaxRules && slot == MaxRules; ++i)
      if (occupied[i] && !strcmp(stored[i].id, rule.id))
        slot = i;
    if (slot < MaxRules && same(stored[slot], rule))
      continue; // sin cambios
    for (size_t i = 0; i < MaxRules && slot == MaxRules; ++i)
      if (!occupied[i])
        slot = i;
    if (slot == MaxRules) {
      status = ESP_FAIL;
      break;
    }
    Stored s;
    memcpy(s.header, Header, sizeof(Header));
    to_entry(rule, s.entry);
    char key[4];
    key_of(slot, key);
    status = nvs_set_blob(handle, key, &s, sizeof(s));
    if (status == ESP_OK) {
      occupied[slot] = true;
      stored[slot] = rule;
    }
  }
  if (status == ESP_OK)
    status = nvs_commit(handle);
  nvs_close(handle);
  return status == ESP_OK;
}
} // namespace sentinel::sanitizador
