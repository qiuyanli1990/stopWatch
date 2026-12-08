#pragma once
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#define pdPASS 1
int xTaskCreate(void (*body)(void *), const char *name, unsigned stack,
                void *argument, unsigned priority, void *handle);
void vTaskDelay(uint32_t ticks);
