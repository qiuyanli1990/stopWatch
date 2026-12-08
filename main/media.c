#include "media.h"
#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "av_render.h"
#include "av_render_default.h"
#include "aec_processor.h"
#include "audio_render.h"
#include "audio_format.h"
#include "duplex_codec.h"
#include "board_port.h"
#include "esp_audio_dec_default.h"
#include "esp_audio_enc_default.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_ae_rate_cvt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "session.h"
#include "network.h"
#include "pcm_pair.h"
#include "pcm_signal_stats.h"
#include "playback_preroll.h"
#include "media_lib_adapter.h"
#include "media_lib_os.h"
#include "usb_audio.h"
#include "usb_capture.h"

#if CONFIG_MYBOT_CLOUD_3A
#define RTSA_UPLINK_CHANNELS 2U
#else
#define RTSA_UPLINK_CHANNELS 1U
#endif
#define RTSA_MAX_FRAME_SAMPLES 960U
#define RTSA_CAPTURE_INPUT_SAMPLES (RTSA_MAX_FRAME_SAMPLES * 3U)
#define RTSA_REFERENCE_BUFFER_SAMPLES 16000U

static esp_codec_dev_handle_t speaker;
static esp_codec_dev_handle_t microphone;
static av_render_handle_t players[MEDIA_SOURCE_COUNT];
static audio_render_handle_t gated_renderers[MEDIA_SOURCE_COUNT];
static atomic_bool enabled[MEDIA_SOURCE_COUNT];
static atomic_uint volume = MEDIA_DEFAULT_SPEAKER_VOLUME;
static atomic_uint rendered_frames[MEDIA_SOURCE_COUNT];
static portMUX_TYPE output_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t last_output_us[MEDIA_SOURCE_COUNT];
#if !CONFIG_MYBOT_CLOUD_3A
static esp_ae_rate_cvt_handle_t rtsa_capture_resampler;
static esp_ae_rate_cvt_handle_t rtsa_playback_resampler;
#endif
static SemaphoreHandle_t rtsa_audio_lock;
static QueueHandle_t rtsa_playback_free_queue;
static QueueHandle_t rtsa_playback_ready_queue;
static SemaphoreHandle_t rtsa_playback_task_done;
static TaskHandle_t rtsa_playback_task_handle;
#if CONFIG_MYBOT_CLOUD_3A
static EXT_RAM_BSS_ATTR int16_t rtsa_capture_16k[RTSA_MAX_FRAME_SAMPLES * STOPWATCH_CAPTURE_CHANNELS];
static EXT_RAM_BSS_ATTR int16_t rtsa_capture_mic_16k[RTSA_MAX_FRAME_SAMPLES];
static EXT_RAM_BSS_ATTR int16_t rtsa_capture_ref_16k[RTSA_MAX_FRAME_SAMPLES];
#else
static EXT_RAM_BSS_ATTR int16_t rtsa_capture_48k[RTSA_CAPTURE_INPUT_SAMPLES];
static EXT_RAM_BSS_ATTR int16_t rtsa_playback_48k[3072];
#endif
static uint64_t rtsa_playback_samples;
static atomic_bool rtsa_media_active;
static atomic_bool rtsa_playback_task_running;
static atomic_uint rtsa_playback_dropped_frames;

#if CONFIG_MYBOT_CLOUD_3A
/* The downlink PCM is the same signal sent to the speaker and is the most
 * reliable Cloud 3A reference on this board. */
static EXT_RAM_BSS_ATTR int16_t rtsa_reference_ring[RTSA_REFERENCE_BUFFER_SAMPLES];
static portMUX_TYPE rtsa_reference_lock = portMUX_INITIALIZER_UNLOCKED;
static size_t rtsa_reference_read_pos;
static size_t rtsa_reference_write_pos;
static size_t rtsa_reference_available;
static atomic_uint rtsa_reference_underflows;
static atomic_uint rtsa_reference_nonzero_frames;
static atomic_uint rtsa_reference_capture_frames;
#endif

#define RTSA_PLAYBACK_QUEUE_DEPTH 32
#define RTSA_PLAYBACK_MAX_BYTES 2048

typedef struct {
    int64_t received_us;
    uint16_t bytes;
    uint8_t data[RTSA_PLAYBACK_MAX_BYTES];
} rtsa_playback_packet_t;

static EXT_RAM_BSS_ATTR rtsa_playback_packet_t
    rtsa_playback_packets[RTSA_PLAYBACK_QUEUE_DEPTH];

typedef struct {
    unsigned writes;
    unsigned errors;
    uint32_t max_gap_us;
    uint32_t max_write_us;
    int64_t last_write_us;
} rtsa_output_stats_t;

static rtsa_output_stats_t rtsa_output_stats;

typedef struct {
    bool pending;
    unsigned burst;
    unsigned buffered_ms;
    unsigned wait_ms;
    unsigned packets;
} rtsa_preroll_stats_t;

typedef struct {
    bool pending;
    unsigned burst;
    unsigned input_frames;
    unsigned max_rx_gap_ms;
    unsigned max_queue_age_ms;
    unsigned ready;
    int render_q;
    unsigned dropped;
    rtsa_output_stats_t output;
} rtsa_window_stats_t;

/* Audio workers publish snapshots; only the session task formats them. */
static rtsa_preroll_stats_t pending_preroll_stats;
static rtsa_window_stats_t pending_window_stats;

