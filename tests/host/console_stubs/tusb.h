#pragma once
#include <stdbool.h>
#include <stdint.h>
bool tud_cdc_n_ready(uint8_t interface);
uint32_t tud_cdc_n_write_available(uint8_t interface);
uint32_t tud_cdc_n_write(uint8_t interface, const void *buffer, uint32_t length);
uint32_t tud_cdc_n_write_flush(uint8_t interface);
