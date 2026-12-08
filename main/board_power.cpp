/* Board sequences derived from M5Stack M5StopWatch-UserDemo (MIT).
 * Copyright (c) 2026 M5Stack Technology CO LTD. See THIRD_PARTY.md. */
#include "board_port.h"
#include <M5PM1.h>
#include <M5IOE1.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static M5PM1 pmic;
static M5IOE1 ioe;
static bool ready;

static esp_err_t output(uint8_t pin, bool level)
{
    m5ioe1_err_t result;
    ioe.pinModeWithRes(pin, OUTPUT, &result);
    if (result != M5IOE1_OK) return ESP_FAIL;
    ioe.digitalWriteWithRes(pin, level, &result);
    return result == M5IOE1_OK ? ESP_OK : ESP_FAIL;
}

extern "C" esp_err_t stopwatch_power_init(i2c_master_bus_handle_t bus)
{
    if (ready) return ESP_OK;
    if (pmic.begin(bus) != M5PM1_OK) return ESP_FAIL;
    /* Wake the controller before changing the sleep configuration. */
    pmic.setI2cSleepTime(0);
    if (pmic.setI2cSleepTime(0) != M5PM1_OK ||
        pmic.wdtSet(0) != M5PM1_OK ||
        pmic.ldoSetPowerHold(true) != M5PM1_OK ||
        pmic.setBoostEnable(true) != M5PM1_OK ||
        pmic.setSingleResetDisable(true) != M5PM1_OK ||
        pmic.setLedEnLevel(false) != M5PM1_OK ||
        pmic.gpioSetFunc(M5PM1_GPIO_NUM_2, M5PM1_GPIO_FUNC_GPIO) != M5PM1_OK ||
        pmic.gpioSetMode(M5PM1_GPIO_NUM_2, M5PM1_GPIO_MODE_INPUT) != M5PM1_OK ||
        pmic.gpioSetPull(M5PM1_GPIO_NUM_2, M5PM1_GPIO_PULL_NONE) != M5PM1_OK) return ESP_FAIL;
    /* Leave charge-current programming at the board's existing setting. */
    if (ioe.begin(bus, 0x4F, M5IOE1_I2C_FREQ_100K) != M5IOE1_OK &&
        ioe.begin(bus, 0x6F, M5IOE1_I2C_FREQ_100K) != M5IOE1_OK) return ESP_FAIL;
    ioe.setI2cSleepTime(0);
    if (ioe.setI2cSleepTime(0) != M5IOE1_OK) return ESP_FAIL;
    if (output(M5IOE1_PIN_8, true) != ESP_OK ||  // Display rail
        output(M5IOE1_PIN_4, true) != ESP_OK ||  // Touch reset
        output(M5IOE1_PIN_5, true) != ESP_OK ||  // Panel reset
        output(M5IOE1_PIN_10, true) != ESP_OK || // Amplifier
        output(M5IOE1_PIN_1, false) != ESP_OK || // UART mux
        output(M5IOE1_PIN_3, true) != ESP_OK ||  // Codec power
        output(M5IOE1_PIN_9, false) != ESP_OK) return ESP_FAIL;
    vTaskDelay(pdMS_TO_TICKS(100));
    bool rail_on = false;
    for (unsigned retry = 0; retry < 5; ++retry) {
        vTaskDelay(pdMS_TO_TICKS(80));
        if (ioe.digitalRead(M5IOE1_PIN_8) == 1) { rail_on = true; break; }
        if (output(M5IOE1_PIN_8, true) != ESP_OK) return ESP_FAIL;
    }
    if (!rail_on) return ESP_ERR_TIMEOUT;
    ready = true;
    ESP_LOGI("STOPWATCH", "M5PM1 and M5IOE1 initialized: boost=on, PA=IOE10, I2C=100kHz");
    return ESP_OK;
}

extern "C" esp_err_t stopwatch_panel_reset(void)
{
    if (!ready) return ESP_ERR_INVALID_STATE;
    if (output(M5IOE1_PIN_4, false) != ESP_OK ||
        output(M5IOE1_PIN_5, false) != ESP_OK) return ESP_FAIL;
    vTaskDelay(pdMS_TO_TICKS(10));
    if (output(M5IOE1_PIN_4, true) != ESP_OK ||
        output(M5IOE1_PIN_5, true) != ESP_OK) return ESP_FAIL;
    vTaskDelay(pdMS_TO_TICKS(150));
    return ESP_OK;
}

extern "C" esp_err_t stopwatch_speaker_enable(bool enable)
{
    if (!ready) return ESP_ERR_INVALID_STATE;
    if (output(M5IOE1_PIN_10, enable) != ESP_OK) return ESP_FAIL;
    vTaskDelay(pdMS_TO_TICKS(10));
    return ESP_OK;
}

extern "C" esp_err_t stopwatch_battery_read(unsigned *percent, bool *charging)
{
    if (!ready || !percent || !charging) return ESP_ERR_INVALID_STATE;
    uint16_t vbat = 0, vin = 0;
    uint8_t charge_state = 1;
    if (pmic.readVbat(&vbat) != M5PM1_OK || pmic.readVin(&vin) != M5PM1_OK ||
        pmic.gpioGetInput(M5PM1_GPIO_NUM_2, &charge_state) != M5PM1_OK ||
        vbat < 2000 || vbat > 4500) return ESP_FAIL;
    /* Same voltage estimate as the factory firmware; this is not a fuel gauge. */
    *percent = vbat <= 3300 ? 0 : vbat >= 4200 ? 100 : (vbat - 3300U) * 100U / 900U;
    *charging = vin > 4000 && charge_state == 0;
    return ESP_OK;
}
