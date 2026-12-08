#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
test_build="$(mktemp -d "${TMPDIR:-/tmp}/stopwatch-audio-perf-test.XXXXXX")"
trap 'rm -rf "$test_build"' EXIT
cd "$project_root"
"${CC:-clang}" -std=c11 -Wall -Wextra -Werror -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Itests/host/console_stubs -Itests/host/stubs -Imain \
    tests/host/test_audio_performance.c -o "$test_build/test_audio_performance"
"$test_build/test_audio_performance"
