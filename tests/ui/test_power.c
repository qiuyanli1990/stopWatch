#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Use the actual service with checked I2C/NVS/FreeRTOS boundary mocks. */
#include "../../main/device_power.c"

lv_display_t *stopwatch_display_start(void) { return NULL; }
bool stopwatch_display_lock(int timeout_ms);
void stopwatch_display_unlock(void);
esp_err_t stopwatch_display_brightness_set(int percent);
esp_codec_dev_handle_t stopwatch_audio_codec_speaker_init(void) { return NULL; }
esp_codec_dev_handle_t stopwatch_audio_codec_microphone_init(void) { return NULL; }
i2c_master_bus_handle_t stopwatch_i2c_get_handle(void);
uint8_t stopwatch_battery_i2c_addr(void) { return 0x55; }
uint32_t stopwatch_battery_i2c_speed_hz(void) { return 400000; }
esp_err_t stopwatch_iot_button_create(button_handle_t buttons[], int *count, int capacity)
{
    (void)buttons;
    (void)count;
    (void)capacity;
    return ESP_ERR_NOT_SUPPORTED;
}

static int64_t test_now;
static unsigned battery_percent = 78;
static bool charging;
static bool battery_failed;
static bool display_failed;
static bool display_lock_failed;
static bool task_failed;
static bool nvs_failed;
static bool nvs_has_value;
static uint8_t nvs_value;
static uint8_t pending_nvs;
static unsigned commits;
static unsigned writes;
static unsigned display_calls;
static unsigned task_calls;
static unsigned last_brightness;

void host_log(const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}

const char *esp_err_to_name(esp_err_t error) { return error == ESP_OK ? "ESP_OK" : "ESP_FAIL"; }
int64_t esp_timer_get_time(void) { return test_now; }
i2c_master_bus_handle_t bsp_i2c_get_handle(void) { return (void *)1; }
bool bsp_display_lock(int timeout_ms) { assert(timeout_ms == 1000); return !display_lock_failed; }
void bsp_display_unlock(void) {}
esp_err_t bsp_display_brightness_set(int percent)
{
    assert(percent >= 10 && percent <= 100);
    display_calls++;
    if (display_failed) {
        return ESP_FAIL;
    }
    last_brightness = (unsigned)percent;
    return ESP_OK;
}

bool stopwatch_display_lock(int timeout_ms) { return bsp_display_lock(timeout_ms); }
void stopwatch_display_unlock(void) { bsp_display_unlock(); }
esp_err_t stopwatch_display_brightness_set(int percent)
{
    return bsp_display_brightness_set(percent);
}
i2c_master_bus_handle_t stopwatch_i2c_get_handle(void) { return bsp_i2c_get_handle(); }

esp_err_t stopwatch_battery_read(unsigned *percent, bool *active)
{
    if (battery_failed) return ESP_FAIL;
    *percent = battery_percent;
    *active = charging;
    return ESP_OK;
}

BaseType_t xTaskCreate(TaskFunction_t task, const char *name, uint32_t stack_size,
                      void *argument, UBaseType_t priority, TaskHandle_t *handle)
{
    assert(task == power_task && !strcmp(name, "device_power"));
    assert(stack_size == 3072 && priority == 1 && argument == NULL);
    if (task_failed) {
        return 0;
    }
    task_calls++;
    *handle = (void *)3;
    return pdPASS;
}

void vTaskDelay(TickType_t ticks) { (void)ticks; assert(!"Infinite task not used in host test"); }

esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *handle)
{
    assert(!strcmp(name, "display"));
    if (nvs_failed || (mode == NVS_READONLY && !nvs_has_value)) {
        return ESP_FAIL;
    }
    *handle = 1;
    return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value)
{
    assert(handle == 1 && !strcmp(key, "brightness"));
    if (!nvs_has_value) {
        return ESP_FAIL;
    }
    *value = nvs_value;
    return ESP_OK;
}
esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value)
{
    assert(handle == 1 && !strcmp(key, "brightness"));
    assert(value >= 10 && value <= 100);
    writes++;
    pending_nvs = value;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    assert(handle == 1);
    commits++;
    nvs_value = pending_nvs;
    nvs_has_value = true;
    return ESP_OK;
}
void nvs_close(nvs_handle_t handle) { assert(handle == 1); }

