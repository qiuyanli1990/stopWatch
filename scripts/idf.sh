#!/usr/bin/env bash
set -euo pipefail

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# Resolve the local component lock entry in any checkout location.
export STOPWATCH_PROJECT_ROOT="$project_root"
if [[ ! -d "$project_root/.tools/esp-idf" || ! -d "$project_root/.tools/espressif" ]]; then
    echo "Run python3 scripts/bootstrap.py --install-idf first." >&2
    exit 1
fi
export IDF_PATH="$(cd "$project_root/.tools/esp-idf" && pwd -P)"
export IDF_TOOLS_PATH="$(cd "$project_root/.tools/espressif" && pwd -P)"
export ESP_IDF_VERSION="5.5.4"
export IDF_SKIP_CHECK_SUBMODULES=1
export IDF_COMPONENT_CACHE_PATH="$project_root/.tools/component-cache"
# Conditional display dependencies trigger a fresh solve on a clean checkout.
export IDF_COMPONENT_CONSTRAINT_FILES="$project_root/scripts/component-constraints.txt"

python_bins=("$IDF_TOOLS_PATH"/python_env/idf5.5_py*_env/bin/python)
compiler_bin="$IDF_TOOLS_PATH/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin"

if [[ ! -x "${python_bins[0]}" || ! -d "$compiler_bin" ]]; then
    echo "Run python3 scripts/bootstrap.py --install-idf first." >&2
    exit 1
fi

actual_idf="$(git -C "$IDF_PATH" rev-parse HEAD)"
if [[ "$actual_idf" != "735507283d5b2f9fb363a1901172dbd9e847945d" ]]; then
    echo "ESP-IDF checkout does not match the stopWatch pinned commit: $actual_idf" >&2
    exit 1
fi

export IDF_PYTHON_ENV_PATH="$(dirname "$(dirname "${python_bins[0]}")")"
export PATH="$IDF_PYTHON_ENV_PATH/bin:$compiler_bin:$PATH"

cd "$project_root"
"${python_bins[0]}" "$project_root/scripts/apply_local_config.py"
exec "${python_bins[0]}" "$IDF_PATH/tools/idf.py" "$@"
