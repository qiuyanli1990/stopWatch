#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PLAYBACK_PREROLL_SAMPLE_RATE 16000U
#define PLAYBACK_PREROLL_TARGET_MS 160U
#define PLAYBACK_PREROLL_LIMIT_MS 200U
#define PLAYBACK_PREROLL_IDLE_MS 500U
#define PLAYBACK_PREROLL_MAX_PACKETS 32U

typedef struct {
    bool seen_input;
    bool buffering;
    int64_t first_input_us;
    int64_t last_input_us;
    size_t samples;
} playback_preroll_t;

static inline bool playback_preroll_starts_burst(const playback_preroll_t *state,
                                                int64_t received_us)
{
    return !state->seen_input ||
           received_us - state->last_input_us >= PLAYBACK_PREROLL_IDLE_MS * 1000LL;
}

/* Arrival timestamps, rather than queue receive timeouts, delimit input bursts. */
static inline void playback_preroll_push(playback_preroll_t *state,
                                        int64_t received_us, size_t samples)
{
    if (playback_preroll_starts_burst(state, received_us)) {
        state->buffering = true;
        state->first_input_us = received_us;
        state->samples = 0;
    }
    state->seen_input = true;
    state->last_input_us = received_us;
    if (state->buffering) {
        state->samples += samples;
    }
}

static inline bool playback_preroll_ready(const playback_preroll_t *state,
                                         size_t packets, int64_t now_us)
{
    return state->buffering && packets > 0 &&
           (state->samples >= PLAYBACK_PREROLL_SAMPLE_RATE * PLAYBACK_PREROLL_TARGET_MS / 1000U ||
            packets >= PLAYBACK_PREROLL_MAX_PACKETS ||
            now_us - state->first_input_us >= PLAYBACK_PREROLL_LIMIT_MS * 1000LL);
}

static inline unsigned playback_preroll_wait_ms(const playback_preroll_t *state,
                                               size_t packets, int64_t now_us)
{
    if (!state->buffering || packets == 0) {
        return 20;
    }
    int64_t remaining_us = state->first_input_us +
                           PLAYBACK_PREROLL_LIMIT_MS * 1000LL - now_us;
    if (remaining_us <= 0) {
        return 0;
    }
    unsigned remaining_ms = (unsigned)((remaining_us + 999) / 1000);
    return remaining_ms < 20 ? remaining_ms : 20;
}

static inline void playback_preroll_release(playback_preroll_t *state)
{
    state->buffering = false;
    state->samples = 0;
}
