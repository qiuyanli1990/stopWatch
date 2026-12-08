#include "stream_messages.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "app_state.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "mbedtls/base64.h"
#include "utf8_text.h"

#define TAG "STREAM_MSG"
#define STREAM_MESSAGE_MAX_SIZE (8U * 1024U)
#define STREAM_ENCODED_MAX_SIZE (4U * ((STREAM_MESSAGE_MAX_SIZE + 2U) / 3U))
#define STREAM_QUEUE_DEPTH 4U
#define STREAM_TASK_STACK_SIZE 8192U
#define STREAM_SPLIT_MAX 4U

/* Only the parser task owns fragment storage; a generation rejects stale work. */
typedef struct {
    uint32_t generation;
    size_t length;
    char data[];
} queued_message_t;

static QueueHandle_t message_queue;
static portMUX_TYPE stream_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t generation;
typedef struct {
    uint32_t queued;
    uint32_t dropped;
    uint32_t json;
    uint32_t invalid;
    uint32_t unsupported;
    uint32_t transcripts;
    uint32_t states;
} stream_stats_t;
static stream_stats_t stats;
static char *split_payload;
static char split_id[64];
static size_t split_length;
static unsigned split_total, split_next;
static uint32_t split_generation;
static int64_t split_started_us;

static uint32_t count_result(uint32_t message_generation, uint32_t *counter)
{
    portENTER_CRITICAL(&stream_lock);
    uint32_t count = generation == message_generation ? ++*counter : 0;
    portEXIT_CRITICAL(&stream_lock);
    return count;
}

static const char *event_name(cJSON *node)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(node, "object");
    if (!cJSON_IsString(item)) return "<missing>";
    size_t length = strlen(item->valuestring);
    if (!length || length > 63) return "<unsupported>";
    for (const unsigned char *p = (const unsigned char *)item->valuestring; *p; ++p) {
        if (!isalnum(*p) && *p != '.' && *p != '_' && *p != '-') return "<unsupported>";
    }
    return item->valuestring;
}

static void log_json_shape(cJSON *node)
{
    /* Report envelope structure without transcript values or arbitrary strings. */
    ESP_LOGI(TAG, "JSON envelope: object=%s message=%d data=%d content=%d "
             "text=%d type=%d array=%d", event_name(node),
             cJSON_HasObjectItem(node, "message"), cJSON_HasObjectItem(node, "data"),
             cJSON_HasObjectItem(node, "content"), cJSON_HasObjectItem(node, "text"),
             cJSON_HasObjectItem(node, "type"), cJSON_IsArray(node));
}

static void reset_split(void)
{
    heap_caps_free(split_payload);
    split_payload = NULL;
    split_length = 0;
    split_next = split_total = 0;
}

static bool extract_text(cJSON *node, char *out, size_t capacity,
                          bool *append, unsigned depth)
{
    if (!node || depth > 5) return false;
    if (cJSON_IsString(node)) {
        const char *text = node->valuestring;
        while (isspace((unsigned char)*text)) ++text;
        if (*text == '{' || *text == '[') {
            cJSON *nested = cJSON_Parse(text);
            bool found = extract_text(nested, out, capacity, append, depth + 1);
            cJSON_Delete(nested);
            return found;
        }
        if (!*text) return false;
        utf8_text_update(out, capacity, node->valuestring, false);
        return true;
    }
    if (cJSON_IsArray(node)) {
        for (cJSON *item = node->child; item; item = item->next) {
            if (extract_text(item, out, capacity, append, depth + 1)) return true;
        }
        return false;
    }
    if (!cJSON_IsObject(node)) return false;
    static const char *keys[] = {"text", "transcript", "delta", "content", "message", "data", "payload"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        cJSON *item = cJSON_GetObjectItemCaseSensitive(node, keys[i]);
        if (i < 3 && cJSON_IsString(item) && item->valuestring[0]) {
            utf8_text_update(out, capacity, item->valuestring, false);
            if (i == 2) *append = true;
            return true;
        }
        if (extract_text(item, out, capacity, append, depth + 1)) {
            if (!strcmp(keys[i], "delta")) *append = true;
            return true;
        }
    }
    return false;
}

static bool extract_state(cJSON *node, char *out, size_t capacity, unsigned depth)
{
    if (!node || depth > 5) return false;
    if (cJSON_IsString(node)) {
        cJSON *nested = cJSON_Parse(node->valuestring);
        bool found = extract_state(nested, out, capacity, depth + 1);
        cJSON_Delete(nested);
        return found;
    }
    if (!cJSON_IsObject(node) && !cJSON_IsArray(node)) return false;
    cJSON *state = cJSON_GetObjectItemCaseSensitive(node, "state");
    if (cJSON_IsString(state)) {
        utf8_text_update(out, capacity, state->valuestring, false);
        return true;
    }
    for (cJSON *item = node->child; item; item = item->next) {
        if (extract_state(item, out, capacity, depth + 1)) return true;
    }
    return false;
}

