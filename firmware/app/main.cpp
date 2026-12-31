// router_screen app: all pages in LVGL, live data from the router over Wi-Fi
// and TR-064. Display path as verified in bring-up: ST7796 over SPI mode 0,
// landscape rotation 1, touch mapping 5.
// This file: display and touch, serial commands, BOOT button, user actions.
// Live data -> UI state is in status.cpp, settings in settings.cpp, the
// router side in net.cpp.
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

#include <algorithm>
#include <cmath>
#include <lvgl.h>
#include <time.h>

#include "board.h"
#include "demo.h"
#include "hw.h"
#include "model.h"
#include "net.h"
#include "config.h"
#include "dsllog.h"
#include "eventlog.h"
#include "histstore.h"
#include "ota.h"
#include "rtc.h"
#include "settings.h"
#include "sound.h"
#include "status.h"
#include "touchguard.h"
#include "ui.h"
#include "version.h"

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

// Screenshot copy (serial `shot`): a full frame in PSRAM, filled by flush()
// only once a shot was asked for.
uint16_t* g_shotBuf = nullptr;

void flush(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  if (g_shotBuf) {
    const int w = lv_area_get_width(a);
    const uint16_t* src = reinterpret_cast<const uint16_t*>(px);
    for (int y = a->y1; y <= a->y2; ++y, src += w)
      if (y >= 0 && y < kH) memcpy(g_shotBuf + y * kW + a->x1, src, w * 2);
  }
  gfx->draw16bitRGBBitmap(a->x1, a->y1, reinterpret_cast<uint16_t*>(px), lv_area_get_width(a),
                          lv_area_get_height(a));
  lv_display_flush_ready(disp);
}

void readTouch(lv_indev_t*, lv_indev_data_t* data) {
  static hw::TouchPoint last;
  hw::TouchPoint p;
  const bool pressed = touchguard::read(p, millis());  // counts I2C errors apart from "no touch"
  if (pressed) last = p;
  const bool swallow = ui::touch(pressed, millis());
  data->state = (pressed && !swallow) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = last.x;
  data->point.y = last.y;
}


ui::State g_st;
double g_tgtDn = 0, g_tgtUp = 0, g_peakDn = 0, g_peakUp = 0;

// ---- Demo mode (serial `demo <scene>`, data in demo.cpp) ----
int g_demo = 0;  // 0 = live data

// ---- Serial commands: demo <scene|off>, page <name>, shot ----
void sendShot() {
  if (!g_shotBuf) g_shotBuf = static_cast<uint16_t*>(heap_caps_malloc(kW * kH * 2, MALLOC_CAP_SPIRAM));
  if (!g_shotBuf) {
    Serial.println("SHOT FAILED no memory");
    return;
  }
  lv_obj_invalidate(lv_screen_active());
  lv_obj_invalidate(lv_layer_top());
  lv_refr_now(nullptr);
  Serial.printf("\nSHOT %d %d\n", kW, kH);
  const uint8_t* b = reinterpret_cast<const uint8_t*>(g_shotBuf);
  const uint32_t t0 = millis();
  for (size_t off = 0, n = kW * kH * 2; off < n && millis() - t0 < 20000;) {
    off += Serial.write(b + off, std::min<size_t>(2048, n - off));  // short writes: send the rest again
    feedLoopWDT();  // a slow reader on the PC must not trip the watchdog
  }
  Serial.println("\nENDSHOT");
}

int g_prevSound = 2;  // to play a preview when the sound level changes