typedef struct {
    pcm_signal_stats_t input;
    pcm_signal_stats_t speaker;
    unsigned resample_errors;
} rtsa_signal_stats_t;

static rtsa_signal_stats_t rtsa_signal_stats;

typedef struct {
    bool pending;
    unsigned volume;
    int dac_register;
    int read_result;
} speaker_gain_stats_t;

static speaker_gain_stats_t pending_gain_stats;

typedef struct {
    audio_render_handle_t inner;
    media_source_t source;
    unsigned applied_volume;
#if CONFIG_MYBOT_CLOUD_3A
    av_render_audio_frame_info_t info;
    bool opened;
#endif
} gated_render_t;

#if CONFIG_MYBOT_CLOUD_3A
static void reset_rtsa_reference(void)
{
    portENTER_CRITICAL(&rtsa_reference_lock);
    rtsa_reference_read_pos = 0;
    rtsa_reference_write_pos = 0;
    rtsa_reference_available = 0;
    portEXIT_CRITICAL(&rtsa_reference_lock);
    atomic_store(&rtsa_reference_underflows, 0);
    atomic_store(&rtsa_reference_nonzero_frames, 0);
    atomic_store(&rtsa_reference_capture_frames, 0);
}

static void write_rtsa_reference(const int16_t *samples, size_t count)
{
    if (!samples || count == 0) {
        return;
    }
    if (count > RTSA_REFERENCE_BUFFER_SAMPLES) {
        samples += count - RTSA_REFERENCE_BUFFER_SAMPLES;
        count = RTSA_REFERENCE_BUFFER_SAMPLES;
    }
    portENTER_CRITICAL(&rtsa_reference_lock);
    size_t free_samples = RTSA_REFERENCE_BUFFER_SAMPLES - rtsa_reference_available;
    if (count > free_samples) {
        size_t discard = count - free_samples;
        rtsa_reference_read_pos =
            (rtsa_reference_read_pos + discard) % RTSA_REFERENCE_BUFFER_SAMPLES;
        rtsa_reference_available -= discard;
    }
    for (size_t i = 0; i < count; ++i) {
        rtsa_reference_ring[rtsa_reference_write_pos] = samples[i];
        rtsa_reference_write_pos =
            (rtsa_reference_write_pos + 1) % RTSA_REFERENCE_BUFFER_SAMPLES;
    }
    rtsa_reference_available += count;
    portEXIT_CRITICAL(&rtsa_reference_lock);
}

static size_t read_rtsa_reference(int16_t *samples, size_t count)
{
    if (!samples || count == 0) {
        return 0;
    }
    size_t copied = 0;
    portENTER_CRITICAL(&rtsa_reference_lock);
    copied = rtsa_reference_available < count ? rtsa_reference_available : count;
    for (size_t i = 0; i < copied; ++i) {
        samples[i] = rtsa_reference_ring[rtsa_reference_read_pos];
        rtsa_reference_read_pos =
            (rtsa_reference_read_pos + 1) % RTSA_REFERENCE_BUFFER_SAMPLES;
    }
    rtsa_reference_available -= copied;
    portEXIT_CRITICAL(&rtsa_reference_lock);
    if (copied < count) {
        memset(samples + copied, 0, (count - copied) * sizeof(int16_t));
        atomic_fetch_add(&rtsa_reference_underflows, 1);
    }
    return copied;
}

static size_t available_rtsa_reference(void)
{
    size_t available;
    portENTER_CRITICAL(&rtsa_reference_lock);
    available = rtsa_reference_available;
    portEXIT_CRITICAL(&rtsa_reference_lock);
    return available;
}
#endif

/* Audio processing and RTC transport need larger stacks than generic defaults. */
static void media_thread_schedule(const char *name, media_lib_thread_cfg_t *config)
{
    if (strcmp(name, "aenc_0") == 0) {
        config->stack_size = 40 * 1024;
        config->priority = 10;
        config->core_id = 1;
    } else if (strcmp(name, "AUD_SRC") == 0 || strcmp(name, "Adec") == 0) {
        config->stack_size = 40 * 1024;
        config->priority = 15;
    } else if (strcmp(name, "pc_task") == 0) {
        config->stack_size = 25 * 1024;
        config->priority = 18;
        config->core_id = 1;
    } else if (strcmp(name, "ARender") == 0) {
        /* Keep the I2S render worker ahead of control and network tasks so a
         * newly opened playback stream does not underrun while it starts. */
        config->stack_size = 8 * 1024;
        config->priority = 20;
    }
}

static audio_render_handle_t gate_init(void *config, int size)
{
    if (size != sizeof(gated_render_t)) {
        return NULL;
    }
    gated_render_t *gate = calloc(1, sizeof(*gate));
    if (gate) {
        *gate = *(gated_render_t *)config;
    }
    return gate;
}

static void snapshot_speaker_gain(unsigned applied_volume)
{
    speaker_gain_stats_t stats = {.pending = true, .volume = applied_volume};
    stats.read_result = esp_codec_dev_read_reg(speaker, 0x32, &stats.dac_register);
    portENTER_CRITICAL(&output_lock);
    pending_gain_stats = stats;
    portEXIT_CRITICAL(&output_lock);
}

