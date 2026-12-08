#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static time_t test_time;
static time_t host_time(time_t *destination)
{
    if (destination) {
        *destination = test_time;
    }
    return test_time;
}

/* Exercise production callbacks and widgets using the real LVGL renderer. */
#define time host_time
#include "../../main/ui.c"
#undef time

static app_snapshot_t test_state;
static network_status_t test_network;
static bool test_time_ready;
static bool test_requested;
static bool test_auto_start = true;
static bool test_speaking;
static unsigned test_volume = 70;
static unsigned request_calls;
static unsigned scan_calls;
static unsigned connect_calls;
static unsigned retry_calls;
static unsigned test_ap_count = 3;
static button_cb_t hardware_callbacks[BSP_BUTTON_NUM];
static bool test_button_unavailable;
static device_power_status_t test_power = {
    .battery = DEVICE_BATTERY_AVAILABLE, .battery_percent = 78,
    .brightness = 70, .brightness_available = true,
};
static unsigned brightness_calls;
static bool brightness_failed;
static unsigned display_size = 480;
static uint16_t framebuffer[480 * 480];
static uint16_t render_buffer[480 * 32];
static const char *preview_directory;

void host_log(const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}

const char *esp_err_to_name(esp_err_t error)
{
    return error == ESP_OK ? "ESP_OK" : "ESP_FAIL";
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    const uint16_t *source = (const uint16_t *)pixels;
    for (int y = area->y1; y <= area->y2; ++y) {
        for (int x = area->x1; x <= area->x2; ++x) {
            assert(x >= 0 && x < (int)display_size && y >= 0 && y < (int)display_size);
            framebuffer[y * display_size + x] = *source++;
        }
    }
    lv_display_flush_ready(display);
}

lv_display_t *bsp_display_start(void)
{
    lv_display_t *display = lv_display_create(display_size, display_size);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, render_buffer, NULL, sizeof(render_buffer),
                            LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    return display;
}

bool bsp_display_lock(int timeout_ms) { (void)timeout_ms; return true; }
void bsp_display_unlock(void) {}

lv_display_t *stopwatch_display_start(void) { return bsp_display_start(); }
bool stopwatch_display_lock(int timeout_ms) { return bsp_display_lock(timeout_ms); }
void stopwatch_display_unlock(void) { bsp_display_unlock(); }
esp_err_t stopwatch_display_brightness_set(int percent)
{
    (void)percent;
    return ESP_OK;
}
esp_codec_dev_handle_t stopwatch_audio_codec_speaker_init(void) { return NULL; }
esp_codec_dev_handle_t stopwatch_audio_codec_microphone_init(void) { return NULL; }
i2c_master_bus_handle_t stopwatch_i2c_get_handle(void) { return NULL; }
uint8_t stopwatch_battery_i2c_addr(void) { return 0x55; }
uint32_t stopwatch_battery_i2c_speed_hz(void) { return 400000; }
esp_err_t stopwatch_iot_button_create(button_handle_t buttons[], int *count, int size)
{
    return bsp_iot_button_create(buttons, count, size);
}
esp_err_t bsp_iot_button_create(button_handle_t buttons[], int *count, int size)
{
    assert(size == BSP_BUTTON_NUM);
    if (test_button_unavailable) {
        return ESP_FAIL;
    }
    buttons[BSP_BUTTON_A] = (void *)1;
    buttons[BSP_BUTTON_B] = (void *)2;
    *count = BSP_BUTTON_NUM;
    return ESP_OK;
}

esp_err_t iot_button_register_cb(button_handle_t handle, button_event_t event,
                                void *args, button_cb_t callback, void *user_data)
{
    (void)args;
    assert(event == BUTTON_PRESS_DOWN);
    hardware_callbacks[(uintptr_t)handle - 1] = callback;
    (void)user_data;
    return ESP_OK;
}

esp_err_t iot_button_delete(button_handle_t button) { (void)button; return ESP_OK; }
void network_get_status(network_status_t *status) { *status = test_network; }
bool network_is_connected(void) { return test_network.connection == NETWORK_CONNECTED; }
bool network_time_ready(void) { return test_time_ready; }

esp_err_t network_scan_start(void)
{
    scan_calls++;
    return ESP_OK;
}

