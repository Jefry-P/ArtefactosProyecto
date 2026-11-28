#include "include/rules_store.hpp"
#include "nvs.h"
#include <cstring>
#include <memory>
namespace sentinel::sanitizador {
namespace {
constexpr uint8_t Header[] = {'S', 'N', 'R', 'L', 1, 0, 0, 0};
constexpr const char *Namespace = "sanitiz_dns", *Key = "rules";
struct Entry { // solo bytes: sin relleno ABI
  char id[MaxRuleId + 1];
  char domain[DnsMaxName + 1];
  uint8_t flags; // bit0 block, bit1 subdominios
};
struct Record {
  uint8_t header[8];
  uint8_t count;
  Entry entries[MaxRules];
};
static_assert(sizeof(Entry) == 33 + 254 + 1, "entrada de regla fija");
static_assert(sizeof(Record) == 9 + MaxRules * sizeof(Entry), "registro fijo");
} // namespace

RulesLoad load_rules(RuleSet &out) {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READONLY, &handle);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return RulesLoad::Missing;
  if (status != ESP_OK)
    return RulesLoad::Error;
  size_t size = 0;
  status = nvs_get_blob(handle, Key, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(handle);
    return RulesLoad::Missing;
  }
  // ~9 KB: en heap para no cargar la pila del supervisor.
  std::unique_ptr<Record> r(new (std::nothrow) Record());
  if (!r) {
    nvs_close(handle);
    return RulesLoad::Error;
  }
  if (status == ESP_OK && size == sizeof(Record))
    status = nvs_get_blob(handle, Key, r.get(), &size);
  else if (status == ESP_OK)
    status = ESP_FAIL;
  nvs_close(handle);
  if (status != ESP_OK || memcmp(r->header, Header, sizeof(Header)) ||
      r->count > MaxRules)
    return RulesLoad::Error;
  std::unique_ptr<RuleSet> next(new (std::nothrow) RuleSet());
  if (!next)
    return RulesLoad::Error;
  for (unsigned i = 0; i < r->count; ++i) {
    Entry &e = r->entries[i];
    e.id[MaxRuleId] = 0;
    e.domain[DnsMaxName] = 0;
    Rule rule;
    strcpy(rule.id, e.id);
    strcpy(rule.domain, e.domain);
    rule.block = e.flags & 1;
    rule.subdomains = e.flags & 2;
    // Duplicado, inválido o flags desconocidos: registro corrupto.
    if ((e.flags & ~3u) || next->put(rule) != RuleSet::Put::Added)
      return RulesLoad::Error;
  }
  out = *next;
  return RulesLoad::Loaded;
}

bool save_rules(const RuleSet &rules) {
  std::unique_ptr<Record> r(new (std::nothrow) Record());
  if (!r || rules.count() > MaxRules)
    return false;
  memcpy(r->header, Header, sizeof(Header));
  r->count = uint8_t(rules.count());
  for (size_t i = 0; i < rules.count(); ++i) {
    const Rule &rule = rules.at(i);
    Entry &e = r->entries[i];
    strncpy(e.id, rule.id, MaxRuleId);
    strncpy(e.domain, rule.domain, DnsMaxName);
    e.flags = uint8_t((rule.block ? 1 : 0) | (rule.subdomains ? 2 : 0));
  }
  nvs_handle_t handle;
  esp_err_t status = nvs_open(Namespace, NVS_READWRITE, &handle);
  if (status == ESP_OK) {
    status = nvs_set_blob(handle, Key, r.get(), sizeof(Record));
    if (status == ESP_OK)
      status = nvs_commit(handle);
    nvs_close(handle);
  }
  return status == ESP_OK;
}
} // namespace sentinel::sanitizador
