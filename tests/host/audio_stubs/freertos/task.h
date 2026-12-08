#pragma once
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
int xTaskCreatePinnedToCore(void (*body)(void *), const char *name, unsigned stack,
                            void *argument, unsigned priority, TaskHandle_t *handle, int core);
void vTaskDelay(uint32_t ticks);
void vTaskDelete(void *task);