static int gate_open(audio_render_handle_t handle, av_render_audio_frame_info_t *info)
{
    gated_render_t *gate = handle;
#if CONFIG_MYBOT_CLOUD_3A
    if (!info || info->channel != 1 || info->bits_per_sample != 16 ||
        info->sample_rate != STOPWATCH_AUDIO_SAMPLE_RATE) {
        return -1;
    }
    if (gate->opened) return 0;
    int result = duplex_codec_acquire(speaker);
#else
    int result = audio_render_open(gate->inner, info);
#endif
    if (!result) {
        gate->applied_volume = atomic_load(&volume);
        result = esp_codec_dev_set_out_vol(speaker, gate->applied_volume);
        if (result != ESP_CODEC_DEV_OK) {
#if CONFIG_MYBOT_CLOUD_3A
            duplex_codec_release(speaker);
#else
            audio_render_close(gate->inner);
#endif
        } else {
#if CONFIG_MYBOT_CLOUD_3A
            gate->info = *info;
            gate->opened = true;
#endif
            snapshot_speaker_gain(gate->applied_volume);
        }
    }
    return result;
}

static int gate_write(audio_render_handle_t handle, av_render_audio_frame_t *frame)
{
    gated_render_t *gate = handle;
    if (!atomic_load(&enabled[gate->source]) || !session_requested() || !network_is_connected()) {
        return 0;
    }
    unsigned requested_volume = atomic_load(&volume);
    if (requested_volume != gate->applied_volume) {
        if (esp_codec_dev_set_out_vol(speaker, requested_volume) != ESP_CODEC_DEV_OK) {
            return -1;
        }
        gate->applied_volume = requested_volume;
        snapshot_speaker_gain(requested_volume);
    }
    /* Cloud 3A's reference is captured from the RTSA downlink PCM ring; the
     * ES8311 right input slot is not used on this board path. The reference
     * is appended after the speaker write so it follows actual playout. */
    int64_t write_start_us = esp_timer_get_time();
#if CONFIG_MYBOT_CLOUD_3A
    int result = gate->opened ? esp_codec_dev_write(speaker, frame->data, frame->size) : -1;
#else
    int result = audio_render_write(gate->inner, frame);
#endif
    int64_t write_end_us = esp_timer_get_time();
    if (gate->source == MEDIA_SOURCE_ONBOARD_MIC && frame->size > 0) {
        portENTER_CRITICAL(&output_lock);
        if (rtsa_output_stats.last_write_us) {
            int64_t gap_us = write_start_us - rtsa_output_stats.last_write_us;
            if (gap_us < PLAYBACK_PREROLL_IDLE_MS * 1000LL &&
                gap_us > rtsa_output_stats.max_gap_us) {
                rtsa_output_stats.max_gap_us = (uint32_t)gap_us;
            }
        }
        uint32_t cost_us = (uint32_t)(write_end_us - write_start_us);
        if (cost_us > rtsa_output_stats.max_write_us) {
            rtsa_output_stats.max_write_us = cost_us;
        }
        rtsa_output_stats.last_write_us = write_start_us;
        rtsa_output_stats.writes++;
        rtsa_output_stats.errors += result != 0;
        portEXIT_CRITICAL(&output_lock);
    }
    if (!result && frame->size > 0) {
#if CONFIG_MYBOT_CLOUD_3A
        if (gate->source == MEDIA_SOURCE_ONBOARD_MIC) {
            write_rtsa_reference((const int16_t *)frame->data, frame->size / sizeof(int16_t));
        }
#endif
        pcm_signal_stats_t signal = pcm_signal_measure((const int16_t *)frame->data,
                                                       frame->size / sizeof(int16_t));
        portENTER_CRITICAL(&output_lock);
        pcm_signal_merge(&rtsa_signal_stats.speaker, &signal);
        last_output_us[gate->source] = esp_timer_get_time();
        portEXIT_CRITICAL(&output_lock);
        atomic_fetch_add(&rendered_frames[gate->source], 1);
    }
    return result;
}

static int gate_latency(audio_render_handle_t handle, uint32_t *latency)
{
#if CONFIG_MYBOT_CLOUD_3A
    (void)handle;
    if (!latency) return -1;
    *latency = 0;
    return 0;
#else
    return audio_render_get_latency(((gated_render_t *)handle)->inner, latency);
#endif
}

static int gate_info(audio_render_handle_t handle, av_render_audio_frame_info_t *info)
{
#if CONFIG_MYBOT_CLOUD_3A
    gated_render_t *gate = handle;
    if (!gate->opened || !info) return -1;
    *info = gate->info;
    return 0;
#else
    return audio_render_get_frame_info(((gated_render_t *)handle)->inner, info);
#endif
}

static int gate_speed(audio_render_handle_t handle, float speed)
{
#if CONFIG_MYBOT_CLOUD_3A
    (void)handle;
    return speed == 1.0f ? 0 : -1;
#else
    return audio_render_set_speed(((gated_render_t *)handle)->inner, speed);
#endif
}

static int gate_close(audio_render_handle_t handle)
{
#if CONFIG_MYBOT_CLOUD_3A
    gated_render_t *gate = handle;
    if (!gate->opened) return 0;
    int result = duplex_codec_release(speaker);
    if (result == ESP_CODEC_DEV_OK) gate->opened = false;
    return result;
#else
    return audio_render_close(((gated_render_t *)handle)->inner);
#endif
}

