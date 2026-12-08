#include "device_power.h"

#include "board_port.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#define TAG "DEVICE_POWER"
#define BATTERY_POLL_US (5LL * 1000 * 1000)
#define BRIGHTNESS_SAVE_DELAY_US (1000LL * 1000)
#define BRIGHTNESS_RETRY_US (5LL * 1000 * 1000)

static portMUX_TYPE power_lock = portMUX_INITIALIZER_UNLOCKED;
static device_power_status_t power_status = {.brightness = DEVICE_BRIGHTNESS_DEFAULT};
static TaskHandle_t power_task_handle;
static unsigned brightness_generation;
static unsigned saved_generation;
static int64_t brightness_changed_us;
static int64_t save_retry_us;

void device_power_get_status(device_power_status_t *status)
{
    portENTER_CRITICAL(&power_lock);
    *status = power_status;
    portEXIT_CRITICAL(&power_lock);
}

esp_err_t device_power_set_brightness(unsigned percent)
{
    if (percent < DEVICE_BRIGHTNESS_MIN || percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t result = stopwatch_display_brightness_set((int)percent);
    if (result != ESP_OK) {
        return result;
    }
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&power_lock);
    if (!power_status.brightness_available || power_status.brightness != percent) {
        power_status.brightness = percent;
        brightness_generation++;
        brightness_changed_us = now;
    }
    power_status.brightness_available = true;
    portEXIT_CRITICAL(&power_lock);
    return ESP_OK;
}

static void poll_battery(void)
{
    device_power_status_t sample = {0};
    unsigned percent = 0;
    bool charging = false;
    if (stopwatch_battery_read(&percent, &charging) == ESP_OK && percent <= 100) {
        sample.battery = DEVICE_BATTERY_AVAILABLE;
        sample.battery_percent = percent;
        sample.charging = charging;
    }
    portENTER_CRITICAL(&power_lock);
    power_status.battery = sample.battery;
    power_status.battery_percent = sample.battery_percent;
    power_status.charging = sample.charging;
    power_status.full = false; /* M5PM1 has no fuel-gauge full-charge flag. */
    portEXIT_CRITICAL(&power_lock);
}

static void save_brightness(int64_t now)
{
    portENTER_CRITICAL(&power_lock);
    const unsigned generation = brightness_generation;
    const unsigned percent = power_status.brightness;
    const int64_t changed = brightness_changed_us;
    portEXIT_CRITICAL(&power_lock);
    if (generation == saved_generation || now - changed < BRIGHTNESS_SAVE_DELAY_US ||
        now < save_retry_us) {
        return;
    }
    nvs_handle_t handle;
    esp_err_t result = nvs_open("display", NVS_READWRITE, &handle);
    if (result == ESP_OK) {
        result = nvs_set_u8(handle, "brightness", (uint8_t)percent);
        if (result == ESP_OK) {
            result = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (result == ESP_OK) {
        saved_generation = generation;
    } else {
        save_retry_us = now + BRIGHTNESS_RETRY_US;
        ESP_LOGW(TAG, "Brightness preference not saved: %s", esp_err_to_name(result));
    }
}

static void power_task(void *argument)
{
    (void)argument;
    int64_t next_battery_us = 0;
    for (;;) {
        const int64_t now = esp_timer_get_time();
        if (now >= next_battery_us) {
            poll_battery();
            next_battery_us = now + BATTERY_POLL_US;
        }
        save_brightness(now);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

esp_err_t device_power_init(void)
{
    if (power_task_handle) {
        return ESP_OK;
    }
    uint8_t brightness = DEVICE_BRIGHTNESS_DEFAULT;
    nvs_handle_t handle;
    if (nvs_open("display", NVS_READONLY, &handle) == ESP_OK) {
        uint8_t saved;
        if (nvs_get_u8(handle, "brightness", &saved) == ESP_OK &&
            saved >= DEVICE_BRIGHTNESS_MIN && saved <= 100) {
            brightness = saved;
        }
        nvs_close(handle);
    }
    if (stopwatch_display_lock(1000)) {
        device_power_status_t current;
        device_power_get_status(&current);
        if (!current.brightness_available) {
            esp_err_t result = stopwatch_display_brightness_set(brightness);
            if (result == ESP_OK) {
                portENTER_CRITICAL(&power_lock);
                power_status.brightness = brightness;
                power_status.brightness_available = true;
                portEXIT_CRITICAL(&power_lock);
            } else {
                ESP_LOGW(TAG, "Could not apply startup brightness: %s", esp_err_to_name(result));
            }
        }
        stopwatch_display_unlock();
    }
    if (xTaskCreate(power_task, "device_power", 3072, NULL, 1, &power_task_handle) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
