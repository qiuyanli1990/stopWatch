#include "rtsa.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "agora_rtc_api.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "media.h"
#include "stream_messages.h"

#define TAG "RTSA"
#define RTSA_SAMPLE_RATE 16000
#define RTSA_FRAME_DURATION_MS 20
#define RTSA_FRAME_SAMPLES (RTSA_SAMPLE_RATE * RTSA_FRAME_DURATION_MS / 1000)
#if CONFIG_MYBOT_CLOUD_3A
#define RTSA_UPLINK_CHANNELS 2U
#else
#define RTSA_UPLINK_CHANNELS 1U
#endif
#define RTSA_FRAME_BYTES (RTSA_FRAME_SAMPLES * RTSA_UPLINK_CHANNELS * sizeof(int16_t))

static connection_id_t connection_id = CONNECTION_ID_INVALID;
static agora_rtc_event_handler_t event_handler;
static rtc_service_option_t service_options;
static SemaphoreHandle_t audio_task_done;
static TaskHandle_t audio_task_handle;
static volatile bool rtc_initialized;
static volatile bool rtc_started;
static volatile bool rtc_in_channel;
static volatile bool rtc_join_failed;
static volatile bool audio_task_running;
typedef struct {
    uint32_t sent_frames;
    uint32_t received_frames;
    uint32_t rejected_frames;
    uint32_t capture_errors;
    uint32_t send_errors;
    uint32_t stream_messages;
    uint32_t ignored_stream_messages;
    uint32_t last_gap_ms;
    uint32_t max_gap_ms;
    size_t last_bytes;
} rtsa_audio_stats_t;

static portMUX_TYPE audio_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static rtsa_audio_stats_t audio_stats;
static int64_t last_downlink_report_us;
static int64_t last_downlink_frame_us;

static void on_join_channel_success(connection_id_t conn_id, uint32_t uid, int elapsed_ms)
{
    rtc_in_channel = true;
    ESP_LOGI(TAG, "Join channel success: conn=%" PRIu32 " uid=%" PRIu32 " elapsed_ms=%d",
             (uint32_t)conn_id, uid, elapsed_ms);
}

static void on_connection_lost(connection_id_t conn_id)
{
    rtc_in_channel = false;
    ESP_LOGW(TAG, "Connection lost: conn=%" PRIu32, (uint32_t)conn_id);
}

static void on_rejoin_channel_success(connection_id_t conn_id, uint32_t uid, int elapsed_ms)
{
    rtc_in_channel = true;
    ESP_LOGI(TAG, "Rejoin channel success: conn=%" PRIu32 " uid=%" PRIu32 " elapsed_ms=%d",
             (uint32_t)conn_id, uid, elapsed_ms);
}

static void on_user_joined(connection_id_t conn_id, uint32_t uid, int elapsed_ms)
{
    ESP_LOGI(TAG, "Remote user joined: conn=%" PRIu32 " uid=%" PRIu32 " elapsed_ms=%d",
             (uint32_t)conn_id, uid, elapsed_ms);
}

static void on_user_offline(connection_id_t conn_id, uint32_t uid, int reason)
{
    ESP_LOGI(TAG, "Remote user left: conn=%" PRIu32 " uid=%" PRIu32 " reason=%d",
             (uint32_t)conn_id, uid, reason);
}

static void on_user_joined_with_account(connection_id_t conn_id, const user_info_t *user,
                                        int elapsed_ms)
{
    ESP_LOGI(TAG, "Remote account joined: conn=%" PRIu32 " uid=%" PRIu32 " elapsed_ms=%d",
             (uint32_t)conn_id, user ? user->uid : 0, elapsed_ms);
}

static void on_user_offline_with_account(connection_id_t conn_id, const user_info_t *user,
                                         int reason)
{
    ESP_LOGI(TAG, "Remote account left: conn=%" PRIu32 " uid=%" PRIu32 " reason=%d",
             (uint32_t)conn_id, user ? user->uid : 0, reason);
}

static void on_user_info_updated(connection_id_t conn_id, const user_info_t *user)
{
    ESP_LOGD(TAG, "Remote account updated: conn=%" PRIu32 " uid=%" PRIu32,
             (uint32_t)conn_id, user ? user->uid : 0);
}