static void reset_service(void)
{
    power_status = (device_power_status_t){.brightness = DEVICE_BRIGHTNESS_DEFAULT};
    power_task_handle = NULL;
    brightness_generation = saved_generation = 0;
    brightness_changed_us = save_retry_us = 0;
    display_failed = display_lock_failed = task_failed = nvs_failed = false;
    display_calls = task_calls = writes = commits = 0;
    test_now = 0;
}

int main(void)
{
    assert(device_power_init() == ESP_OK);
    assert(last_brightness == 40 && !commits && !writes && task_calls == 1);
    assert(power_status.brightness_available);
    assert(device_power_init() == ESP_OK && task_calls == 1);
    poll_battery();
    device_power_status_t snapshot;
    device_power_get_status(&snapshot);
    assert(snapshot.battery == DEVICE_BATTERY_AVAILABLE && snapshot.battery_percent == 78);
    assert(!snapshot.charging && !snapshot.full);

    charging = true;
    poll_battery();
    assert(power_status.charging);
    charging = false;
    battery_percent = 100;
    poll_battery();
    assert(!power_status.full && !power_status.charging);
    battery_percent = 0;
    poll_battery();
    assert(power_status.battery == DEVICE_BATTERY_AVAILABLE && power_status.battery_percent == 0);
    battery_percent = 101;
    poll_battery();
    assert(power_status.battery == DEVICE_BATTERY_UNAVAILABLE);
    assert(!power_status.charging && power_status.battery_percent == 0);
    battery_percent = 78;
    battery_failed = true;
    poll_battery();
    assert(power_status.battery == DEVICE_BATTERY_UNAVAILABLE);
    assert(!power_status.charging && power_status.battery_percent == 0);
    battery_failed = false;
    poll_battery();
    assert(power_status.battery == DEVICE_BATTERY_AVAILABLE);

    test_now = 100;
    assert(device_power_set_brightness(20) == ESP_OK);
    save_brightness(900000);
    assert(!writes);
    test_now = 900000;
    assert(device_power_set_brightness(60) == ESP_OK);
    save_brightness(1100000);
    assert(!writes);
    save_brightness(1900000);
    assert(writes == 1 && commits == 1 && nvs_value == 60);
    save_brightness(2000000);
    assert(commits == 1);
    test_now = 2000000;
    assert(device_power_set_brightness(80) == ESP_OK);
    nvs_failed = true;
    save_brightness(3000000);
    assert(power_status.brightness == 80 && commits == 1);
    nvs_failed = false;
    save_brightness(4000000);
    assert(commits == 1);
    save_brightness(8000000);
    assert(commits == 2 && nvs_value == 80);
    unsigned previous_calls = display_calls;
    assert(device_power_set_brightness(0) == ESP_ERR_INVALID_ARG);
    assert(device_power_set_brightness(101) == ESP_ERR_INVALID_ARG);
    assert(display_calls == previous_calls);
    display_failed = true;
    assert(device_power_set_brightness(90) == ESP_FAIL && power_status.brightness == 80);
    display_failed = false;
    assert(device_power_set_brightness(10) == ESP_OK && power_status.brightness == 10);

    reset_service();
    nvs_has_value = true;
    nvs_value = 31;
    assert(device_power_init() == ESP_OK && power_status.brightness == 31 && last_brightness == 31);
    assert(!writes && !commits);
    reset_service();
    nvs_value = 0;
    assert(device_power_init() == ESP_OK && power_status.brightness == 40);
    reset_service();
    nvs_value = 31;
    assert(device_power_set_brightness(45) == ESP_OK);
    assert(device_power_init() == ESP_OK && power_status.brightness == 45);
    reset_service();
    display_failed = true;
    assert(device_power_init() == ESP_OK && !power_status.brightness_available);
    reset_service();
    display_lock_failed = true;
    assert(device_power_init() == ESP_OK && !power_status.brightness_available);
    reset_service();
    task_failed = true;
    assert(device_power_init() == ESP_ERR_NO_MEM);
    assert(device_power_set_brightness(50) == ESP_OK);

    puts("PASS: board battery sampling, charging/unknown/recovery, "
         "brightness limits/failures, saved preference restore, debounce and storage retry.");
    return 0;
}
