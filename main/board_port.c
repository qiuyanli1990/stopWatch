/* M5Stack StopWatch C152 board backend.
 * Pin map and panel sequence: M5StopWatch-UserDemo, MIT (see THIRD_PARTY.md).
 */
#include "board_port.h"
#include "audio_format.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "STOPWATCH"
#define DISPLAY_SIZE 466
#define DRAW_LINES 16
static i2c_master_bus_handle_t bus;
static bool board_ready;
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t panel_io;
static lv_display_t *display;
static i2c_master_dev_handle_t touch;
static SemaphoreHandle_t lv_mutex;
static i2s_chan_handle_t tx_channel, rx_channel;
static const audio_codec_data_if_t *data_if;
static esp_codec_dev_handle_t speaker, microphone;

esp_err_t stopwatch_board_init(void)
{
    if (board_ready) return ESP_OK;
    if (!bus) {
        const i2c_master_bus_config_t config = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = GPIO_NUM_47,
            .scl_io_num = GPIO_NUM_48,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&config, &bus), TAG, "I2C bus");
    }
    ESP_RETURN_ON_ERROR(stopwatch_power_init(bus), TAG, "Power initialization");
    board_ready = true;
    return ESP_OK;
}

i2c_master_bus_handle_t stopwatch_i2c_get_handle(void) { return bus; }

bool stopwatch_display_lock(int32_t timeout_ms)
{
    return lv_mutex && xSemaphoreTakeRecursive(lv_mutex,
        timeout_ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
void stopwatch_display_unlock(void) { xSemaphoreGiveRecursive(lv_mutex); }

static uint32_t tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool color_done(esp_lcd_panel_io_handle_t io,
                       esp_lcd_panel_io_event_data_t *event, void *context)
{
    (void)io; (void)event;
    lv_display_flush_ready(context);
    return false;
}

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels)
{
    const unsigned count = lv_area_get_width(area) * lv_area_get_height(area);
    lv_draw_sw_rgb565_swap(pixels, count);
    esp_err_t result = esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1,
                                                area->x2 + 1, area->y2 + 1, pixels);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "Panel transfer: %s", esp_err_to_name(result));
        lv_display_flush_ready(disp);
    }
}

static void align_area(lv_event_t *event)
{
    lv_area_t *area = lv_event_get_param(event);
    /* CO5300 RGB565 transfers require even starts and lengths. */
    area->x1 &= ~1; area->y1 &= ~1;
    area->x2 |= 1; area->y2 |= 1;
}

static void read_touch(lv_indev_t *input, lv_indev_data_t *data)
{
    (void)input;
    uint8_t reg = 0, bytes[7];
    data->state = LV_INDEV_STATE_RELEASED;
    if (i2c_master_transmit_receive(touch, &reg, 1, bytes, sizeof(bytes), 20) != ESP_OK) return;
    unsigned event = bytes[3] >> 6;
    if (bytes[2] && (event == 0 || event == 2)) {
        int x = ((bytes[3] & 0x0F) << 8) | bytes[4];
        int y = ((bytes[5] & 0x0F) << 8) | bytes[6];
        if (x >= DISPLAY_SIZE || y >= DISPLAY_SIZE) return;
        data->point.x = x; data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    }
}

