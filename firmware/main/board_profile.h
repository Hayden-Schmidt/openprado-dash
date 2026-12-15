#pragma once
// Compile-time board profile (OpenApex mechanism). Exactly one BOARD_PROFILE_* must be defined.
//   BOARD_SHAPE_ROUND / BOARD_SHAPE_RECT   - layout set
//   BOARD_HAS_TOUCH                        - touch navigation available
//   BOARD_DISP_WIDTH/HEIGHT                - panel pixels (logical, portrait)

#if defined(BOARD_PROFILE_C3_GC9A01_128)
// ESP32-C3 1.28" round, GC9A01 240x240, CST816 touch. Pins from OpenApex prototype profile.
#define BOARD_SHAPE_ROUND 1
#define BOARD_HAS_TOUCH 1
#define BOARD_DISP_WIDTH 240
#define BOARD_DISP_HEIGHT 240
#define BOARD_DISP_SPI_HOST SPI2_HOST
#define BOARD_DISP_PIN_SCLK 6
#define BOARD_DISP_PIN_MOSI 7
#define BOARD_DISP_PIN_DC 2
#define BOARD_DISP_PIN_CS 10
#define BOARD_DISP_PIN_RST (-1)
#define BOARD_DISP_PIN_BL 3
#define BOARD_TOUCH_PIN_SDA 4
#define BOARD_TOUCH_PIN_SCL 5
#define BOARD_TOUCH_PIN_INT 0

#elif defined(BOARD_PROFILE_C3_LCD_147)
// Waveshare ESP32-C3-LCD-1.47 (SKU 34663): 172x320 ST7789-family, NO touch.
// Source: waveshareteam/ESP32-C3-LCD-1.47 example/ESP-IDF (ST7789.h, io_extension.c).
// LCD CS (IO0), LCD RST (IO1), SD CS (IO2) and the backlight PWM (reg 0x05) all live on a CH32V003
// I2C I/O expander (addr 0x24, SDA 4, SCL 3). Waveshare's examples drive a 180-wide window with
// x_gap 30; the glass is 172 px, so we use 172 with the gap centred (34). If the picture is
// shifted by a few px on the real panel, tune BOARD_DISP_X_GAP only.
#define BOARD_SHAPE_RECT 1
#define BOARD_HAS_TOUCH 0
#define BOARD_DISP_WIDTH 172
#define BOARD_DISP_HEIGHT 320
#define BOARD_DISP_X_GAP 34
#define BOARD_DISP_Y_GAP 0
#define BOARD_DISP_SPI_HOST SPI2_HOST
#define BOARD_DISP_PIN_SCLK 7
#define BOARD_DISP_PIN_MOSI 5
#define BOARD_DISP_PIN_DC 8
#define BOARD_HAS_IO_EXPANDER 1
#define BOARD_IOEXP_PIN_SDA 4
#define BOARD_IOEXP_PIN_SCL 3
#define BOARD_IOEXP_ADDR 0x24

#else
#error "No BOARD_PROFILE_* defined"
#endif
