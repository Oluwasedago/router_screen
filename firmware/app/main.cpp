// router_screen app: all pages in LVGL with fake data (roadmap step 3).
// Display path as verified in bring-up: ST7796 over SPI mode 0, landscape
// rotation 1, touch mapping 5. Live router data comes later (step 4).
// Every value below is example data, kept anonymous.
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
  const bool pressed = hw::touchRead(p) && p.pressed;
  if (pressed) last = p;
  const bool swallow = ui::touch(pressed, millis());
  data->state = (pressed && !swallow) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = last.x;
  data->point.y = last.y;
}

// ---- Fake data ----
ui::State g_st;
enum class Scn { Ok, Slow, WanDown, RouterDown, Rebooting };
Scn g_scn = Scn::Ok;
double g_tgtDn = 14, g_tgtUp = 4, g_peakDn = 0, g_peakUp = 0;
uint32_t g_rebootUntil = 0, g_since = 0;

double rnd() { return static_cast<double>(esp_random()) / 4294967295.0; }

void newTargets() {
  const double fac = g_scn == Scn::Ok ? 1 : (g_scn == Scn::Slow ? 0.25 : 0);
  auto pick = [&](double max, double& tgt) {
    if (fac == 0) tgt = 0;
    else if (rnd() < 0.3 || tgt < max * 0.02) tgt = max * (0.03 + rnd() * (rnd() < 0.25 ? 0.8 : 0.3));
  };
  pick(g_st.lineDn * fac, g_tgtDn);
  pick(g_st.lineUp * fac, g_tgtUp);
}

std::string mmss(uint32_t s) {
  char b[12];
  snprintf(b, sizeof b, "%lu:%02lu", static_cast<unsigned long>(s / 60), static_cast<unsigned long>(s % 60));
  return b;
}

void fillAboutScreen() {
  g_st.aboutScreen = {{"Board", "Waveshare ESP32-S3 3.5\" (-C)"},
                      {"Firmware", "v0.1 - fake data"},
                      {"Address", "192.168.178.57"},
                      {"Wi-Fi signal", "-52 dBm"},
                      {"Time source", "none yet (no NTP)"},
                      {"Power", "USB-C - 5 V"},
                      {"Backlight", std::to_string(g_st.brightness) + " %"},
                      {"Screensaver", g_st.clockSaver ? "clock, then stays on" : "screen off after idle"},
                      {"Polling", "2 s (planned)"},
                      {"Display", "ST7796, SPI mode 0"}};
}

void fillAboutRouter() {
  const bool stale = g_scn == Scn::RouterDown || g_scn == Scn::Rebooting;
  char line[48], scale[48];
  snprintf(line, sizeof line, "Fibre - %d/%d Mbit/s link", g_st.lineDn, g_st.lineUp);
  if (g_st.speedAuto) snprintf(scale, sizeof scale, "auto - %d/%d", model::scaleFor(g_st.home.downBase).top,
                                 model::scaleFor(g_st.home.upBase).top);
  else snprintf(scale, sizeof scale, "plan - %d/%d", g_st.planDn, g_st.planUp);
  g_st.aboutRouter = {{"Model", "FRITZ!Box 5690 Pro"},
                      {"Firmware", "FRITZ!OS 8.xx"},
                      {"Uptime", stale ? "-" : "12d 06h 40m"},
                      {"Line", line},
                      {"WAN address", g_scn == Scn::WanDown ? "none" : "203.0.113.42"},
                      {"Router address", "192.168.178.1"},
                      {"DNS", "from the provider"},
                      {"Wi-Fi", g_st.ssid + (g_st.guestOn ? " + guest" : "")},
                      {"Gauge scale", scale},
                      {"Last polled", stale ? "last known" : "2 s ago"}};
}

