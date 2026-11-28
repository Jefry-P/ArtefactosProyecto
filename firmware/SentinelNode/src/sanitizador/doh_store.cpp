#include "include/doh_store.hpp"
#include "nvs.h"
#include <cstring>
#include <memory>
namespace sentinel::sanitizador {
namespace {
constexpr uint8_t Header[] = {'S', 'N', 'D', 'H', 1, 0, 0, 0};
constexpr const char *Namespace = "sanitiz_doh", *Key = "cfg";
struct Record { // solo bytes: sin relleno ABI
  uint8_t header[8];
  char endpoint[DohMaxEndpoint + 1];
  char ca[DohMaxCa + 1];
};
static_assert(sizeof(Record) == 8 + 257 + 1537, "registro DoH fijo");
} // namespace

DohLoad load_doh(DohConfig &out) {
  nvs_handle_t handle;
  auto status = nvs_open(Namespace, NVS_READONLY, &handle);
  if (status == ESP_ERR_NVS_NOT_FOUND)
    return DohLoad::Missing;
  if (status != ESP_OK)
    return DohLoad::Error;
  size_t size = 0;
  status = nvs_get_blob(handle, Key, nullptr, &size);
  if (status == ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(handle);
    return DohLoad::Missing;
  }
  std::unique_ptr<Record> r(new (std::nothrow) Record());
  if (!r) {
    nvs_close(handle);
    return DohLoad::Error;
  }
  if (status == ESP_OK && size == sizeof(Record))
    status = nvs_get_blob(handle, Key, r.get(), &size);
  else if (status == ESP_OK)
    status = ESP_FAIL;
  nvs_close(handle);
  if (status != ESP_OK || memcmp(r->header, Header, sizeof(Header)))
    return DohLoad::Error;
  r->endpoint[DohMaxEndpoint] = 0;
  r->ca[DohMaxCa] = 0;
  // Se revalida al cargar: un registro alterado no se usa.
  if (!doh_endpoint_valid(r->endpoint) || !doh_ca_valid(r->ca))
    return DohLoad::Error;
  strcpy(out.endpoint, r->endpoint);
  strcpy(out.ca, r->ca);
  return DohLoad::Loaded;
}

bool save_doh(const DohConfig &c) {
  if (!doh_endpoint_valid(c.endpoint) || !doh_ca_valid(c.ca))
    return false;
  std::unique_ptr<Record> r(new (std::nothrow) Record());
  if (!r)
    return false;
  memcpy(r->header, Header, sizeof(Header));
  strncpy(r->endpoint, c.endpoint, DohMaxEndpoint);
  strncpy(r->ca, c.ca, DohMaxCa);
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