static void gate_free(audio_render_handle_t handle)
{
    gated_render_t *gate = handle;
#if CONFIG_MYBOT_CLOUD_3A
    gate_close(handle);
#else
    audio_render_free_handle(gate->inner);
#endif
    free(gate);
}

static void render_rtsa_playback_packet(const rtsa_playback_packet_t *packet)
{
    if (!packet || packet->bytes == 0 ||
        !players[MEDIA_SOURCE_ONBOARD_MIC]) {
        return;
    }
    pcm_signal_stats_t input = pcm_signal_measure((const int16_t *)packet->data,
                                                 packet->bytes / sizeof(int16_t));
    portENTER_CRITICAL(&output_lock);
    pcm_signal_merge(&rtsa_signal_stats.input, &input);
    portEXIT_CRITICAL(&output_lock);
#if CONFIG_MYBOT_CLOUD_3A
    uint32_t output_count = packet->bytes / sizeof(int16_t);
    const int16_t *output = (const int16_t *)packet->data;
#else
    if (!rtsa_playback_resampler) return;
    uint32_t output_count = sizeof(rtsa_playback_48k) / sizeof(rtsa_playback_48k[0]);
    int conversion = esp_ae_rate_cvt_process(rtsa_playback_resampler,
            (esp_ae_sample_t)packet->data, packet->bytes / sizeof(int16_t),
            (esp_ae_sample_t)rtsa_playback_48k, &output_count);
    bool valid = conversion == ESP_AE_ERR_OK &&
                 output_count <= sizeof(rtsa_playback_48k) / sizeof(rtsa_playback_48k[0]);
    portENTER_CRITICAL(&output_lock);
    rtsa_signal_stats.resample_errors += !valid;
    portEXIT_CRITICAL(&output_lock);
    if (!valid || output_count == 0) {
        return;
    }
    const int16_t *output = rtsa_playback_48k;
#endif
    av_render_audio_data_t frame = {
        .pts = (uint32_t)(rtsa_playback_samples * 1000 / STOPWATCH_AUDIO_SAMPLE_RATE),
        .data = (uint8_t *)output,
        .size = output_count * sizeof(int16_t),
    };
    int result = av_render_add_audio_data(players[MEDIA_SOURCE_ONBOARD_MIC], &frame);
    if (result == 0) {
        rtsa_playback_samples += output_count;
    } else {
        ESP_LOGW("MEDIA", "RTSA playback queue rejected frame: ret=%d bytes=%u",
                 result, (unsigned)frame.size);
    }
}

static void flush_rtsa_preroll(playback_preroll_t *state,
                               rtsa_playback_packet_t **packets, size_t *count,
                               unsigned burst)
{
    if (*count == 0) {
        return;
    }
    if (atomic_load(&rtsa_media_active)) {
        rtsa_preroll_stats_t stats = {
            .pending = true,
            .burst = burst,
            .buffered_ms = (unsigned)(state->samples * 1000 / PLAYBACK_PREROLL_SAMPLE_RATE),
            .wait_ms = (unsigned)((esp_timer_get_time() - state->first_input_us) / 1000),
            .packets = (unsigned)*count,
        };
        portENTER_CRITICAL(&output_lock);
        pending_preroll_stats = stats;
        portEXIT_CRITICAL(&output_lock);
    }
    for (size_t i = 0; i < *count; ++i) {
        if (atomic_load(&rtsa_media_active)) {
            render_rtsa_playback_packet(packets[i]);
        }
        xQueueSend(rtsa_playback_free_queue, &packets[i], portMAX_DELAY);
    }
    *count = 0;
    playback_preroll_release(state);
}

static void snapshot_rtsa_playback_window(unsigned burst, unsigned frames,
                                         unsigned max_rx_gap_ms, unsigned max_queue_age_ms)
{
    av_render_fifo_stat_t fifo = {0};
    av_render_get_audio_fifo_level(players[MEDIA_SOURCE_ONBOARD_MIC], &fifo);
    unsigned ready = (unsigned)uxQueueMessagesWaiting(rtsa_playback_ready_queue);
    portENTER_CRITICAL(&output_lock);
    if (!pending_window_stats.pending || pending_window_stats.burst != burst) {
        pending_window_stats = (rtsa_window_stats_t){.pending = true, .burst = burst};
    }
    pending_window_stats.input_frames = frames;
    if (max_rx_gap_ms > pending_window_stats.max_rx_gap_ms) {
        pending_window_stats.max_rx_gap_ms = max_rx_gap_ms;
    }
    if (max_queue_age_ms > pending_window_stats.max_queue_age_ms) {
        pending_window_stats.max_queue_age_ms = max_queue_age_ms;
    }
    pending_window_stats.ready = ready;
    pending_window_stats.render_q = fifo.render_q_num;
    pending_window_stats.dropped = atomic_load(&rtsa_playback_dropped_frames);
    pending_window_stats.output.writes += rtsa_output_stats.writes;
    pending_window_stats.output.errors += rtsa_output_stats.errors;
    if (rtsa_output_stats.max_gap_us > pending_window_stats.output.max_gap_us) {
        pending_window_stats.output.max_gap_us = rtsa_output_stats.max_gap_us;
    }
    if (rtsa_output_stats.max_write_us > pending_window_stats.output.max_write_us) {
        pending_window_stats.output.max_write_us = rtsa_output_stats.max_write_us;
    }
    rtsa_output_stats.writes = 0;
    rtsa_output_stats.errors = 0;
    rtsa_output_stats.max_gap_us = 0;
    rtsa_output_stats.max_write_us = 0;
    portEXIT_CRITICAL(&output_lock);
}

