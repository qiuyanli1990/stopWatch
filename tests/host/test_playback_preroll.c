#include <assert.h>
#include <stdio.h>

#include "playback_preroll.h"

static void test_pcm_duration(void)
{
    const unsigned frame_ms[] = {10, 20, 60};
    for (size_t mode = 0; mode < sizeof(frame_ms) / sizeof(frame_ms[0]); ++mode) {
        playback_preroll_t state = {0};
        unsigned frames = 0;
        while (!playback_preroll_ready(&state, frames, frames * frame_ms[mode] * 1000LL)) {
            playback_preroll_push(&state, frames * frame_ms[mode] * 1000LL,
                                  frame_ms[mode] * 16);
            ++frames;
            assert(frames <= 16);
        }
        assert(state.samples >= PLAYBACK_PREROLL_TARGET_MS * 16);
        assert(state.samples < (PLAYBACK_PREROLL_TARGET_MS + frame_ms[mode]) * 16);
    }
}

static void test_timeouts_do_not_restart(void)
{
    playback_preroll_t state = {0};
    /* The stream contains the 50, 69 and 102 ms gaps seen in device logs. */
    const int64_t arrivals_ms[] = {0, 20, 40, 60, 80, 100, 120, 140,
                                  190, 210, 279, 299, 401, 421, 441};
    unsigned starts = 0;
    unsigned releases = 0;
    size_t pending = 0;
    size_t output_samples = 0;
    for (size_t i = 0; i < sizeof(arrivals_ms) / sizeof(arrivals_ms[0]); ++i) {
        int64_t now_us = arrivals_ms[i] * 1000;
        if (playback_preroll_starts_burst(&state, now_us)) {
            ++starts;
        }
        playback_preroll_push(&state, now_us, 320);
        if (state.buffering) {
            ++pending;
            if (playback_preroll_ready(&state, pending, now_us)) {
                output_samples += state.samples;
                pending = 0;
                playback_preroll_release(&state);
                ++releases;
            }
        } else {
            output_samples += 320;
        }
        /* Queue polling during a gap cannot change the burst or re-arm it. */
        for (unsigned poll_ms = 20; poll_ms <= 100; poll_ms += 20) {
            assert(playback_preroll_wait_ms(&state, pending, now_us + poll_ms * 1000LL) <= 20);
        }
    }
    assert(starts == 1);
    assert(releases == 1);
    assert(pending == 0);
    assert(output_samples == sizeof(arrivals_ms) / sizeof(arrivals_ms[0]) * 320);
}

static void test_absolute_deadline_and_short_tail(void)
{
    playback_preroll_t state = {0};
    playback_preroll_push(&state, 1000000, 320);
    assert(!playback_preroll_ready(&state, 1, 1199999));
    assert(playback_preroll_wait_ms(&state, 1, 1199999) == 1);
    playback_preroll_push(&state, 1090000, 320);
    playback_preroll_push(&state, 1180000, 320);
    assert(state.first_input_us == 1000000);
    assert(playback_preroll_ready(&state, 3, 1200000));
    assert(playback_preroll_wait_ms(&state, 3, 1200000) == 0);
    assert(state.samples == 960);
    playback_preroll_release(&state);
    assert(!state.buffering);
    assert(!playback_preroll_starts_burst(&state, 1201000));
}

static void test_idle_boundary_and_capacity(void)
{
    playback_preroll_t state = {0};
    playback_preroll_push(&state, 1000000, 320);
    playback_preroll_release(&state);
    assert(!playback_preroll_starts_burst(&state, 1499999));
    assert(playback_preroll_starts_burst(&state, 1500000));
    playback_preroll_push(&state, 1500000, 160);
    assert(state.buffering && state.first_input_us == 1500000 && state.samples == 160);
    /* Small or unexpected frame sizes must never overflow the held packet array. */
    assert(!playback_preroll_ready(&state, PLAYBACK_PREROLL_MAX_PACKETS - 1, 1500000));
    assert(playback_preroll_ready(&state, PLAYBACK_PREROLL_MAX_PACKETS, 1500000));
    playback_preroll_release(&state);
    playback_preroll_push(&state, 1510000, 160);
    assert(!state.buffering);
    state = (playback_preroll_t){0};
    assert(playback_preroll_starts_burst(&state, 1510001));
}

int main(void)
{
    test_pcm_duration();
    test_timeouts_do_not_restart();
    test_absolute_deadline_and_short_tail();
    test_idle_boundary_and_capacity();
    puts("PASS: PCM-duration preroll, jitter gaps, absolute deadline, short tails and burst reset.");
    return 0;
}
