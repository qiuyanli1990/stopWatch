/**
 * @file aosl_mem_psram.c
 * @brief Override Agora AOSL memory HAL to allocate from PSRAM
 *
 * The AOSL library's default aosl_hal_memory.c (compiled into libaosl.a) calls
 * heap_caps_malloc without the SPIRAM flag, causing Agora's internal memory pool
 * to consume internal DRAM, a limited resource on ESP32-S3.
 *
 * This file uses GNU ld --wrap to intercept all four AOSL memory HAL functions
 * and redirect them to PSRAM, with transparent DRAM fallback.
 *
 * Linker --wrap flags are set in this component's CMakeLists.txt.
 */

#include <stddef.h>
#include "esp_heap_caps.h"

void *__wrap_aosl_hal_malloc(unsigned int size)
{
    void *ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = heap_caps_malloc(size, MALLOC_CAP_DEFAULT);
    }
    return ptr;
}

void *__wrap_aosl_hal_calloc(unsigned int count, unsigned int size)
{
    void *ptr = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = heap_caps_calloc(count, size, MALLOC_CAP_DEFAULT);
    }
    return ptr;
}

void *__wrap_aosl_hal_realloc(void *ptr, unsigned int size)
{
    void *new_ptr = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!new_ptr && size > 0) {
        new_ptr = heap_caps_realloc(ptr, size, MALLOC_CAP_DEFAULT);
    }
    return new_ptr;
}

void __wrap_aosl_hal_free(void *ptr)
{
    heap_caps_free(ptr);
}
