#pragma once
#include "../stubs/esp_heap_caps.h"
void *heap_caps_malloc(size_t size, uint32_t caps);
void heap_caps_free(void *memory);
