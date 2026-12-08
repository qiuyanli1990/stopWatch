#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "pcm_signal_stats.h"

static void test_silence_and_empty(void)
{
    int16_t silence[960] = {0};
    pcm_signal_stats_t stats = pcm_signal_measure(silence, 960);
    assert(stats.samples == 960 && stats.peak == 0);
    assert(stats.absolute_sum == 0 && stats.signed_sum == 0);
    assert(stats.rail_samples == 0 && stats.max_step == 0);
    pcm_signal_stats_t empty = pcm_signal_measure(NULL, 10);
    assert(empty.samples == 0);
    pcm_signal_merge(&stats, &empty);
    assert(stats.samples == 960);
    assert(pcm_signal_measure(silence, 0).samples == 0);
}

static void test_extremes_and_boundaries(void)
{
    const int16_t samples[] = {INT16_MIN, INT16_MAX, -1, 0, 1, 100, -200};
    int16_t original[7];
    memcpy(original, samples, sizeof(samples));
    pcm_signal_stats_t whole = pcm_signal_measure(samples, 7);
    assert(whole.peak == 32768 && whole.rail_samples == 2);
    assert(whole.max_step == 65535);
    assert(whole.absolute_sum == 65837 && whole.signed_sum == -101);
    for (size_t split = 1; split < 7; ++split) {
        pcm_signal_stats_t first = pcm_signal_measure(samples, split);
        pcm_signal_stats_t second = pcm_signal_measure(samples + split, 7 - split);
        pcm_signal_merge(&first, &second);
        assert(first.samples == whole.samples);
        assert(first.absolute_sum == whole.absolute_sum);
        assert(first.signed_sum == whole.signed_sum);
        assert(first.peak == whole.peak && first.max_step == whole.max_step);
        assert(first.rail_samples == whole.rail_samples);
        assert(first.first == whole.first && first.last == whole.last);
    }
    assert(memcmp(original, samples, sizeof(samples)) == 0);
}

static void test_long_full_scale_signal(void)
{
    static int16_t samples[100000];
    for (size_t i = 0; i < 100000; ++i) samples[i] = INT16_MIN;
    pcm_signal_stats_t stats = pcm_signal_measure(samples, 100000);
    assert(stats.absolute_sum == UINT64_C(3276800000));
    assert(stats.signed_sum == -INT64_C(3276800000));
    assert(stats.rail_samples == 100000 && stats.max_step == 0);
    pcm_signal_stats_t total = {0};
    for (unsigned i = 0; i < 100; ++i) pcm_signal_merge(&total, &stats);
    assert(total.samples == 10000000);
    assert(total.absolute_sum == UINT64_C(327680000000));
    assert(total.signed_sum == -INT64_C(327680000000));
    assert(total.rail_samples == 10000000 && total.max_step == 0);
}

int main(void)
{
    test_silence_and_empty();
    test_extremes_and_boundaries();
    test_long_full_scale_signal();
    puts("PASS: PCM signal levels, full-scale rails, frame boundaries and long-window arithmetic.");
    return 0;
}