static void log_pcm_signal(const char *stage, const pcm_signal_stats_t *stats)
{
    unsigned mean_absolute = stats->samples ? stats->absolute_sum / stats->samples : 0;
    int dc = stats->samples ? stats->signed_sum / (int64_t)stats->samples : 0;
    ESP_LOGI("MEDIA", "PCM %s: samples=%" PRIu64 " peak=%" PRIu32
             " mean_abs=%u dc=%d rail_samples=%" PRIu64 " max_step=%" PRIu32,
             stage, stats->samples, stats->peak, mean_absolute, dc,
             stats->rail_samples, stats->max_step);
}

void media_log_audio_stats(bool periodic)
{
    rtsa_preroll_stats_t start;
    rtsa_window_stats_t window;
    speaker_gain_stats_t gain;
    rtsa_signal_stats_t signal = {0};
    portENTER_CRITICAL(&output_lock);
    start = pending_preroll_stats;
    window = pending_window_stats;
    gain = pending_gain_stats;
    pending_gain_stats.pending = false;
    if (periodic) {
        signal = rtsa_signal_stats;
        rtsa_signal_stats = (rtsa_signal_stats_t){0};
    }
    pending_preroll_stats.pending = false;
    pending_window_stats.pending = false;
    portEXIT_CRITICAL(&output_lock);
    if (gain.pending) {
        if (gain.read_result == ESP_CODEC_DEV_OK) {
            ESP_LOGI("MEDIA", "Speaker gain applied: volume=%u dac_reg=0x%02x dac_db=%.1f",
                     gain.volume, gain.dac_register,
                     -95.5 + 0.5 * gain.dac_register);
        } else {
            ESP_LOGW("MEDIA", "Speaker gain readback failed: ret=%d volume=%u",
                     gain.read_result, gain.volume);
        }
    }
    if (start.pending) {
        ESP_LOGI("MEDIA", "Playback preroll released: burst=%u buffered_ms=%u wait_ms=%u packets=%u",
                 start.burst, start.buffered_ms, start.wait_ms, start.packets);
    }
    if (window.pending) {
        ESP_LOGI("MEDIA", "Playback window: burst=%u input_frames=%u rx_gap_max_ms=%u "
                 "queue_age_max_ms=%u ready=%u render_q=%d output_frames=%u "
                 "output_gap_max_ms=%u write_max_ms=%u write_errors=%u dropped=%u",
                 window.burst, window.input_frames, window.max_rx_gap_ms, window.max_queue_age_ms,
                 window.ready, window.render_q, window.output.writes,
                 (unsigned)(window.output.max_gap_us / 1000),
                 (unsigned)(window.output.max_write_us / 1000), window.output.errors, window.dropped);
    }
    if (periodic) {
        log_pcm_signal("input16k", &signal.input);
        log_pcm_signal(STOPWATCH_AUDIO_SAMPLE_RATE == RTSA_PCM_SAMPLE_RATE ?
                       "speaker16k" : "speaker48k", &signal.speaker);
#if !CONFIG_MYBOT_CLOUD_3A
        ESP_LOGI("MEDIA", "Playback resample errors: %u", signal.resample_errors);
#endif
    }
#if CONFIG_MYBOT_CLOUD_3A
    if (periodic) {
        ESP_LOGI("MEDIA", "Cloud 3A software Ref: nonzero=%u/%u underflows=%u buffered=%u",
                 (unsigned)atomic_load(&rtsa_reference_nonzero_frames),
                 (unsigned)atomic_load(&rtsa_reference_capture_frames),
                 (unsigned)atomic_load(&rtsa_reference_underflows),
                 (unsigned)available_rtsa_reference());
    }
#else
    (void)periodic;
#endif
}

