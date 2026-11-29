// NVS falso: un único blob con escritura en dos fases (set + commit).
#include "stubs/nvs.h"
#include <cstring>
#include <vector>
namespace {
std::vector<unsigned char> committed, staged;
bool exists = false, staged_exists = false, staged_dirty = false;
} // namespace
namespace fake_nvs {
bool fail_commit = false, fail_open = false;
void reset() {
  committed.clear();
  exists = staged_dirty = false;
  fail_commit = fail_open = false;
}
void corrupt() {
  if (exists && !committed.empty())
    committed[0] ^= 0xff;
}
bool contains(const char *bytes, size_t n) {
  if (!exists || committed.size() < n)
    return false;
  for (size_t i = 0; i + n <= committed.size(); ++i)
    if (!memcmp(&committed[i], bytes, n))
      return true;
  return false;
}
} // namespace fake_nvs
esp_err_t nvs_open(const char *, int mode, nvs_handle_t *h) {
  if (fake_nvs::fail_open)
    return ESP_FAIL;
  if (mode == NVS_READONLY && !exists)
    return ESP_ERR_NVS_NOT_FOUND;
  *h = 1;
  staged = committed;
  staged_exists = exists;
  staged_dirty = false;
  return ESP_OK;
}
void nvs_close(nvs_handle_t) { staged_dirty = false; } // descarta lo no confirmado
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *out, size_t *n) {
  if (!exists)
    return ESP_ERR_NVS_NOT_FOUND;
  if (out) {
    if (*n < committed.size())
      return ESP_FAIL;
    memcpy(out, committed.data(), committed.size());
  }
  *n = committed.size();
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *p, size_t n) {
  auto b = static_cast<const unsigned char *>(p);
  staged.assign(b, b + n);
  staged_exists = staged_dirty = true;
  return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char *) {
  if (!staged_exists)
    return ESP_ERR_NVS_NOT_FOUND;
  staged.clear();
  staged_exists = false;
  staged_dirty = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) {
  if (fake_nvs::fail_commit)
    return ESP_FAIL;
  if (staged_dirty) {
    committed = staged;
    exists = staged_exists;
  }
  return ESP_OK;
}
