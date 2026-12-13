// Waveshare ESP32-S3-Touch-LCD-3.5 pin map and chip addresses.
//
// Source: Waveshare's own examples (github.com/waveshareteam/ESP32-S3-Touch-LCD-3.5,
// Arduino 08_gfx_helloworld and ESP-IDF 02_lvgl_example). These are the
// vendor's values, NOT verified on our board yet. The repo notes V1 and V2
// PCB revisions; check the marking on the board against these on arrival.
#pragma once

// ---- Display: ST7796 over SPI, native 320x480 portrait ----
#define LCD_SCLK 5
#define LCD_MOSI 1
#define LCD_MISO 2   // Arduino example uses 2; ESP-IDF example leaves it unconnected
#define LCD_DC 3
#define LCD_CS -1    // not connected (panel CS tied low)
#define LCD_RST -1   // reset is on the I/O expander, see below
#define LCD_NATIVE_W 320
#define LCD_NATIVE_H 480

// ---- Backlight: PWM straight from the ESP32 (LEDC), not via the PMU ----
#define LCD_BL 6
#define LCD_BL_PWM_HZ 5000
#define LCD_BL_PWM_BITS 10

// ---- Shared I2C bus ----
#define I2C_SDA 8
#define I2C_SCL 7

// ---- I/O expander TCA9554 ----
#define TCA9554_ADDR 0x20
#define TCA9554_PIN_LCD_RST 1
#define TCA9554_PIN_PA 7     // NS4150B speaker amplifier enable, active high (V2 schematic net PA_CTRL)

// ---- Audio: ES8311 codec (I2C control, I2S data) -> NS4150B -> speaker ----
// From Waveshare's audio example and the V2 schematic; expected, not yet verified.
#define I2S_MCLK 12
#define I2S_BCLK 13
#define I2S_LRCK 15
#define I2S_DOUT 16  // ESP32 -> codec DAC (speaker)
#define I2S_DIN 14   // codec ADC -> ESP32 (microphone, unused)

// ---- Touch: FT6336, INT and RST not wired to the ESP32 (polled) ----
#define TOUCH_ADDR 0x38

// ---- Other I2C chips (standard addresses for these parts; expected) ----
#define AXP2101_ADDR 0x34
#define PCF85063_ADDR 0x51
#define QMI8658_ADDR_A 0x6B
#define QMI8658_ADDR_B 0x6A
#define ES8311_ADDR 0x18

// ---- Buttons ----
#define PIN_BOOT_BUTTON 0
