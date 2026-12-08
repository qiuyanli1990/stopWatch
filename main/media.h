#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define MEDIA_DEFAULT_SPEAKER_VOLUME 70U

typedef enum {
    MEDIA_SOURCE_USB_SPEAKER,
    MEDIA_SOURCE_ONBOARD_MIC,
    MEDIA_SOURCE_COUNT,
} media_source_t;

esp_err_t media_init(void);
esp_err_t media_rtsa_session_open(void);
void media_rtsa_session_close(void);
/* count is the number of 16 kHz frames; cloud 3A returns Mic/Playback-Ref. */
size_t media_rtsa_read_audio(int16_t *samples, size_t count);
void media_rtsa_push_audio(const void *data, size_t bytes);
void media_set_enabled(media_source_t source, bool enabled);
void media_set_volume(unsigned volume);
unsigned media_get_volume(void);
uint32_t media_rendered_frames(void);
bool media_is_speaking(void);
/* Drain bounded diagnostic snapshots from the low-priority session task. */
void media_log_audio_stats(bool periodic);

