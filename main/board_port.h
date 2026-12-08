#pragma once

/*
 * The MyBot application is deliberately independent of the physical board.
 * Keep all display, audio, battery and key bring-up behind this small port
 * surface.  A stopWatch board port can replace board_port.c without touching
 * Wi-Fi, Bot Station, RTC, captions or the LVGL UI.
 */

#include <stdbool.h>
#include <stdint.h>

#include "button_gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_codec_dev.h"
#include "iot_button.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STOPWATCH_BUTTON_A 0
#define STOPWATCH_BUTTON_B 1
#define STOPWATCH_BUTTON_NUM 2

/* Board-wide initialization. It is safe to call once during app startup. */
esp_err_t stopwatch_board_init(void);

/* Display and input. The UI owns LVGL locking after startup. */
lv_display_t *stopwatch_display_start(void);
bool stopwatch_display_lock(int32_t timeout_ms);
void stopwatch_display_unlock(void);
esp_err_t stopwatch_display_brightness_set(int percent);

/* Cloud 3A returns the same duplex codec for both directions. Its opens/closes
 * must go through duplex_codec_acquire/release to preserve the other user. */
esp_codec_dev_handle_t stopwatch_audio_codec_speaker_init(void);
esp_codec_dev_handle_t stopwatch_audio_codec_microphone_init(void);

/* Shared native I2C bus and M5PM1 battery voltage/charge status. */
i2c_master_bus_handle_t stopwatch_i2c_get_handle(void);
esp_err_t stopwatch_battery_read(unsigned *percent, bool *charging);

/* Internal board power/IO-expander hooks, implemented with M5's native drivers. */
esp_err_t stopwatch_power_init(i2c_master_bus_handle_t bus);
esp_err_t stopwatch_panel_reset(void);
esp_err_t stopwatch_speaker_enable(bool enable);

/* Physical volume keys: A is GPIO2 (up), B is GPIO1 (down). */
esp_err_t stopwatch_iot_button_create(button_handle_t buttons[], int *count, int capacity);

#ifdef __cplusplus
}
#endif
