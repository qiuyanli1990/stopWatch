#include "duplex_codec.h"
#include "audio_format.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static esp_codec_dev_handle_t device;
static SemaphoreHandle_t lock;
static unsigned users;

int duplex_codec_init(esp_codec_dev_handle_t codec)
{
    if (!codec) return ESP_CODEC_DEV_INVALID_ARG;
    if (device) return device == codec ? ESP_CODEC_DEV_OK : ESP_CODEC_DEV_WRONG_STATE;
    lock = xSemaphoreCreateMutex();
    if (!lock) return ESP_CODEC_DEV_NO_MEM;
    device = codec;
    return ESP_CODEC_DEV_OK;
}

int duplex_codec_acquire(esp_codec_dev_handle_t codec)
{
    if (!device || codec != device) return ESP_CODEC_DEV_WRONG_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    int result = ESP_CODEC_DEV_OK;
    if (!users) {
        esp_codec_dev_sample_info_t format = {
            .sample_rate = STOPWATCH_AUDIO_SAMPLE_RATE,
            .bits_per_sample = 16,
            .channel = STOPWATCH_CAPTURE_CHANNELS,
        };
        result = esp_codec_dev_open(device, &format);
        if (result != ESP_CODEC_DEV_OK) esp_codec_dev_close(device);
    }
    if (result == ESP_CODEC_DEV_OK) ++users;
    xSemaphoreGive(lock);
    return result;
}

int duplex_codec_release(esp_codec_dev_handle_t codec)
{
    if (!device || codec != device) return ESP_CODEC_DEV_WRONG_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    int result = ESP_CODEC_DEV_WRONG_STATE;
    if (users) {
        /* A renderer closing must not suspend a still-running ADC, or vice versa. */
        result = users == 1 ? esp_codec_dev_close(device) : ESP_CODEC_DEV_OK;
        if (result == ESP_CODEC_DEV_OK) --users;
    }
    xSemaphoreGive(lock);
    return result;
}
