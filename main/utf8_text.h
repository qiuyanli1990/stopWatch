#pragma once

#include <stddef.h>
#include <string.h>

/* Retain the newest text without splitting a UTF-8 code point. */
static inline void utf8_text_update(char *out, size_t capacity,
                                    const char *text, int append)
{
    if (!out || !capacity) return;
    if (!text) text = "";
    size_t length = strlen(text);
    if (length >= capacity) {
        size_t start = length - capacity + 1;
        while (((unsigned char)text[start] & 0xc0) == 0x80) ++start;
        memcpy(out, text + start, length - start + 1);
        return;
    }
    size_t kept = 0;
    if (append) {
        size_t old = strlen(out);
        size_t start = old + length >= capacity ? old + length - capacity + 1 : 0;
        while (((unsigned char)out[start] & 0xc0) == 0x80) ++start;
        kept = old - start;
        memmove(out, out + start, kept);
    }
    memcpy(out + kept, text, length + 1);
}
