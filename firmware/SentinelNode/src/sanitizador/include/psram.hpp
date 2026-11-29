#pragma once
// Objetos grandes del Sanitizador (reglas, motor DNS) en PSRAM: la RAM
// interna queda para Wi-Fi, BLE y pilas de tareas. En host, heap normal.
#include <new>
#include <utility>
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#else
#include <cstdlib>
#endif
namespace sentinel::sanitizador {
template <class T, class... A> T *psram_new(A &&...args) {
#if defined(ESP_PLATFORM)
  void *p = heap_caps_malloc(sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) // sin PSRAM disponible: heap interno antes que fallar
    p = heap_caps_malloc(sizeof(T), MALLOC_CAP_8BIT);
#else
  void *p = malloc(sizeof(T));
#endif
  return p ? new (p) T(std::forward<A>(args)...) : nullptr;
}
template <class T> void psram_delete(T *p) {
  if (!p)
    return;
  p->~T();
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  free(p);
#endif
}
} // namespace sentinel::sanitizador