void runCommand(const std::string& c) {
  if (c.rfind("demo", 0) == 0) {
    const std::string arg = c.size() > 5 ? c.substr(5) : "happy";
    const int scene = demo::sceneFor(arg.c_str());
    if (scene < 0) {
      Serial.println("demo: happy slow nointernet weak down reboot dns off");
      return;
    }
    g_demo = scene;
    status::forceRebuild();
    ui::rebuild();
    Serial.printf("demo %s\n", demo::kScenes[scene]);
  } else if (c.rfind("page ", 0) == 0) {
    Serial.println(ui::showPage(c.c_str() + 5) ? "page ok" : "page unknown");
  } else if (c == "histsave") {  // save the history file now (test; it saves hourly anyway)
    histstore::flush();
  } else if (c.rfind("sound", 0) == 0) {  // sound test|alert|recovered|reminder
    const std::string a = c.size() > 6 ? c.substr(6) : "test";
    sound::play(a == "alert" ? sound::Chime::Alert : a == "recovered" ? sound::Chime::Recovered
                : a == "reminder" ? sound::Chime::Reminder : a == "update" ? sound::Chime::Update
                : sound::Chime::Test);
  } else if (c == "shot") {
    sendShot();
  } else if (c == "touchdiag") {
    touchguard::print(Serial);
  } else if (c == "netload") {
    Serial.print(status::loadText().c_str());
  } else if (c == "logdump") {
    Serial.print(status::logText().c_str());
  } else if (c == "dsldump") {
    Serial.print(dsllog::csv().c_str());
    Serial.printf("%s\nweb: %s\n", dsllog::summary(ui::kDslDays).c_str(), ota::webAddress().c_str());
  } else if (c.rfind("rupd", 0) == 0) {
    // rupd: show; rupd read: ask the router again; rupd ask|auto: router mode "notify" or "all"
    const std::string arg = c.size() > 5 ? c.substr(5) : "";
    if (arg == "ask") net::request(net::Action::UpdateMode, "notify");
    else if (arg == "auto") net::request(net::Action::UpdateMode, "all");
    else if (arg == "read") net::request(net::Action::UpdateRead);
    const net::Snapshot n = net::snapshot();
    Serial.printf("router update: known=%d available=%d version='%s' mode=%s current=%s approved='%s' running=%d\n",
                  n.updKnown, n.upd.available, n.upd.version.c_str(), n.upd.autoMode.c_str(), n.upd.current.c_str(),
                  g_st.updApproved.c_str(), n.updating && n.rebooting);
  }
}

void pollSerial() {
  static std::string line;
  while (Serial.available()) {
    const char ch = static_cast<char>(Serial.read());
    if (ch == '\n' || ch == '\r') {
      if (!line.empty()) runCommand(line);
      line.clear();
    } else if (line.size() < 40) {
      line += ch;
    }
  }
}

void tick() {
  static uint32_t lastSnap = 0, lastStep = 0;
  const uint32_t now = millis();
  if (now - lastSnap >= 250) {
    lastSnap = now;
    status::update(now, !g_demo, g_tgtDn, g_tgtUp);
    if (g_demo) demo::fill(g_st, g_demo, now, g_tgtDn, g_tgtUp);
    settings::saveIfDue(g_st, now);
    evlog::tick(now);
  }
  if (now - lastStep < 50) return;
  lastStep = now;
  ui::HomeData& h = g_st.home;  // ease the needles toward the measured rate
  h.downMbps += (g_tgtDn - h.downMbps) * 0.15;
  h.upMbps += (g_tgtUp - h.upMbps) * 0.15;
  if (h.downMbps > g_peakDn) g_peakDn = h.downMbps;
  if (h.upMbps > g_peakUp) g_peakUp = h.upMbps;
  h.downBase = g_st.speedAuto ? max(static_cast<double>(g_st.lineDn), g_peakDn) : g_st.planDn;
  h.upBase = g_st.speedAuto ? max(static_cast<double>(g_st.lineUp), g_peakUp) : g_st.planUp;
  ui::refresh();
}

// ---- BOOT button (GPIO 0; RST and download mode stay hardware functions) ----
// short press: clock screen / wake; hold 3 s: restart; hold 10 s: factory reset
// (saved settings and the outage log; Wi-Fi and router login are in the firmware).

void pollButton(uint32_t now) {
  static bool down = false;
  static uint32_t since = 0;
  static int stage = 0;  // 0 short, 1 restart armed, 2 reset armed
  const bool pressed = digitalRead(PIN_BOOT_BUTTON) == LOW;
  if (pressed && !down) {
    down = true;
    since = now;
    stage = 0;
  } else if (pressed && down) {
    const uint32_t held = now - since;
    if (stage == 0 && held >= 3000) {
      stage = 1;
      ui::toast("Release to restart - keep holding 10 s to reset settings");
    } else if (stage == 1 && held >= 10000) {
      stage = 2;
      ui::toast("Release to reset all settings and the log");
    }
  } else if (!pressed && down) {
    down = false;
    if (now - since < 40) return;  // contact bounce
    if (stage == 0) {
      ui::buttonPress();
    } else {
      if (stage == 2) {
        settings::factoryReset();
        histstore::erase();
      } else {
        evlog::flush();  // keep the latest log entries and history
        histstore::flush();
      }
      Serial.println(stage == 2 ? "button: factory reset, restarting" : "button: restarting");
      Serial.flush();
      delay(200);
      ESP.restart();
    }
  }
}

