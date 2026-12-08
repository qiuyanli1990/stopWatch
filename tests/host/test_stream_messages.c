#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include "../../main/stream_messages.c"

static queued_message_t *queued[STREAM_QUEUE_DEPTH];
static unsigned head, count, allocations, critical_depth;
static int64_t mock_time;
static char last_log[512];

void host_log(const char *tag, const char *format, ...)
{
    (void)tag;
    assert(!critical_depth);
    va_list args;
    va_start(args, format);
    vsnprintf(last_log, sizeof(last_log), format, args);
    va_end(args);
    assert(!strstr(last_log, "private transcript"));
}
void host_enter_critical(portMUX_TYPE *lock) { assert(lock); ++critical_depth; }
void host_exit_critical(portMUX_TYPE *lock) { assert(lock && critical_depth); --critical_depth; }
int64_t esp_timer_get_time(void) { return mock_time; }
void *heap_caps_malloc(size_t size, uint32_t caps)
{
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    void *memory = malloc(size);
    if (memory) ++allocations;
    return memory;
}
void heap_caps_free(void *memory)
{
    if (memory) { assert(allocations); --allocations; free(memory); }
}
QueueHandle_t xQueueCreate(unsigned depth, unsigned item_size)
{
    assert(depth == STREAM_QUEUE_DEPTH && item_size == sizeof(queued_message_t *));
    return queued;
}
void vQueueDelete(QueueHandle_t queue) { assert(queue == queued); }
int xQueueSend(QueueHandle_t queue, const void *item, uint32_t wait)
{
    assert(queue == queued && !wait && !critical_depth);
    if (count == STREAM_QUEUE_DEPTH) return pdFALSE;
    queued[(head + count++) % STREAM_QUEUE_DEPTH] = *(queued_message_t *const *)item;
    return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue, void *item, uint32_t wait)
{
    (void)wait;
    assert(queue == queued && !critical_depth);
    if (!count) return pdFALSE;
    *(queued_message_t **)item = queued[head++ % STREAM_QUEUE_DEPTH];
    --count;
    return pdTRUE;
}
int xTaskCreate(void (*body)(void *), const char *name, unsigned stack,
                void *argument, unsigned priority, TaskHandle_t *handle)
{
    assert(body == stream_message_task && !strcmp(name, "stream_message"));
    assert(stack == STREAM_TASK_STACK_SIZE && !argument && priority == 4 && !handle);
    return pdPASS;
}
static app_snapshot_t snapshot(void)
{
    app_snapshot_t state;
    app_get_snapshot(&state);
    return state;
}
static void pump(void)
{
    queued_message_t *message;
    while (xQueueReceive(message_queue, &message, 0)) {
        process_message(message);
        heap_caps_free(message);
    }
}
static void inject(const char *text)
{
    stream_messages_receive(text, strlen(text));
    pump();
}
static void test_copy_and_dispatch(void)
{
    char message[] = "{\"object\":\"user.transcription\",\"text\":\"Can you hear me?\"}";
    stream_messages_receive(message, strlen(message));
    memset(message, 'x', strlen(message));
    assert(!snapshot().user_transcript[0]);
    pump();
    assert(!strcmp(snapshot().user_transcript, "Can you hear me?"));
    assert(!snapshot().transcript_assistant);
    inject("{\"message\":{\"object\":\"assistant.transcription\",\"data\":{\"text\":\"Yes.\"}}}");
    assert(!strcmp(snapshot().assistant_transcript, "Yes.") && snapshot().transcript_assistant);
    inject("{\"data\":\"{\\\"object\\\":\\\"assistant.transcription\\\",\\\"content\\\":{\\\"text\\\":\\\"Nested text\\\"}}\"}");
    assert(!strcmp(snapshot().assistant_transcript, "Nested text"));
    inject("{\"object\":\"assistant.transcription\",\"delta\":\" added\"}");
    assert(!strcmp(snapshot().assistant_transcript, "Nested text added"));
    inject("{\"object\":\"user.transcription\",\"delta\":\"New turn\"}");
    assert(!strcmp(snapshot().user_transcript, "New turn"));
    inject("{\"object\":\"message.state\",\"data\":{\"state\":\"speaking\"}}");
    assert(!strcmp(snapshot().agent_state, "speaking"));
    inject("{\"object\":\"message.user\",\"text\":\"Not a transcript\"}");
    inject("broken JSON");
    inject("{\"object\":\"assistant.transcription\",\"text\":\"\"}");
    assert(!strcmp(snapshot().assistant_transcript, "Nested text added"));
    inject("{\"object\":\"assistant.transcription\",\"text\":\"{\\\"answer\\\":1}\"}");
    assert(!strcmp(snapshot().assistant_transcript, "{\"answer\":1}"));
    inject("{\"object\":\"assistant.transcription\",\"text\":\"reject\"}junk");
    assert(!strcmp(snapshot().assistant_transcript, "{\"answer\":1}"));
}
static void test_fragments_and_generations(void)
{
    const char *json = "{\"object\":\"assistant.transcription\",\"text\":\"\xe4\xbd\xa0\xe5\xa5\xbd\"}";
    unsigned char encoded[512];
    size_t length;
    assert(mbedtls_base64_encode(encoded, sizeof(encoded), &length,
                                 (const unsigned char *)json, strlen(json)) == 0);
    char first[600], second[600];
    snprintf(first, sizeof(first), "id|1|2|%.*s", (int)(length / 2), encoded);
    snprintf(second, sizeof(second), "id|2|2|%s", encoded + length / 2);
    stream_messages_clear();
    inject(second);
    assert(!snapshot().assistant_transcript[0]);
    inject(first);
    assert(!snapshot().assistant_transcript[0]);
    inject(second);
    assert(!strcmp(snapshot().assistant_transcript, "\xe4\xbd\xa0\xe5\xa5\xbd"));
    inject(first);
    stream_messages_clear();
    inject(second);
    assert(!snapshot().assistant_transcript[0]);
    inject(first);
    mock_time += 5000001;
    inject(second);
    assert(!snapshot().assistant_transcript[0]);
    stream_messages_receive(json, strlen(json));
    queued_message_t *old;
    assert(xQueueReceive(message_queue, &old, 0));
    stream_messages_clear();
    process_message(old);
    heap_caps_free(old);
    assert(!snapshot().assistant_transcript[0]);
}
static void test_limits_and_utf8(void)
{
    const char *json = "{\"object\":\"user.transcription\",\"text\":\"queued\"}";
    for (unsigned i = 0; i < STREAM_QUEUE_DEPTH + 1; ++i) stream_messages_receive(json, strlen(json));
    assert(count == STREAM_QUEUE_DEPTH && allocations == STREAM_QUEUE_DEPTH);
    stream_messages_receive(json, STREAM_MESSAGE_MAX_SIZE + 1);
    assert(count == STREAM_QUEUE_DEPTH && allocations == STREAM_QUEUE_DEPTH);
    stream_messages_clear();
    assert(!count && !allocations);
    char text[900];
    for (size_t i = 0; i < sizeof(text) - 3; i += 3) memcpy(text + i, "\xe4\xbd\xa0", 3);
    text[897] = '\0';
    app_set_transcript(true, text);
    app_snapshot_t state = snapshot();
    assert(strlen(state.assistant_transcript) < APP_TRANSCRIPT_CAPACITY);
    assert(strlen(state.assistant_transcript) % 3 == 0);
    app_append_transcript(true, "\xe5\xa5\xbd");
    state = snapshot();
    size_t length = strlen(state.assistant_transcript);
    assert(length % 3 == 0 && !strcmp(state.assistant_transcript + length - 3, "\xe5\xa5\xbd"));
}
static void test_diagnostics(void)
{
    stream_messages_clear();
    stream_messages_log_stats();
    assert(strstr(last_log, "queued=0 dropped=0 json=0 invalid=0 unsupported=0 transcripts=0 states=0"));
    inject("{\"object\":\"user.transcription\",\"text\":\"private transcript\"}");
    inject("{\"object\":\"message.state\",\"state\":\"listening\"}");
    inject("{\"object\":\"message.user\",\"content\":\"private transcript\"}");
    inject("bad packet");
    inject("{\"object\":\"assistant.transcription\",\"text\":\"rejected\"}junk");
    stream_messages_receive("", STREAM_MESSAGE_MAX_SIZE + 1);
    stream_messages_log_stats();
    assert(strstr(last_log, "queued=5 dropped=1 json=3 invalid=2 unsupported=1 transcripts=1 states=1"));
    const char *json = "{\"object\":\"user.transcription\",\"text\":\"stale\"}";
    stream_messages_receive(json, strlen(json));
    queued_message_t *old;
    assert(xQueueReceive(message_queue, &old, 0));
    stream_messages_clear();
    process_message(old);
    heap_caps_free(old);
    stream_messages_log_stats();
    assert(strstr(last_log, "queued=0 dropped=0 json=0 invalid=0 unsupported=0 transcripts=0 states=0"));
}
int main(void)
{
    assert(stream_messages_init() == ESP_OK);
    test_copy_and_dispatch();
    test_fragments_and_generations();
    test_limits_and_utf8();
    test_diagnostics();
    reset_split();
    stream_messages_clear();
    assert(!allocations && !critical_depth);
    puts("PASS: callback-buffer copy, role/nested/delta transcripts, ordered base64 fragments, stale-session rejection and UTF-8 limits.");
    return 0;
}
