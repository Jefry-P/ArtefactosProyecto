// NVS falso: claves por espacio de nombres, escritura en dos fases
// (set + commit), fallos inyectables y presupuesto de bytes opcional que
// imita la falta de espacio de la partición real (24 KB): reemplazar un
// valor exige espacio para el nuevo antes de liberar el anterior.
#include "stubs/nvs.h"
#include <cstring>
#include <map>
#include <string>
#include <vector>
namespace {
using Blob = std::vector<unsigned char>;
using Space = std::map<std::string, Blob>;
std::map<std::string, Space> committed;
// Una sola transacción abierta a la vez basta para estas pruebas.
std::string open_ns;
Space staged;
bool staged_dirty = false;
size_t bytes(const Space &s) {
  size_t n = 0;
  for (auto &[k, v] : s)
    n += v.size();
  return n;
}
} // namespace
namespace fake_nvs {
bool fail_commit = false, fail_open = false;
size_t budget = 0; // 0 = sin límite
void reset() {
  committed.clear();
  staged_dirty = false;
  fail_commit = fail_open = false;
  budget = 0;
}
void corrupt() { // corrompe todos los valores guardados
  for (auto &[ns, space] : committed)
    for (auto &[k, v] : space)
      if (!v.empty())
        v[0] ^= 0xff;
}
bool contains(const char *b, size_t n) {
  for (auto &[ns, space] : committed)
    for (auto &[k, v] : space)
      for (size_t i = 0; i + n <= v.size(); ++i)
        if (!memcmp(&v[i], b, n))
          return true;
  return false;
}
size_t used() {
  size_t n = 0;
  for (auto &[ns, space] : committed)
    n += bytes(space);
  return n;
}
} // namespace fake_nvs
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) {
  if (fake_nvs::fail_open)
    return ESP_FAIL;
  auto it = committed.find(ns);
  bool exists = it != committed.end() && !it->second.empty();
  if (mode == NVS_READONLY && !exists)
    return ESP_ERR_NVS_NOT_FOUND;
  open_ns = ns;
  staged = exists ? it->second : Space{};
  staged_dirty = false;
  *h = 1;
  return ESP_OK;
}
void nvs_close(nvs_handle_t) { staged_dirty = false; } // descarta lo no confirmado
esp_err_t nvs_get_blob(nvs_handle_t, const char *key, void *out, size_t *n) {
  auto it = committed.find(open_ns);
  if (it == committed.end())
    return ESP_ERR_NVS_NOT_FOUND;
  auto k = it->second.find(key);
  if (k == it->second.end())
    return ESP_ERR_NVS_NOT_FOUND;
  if (out) {
    if (*n < k->second.size())
      return ESP_FAIL;
    memcpy(out, k->second.data(), k->second.size());
  }
  *n = k->second.size();
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char *key, const void *p, size_t n) {
  if (fake_nvs::budget) {
    // Todo lo guardado (incluido el valor anterior de esta clave) + el nuevo.
    size_t need = fake_nvs::used() - bytes(committed[open_ns]) + bytes(staged) + n;
    if (need > fake_nvs::budget)
      return ESP_FAIL; // ESP_ERR_NVS_NOT_ENOUGH_SPACE en la placa
  }
  auto b = static_cast<const unsigned char *>(p);
  staged[key].assign(b, b + n);
  staged_dirty = true;
  return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char *key) {
  if (!staged.erase(key))
    return ESP_ERR_NVS_NOT_FOUND;
  staged_dirty = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) {
  if (fake_nvs::fail_commit)
    return ESP_FAIL;
  if (staged_dirty)
    committed[open_ns] = staged;
  return ESP_OK;
}