// ---- Cooldowns: one tap too many must not hit the router again ----
bool cooled(uint32_t& last, uint32_t ms, const char* what) {
  const uint32_t now = millis();
  if (last && now - last < ms) {
    char b[80];
    snprintf(b, sizeof b, "Wait %lu s before %s again.", static_cast<unsigned long>((ms - (now - last) + 999) / 1000), what);
    ui::toast(b);
    return false;
  }
  last = now;
  return true;
}

// Why this screen started; logged as an event and shown in About.
model::RestartKind restartKind(esp_reset_reason_t r, const char*& text) {
  switch (r) {
    case ESP_RST_POWERON: text = "power on or RST"; return model::RestartKind::PowerOn;
    case ESP_RST_PANIC:
    case ESP_RST_CPU_LOCKUP: text = "crash (recovered)"; return model::RestartKind::Crash;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: text = "watchdog (recovered)"; return model::RestartKind::Watchdog;
    case ESP_RST_BROWNOUT:
    case ESP_RST_PWR_GLITCH: text = "power dip"; return model::RestartKind::PowerDip;
    case ESP_RST_SW: text = "restart (button or update)"; return model::RestartKind::Other;
    case ESP_RST_USB: text = "restart over USB"; return model::RestartKind::Other;
    default: text = "other"; return model::RestartKind::Other;
  }
}

std::string newGuestPassword() {
  static const char* const a[] = {"Maple", "River", "Cedar", "Amber", "Coral", "Pine", "Falcon", "Otter"};
  static const char* const b[] = {"Window", "Garden", "Harbor", "Meadow", "Lantern", "Orchard"};
  char pw[40];
  snprintf(pw, sizeof pw, "%s-%s-%lu", a[esp_random() % 8], b[esp_random() % 6],
           static_cast<unsigned long>(1000 + esp_random() % 9000));
  return pw;
}

}  // namespace

// The loop also draws the update screen from inside ArduinoOTA.handle(): give it room.
SET_LOOP_TASK_STACK_SIZE(12 * 1024);

