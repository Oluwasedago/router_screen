// router_screen bring-up firmware (Phase 2).
//
// Answers the "verify on arrival" list in docs/hardware.md:
//  - prints chip, flash and PSRAM, and every I2C device that answers
//  - draws a landscape test screen: 1 px border, corner labels, named colour
//    bars, so rotation, offsets and colour order can be checked by eye
//  - shows each touch as a dot and prints raw + mapped coordinates
//  - backlight: tap the bottom strip to set brightness; check dimming is smooth
//
// Serial commands (115200 baud, newline):
//   b <0-100>   backlight percent         r <0-3>   display rotation
//   t <0-7>     touch mapping bits        s         I2C scan
//   sweep       fade the backlight 0 -> 100 -> 0   h   help
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>

#include "board.h"
#include "hw.h"

namespace {

Arduino_DataBus* bus = new Arduino_ESP32SPI(LCD_DC, LCD_CS, LCD_SCLK, LCD_MOSI, LCD_MISO);
// Rotation 1 = landscape (480x320). Which way round is up is one of the
// things to check; rotation 3 is the other landscape option.
Arduino_GFX* gfx = new Arduino_ST7796(bus, LCD_RST, 1 /* rotation */, true /* IPS */, LCD_NATIVE_W, LCD_NATIVE_H);

constexpr int kStripH = 40;  // brightness strip at the bottom
uint8_t g_rotation = 1;
bool g_expanderOk = false, g_touchOk = false, g_displayOk = false;
uint8_t g_i2c[16];
int g_i2cCount = 0;
hw::TouchPoint g_last;

void drawStrip() {
  const int w = gfx->width(), y = gfx->height() - kStripH;
  gfx->fillRect(1, y, w - 2, kStripH - 1, RGB565(40, 26, 44));
  const int fill = (w - 2) * hw::backlightGet() / 100;
  gfx->fillRect(1, y, fill, kStripH - 1, RGB565(252, 127, 34));  // accent orange
  gfx->setTextSize(2);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setCursor(10, y + 12);
  gfx->printf("Backlight %3u%%  (tap here)", hw::backlightGet());
}

void drawInfo() {
  gfx->fillRect(170, 50, gfx->width() - 180, 180, RGB565_BLACK);
  gfx->setTextSize(1);
  gfx->setTextColor(RGB565_WHITE);
  int y = 54;
  auto line = [&](const String& s) {
    gfx->setCursor(174, y);
    gfx->print(s);
    y += 12;
  };
  line(String("Screen ") + gfx->width() + "x" + gfx->height() + "  rotation " + g_rotation);
  line(String("Touch map ") + hw::touchMapping() + (g_touchOk ? "" : "  (touch not found)"));
  line(String("Expander ") + (g_expanderOk ? "ok" : "NOT FOUND"));
  line(String("PSRAM ") + (ESP.getPsramSize() / 1024) + " KB  Flash " + (ESP.getFlashChipSize() / 1048576) + " MB");
  line(String("I2C devices: ") + g_i2cCount);
  for (int i = 0; i < g_i2cCount && i < 8; ++i) {
    char b[48];
    snprintf(b, sizeof b, "  0x%02X %s", g_i2c[i], hw::i2cName(g_i2c[i]));
    line(b);
  }
  if (g_last.pressed) {
    char b[48];
    snprintf(b, sizeof b, "Touch raw %u,%u -> %d,%d", g_last.rawX, g_last.rawY, g_last.x, g_last.y);
    line(b);
  }
}

void drawTestScreen() {
  const int w = gfx->width(), h = gfx->height();
  gfx->fillScreen(RGB565_BLACK);
  gfx->drawRect(0, 0, w, h, RGB565_WHITE);  // every edge pixel should be visible
  gfx->setTextSize(2);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setCursor(6, 6);
  gfx->print("TL");
  gfx->setCursor(w - 30, 6);
  gfx->print("TR");
  gfx->setCursor(6, h - kStripH - 22);
  gfx->print("BL");
  gfx->setCursor(w - 30, h - kStripH - 22);
  gfx->print("BR");

  // Named bars: if a name does not match its colour, colour order or
  // inversion is wrong.
  struct Bar { uint16_t c; const char* name; };
  const Bar bars[] = {{RGB565_RED, "RED"}, {RGB565_GREEN, "GREEN"}, {RGB565_BLUE, "BLUE"},
                      {RGB565_WHITE, "WHITE"}, {RGB565(252, 127, 34), "ORANGE"}};
  int y = 40;
  for (const Bar& b : bars) {
    gfx->fillRect(30, y, 120, 30, b.c);
    gfx->setTextSize(1);
    gfx->setTextColor(b.c == RGB565_WHITE ? RGB565_BLACK : RGB565_WHITE);
    gfx->setCursor(36, y + 11);
    gfx->print(b.name);
    y += 36;
  }
  drawInfo();
  drawStrip();
}

void applyRotation(uint8_t r) {
  g_rotation = r & 3;
  gfx->setRotation(g_rotation);
  hw::touchSetMapping(hw::touchMappingForRotation(g_rotation), gfx->width(), gfx->height());
  drawTestScreen();
}

void sweep() {
  const uint8_t keep = hw::backlightGet();
  for (int p = 0; p <= 100; ++p) {
    hw::backlightSet(p);
    delay(20);
  }
  for (int p = 100; p >= 0; --p) {
    hw::backlightSet(p);
    delay(20);
  }
  hw::backlightSet(keep);
}

void help() {
  Serial.println("commands: b <0-100> | r <0-3> | t <0-7> | s | sweep | h");
}

void handleSerial() {
  static String line;
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c != '\n' && c != '\r') {
      line += c;
      continue;
    }
    line.trim();
    if (line.isEmpty()) continue;
    const int arg = line.length() > 2 ? line.substring(2).toInt() : -1;
    if (line == "s") {
      g_i2cCount = hw::i2cScan(Serial, g_i2c, sizeof g_i2c);
      drawInfo();
    } else if (line == "sweep") {
      sweep();
    } else if (line.startsWith("b ") && arg >= 0) {
      hw::backlightSet(arg);
      drawStrip();
      Serial.printf("backlight %d%% duty %lu\n", hw::backlightGet(),
                    static_cast<unsigned long>(hw::backlightDutyFor(hw::backlightGet())));
    } else if (line.startsWith("r ") && arg >= 0) {
      applyRotation(arg);
      Serial.printf("rotation %u, screen %dx%d, touch map %u\n", g_rotation, gfx->width(), gfx->height(),
                    hw::touchMapping());
    } else if (line.startsWith("t ") && arg >= 0) {
      hw::touchSetMapping(arg, gfx->width(), gfx->height());
      Serial.printf("touch map %u (swap=%d mirrorX=%d mirrorY=%d)\n", hw::touchMapping(), arg & 1, (arg >> 1) & 1,
                    (arg >> 2) & 1);
      drawInfo();
    } else {
      help();
    }
    line = "";
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(1500);  // give USB CDC time to come up so the boot report is not lost
  Serial.println("\nrouter_screen bring-up");
  Serial.printf("chip %s rev %d, %d cores, %lu MHz\n", ESP.getChipModel(), ESP.getChipRevision(), ESP.getChipCores(),
                static_cast<unsigned long>(ESP.getCpuFreqMHz()));
  Serial.printf("flash %lu MB, PSRAM %lu KB\n", static_cast<unsigned long>(ESP.getFlashChipSize() / 1048576),
                static_cast<unsigned long>(ESP.getPsramSize() / 1024));

  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  Serial.println("I2C scan:");
  g_i2cCount = hw::i2cScan(Serial, g_i2c, sizeof g_i2c);

