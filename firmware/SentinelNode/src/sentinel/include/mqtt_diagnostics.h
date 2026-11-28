#pragma once
#include "../../../SentinelConfig.h"
#if SENTINEL_SERIAL_TEST_DISPLAY
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include <cstdio>
#endif

namespace sentinel {
#if SENTINEL_SERIAL_TEST_DISPLAY
// Stage names are literals. Keep identifiers and network data out of UART.
inline void mqtt_test_failure(const char *stage, int code, bool allocation = false) {
  if (!uart_is_driver_installed(UART_NUM_0))
    return;
  char line[96];
  int n;
  if (allocation) {
    const auto largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    n = std::snprintf(line, sizeof(line),
                      "[P1 MQTT] stage=%s code=%d internal_largest=%zu\n",
                      stage, code, largest);
  } else {
    n = std::snprintf(line, sizeof(line), "[P1 MQTT] stage=%s code=%d\n",
                      stage, code);
  }
  if (n > 0 && static_cast<size_t>(n) < sizeof(line))
    uart_write_bytes(UART_NUM_0, line, n);
}
#else
inline void mqtt_test_failure(const char *, int, bool = false) {}
#endif
} // namespace sentinel
