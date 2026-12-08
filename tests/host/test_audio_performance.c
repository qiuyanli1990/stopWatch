#include <assert.h>
#include <limits.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include "pcm_pair.h"
/* Include the production logger to exercise its hook and USB retry loop. */
#include "../../main/usb_console.c"

static vprintf_like_t installed_vprintf;
static void (*created_task)(void *);
static unsigned uart_calls;
static bool task_create_succeeds = true;
static bool usb_ready = true;
static char usb_output[64];
static size_t usb_output_count;
static unsigned usb_data_writes;
static unsigned usb_banners;
static unsigned worker_iterations;
static unsigned critical_depth;
static jmp_buf worker_done;

static int mock_uart_vprintf(const char *format, va_list args)
{
    (void)format;
    (void)args;
    ++uart_calls;
    return 0;
}

vprintf_like_t esp_log_set_vprintf(vprintf_like_t callback)
{
    vprintf_like_t previous = installed_vprintf;
    installed_vprintf = callback;
    return previous;
}

void host_log(const char *tag, const char *format, ...)
{
    (void)tag;
    va_list args;
    va_start(args, format);
    installed_vprintf(format, args);
    va_end(args);
}

static int emit_log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = installed_vprintf(format, args);
    va_end(args);
    return result;
}

void host_enter_critical(portMUX_TYPE *lock)
{
    (void)lock;
    assert(critical_depth++ == 0);
}

void host_exit_critical(portMUX_TYPE *lock)
{
    (void)lock;
    assert(critical_depth-- == 1);
}

int xTaskCreate(void (*body)(void *), const char *name, unsigned stack,
                void *argument, unsigned priority, void *handle)
{
    (void)argument;
    (void)handle;
    assert(strcmp(name, "usb_log") == 0 && stack == 3072 && priority == 2);
    created_task = body;
    return task_create_succeeds ? pdPASS : 0;
}

uint32_t esp_random(void) { return 0x12345678; }
esp_reset_reason_t esp_reset_reason(void) { return ESP_RST_POWERON; }
int64_t esp_timer_get_time(void) { return worker_iterations * 10000LL; }
bool tud_cdc_n_ready(uint8_t interface) { assert(interface == 0); return usb_ready; }
uint32_t tud_cdc_n_write_available(uint8_t interface) { assert(interface == 0); return 512; }
uint32_t tud_cdc_n_write_flush(uint8_t interface) { assert(interface == 0); return 0; }

uint32_t tud_cdc_n_write(uint8_t interface, const void *buffer, uint32_t length)
{
    assert(interface == 0 && critical_depth == 0);
    if (length >= 5 && memcmp(buffer, "\r\n---", 5) == 0) {
        ++usb_banners;
        return length;
    }
    ++usb_data_writes;
    if (usb_data_writes == 2) {
        return 0;
    }
    uint32_t written = length < 2 ? length : 2;
    assert(usb_output_count + written <= sizeof(usb_output));
    memcpy(usb_output + usb_output_count, buffer, written);
    usb_output_count += written;
    return written;
}

void vTaskDelay(uint32_t ticks)
{
    assert(ticks == 10 && critical_depth == 0);
    ++worker_iterations;
    if (worker_iterations == 1) {
        cache_log("XYZ", 3);
    } else if (worker_iterations == 2) {
        usb_ready = false;
    } else if (worker_iterations == 3) {
        usb_ready = true;
    } else if (worker_iterations == 15) {
        longjmp(worker_done, 1);
    }
}

static void test_logger(void)
{
    installed_vprintf = mock_uart_vprintf;
    usb_console_init();
    assert(installed_vprintf == usb_log_vprintf && created_task != NULL && uart_calls == 0);
    log_ring = (byte_ring_t){.data = log_cache, .capacity = sizeof(log_cache)};
    assert(emit_log("frame=%d %s", 20, "ok") == 11);
    char output[512];
    assert(byte_ring_read(&log_ring, output, sizeof(output)) == 11);
    assert(memcmp(output, "frame=20 ok", 11) == 0);
    char long_line[701];
    memset(long_line, 'q', sizeof(long_line) - 1);
    long_line[700] = '\0';
    assert(emit_log("%s", long_line) == 700);
    assert(byte_ring_read(&log_ring, output, sizeof(output)) == 511);
    assert(memcmp(output, long_line, 511) == 0 && uart_calls == 0);

    cache_log("abcdef", 6);
    atomic_store(&banner_pending, false);
    if (setjmp(worker_done) == 0) {
        created_task(NULL);
    }
    assert(usb_output_count == 9 && memcmp(usb_output, "abcdefXYZ", 9) == 0);
    assert(log_ring.count == 0 && usb_banners == 1 && uart_calls == 0);

    installed_vprintf = mock_uart_vprintf;
    task_create_succeeds = false;
    usb_console_init();
    assert(installed_vprintf == mock_uart_vprintf && uart_calls == 1);
}

static void test_ring_wrap_and_overflow(void)
{
    char storage[17];
    char expected[17];
    size_t count = 0;
    byte_ring_t ring = {.data = storage, .capacity = sizeof(storage)};
    uint32_t random = 7;
    for (unsigned step = 0; step < 10000; ++step) {
        random = random * 1664525U + 1013904223U;
        size_t length = (random >> 8) % 49;
        if (random & 1) {
            char input[49];
            memset(input, (int)(step % 251), sizeof(input));
            byte_ring_write(&ring, input, length);
            for (size_t i = 0; i < length; ++i) {
                if (count == sizeof(expected)) {
                    memmove(expected, expected + 1, --count);
                }
                expected[count++] = input[i];
            }
        } else {
            char output[49];
            size_t wanted = length < count ? length : count;
            assert(byte_ring_read(&ring, output, length) == wanted);
            assert(memcmp(output, expected, wanted) == 0);
            count -= wanted;
            memmove(expected, expected + wanted, count);
        }
        assert(ring.count == count && ring.head < sizeof(storage) && ring.tail < sizeof(storage));
    }
}

static void test_mic_reference_samples(void)
{
    int16_t mic[320];
    int16_t reference[320] = {0};
    int16_t output[640];
    for (size_t i = 0; i < 320; ++i) {
        mic[i] = i & 1 ? INT16_MIN : INT16_MAX;
    }
    assert(!pcm_pair_interleave(output, mic, reference, 320));
    reference[0] = INT16_MIN;
    reference[319] = INT16_MAX;
    assert(pcm_pair_interleave(output, mic, reference, 320));
    for (size_t i = 0; i < 320; ++i) {
        assert(output[2 * i] == mic[i] && output[2 * i + 1] == reference[i]);
    }
    assert(!pcm_pair_interleave(NULL, NULL, NULL, 0));
}

int main(void)
{
    test_ring_wrap_and_overflow();
    test_mic_reference_samples();
    test_logger();
    puts("PASS: USB-only logging, bounded cache, short writes/reconnects and bit-exact Mic/Ref packing.");
    return 0;
}