static void dispatch_json(cJSON *node, uint32_t message_generation, unsigned depth)
{
    if (!node || depth > 5) return;
    if (cJSON_IsString(node)) {
        cJSON *nested = cJSON_Parse(node->valuestring);
        dispatch_json(nested, message_generation, depth + 1);
        cJSON_Delete(nested);
        return;
    }
    if (cJSON_IsArray(node)) {
        for (cJSON *item = node->child; item; item = item->next) {
            dispatch_json(item, message_generation, depth + 1);
        }
        return;
    }
    if (!cJSON_IsObject(node)) return;
    cJSON *object = cJSON_GetObjectItemCaseSensitive(node, "object");
    if (!cJSON_IsString(object)) {
        static const char *wrappers[] = {"message", "data", "content", "payload"};
        for (size_t i = 0; i < sizeof(wrappers) / sizeof(wrappers[0]); ++i) {
            cJSON *wrapped = cJSON_GetObjectItemCaseSensitive(node, wrappers[i]);
            if (wrapped) dispatch_json(wrapped, message_generation, depth + 1);
        }
        return;
    }
    bool user = !strcmp(object->valuestring, "user.transcription");
    bool assistant = !strcmp(object->valuestring, "assistant.transcription");
    if (user || assistant) {
        char text[APP_TRANSCRIPT_CAPACITY] = {0};
        bool append = false;
        if (!extract_text(node, text, sizeof(text), &append, 0)) {
            ESP_LOGW(TAG, "Transcription event has no supported text field: role=%s",
                     assistant ? "assistant" : "user");
            count_result(message_generation, &stats.unsupported);
            return;
        }
        portENTER_CRITICAL(&stream_lock);
        bool current = generation == message_generation;
        if (current) {
            if (append) app_append_transcript(assistant, text);
            else app_set_transcript(assistant, text);
            ++stats.transcripts;
        }
        portEXIT_CRITICAL(&stream_lock);
        if (current) {
            ESP_LOGI(TAG, "Transcript received: role=%s bytes=%u", assistant ? "assistant" : "user",
                     (unsigned)strlen(text));
        }
    } else if (!strcmp(object->valuestring, "message.state")) {
        char state[16] = {0};
        if (extract_state(node, state, sizeof(state), 0) && (!strcmp(state, "silent") ||
            !strcmp(state, "listening") || !strcmp(state, "thinking") || !strcmp(state, "speaking"))) {
            portENTER_CRITICAL(&stream_lock);
            if (generation == message_generation) {
                app_set_agent_state(state);
                ++stats.states;
            }
            portEXIT_CRITICAL(&stream_lock);
        }
    } else {
        count_result(message_generation, &stats.unsupported);
    }
}

static void parse_json(const char *data, size_t length, uint32_t message_generation)
{
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(data, length, &end, false);
    if (root) {
        while (end < data + length && isspace((unsigned char)*end)) ++end;
        if (end == data + length || (end == data + length - 1 && !*end)) {
            uint32_t count = count_result(message_generation, &stats.json);
            if (count && count <= 3) log_json_shape(root);
            dispatch_json(root, message_generation, 0);
        } else {
            count_result(message_generation, &stats.invalid);
        }
        cJSON_Delete(root);
    } else {
        count_result(message_generation, &stats.invalid);
    }
}

static unsigned fragment_number(const char *text)
{
    if (!*text) return 0;
    for (const char *p = text; *p; ++p) {
        if (!isdigit((unsigned char)*p)) return 0;
    }
    unsigned long value = strtoul(text, NULL, 10);
    return value <= STREAM_SPLIT_MAX ? (unsigned)value : 0;
}

