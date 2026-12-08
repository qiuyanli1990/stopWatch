#pragma once

#include "esp_codec_dev.h"

/* Capture and playback share one physical codec in the cloud-3A build. */
int duplex_codec_init(esp_codec_dev_handle_t codec);
int duplex_codec_acquire(esp_codec_dev_handle_t codec);
int duplex_codec_release(esp_codec_dev_handle_t codec);