void setup() {
  Serial.begin(115200);
  // A PC that keeps the USB port open but stops reading (seen after every USB
  // flash) filled the send buffer; each print then waited up to 2 s and the
  // loop watchdog restarted the screen (core dump 2026-12-16: loopTask in
  // HWCDC::write from logStatus). Wait at most 5 ms per chunk: log text is
  // dropped instead. sendShot() retries, as its bytes matter.
  Serial.setTxTimeoutMs(5);
  pinMode(PIN_BOOT_BUTTON, INPUT_PULLUP);
  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  hw::backlightBegin();
  const bool disp = displayBegin();
  const bool touch = hw::touchBegin();
  hw::touchSetMapping(hw::touchMappingForRotation(kRotation), kW, kH);
  // Touch recovery may reset the touch chip; its reset line restarts the panel
  // too, so the display is set up again and LVGL redraws everything.
  touchguard::begin([]() -> bool {
    const bool ok = hw::lcdReset() && gfx->begin(kLcdSpiHz, SPI_MODE0);
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    return ok;
  });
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

  status::begin(&g_st);
  settings::load(g_st);
  g_prevSound = g_st.soundLevel;
  sound::setLevel(g_st.soundLevel);
  rtc::begin();  // before the log: its first entry gets a real time when the chip has one
  sound::begin();
  evlog::begin();
  dsllog::begin();
  histstore::begin();
  const char* why = "";
  const model::RestartKind rk = restartKind(esp_reset_reason(), why);
  evlog::instant(evlog::Type::ScreenRestart, static_cast<uint8_t>(rk));
  status::setRestart(why);
  hw::backlightSet(static_cast<uint8_t>(g_st.brightness));
  net::begin();
  status::update(millis(), true, g_tgtDn, g_tgtUp);

  ui::Callbacks cb;
  cb.setBacklight = [](int pct) { hw::backlightSet(static_cast<uint8_t>(pct)); };
  cb.reconnect = [] {
    static uint32_t last = 0;
    if (!cooled(last, 60000, "reconnecting")) return;
    net::request(net::Action::Reconnect);
    ui::toast("Sending reconnect to the router...");
  };
  cb.reboot = [] {
    static uint32_t last = 0;
    if (net::snapshot().rebooting) {
      ui::toast("The router is already restarting.");
      return;
    }
    if (!cooled(last, 120000, "rebooting")) return;
    evlog::flush();
    histstore::flush();
    net::request(net::Action::Reboot);
    ui::toast("Sending reboot to the router...");
  };
  cb.guestToggle = [] {
    static uint32_t last = 0;
    if (!cooled(last, 5000, "switching guest Wi-Fi")) return;
    net::request(net::Action::GuestToggle);
    ui::toast(g_st.guestOn ? "Turning guest Wi-Fi off..." : "Turning guest Wi-Fi on...");
  };
  cb.guestNewPassword = [] {
    static uint32_t last = 0;
    if (!cooled(last, 10000, "changing the password")) return;
    net::request(net::Action::GuestNewPassword, newGuestPassword());
    ui::toast("Setting a new guest password...");
  };
  cb.rerunChecks = [] {
    net::request(net::Action::Refresh);
    net::checkNow();
    ui::toast("Checking again...");
  };
  cb.clearLog = [] { evlog::clear(); };
  cb.blockDevice = [](const char* ip, bool block) {
    static uint32_t last = 0;
    if (!cooled(last, 3000, "changing a block")) return;
    net::request(block ? net::Action::Block : net::Action::Unblock, ip);
    ui::toast(block ? "Blocking internet for this device..." : "Allowing internet again...");
  };
  cb.updateApprove = [](bool now) {
    if (now) {
      static uint32_t last = 0;
      if (!cooled(last, 60000, "starting an update")) return;
      g_st.updApproved.clear();
      net::request(net::Action::UpdateNow);
      ui::toast("Starting the router update...");
    } else {
      g_st.updApproved = g_st.updVersion;  // this version only
      ui::toast("Approved: the router updates tonight at 03:00.");
    }
    settings::changed();
    ui::rebuild();
  };
  cb.updateCancel = [] {
    g_st.updApproved.clear();
    settings::changed();
    ui::toast("Update cancelled. The screen will ask again.");
    ui::rebuild();
  };
  cb.settingsChanged = [] {
    if (g_st.soundLevel != g_prevSound) {  // let them hear the new level
      sound::setLevel(g_st.soundLevel);
      if (g_st.soundLevel > 0) sound::play(sound::Chime::Alert);
      g_prevSound = g_st.soundLevel;
    }
    status::refreshAbout();
    settings::changed();
  };
  g_st.rebootPin = REBOOT_PIN;
  g_st.starting = true;  // start-up checklist until Wi-Fi, router and internet are known
  g_st.startLevel[0] = (disp && touch) ? 0 : 1;
  g_st.startText[0] = !disp ? "display FAILED" : touch ? "display and touch ok" : "touch not found";
  ui::begin(&g_st, cb);
  Serial.printf("router_screen app %s: display %s, touch %s, buffers %s, started by %s\n", FW_VERSION,
                disp ? "ok" : "FAILED", touch ? "ok" : "not found", (b1 && b2) ? "ok" : "FAILED", why);
  // The UI loop is watched too (the network tasks on core 0 already are):
  // if it stops for 5 s, the chip restarts and logs "restarted by its watchdog".
  enableLoopWDT();
}

void loop() {
  pollSerial();
  rtc::loop();
  sound::loop();
  ota::loop(millis());
  // Keep this firmware (cancel rollback) once it has reached the router, or ran 3 min.
  if (!ota::good() && millis() > 60000 && (millis() > 180000 || net::snapshot().routerReachable)) ota::markGood();
  pollButton(millis());
  touchguard::tick(millis());
  tick();
  ui::tick(millis());
  lv_timer_handler();
  delay(5);
}