  hw::backlightBegin();  // dark until the panel shows something
  g_expanderOk = hw::expanderBegin() && hw::lcdReset();
  Serial.printf("expander + LCD reset: %s\n", g_expanderOk ? "ok" : "FAILED");

  g_displayOk = gfx->begin();
  Serial.printf("display begin: %s\n", g_displayOk ? "ok" : "FAILED");
  g_touchOk = hw::touchBegin();
  Serial.printf("touch: %s\n", g_touchOk ? "ok" : "not found");

  applyRotation(g_rotation);
  hw::backlightSet(60);
  drawStrip();
  help();
}

void loop() {
  handleSerial();

  static uint32_t lastPoll = 0;
  if (millis() - lastPoll < 20) return;  // ~50 Hz touch polling
  lastPoll = millis();

  hw::TouchPoint p;
  if (!hw::touchRead(p) || !p.pressed) return;
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint > 100) {
    Serial.printf("touch raw %u,%u -> %d,%d\n", p.rawX, p.rawY, p.x, p.y);
    lastPrint = millis();
  }
  g_last = p;
  if (p.y >= gfx->height() - kStripH) {
    const int pct = constrain(p.x * 100 / (gfx->width() - 1), 0, 100);
    if (pct != hw::backlightGet()) {
      hw::backlightSet(pct);
      drawStrip();
    }
  } else {
    gfx->fillCircle(p.x, p.y, 3, RGB565(91, 141, 184));
    static uint32_t lastInfo = 0;
    if (millis() - lastInfo > 250) {
      drawInfo();
      lastInfo = millis();
    }
  }
}