size_t network_get_scan_results(network_ap_t *results, size_t capacity)
{
    const network_ap_t samples[] = {
        {.ssid = "Mosaico Studio", .rssi = -42, .secure = true},
        {.ssid = "Workshop Guest", .rssi = -58, .secure = false},
        {.ssid = "Home Network", .rssi = -72, .secure = true},
    };
    assert(capacity >= test_ap_count);
    for (unsigned i = 0; i < test_ap_count; ++i) {
        results[i] = samples[i % 3];
    }
    return test_ap_count;
}

esp_err_t network_connect(const char *ssid, const char *password)
{
    assert(ssid[0]);
    assert(!password[0] || strlen(password) >= 8);
    connect_calls++;
    test_network.connection = NETWORK_CONNECTING;
    return ESP_OK;
}

void app_get_snapshot(app_snapshot_t *state) { *state = test_state; }
void app_set_status(app_phase_t phase, const char *message)
{
    test_state.phase = phase;
    snprintf(test_state.message, sizeof(test_state.message), "%s", message);
}

bool session_requested(void) { return test_requested; }
bool session_auto_start_pending(void) { return test_auto_start; }
void session_request(bool start)
{
    request_calls++;
    test_auto_start = false;
    test_requested = start;
    test_state.phase = start ? APP_STARTING : APP_STOPPING;
}

esp_err_t bot_station_retry_pairing(void) { retry_calls++; return ESP_OK; }
unsigned media_get_volume(void) { return test_volume; }
void media_set_volume(unsigned volume) { assert(volume <= 100); test_volume = volume; }
bool media_is_speaking(void) { return test_speaking; }
void device_power_get_status(device_power_status_t *status) { *status = test_power; }
esp_err_t device_power_set_brightness(unsigned percent)
{
    assert(percent >= DEVICE_BRIGHTNESS_MIN && percent <= 100);
    brightness_calls++;
    if (brightness_failed) {
        return ESP_FAIL;
    }
    test_power.brightness = percent;
    test_power.brightness_available = true;
    return ESP_OK;
}

static bool visible(lv_obj_t *object)
{
    return !lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *find_button(lv_obj_t *parent, const char *caption)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t *child = lv_obj_get_child(parent, (int)i);
        if (lv_obj_check_type(child, &lv_button_class)) {
            lv_obj_t *text = lv_obj_get_child(child, 0);
            if (text && lv_obj_check_type(text, &lv_label_class) &&
                !strcmp(lv_label_get_text(text), caption)) {
                return child;
            }
        }
        lv_obj_t *found = find_button(child, caption);
        if (found) {
            return found;
        }
    }
    return NULL;
}

static void step(unsigned milliseconds)
{
    lv_tick_inc(milliseconds);
    refresh(NULL);
    lv_timer_handler();
    lv_obj_update_layout(lv_screen_active());
    lv_refr_now(NULL);
}

