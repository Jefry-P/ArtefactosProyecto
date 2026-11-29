#include "include/ap_store.hpp"
#include "include/gateway.hpp"
#include "nvs.h"
#include <cstring>
namespace sentinel::sanitizador {
namespace {
constexpr uint8_t Header[] = {'S', 'N', 'A', 'P', 1, 0, 0, 0};
constexpr const char *Namespace = "sanitiz_ap", *Key = "ap";
struct Record { // solo bytes: tamaño fijo, sin relleno ABI
  uint8_t header[8] = {};
  char ssid[33] = {};
  char password[64] = {};
  uint8_t ipv4[4] = {}, netmask[4] = {};
};
static_assert(sizeof(Record) == 113, "registro AP de tamaño fijo");
void wipe(void *p, size_t n) {
  volatile auto *b = static_cast<volatile uint8_t *>(p);
  while (n--)
    *b++ = 0;
}
bool valid(const ApConfig &c) {
  size_t ssid = strnlen(c.ssid, sizeof(c.ssid));
  size_t key = strnlen(c.password, sizeof(c.password));
  unsigned prefix;
  return ssid >= 1 && ssid <= 32 && key >= 8 && key <= 63 && c.ipv4 &&
         valid_netmask(c.netmask, prefix) && prefix >= 16 && prefix <= 30;
}
} // namespace

ApLoad load_ap(ApConfig &out) {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READONLY, &handle);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return ApLoad::Missing;
  if (status != ESP_OK)
    return ApLoad::Error;
  size_t size = 0;
  status = nvs_get_blob(handle, Key, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(handle);
    return ApLoad::Missing;
  }
  Record r;
  if (status == ESP_OK && size == sizeof(r)) {
    status = nvs_get_blob(handle, Key, &r, &size);
    if (status == ESP_OK &&
        (size != sizeof(r) || memcmp(r.header, Header, sizeof(Header))))
      status = ESP_FAIL;
  } else if (status == ESP_OK)
    status = ESP_FAIL;
  nvs_close(handle);
  ApConfig c;
  memcpy(c.ssid, r.ssid, sizeof(c.ssid));
  memcpy(c.password, r.password, sizeof(c.password));
  c.ssid[sizeof(c.ssid) - 1] = 0;
  c.password[sizeof(c.password) - 1] = 0;
  memcpy(&c.ipv4, r.ipv4, 4);
  memcpy(&c.netmask, r.netmask, 4);
  wipe(&r, sizeof(r));
  bool ok = status == ESP_OK && valid(c);
  if (ok)
    out = c;
  wipe(&c, sizeof(c));
  return ok ? ApLoad::Loaded : ApLoad::Error; // nunca formatea ni borra
}

bool save_ap(const ApConfig &c) {
  if (!valid(c))
    return false;
  Record r;
  memcpy(r.header, Header, sizeof(Header));
  memcpy(r.ssid, c.ssid, strnlen(c.ssid, 32));
  memcpy(r.password, c.password, strnlen(c.password, 63));
  memcpy(r.ipv4, &c.ipv4, 4);
  memcpy(r.netmask, &c.netmask, 4);
  nvs_handle_t handle;
  esp_err_t status = nvs_open(Namespace, NVS_READWRITE, &handle);
  if (status == ESP_OK) {
    status = nvs_set_blob(handle, Key, &r, sizeof(r));
    if (status == ESP_OK)
      status = nvs_commit(handle);
    nvs_close(handle);
  }
  wipe(&r, sizeof(r));
  return status == ESP_OK;
}
} // namespace sentinel::sanitizador
