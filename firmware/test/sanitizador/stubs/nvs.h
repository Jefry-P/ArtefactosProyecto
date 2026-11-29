#pragma once
// NVS falso en memoria para pruebas de host del Sanitizador. Solo reproduce
// las llamadas que usa upstream_store.cpp e inyecta fallos de escritura.
#include "esp_err.h"
#include <cstddef>
using nvs_handle_t = unsigned;
constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
esp_err_t nvs_open(const char *, int, nvs_handle_t *);
void nvs_close(nvs_handle_t);
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
esp_err_t nvs_erase_key(nvs_handle_t, const char *);
esp_err_t nvs_commit(nvs_handle_t);
namespace fake_nvs {
void reset();
extern bool fail_commit, fail_open;
void corrupt();
bool contains(const char *bytes, size_t n);
extern size_t budget; // bytes totales; 0 = sin límite
size_t used();
} // namespace fake_nvs