static void snapshot(const char *name)
{
    step(100);
    step(300);
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    printf("%s: LVGL free=%zu largest=%zu\n", name, memory.free_size, memory.free_biggest_size);
    fflush(stdout);
    if (!preview_directory) {
        return;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.ppm", preview_directory, name);
    FILE *output = fopen(path, "wb");
    assert(output);
    fprintf(output, "P6\n%u %u\n255\n", display_size, display_size);
    for (unsigned i = 0; i < display_size * display_size; ++i) {
        uint16_t pixel = framebuffer[i];
        if (display_size == 466) {
            int x = (int)(i % display_size) - 233;
            int y = (int)(i / display_size) - 233;
            if (x * x + y * y > 233 * 233) pixel = 0;
        }
        const unsigned char rgb[] = {
            (unsigned char)(((pixel >> 11) & 31) * 255 / 31),
            (unsigned char)(((pixel >> 5) & 63) * 255 / 63),
            (unsigned char)((pixel & 31) * 255 / 31),
        };
        fwrite(rgb, 1, 3, output);
    }
    assert(!fclose(output));
}

static void press_key_a(void)
{
    hardware_callbacks[BSP_BUTTON_A]((void *)1, NULL);
    step(100);
}

static void press_key_b(void)
{
    hardware_callbacks[BSP_BUTTON_B]((void *)2, NULL);
    step(100);
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[2], "--round")) display_size = 466;
    test_button_unavailable = argc > 1 && !strcmp(argv[1], "--button-unavailable");
    if (test_button_unavailable) {
        lv_init();
        assert(ui_init() == ESP_OK);
        assert(!hardware_callbacks[BSP_BUTTON_A] && !hardware_callbacks[BSP_BUTTON_B]);
        assert(strstr(lv_label_get_text(battery_label), "78%"));
        assert(visible(volume_button));
        lv_deinit();
        puts("PASS: button initialization failure preserves the screen UI.");
        return 0;
    }
    preview_directory = argc > 1 ? argv[1] : NULL;
    lv_init();
    test_state.phase = APP_WAITING_FOR_WIFI;
    assert(ui_init() == ESP_OK);
    assert(strstr(lv_label_get_text(battery_label), "78%"));
    assert(lv_obj_get_style_text_font(battery_label, 0) == &lv_font_montserrat_28);
    step(100);
    assert(!visible(action));
    assert(!strcmp(lv_label_get_text(clock_label), "--:--"));
    press_key_a();
    assert(test_volume == 75);
    press_key_b();
    assert(test_volume == 70);
    assert(!visible(wifi_page) && scan_calls == 0);
    assert(!request_calls);
    ui_show_wifi_settings();
    assert(visible(wifi_page) && scan_calls == 1);
    close_wifi(NULL);

    test_network.connection = NETWORK_CONNECTED;
    strcpy(test_network.ssid, "Mosaico Studio");
    test_time_ready = true;
    /* 2026-10-29 06:08:32 UTC -> 14:08:32 Beijing. */
    test_time = 1793254112;
    test_state.phase = APP_WAITING_FOR_BINDING;
    strcpy(test_state.pair_code, "682419");
    step(100);
    assert(!strcmp(lv_label_get_text(clock_label), "14:08"));
    assert(!visible(seconds_label));
    assert(visible(pair_code_label) && !visible(action));
    assert(!strcmp(lv_label_get_text(pair_code_label), "682419"));
    assert(visible(conversation_status_label));
    assert(!strcmp(lv_label_get_text(conversation_status_label), "Pairing code"));
    assert(!strcmp(lv_label_get_text(conversation_hint),
                   "Open botstation.agora.io\n"
                   "Create a bot, then pair this code"));
    assert(!visible(volume_button));
    snapshot("pairing");
    assert(!request_calls);

    test_state.pair_code[0] = 0;
    test_state.pairing_ready = true;
    test_state.phase = APP_PAIRED;
    step(100);
    assert(visible(volume_button));
    assert(lv_obj_has_state(action, LV_STATE_DISABLED));
    assert(!strcmp(lv_label_get_text(action_label), "Connecting..."));
    assert(!request_calls);
    snapshot("connecting");

    test_auto_start = false;
    test_requested = true;
    test_state.phase = APP_RUNNING;
    strcpy(test_state.agent_state, "listening");
    strcpy(test_state.message, "Conversation connected");
    step(100);
    assert(bulb_state == BULB_LISTENING && bulb_color == COLOR_GREEN);
    assert(!lv_obj_has_state(action, LV_STATE_DISABLED));
    lv_area_t bounds;
    lv_obj_get_coords(conversation_indicator, &bounds);
    assert(bounds.x1 + bounds.x2 + 1 == (int)display_size);
    assert(bounds.y1 + bounds.y2 + 1 == (int)display_size);
    assert(lv_obj_get_y(action) > bounds.y2);
    assert(!visible(hero_heading));
    assert(!visible(conversation_status_label));
    assert(!visible(conversation_hint));
    if (display_size == 466) {
        lv_obj_t *controls[] = {action, volume_button, wifi_status_button, battery_label};
        for (size_t c = 0; c < sizeof(controls) / sizeof(controls[0]); ++c) {
            lv_area_t a;
            lv_obj_get_coords(controls[c], &a);
            for (unsigned corner = 0; corner < 4; ++corner) {
                int x = ((corner & 1) ? a.x2 : a.x1) - 233;
                int y = ((corner & 2) ? a.y2 : a.y1) - 233;
                if (x*x+y*y >= 233*233) fprintf(stderr,"control=%zu corner=%u bounds=%d,%d,%d,%d\n", c, corner, a.x1,a.y1,a.x2,a.y2);
                assert(x * x + y * y < 233 * 233);
            }
        }
    }
    snapshot("listening");

    strcpy(test_state.user_transcript, "Hello, can you hear me?");
    test_state.transcript_assistant = false;
    step(100);
    assert(visible(subtitle_overlay) && visible(conversation_indicator));
    assert(!strcmp(lv_label_get_text(subtitle_label), test_state.user_transcript));
    assert(lv_obj_get_style_bg_opa(subtitle_overlay, 0) == LV_OPA_TRANSP);
    assert(lv_obj_get_style_bg_opa(subtitle_label, 0) == LV_OPA_TRANSP);
    assert(lv_obj_get_style_text_align(subtitle_label, 0) == LV_TEXT_ALIGN_CENTER);
    assert(lv_obj_get_style_text_font(subtitle_label, 0) == &subtitle_font_20);
    lv_font_glyph_dsc_t glyph;
    assert(subtitle_font_20.get_glyph_dsc(&subtitle_font_20, &glyph, 0x5174, 0));
    assert(subtitle_font_20.get_glyph_dsc(&subtitle_font_20, &glyph, 0x89c1, 0));
    assert(subtitle_font_20.get_glyph_dsc(&subtitle_font_20, &glyph, 0xff01, 0));
    lv_obj_get_coords(subtitle_overlay, &bounds);
    assert(bounds.x1 + bounds.x2 + 1 == (int)display_size);
    assert(bounds.y1 + bounds.y2 + 1 == (int)display_size);
    strcpy(test_state.assistant_transcript,
           "\xe4\xbd\xa0\xe5\xa5\xbd\xef\xbc\x8c\xe5\xbe\x88\xe9\xab\x98\xe5\x85\xb4\xe8\xa7\x81\xe5\x88\xb0\xe4\xbd\xa0\xef\xbc\x81\n"
           "I can hear you. How can I help?");
    test_state.transcript_assistant = true;
    step(100);
    assert(!strcmp(lv_label_get_text(subtitle_label), test_state.assistant_transcript));
    snapshot("subtitles");
    memset(test_state.assistant_transcript, 'a', sizeof(test_state.assistant_transcript) - 1);
    test_state.assistant_transcript[sizeof(test_state.assistant_transcript) - 1] = '\0';
    step(100);
    assert(lv_obj_get_height(subtitle_label) > lv_obj_get_height(subtitle_overlay));
    lv_area_t subtitle_bounds;
    lv_obj_get_coords(subtitle_label, &subtitle_bounds);
    assert(subtitle_bounds.y2 == bounds.y2);
    test_state.phase = APP_IDLE;
    step(100);
    assert(!visible(subtitle_overlay));
    test_state.phase = APP_RUNNING;
    test_state.user_transcript[0] = test_state.assistant_transcript[0] = '\0';
    step(100);
    assert(!visible(subtitle_overlay));

    lv_obj_send_event(volume_button, LV_EVENT_CLICKED, NULL);
    assert(visible(volume_sheet));
    assert(lv_slider_get_value(volume_slider) == 70);
    for (int percent = 47; percent <= 49; ++percent) {
        lv_slider_set_value(volume_slider, percent, LV_ANIM_OFF);
        lv_obj_send_event(volume_slider, LV_EVENT_VALUE_CHANGED, NULL);
    }
    assert(test_volume == 70);
    step(100);
    assert(test_volume == 49);
    lv_slider_set_value(volume_slider, 10, LV_ANIM_OFF);
    lv_obj_send_event(volume_slider, LV_EVENT_RELEASED, NULL);
    assert(test_volume == 10);
    lv_obj_send_event(find_button(volume_sheet, "Loud"), LV_EVENT_CLICKED, NULL);
    assert(test_volume == 100);
    lv_obj_send_event(find_button(volume_sheet, "Quiet"), LV_EVENT_CLICKED, NULL);
    assert(test_volume == 30);
    lv_obj_send_event(find_button(volume_sheet, "Normal"), LV_EVENT_CLICKED, NULL);
    assert(test_volume == 70);
    assert(request_calls == 0);
    snapshot("volume");
    lv_obj_send_event(find_button(volume_sheet, "Done"), LV_EVENT_CLICKED, NULL);
    assert(!visible(volume_sheet));
    lv_obj_send_event(volume_button, LV_EVENT_CLICKED, NULL);
    lv_obj_send_event(volume_sheet, LV_EVENT_CLICKED, NULL);
    assert(!visible(volume_sheet));

    test_power.battery_percent = 0;
    step(100);
    assert(strstr(lv_label_get_text(battery_label), "0%"));
    test_power.battery_percent = 18;
    snapshot("battery-low");
    assert(lv_color_eq(lv_obj_get_style_text_color(battery_label, 0), lv_color_hex(COLOR_RED)));
    test_power.battery_percent = 64;
    test_power.charging = true;
    snapshot("battery-charging");
    assert(strstr(lv_label_get_text(battery_status_label), "Charging"));
    assert(visible(battery_status_label));
    test_power.charging = false;
    test_power.battery_percent = 100;
    test_power.full = true;
    step(100);
    assert(strstr(lv_label_get_text(battery_status_label), "Full"));
    test_power.full = false;
    test_power.battery = DEVICE_BATTERY_UNAVAILABLE;
    snapshot("battery-unavailable");
    assert(strstr(lv_label_get_text(battery_label), "--"));
    assert(!strchr(lv_label_get_text(battery_label), '%'));
    assert(display_size == 466 ? strstr(lv_label_get_text(battery_status_label), "Battery") != NULL :
           !strcmp(lv_label_get_text(battery_status_label), "Battery unavailable"));
    test_power.battery = DEVICE_BATTERY_ABSENT;
    step(100);
    assert(!strcmp(lv_label_get_text(battery_status_label), "No battery"));
    test_power.battery = DEVICE_BATTERY_AVAILABLE;
    test_power.battery_percent = 78;

    strcpy(test_state.agent_state, "thinking");
    step(100);
    assert(bulb_color == COLOR_YELLOW);
    assert(!visible(conversation_hint));
    snapshot("thinking");
    strcpy(test_state.agent_state, "speaking");
    step(100);
    assert(bulb_color == COLOR_ORANGE);
    assert(!visible(conversation_status_label));
    assert(!visible(conversation_hint));
    snapshot("speaking");
    strcpy(test_state.agent_state, "listening");
    test_speaking = true;
    step(100);
    assert(bulb_state == BULB_SPEAKING);
    assert(!visible(conversation_hint));
    test_speaking = false;

    lv_obj_send_event(conversation_indicator, LV_EVENT_CLICKED, NULL);
    assert(!visible(details_page));
    strcpy(test_state.user_transcript, "What can we build together today?");
    strcpy(test_state.assistant_transcript, "Let's turn your next idea into something real.");
    snapshot("conversation");
    assert(!strcmp(lv_label_get_text(user_message), test_state.user_transcript));
    close_details(NULL);

    lv_obj_send_event(volume_button, LV_EVENT_CLICKED, NULL);
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(!test_requested && test_state.phase == APP_STOPPING && request_calls == 1);
    assert(visible(volume_sheet));
    close_volume(NULL);
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(request_calls == 1);
    test_state.phase = APP_IDLE;
    snapshot("stopped");
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(test_requested && test_state.phase == APP_STARTING && request_calls == 2);
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(request_calls == 2);
    test_state.phase = APP_RUNNING;
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(!test_requested && request_calls == 3);
    test_state.phase = APP_ERROR;
    strcpy(test_state.message, "Connection failed. Press Retry to reconnect.");
    snapshot("error");
    assert(bulb_color == COLOR_RED);
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(test_requested && request_calls == 4);

    test_state.phase = APP_RUNNING;
    test_network.scan_generation++;
    ui_show_wifi_settings();
    step(100);
    assert(visible(wifi_page));
    snapshot("wifi");
    close_wifi(NULL);
    step(100);
    assert(!visible(wifi_page));
    ui_show_wifi_settings();
    step(100);
    lv_obj_send_event(lv_obj_get_child(ap_list, 0), LV_EVENT_CLICKED, NULL);
    assert(visible(password_page));
    /* A lost touch/focus event must not turn BUTTON_NONE into a map index. */
    lv_buttonmatrix_set_selected_button(password_keypad_matrix,
                                        LV_BUTTONMATRIX_BUTTON_NONE);
    lv_obj_send_event(password_keypad_matrix, LV_EVENT_CLICKED, NULL);
    assert(password_pending_key == -1);
    /* Exercise every key, mode switching, multi-tap cycling, and a full
     * textarea without relying on a physical touch device. */
    lv_textarea_set_text(password_input, "");
    for (unsigned key = 0; key < PASSWORD_KEY_BUTTON_COUNT; ++key) {
        lv_buttonmatrix_set_selected_button(password_keypad_matrix, key);
        lv_obj_send_event(password_keypad_matrix, LV_EVENT_CLICKED, NULL);
    }
    lv_buttonmatrix_set_selected_button(password_keypad_matrix, 1);
    lv_obj_send_event(password_keypad_matrix, LV_EVENT_CLICKED, NULL);
    lv_obj_send_event(password_keypad_matrix, LV_EVENT_CLICKED, NULL);
    char full_password[64];
    memset(full_password, 'x', sizeof(full_password) - 1);
    full_password[sizeof(full_password) - 1] = '\0';
    lv_textarea_set_text(password_input, full_password);
    lv_obj_send_event(password_keypad_matrix, LV_EVENT_CLICKED, NULL);
    lv_textarea_set_text(password_input, "short");
    connect_selected();
    assert(!connect_calls && visible(password_page));
    snapshot("password");
    lv_textarea_set_text(password_input, "test-password");
    connect_selected();
    assert(connect_calls == 1 && !lv_textarea_get_text(password_input)[0]);
    test_network.connection = NETWORK_CONNECTED;
    step(100);
    assert(!visible(wifi_page) && !visible(password_page));
    assert(!wifi_connect_pending);

    /* A network page opened for inspection stays open after a successful scan. */
    ui_show_wifi_settings();
    test_network.scan_generation++;
    test_ap_count = NETWORK_MAX_APS;
    step(100);
    assert(visible(wifi_page));
    assert(lv_obj_get_child_count(ap_list) == NETWORK_MAX_APS);
    lv_obj_scroll_to_y(ap_list, 900, LV_ANIM_OFF);
    step(100);
    for (unsigned i = 0; i < 5; ++i) {
        test_network.scan_generation++;
        step(100);
    }
    close_wifi(NULL);
    test_network.connection = NETWORK_FAILED;
    step(100);
    assert(visible(wifi_page) && !visible(action));
    test_network.connection = NETWORK_CONNECTED;
    close_wifi(NULL);
    /* An open AP starts connecting without showing the password page. */
    ui_show_wifi_settings();
    step(100);
    lv_obj_send_event(lv_obj_get_child(ap_list, 1), LV_EVENT_CLICKED, NULL);
    assert(connect_calls == 2 && !visible(password_page));
    test_network.connection = NETWORK_CONNECTED;
    step(100);
    test_state.pairing_ready = false;
    test_state.phase = APP_ERROR;
    lv_obj_send_event(action, LV_EVENT_CLICKED, NULL);
    assert(retry_calls == 1);

    test_time = 1793289600; /* 2026-10-29 16:00:00 UTC -> next day in Beijing. */
    step(100);
    assert(!strcmp(lv_label_get_text(clock_label), "00:00"));

    /* Refresh for several minutes, including every animated color. */
    test_state.pairing_ready = true;
    test_state.phase = APP_RUNNING;
    for (unsigned i = 0; i < 2400; ++i) {
        strcpy(test_state.agent_state, i % 2 ? "thinking" : "speaking");
        test_time++;
        step(100);
    }
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    printf("PASS: real LVGL rendering, pairing/auto-start, centered bulb/colors, volume keys, "
           "brightness, battery states, Wi-Fi/password flow, messages and long rendering loop.\n");
    printf("LVGL pool: %zu bytes free of %zu (peak used %zu).\n",
           memory.free_size, memory.total_size, memory.max_used);
    lv_deinit();
    return 0;
}
