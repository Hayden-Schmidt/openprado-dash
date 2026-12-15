#include "display_driver.h"

#include "board_profile.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#if defined(BOARD_SHAPE_ROUND)
#include "esp_lcd_gc9a01.h"
#else
#include "esp_lcd_panel_st7789.h"
#endif

static const char *TAG = "display";
static const int kBufLines = 40;
static esp_lcd_panel_handle_t s_panel;
static bool s_lit;
static int s_brightness = 100;

// ---------------------------------------------------------------------------------------------
// Backlight. Round board: plain GPIO through LEDC PWM. Rect board: PWM register on the I/O expander.
#if defined(BOARD_HAS_IO_EXPANDER)
static i2c_master_dev_handle_t s_ioexp;
static uint8_t s_io_last = 0xF7;

static void ioexp_write(uint8_t reg, uint8_t val) {
    const uint8_t b[2] = {reg, val};
    (void)i2c_master_transmit(s_ioexp, b, 2, 50);
}
static void ioexp_init(void) {
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = BOARD_IOEXP_PIN_SDA,
        .scl_io_num = BOARD_IOEXP_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_IOEXP_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &s_ioexp));
    ioexp_write(0x02, 0xFF); // all outputs
    s_io_last = 0xF7;        // LCD_CS(0), LCD_RST(1), SD_CS(2) high; as Waveshare's example
    ioexp_write(0x03, s_io_last);
    ioexp_write(0x05, 0);    // backlight off
}
static void ioexp_out(int pin, int level) {
    if (level) s_io_last |= (uint8_t)(1u << pin); else s_io_last &= (uint8_t)~(1u << pin);
    ioexp_write(0x03, s_io_last);
}
static void backlight_apply(int pct) { ioexp_write(0x05, (uint8_t)(pct * 255 / 100)); }
#else
static void backlight_apply(int pct) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)(pct * 255 / 100));
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
#endif

void display_driver_hold_dark(void) {
#if defined(BOARD_HAS_IO_EXPANDER)
    ioexp_init(); // also leaves the backlight at 0
#else
    const ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                                   .timer_num = LEDC_TIMER_0, .freq_hz = 4000, .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    const ledc_channel_config_t c = {.gpio_num = BOARD_DISP_PIN_BL, .speed_mode = LEDC_LOW_SPEED_MODE,
                                     .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0, .hpoint = 0};
    ESP_ERROR_CHECK(ledc_channel_config(&c));
#endif
}

static bool on_color_trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    (void)io; (void)e;
    lv_display_flush_ready((lv_display_t *)ctx);
    return false;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    (void)disp;
    // LVGL RGB565 is little-endian; the panels clock the high byte first over SPI.
    lv_draw_sw_rgb565_swap(px_map, lv_area_get_size(area));
    esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);
}

void display_driver_init(void) {
    const spi_bus_config_t bus_cfg = {
        .sclk_io_num = BOARD_DISP_PIN_SCLK,
        .mosi_io_num = BOARD_DISP_PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BOARD_DISP_WIDTH * kBufLines * (int)sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(BOARD_DISP_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    lv_display_t *disp = lv_display_create(BOARD_DISP_WIDTH, BOARD_DISP_HEIGHT);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);

#if defined(BOARD_SHAPE_ROUND)
    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = BOARD_DISP_PIN_CS, .dc_gpio_num = BOARD_DISP_PIN_DC, .spi_mode = 0,
        .pclk_hz = 40 * 1000 * 1000, .trans_queue_depth = 10,
        .on_color_trans_done = on_color_trans_done, .user_ctx = disp,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_DISP_SPI_HOST, &io_cfg, &io));
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_DISP_PIN_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR, .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(io, &panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, true, false));
#else
    // Waveshare ESP32-C3-LCD-1.47: CS/RST are on the I/O expander (IO0/IO1), shared with the SD
    // card on the same SPI bus. We never use the SD card, so park SD_CS high and hold LCD_CS low.
    ioexp_out(2, 1);
    ioexp_out(0, 0);
    ioexp_out(1, 1); vTaskDelay(pdMS_TO_TICKS(20));
    ioexp_out(1, 0); vTaskDelay(pdMS_TO_TICKS(20));
    ioexp_out(1, 1); vTaskDelay(pdMS_TO_TICKS(120));

    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = -1, .dc_gpio_num = BOARD_DISP_PIN_DC, .spi_mode = 0,
        .pclk_hz = 40 * 1000 * 1000, // Waveshare uses 80 MHz; 40 is safer on jumper-free PCB and fast enough
        .trans_queue_depth = 10, .on_color_trans_done = on_color_trans_done, .user_ctx = disp,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_DISP_SPI_HOST, &io_cfg, &io));
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR, .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    // Waveshare's tuning table for this glass (from Vernon_ST7789T.c), applied over the stock init.
    static const struct { uint8_t cmd; uint8_t n; uint8_t d[14]; } tune[] = {
        {0xB0, 2, {0x00, 0xE8}},
        {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},
        {0xB7, 1, {0x75}},
        {0xBB, 1, {0x1A}},
        {0xC0, 1, {0x80}},
        {0xC2, 2, {0x01, 0xFF}},
        {0xC3, 1, {0x13}},
        {0xC4, 1, {0x20}},
        {0xC6, 1, {0x0F}},
        {0xD0, 2, {0xA4, 0xA1}},
        {0xE0, 14, {0xD0, 0x0D, 0x14, 0x0D, 0x0D, 0x09, 0x38, 0x44, 0x4E, 0x3A, 0x17, 0x18, 0x2F, 0x30}},
        {0xE1, 14, {0xD0, 0x09, 0x0F, 0x08, 0x07, 0x14, 0x37, 0x44, 0x4D, 0x38, 0x15, 0x16, 0x2C, 0x2E}},
    };
    for (size_t i = 0; i < sizeof(tune) / sizeof(tune[0]); ++i) {
        ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, tune[i].cmd, tune[i].d, tune[i].n));
    }
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel, BOARD_DISP_X_GAP, BOARD_DISP_Y_GAP));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, true, false));
#endif
    // Output stays off until the first frame is flushed (GRAM is garbage / last session's frame).
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, false));

    const size_t buf_px = (size_t)BOARD_DISP_WIDTH * kBufLines;
    void *b1 = heap_caps_malloc(buf_px * sizeof(uint16_t), MALLOC_CAP_DMA);
    void *b2 = heap_caps_malloc(buf_px * sizeof(uint16_t), MALLOC_CAP_DMA);
    ESP_ERROR_CHECK((b1 && b2) ? ESP_OK : ESP_ERR_NO_MEM);
    lv_display_set_buffers(disp, b1, b2, buf_px * sizeof(uint16_t), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_default(disp);
    ESP_LOGI(TAG, "panel %dx%d ready (dark)", BOARD_DISP_WIDTH, BOARD_DISP_HEIGHT);
}

void display_driver_backlight_on(void) {
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
    s_lit = true;
    backlight_apply(s_brightness);
}

void display_driver_set_brightness(int pct) {
    if (pct < 10) pct = 10;
    if (pct > 100) pct = 100;
    s_brightness = pct;
    if (s_lit) backlight_apply(pct);
}