static void queue_downlink_audio(const void *data, size_t bytes,
                                 const audio_frame_info_t *info)
{
    if (!rtc_started) {
        return;
    }
    if (info && info->data_type != AUDIO_DATA_TYPE_PCM) {
        portENTER_CRITICAL(&audio_stats_lock);
        uint32_t rejected = ++audio_stats.rejected_frames;
        portEXIT_CRITICAL(&audio_stats_lock);
        if ((rejected % 50) == 1) {
            ESP_LOGW(TAG, "Ignoring non-PCM downlink audio: type=%d bytes=%u",
                     info->data_type, (unsigned)bytes);
        }
        return;
    }
    media_rtsa_push_audio(data, bytes);
    int64_t now_us = esp_timer_get_time();
    uint32_t gap_ms = last_downlink_frame_us == 0 ? 0 :
                      (uint32_t)((now_us - last_downlink_frame_us) / 1000);
    last_downlink_frame_us = now_us;
    portENTER_CRITICAL(&audio_stats_lock);
    ++audio_stats.received_frames;
    audio_stats.last_bytes = bytes;
    audio_stats.last_gap_ms = gap_ms;
    if (gap_ms > audio_stats.max_gap_ms) {
        audio_stats.max_gap_ms = gap_ms;
    }
    portEXIT_CRITICAL(&audio_stats_lock);
}

static void on_audio_data(connection_id_t conn_id, uint32_t uid, uint16_t sent_ts,
                          const void *data, size_t bytes, const audio_frame_info_t *info)
{
    (void)conn_id;
    (void)uid;
    (void)sent_ts;
    /* Configured for 20 ms PCM; the playback queue absorbs callback jitter. */
    queue_downlink_audio(data, bytes, info);
}

static void on_error(connection_id_t conn_id, int code, const char *message)
{
    if (!rtc_in_channel) {
        rtc_join_failed = true;
    }
    ESP_LOGE(TAG, "RTC error: conn=%" PRIu32 " code=%d message=%s",
             (uint32_t)conn_id, code, message ? message : "<none>");
}

static void on_stream_message(connection_id_t conn_id, uint32_t uid, int stream_id,
                              const char *data, size_t length, uint64_t sent_ts)
{
    (void)sent_ts;
    bool accepted = rtc_initialized && conn_id == connection_id;
    portENTER_CRITICAL(&audio_stats_lock);
    uint32_t count = accepted ? ++audio_stats.stream_messages :
                                ++audio_stats.ignored_stream_messages;
    portEXIT_CRITICAL(&audio_stats_lock);
    if (count == 1) {
        ESP_LOGI(TAG, "Stream callback: conn=%" PRIu32 " uid=%" PRIu32
                 " stream=%d bytes=%u accepted=%d",
                 (uint32_t)conn_id, uid, stream_id, (unsigned)length, accepted);
    }
    if (accepted) {
        stream_messages_receive(data, length);
    }
}

static void audio_task(void *argument)
{
    (void)argument;
    int16_t frame[RTSA_FRAME_SAMPLES * RTSA_UPLINK_CHANNELS];
    while (audio_task_running) {
        size_t samples = media_rtsa_read_audio(frame, RTSA_FRAME_SAMPLES);
        if (samples != RTSA_FRAME_SAMPLES * RTSA_UPLINK_CHANNELS) {
            portENTER_CRITICAL(&audio_stats_lock);
            uint32_t errors = ++audio_stats.capture_errors;
            portEXIT_CRITICAL(&audio_stats_lock);
            if (audio_task_running && (errors % 50) == 1) {
                ESP_LOGW(TAG, "Audio capture returned %u samples, expected %u",
                         (unsigned)samples,
                         (unsigned)(RTSA_FRAME_SAMPLES * RTSA_UPLINK_CHANNELS));
            }
            continue;
        }
        if (!rtc_started || !rtc_in_channel) {
            continue;
        }
        audio_frame_info_t info = {.data_type = AUDIO_DATA_TYPE_PCM};
        int result = agora_rtc_send_audio_data(connection_id, frame, RTSA_FRAME_BYTES, &info);
        portENTER_CRITICAL(&audio_stats_lock);
        uint32_t errors = audio_stats.send_errors;
        if (result < 0) {
            errors = ++audio_stats.send_errors;
        } else {
            ++audio_stats.sent_frames;
        }
        portEXIT_CRITICAL(&audio_stats_lock);
        if (result < 0) {
            if ((errors % 50) == 1) {
                ESP_LOGE(TAG, "SendAudio failed: code=%d bytes=%u", result, RTSA_FRAME_BYTES);
            }
        }
    }
    xSemaphoreGive(audio_task_done);
    vTaskDelete(NULL);
}

