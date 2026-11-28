// NVS falso: un blob por espacio de nombres, con escritura en dos fases
// (set + commit) y fallos inyectables.
#include "stubs/nvs.h"
#include <cstring>
#include <map>
#include <string>
#include <vector>
namespace {
struct Slot {
  std::vector<unsigned char> data;
  bool exists = false;
};
std::map<std::string, Slot> committed;
// Una sola transacción abierta a la vez basta para estas pruebas.
std::string open_ns;
Slot staged;
bool staged_dirty = false;
} // namespace
namespace fake_nvs {
bool fail_commit = false, fail_open = false;
void reset() {
  committed.clear();
  staged_dirty = false;
  fail_commit = fail_open = false;
}
void corrupt() { // corrompe todos los blobs guardados
  for (auto &[ns, slot] : committed)
    if (slot.exists && !slot.data.empty())
      slot.data[0] ^= 0xff;
}
bool contains(const char *bytes, size_t n) {
  for (auto &[ns, slot] : committed)
    for (size_t i = 0; slot.exists && i + n <= slot.data.size(); ++i)
      if (!memcmp(&slot.data[i], bytes, n))
        return true;
  return false;
}
} // namespace fake_nvs
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) {
  if (fake_nvs::fail_open)
    return ESP_FAIL;
  auto it = committed.find(ns);
  bool exists = it != committed.end() && it->second.exists;
  if (mode == NVS_READONLY && !exists)
    return ESP_ERR_NVS_NOT_FOUND;
  open_ns = ns;
  staged = exists ? it->second : Slot{};
  staged_dirty = false;
  *h = 1;
  return ESP_OK;
}
void nvs_close(nvs_handle_t) { staged_dirty = false; } // descarta lo no confirmado
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *out, size_t *n) {
  auto it = committed.find(open_ns);
  if (it == committed.end() || !it->second.exists)
    return ESP_ERR_NVS_NOT_FOUND;
  auto &data = it->second.data;
  if (out) {
    if (*n < data.size())
      return ESP_FAIL;
    memcpy(out, data.data(), data.size());
  }
  *n = data.size();
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *p, size_t n) {
  auto b = static_cast<const unsigned char *>(p);
  staged.data.assign(b, b + n);
  staged.exists = staged_dirty = true;
  return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char *) {
  if (!staged.exists)
    return ESP_ERR_NVS_NOT_FOUND;
  staged = Slot{};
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
