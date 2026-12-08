#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
test_build="$(mktemp -d "${TMPDIR:-/tmp}/stopwatch-audio16-test.XXXXXX")"
trap 'rm -rf "$test_build"' EXIT
cd "$project_root"
# Compile the unchanged production source with only its board header substituted.
cp main/media.c "$test_build/media_under_test.c"
"${CC:-clang}" -std=c11 -Wall -Wextra -Werror -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -DCONFIG_MYBOT_CLOUD_3A=1 -DCONFIG_USB_DEVICE_UAC_AS_PART=1 \
    -DCONFIG_UAC_SAMPLE_RATE=48000 -DCONFIG_UAC_SPEAKER_CHANNEL_NUM=2 \
    -DCONFIG_UAC_MIC_CHANNEL_NUM=1 -DCONFIG_UAC_BYTES_PER_SAMPLE=2 \
    -Itests/host/audio_stubs -Itests/host/console_stubs -Itests/host/stubs \
    -I"$test_build" -Imain \
    -Imanaged_components/espressif__esp_audio_effects/include \
    -Imanaged_components/espressif__esp_codec_dev/include \
    -Imanaged_components/espressif__esp_codec_dev/interface \
    -Imanaged_components/espressif__esp_capture/include \
    -Imanaged_components/espressif__esp_capture/interface \
    -Imanaged_components/espressif__media_lib_sal/include \
    -Imanaged_components/espressif__media_lib_sal/include/port \
    -Imanaged_components/espressif__usb_device_uac/include \
    -Ithird_party/esp-webrtc-solution/components/av_render/include \
    tests/host/test_audio_16k.c main/usb_capture.c main/usb_audio.c main/pcm_ring.c main/duplex_codec.c \
    third_party/esp-webrtc-solution/components/av_render/src/audio_render.c \
    -o "$test_build/test_audio_16k"
"$test_build/test_audio_16k"