static void rtsa_playback_task(void *argument)
{
    (void)argument;
    rtsa_playback_packet_t *packet = NULL;
    rtsa_playback_packet_t *preroll[PLAYBACK_PREROLL_MAX_PACKETS] = {0};
    size_t preroll_count = 0;
    playback_preroll_t state = {0};
    unsigned burst = 0;
    unsigned burst_frames = 0;
    unsigned max_rx_gap_ms = 0;
    unsigned max_queue_age_ms = 0;
    bool idle_reported = true;

    while (atomic_load(&rtsa_playback_task_running) ||
           uxQueueMessagesWaiting(rtsa_playback_ready_queue) > 0 ||
           preroll_count > 0) {
        int64_t now_us = esp_timer_get_time();
        if (playback_preroll_ready(&state, preroll_count, now_us)) {
            flush_rtsa_preroll(&state, preroll, &preroll_count, burst);
        }
        unsigned wait_ms = playback_preroll_wait_ms(&state, preroll_count, now_us);
        if (xQueueReceive(rtsa_playback_ready_queue, &packet,
                pdMS_TO_TICKS(wait_ms)) != pdTRUE) {
            if (!idle_reported && atomic_load(&rtsa_media_active) &&
                esp_timer_get_time() - state.last_input_us >= PLAYBACK_PREROLL_IDLE_MS * 1000LL) {
                snapshot_rtsa_playback_window(burst, burst_frames, max_rx_gap_ms, max_queue_age_ms);
                idle_reported = true;
            }
            continue;
        }

        if (!atomic_load(&rtsa_media_active)) {
            xQueueSend(rtsa_playback_free_queue, &packet, portMAX_DELAY);
            continue;
        }

        now_us = esp_timer_get_time();
        bool starts_burst = playback_preroll_starts_burst(&state, packet->received_us);
        if (starts_burst) {
            flush_rtsa_preroll(&state, preroll, &preroll_count, burst);
            ++burst;
            burst_frames = 0;
            max_rx_gap_ms = 0;
            max_queue_age_ms = 0;
        } else {
            unsigned gap_ms = (unsigned)((packet->received_us - state.last_input_us) / 1000);
            if (gap_ms > max_rx_gap_ms) {
                max_rx_gap_ms = gap_ms;
            }
        }
        unsigned queue_age_ms = (unsigned)((now_us - packet->received_us) / 1000);
        if (queue_age_ms > max_queue_age_ms) {
            max_queue_age_ms = queue_age_ms;
        }
        playback_preroll_push(&state, packet->received_us, packet->bytes / sizeof(int16_t));
        ++burst_frames;
        idle_reported = false;

        if (state.buffering) {
            preroll[preroll_count++] = packet;
            if (playback_preroll_ready(&state, preroll_count, now_us)) {
                flush_rtsa_preroll(&state, preroll, &preroll_count, burst);
            }
        } else {
            render_rtsa_playback_packet(packet);
            xQueueSend(rtsa_playback_free_queue, &packet, portMAX_DELAY);
        }
        if (burst_frames == 50 || (burst_frames % 1500) == 0) {
            snapshot_rtsa_playback_window(burst, burst_frames, max_rx_gap_ms, max_queue_age_ms);
            max_rx_gap_ms = 0;
            max_queue_age_ms = 0;
        }
    }

    for (size_t i = 0; i < preroll_count; ++i) {
        xQueueSend(rtsa_playback_free_queue, &preroll[i], portMAX_DELAY);
    }
    xSemaphoreGive(rtsa_playback_task_done);
    rtsa_playback_task_handle = NULL;
    vTaskDelete(NULL);
}

static void reset_rtsa_playback_queues(void)
{
    xQueueReset(rtsa_playback_free_queue);
    xQueueReset(rtsa_playback_ready_queue);
    for (size_t i = 0; i < RTSA_PLAYBACK_QUEUE_DEPTH; ++i) {
        rtsa_playback_packet_t *packet = &rtsa_playback_packets[i];
        xQueueSend(rtsa_playback_free_queue, &packet, 0);
    }
    atomic_store(&rtsa_playback_dropped_frames, 0);
}

esp_err_t media_init(void)
{
    esp_err_t result = media_lib_add_default_adapter();
    if (result != ESP_OK) {
        return result;
    }
    media_lib_thread_set_schedule_cb(media_thread_schedule);
    if (esp_audio_enc_register_default() != ESP_AUDIO_ERR_OK ||
        esp_audio_dec_register_default() != ESP_AUDIO_ERR_OK) {
        return ESP_FAIL;
    }
    speaker = stopwatch_audio_codec_speaker_init();
    microphone = stopwatch_audio_codec_microphone_init();
    if (!speaker || !microphone) {
        return ESP_FAIL;
    }
#if CONFIG_MYBOT_CLOUD_3A
    if (speaker != microphone || duplex_codec_init(speaker) != ESP_CODEC_DEV_OK) {
        return ESP_FAIL;
    }
#endif
#if !CONFIG_MYBOT_CLOUD_3A
    if (aec_processor_init() != ESP_OK) {
        return ESP_FAIL;
    }
#endif
    usb_capture_set_microphone(microphone);
    rtsa_audio_lock = xSemaphoreCreateMutex();
    rtsa_playback_free_queue = xQueueCreate(RTSA_PLAYBACK_QUEUE_DEPTH,
                                            sizeof(rtsa_playback_packet_t *));
    rtsa_playback_ready_queue = xQueueCreate(RTSA_PLAYBACK_QUEUE_DEPTH,
                                             sizeof(rtsa_playback_packet_t *));
    rtsa_playback_task_done = xSemaphoreCreateBinary();
    if (!rtsa_audio_lock || !rtsa_playback_free_queue ||
        !rtsa_playback_ready_queue || !rtsa_playback_task_done) {
        return ESP_ERR_NO_MEM;
    }
    reset_rtsa_playback_queues();
    return ESP_OK;
}

