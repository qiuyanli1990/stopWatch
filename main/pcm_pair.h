#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline bool pcm_pair_interleave(int16_t *output, const int16_t *mic,
                                       const int16_t *reference, size_t frames)
{
    bool reference_nonzero = false;
    for (size_t i = 0; i < frames; ++i) {
        output[2 * i] = mic[i];
        output[2 * i + 1] = reference[i];
        reference_nonzero |= reference[i] != 0;
    }
    return reference_nonzero;
}
