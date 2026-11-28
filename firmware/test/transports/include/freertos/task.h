#pragma once
#include "FreeRTOS.h"
using StackType_t = uint8_t;
struct StaticTask_t {};
using TaskHandle_t = StaticTask_t *;
constexpr unsigned portBYTE_ALIGNMENT = 16, portMAX_DELAY = ~0u;
TaskHandle_t xTaskCreateStatic(void (*)(void *), const char *, unsigned, void *,
                              unsigned, StackType_t *, StaticTask_t *);
void xTaskNotifyGive(TaskHandle_t);
unsigned ulTaskNotifyTake(int, unsigned);