void applyScenario() {
  using model::Check;
  using model::Mood;
  ui::HomeData& h = g_st.home;
  const uint32_t since = (millis() - g_since) / 1000;
  const bool down = g_scn == Scn::RouterDown || g_scn == Scn::Rebooting;
  g_st.routerStale = down;
  h.devices = down ? -1 : 14;
  h.radiosOn = down ? -1 : (g_st.guestOn ? 4 : 3);
  h.radiosTotal = g_st.guestOn ? 4 : 3;
  h.latencyMs = g_scn == Scn::Ok ? 4 : (g_scn == Scn::Slow ? 140 : -1);
  static const char* const okLine[2] = {"Wi-Fi OK", "1 ms"};
  auto set = [](int i, Check c, const std::string& t) {
    g_st.check[i] = c;
    g_st.checkText[i] = t;
  };
  const std::string rates = std::to_string(g_st.lineDn) + "/" + std::to_string(g_st.lineUp);
  switch (g_scn) {
    case Scn::Ok:
      h.mood = Mood::Happy;
      h.moodSub = "Fibre online - up 12d 06h";
      h.saverStatus = "Connected - 4 ms";
      set(0, Check::Ok, okLine[0]); set(1, Check::Ok, okLine[1]); set(2, Check::Ok, rates);
      set(3, Check::Ok, "11 ms"); set(4, Check::Ok, "18 ms");
      g_st.verdict = "Everything checks out.";
      break;
    case Scn::Slow:
      h.mood = Mood::Meh;
      h.moodSub = "Latency 140 ms - speed at 25 % of normal";
      h.saverStatus = "Slow - 140 ms";
      set(0, Check::Ok, okLine[0]); set(1, Check::Ok, okLine[1]); set(2, Check::Ok, rates);
      set(3, Check::Warn, "140 ms"); set(4, Check::Warn, "210 ms");
      g_st.verdict = "The line is up but the path is congested. Check again in a few minutes.";
      break;
    case Scn::WanDown:
      h.mood = Mood::Worried;
      h.moodSub = "Router is fine, the line is not - " + mmss(since);
      h.saverStatus = "No internet - " + mmss(since);
      set(0, Check::Ok, okLine[0]); set(1, Check::Ok, okLine[1]); set(2, Check::Bad, "no address");
      set(3, Check::Bad, "timeout"); set(4, Check::Bad, "no answer");
      g_st.verdict = "The break is between the router and your provider. Try Reconnect; if it stays down, call your provider.";
      break;
    case Scn::RouterDown:
      h.mood = Mood::Down;
      h.moodSub = "Last seen " + mmss(since) + " ago";
      h.saverStatus = "Router silent - " + mmss(since);
      set(0, Check::Ok, okLine[0]); set(1, Check::Bad, "no answer"); set(2, Check::Unknown, "unknown");
      set(3, Check::Unknown, "unknown"); set(4, Check::Unknown, "unknown");
      g_st.verdict = "The router is not answering. Check its power and the Wi-Fi link to this screen.";
      break;
    case Scn::Rebooting: {
      const uint32_t left = g_rebootUntil > millis() ? (g_rebootUntil - millis()) / 1000 : 0;
      h.mood = Mood::Rebooting;
      h.moodSub = "Back in about " + mmss(left);
      h.saverStatus = "Rebooting...";
      set(0, Check::Ok, okLine[0]); set(1, Check::Bad, "restarting"); set(2, Check::Unknown, "waiting");
      set(3, Check::Unknown, "waiting"); set(4, Check::Unknown, "waiting");
      g_st.verdict = "Wait for the router to finish restarting.";
      break;
    }
  }
  fillAboutRouter();
}

void setScenario(Scn s) {
  g_scn = s;
  g_since = millis();
  applyScenario();
  newTargets();
  ui::rebuild();
}

std::string newGuestPassword() {
  static const char* const a[] = {"Maple", "River", "Cedar", "Amber", "Coral", "Pine", "Falcon", "Otter"};
  static const char* const b[] = {"Window", "Garden", "Harbor", "Meadow", "Lantern", "Orchard"};
  char pw[40];
  snprintf(pw, sizeof pw, "%s-%s-%lu", a[esp_random() % 8], b[esp_random() % 6],
           static_cast<unsigned long>(1000 + esp_random() % 9000));
  return pw;
}

