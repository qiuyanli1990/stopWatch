#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
test_build="$(mktemp -d "${TMPDIR:-/tmp}/stopwatch-playback-test.XXXXXX")"
trap 'rm -rf "$test_build"' EXIT
cd "$project_root"
"${CC:-clang}" -std=c11 -Wall -Wextra -Werror -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Imain tests/host/test_playback_preroll.c -o "$test_build/test_playback"
"$test_build/test_playback"
"${CC:-clang}" -std=c11 -Wall -Wextra -Werror -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Imain tests/host/test_pcm_signal_stats.c -o "$test_build/test_pcm_signal"
"$test_build/test_pcm_signal"