static void display_task(void *arg)
{
    (void)arg;
    for (;;) {
        stopwatch_display_lock(-1);
        uint32_t delay_ms = lv_timer_handler();
        stopwatch_display_unlock();
        if (delay_ms < 5) delay_ms = 5;
        if (delay_ms > 20) delay_ms = 20;
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

static const co5300_lcd_init_cmd_t commands[] = {
        {0x11, NULL, 0, 150},
        {0xC4, (uint8_t[]){0x80}, 1, 0},
        {0x35, (uint8_t[]){0x80}, 1, 0},
        {0x44, (uint8_t[]){0x01, 0xD2}, 2, 0},
        {0x53, (uint8_t[]){0x20}, 1, 0},
        {0x20, NULL, 0, 0},
        {0x36, (uint8_t[]){0x00}, 1, 0},
        {0x51, (uint8_t[]){0xA0}, 1, 0},
        {0x29, NULL, 0, 0},
    };

static esp_err_t init_display(void)
{
    ESP_RETURN_ON_FALSE(board_ready, ESP_ERR_INVALID_STATE, TAG, "Board is not initialized");
    ESP_RETURN_ON_ERROR(stopwatch_panel_reset(), TAG, "Panel/touch reset");
    spi_bus_config_t spi = CO5300_PANEL_BUS_QSPI_CONFIG(40, 41, 42, 46, 45,
                                                       DISPLAY_SIZE * DRAW_LINES * 2);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &spi, SPI_DMA_CH_AUTO), TAG, "QSPI bus");
    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_mutex = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(lv_mutex, ESP_ERR_NO_MEM, TAG, "LVGL mutex");
    display = lv_display_create(DISPLAY_SIZE, DISPLAY_SIZE);
    ESP_RETURN_ON_FALSE(display, ESP_ERR_NO_MEM, TAG, "LVGL display");
    esp_lcd_panel_io_spi_config_t io = CO5300_PANEL_IO_QSPI_CONFIG(39, color_done, display);
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                                &io, &panel_io), TAG, "Panel IO");
    co5300_vendor_config_t vendor = {
        .init_cmds = commands,
        .init_cmds_size = sizeof(commands) / sizeof(commands[0]),
        .flags.use_qspi_interface = true,
    };
    const esp_lcd_panel_dev_config_t config = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_co5300(panel_io, &config, &panel), TAG, "CO5300");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "Panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, 6, 0), TAG, "Panel offset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "Display on");
    const size_t size = DISPLAY_SIZE * DRAW_LINES * 2;
    void *first = heap_caps_malloc(size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *second = heap_caps_malloc(size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!first || !second) {
        heap_caps_free(first); heap_caps_free(second);
        return ESP_ERR_NO_MEM;
    }
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, first, second, size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_display_add_event_cb(display, align_area, LV_EVENT_INVALIDATE_AREA, NULL);
    const i2c_device_config_t touch_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x15,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &touch_config, &touch), TAG, "CST820B");
    ESP_RETURN_ON_ERROR(i2c_master_probe(bus, 0x15, 100), TAG, "Touch probe");
    lv_indev_t *indev = lv_indev_create();
    ESP_RETURN_ON_FALSE(indev, ESP_ERR_NO_MEM, TAG, "Touch input");
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, display);
    lv_indev_set_read_cb(indev, read_touch);
    if (xTaskCreate(display_task, "lvgl", 6144, NULL, 4, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "CO5300 466x466 + CST820B ready");
    return ESP_OK;
}

lv_display_t *stopwatch_display_start(void)
{
    /* Initialization is attempted once; app startup reports an incomplete setup. */
    static bool attempted;
    static bool success;
    if (!attempted) { attempted = true; success = init_display() == ESP_OK; }
    return success ? display : NULL;
}

esp_err_t stopwatch_display_brightness_set(int percent)
{
    if (percent < 0 || percent > 100) return ESP_ERR_INVALID_ARG;
    if (!panel) return ESP_ERR_INVALID_STATE;
    return esp_lcd_panel_co5300_set_brightness(panel, percent);
}