void tick() {
  static uint32_t lastTarget = 0, lastStep = 0, lastSec = 0;
  const uint32_t now = millis();
  if (g_scn == Scn::Rebooting && now >= g_rebootUntil) {
    setScenario(Scn::Ok);
    ui::toast("Router is back.");
  }
  if (now - lastTarget > 2000) {
    lastTarget = now;
    newTargets();
  }
  if (now - lastSec >= 1000) {  // counters in the mood lines
    lastSec = now;
    if (g_scn != Scn::Ok && g_scn != Scn::Slow) applyScenario();
  }
  if (now - lastStep < 50) return;
  lastStep = now;
  ui::HomeData& h = g_st.home;
  h.downMbps += (g_tgtDn - h.downMbps) * 0.12;
  h.upMbps += (g_tgtUp - h.upMbps) * 0.12;
  if (h.downMbps > g_peakDn) g_peakDn = h.downMbps;
  if (h.upMbps > g_peakUp) g_peakUp = h.upMbps;
  h.downBase = g_st.speedAuto ? max(static_cast<double>(g_st.lineDn), g_peakDn) : g_st.planDn;
  h.upBase = g_st.speedAuto ? max(static_cast<double>(g_st.lineUp), g_peakUp) : g_st.planUp;
  const uint32_t mins = 12 * 60 + now / 60000;  // demo clock from 12:00 (no NTP yet)
  h.minuteOfDay = static_cast<int>(mins % 1440);
  snprintf(h.clock, sizeof h.clock, "%02lu:%02lu", static_cast<unsigned long>((mins / 60) % 24),
           static_cast<unsigned long>(mins % 60));
  ui::refresh();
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

  // Example data (anonymous; real names never go in git)
  g_st.ssid = "HomeNet";
  g_st.guestSsid = "HomeNet-Guest";
  g_st.guestPw = "Maple-Harbor-4821";
  g_st.guestCount = 2;
  g_st.lastReboot = "Last reboot 12 days ago - example";
  g_st.checkedAt = "checked just now - example";
  g_st.dateText = "Demo clock - no time source yet";
  using ui::DevIcon;
  g_st.devices = {{"Laptop", "LAN", DevIcon::Monitor, 3, false},
                  {"Phone", "Wi-Fi 5 GHz", DevIcon::Tablet, 3, false},
                  {"Phone 2", "Wi-Fi 5 GHz", DevIcon::Tablet, 2, false},
                  {"Dashboard tablet", "Wi-Fi 5 GHz", DevIcon::Tablet, 3, false},
                  {"Kids' tablet", "Wi-Fi 5 GHz", DevIcon::Tablet, 2, false},
                  {"Living-room TV", "Wi-Fi 5 GHz", DevIcon::Monitor, 2, false},
                  {"Access point", "LAN", DevIcon::Wifi, 3, false},
                  {"Repeater", "LAN", DevIcon::Wifi, 3, false},
                  {"NAS", "LAN", DevIcon::Drive, 3, false},
                  {"Printer", "Wi-Fi 2.4 GHz", DevIcon::Monitor, 2, false},
                  {"Washing machine", "Wi-Fi 2.4 GHz", DevIcon::Loop, 1, false},
                  {"Doorbell", "Wi-Fi 2.4 GHz", DevIcon::Bell, 2, false},
                  {"Thermostat", "Wi-Fi 2.4 GHz", DevIcon::Tint, 2, false},
                  {"Smart plug", "Wi-Fi 2.4 GHz", DevIcon::Plug, 1, false},
                  {"Guest phone", "Guest Wi-Fi", DevIcon::Tablet, 0, true},
                  {"Old laptop", "LAN", DevIcon::Monitor, 0, true}};
  fillAboutScreen();
  applyScenario();

  ui::Callbacks cb;
  cb.setBacklight = [](int pct) { hw::backlightSet(static_cast<uint8_t>(pct)); };
  cb.reconnect = [] { ui::toast("Reconnecting the line... (demo, nothing sent)"); };
  cb.reboot = [] {
    g_rebootUntil = millis() + 72000;  // the real FRITZ!Box took ~72 s (docs/router-tr064.md)
    setScenario(Scn::Rebooting);
    ui::toast("Reboot sent (demo). The router takes about 72 s.");
  };
  cb.guestToggle = [] {
    g_st.guestOn = !g_st.guestOn;
    applyScenario();
    ui::rebuild();
    ui::toast(g_st.guestOn ? "Guest Wi-Fi on (demo)" : "Guest Wi-Fi off (demo)");
  };
  cb.guestNewPassword = [] {
    g_st.guestPw = newGuestPassword();
    g_st.guestCount = 0;
    ui::rebuild();
    ui::toast("New guest password set (demo). Guests must rejoin.");
  };
  cb.rerunChecks = [] { ui::toast("Checks run again (demo)."); };
  cb.moodTap = [] { setScenario(static_cast<Scn>((static_cast<int>(g_scn) + 1) % 5)); };
  cb.settingsChanged = [] {
    fillAboutScreen();
    fillAboutRouter();
  };
  ui::begin(&g_st, cb);
  Serial.printf("router_screen app: display %s, touch %s, buffers %s\n", disp ? "ok" : "FAILED",
                touch ? "ok" : "not found", (b1 && b2) ? "ok" : "FAILED");
}

void loop() {
  tick();
  ui::tick(millis());
  lv_timer_handler();
  delay(5);
}