static void process_message(queued_message_t *message)
{
    portENTER_CRITICAL(&stream_lock);
    bool current = message->generation == generation;
    portEXIT_CRITICAL(&stream_lock);
    if (!current) return;
    char *data = message->data;
    while (isspace((unsigned char)*data)) ++data;
    if (*data == '{') {
        parse_json(data, message->length - (size_t)(data - message->data), message->generation);
        return;
    }
    char *fields[4] = {data};
    for (unsigned i = 1; i < 4; ++i) {
        char *separator = strchr(fields[i - 1], '|');
        if (!separator) {
            count_result(message->generation, &stats.invalid);
            return;
        }
        *separator = '\0';
        fields[i] = separator + 1;
    }
    unsigned index = fragment_number(fields[1]), total = fragment_number(fields[2]);
    if (!*fields[0] || strlen(fields[0]) >= sizeof(split_id) || !index || !total || index > total) {
        count_result(message->generation, &stats.invalid);
        reset_split();
        return;
    }
    if (index == 1) {
        reset_split();
        split_payload = heap_caps_malloc(STREAM_ENCODED_MAX_SIZE + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!split_payload) return;
        strcpy(split_id, fields[0]);
        split_total = total;
        split_next = 1;
        split_generation = message->generation;
        split_started_us = esp_timer_get_time();
    }
    size_t length = strlen(fields[3]);
    if (!split_payload || strcmp(split_id, fields[0]) || split_total != total ||
        split_next != index || split_generation != message->generation ||
        esp_timer_get_time() - split_started_us > 5000000 ||
        length > STREAM_ENCODED_MAX_SIZE - split_length) {
        count_result(message->generation, &stats.invalid);
        reset_split();
        return;
    }
    memcpy(split_payload + split_length, fields[3], length);
    split_length += length;
    split_payload[split_length] = '\0';
    ++split_next;
    if (index == total) {
        unsigned char *decoded = heap_caps_malloc(STREAM_MESSAGE_MAX_SIZE + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        size_t decoded_length = 0;
        if (decoded && mbedtls_base64_decode(decoded, STREAM_MESSAGE_MAX_SIZE,
                &decoded_length, (const unsigned char *)split_payload, split_length) == 0) {
            decoded[decoded_length] = '\0';
            parse_json((const char *)decoded, decoded_length, message->generation);
        } else {
            count_result(message->generation, &stats.invalid);
        }
        heap_caps_free(decoded);
        reset_split();
    }
}

static void stream_message_task(void *argument)
{
    (void)argument;
    queued_message_t *message;
    for (;;) {
        if (xQueueReceive(message_queue, &message, portMAX_DELAY) == pdTRUE) {
            process_message(message);
            heap_caps_free(message);
        }
    }
}

esp_err_t stream_messages_init(void)
{
    if (message_queue) return ESP_OK;
    message_queue = xQueueCreate(STREAM_QUEUE_DEPTH, sizeof(queued_message_t *));
    if (!message_queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(stream_message_task, "stream_message", STREAM_TASK_STACK_SIZE, NULL, 4, NULL) != pdPASS) {
        vQueueDelete(message_queue);
        message_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void stream_messages_clear(void)
{
    portENTER_CRITICAL(&stream_lock);
    ++generation;
    memset(&stats, 0, sizeof(stats));
    app_set_agent_state("");
    app_set_transcript(false, "");
    app_set_transcript(true, "");
    portEXIT_CRITICAL(&stream_lock);
    if (message_queue) {
        queued_message_t *message;
        while (xQueueReceive(message_queue, &message, 0) == pdTRUE) heap_caps_free(message);
    }
}

void stream_messages_receive(const void *data, size_t length)
{
    if (!message_queue || !data || !length || length > STREAM_MESSAGE_MAX_SIZE) {
        portENTER_CRITICAL(&stream_lock);
        ++stats.dropped;
        portEXIT_CRITICAL(&stream_lock);
        return;
    }
    queued_message_t *message = heap_caps_malloc(sizeof(*message) + length + 1,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!message) {
        portENTER_CRITICAL(&stream_lock);
        ++stats.dropped;
        portEXIT_CRITICAL(&stream_lock);
        return;
    }
    portENTER_CRITICAL(&stream_lock);
    message->generation = generation;
    portEXIT_CRITICAL(&stream_lock);
    message->length = length;
    memcpy(message->data, data, length);
    message->data[length] = '\0';
    uint32_t message_generation = message->generation;
    if (xQueueSend(message_queue, &message, 0) != pdTRUE) {
        count_result(message->generation, &stats.dropped);
        heap_caps_free(message);
        ESP_LOGW(TAG, "Dropping stream message: parser queue is full");
    } else {
        count_result(message_generation, &stats.queued);
    }
}

void stream_messages_log_stats(void)
{
    stream_stats_t snapshot;
    portENTER_CRITICAL(&stream_lock);
    snapshot = stats;
    portEXIT_CRITICAL(&stream_lock);
    ESP_LOGI(TAG, "Subtitle diagnostics: queued=%" PRIu32 " dropped=%" PRIu32
             " json=%" PRIu32 " invalid=%" PRIu32 " unsupported=%" PRIu32
             " transcripts=%" PRIu32 " states=%" PRIu32,
             snapshot.queued, snapshot.dropped, snapshot.json, snapshot.invalid,
             snapshot.unsupported, snapshot.transcripts, snapshot.states);
}