esp_err_t media_rtsa_session_open(void)
{
    const media_source_t source = MEDIA_SOURCE_ONBOARD_MIC;
    if (!speaker || !microphone || players[source] || !rtsa_audio_lock ||
        !rtsa_playback_free_queue || !rtsa_playback_ready_queue ||
        !rtsa_playback_task_done) {
        return ESP_ERR_INVALID_STATE;
    }

#if !CONFIG_MYBOT_CLOUD_3A
    esp_ae_rate_cvt_cfg_t capture_cfg = {
        .src_rate = 48000,
        .dest_rate = 16000,
        .channel = RTSA_UPLINK_CHANNELS,
        .bits_per_sample = 16,
        .complexity = 2,
        .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_MEMORY,
    };
    esp_ae_rate_cvt_cfg_t playback_cfg = capture_cfg;
    playback_cfg.src_rate = 16000;
    playback_cfg.dest_rate = 48000;
    /* Downlink audio is the mono post-3A stream, even when uplink is Mic/Ref stereo. */
    playback_cfg.channel = 1;
    if (esp_ae_rate_cvt_open(&capture_cfg, &rtsa_capture_resampler) != ESP_AE_ERR_OK ||
        esp_ae_rate_cvt_open(&playback_cfg, &rtsa_playback_resampler) != ESP_AE_ERR_OK) {
        media_rtsa_session_close();
        return ESP_FAIL;
    }
    esp_ae_rate_cvt_reset(rtsa_capture_resampler);
    esp_ae_rate_cvt_reset(rtsa_playback_resampler);
#endif
    rtsa_playback_samples = 0;
    reset_rtsa_playback_queues();
    portENTER_CRITICAL(&output_lock);
    memset(&rtsa_output_stats, 0, sizeof(rtsa_output_stats));
    memset(&pending_preroll_stats, 0, sizeof(pending_preroll_stats));
    memset(&pending_window_stats, 0, sizeof(pending_window_stats));
    memset(&pending_gain_stats, 0, sizeof(pending_gain_stats));
    memset(&rtsa_signal_stats, 0, sizeof(rtsa_signal_stats));
    portEXIT_CRITICAL(&output_lock);
#if CONFIG_MYBOT_CLOUD_3A
    reset_rtsa_reference();
#endif

    media_set_enabled(source, false);
    atomic_store(&rendered_frames[source], 0);
#if !CONFIG_MYBOT_CLOUD_3A
    i2s_render_cfg_t output_config = {.fixed_clock = true, .play_handle = speaker};
    audio_render_handle_t inner = av_render_alloc_i2s_render(&output_config);
    if (!inner) {
        media_rtsa_session_close();
        return ESP_ERR_NO_MEM;
    }
    gated_render_t gate_context = {.inner = inner, .source = source};
#else
    gated_render_t gate_context = {.source = source};
#endif
    audio_render_cfg_t gate_config = {
        .ops = {.init = gate_init, .open = gate_open, .write = gate_write,
                .get_latency = gate_latency, .get_frame_info = gate_info,
                .set_speed = gate_speed, .close = gate_close, .deinit = gate_free},
        .cfg = &gate_context, .cfg_size = sizeof(gate_context),
    };
    gated_renderers[source] = audio_render_alloc_handle(&gate_config);
    if (!gated_renderers[source]) {
#if !CONFIG_MYBOT_CLOUD_3A
        audio_render_free_handle(inner);
#endif
        media_rtsa_session_close();
        return ESP_ERR_NO_MEM;
    }
    av_render_cfg_t render_config = {
        .audio_render = gated_renderers[source],
        .audio_render_fifo_size = STOPWATCH_RENDER_FIFO_BYTES,
        .allow_drop_data = false,
    };
    players[source] = av_render_open(&render_config);
    /* The PCM stream already matches the render format; the bundled av_render
     * set_fixed_frame_info implementation stores the value but returns an error. */
    av_render_audio_info_t audio_info = {
        .codec = AV_RENDER_AUDIO_CODEC_PCM,
        .channel = 1,
        .bits_per_sample = 16,
        .sample_rate = STOPWATCH_AUDIO_SAMPLE_RATE,
    };
    if (!players[source] ||
        av_render_add_audio_stream(players[source], &audio_info) != 0 ||
        /* RTSA already delivers paced 20 ms PCM frames. A second FIFO
         * threshold makes av_render repeatedly re-buffer during jitter. */
        av_render_set_audio_threshold(players[source], 0) != 0 ||
        usb_capture_start_microphone() != ESP_CAPTURE_ERR_OK) {
        media_rtsa_session_close();
        return ESP_FAIL;
    }
    media_set_enabled(source, true);
    atomic_store(&rtsa_media_active, true);
    atomic_store(&rtsa_playback_task_running, true);
    if (xTaskCreatePinnedToCore(rtsa_playback_task, "rtsa_playback", 8192,
            NULL, 16, &rtsa_playback_task_handle, 1) != pdPASS) {
        atomic_store(&rtsa_playback_task_running, false);
        media_rtsa_session_close();
        return ESP_FAIL;
    }
    ESP_LOGI("MEDIA", "RTSA playback: 16 kHz mono -> %u Hz mono; resample=%s; preroll=%ums limit=%ums idle=%ums",
             STOPWATCH_AUDIO_SAMPLE_RATE,
             STOPWATCH_AUDIO_SAMPLE_RATE == RTSA_PCM_SAMPLE_RATE ? "off" : "on",
             PLAYBACK_PREROLL_TARGET_MS, PLAYBACK_PREROLL_LIMIT_MS, PLAYBACK_PREROLL_IDLE_MS);
    return ESP_OK;
}

