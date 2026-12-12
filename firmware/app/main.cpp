// router_screen app: LVGL Home screen with fake data (roadmap step 3).
// Display path as verified in bring-up: ST7796 over SPI mode 0, landscape
// rotation 1, touch mapping 5. Live router data comes later (step 4).
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include "board.h"
#include "hw.h"
#include "model.h"
#include "ui.h"

namespace {

constexpr uint8_t kRotation = 1;
constexpr int32_t kLcdSpiHz = 40000000;
constexpr int kW = 480, kH = 320, kBufLines = 40;

Arduino_DataBus* bus = new Arduino_HWSPI(LCD_DC, LCD_CS, LCD_SCLK, LCD_MOSI, LCD_MISO);
Arduino_ST7796* gfx = new Arduino_ST7796(bus, LCD_RST, kRotation, true /* IPS */, LCD_NATIVE_W, LCD_NATIVE_H);

// Same order as the bring-up firmware: CS is tied low, so the panel needs SPI
// mode 0 and the bus must be up before the reset (see docs/hardware.md).
bool displayBegin() {
  bus->begin(kLcdSpiHz, SPI_MODE0);
  const bool reset = hw::expanderBegin() && hw::lcdReset();
  return gfx->begin(kLcdSpiHz, SPI_MODE0) && reset;
}

void flush(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  gfx->draw16bitRGBBitmap(a->x1, a->y1, reinterpret_cast<uint16_t*>(px), lv_area_get_width(a),
                          lv_area_get_height(a));
  lv_display_flush_ready(disp);
}

void readTouch(lv_indev_t*, lv_indev_data_t* data) {
  static hw::TouchPoint last;
  hw::TouchPoint p;
  if (hw::touchRead(p) && p.pressed) {
    last = p;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
  data->point.x = last.x;
  data->point.y = last.y;
}

// ---- Fake data (like the simulator's traffic model) ----
constexpr double kLineDown = 100, kLineUp = 40;  // example line, Mbit/s
ui::HomeData g_d;
double g_tgtDn = 14, g_tgtUp = 4, g_peakDn = 0, g_peakUp = 0;
int g_moodIdx = 0;

double rnd() { return static_cast<double>(esp_random()) / 4294967295.0; }

void newTargets() {
  auto pick = [](double max, double& tgt) {
    if (rnd() < 0.3 || tgt < max * 0.02) tgt = max * (0.03 + rnd() * (rnd() < 0.25 ? 0.8 : 0.3));
  };
  const double fac = g_moodIdx == 1 ? 0.25 : (g_moodIdx >= 2 ? 0 : 1);
  pick(kLineDown * fac, g_tgtDn);
  pick(kLineUp * fac, g_tgtUp);
  if (fac == 0) g_tgtDn = g_tgtUp = 0;
}

void applyMood() {
  static const model::Mood moods[5] = {model::Mood::Happy, model::Mood::Meh, model::Mood::Worried,
                                       model::Mood::Down, model::Mood::Rebooting};
  static const char* const subs[5] = {"Fibre online - up 12d 06h", "Latency 140 ms - speed at 25 % of normal",
                                      "Router is fine, the line is not", "Last seen 0:42 ago",
                                      "Back in about 1:10"};
  g_d.mood = moods[g_moodIdx];
  g_d.moodSub = subs[g_moodIdx];
  const bool down = g_moodIdx >= 3;
  g_d.devices = down ? -1 : 14;
  g_d.latencyMs = g_moodIdx == 0 ? 4 : (g_moodIdx == 1 ? 140 : -1);
  g_d.radiosOn = down ? -1 : 4;
  g_d.radiosTotal = 4;
  newTargets();
}

void tick() {
  static uint32_t lastTarget = 0, lastStep = 0;
  const uint32_t now = millis();
  if (now - lastTarget > 2000) {
    lastTarget = now;
    newTargets();
  }
  if (now - lastStep < 50) return;
  lastStep = now;
  g_d.downMbps += (g_tgtDn - g_d.downMbps) * 0.12;
  g_d.upMbps += (g_tgtUp - g_d.upMbps) * 0.12;
  if (g_d.downMbps > g_peakDn) g_peakDn = g_d.downMbps;
  if (g_d.upMbps > g_peakUp) g_peakUp = g_d.upMbps;
  g_d.downBase = max(kLineDown, g_peakDn);
  g_d.upBase = max(kLineUp, g_peakUp);
  const uint32_t mins = 12 * 60 + now / 60000;  // fake clock from 12:00 (no NTP yet)
  snprintf(g_d.clock, sizeof g_d.clock, "%02lu:%02lu", static_cast<unsigned long>((mins / 60) % 24),
           static_cast<unsigned long>(mins % 60));
  ui::showHome(g_d);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  hw::backlightBegin();
  const bool disp = displayBegin();
  const bool touch = hw::touchBegin();
  hw::touchSetMapping(hw::touchMappingForRotation(kRotation), kW, kH);
  gfx->fillScreen(RGB565(0xF2, 0xF5, 0xF9));

  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });
  lv_display_t* d = lv_display_create(kW, kH);
  const size_t bytes = kW * kBufLines * 2;
  void* b1 = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  void* b2 = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  lv_display_set_buffers(d, b1, b2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush);
  lv_indev_t* in = lv_indev_create();
  lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(in, readTouch);

  g_d.ssid = "HomeNet";  // example names (keep real ones out of git)
  g_d.guestSsid = "HomeNet-Guest";
  ui::begin();
  ui::onMoodTap([] {
    g_moodIdx = (g_moodIdx + 1) % 5;
    applyMood();
  });
  applyMood();
  ui::showHome(g_d);
  hw::backlightSet(70);
  Serial.printf("router_screen home: display %s, touch %s, buffers %s\n", disp ? "ok" : "FAILED",
                touch ? "ok" : "not found", (b1 && b2) ? "ok" : "FAILED");
}

void loop() {
  tick();
  lv_timer_handler();
  delay(5);
}
