/* Production media/capture/UAC routing with deterministic hardware and DSP
 * substitutes. This checks PCM identity and timing, not acoustic quality. */
#include <assert.h>
#include <stdio.h>
#include "usb_device_uac.h"
#include "media_under_test.c"

static int64_t mock_time;
static unsigned critical_depth, capture_position, capture_reads, speaker_writes;
static bool fail_capture, fail_write, fail_enqueue, connected = true, requested = true;
static bool usb_callback;
static unsigned conversion_calls, live_converters;
static size_t reference_before_write;
static uac_device_config_t uac;
static int16_t queued_pcm[1024], written_pcm[1024];
static av_render_audio_frame_t queued_frame;
static audio_render_handle_t player_renderer;
static av_render_audio_info_t stream_format;
static bool codec_opened, fail_codec_open, fail_volume;
static unsigned codec_opens, codec_closes;

static int16_t mic_value(size_t i) { return (int16_t)((i * 31 + 7000) & 65535); }
static int16_t playback_value(size_t i) { return (int16_t)((i * 997 + 32768) & 65535); }
void host_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }
int64_t esp_timer_get_time(void) { return ++mock_time; }
void vTaskDelay(uint32_t ticks) { mock_time += ticks * 1000; }
void vTaskDelete(void *task) { (void)task; }
void host_enter_critical(portMUX_TYPE *lock) { assert(lock); ++critical_depth; }
void host_exit_critical(portMUX_TYPE *lock) { assert(lock && critical_depth); --critical_depth; }

typedef struct { void *items[32]; unsigned head, count; } host_queue_t;
static host_queue_t queues[2];
QueueHandle_t xQueueCreate(unsigned count, unsigned size)
{
    static unsigned next;
    assert(count == 32 && size == sizeof(void *) && next < 2);
    return &queues[next++];
}
int xQueueReset(QueueHandle_t handle) { memset(handle, 0, sizeof(host_queue_t)); return pdTRUE; }
int xQueueSend(QueueHandle_t handle, const void *item, uint32_t wait)
{
    (void)wait;
    host_queue_t *q = handle;
    if (q->count == 32) return pdFALSE;
    q->items[(q->head + q->count++) % 32] = *(void * const *)item;
    return pdTRUE;
}
int xQueueReceive(QueueHandle_t handle, void *item, uint32_t wait)
{
    (void)wait;
    host_queue_t *q = handle;
    if (!q->count) return pdFALSE;
    *(void **)item = q->items[q->head++ % 32];
    --q->count;
    return pdTRUE;
}
unsigned uxQueueMessagesWaiting(QueueHandle_t handle) { return ((host_queue_t *)handle)->count; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int lock; return &lock; }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { static int done; return &done; }
int xSemaphoreTake(SemaphoreHandle_t lock, uint32_t timeout)
{
    (void)timeout;
    assert(lock);
    if (lock == rtsa_playback_task_done) rtsa_playback_task_handle = NULL;
    return pdTRUE;
}
int xSemaphoreGive(SemaphoreHandle_t lock) { assert(lock); return pdTRUE; }
int xTaskCreatePinnedToCore(void (*body)(void *), const char *name, unsigned stack,
                            void *arg, unsigned priority, TaskHandle_t *handle, int core)
{
    (void)body; (void)name; (void)arg;
    assert(stack == 8192 && priority == 16 && core == 1);
    *handle = (void *)(uintptr_t)3;
    return pdPASS;
}
void *media_lib_calloc(size_t count, size_t size) { return calloc(count, size); }
void media_lib_free(void *memory) { free(memory); }
esp_err_t media_lib_add_default_adapter(void) { return ESP_OK; }
void media_lib_thread_set_schedule_cb(media_lib_thread_sched_param_cb cb) { assert(cb); }
int esp_audio_enc_register_default(void) { return 0; }
int esp_audio_dec_register_default(void) { return 0; }
bool session_requested(void) { return requested; }
bool network_is_connected(void) { return connected; }
esp_codec_dev_handle_t stopwatch_audio_codec_speaker_init(void) { return (void *)(uintptr_t)1; }
esp_codec_dev_handle_t stopwatch_audio_codec_microphone_init(void) { return (void *)(uintptr_t)1; }