static void reset_state(void)
{
    connection_id = CONNECTION_ID_INVALID;
    rtc_initialized = false;
    rtc_started = false;
    rtc_in_channel = false;
    rtc_join_failed = false;
    audio_task_running = false;
    audio_task_handle = NULL;
    portENTER_CRITICAL(&audio_stats_lock);
    memset(&audio_stats, 0, sizeof(audio_stats));
    portEXIT_CRITICAL(&audio_stats_lock);
    last_downlink_report_us = 0;
    last_downlink_frame_us = 0;
}

void rtsa_log_audio_stats(void)
{
    rtsa_audio_stats_t stats;
    portENTER_CRITICAL(&audio_stats_lock);
    stats = audio_stats;
    audio_stats.max_gap_ms = 0;
    portEXIT_CRITICAL(&audio_stats_lock);
    int64_t now_us = esp_timer_get_time();
    uint32_t interval_ms = last_downlink_report_us == 0 ? 0 :
                           (uint32_t)((now_us - last_downlink_report_us) / 1000);
    last_downlink_report_us = now_us;
    ESP_LOGI(TAG, "Audio uplink active: frames=%" PRIu32 " capture_errors=%" PRIu32
             " send_errors=%" PRIu32, stats.sent_frames, stats.capture_errors, stats.send_errors);
    ESP_LOGI(TAG, "Downlink PCM active: frames=%" PRIu32 " bytes=%u "
             "report_interval=%" PRIu32 "ms last_gap=%" PRIu32 "ms max_gap=%" PRIu32
             "ms rejected=%" PRIu32,
             stats.received_frames, (unsigned)stats.last_bytes, interval_ms,
             stats.last_gap_ms, stats.max_gap_ms, stats.rejected_frames);
    ESP_LOGI(TAG, "Stream messages: received=%" PRIu32 " ignored=%" PRIu32,
             stats.stream_messages, stats.ignored_stream_messages);
    stream_messages_log_stats();
}

static void cleanup_rtc(void)
{
    if (connection_id != CONNECTION_ID_INVALID) {
        agora_rtc_leave_channel(connection_id);
        vTaskDelay(pdMS_TO_TICKS(200));
        agora_rtc_destroy_connection(connection_id);
        connection_id = CONNECTION_ID_INVALID;
    }
    if (rtc_initialized) {
        agora_rtc_fini();
    }
}

