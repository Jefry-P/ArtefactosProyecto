#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2;
size_t heap_caps_get_largest_free_block(uint32_t);
constexpr uint32_t MALLOC_CAP_SPIRAM = 4;
void *heap_caps_malloc(size_t, uint32_t);
void heap_caps_free(void *);
