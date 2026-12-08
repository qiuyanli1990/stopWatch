#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
test_build="$(mktemp -d "${TMPDIR:-/tmp}/stopwatch-stream-test.XXXXXX")"
trap 'rm -rf "$test_build"' EXIT
cd "$project_root"
flags=(-std=c11 -Wall -Wextra -Werror -g
    -fsanitize=address,undefined -fno-omit-frame-pointer)
# cJSON uses sprintf internally, which macOS marks deprecated.
"${CC:-clang}" "${flags[@]}" -Wno-deprecated-declarations \
    -Imanaged_components/espressif__cjson/cJSON \
    -c managed_components/espressif__cjson/cJSON/cJSON.c -o "$test_build/cjson.o"
"${CC:-clang}" "${flags[@]}" \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    '-DMBEDTLS_CONFIG_FILE="stream_mbedtls_config.h"' \
    -Itests/host/stream_stubs -Itests/host/audio_stubs \
    -Itests/host/console_stubs -Itests/host/stubs -Imain \
    -Imanaged_components/espressif__cjson/cJSON \
    -I.tools/esp-idf/components/mbedtls/mbedtls/include \
    tests/host/test_stream_messages.c main/app_state.c \
    "$test_build/cjson.o" \
    .tools/esp-idf/components/mbedtls/mbedtls/library/base64.c \
    .tools/esp-idf/components/mbedtls/mbedtls/library/constant_time.c \
    -o "$test_build/test_stream_messages"
"$test_build/test_stream_messages"
