// Standalone panel test: no graphics library. Uses the ESP-IDF SPI master
// driver with the settings from Waveshare's ESP-IDF example (SPI2, mode 0,
// BGR, colour inversion on, their ST7796 init table) and cycles red, green,
// blue like the factory demo. Build with: pio run -e paneltest -t upload
#include <Arduino.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>

#include "board.h"

namespace {

spi_device_handle_t g_dev;
int g_mhz = 40;

void tx(const uint8_t* data, size_t len, bool isData) {
  if (len == 0) return;
  gpio_set_level(static_cast<gpio_num_t>(LCD_DC), isData ? 1 : 0);
  spi_transaction_t t = {};
  t.length = len * 8;
  t.tx_buffer = data;
  ESP_ERROR_CHECK(spi_device_polling_transmit(g_dev, &t));
}

void cmd(uint8_t c, std::initializer_list<uint8_t> params = {}, uint32_t waitMs = 0) {
  tx(&c, 1, false);
  uint8_t buf[16];
  size_t n = 0;
  for (uint8_t p : params) buf[n++] = p;
  tx(buf, n, true);
  if (waitMs) delay(waitMs);
}

bool expanderLcdReset() {
  auto wr = [](uint8_t reg, uint8_t v) {
    Wire.beginTransmission(TCA9554_ADDR);
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
  };
  auto rd = [](uint8_t reg) -> int {
    Wire.beginTransmission(TCA9554_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(TCA9554_ADDR, 1) != 1) return -1;
    return Wire.read();
  };
  const int out = rd(1), cfg = rd(3);
  Serial.printf("TCA9554 out=0x%02X cfg=0x%02X\n", out, cfg);
  if (out < 0 || cfg < 0) return false;
  const uint8_t bit = 1u << TCA9554_PIN_LCD_RST;
  bool ok = wr(1, out & ~bit) && wr(3, cfg & ~bit);  // drive low (as the ESP-IDF example)
  delay(100);
  ok = wr(1, out | bit) && ok;
  delay(100);
  Serial.printf("TCA9554 after: out=0x%02X cfg=0x%02X\n", rd(1), rd(3));
  return ok;
}

void panelInit() {
  cmd(0x01, {}, 120);  // SWRESET (reset pin is on the expander; also done above)
  cmd(0x11, {}, 120);  // SLPOUT
  cmd(0x36, {0x08});   // MADCTL: BGR
  cmd(0x3A, {0x55});   // COLMOD: 16 bit
  // Waveshare's vendor_specific_init_default (esp_lcd_st7796.c)
  cmd(0xF0, {0xC3});
  cmd(0xF0, {0x96});
  cmd(0xB4, {0x01});
  cmd(0xB7, {0xC6});
  cmd(0xC0, {0x80, 0x45});
  cmd(0xC1, {0x13});
  cmd(0xC2, {0xA7});
  cmd(0xC5, {0x0A});
  cmd(0xE8, {0x40, 0x8A, 0x00, 0x00, 0x29, 0x19, 0xA5, 0x33});
  cmd(0xE0, {0xD0, 0x08, 0x0F, 0x06, 0x06, 0x33, 0x30, 0x33, 0x47, 0x17, 0x13, 0x13, 0x2B, 0x31});
  cmd(0xE1, {0xD0, 0x0A, 0x11, 0x0B, 0x09, 0x07, 0x2F, 0x33, 0x47, 0x38, 0x15, 0x16, 0x2C, 0x32});
  cmd(0xF0, {0x3C});
  cmd(0xF0, {0x69}, 120);
  cmd(0x21);  // INVON
  cmd(0x29);  // DISPON
}

void fill(uint16_t rgb565) {
  cmd(0x2A, {0, 0, (LCD_NATIVE_W - 1) >> 8, (LCD_NATIVE_W - 1) & 0xFF});
  cmd(0x2B, {0, 0, (LCD_NATIVE_H - 1) >> 8, (LCD_NATIVE_H - 1) & 0xFF});
  cmd(0x2C);
  static uint8_t line[LCD_NATIVE_W * 2];
  for (int i = 0; i < LCD_NATIVE_W; ++i) {
    line[2 * i] = rgb565 >> 8;
    line[2 * i + 1] = rgb565 & 0xFF;
  }
  for (int y = 0; y < LCD_NATIVE_H; ++y) tx(line, sizeof line, true);
}

void spiStart(int mhz) {
  static bool busUp = false;
  if (busUp) {
    spi_bus_remove_device(g_dev);
  } else {
    spi_bus_config_t bus = {};
    bus.mosi_io_num = LCD_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = LCD_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = LCD_NATIVE_W * 2 + 8;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    busUp = true;
  }
  spi_device_interface_config_t dev = {};
  dev.clock_speed_hz = mhz * 1000000;
  dev.mode = 0;
  dev.spics_io_num = -1;
  dev.queue_size = 4;
  ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &g_dev));
  g_mhz = mhz;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\npaneltest (ESP-IDF SPI, Waveshare settings)");
  gpio_reset_pin(static_cast<gpio_num_t>(LCD_DC));
  gpio_set_direction(static_cast<gpio_num_t>(LCD_DC), GPIO_MODE_OUTPUT);
  pinMode(LCD_BL, OUTPUT);
  digitalWrite(LCD_BL, HIGH);
  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  Serial.printf("expander reset: %s\n", expanderLcdReset() ? "ok" : "FAILED");
  spiStart(40);
  panelInit();
  Serial.println("init sent; cycling red/green/blue. Send a number (MHz) to re-init at that clock.");
}

void loop() {
  static const struct { uint16_t c; const char* n; } colours[] = {
      {0xF800, "red"}, {0x07E0, "green"}, {0x001F, "blue"}, {0xFFFF, "white"}};
  static int i = 0;
  static uint32_t last = 0;
  if (Serial.available()) {
    const int mhz = Serial.parseInt();
    if (mhz > 0 && mhz <= 80) {
      expanderLcdReset();
      spiStart(mhz);
      panelInit();
      Serial.printf("re-init at %d MHz\n", mhz);
    }
  }
  if (millis() - last < 1500) return;
  last = millis();
  fill(colours[i].c);
  Serial.printf("filled %s @ %d MHz\n", colours[i].n, g_mhz);
  i = (i + 1) % 4;
}
