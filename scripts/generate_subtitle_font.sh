#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# lv_font_conv 1.5.3; Source Han Sans SC is provided by the pinned LVGL component.
"${LV_FONT_CONV:-lv_font_conv}" --size 20 --bpp 2 --format lvgl \
    --font managed_components/lvgl__lvgl/scripts/built_in_font/SourceHanSansSC-Normal.otf \
    -r '0x20-0x7e,0x2000-0x206f,0x3000-0x30ff,0x4e00-0x9fff,0xff00-0xffef' \
    --no-compress --no-prefilter --no-kerning --lv-include lvgl.h \
    --lv-font-name subtitle_font_20 -o main/subtitle_font.c