static esp_err_t init_audio(void)
{
    if (data_if) return ESP_OK;
    ESP_RETURN_ON_FALSE(board_ready, ESP_ERR_INVALID_STATE, TAG, "Board is not initialized");
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.auto_clear = true;
    channel.dma_frame_num = STOPWATCH_I2S_DMA_FRAMES;
    channel.dma_desc_num = STOPWATCH_I2S_DMA_DESCRIPTORS;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&channel, &tx_channel, &rx_channel), TAG, "I2S channels");
    const i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(STOPWATCH_AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = 18, .bclk = 17, .ws = 15, .dout = 21, .din = 16},
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx_channel, &config), TAG, "I2S TX");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx_channel, &config), TAG, "I2S RX");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx_channel), TAG, "TX enable");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx_channel), TAG, "RX enable");
    audio_codec_i2s_cfg_t data = {
        .port = I2S_NUM_0, .tx_handle = tx_channel, .rx_handle = rx_channel,
    };
    data_if = audio_codec_new_i2s_data(&data);
    return data_if ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_codec_dev_handle_t create_codec(esp_codec_dev_type_t type)
{
    if (init_audio() != ESP_OK) return NULL;
    audio_codec_i2c_cfg_t control = {.addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = bus};
    const audio_codec_ctrl_if_t *ctrl = audio_codec_new_i2c_ctrl(&control);
    const audio_codec_gpio_if_t *gpio = audio_codec_new_gpio();
    if (!ctrl || !gpio) return NULL;
    static bool reset_done;
    if (!reset_done) {
        uint8_t reset_value = 0x1f;
        if (ctrl->write_reg(ctrl, 0x00, 1, &reset_value, 1) != ESP_CODEC_DEV_OK) {
            audio_codec_delete_ctrl_if(ctrl);
            audio_codec_delete_gpio_if(gpio);
            return NULL;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
        reset_done = true;
        ESP_LOGI(TAG, "ES8311 software reset complete (5 ms)");
    }
    es8311_codec_cfg_t config = {
        .ctrl_if = ctrl, .gpio_if = gpio,
#if CONFIG_MYBOT_CLOUD_3A
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
#else
        .codec_mode = type == ESP_CODEC_DEV_TYPE_OUT ? ESP_CODEC_DEV_WORK_MODE_DAC : ESP_CODEC_DEV_WORK_MODE_ADC,
#endif
        .pa_pin = GPIO_NUM_NC,
        .use_mclk = false,
        .hw_gain = {.pa_voltage = 5.0f, .codec_dac_voltage = 3.3f},
        /* Cloud 3A uses the exact RTSA playback PCM as its reference channel.
         * The StopWatch ES8311 DAC-reference capture was silent in hardware. */
#if CONFIG_MYBOT_CLOUD_3A
        .no_dac_ref = true,
#else
        .no_dac_ref = false,
#endif
    };
    const audio_codec_if_t *codec = es8311_codec_new(&config);
    if (!codec) return NULL;
#if CONFIG_MYBOT_CLOUD_3A
    (void)type;
    esp_codec_dev_cfg_t device = {.dev_type = ESP_CODEC_DEV_TYPE_IN_OUT, .codec_if = codec, .data_if = data_if};
#else
    esp_codec_dev_cfg_t device = {.dev_type = type, .codec_if = codec, .data_if = data_if};
#endif
    esp_codec_dev_handle_t handle = esp_codec_dev_new(&device);
    if (handle) {
        ESP_LOGI(TAG, "ES8311 configured: BCLK-derived clock, %u Hz, %u capture channel(s), "
                 "DMA=%ux%u frames (60 ms), PA=IOE10",
                 STOPWATCH_AUDIO_SAMPLE_RATE, STOPWATCH_CAPTURE_CHANNELS,
                 STOPWATCH_I2S_DMA_DESCRIPTORS, STOPWATCH_I2S_DMA_FRAMES);
    }
    return handle;
}

esp_codec_dev_handle_t stopwatch_audio_codec_speaker_init(void)
{
    if (!speaker && stopwatch_speaker_enable(true) == ESP_OK) speaker = create_codec(ESP_CODEC_DEV_TYPE_OUT);
    if (!speaker) stopwatch_speaker_enable(false);
    return speaker;
}
esp_codec_dev_handle_t stopwatch_audio_codec_microphone_init(void)
{
#if CONFIG_MYBOT_CLOUD_3A
    microphone = stopwatch_audio_codec_speaker_init();
#else
    if (!microphone) microphone = create_codec(ESP_CODEC_DEV_TYPE_IN);
#endif
    return microphone;
}

esp_err_t stopwatch_iot_button_create(button_handle_t buttons[], int *count, int capacity)
{
    if (!buttons || !count || capacity < STOPWATCH_BUTTON_NUM) return ESP_ERR_INVALID_ARG;
    *count = 0;
    const button_config_t button = {.long_press_time = 1500, .short_press_time = 50};
    const gpio_num_t pins[STOPWATCH_BUTTON_NUM] = {GPIO_NUM_2, GPIO_NUM_1};
    for (int i = 0; i < STOPWATCH_BUTTON_NUM; ++i) {
        const button_gpio_config_t gpio = {.gpio_num = pins[i], .active_level = 0};
        esp_err_t result = iot_button_new_gpio_device(&button, &gpio, &buttons[i]);
        if (result != ESP_OK) {
            for (int j = 0; j < i; ++j) {
                iot_button_delete(buttons[j]);
                buttons[j] = NULL;
            }
            return result;
        }
    }
    *count = STOPWATCH_BUTTON_NUM;
    return ESP_OK;
}