int esp_codec_dev_open(esp_codec_dev_handle_t codec, esp_codec_dev_sample_info_t *format)
{
    assert(codec == (void *)(uintptr_t)1 && !codec_opened);
    assert(format->sample_rate == 16000 && format->bits_per_sample == 16);
    assert(format->channel == 1);
    ++codec_opens;
    if (fail_codec_open) return ESP_CODEC_DEV_DRV_ERR;
    codec_opened = true;
    capture_position = 0;
    return ESP_CODEC_DEV_OK;
}
int esp_codec_dev_close(esp_codec_dev_handle_t codec)
{ assert(codec); ++codec_closes; codec_opened = false; return 0; }
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t codec, float db)
{ assert(codec && codec_opened && db == 0.0f); return 0; }
int esp_codec_dev_set_out_vol(esp_codec_dev_handle_t codec, int value)
{ assert(codec && codec_opened && value >= 0 && value <= 100); return fail_volume ? -1 : 0; }
int esp_codec_dev_read_reg(esp_codec_dev_handle_t codec, int reg, int *value)
{ assert(codec && reg == 0x32); *value = 0xa8; return 0; }
int esp_codec_dev_read(esp_codec_dev_handle_t codec, void *data, int bytes)
{
    assert(codec == (void *)(uintptr_t)1 && codec_opened && bytes > 0 && bytes % 2 == 0);
    ++capture_reads;
    if (fail_capture) return ESP_CODEC_DEV_DRV_ERR;
    int16_t *pcm = data;
    for (int i = 0; i < bytes / 2; ++i) {
        pcm[i] = mic_value(capture_position++);
    }
    mock_time += (bytes / 2) * 1000000LL / 16000;
    return 0;
}

int esp_codec_dev_write(esp_codec_dev_handle_t codec, void *data, int bytes)
{
    assert(codec == speaker && codec_opened && bytes <= (int)sizeof(written_pcm));
    assert(available_rtsa_reference() == reference_before_write);
    ++speaker_writes;
    if (fail_write) return -1;
    memcpy(written_pcm, data, bytes);
    return 0;
}
av_render_handle_t av_render_open(av_render_cfg_t *cfg)
{
    assert(!cfg->allow_drop_data && cfg->audio_render_fifo_size == 5460);
    player_renderer = cfg->audio_render;
    return &player_renderer;
}
int av_render_add_audio_stream(av_render_handle_t player, av_render_audio_info_t *format)
{
    assert(player && format->codec == AV_RENDER_AUDIO_CODEC_PCM);
    stream_format = *format;
    av_render_audio_frame_info_t fs = {.channel = format->channel,
        .bits_per_sample = format->bits_per_sample, .sample_rate = format->sample_rate};
    return audio_render_open(player_renderer, &fs);
}
int av_render_set_audio_threshold(av_render_handle_t player, uint32_t threshold)
{ assert(player && threshold == 0); return 0; }
int av_render_add_audio_data(av_render_handle_t player, av_render_audio_data_t *data)
{
    assert(player && data->size <= (int)sizeof(queued_pcm));
    if (fail_enqueue) return -1;
    memcpy(queued_pcm, data->data, data->size);
    queued_frame = (av_render_audio_frame_t){.pts = data->pts,
        .size = data->size, .data = (uint8_t *)queued_pcm};
    return 0;
}
int av_render_get_audio_fifo_level(av_render_handle_t player, av_render_fifo_stat_t *stat)
{ assert(player); memset(stat, 0, sizeof(*stat)); return 0; }
int av_render_close(av_render_handle_t player)
{ assert(player); return audio_render_close(player_renderer); }

