#include "ui.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "app_state.h"
#include "board_port.h"
#include "bot_station.h"
#include "device_power.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "lvgl.h"
#include "media.h"
#include "network.h"
#include "session.h"

#define TAG "APP_UI"

LV_FONT_DECLARE(subtitle_font_20);

enum {
    COLOR_BG = 0xFFF8EF,
    COLOR_BG_END = 0xFBEBDD,
    COLOR_PANEL = 0xFFFCF7,
    COLOR_RAISED = 0xF5E4D8,
    COLOR_LINE = 0xE8D5C6,
    COLOR_TEXT = 0x514347,
    COLOR_MUTED = 0x77605B,
    COLOR_CYAN = 0x216F78,
    COLOR_GREEN = 0x2E7054,
    COLOR_YELLOW = 0x845B15,
    COLOR_ORANGE = 0x9D4E26,
    COLOR_RED = 0xA73D56,
    COLOR_MINT = 0xE1EFE2,
    COLOR_PEACH = 0xF8DFCE,
    COLOR_PINK = 0xF7DDE2,
    COLOR_BUTTER = 0xF7E9BC,
    COLOR_SKY = 0xDFEEF0,
    COLOR_DOT = 0xEFDCCB,
    COLOR_SCRIM = 0x77635E,
};

typedef enum {
    BULB_STOPPED,
    BULB_CONNECTING,
    BULB_LISTENING,
    BULB_THINKING,
    BULB_SPEAKING,
    BULB_ERROR,
} bulb_state_t;

static lv_obj_t *pair_code_label;
static lv_obj_t *action;
static lv_obj_t *action_label;
static lv_obj_t *wifi_status_button;
static lv_obj_t *wifi_connection_label;
static lv_obj_t *wifi_ssid_label;
static lv_obj_t *conversation_indicator;
static lv_obj_t *subtitle_overlay;
static lv_obj_t *subtitle_label;
static lv_obj_t *conversation_status_label;
static lv_obj_t *conversation_hint;
static lv_obj_t *hero_heading;
static lv_obj_t *clock_label;
static lv_obj_t *seconds_label;
static lv_obj_t *battery_label;
static lv_obj_t *battery_status_label;
static lv_obj_t *volume_button;
static lv_obj_t *volume_button_label;
static lv_obj_t *volume_sheet;
static lv_obj_t *volume_slider;
static lv_obj_t *volume_value;
static lv_obj_t *volume_status;
static lv_obj_t *details_page;
static lv_obj_t *details_status;
static lv_obj_t *user_message;
static lv_obj_t *assistant_message;
static lv_obj_t *wifi_page;
static lv_obj_t *password_page;
static lv_obj_t *wifi_status_label;
static lv_obj_t *password_status_label;
static lv_obj_t *scan_button;
static lv_obj_t *scan_button_label;
static lv_obj_t *ap_list;
static lv_obj_t *selected_label;
static lv_obj_t *password_input;
static lv_obj_t *password_keypad;
static lv_obj_t *password_keypad_matrix;
static network_ap_t displayed_aps[NETWORK_MAX_APS];
static network_ap_t selected_ap;
static uint32_t displayed_generation;
static bool pair_code_mode = true;
static bool wifi_connect_pending;
static bulb_state_t bulb_state = BULB_STOPPED;
static unsigned bulb_color = COLOR_MUTED;
static unsigned unmuted_volume = MEDIA_DEFAULT_SPEAKER_VOLUME;
static atomic_bool volume_up_pending;
static atomic_bool volume_down_pending;
static lv_style_t wifi_row_style;
static lv_style_t wifi_row_pressed_style;
static unsigned volume_target = MEDIA_DEFAULT_SPEAKER_VOLUME;
static bool volume_pending;
static uint32_t volume_applied_ms;

typedef enum {
    PASSWORD_KEYS_LOWER,
    PASSWORD_KEYS_UPPER,
    PASSWORD_KEYS_SYMBOLS,
    PASSWORD_KEYS_MODE_COUNT,
} password_key_mode_t;

#define PASSWORD_KEY_DIGIT_COUNT 9U
#define PASSWORD_KEY_BUTTON_COUNT 12U
#define PASSWORD_KEY_MODE_BUTTON 9U
#define PASSWORD_KEY_ZERO_BUTTON 10U
#define PASSWORD_KEY_BACKSPACE_BUTTON 11U

static password_key_mode_t password_key_mode = PASSWORD_KEYS_LOWER;
static int password_pending_key = -1;
static unsigned password_pending_index;
static uint32_t password_last_key_tick;

static const char *const password_key_maps[PASSWORD_KEYS_MODE_COUNT][PASSWORD_KEY_DIGIT_COUNT] = {
    {"1", "2abc", "3def", "4ghi", "5jkl", "6mno", "7pqrs", "8tuv", "9wxyz"},
    {"1", "2ABC", "3DEF", "4GHI", "5JKL", "6MNO", "7PQRS", "8TUV", "9WXYZ"},
    {"1!@#", "2$%^", "3&*(", "4)_-", "5+=[]", "6{};:", "7'\"", "8<>,", "9.?/"},
};

static const char *const password_key_display_maps[PASSWORD_KEYS_MODE_COUNT][17] = {
    {"1", "2\nabc", "3\ndef", "\n",
     "4\nghi", "5\njkl", "6\nmno", "\n",
     "7\npqrs", "8\ntuv", "9\nwxyz", "\n",
     "ABC", "0\nspace", LV_SYMBOL_BACKSPACE, ""},
    {"1", "2\nABC", "3\nDEF", "\n",
     "4\nGHI", "5\nJKL", "6\nMNO", "\n",
     "7\nPQRS", "8\nTUV", "9\nWXYZ", "\n",
     "SYM", "0\nspace", LV_SYMBOL_BACKSPACE, ""},
    {"1\n!@#", "2\n$%^", "3\n&*(", "\n",
     "4\n)_-", "5\n+=[]", "6\n{};:", "\n",
     "7\n'\"", "8\n<>,", "9\n.?/", "\n",
     "abc", "0\nspace", LV_SYMBOL_BACKSPACE, ""},
};

static const lv_buttonmatrix_ctrl_t password_key_ctrl_map[PASSWORD_KEY_BUTTON_COUNT] = {
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
    LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG,
};

static void start_stop(lv_event_t *event);

