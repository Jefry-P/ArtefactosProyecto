#include "include/tls_memory.h"
#include "esp_heap_caps.h"
#include "mbedtls/platform.h"
#if !defined(MBEDTLS_PLATFORM_MEMORY) || defined(MBEDTLS_PLATFORM_CALLOC_MACRO)
#error "Sentinel requires a runtime-configurable mbedTLS allocator"
#endif
namespace sentinel {
namespace {
// PSRAM primero; RAM interna solo si la PSRAM no puede atender la petición.
// heap_caps_free libera bloques de cualquier región, así que convivir con
// reservas hechas antes del cambio (p. ej. BLE) es seguro.
void *tls_calloc(size_t count, size_t size) {
  void *p = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p
           : heap_caps_calloc(count, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void tls_free(void *p) { heap_caps_free(p); }
} // namespace

bool configure_tls_memory() {
  return mbedtls_platform_set_calloc_free(tls_calloc, tls_free) == 0;
}
} // namespace sentinel