esp_err_t uac_device_init(uac_device_config_t *config) { uac = *config; return ESP_OK; }
esp_ae_err_t esp_ae_rate_cvt_open(esp_ae_rate_cvt_cfg_t *cfg, esp_ae_rate_cvt_handle_t *handle)
{
    static int converter;
    assert(cfg->src_rate == 16000 && cfg->dest_rate == 48000 && cfg->channel == 1);
    assert(cfg->bits_per_sample == 16 && !live_converters);
    *handle = &converter;
    ++live_converters;
    return ESP_AE_ERR_OK;
}
void esp_ae_rate_cvt_close(esp_ae_rate_cvt_handle_t handle) { assert(handle); --live_converters; }
esp_ae_err_t esp_ae_rate_cvt_reset(esp_ae_rate_cvt_handle_t handle)
{ assert(handle && usb_callback && !critical_depth); return ESP_AE_ERR_OK; }
esp_ae_err_t esp_ae_rate_cvt_process(esp_ae_rate_cvt_handle_t handle, esp_ae_sample_t input,
    uint32_t count, esp_ae_sample_t output, uint32_t *capacity)
{
    assert(handle && usb_callback && !critical_depth && *capacity >= count * 3);
    ++conversion_calls;
    for (unsigned i = 0; i < count; ++i)
        for (unsigned j = 0; j < 3; ++j) ((int16_t *)output)[i * 3 + j] = ((int16_t *)input)[i];
    *capacity = count * 3;
    return ESP_AE_ERR_OK;
}
void tud_mount_cb(void);
void tud_umount_cb(void);

static void test_capture_caps(void)
{
    esp_capture_audio_src_if_t *mic = usb_capture_source(USB_CAPTURE_SOURCE_MICROPHONE);
    esp_capture_audio_src_if_t *usb = usb_capture_source(USB_CAPTURE_SOURCE_SPEAKER);
    esp_capture_audio_info_t request = {.format_id = ESP_CAPTURE_FMT_ID_PCM}, actual;
    assert(mic->negotiate_caps(mic, &request, &actual) == ESP_CAPTURE_ERR_OK);
    assert(actual.sample_rate == 16000 && mic->set_fixed_caps(mic, &actual) == ESP_CAPTURE_ERR_OK);
    actual.sample_rate = 48000;
    assert(mic->set_fixed_caps(mic, &actual) == ESP_CAPTURE_ERR_NOT_SUPPORTED);
    assert(usb->negotiate_caps(usb, &request, &actual) == ESP_CAPTURE_ERR_OK);
    assert(actual.sample_rate == 48000 && usb->set_fixed_caps(usb, &actual) == ESP_CAPTURE_ERR_OK);
    assert(mic->start(mic) == ESP_CAPTURE_ERR_OK);
    int16_t samples[321];
    esp_capture_stream_frame_t frame = {.data = (uint8_t *)samples, .size = sizeof(samples)};
    assert(mic->read_frame(mic, &frame) == ESP_CAPTURE_ERR_OK && frame.pts == 0);
    for (unsigned i = 0; i < 321; ++i) assert(samples[i] == mic_value(i));
    assert(mic->read_frame(mic, &frame) == ESP_CAPTURE_ERR_OK && frame.pts == 20);
    assert(mic->stop(mic) == ESP_CAPTURE_ERR_OK);
}

static void test_shared_codec_errors(void)
{
    assert(speaker == microphone && !codec_opened);
    unsigned opens = codec_opens, closes = codec_closes;
    fail_codec_open = true;
    assert(usb_capture_start_microphone() != ESP_CAPTURE_ERR_OK);
    assert(!codec_opened && codec_opens == opens + 1 && codec_closes == closes + 1);
    fail_codec_open = false;
    assert(duplex_codec_acquire((void *)(uintptr_t)2) != ESP_CODEC_DEV_OK);
    assert(duplex_codec_release(speaker) != ESP_CODEC_DEV_OK);
    assert(usb_capture_start_microphone() == ESP_CAPTURE_ERR_OK);
    assert(usb_capture_start_microphone() == ESP_CAPTURE_ERR_OK);
    assert(codec_opens == opens + 2);
    assert(usb_capture_stop_microphone() == ESP_CAPTURE_ERR_OK && !codec_opened);
    assert(usb_capture_stop_microphone() == ESP_CAPTURE_ERR_OK && !codec_opened);
}

