#pragma once
#include <cstddef>
constexpr int UART_NUM_0 = 0;
bool uart_is_driver_installed(int);
int uart_write_bytes(int, const void *, size_t);
