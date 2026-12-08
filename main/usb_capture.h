#pragma once
#include <stddef.h>
#include <stdint.h>

#include "esp_capture_audio_src_if.h"
#include "esp_codec_dev.h"

typedef enum {
    USB_CAPTURE_SOURCE_SPEAKER,
    USB_CAPTURE_SOURCE_MICROPHONE,
} usb_capture_source_id_t;

void usb_capture_set_microphone(esp_codec_dev_handle_t microphone);
esp_capture_audio_src_if_t *usb_capture_source(usb_capture_source_id_t source);

/* Raw ADC capture uses STOPWATCH_AUDIO_SAMPLE_RATE (mono for cloud 3A).
 * Cloud 3A supplies its playback reference separately from software. */
esp_capture_err_t usb_capture_start_microphone(void);
/* Legacy 48 kHz local-AEC interface; unsupported in the cloud-3A build. */
esp_capture_err_t usb_capture_read_microphone_48k(int16_t *samples, size_t count);
esp_capture_err_t usb_capture_read_raw_microphone(int16_t *samples, size_t frames);
esp_capture_err_t usb_capture_stop_microphone(void);