void media_rtsa_session_close(void)
{
    const media_source_t source = MEDIA_SOURCE_ONBOARD_MIC;
    atomic_store(&rtsa_media_active, false);
    media_set_enabled(source, false);
    usb_capture_stop_microphone();
    if (rtsa_playback_task_handle) {
        atomic_store(&rtsa_playback_task_running, false);
        xSemaphoreTake(rtsa_playback_task_done, portMAX_DELAY);
    }
    if (rtsa_audio_lock) {
        xSemaphoreTake(rtsa_audio_lock, portMAX_DELAY);
    }
    if (players[source]) {
        av_render_close(players[source]);
        players[source] = NULL;
    }
    if (gated_renderers[source]) {
        audio_render_free_handle(gated_renderers[source]);
        gated_renderers[source] = NULL;
    }
#if !CONFIG_MYBOT_CLOUD_3A
    if (rtsa_capture_resampler) {
        esp_ae_rate_cvt_close(rtsa_capture_resampler);
        rtsa_capture_resampler = NULL;
    }
    if (rtsa_playback_resampler) {
        esp_ae_rate_cvt_close(rtsa_playback_resampler);
        rtsa_playback_resampler = NULL;
    }
#endif
#if CONFIG_MYBOT_CLOUD_3A
    reset_rtsa_reference();
#endif
    if (rtsa_audio_lock) {
        xSemaphoreGive(rtsa_audio_lock);
    }
}

size_t media_rtsa_read_audio(int16_t *samples, size_t count)
{
    if (!samples || count == 0 || count > RTSA_MAX_FRAME_SAMPLES ||
        !atomic_load(&rtsa_media_active)) {
        return 0;
    }
#if CONFIG_MYBOT_CLOUD_3A
    if (usb_capture_read_raw_microphone(rtsa_capture_16k, count) !=
        ESP_CAPTURE_ERR_OK) {
        return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        rtsa_capture_mic_16k[i] = rtsa_capture_16k[i * STOPWATCH_CAPTURE_CHANNELS];
    }
    size_t output_count = count;
    usb_audio_write_microphone(rtsa_capture_mic_16k, count);
    read_rtsa_reference(rtsa_capture_ref_16k, output_count);
    if (pcm_pair_interleave(samples, rtsa_capture_mic_16k, rtsa_capture_ref_16k, output_count)) {
        atomic_fetch_add(&rtsa_reference_nonzero_frames, 1);
    }
    atomic_fetch_add(&rtsa_reference_capture_frames, 1);
    return output_count * RTSA_UPLINK_CHANNELS;
#else
    if (!rtsa_capture_resampler) return 0;
    if (usb_capture_read_microphone_48k(rtsa_capture_48k, count * 3) != ESP_CAPTURE_ERR_OK) {
        return 0;
    }
    uint32_t output_count = (uint32_t)count;
    if (esp_ae_rate_cvt_process(rtsa_capture_resampler,
            (esp_ae_sample_t)rtsa_capture_48k, (uint32_t)(count * 3),
            (esp_ae_sample_t)samples, &output_count) != ESP_AE_ERR_OK) {
        return 0;
    }
    return output_count * RTSA_UPLINK_CHANNELS;
#endif
}

void media_rtsa_push_audio(const void *data, size_t bytes)
{
    if (!atomic_load(&rtsa_media_active) || !data || bytes == 0 ||
        bytes % sizeof(int16_t) != 0 || bytes > RTSA_PLAYBACK_MAX_BYTES ||
        !rtsa_playback_free_queue || !rtsa_playback_ready_queue) {
        return;
    }
    rtsa_playback_packet_t *packet = NULL;
    if (xQueueReceive(rtsa_playback_free_queue, &packet, 0) != pdTRUE) {
        unsigned dropped = atomic_fetch_add(&rtsa_playback_dropped_frames, 1) + 1;
        if ((dropped % 50) == 1) {
            ESP_LOGW("MEDIA", "RTSA playback input queue full: dropped=%u", dropped);
        }
        return;
    }
    packet->bytes = (uint16_t)bytes;
    packet->received_us = esp_timer_get_time();
    memcpy(packet->data, data, bytes);
    if (xQueueSend(rtsa_playback_ready_queue, &packet, 0) != pdTRUE) {
        xQueueSend(rtsa_playback_free_queue, &packet, 0);
        unsigned dropped = atomic_fetch_add(&rtsa_playback_dropped_frames, 1) + 1;
        if ((dropped % 50) == 1) {
            ESP_LOGW("MEDIA", "RTSA playback render queue full: dropped=%u", dropped);
        }
    }
}

void media_set_enabled(media_source_t source, bool allow)
{
    if (source < 0 || source >= MEDIA_SOURCE_COUNT) {
        return;
    }
    atomic_store(&enabled[source], allow);
    usb_audio_set_forwarding(atomic_load(&enabled[MEDIA_SOURCE_USB_SPEAKER]),
                             atomic_load(&enabled[MEDIA_SOURCE_ONBOARD_MIC]));
}

void media_set_volume(unsigned value)
{
    atomic_store(&volume, value > 100 ? 100 : value);
}

unsigned media_get_volume(void)
{
    return atomic_load(&volume);
}

uint32_t media_rendered_frames(void)
{
    return atomic_load(&rendered_frames[MEDIA_SOURCE_USB_SPEAKER]) +
           atomic_load(&rendered_frames[MEDIA_SOURCE_ONBOARD_MIC]);
}

bool media_is_speaking(void)
{
    portENTER_CRITICAL(&output_lock);
    int64_t last = last_output_us[MEDIA_SOURCE_ONBOARD_MIC];
    portEXIT_CRITICAL(&output_lock);
    return atomic_load(&enabled[MEDIA_SOURCE_ONBOARD_MIC]) && session_requested() &&
           last && esp_timer_get_time() - last < 300000;
}