static void set_visible(lv_obj_t *object, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_label_text(lv_obj_t *object, const char *text)
{
    if (strcmp(lv_label_get_text(object), text) != 0) {
        lv_label_set_text(object, text);
    }
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y,
                       const lv_font_t *font, unsigned color)
{
    lv_obj_t *object = lv_label_create(parent);
    lv_label_set_text(object, text);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
    return object;
}

static lv_obj_t *centered_label(lv_obj_t *parent, const char *text, int y,
                                 const lv_font_t *font, unsigned color)
{
    lv_obj_t *object = label(parent, text, 24, y, font, color);
    lv_obj_set_width(object, 432);
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(object, LV_LABEL_LONG_MODE_DOTS);
    return object;
}

static lv_obj_t *panel(lv_obj_t *parent, int x, int y, int width, int height,
                       unsigned color, int radius)
{
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(object, radius > 0 ? 1 : 0, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    return object;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y,
                        int width, int height, unsigned color)
{
    lv_obj_t *object = lv_button_create(parent);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, width, height);
    lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
    lv_obj_set_style_text_color(object, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_border_width(object, 1, 0);
    lv_obj_set_style_border_color(object, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_radius(object, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(object, 0, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(COLOR_RAISED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(object, lv_color_hex(COLOR_LINE), LV_STATE_DISABLED);
    lv_obj_set_style_transform_width(object, 0, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(object, 0, LV_STATE_PRESSED);
    lv_obj_t *caption = lv_label_create(object);
    lv_label_set_text(caption, text);
    lv_obj_center(caption);
    return object;
}

static void refresh_power(void)
{
    device_power_status_t power;
    device_power_get_status(&power);
    char text[64];
    unsigned color = COLOR_MUTED;
    const char *status = "";
    if (power.battery == DEVICE_BATTERY_AVAILABLE) {
        const char *icon = power.battery_percent >= 90 ? LV_SYMBOL_BATTERY_FULL :
                           power.battery_percent >= 65 ? LV_SYMBOL_BATTERY_3 :
                           power.battery_percent >= 35 ? LV_SYMBOL_BATTERY_2 :
                           power.battery_percent >= 15 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
        snprintf(text, sizeof(text), "%s  %u%%", icon, power.battery_percent);
        status = power.charging ? LV_SYMBOL_CHARGE " Charging" : power.full ? "Full" : "";
        color = power.charging || power.full ? COLOR_GREEN :
                power.battery_percent <= 20 ? COLOR_RED : COLOR_TEXT;
    } else {
        snprintf(text, sizeof(text), "%s  --", LV_SYMBOL_BATTERY_EMPTY);
        status = power.battery == DEVICE_BATTERY_ABSENT ? "No battery" : "Battery unavailable";
    }
    set_label_text(battery_label, text);
    set_label_text(battery_status_label, status);
    set_visible(battery_status_label, status[0] != '\0');
    static unsigned previous_color;
    if (previous_color != color) {
        previous_color = color;
        lv_obj_set_style_text_color(battery_label, lv_color_hex(color), 0);
        lv_obj_set_style_text_color(battery_status_label, lv_color_hex(color), 0);
    }
}

static void refresh_volume_control(void)
{
    unsigned value = media_get_volume();
    char text[24];
    snprintf(text, sizeof(text), LV_SYMBOL_VOLUME_MID "  %u%%", value);
    set_label_text(volume_button_label, text);
    if (!volume_pending && !lv_obj_has_state(volume_slider, LV_STATE_PRESSED)) {
        volume_target = value;
        if ((unsigned)lv_slider_get_value(volume_slider) != value) {
            lv_slider_set_value(volume_slider, value, LV_ANIM_OFF);
        }
        snprintf(text, sizeof(text), "%u%%", value);
        set_label_text(volume_value, text);
    }
}

static void apply_volume(void)
{
    if (!volume_pending) {
        return;
    }
    volume_pending = false;
    volume_applied_ms = lv_tick_get();
    media_set_volume(volume_target);
    set_label_text(volume_status, "Adjust speaker volume");
    refresh_volume_control();
}

static void volume_changed(lv_event_t *event)
{
    volume_target = (unsigned)lv_slider_get_value(volume_slider);
    volume_pending = true;
    char text[16];
    snprintf(text, sizeof(text), "%u%%", volume_target);
    set_label_text(volume_value, text);
    if (lv_event_get_code(event) == LV_EVENT_RELEASED) {
        apply_volume();
    }
}

static void volume_preset(lv_event_t *event)
{
    volume_target = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    volume_pending = true;
    lv_slider_set_value(volume_slider, volume_target, LV_ANIM_OFF);
    apply_volume();
}

static void open_volume(lv_event_t *event)
{
    (void)event;
    refresh_volume_control();
    set_label_text(volume_status, "Adjust speaker volume");
    lv_obj_remove_flag(volume_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void close_volume(lv_event_t *event)
{
    (void)event;
    apply_volume();
    lv_obj_add_flag(volume_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void volume_scrim_clicked(lv_event_t *event)
{
    if (lv_event_get_target_obj(event) == volume_sheet) {
        close_volume(event);
    }
}

static void close_details(lv_event_t *event)
{
    (void)event;
    lv_obj_add_flag(details_page, LV_OBJ_FLAG_HIDDEN);
}

static void draw_disc(lv_layer_t *layer, int x, int y, int radius, unsigned color)
{
    lv_draw_rect_dsc_t disc;
    lv_draw_rect_dsc_init(&disc);
    disc.radius = LV_RADIUS_CIRCLE;
    disc.bg_color = lv_color_hex(color);
    lv_area_t area = {x - radius, y - radius, x + radius, y + radius};
    lv_draw_rect(layer, &disc, &area);
}

static void draw_sparkle(lv_layer_t *layer, int x, int y, int radius, unsigned color)
{
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(color);
    line.width = 2;
    line.round_start = true;
    line.round_end = true;
    line.p1 = (lv_point_precise_t){x - radius, y};
    line.p2 = (lv_point_precise_t){x + radius, y};
    lv_draw_line(layer, &line);
    line.p1 = (lv_point_precise_t){x, y - radius};
    line.p2 = (lv_point_precise_t){x, y + radius};
    lv_draw_line(layer, &line);
}

static void draw_cloud(lv_layer_t *layer, int x, int y)
{
    draw_disc(layer, x + 15, y + 16, 14, COLOR_PANEL);
    draw_disc(layer, x + 35, y + 9, 20, COLOR_PANEL);
    draw_disc(layer, x + 56, y + 17, 13, COLOR_PANEL);
    lv_draw_rect_dsc_t base;
    lv_draw_rect_dsc_init(&base);
    base.radius = 12;
    base.bg_color = lv_color_hex(COLOR_PANEL);
    lv_area_t area = {x + 9, y + 14, x + 61, y + 30};
    lv_draw_rect(layer, &base, &area);
}

static void draw_background(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target_obj(event), &bounds);
    const int x = bounds.x1;
    const int y = bounds.y1;

    /* Decorations share the partial renderer; no bitmap or extra widget pool. */
    draw_disc(layer, x - 30, y + 280, 90, COLOR_PEACH);
    draw_disc(layer, x + 499, y + 174, 70, COLOR_MINT);
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 11; ++column) {
            draw_disc(layer, x + 32 + column * 40 + (row % 2) * 12,
                       y + 142 + row * 36, 1, COLOR_DOT);
        }
    }
    draw_cloud(layer, x + 30, y + 157);
    draw_cloud(layer, x + 374, y + 287);
    draw_sparkle(layer, x + 113, y + 185, 5, COLOR_PEACH);
    draw_sparkle(layer, x + 370, y + 160, 6, COLOR_BUTTER);
    draw_sparkle(layer, x + 109, y + 314, 4, COLOR_ORANGE);
}

static void style_page(lv_obj_t *page)
{
    lv_obj_set_style_bg_color(page, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_grad_color(page, lv_color_hex(COLOR_BG_END), 0);
    lv_obj_set_style_bg_grad_dir(page, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_text_color(page, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_pad_all(page, 0, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(page, draw_background, LV_EVENT_DRAW_MAIN, NULL);
}

static void refresh_clock(void)
{
    static time_t last_second = (time_t)-1;
    const time_t now = time(NULL);
    if (now == last_second) {
        return;
    }
    last_second = now;
    if (!network_time_ready()) {
        set_label_text(clock_label, "--:--");
        set_label_text(seconds_label, "--");
        return;
    }
    /* Apply the display offset locally; TLS/JWT and SNTP keep their UTC clock. */
    time_t beijing = now + 8 * 60 * 60;
    struct tm local;
    gmtime_r(&beijing, &local);
    char text[40];
    strftime(text, sizeof(text), "%H:%M", &local);
    set_label_text(clock_label, text);
    strftime(text, sizeof(text), "%S", &local);
    set_label_text(seconds_label, text);
}

static void refresh_details(const app_snapshot_t *state)
{
    lv_obj_set_style_text_font(conversation_hint, LV_FONT_DEFAULT, 0);
    set_label_text(details_status, state->message);
    set_label_text(user_message, state->user_transcript[0] ? state->user_transcript :
                   "Your latest message will appear here.");
    set_label_text(assistant_message, state->assistant_transcript[0] ?
                   state->assistant_transcript : "Your assistant's latest reply will appear here.");
}

static void refresh_subtitle(const app_snapshot_t *state, bool connected)
{
    const char *text = state->transcript_assistant ? state->assistant_transcript :
                                                   state->user_transcript;
    bool show = connected && state->phase == APP_RUNNING && text[0];
    set_visible(subtitle_overlay, show);
    if (!show) return;
    if (strcmp(lv_label_get_text(subtitle_label), text)) {
        lv_label_set_text(subtitle_label, text);
        lv_obj_update_layout(subtitle_label);
        /* Long live transcripts keep their newest wrapped lines in view. */
        lv_obj_align(subtitle_label,
                     lv_obj_get_height(subtitle_label) > lv_obj_get_height(subtitle_overlay) ?
                     LV_ALIGN_BOTTOM_MID : LV_ALIGN_CENTER, 0, 0);
    }
    lv_obj_set_style_text_color(subtitle_label,
                                lv_color_hex(state->transcript_assistant ? COLOR_TEXT : COLOR_CYAN), 0);
}

static void show_wifi_page(bool scan)
{
    close_volume(NULL);
    lv_obj_add_flag(details_page, LV_OBJ_FLAG_HIDDEN);
    lv_textarea_set_text(password_input, "");
    password_key_mode = PASSWORD_KEYS_LOWER;
    password_pending_key = -1;
    password_last_key_tick = 0;
    lv_obj_add_flag(password_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(wifi_page, LV_OBJ_FLAG_HIDDEN);
    if (scan) {
        network_scan_start();
    }
}

static void update_password_key_labels(void)
{
    if ((unsigned)password_key_mode >= PASSWORD_KEYS_MODE_COUNT) {
        password_key_mode = PASSWORD_KEYS_LOWER;
    }
    lv_buttonmatrix_set_map(password_keypad_matrix,
                            password_key_display_maps[password_key_mode]);
    lv_buttonmatrix_set_ctrl_map(password_keypad_matrix, password_key_ctrl_map);
}

static void password_key_pressed(lv_event_t *event)
{
    lv_obj_t *matrix = lv_event_get_target_obj(event);
    unsigned key = lv_buttonmatrix_get_selected_button(matrix);

    /* A click can arrive after the touch point has left the matrix. Never use
     * LV_BUTTONMATRIX_BUTTON_NONE as an index into the password key maps. */
    if (key == LV_BUTTONMATRIX_BUTTON_NONE || key >= PASSWORD_KEY_BUTTON_COUNT) {
        password_pending_key = -1;
        return;
    }
    if ((unsigned)password_key_mode >= PASSWORD_KEYS_MODE_COUNT) {
        password_key_mode = PASSWORD_KEYS_LOWER;
    }

    if (key == PASSWORD_KEY_MODE_BUTTON) {
        password_pending_key = -1;
        password_key_mode = (password_key_mode + 1) % PASSWORD_KEYS_MODE_COUNT;
        update_password_key_labels();
        return;
    }
    if (key == PASSWORD_KEY_BACKSPACE_BUTTON) {
        password_pending_key = -1;
        lv_textarea_set_cursor_pos(password_input, LV_TEXTAREA_CURSOR_LAST);
        lv_textarea_delete_char(password_input);
        return;
    }

    if (key >= PASSWORD_KEY_DIGIT_COUNT && key != PASSWORD_KEY_ZERO_BUTTON) {
        password_pending_key = -1;
        return;
    }
    const char *options = key == PASSWORD_KEY_ZERO_BUTTON ? "0 " :
                          password_key_maps[password_key_mode][key];
    size_t option_count = strlen(options);
    if (option_count == 0) {
        password_pending_key = -1;
        return;
    }
    lv_textarea_set_cursor_pos(password_input, LV_TEXTAREA_CURSOR_LAST);
    bool cycle = password_pending_key == (int)key &&
                 lv_tick_elaps(password_last_key_tick) < 900;
    if (cycle) {
        lv_textarea_delete_char(password_input);
        password_pending_index = (password_pending_index + 1) % option_count;
    } else {
        password_pending_index = 0;
    }
    lv_textarea_add_char(password_input, (uint32_t)(unsigned char)options[password_pending_index]);
    password_pending_key = (int)key;
    password_last_key_tick = lv_tick_get();
}

static void open_wifi(lv_event_t *event)
{
    (void)event;
    show_wifi_page(true);
}

static void close_wifi(lv_event_t *event)
{
    (void)event;
    lv_obj_add_flag(wifi_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(password_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(ap_list);
    displayed_generation = UINT32_MAX;
}

static void update_wifi_status_button(const network_status_t *network)
{
    static int previous_connection = -1;
    const bool connected = network->connection == NETWORK_CONNECTED;
    const bool connecting = network->connection == NETWORK_CONNECTING;
    unsigned foreground = connected ? COLOR_GREEN :
                          connecting ? COLOR_YELLOW : COLOR_RED;
    unsigned background = connected ? COLOR_MINT :
                          connecting ? COLOR_BUTTER : COLOR_PINK;
    if (previous_connection != (int)network->connection) {
        previous_connection = network->connection;
        lv_obj_set_style_text_color(wifi_status_button, lv_color_hex(foreground), 0);
        lv_obj_set_style_bg_color(wifi_status_button, lv_color_hex(background), 0);
        lv_obj_set_style_text_color(wifi_connection_label, lv_color_hex(foreground), 0);
    }
    const char *connection = connected ? "WI-FI ONLINE" :
                             connecting ? "CONNECTING..." :
                             network->connection == NETWORK_FAILED ?
                             "WI-FI OFFLINE" : "SET UP WI-FI";
    if (lv_obj_get_width(wifi_status_button) < 160) {
        connection = connected ? "ONLINE" : connecting ? "CONNECTING" :
                     network->connection == NETWORK_FAILED ? "OFFLINE" : "SET UP WI-FI";
    }
    set_label_text(wifi_connection_label, connection);
    set_label_text(wifi_ssid_label,
                   network->ssid[0] ? network->ssid : "Tap to connect");
}

static void refresh_volume(void)
{
    unsigned value = media_get_volume();
    if (value) {
        unmuted_volume = value;
    }
}

static void adjust_volume(int delta)
{
    unsigned current = media_get_volume();
    int next = (int)current + delta;
    if (next < 0) {
        next = 0;
    } else if (next > 100) {
        next = 100;
    }
    media_set_volume((unsigned)next);
    if (next > 0) {
        unmuted_volume = (unsigned)next;
    }
    ESP_LOGI(TAG, "Speaker volume: %u -> %d", current, next);
}

static void draw_rabbit(lv_event_t *event)
{
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(object, &bounds);
    int32_t x = (bounds.x1 + bounds.x2 + 1) / 2;
    int32_t y = (bounds.y1 + bounds.y2 + 1) / 2 + 1;
    /* Keep the mascot vector-only so animation does not need a bitmap asset. */
    bool animated = bulb_state == BULB_CONNECTING || bulb_state == BULB_THINKING ||
                    bulb_state == BULB_SPEAKING;
    unsigned phase = animated ? (lv_tick_get() / 160) % 12 : 0;
    int bob = phase <= 6 ? (int)phase : 12 - (int)phase;
    draw_sparkle(layer, x - 70, y - 65 + bob, 6, bulb_color);
    draw_sparkle(layer, x + 70, y + 55 - bob, 5, bulb_color);
    draw_disc(layer, x + 56, y - 76, 4, COLOR_PEACH);
    draw_disc(layer, x - 61, y + 70, 3, COLOR_PINK);

    /* Ears sit behind the face; the accent color tracks the session state. */
    lv_draw_rect_dsc_t ear;
    lv_draw_rect_dsc_init(&ear);
    ear.radius = 18;
    ear.bg_color = lv_color_hex(COLOR_PANEL);
    ear.border_color = lv_color_hex(COLOR_LINE);
    ear.border_width = 2;
    lv_area_t left_ear = {x - 46, y - 71 + bob, x - 16, y + 13 + bob};
    lv_area_t right_ear = {x + 16, y - 71 - bob, x + 46, y + 13 - bob};
    lv_draw_rect(layer, &ear, &left_ear);
    lv_draw_rect(layer, &ear, &right_ear);
    ear.bg_color = lv_color_hex(COLOR_PINK);
    ear.border_width = 0;
    lv_area_t left_inner = {x - 38, y - 61 + bob, x - 24, y - 4 + bob};
    lv_area_t right_inner = {x + 24, y - 61 - bob, x + 38, y - 4 - bob};
    lv_draw_rect(layer, &ear, &left_inner);
    lv_draw_rect(layer, &ear, &right_inner);

    /* Rounded face and cheeks use the existing warm palette. */
    lv_draw_rect_dsc_t face;
    lv_draw_rect_dsc_init(&face);
    face.radius = 52;
    face.bg_color = lv_color_hex(COLOR_PANEL);
    face.border_color = lv_color_hex(COLOR_LINE);
    face.border_width = 2;
    lv_area_t face_area = {x - 61, y - 37, x + 61, y + 70};
    lv_draw_rect(layer, &face, &face_area);
    draw_disc(layer, x - 43, y + 31, 9, COLOR_PINK);
    draw_disc(layer, x + 43, y + 31, 9, COLOR_PINK);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(COLOR_TEXT);
    line.width = 4;
    line.round_start = true;
    line.round_end = true;
    bool blink = animated && (lv_tick_get() / 1200) % 9 == 0;
    if (blink) {
        line.p1 = (lv_point_precise_t){x - 30, y + 1};
        line.p2 = (lv_point_precise_t){x - 16, y + 1};
        lv_draw_line(layer, &line);
        line.p1 = (lv_point_precise_t){x + 16, y + 1};
        line.p2 = (lv_point_precise_t){x + 30, y + 1};
        lv_draw_line(layer, &line);
    } else {
        draw_disc(layer, x - 23, y + 1, 4, COLOR_TEXT);
        draw_disc(layer, x + 23, y + 1, 4, COLOR_TEXT);
        draw_disc(layer, x - 22, y, 1, COLOR_PANEL);
        draw_disc(layer, x + 24, y, 1, COLOR_PANEL);
    }

    draw_disc(layer, x, y + 18, 3, bulb_color);
    line.color = lv_color_hex(COLOR_MUTED);
    line.width = 2;
    line.p1 = (lv_point_precise_t){x - 55, y + 24};
    line.p2 = (lv_point_precise_t){x - 68, y + 18};
    lv_draw_line(layer, &line);
    line.p1 = (lv_point_precise_t){x - 55, y + 32};
    line.p2 = (lv_point_precise_t){x - 69, y + 34};
    lv_draw_line(layer, &line);
    line.p1 = (lv_point_precise_t){x + 55, y + 24};
    line.p2 = (lv_point_precise_t){x + 68, y + 18};
    lv_draw_line(layer, &line);
    line.p1 = (lv_point_precise_t){x + 55, y + 32};
    line.p2 = (lv_point_precise_t){x + 69, y + 34};
    lv_draw_line(layer, &line);

    if (bulb_state == BULB_SPEAKING) {
        int mouth_height = 14 + (int)((lv_tick_get() / 120) % 4) * 4;
        lv_draw_rect_dsc_t mouth;
        lv_draw_rect_dsc_init(&mouth);
        mouth.radius = LV_RADIUS_CIRCLE;
        mouth.bg_color = lv_color_hex(COLOR_TEXT);
        lv_area_t mouth_area = {x - 15, y + 28, x + 15, y + 28 + mouth_height};
        lv_draw_rect(layer, &mouth, &mouth_area);
        draw_disc(layer, x, y + 28 + mouth_height - 4, 5, COLOR_PINK);
    } else {
        lv_draw_arc_dsc_t mouth;
        lv_draw_arc_dsc_init(&mouth);
        mouth.center = (lv_point_t){x, y + 33};
        mouth.radius = 10;
        mouth.width = 3;
        mouth.color = lv_color_hex(bulb_state == BULB_ERROR ? COLOR_RED : COLOR_TEXT);
        mouth.rounded = true;
        mouth.start_angle = bulb_state == BULB_ERROR ? 200 : 20;
        mouth.end_angle = bulb_state == BULB_ERROR ? 340 : 160;
        lv_draw_arc(layer, &mouth);
    }
}

static void update_conversation_indicator(const app_snapshot_t *state,
                                           bool connecting, bool stopping,
                                           bool running)
{
    const char *caption = "";
    const char *hint = "";
    bulb_state_t next;
    if (stopping) {
        next = BULB_STOPPED;
    } else if (connecting) {
        next = BULB_CONNECTING;
    } else if (running) {
        bool speaking = strcmp(state->agent_state, "speaking") == 0 ||
                        media_is_speaking();
        bool thinking = strcmp(state->agent_state, "thinking") == 0;
        next = speaking ? BULB_SPEAKING : thinking ? BULB_THINKING : BULB_LISTENING;
    } else {
        caption = state->phase == APP_ERROR ? "Connection failed" : "";
        hint = state->phase == APP_ERROR ? state->message : "";
        next = state->phase == APP_ERROR ? BULB_ERROR : BULB_STOPPED;
    }
    static const unsigned colors[] = {
        [BULB_STOPPED] = COLOR_MUTED,
        [BULB_CONNECTING] = COLOR_CYAN,
        [BULB_LISTENING] = COLOR_GREEN,
        [BULB_THINKING] = COLOR_YELLOW,
        [BULB_SPEAKING] = COLOR_ORANGE,
        [BULB_ERROR] = COLOR_RED,
    };
    if (bulb_state != next) {
        bulb_state = next;
        bulb_color = colors[next];
        lv_obj_set_style_text_color(conversation_status_label, lv_color_hex(bulb_color), 0);
        lv_obj_invalidate(conversation_indicator);
    }
    set_visible(hero_heading, false);
    set_label_text(conversation_status_label, caption);
    set_label_text(conversation_hint, hint);
    lv_label_set_long_mode(conversation_hint, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(conversation_hint, 18);
    set_visible(conversation_hint, hint[0] != '\0');
    set_visible(volume_button, true);
    lv_obj_remove_flag(conversation_indicator, LV_OBJ_FLAG_HIDDEN);
    set_visible(conversation_status_label, caption[0] != '\0');
}

static void refresh_scan(lv_event_t *event)
{
    (void)event;
    network_scan_start();
}

static void connect_selected(void)
{
    char password[65] = {0};
    if (selected_ap.secure) {
        const char *entered = lv_textarea_get_text(password_input);
        if (strlen(entered) < 8 || strlen(entered) > 63) {
            lv_label_set_text(password_status_label, "Password must be 8-63 characters");
            return;
        }
        strcpy(password, entered);
    }
    esp_err_t result = network_connect(selected_ap.ssid, password);
    memset(password, 0, sizeof(password));
    lv_textarea_set_text(password_input, "");
    if (result == ESP_OK) {
        wifi_connect_pending = true;
        show_wifi_page(false);
    } else {
        lv_label_set_text_fmt(password_status_label, "Connection could not start (%s)",
                              esp_err_to_name(result));
    }
}

static void connect_pressed(lv_event_t *event)
{
    (void)event;
    connect_selected();
}

static void password_ready(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_READY) {
        connect_selected();
    }
}

static void select_ap(lv_event_t *event)
{
    network_status_t network;
    network_get_status(&network);
    update_wifi_status_button(&network);
    if (network.scanning) {
        lv_label_set_text(wifi_status_label, "Wait for the scan to finish");
        return;
    }
    if (network.connection == NETWORK_CONNECTING) {
        lv_label_set_text(wifi_status_label, "Wait for the current connection attempt");
        return;
    }
    network_ap_t *ap = lv_event_get_user_data(event);
    selected_ap = *ap;
    if (!selected_ap.secure) {
        connect_selected();
        return;
    }
    lv_label_set_text_fmt(selected_label, "Password for %s", selected_ap.ssid);
    lv_label_set_text(password_status_label, "Enter the Wi-Fi password");
    lv_textarea_set_text(password_input, "");
    password_key_mode = PASSWORD_KEYS_LOWER;
    password_pending_key = -1;
    update_password_key_labels();
    lv_obj_add_flag(wifi_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(password_page, LV_OBJ_FLAG_HIDDEN);
}

static void draw_wifi_row(lv_event_t *event)
{
    const network_ap_t *ap = lv_event_get_user_data(event);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target_obj(event), &bounds);
    lv_area_t text_area = {bounds.x1 + 12, bounds.y1 + 7, bounds.x2 - 12, bounds.y1 + 29};
    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.font = &lv_font_source_han_sans_sc_16_cjk;
    text.color = lv_color_hex(COLOR_TEXT);
    text.text = ap->ssid;
    lv_draw_label(layer, &text, &text_area);

    char detail[64];
    snprintf(detail, sizeof(detail), "%s  /  %d dBm",
             ap->secure ? "Password protected" : "Open network", ap->rssi);
    text.font = LV_FONT_DEFAULT;
    text.color = lv_color_hex(COLOR_MUTED);
    text.text = detail;
    text.text_local = true;
    text_area.y1 = bounds.y1 + 33;
    text_area.y2 = bounds.y2 - 4;
    lv_draw_label(layer, &text, &text_area);
}

static void show_scan_results(void)
{
    size_t count = network_get_scan_results(displayed_aps, NETWORK_MAX_APS);
    lv_obj_clean(ap_list);
    if (!count) {
        label(ap_list, "No networks found. Tap Scan again.", 12, 12,
              LV_FONT_DEFAULT, COLOR_MUTED);
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        /* One object per AP and shared styles keep all 20 APs within 64 KiB. */
        lv_obj_t *row = lv_obj_create(ap_list);
        lv_obj_remove_style_all(row);
        lv_obj_add_style(row, &wifi_row_style, 0);
        lv_obj_add_style(row, &wifi_row_pressed_style, LV_STATE_PRESSED);
        lv_obj_set_pos(row, 8, 8 + (int)i * 64);
        lv_obj_set_size(row, lv_obj_get_width(ap_list) - 24, 58);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(row, draw_wifi_row, LV_EVENT_DRAW_MAIN, &displayed_aps[i]);
        lv_obj_add_event_cb(row, select_ap, LV_EVENT_CLICKED, &displayed_aps[i]);
    }
}

static void refresh_wifi_status(void)
{
    network_status_t network;
    network_get_status(&network);
    char message[128];
    if (network.connection == NETWORK_CONNECTED) {
        snprintf(message, sizeof(message), "Connected to %s", network.ssid);
    } else if (network.connection == NETWORK_CONNECTING) {
        snprintf(message, sizeof(message), "Connecting to %s...", network.ssid);
    } else if (network.connection == NETWORK_FAILED) {
        if (network.disconnect_reason == WIFI_REASON_AUTH_FAIL ||
            network.disconnect_reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
            network.disconnect_reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT) {
            strcpy(message, "Connection failed. Check the password and retry.");
        } else if (network.disconnect_reason == WIFI_REASON_NO_AP_FOUND) {
            strcpy(message, "Network not found. Scan and select it again.");
        } else {
            snprintf(message, sizeof(message), "Connection failed (reason %d). Select a network to retry.",
                     network.disconnect_reason);
        }
    } else {
        strcpy(message, "Select a Wi-Fi network to connect");
    }
    if (!network.scanning && network.scan_error != ESP_OK &&
        network.connection != NETWORK_CONNECTED) {
        lv_label_set_text_fmt(wifi_status_label, "Scan failed (%s). Tap Scan to retry.",
                              esp_err_to_name(network.scan_error));
    } else {
        lv_label_set_text(wifi_status_label, message);
    }
    set_label_text(scan_button_label, network.scanning ? "Scanning..." : LV_SYMBOL_REFRESH " Scan networks");
    if (network.scanning) {
        lv_obj_add_state(scan_button, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(scan_button, LV_STATE_DISABLED);
    }
    if (network.scan_generation != displayed_generation) {
        displayed_generation = network.scan_generation;
        show_scan_results();
    }
}

static bool conversation_busy(const app_snapshot_t *state)
{
    return state->phase == APP_STOPPING || state->phase == APP_STARTING ||
           state->phase == APP_CONNECTING ||
           (session_auto_start_pending() && state->phase != APP_ERROR) ||
           (session_requested() && state->phase != APP_RUNNING && state->phase != APP_ERROR);
}

static void start_stop(lv_event_t *event)
{
    (void)event;
    app_snapshot_t state;
    app_get_snapshot(&state);
    if (!network_is_connected()) {
        show_wifi_page(true);
        return;
    }
    if (state.phase == APP_STOPPING ||
        (state.pairing_ready && conversation_busy(&state))) {
        return;
    }
    if (!state.pairing_ready) {
        if (state.phase == APP_ERROR) {
            app_set_status(APP_REQUESTING_PAIR_CODE, "Retrying MyBot setup");
            esp_err_t result = bot_station_retry_pairing();
            if (result != ESP_OK) {
                app_set_status(APP_ERROR, "Could not retry MyBot setup");
            }
        }
        return;
    }
    if (session_requested()) {
        session_request(false);
    } else {
        session_request(true);
    }
}

static void volume_up_clicked(void *handle, void *user_data)
{
    (void)handle;
    (void)user_data;
    ESP_LOGI(TAG, "Key A pressed: volume up");
    atomic_store(&volume_up_pending, true);
}

static void volume_down_clicked(void *handle, void *user_data)
{
    (void)handle;
    (void)user_data;
    ESP_LOGI(TAG, "Key B pressed: volume down");
    atomic_store(&volume_down_pending, true);
}

static void init_volume_buttons(void)
{
    button_handle_t buttons[STOPWATCH_BUTTON_NUM] = {0};
    int count = 0;
    esp_err_t result = stopwatch_iot_button_create(buttons, &count, STOPWATCH_BUTTON_NUM);
    if (result == ESP_OK && count == STOPWATCH_BUTTON_NUM) {
        result = iot_button_register_cb(buttons[STOPWATCH_BUTTON_A], BUTTON_PRESS_DOWN,
                                        NULL, volume_up_clicked, NULL);
        if (result == ESP_OK) {
            result = iot_button_register_cb(buttons[STOPWATCH_BUTTON_B], BUTTON_PRESS_DOWN,
                                            NULL, volume_down_clicked, NULL);
        }
    }
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "Volume buttons ready: Key A (yellow)/GPIO2 up, Key B (blue)/GPIO1 down");
        return;
    }
    for (int i = 0; i < STOPWATCH_BUTTON_NUM; ++i) {
        if (buttons[i]) {
            iot_button_delete(buttons[i]);
        }
    }
    ESP_LOGW(TAG, "Volume buttons unavailable: %s; use the screen control", esp_err_to_name(result));
}

static void show_waiting_prompt(const char *text)
{
    if (pair_code_mode) {
        lv_obj_set_style_text_font(pair_code_label, &lv_font_montserrat_28, 0);
        pair_code_mode = false;
    }
    if (strcmp(lv_label_get_text(pair_code_label), text) != 0) {
        lv_label_set_text(pair_code_label, text);
        lv_obj_center(pair_code_label);
    }
    lv_obj_remove_flag(pair_code_label, LV_OBJ_FLAG_HIDDEN);
}

static void refresh(lv_timer_t *timer)
{
    (void)timer;
    if (atomic_exchange(&volume_up_pending, false)) {
        adjust_volume(5);
    }
    if (atomic_exchange(&volume_down_pending, false)) {
        adjust_volume(-5);
    }
    refresh_clock();
    refresh_volume();
    refresh_volume_control();
    if (volume_pending && lv_tick_elaps(volume_applied_ms) >= 100) {
        apply_volume();
    }
    refresh_power();
    app_snapshot_t state;
    app_get_snapshot(&state);
    refresh_details(&state);
    network_status_t network;
    network_get_status(&network);
    update_wifi_status_button(&network);
    refresh_subtitle(&state, network.connection == NETWORK_CONNECTED);
    set_visible(hero_heading, true);
    set_visible(conversation_status_label, true);
    set_visible(conversation_hint, true);
    if (network.connection != NETWORK_CONNECTED) {
        lv_obj_add_flag(conversation_indicator, LV_OBJ_FLAG_HIDDEN);
        set_label_text(hero_heading, "NETWORK");
        set_label_text(conversation_status_label, "Let's get connected");
        set_label_text(conversation_hint, "Tap Wi-Fi above to choose a network");
        /* Provisioning remains accessible when saved credentials stop working. */
        if (network.connection == NETWORK_FAILED) {
            if (lv_obj_has_flag(wifi_page, LV_OBJ_FLAG_HIDDEN) &&
                lv_obj_has_flag(password_page, LV_OBJ_FLAG_HIDDEN)) {
                show_wifi_page(true);
            }
        }
        refresh_wifi_status();
        lv_obj_add_flag(action, LV_OBJ_FLAG_HIDDEN);
        bool provisioning =
            !lv_obj_has_flag(wifi_page, LV_OBJ_FLAG_HIDDEN) ||
            !lv_obj_has_flag(password_page, LV_OBJ_FLAG_HIDDEN);
        if (provisioning) {
            lv_obj_add_flag(pair_code_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            show_waiting_prompt("Connecting Wi-Fi");
        }
        return;
    }

    if (!lv_obj_has_flag(wifi_page, LV_OBJ_FLAG_HIDDEN)) {
        refresh_wifi_status();
    }

    /* Keep the Wi-Fi status page open unless it was waiting for a new IP. */
    if (wifi_connect_pending) {
        wifi_connect_pending = false;
        if (!lv_obj_has_flag(password_page, LV_OBJ_FLAG_HIDDEN)) {
            lv_textarea_set_text(password_input, "");
        }
        close_wifi(NULL);
    }

    if (state.pair_code[0]) {
        lv_obj_add_flag(conversation_indicator, LV_OBJ_FLAG_HIDDEN);
        set_label_text(hero_heading, "PAIR YOUR DEVICE");
        set_label_text(conversation_status_label, "Pairing code");
        set_label_text(conversation_hint,
                       "Open botstation.agora.io\n"
                       "Create a bot, then pair this code");
        lv_obj_set_style_text_font(conversation_hint, &lv_font_source_han_sans_sc_16_cjk, 0);
        lv_label_set_long_mode(conversation_hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_height(conversation_hint, 36);
        set_visible(volume_button, false);
        lv_obj_add_flag(action, LV_OBJ_FLAG_HIDDEN);
        if (!pair_code_mode) {
            lv_obj_set_style_text_font(pair_code_label, &lv_font_montserrat_48, 0);
            pair_code_mode = true;
        }
        if (strcmp(lv_label_get_text(pair_code_label), state.pair_code) != 0) {
            lv_label_set_text(pair_code_label, state.pair_code);
            lv_obj_center(pair_code_label);
            ESP_LOGI(TAG, "Pair code label updated");
        }
        lv_obj_remove_flag(pair_code_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (!state.pairing_ready) {
        set_visible(volume_button, true);
        lv_obj_add_flag(conversation_indicator, LV_OBJ_FLAG_HIDDEN);
        set_label_text(hero_heading, "DEVICE SETUP");
        set_label_text(conversation_status_label, state.phase == APP_ERROR ?
                       "Setup needs attention" : "Getting things ready");
        set_label_text(conversation_hint, state.phase == APP_ERROR ? state.message :
                       "Your conversation will start automatically");
        if (state.phase == APP_ERROR) {
            lv_obj_remove_flag(action, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_state(action, LV_STATE_DISABLED);
            set_label_text(action_label, "Retry");
            lv_obj_set_style_text_font(action_label, &lv_font_montserrat_20, 0);
            lv_obj_set_style_bg_color(action, lv_color_hex(COLOR_RAISED), 0);
        } else {
            lv_obj_add_flag(action, LV_OBJ_FLAG_HIDDEN);
        }
        const char *waiting = state.phase == APP_WAITING_FOR_WIFI ?
                              "Waiting for Wi-Fi" :
                              state.phase == APP_SYNCING_TIME ?
                              "Connecting..." :
                              state.phase == APP_VERIFYING_BINDING ?
                              "Checking device" :
                              state.phase == APP_REQUESTING_PAIR_CODE ?
                              "Requesting code" :
                              state.phase == APP_ERROR ?
                              "Connection failed" : "Connecting";
        show_waiting_prompt(waiting);
        return;
    }

    lv_obj_add_flag(pair_code_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(action, LV_OBJ_FLAG_HIDDEN);
    bool stopping = state.phase == APP_STOPPING;
    /* Binding is ready before the session task consumes its automatic start. */
    bool connecting = !stopping && conversation_busy(&state);
    bool running = state.phase == APP_RUNNING;
    bool busy = stopping || connecting;
    update_conversation_indicator(&state, connecting, stopping, running);
    if ((bulb_state == BULB_CONNECTING || bulb_state == BULB_THINKING ||
         bulb_state == BULB_SPEAKING) &&
        lv_obj_has_flag(wifi_page, LV_OBJ_FLAG_HIDDEN) &&
        lv_obj_has_flag(password_page, LV_OBJ_FLAG_HIDDEN) &&
        lv_obj_has_flag(volume_sheet, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_invalidate(conversation_indicator);
    }
    if (busy) {
        lv_obj_add_state(action, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(action, LV_STATE_DISABLED);
    }
    const char *caption = stopping ? "Stopping..." :
                          connecting ? "Connecting..." :
                          running ? LV_SYMBOL_STOP " Stop" :
                          state.phase == APP_ERROR ? LV_SYMBOL_REFRESH " Retry" : LV_SYMBOL_PLAY " Start";
    if (strcmp(lv_label_get_text(action_label), caption) != 0) {
        lv_label_set_text(action_label, caption);
        lv_obj_set_style_text_font(action_label, busy ? LV_FONT_DEFAULT : &lv_font_montserrat_20, 0);
        lv_obj_set_style_bg_color(action, lv_color_hex(running ? COLOR_PINK : COLOR_MINT), 0);
        lv_obj_set_style_text_color(action_label,
                                    lv_color_hex(running ? COLOR_RED : COLOR_CYAN), 0);
    }
}

esp_err_t ui_init(void)
{
    if (!stopwatch_display_start() || !stopwatch_display_lock(-1)) {
        return ESP_FAIL;
    }
    lv_style_init(&wifi_row_style);
    lv_style_set_bg_color(&wifi_row_style, lv_color_hex(COLOR_BG));
    lv_style_set_bg_opa(&wifi_row_style, LV_OPA_COVER);
    lv_style_set_radius(&wifi_row_style, 18);
    lv_style_set_text_color(&wifi_row_style, lv_color_hex(COLOR_TEXT));
    lv_style_init(&wifi_row_pressed_style);
    lv_style_set_bg_color(&wifi_row_pressed_style, lv_color_hex(COLOR_PEACH));
    lv_obj_t *screen = lv_screen_active();
    style_page(screen);

    battery_label = label(screen, LV_SYMBOL_BATTERY_EMPTY "  --", 24, 13,
                           &lv_font_montserrat_28, COLOR_MUTED);
    battery_status_label = label(screen, "", 25, 47, LV_FONT_DEFAULT, COLOR_MUTED);
    clock_label = label(screen, "--:--", 24, 67, &lv_font_montserrat_40, COLOR_TEXT);
    seconds_label = label(screen, "--", 164, 82, &lv_font_montserrat_20, COLOR_CYAN);
    /* The round panel has no room for a separate seconds counter. */
    lv_obj_add_flag(seconds_label, LV_OBJ_FLAG_HIDDEN);
    hero_heading = centered_label(screen, "", 122, LV_FONT_DEFAULT, COLOR_MUTED);
    lv_obj_set_style_text_letter_space(hero_heading, 1, 0);

    pair_code_label = label(screen, "", 0, 0, &lv_font_montserrat_48, COLOR_CYAN);
    lv_obj_set_width(pair_code_label, 432);
    lv_obj_set_style_text_align(pair_code_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(pair_code_label, 2, 0);
    lv_obj_center(pair_code_label);
    lv_obj_add_flag(pair_code_label, LV_OBJ_FLAG_HIDDEN);
    action = button(screen, "Connecting...", 234, 374, 140, 40, COLOR_MINT);
    lv_obj_add_flag(action, LV_OBJ_FLAG_HIDDEN);
    action_label = lv_obj_get_child(action, 0);
    lv_obj_set_style_text_font(action_label, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(action_label, lv_color_hex(COLOR_CYAN), 0);
    lv_obj_add_event_cb(action, start_stop, LV_EVENT_CLICKED, NULL);

    conversation_indicator = panel(screen, 0, 0, 204, 204, COLOR_BG, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(conversation_indicator, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(conversation_indicator, 0, 0);
    lv_obj_center(conversation_indicator);
    lv_obj_add_event_cb(conversation_indicator, draw_rabbit, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(conversation_indicator, LV_OBJ_FLAG_HIDDEN);
    subtitle_overlay = lv_obj_create(screen);
    lv_obj_set_size(subtitle_overlay, 336, 144);
    lv_obj_center(subtitle_overlay);
    lv_obj_set_style_bg_opa(subtitle_overlay, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(subtitle_overlay, 0, 0);
    lv_obj_set_style_shadow_width(subtitle_overlay, 0, 0);
    lv_obj_set_style_pad_all(subtitle_overlay, 0, 0);
    lv_obj_set_style_radius(subtitle_overlay, 0, 0);
    lv_obj_remove_flag(subtitle_overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    subtitle_label = label(subtitle_overlay, "", 0, 0,
                            &subtitle_font_20, COLOR_TEXT);
    lv_obj_set_width(subtitle_label, 336);
    lv_obj_set_style_text_align(subtitle_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(subtitle_label, 4, 0);
    lv_label_set_long_mode(subtitle_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_center(subtitle_label);
    lv_obj_add_flag(subtitle_overlay, LV_OBJ_FLAG_HIDDEN);
    conversation_status_label = centered_label(screen, "Getting things ready", 342,
                                                &lv_font_montserrat_20, COLOR_TEXT);
    conversation_hint = centered_label(screen, "", 366, LV_FONT_DEFAULT, COLOR_MUTED);
    volume_button = button(screen, LV_SYMBOL_VOLUME_MID "  70%", 108, 374, 114, 40, COLOR_BUTTER);
    volume_button_label = lv_obj_get_child(volume_button, 0);
    lv_obj_set_style_text_color(volume_button_label, lv_color_hex(COLOR_ORANGE), 0);
    lv_obj_add_event_cb(volume_button, open_volume, LV_EVENT_CLICKED, NULL);
    refresh_volume();

    wifi_status_button = button(screen, "", 240, 14, 216, 46, COLOR_PANEL);
    wifi_connection_label = label(wifi_status_button, "SET UP WI-FI", 38, 4,
                                  LV_FONT_DEFAULT, COLOR_MUTED);
    wifi_ssid_label = label(wifi_status_button, "Tap to connect", 38, 24,
                            &lv_font_source_han_sans_sc_16_cjk, COLOR_TEXT);
    lv_obj_set_width(wifi_ssid_label, 168);
    lv_label_set_long_mode(wifi_ssid_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t *wifi_icon = lv_label_create(wifi_status_button);
    lv_label_set_text(wifi_icon, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_font(wifi_icon, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(wifi_icon, 10, 15);
    lv_obj_add_event_cb(wifi_status_button, open_wifi, LV_EVENT_CLICKED, NULL);
    wifi_page = panel(screen, 0, 0, 480, 480, COLOR_BG, 0);
    style_page(wifi_page);
    label(wifi_page, "Wi-Fi setup", 24, 20, &lv_font_montserrat_28, COLOR_TEXT);
    lv_obj_t *wifi_close = button(wifi_page, "Close", 364, 18, 92, 44, COLOR_RAISED);
    lv_obj_add_event_cb(wifi_close, close_wifi, LV_EVENT_CLICKED, NULL);
    wifi_status_label = label(wifi_page, "Select a Wi-Fi network to connect", 24, 69,
                              &lv_font_source_han_sans_sc_16_cjk, COLOR_MUTED);
    lv_obj_set_width(wifi_status_label, 432);
    lv_label_set_long_mode(wifi_status_label, LV_LABEL_LONG_MODE_WRAP);
    scan_button = button(wifi_page, LV_SYMBOL_REFRESH " Scan networks", 24, 112, 432, 46, COLOR_MINT);
    lv_obj_set_style_text_color(scan_button, lv_color_hex(COLOR_CYAN), 0);
    scan_button_label = lv_obj_get_child(scan_button, 0);
    lv_obj_add_event_cb(scan_button, refresh_scan, LV_EVENT_CLICKED, NULL);
    ap_list = panel(wifi_page, 24, 169, 432, 284, COLOR_PANEL, 24);
    lv_obj_add_flag(ap_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(ap_list, LV_DIR_VER);
    label(ap_list, "Scanning for networks...", 12, 12, LV_FONT_DEFAULT, COLOR_MUTED);
    lv_obj_add_flag(wifi_page, LV_OBJ_FLAG_HIDDEN);

    password_page = panel(screen, 0, 0, 480, 480, COLOR_BG, 0);
    style_page(password_page);
    label(password_page, "Join Wi-Fi", 24, 20, &lv_font_montserrat_28, COLOR_TEXT);
    lv_obj_t *back = button(password_page, "Back", 374, 18, 82, 44, COLOR_RAISED);
    lv_obj_add_event_cb(back, open_wifi, LV_EVENT_CLICKED, NULL);
    selected_label = label(password_page, "Password", 24, 70,
                           &lv_font_source_han_sans_sc_16_cjk, COLOR_MUTED);
    lv_obj_set_width(selected_label, 432);
    lv_label_set_long_mode(selected_label, LV_LABEL_LONG_MODE_DOTS);
    password_input = lv_textarea_create(password_page);
    lv_obj_set_pos(password_input, 24, 99);
    lv_obj_set_size(password_input, 432, 50);
    lv_textarea_set_one_line(password_input, true);
    lv_textarea_set_password_mode(password_input, true);
    lv_textarea_set_max_length(password_input, 63);
    lv_textarea_set_placeholder_text(password_input, "Wi-Fi password");
    lv_obj_set_style_bg_color(password_input, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_text_color(password_input, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_border_color(password_input, lv_color_hex(COLOR_CYAN), 0);
    lv_obj_set_style_radius(password_input, 20, 0);
    lv_obj_set_style_border_width(password_input, 1, 0);
    lv_obj_set_style_text_color(password_input, lv_color_hex(COLOR_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(password_input, password_ready, LV_EVENT_READY, NULL);
    password_status_label = label(password_page, "Enter the Wi-Fi password", 24, 157,
                                  LV_FONT_DEFAULT, COLOR_MUTED);
    lv_obj_set_width(password_status_label, 286);
    lv_label_set_long_mode(password_status_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t *join = button(password_page, "Connect", 322, 153, 134, 44, COLOR_MINT);
    lv_obj_set_style_text_color(join, lv_color_hex(COLOR_CYAN), 0);
    lv_obj_add_event_cb(join, connect_pressed, LV_EVENT_CLICKED, NULL);
    password_keypad = panel(password_page, 12, 204, 456, 264, COLOR_PANEL, 24);
    password_keypad_matrix = lv_buttonmatrix_create(password_keypad);
    lv_obj_set_size(password_keypad_matrix, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(password_keypad_matrix, lv_color_hex(COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_radius(password_keypad_matrix, 24, LV_PART_MAIN);
    lv_obj_set_style_pad_all(password_keypad_matrix, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(password_keypad_matrix, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_column(password_keypad_matrix, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_color(password_keypad_matrix, lv_color_hex(COLOR_RAISED), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(password_keypad_matrix, lv_color_hex(COLOR_CYAN),
                              LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(password_keypad_matrix, lv_color_hex(COLOR_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_text_color(password_keypad_matrix, lv_color_hex(COLOR_BG),
                                LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_border_width(password_keypad_matrix, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_color(password_keypad_matrix, lv_color_hex(COLOR_LINE), LV_PART_ITEMS);
    lv_obj_set_style_radius(password_keypad_matrix, LV_RADIUS_CIRCLE, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(password_keypad_matrix, 0, LV_PART_ITEMS);
    lv_buttonmatrix_set_map(password_keypad_matrix,
                            password_key_display_maps[PASSWORD_KEYS_LOWER]);
    lv_buttonmatrix_set_ctrl_map(password_keypad_matrix, password_key_ctrl_map);
    lv_obj_add_event_cb(password_keypad_matrix, password_key_pressed, LV_EVENT_CLICKED, NULL);
    update_password_key_labels();
    lv_obj_add_flag(password_page, LV_OBJ_FLAG_HIDDEN);

    details_page = panel(screen, 0, 0, 480, 480, COLOR_BG, 0);
    style_page(details_page);
    label(details_page, "Conversation", 24, 20, &lv_font_montserrat_28, COLOR_TEXT);
    lv_obj_t *details_close = button(details_page, "Back", 374, 18, 82, 44, COLOR_RAISED);
    lv_obj_add_event_cb(details_close, close_details, LV_EVENT_CLICKED, NULL);
    details_status = label(details_page, "", 24, 76,
                            &lv_font_source_han_sans_sc_16_cjk, COLOR_CYAN);
    lv_obj_set_width(details_status, 432);
    lv_obj_set_height(details_status, 42);
    lv_obj_t *user_card = panel(details_page, 24, 128, 432, 120, COLOR_MINT, 24);
    label(user_card, LV_SYMBOL_AUDIO " YOU", 16, 14, LV_FONT_DEFAULT, COLOR_CYAN);
    user_message = label(user_card, "", 16, 44, &lv_font_source_han_sans_sc_16_cjk, COLOR_TEXT);
    lv_obj_set_size(user_message, 400, 68);
    lv_obj_t *assistant_card = panel(details_page, 24, 264, 432, 154, COLOR_PEACH, 24);
    label(assistant_card, LV_SYMBOL_VOLUME_MID " ASSISTANT", 16, 14, LV_FONT_DEFAULT, COLOR_ORANGE);
    assistant_message = label(assistant_card, "", 16, 44,
                               &lv_font_source_han_sans_sc_16_cjk, COLOR_TEXT);
    lv_obj_set_size(assistant_message, 400, 102);
    centered_label(details_page, "Latest messages from your assistant", 442, LV_FONT_DEFAULT, COLOR_MUTED);
    lv_obj_add_flag(details_page, LV_OBJ_FLAG_HIDDEN);

    volume_sheet = panel(screen, 0, 0, 480, 480, COLOR_SCRIM, 0);
    lv_obj_set_style_bg_opa(volume_sheet, LV_OPA_70, 0);
    lv_obj_add_event_cb(volume_sheet, volume_scrim_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *volume_card = panel(volume_sheet, 24, 260, 432, 196, COLOR_PANEL, 28);
    label(volume_card, "Volume", 20, 16, &lv_font_montserrat_28, COLOR_TEXT);
    lv_obj_t *volume_done = button(volume_card, "Done", 322, 12, 90, 44, COLOR_RAISED);
    lv_obj_add_event_cb(volume_done, close_volume, LV_EVENT_CLICKED, NULL);
    volume_status = label(volume_card, "Adjust speaker volume", 24, 62,
                          LV_FONT_DEFAULT, COLOR_MUTED);
    lv_obj_set_width(volume_status, 300);
    lv_label_set_long_mode(volume_status, LV_LABEL_LONG_MODE_DOTS);
    volume_value = label(volume_card, "70%", 344, 62, LV_FONT_DEFAULT, COLOR_ORANGE);
    lv_obj_set_width(volume_value, 64);
    lv_obj_set_style_text_align(volume_value, LV_TEXT_ALIGN_RIGHT, 0);
    volume_slider = lv_slider_create(volume_card);
    lv_obj_set_pos(volume_slider, 28, 99);
    lv_obj_set_size(volume_slider, 376, 8);
    lv_slider_set_range(volume_slider, 0, 100);
    lv_slider_set_value(volume_slider, MEDIA_DEFAULT_SPEAKER_VOLUME, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_ORANGE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider, lv_color_hex(COLOR_ORANGE), LV_PART_KNOB);
    lv_obj_set_style_pad_all(volume_slider, 7, LV_PART_KNOB);
    lv_obj_set_ext_click_area(volume_slider, 16);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(volume_slider, volume_changed, LV_EVENT_RELEASED, NULL);
    static const unsigned presets[] = {30, 70, 100};
    static const char *preset_names[] = {"Quiet", "Normal", "Loud"};
    static const unsigned preset_colors[] = {COLOR_SKY, COLOR_MINT, COLOR_BUTTER};
    for (size_t i = 0; i < 3; ++i) {
        lv_obj_t *preset = button(volume_card, preset_names[i], 24 + (int)i * 136,
                                  132, 112, 44, preset_colors[i]);
        lv_obj_add_event_cb(preset, volume_preset, LV_EVENT_CLICKED, (void *)(uintptr_t)presets[i]);
    }
    lv_obj_add_flag(volume_sheet, LV_OBJ_FLAG_HIDDEN);

    if (lv_display_get_horizontal_resolution(lv_display_get_default()) == 466) {
        /* Keep the v3 palette, widgets and callbacks inside the round panel's chords. */
        lv_obj_set_pos(battery_label, 120, 30);
        lv_obj_set_pos(battery_status_label, 108, 61);
        lv_obj_set_size(battery_status_label, 140, 16);
        lv_label_set_long_mode(battery_status_label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(wifi_status_button, 244, 44);
        lv_obj_set_size(wifi_status_button, 124, 46);
        lv_obj_set_pos(wifi_connection_label, 30, 5);
        lv_obj_set_style_text_font(wifi_connection_label, LV_FONT_DEFAULT, 0);
        lv_obj_set_size(wifi_connection_label, 88, 16);
        lv_label_set_long_mode(wifi_connection_label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(wifi_ssid_label, 30, 24);
        lv_obj_set_size(wifi_ssid_label, 88, 18);
        lv_obj_set_pos(wifi_icon, 6, 15);
        lv_obj_set_pos(clock_label, 103, 84);
        lv_obj_set_pos(seconds_label, 242, 99);
        lv_obj_set_pos(hero_heading, 48, 133);
        lv_obj_set_width(hero_heading, 370);
        lv_obj_set_pos(conversation_status_label, 58, 326);
        lv_obj_set_width(conversation_status_label, 350);
        lv_obj_set_pos(conversation_hint, 74, 348);
        lv_obj_set_size(conversation_hint, 318, 18);
        lv_label_set_long_mode(conversation_hint, LV_LABEL_LONG_MODE_DOTS);
        /* Center the two controls as one group inside the circular safe area. */
        lv_obj_set_pos(action, 218, 374);
        lv_obj_set_size(action, 128, 40);
        lv_obj_set_pos(volume_button, 120, 374);
        lv_obj_set_size(volume_button, 86, 40);
        lv_obj_t *pages[] = {wifi_page, password_page, details_page, volume_sheet};
        for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i)
            lv_obj_set_size(pages[i], 466, 466);
        lv_obj_set_pos(lv_obj_get_child(wifi_page, 0), 99, 56);
        lv_obj_set_pos(wifi_close, 295, 54);
        lv_obj_set_size(wifi_close, 76, 40);
        lv_obj_set_pos(wifi_status_label, 68, 108);
        lv_obj_set_width(wifi_status_label, 330);
        lv_obj_set_pos(scan_button, 68, 150);
        lv_obj_set_size(scan_button, 330, 44);
        lv_obj_set_pos(ap_list, 68, 204);
        lv_obj_set_size(ap_list, 330, 180);

        lv_obj_set_pos(lv_obj_get_child(password_page, 0), 100, 50);
        lv_obj_set_pos(back, 298, 48);
        lv_obj_set_size(back, 72, 40);
        lv_obj_set_pos(selected_label, 78, 95);
        lv_obj_set_width(selected_label, 310);
        lv_obj_set_pos(password_input, 68, 122);
        lv_obj_set_size(password_input, 330, 46);
        lv_obj_set_pos(password_status_label, 68, 174);
        lv_obj_set_width(password_status_label, 210);
        lv_obj_set_pos(join, 290, 174);
        lv_obj_set_size(join, 108, 38);
        lv_obj_set_pos(password_keypad, 68, 220);
        lv_obj_set_size(password_keypad, 330, 166);
        lv_obj_set_style_pad_all(password_keypad_matrix, 5, LV_PART_MAIN);
        lv_obj_set_style_pad_row(password_keypad_matrix, 4, LV_PART_MAIN);
        lv_obj_set_style_pad_column(password_keypad_matrix, 3, LV_PART_MAIN);

        lv_obj_set_pos(lv_obj_get_child(details_page, 0), 82, 56);
        lv_obj_set_pos(details_close, 315, 54);
        lv_obj_set_size(details_close, 72, 40);
        lv_obj_set_pos(details_status, 68, 108);
        lv_obj_set_size(details_status, 330, 38);
        lv_obj_set_pos(user_card, 68, 152);
        lv_obj_set_size(user_card, 330, 100);
        lv_obj_set_size(user_message, 298, 50);
        lv_obj_set_pos(assistant_card, 68, 264);
        lv_obj_set_size(assistant_card, 330, 118);
        lv_obj_set_size(assistant_message, 298, 68);
        lv_obj_t *footer = lv_obj_get_child(details_page, 5);
        lv_obj_set_pos(footer, 93, 399);
        lv_obj_set_width(footer, 280);
        lv_label_set_long_mode(footer, LV_LABEL_LONG_MODE_DOTS);

        lv_obj_set_pos(volume_card, 68, 144);
        lv_obj_set_size(volume_card, 330, 196);
        lv_obj_set_pos(volume_done, 240, 12);
        lv_obj_set_size(volume_done, 72, 40);
        lv_obj_set_width(volume_status, 228);
        lv_obj_set_pos(volume_value, 258, 62);
        lv_obj_set_width(volume_value, 50);
        lv_obj_set_size(volume_slider, 274, 8);
        for (unsigned i = 0; i < 3; ++i) {
            lv_obj_t *preset = lv_obj_get_child(volume_card, 5 + i);
            lv_obj_set_pos(preset, 18 + (int)i * 100, 132);
            lv_obj_set_size(preset, 94, 44);
        }
    }

    init_volume_buttons();
    refresh(NULL);
    lv_timer_create(refresh, 100, NULL);
    stopwatch_display_unlock();
    return ESP_OK;
}

void ui_show_wifi_settings(void)
{
    if (stopwatch_display_lock(-1)) {
        show_wifi_page(true);
        stopwatch_display_unlock();
    }
}