static void test_shared_codec_lifetime(void)
{
    unsigned opens = codec_opens, closes = codec_closes;
    assert(media_rtsa_session_open() == ESP_OK && codec_opens == opens + 1);
    av_render_audio_frame_info_t format = {.sample_rate = 16000, .channel = 1, .bits_per_sample = 16};
    assert(usb_capture_stop_microphone() == ESP_CAPTURE_ERR_OK);
    assert(codec_opened && codec_closes == closes);
    assert(usb_capture_start_microphone() == ESP_CAPTURE_ERR_OK);
    assert(codec_opens == opens + 1);
    assert(audio_render_close(player_renderer) == 0 && codec_opened);
    assert(audio_render_close(player_renderer) != 0 && codec_opened);
    int16_t pcm[320];
    assert(usb_capture_read_raw_microphone(pcm, 320) == ESP_CAPTURE_ERR_OK);
    fail_volume = true;
    assert(audio_render_open(player_renderer, &format) != 0 && codec_opened);
    fail_volume = false;
    assert(audio_render_open(player_renderer, &format) == 0 && codec_opens == opens + 1);
    av_render_audio_frame_info_t actual;
    assert(audio_render_get_frame_info(player_renderer, &actual) == 0);
    assert(actual.sample_rate == 16000 && actual.channel == 1 && actual.bits_per_sample == 16);
    media_rtsa_session_close();
    assert(!codec_opened && codec_closes == closes + 1);
}

static void test_pcm_and_reference(void)
{
    const unsigned counts[] = {1, 3, 319, 320, 640, 960};
    size_t position = 0, playout_samples = 0;
    for (unsigned mode = 0; mode < sizeof(counts) / sizeof(counts[0]); ++mode) {
        unsigned count = counts[mode];
        int16_t pcm[1024], uplink[1920];
        for (unsigned i = 0; i < count; ++i) pcm[i] = playback_value(i + position);
        media_rtsa_push_audio(pcm, count * 2);
        rtsa_playback_packet_t *packet;
        assert(xQueueReceive(rtsa_playback_ready_queue, &packet, 0));
        render_rtsa_playback_packet(packet);
        assert(queued_frame.pts == playout_samples * 1000 / 16000);
        assert(queued_frame.size == (int)count * 2 && !memcmp(queued_pcm, pcm, count * 2));
        memset(packet->data, 0x55, packet->bytes);
        assert(xQueueSend(rtsa_playback_free_queue, &packet, 0));
        assert(available_rtsa_reference() == 0); /* Enqueueing is not playout. */
        reference_before_write = 0;
        assert(audio_render_write(player_renderer, &queued_frame) == 0);
        assert(!memcmp(written_pcm, pcm, count * 2) && available_rtsa_reference() == count);
        assert(media_rtsa_read_audio(uplink, count) == count * 2);
        for (unsigned i = 0; i < count; ++i) {
            assert(uplink[i * 2] == mic_value(position + i));
            assert(uplink[i * 2 + 1] == pcm[i]);
        }
        assert(available_rtsa_reference() == 0 && conversion_calls == 0);
        position += count;
        playout_samples += count;
    }
    fail_write = true;
    assert(audio_render_write(player_renderer, &queued_frame) != 0);
    assert(available_rtsa_reference() == 0);
    fail_write = false;
    int16_t uplink[640];
    assert(media_rtsa_read_audio(uplink, 320) == 640);
    for (unsigned i = 0; i < 320; ++i) assert(uplink[2 * i + 1] == 0);
    unsigned writes = speaker_writes;
    connected = false;
    assert(audio_render_write(player_renderer, &queued_frame) == 0);
    assert(speaker_writes == writes && available_rtsa_reference() == 0);
    connected = true;
    fail_capture = true;
    assert(media_rtsa_read_audio(uplink, 320) == 0);
    fail_capture = false;
    assert(media_rtsa_read_audio(uplink, 961) == 0);
    uint64_t previous_pts = rtsa_playback_samples;
    fail_enqueue = true;
    rtsa_playback_packet_t packet = {.bytes = 640};
    render_rtsa_playback_packet(&packet);
    assert(rtsa_playback_samples == previous_pts);
    fail_enqueue = false;
    media_set_volume(85);
    assert(audio_render_write(player_renderer, &queued_frame) == 0);
    media_log_audio_stats(true);
    media_rtsa_session_close();
    assert(available_rtsa_reference() == 0 && media_rtsa_read_audio(uplink, 320) == 0);
}

