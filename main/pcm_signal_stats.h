#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t samples;
    uint64_t absolute_sum;
    int64_t signed_sum;
    uint64_t rail_samples;
    uint32_t peak;
    uint32_t max_step;
    int16_t first;
    int16_t last;
} pcm_signal_stats_t;

static inline uint32_t pcm_signal_magnitude(int32_t value)
{
    return (uint32_t)(value < 0 ? -value : value);
}

static inline pcm_signal_stats_t pcm_signal_measure(const int16_t *samples, size_t count)
{
    pcm_signal_stats_t stats = {0};
    if (!samples || !count) {
        return stats;
    }
    stats.samples = count;
    stats.first = samples[0];
    int32_t previous = samples[0];
    for (size_t offset = 0; offset < count;) {
        size_t end = count - offset > 4096 ? offset + 4096 : count;
        /* Bound 32-bit sums so the inner loop needs no 64-bit DSP arithmetic. */
        uint32_t absolute_sum = 0;
        int32_t signed_sum = 0;
        uint32_t rail_samples = 0;
        for (; offset < end; ++offset) {
            int32_t value = samples[offset];
            uint32_t magnitude = pcm_signal_magnitude(value);
            uint32_t step = pcm_signal_magnitude(value - previous);
            absolute_sum += magnitude;
            signed_sum += value;
            if (magnitude > stats.peak) stats.peak = magnitude;
            if (step > stats.max_step) stats.max_step = step;
            rail_samples += value == INT16_MIN || value == INT16_MAX;
            previous = value;
        }
        stats.absolute_sum += absolute_sum;
        stats.signed_sum += signed_sum;
        stats.rail_samples += rail_samples;
    }
    stats.last = (int16_t)previous;
    return stats;
}

static inline void pcm_signal_merge(pcm_signal_stats_t *total,
                                     const pcm_signal_stats_t *frame)
{
    if (!frame->samples) return;
    if (total->samples) {
        uint32_t step = pcm_signal_magnitude((int32_t)frame->first - total->last);
        if (step > total->max_step) total->max_step = step;
    } else {
        total->first = frame->first;
    }
    total->samples += frame->samples;
    total->absolute_sum += frame->absolute_sum;
    total->signed_sum += frame->signed_sum;
    total->rail_samples += frame->rail_samples;
    if (frame->peak > total->peak) total->peak = frame->peak;
    if (frame->max_step > total->max_step) total->max_step = frame->max_step;
    total->last = frame->last;
}
