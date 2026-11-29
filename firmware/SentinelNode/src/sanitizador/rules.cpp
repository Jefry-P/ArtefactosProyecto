#include "include/rules.hpp"
#include <cstring>
namespace sentinel::sanitizador {
bool valid_rule_id(const char *id) {
  size_t n = id ? strnlen(id, MaxRuleId + 1) : 0;
  if (n < 1 || n > MaxRuleId)
    return false;
  for (size_t i = 0; i < n; ++i) {
    char c = id[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ':' ||
              c == '-';
    if (!ok)
      return false;
  }
  return true;
}

bool normalize_domain(const char *in, char out[DnsMaxName + 1]) {
  size_t n = in ? strnlen(in, DnsMaxName + 2) : 0;
  if (n && in[n - 1] == '.')
    --n; // "ejemplo.com." equivale a "ejemplo.com"
  if (n < 1 || n > DnsMaxName)
    return false;
  for (size_t i = 0; i < n; ++i) {
    char c = in[i];
    out[i] = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
  }
  out[n] = 0;
  return dns_contract_domain(out);
}

bool parse_rule(const cJSON *args, Rule &out) {
  auto id = cJSON_GetObjectItemCaseSensitive(args, "rule_id");
  auto domain = cJSON_GetObjectItemCaseSensitive(args, "domain");
  auto action = cJSON_GetObjectItemCaseSensitive(args, "action");
  auto sub = cJSON_GetObjectItemCaseSensitive(args, "include_subdomains");
  if (!cJSON_IsString(id) || !cJSON_IsString(domain) ||
      !cJSON_IsString(action) || !cJSON_IsBool(sub))
    return false;
  if (!valid_rule_id(id->valuestring))
    return false;
  bool block = !strcmp(action->valuestring, "block");
  if (!block && strcmp(action->valuestring, "allow"))
    return false;
  Rule r;
  if (!normalize_domain(domain->valuestring, r.domain))
    return false;
  strcpy(r.id, id->valuestring);
  r.block = block;
  r.subdomains = cJSON_IsTrue(sub);
  out = r;
  return true;
}

cJSON *rule_json(const Rule &r) {
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "rule_id", r.id);
  cJSON_AddStringToObject(j, "domain", r.domain);
  cJSON_AddStringToObject(j, "action", r.block ? "block" : "allow");
  cJSON_AddBoolToObject(j, "include_subdomains", r.subdomains);
  return j;
}

RuleSet::Put RuleSet::put(const Rule &r) {
  char domain[DnsMaxName + 1];
  if (!valid_rule_id(r.id) || !normalize_domain(r.domain, domain) ||
      strcmp(domain, r.domain))
    return Put::Invalid;
  for (size_t i = 0; i < used; ++i)
    if (!strcmp(items[i].id, r.id)) {
      items[i] = r;
      return Put::Replaced;
    }
  if (used >= MaxRules)
    return Put::Full;
  items[used++] = r;
  return Put::Added;
}

bool RuleSet::remove(const char *id) {
  for (size_t i = 0; id && i < used; ++i)
    if (!strcmp(items[i].id, id)) {
      items[i] = items[--used];
      items[used] = Rule{};
      return true;
    }
  return false;
}

RuleAction RuleSet::match(const char *name) const {
  if (!name || !*name)
    return RuleAction::None;
  size_t n = strlen(name), best = 0;
  RuleAction action = RuleAction::None;
  for (size_t i = 0; i < used; ++i) {
    const Rule &r = items[i];
    size_t d = strlen(r.domain);
    bool hit = n == d && !memcmp(name, r.domain, d);
    // Sufijo con frontera: "evil-bad.com" no coincide con "bad.com".
    if (!hit && r.subdomains && n > d && name[n - d - 1] == '.' &&
        !memcmp(name + n - d, r.domain, d))
      hit = true;
    if (!hit)
      continue;
    RuleAction a = r.block ? RuleAction::Block : RuleAction::Allow;
    if (d > best || (d == best && a == RuleAction::Allow)) {
      best = d;
      action = a;
    }
  }
  return action;
}

bool RuleSet::page_json(const char *after, unsigned limit, char *out,
                        size_t capacity) const {
  if (limit < 1 || limit > 4)
    return false;
  // Orden estable por rule_id sin copiar: selección del siguiente mayor.
  const Rule *page[4] = {};
  unsigned taken = 0;
  const char *cursor = after;
  bool more = false;
  while (true) {
    const Rule *next = nullptr;
    for (size_t i = 0; i < used; ++i)
      if ((!cursor || strcmp(items[i].id, cursor) > 0) &&
          (!next || strcmp(items[i].id, next->id) < 0))
        next = &items[i];
    if (!next)
      break;
    if (taken == limit) {
      more = true;
      break;
    }
    page[taken++] = next;
    cursor = next->id;
  }
  auto j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "kind", "sanitizador.rules");
  auto rules = cJSON_AddArrayToObject(j, "rules");
  for (unsigned i = 0; i < taken; ++i)
    cJSON_AddItemToArray(rules, rule_json(*page[i]));
  if (more)
    cJSON_AddStringToObject(j, "next", page[taken - 1]->id);
  else
    cJSON_AddNullToObject(j, "next");
  cJSON_AddBoolToObject(j, "more", more);
  bool ok = cJSON_PrintPreallocated(j, out, int(capacity), false);
  cJSON_Delete(j);
  return ok;
}
} // namespace sentinel::sanitizador