static void test_usb_boundary_and_restart(void)
{
    assert(media_rtsa_session_open() == ESP_OK && rtsa_playback_samples == 0);
    usb_audio_clear();
    int16_t uplink[640];
    assert(media_rtsa_read_audio(uplink, 320) == 640);
    const unsigned requests[] = {1, 47, 191, 2, 480, 239};
    unsigned position = 0, reads = capture_reads;
    for (unsigned i = 0; i < 6; ++i) {
        int16_t output[480];
        size_t bytes = 0;
        usb_callback = true;
        assert(uac.input_cb((uint8_t *)output, requests[i] * 2, &bytes, NULL) == ESP_OK);
        usb_callback = false;
        assert(bytes == requests[i] * 2);
        for (unsigned j = 0; j < requests[i]; ++j)
            assert(output[j] == uplink[((position + j) / 3) * 2]);
        position += requests[i];
    }
    assert(position == 960 && capture_reads == reads && conversion_calls > 0);
    int16_t partial[] = {2222};
    usb_audio_write_microphone(partial, 1);
    size_t bytes;
    int16_t output[48];
    usb_callback = true;
    assert(uac.input_cb((uint8_t *)output, 2, &bytes, NULL) == ESP_OK && output[0] == 2222);
    usb_callback = false;
    tud_umount_cb();
    tud_mount_cb();
    usb_callback = true;
    assert(uac.input_cb((uint8_t *)output, sizeof(output), &bytes, NULL) == ESP_OK);
    usb_callback = false;
    for (unsigned i = 0; i < 48; ++i) assert(output[i] == 0); /* No cached tail after reconnect. */
    usb_audio_write_microphone(partial, 1);
    usb_audio_set_forwarding(false, false);
    unsigned calls = conversion_calls;
    usb_callback = true;
    assert(uac.input_cb((uint8_t *)output, sizeof(output), &bytes, NULL) == ESP_OK);
    usb_callback = false;
    assert(conversion_calls == calls);
    for (unsigned i = 0; i < 48; ++i) assert(output[i] == 0);
    media_rtsa_session_close();
}

int main(void)
{
    assert(STOPWATCH_AUDIO_SAMPLE_RATE == 16000 && STOPWATCH_I2S_DMA_FRAMES == 160);
    assert(STOPWATCH_CAPTURE_CHANNELS == 1);
    assert(STOPWATCH_I2S_DMA_DESCRIPTORS * STOPWATCH_I2S_DMA_FRAMES * 1000 / 16000 == 60);
    assert(media_init() == ESP_OK);
    test_capture_caps();
    test_shared_codec_errors();
    assert(usb_audio_init() == ESP_OK && live_converters == 1);
    tud_mount_cb();
    test_shared_codec_lifetime();
    assert(media_rtsa_session_open() == ESP_OK);
    assert(stream_format.sample_rate == 16000 && live_converters == 1);
    test_pcm_and_reference();
    test_usb_boundary_and_restart();
    assert(!critical_depth);
    assert(!codec_opened && codec_opens == codec_closes);
    puts("PASS: shared duplex codec lifecycle/errors, mono 16 kHz capture, 60 ms DMA, Mic/Ref identity, restart and independent USB 48 kHz conversion.");
    return 0;
}
