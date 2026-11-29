#include "include/upstream_store.hpp"
#include "nvs.h"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
constexpr uint8_t Header[] = {'S', 'N', 'U', 'P', 1, 0, 0, 0};
// Espacio de nombres propio (máx. 15 caracteres) dentro del NVS oficial.
constexpr const char *Namespace = "sanitiz_upstrm", *Key = "upstream";
// Solo bytes: tamaño fijo, sin relleno ABI ni estructuras del SDK.
struct Record {
  uint8_t header[8] = {};
  char ssid[33] = {};
  char password[64] = {};
};
static_assert(sizeof(Record) == 105, "registro upstream de tamaño fijo");
void wipe(void *p, size_t n) {
  volatile auto *b = static_cast<volatile uint8_t *>(p);
  while (n--)
    *b++ = 0;
}
} // namespace

bool upstream_valid(const UpstreamConfig &c) {
  size_t ssid = strnlen(c.ssid, sizeof(c.ssid));
  return ssid >= 1 && ssid <= 32 &&
         strnlen(c.password, sizeof(c.password)) <= 63;
}

UpstreamLoad load_upstream(UpstreamConfig &out) {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READONLY, &handle);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return UpstreamLoad::Missing;
  if (status != ESP_OK)
    return UpstreamLoad::Error;
  size_t size = 0;
  status = nvs_get_blob(handle, Key, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(handle);
    return UpstreamLoad::Missing;
  }
  Record record;
  if (status == ESP_OK && size == sizeof(record)) {
    status = nvs_get_blob(handle, Key, &record, &size);
    if (status == ESP_OK && (size != sizeof(record) ||
                            memcmp(record.header, Header, sizeof(Header))))
      status = ESP_FAIL;
  } else if (status == ESP_OK)
    status = ESP_FAIL;
  nvs_close(handle);
  UpstreamConfig loaded;
  memcpy(loaded.ssid, record.ssid, sizeof(loaded.ssid));
  memcpy(loaded.password, record.password, sizeof(loaded.password));
  loaded.ssid[sizeof(loaded.ssid) - 1] = 0;
  loaded.password[sizeof(loaded.password) - 1] = 0;
  wipe(&record, sizeof(record));
  bool ok = status == ESP_OK && upstream_valid(loaded);
  if (ok)
    out = loaded;
  wipe(&loaded, sizeof(loaded));
  // Corrupción/error se informa; nunca se formatea ni se borra nada aquí.
  return ok ? UpstreamLoad::Loaded : UpstreamLoad::Error;
}

bool save_upstream(const UpstreamConfig &c) {
  if (!upstream_valid(c))
    return false;
  Record record;
  memcpy(record.header, Header, sizeof(Header));
  memcpy(record.ssid, c.ssid, strnlen(c.ssid, 32));
  memcpy(record.password, c.password, strnlen(c.password, 63));
  nvs_handle_t handle;
  esp_err_t status = nvs_open(Namespace, NVS_READWRITE, &handle);
  if (status == ESP_OK) {
    status = nvs_set_blob(handle, Key, &record, sizeof(record));
    if (status == ESP_OK)
      status = nvs_commit(handle);
    nvs_close(handle);
  }
  wipe(&record, sizeof(record));
  return status == ESP_OK;
}

bool erase_upstream() {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READWRITE, &handle);
  if (status != ESP_OK)
    return false;
  status = nvs_erase_key(handle, Key);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    status = ESP_OK;
  if (status == ESP_OK)
    status = nvs_commit(handle);
  nvs_close(handle);
  return status == ESP_OK;
}
} // namespace sentinel::sanitizador