int rtsa_session_start(const bot_station_conversation_t *conversation)
{
    if (!conversation || !conversation->app_id[0] || !conversation->channel[0] ||
        !conversation->uid[0] || !conversation->rtc_token[0]) {
        return -1;
    }
    if (rtc_started) {
        return 0;
    }
    if (stream_messages_init() != ESP_OK) {
        ESP_LOGE(TAG, "Could not initialize stream-message subtitles");
        return -1;
    }
    stream_messages_clear();
    if (media_rtsa_session_open() != ESP_OK) {
        ESP_LOGE(TAG, "Could not open RTSA audio bridge");
        return -1;
    }

    memset(&event_handler, 0, sizeof(event_handler));
    event_handler.on_join_channel_success = on_join_channel_success;
    event_handler.on_connection_lost = on_connection_lost;
    event_handler.on_rejoin_channel_success = on_rejoin_channel_success;
    event_handler.on_user_joined = on_user_joined;
    event_handler.on_user_offline = on_user_offline;
    event_handler.on_user_joined_with_user_account = on_user_joined_with_account;
    event_handler.on_user_offline_with_user_account = on_user_offline_with_account;
    event_handler.on_user_info_updated = on_user_info_updated;
    event_handler.on_audio_data = on_audio_data;
    event_handler.on_stream_message = on_stream_message;
    event_handler.on_error = on_error;
    ESP_LOGI(TAG, "Stream-message subtitle callback registered");

    memset(&service_options, 0, sizeof(service_options));
    service_options.area_code = AREA_CODE_GLOB;
    service_options.log_cfg.log_disable = true;
    service_options.log_cfg.log_level = RTC_LOG_WARNING;
    service_options.log_cfg.log_path = "io.agora.rtc_sdk";
    service_options.use_string_uid = conversation->uid_is_string;
    rtc_join_failed = false;
    rtc_in_channel = false;
    int result = agora_rtc_init(conversation->app_id, &event_handler, &service_options);
    if (result < 0) {
        ESP_LOGE(TAG, "agora_rtc_init failed: %s", agora_rtc_err_2_str(result));
        media_rtsa_session_close();
        reset_state();
        return -1;
    }
    rtc_initialized = true;
    result = agora_rtc_create_connection(&connection_id);
    if (result < 0) {
        ESP_LOGE(TAG, "agora_rtc_create_connection failed: %s", agora_rtc_err_2_str(result));
        cleanup_rtc();
        media_rtsa_session_close();
        reset_state();
        return -1;
    }

    rtc_channel_options_t options = {};
    options.auto_subscribe_audio = true;
    options.auto_subscribe_video = false;
    options.enable_audio_jitter_buffer = true;
    options.audio_jitter_frame_duration = RTSA_FRAME_DURATION_MS;
    options.enable_audio_mixer = false;
    options.enable_audio_decode = true;
    options.enable_audio_ai_qos = false;
    options.enable_audio_downlink_aec = CONFIG_MYBOT_CLOUD_3A;
    options.audio_codec_opt.audio_codec_type = AUDIO_CODEC_TYPE_G722;
    options.audio_codec_opt.pcm_sample_rate = RTSA_SAMPLE_RATE;
    /* Cloud 3A consumes the interleaved Mic/Ref buffer while the RTSA
     * codec option remains mono per the ConvoAI integration contract. */
    options.audio_codec_opt.pcm_channel_num = 1;
    options.audio_codec_opt.pcm_duration = RTSA_FRAME_DURATION_MS;
    ESP_LOGI(TAG, "Join RTC: channel=%s uid=%s codec=G722 rate=%d uplink_channels=%u "
             "duration=%d jitter=1 jitter_frame=%d mixer=0 ai_qos=%d downlink_aec=%d token_len=%u",
             conversation->channel, conversation->uid, RTSA_SAMPLE_RATE,
             (unsigned)RTSA_UPLINK_CHANNELS,
             RTSA_FRAME_DURATION_MS, options.audio_jitter_frame_duration,
             options.enable_audio_ai_qos, options.enable_audio_downlink_aec,
             (unsigned)strlen(conversation->rtc_token));
    if (conversation->uid_is_string) {
        result = agora_rtc_join_channel_with_user_account(connection_id,
            conversation->channel, conversation->uid, conversation->rtc_token, &options);
    } else {
        uint32_t uid = (uint32_t)strtoul(conversation->uid, NULL, 10);
        result = agora_rtc_join_channel(connection_id, conversation->channel, uid,
                                        conversation->rtc_token, &options);
    }
    if (result < 0) {
        ESP_LOGE(TAG, "agora_rtc_join_channel failed: %s",
                 agora_rtc_err_2_str(result));
        cleanup_rtc();
        media_rtsa_session_close();
        reset_state();
        return -1;
    }
    rtc_started = true;

    for (int i = 0; i < 100 && !rtc_in_channel && !rtc_join_failed; ++i) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (!rtc_in_channel) {
        ESP_LOGE(TAG, "RTSA join did not complete");
        rtsa_session_stop();
        return -1;
    }
    audio_task_done = xSemaphoreCreateBinary();
    audio_task_running = true;
    if (!audio_task_done || xTaskCreatePinnedToCore(audio_task, "rtsa_audio", 8192,
            NULL, 15, &audio_task_handle, 1) != pdPASS) {
        audio_task_running = false;
        ESP_LOGE(TAG, "Could not start RTSA audio bridge task");
        rtsa_session_stop();
        return -1;
    }
    ESP_LOGI(TAG, "RTSA audio bridge started: frame=%u bytes", RTSA_FRAME_BYTES);
    return 0;
}

void rtsa_session_stop(void)
{
    rtc_started = false;
    audio_task_running = false;
    if (audio_task_handle && audio_task_done) {
        xSemaphoreTake(audio_task_done, portMAX_DELAY);
        audio_task_handle = NULL;
    }
    if (audio_task_done) {
        vSemaphoreDelete(audio_task_done);
        audio_task_done = NULL;
    }
    cleanup_rtc();
    media_rtsa_session_close();
    stream_messages_clear();
    reset_state();
}

bool rtsa_session_is_connected(void)
{
    return rtc_started && rtc_in_channel;
}

