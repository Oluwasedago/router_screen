// router_screen app: all pages in LVGL, live data from the router over Wi-Fi
// and TR-064 (roadmap step 4). Display path as verified in bring-up: ST7796
// over SPI mode 0, landscape rotation 1, touch mapping 5.
// Internet ping and DNS timing come from net.cpp's checks task (every 10 s).
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <Wire.h>
#include <esp_heap_caps.h>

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
#include "eventlog.h"
#include "ui.h"

namespace {

constexpr uint8_t kRotation = 1;
constexpr int32_t kLcdSpiHz = 40000000;
constexpr int kW = 480, kH = 320, kBufLines = 40;
constexpr int kWeakDbm = -78;  // below this the screen's own link drops router answers
constexpr uint32_t kRebootExpectMs = 75000;  // measured ~72 s on the 5690 Pro (docs/router-tr064.md)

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
  const bool pressed = hw::touchRead(p) && p.pressed;
  if (pressed) last = p;
  const bool swallow = ui::touch(pressed, millis());
  data->state = (pressed && !swallow) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = last.x;
  data->point.y = last.y;
}

// ---- Live data -> ui::State ----
ui::State g_st;
model::MoodEngine g_mood;
net::Snapshot g_n;
uint32_t g_lastPolls = 0, g_lastToast = 0, g_moodSince = 0;
model::Mood g_prevMood = model::Mood::Happy;
bool g_rebootFed = false;
double g_tgtDn = 0, g_tgtUp = 0, g_peakDn = 0, g_peakUp = 0;
std::string g_structSig;

std::string mmss(uint32_t s) {
  char b[16];
  snprintf(b, sizeof b, "%lu:%02lu", static_cast<unsigned long>(s / 60), static_cast<unsigned long>(s % 60));
  return b;
}

std::string uptimeText(uint32_t s) {
  char b[24];
  if (s >= 86400) snprintf(b, sizeof b, "%lud %02luh %02lum", s / 86400UL, (s / 3600UL) % 24, (s / 60UL) % 60);
  else snprintf(b, sizeof b, "%luh %02lum", s / 3600UL, (s / 60UL) % 60);
  return b;
}

bool wanUp() { return g_n.haveWan && g_n.wan.connected(); }

int lineMbps(uint32_t bps, int fallback) { return bps ? static_cast<int>((bps + 500000UL) / 1000000UL) : fallback; }

bool sameMac(const std::string& a, const std::string& b) { return a.size() == b.size() && strcasecmp(a.c_str(), b.c_str()) == 0; }

// FRITZ!OS signal strength 0..100 -> 1..3 bars (0 = not on the main Wi-Fi or unknown)
uint8_t barsFor(const std::string& mac) {
  for (const auto& s : g_n.stations)
    if (sameMac(s.macAddress, mac)) return s.signal >= 60 ? 3 : s.signal >= 35 ? 2 : s.signal > 0 ? 1 : 0;
  return 0;
}

ui::Device toDevice(const tr064::HostEntry& h) {
  ui::Device d;
  d.name = !h.hostName.empty() ? h.hostName : (!h.ipAddress.empty() ? h.ipAddress : h.macAddress);
  const bool wifi = h.interfaceType.find("802.11") != std::string::npos;
  d.conn = wifi ? "Wi-Fi" : (h.interfaceType == "Ethernet" ? "LAN" : h.interfaceType);
  if (!h.ipAddress.empty()) d.conn += " - " + h.ipAddress;
  d.icon = wifi ? ui::DevIcon::Tablet : ui::DevIcon::Monitor;
  d.signal = wifi && h.active ? barsFor(h.macAddress) : 0;
  d.away = !h.active;
  d.ip = h.ipAddress;
  for (const auto& b : g_n.blockedIps)
    if (b == h.ipAddress && !b.empty()) d.blocked = true;
  return d;
}

void fillAbout() {
  const tr064::DeviceInfo& i = g_n.info;
  const bool have = g_n.everReached;
  std::string line = "not reported";
  if (g_n.haveLink) {
    line = g_n.link.accessType.empty() ? std::string("line") : g_n.link.accessType;
    line += " " + g_n.link.physicalLinkStatus;
    if (g_n.link.downstreamMaxBitRate)
      line += ", max " + std::to_string(lineMbps(g_n.link.downstreamMaxBitRate, 0)) + "/" +
              std::to_string(lineMbps(g_n.link.upstreamMaxBitRate, 0));
  }
  std::string wifi = g_st.ssid.empty() ? "-" : g_st.ssid;
  if (g_st.guestKnown && g_st.guestOn) wifi += " + guest";
  const uint32_t ago = g_n.lastOkMs ? (millis() - g_n.lastOkMs) / 1000 : 0;
  g_st.aboutRouter = {
      {"Model", have ? i.modelName : "-"},
      {"Firmware", have ? i.softwareVersion : "-"},
      {"Uptime", have && g_n.routerReachable ? uptimeText(i.uptimeSeconds) : "-"},
      {"Line", line},
      {"Usable speed", g_st.lineKnown && g_n.usableDnMbps > 1
                           ? std::to_string(g_st.lineDn) + "/" + std::to_string(g_st.lineUp) + " Mbit/s"
                           : std::string("not reported")},
      {"Internet", g_n.haveWan ? g_n.wan.connectionStatus : "-"},
      {"WAN address", g_n.externalIp.empty() ? "none" : g_n.externalIp},
      {"Router address", ROUTER_HOST},
      {"Wi-Fi", wifi},
      {"Speed bars", "log scale to usable"},
      {"Ping", !g_n.checksRun ? std::string("not run yet") : g_n.internetOk ? std::to_string(g_n.pingMs) + " ms (1.1.1.1)" : std::string("no answer")},
      {"DNS", !g_n.checksRun ? std::string("not run yet") : g_n.dnsOk ? std::to_string(g_n.dnsMs) + " ms (router)" : std::string("no answer")},
      {"Last answer", g_n.lastOkMs ? (ago < 5 ? std::string("just now") : std::to_string(ago) + " s ago") : "never"}};

  char rssi[24];
  snprintf(rssi, sizeof rssi, "%d dBm", g_n.rssi);
  g_st.aboutScreen = {{"Board", "Waveshare ESP32-S3 3.5\" (-C)"},
                      {"Firmware", "v0.3"},
                      {"Address", g_n.wifiUp ? g_n.ip : "not connected"},
                      {"Wi-Fi signal", g_n.wifiUp ? rssi : "-"},
                      {"Time source", g_n.timeValid ? "NTP - synced" : "none yet (no internet)"},
                      {"Power", "USB-C - 5 V"},
                      {"Backlight", std::to_string(g_st.brightness) + " %"},
                      {"Screensaver", "after " + (g_st.saverAfterS < 60 ? std::to_string(g_st.saverAfterS) + " s" : std::to_string(g_st.saverAfterS / 60) + " min") +
                                     (g_st.clockSaver ? ", clock stays on" : ", then screen off")},
                      {"Polling", "every 2 s"},
                      {"Router login", g_n.authFailed ? "REFUSED" : (g_n.everReached ? "ok" : "not yet")}};
}


// ---- Outage log ----
std::string durText(uint32_t s) {
  char b[32];
  if (s < 60) snprintf(b, sizeof b, "%lu s", static_cast<unsigned long>(s));
  else if (s < 3600) snprintf(b, sizeof b, "%lu min %02lu s", static_cast<unsigned long>(s / 60), static_cast<unsigned long>(s % 60));
  else snprintf(b, sizeof b, "%lu h %02lu min", static_cast<unsigned long>(s / 3600), static_cast<unsigned long>((s / 60) % 60));
  return b;
}

void trackEvents(uint32_t now) {
  using evlog::Type;
  static bool prevRebooting = false;
  static uint32_t prevUptime = 0;
  if (g_n.rebooting && !prevRebooting) evlog::instant(Type::RebootFromScreen);
  prevRebooting = g_n.rebooting;
  if (g_n.routerReachable && g_n.info.uptimeSeconds) {
    if (prevUptime && g_n.info.uptimeSeconds + 10 < prevUptime) evlog::instant(Type::RouterRestart);
    prevUptime = g_n.info.uptimeSeconds;
  }
  if (!g_n.everReached) return;  // start-up: Wi-Fi joining is not an outage
  const bool wifi = g_n.wifiUp, router = wifi && g_n.routerReachable, quiet = g_n.rebooting;
  const bool up = wanUp();
  // A weak screen link is the screen's problem, not the router's: log it apart.
  const bool weak = wifi && g_n.rssi < kWeakDbm;
  evlog::track(Type::ScreenWifi, !wifi, now, 5);
  evlog::track(Type::ScreenWeak, weak && !g_n.routerReachable, now, 10);
  evlog::track(Type::RouterSilent, wifi && !weak && !g_n.routerReachable && !quiet, now, 6);
  evlog::track(Type::LineDown, router && g_n.haveWan && !up && !quiet, now, 4);
  // One failed check round (3 pings) is enough; the next good round ends it.
  evlog::track(Type::NoInternet, router && up && g_n.checksRun && !g_n.internetOk, now, 0);
  evlog::track(Type::DnsFail, router && up && g_n.checksRun && g_n.internetOk && !g_n.dnsOk, now, 0);
}

void fillLog() {
  using evlog::Type;
  const time_t nowT = time(nullptr);
  const bool timeOk = nowT > 1700000000;
  g_st.logRows.clear();
  int drops = 0;
  uint32_t downS = 0;
  for (const auto& e : evlog::entries()) {
    ui::LogRow r;
    r.what = evlog::name(e.type);
    if (e.start) {
      const time_t t = e.start;
      struct tm lt;
      localtime_r(&t, &lt);
      char b[32];
      strftime(b, sizeof b, "%a %d %b  %H:%M:%S", &lt);
      r.when = b;
    } else {
      r.when = "time not known (no internet time yet)";
    }
    const bool instant = e.type == Type::RouterRestart || e.type == Type::RebootFromScreen;
    r.open = e.open;
    r.severe = e.type == Type::LineDown || e.type == Type::NoInternet || e.type == Type::RouterSilent;
    uint32_t d = e.dur;
    if (e.open) d = e.start && timeOk ? static_cast<uint32_t>(nowT) - e.start : 0;
    r.dur = instant ? "" : e.open ? (d ? "now - " + durText(d) : "ongoing") : durText(d);
    const bool recent = timeOk && e.start && static_cast<uint32_t>(nowT) - e.start < 86400;
    if (recent && r.severe) {
      ++drops;
      downS += d;
    }
    g_st.logRows.push_back(r);
  }
  if (!timeOk) g_st.logSummary = std::to_string(g_st.logRows.size()) + " events recorded";
  else if (!drops) g_st.logSummary = "Last 24 h: no drops";
  else g_st.logSummary = "Last 24 h: " + std::to_string(drops) + (drops == 1 ? " drop, " : " drops, ") + durText(downS) + " down";
}

void applySnapshot(uint32_t now) {
  using model::Check;
  using model::Mood;
  ui::HomeData& h = g_st.home;
  const bool up = wanUp();
  h.title.clear();

  // Wi-Fi names and guest network (WLAN 1 = main 2.4 GHz, 4 = guest)
  g_st.ssid = g_n.haveWlan[0] ? g_n.wlan[0].ssid : "";
  const int gi = tr064::Client::kGuestWlan - 1;
  g_st.guestKnown = g_n.haveWlan[gi];
  if (g_st.guestKnown) {
    g_st.guestOn = g_n.wlan[gi].enabled;
    g_st.guestSsid = g_n.wlan[gi].ssid;
  }
  if (g_n.haveGuestPw) g_st.guestPw = g_n.guestPw;
  g_st.guestCount = g_n.guestCount;
  int on = 0, total = 0;
  for (int i = 0; i < 3; ++i)
    if (g_n.haveWlan[i]) {
      ++total;
      on += g_n.wlan[i].enabled;
    }
  if (g_st.guestKnown && g_st.guestOn) ++total, ++on;
  h.radiosOn = g_n.routerReachable && total ? on : -1;
  h.radiosTotal = total;

  // Devices
  if (g_n.haveHosts) {
    g_st.devices.clear();
    int active = 0;
    for (const auto& host : g_n.hosts) {
      g_st.devices.push_back(toDevice(host));
      active += host.active;
    }
    h.devices = g_n.routerReachable ? active : -1;
    g_st.devicesNote = "from the router";
  } else {
    h.devices = -1;
    g_st.devicesNote = "not read yet";
  }
  g_st.routerStale = !g_n.routerReachable;
  g_st.screenIp = g_n.ip;

  // Line rate for the gauge scale
  // Prefer the usable maximum (close to the provider's bitrate) over the line's
  // attainable Layer1 rate, which is higher than what the contract delivers.
  if (g_n.usableDnMbps > 1 && g_n.usableUpMbps > 0.1) {
    g_st.lineKnown = true;
    g_st.lineDn = static_cast<int>(lround(g_n.usableDnMbps));
    g_st.lineUp = static_cast<int>(lround(g_n.usableUpMbps));
  } else if (g_n.haveLink && g_n.link.downstreamMaxBitRate) {
    g_st.lineKnown = true;
    g_st.lineDn = lineMbps(g_n.link.downstreamMaxBitRate, 100);
    g_st.lineUp = lineMbps(g_n.link.upstreamMaxBitRate, 40);
  }
  g_tgtDn = g_n.rateValid && up ? g_n.downMbps : 0;
  g_tgtUp = g_n.rateValid && up ? g_n.upMbps : 0;

  // Mood: one sample per completed poll (3 agreeing samples to change)
  if (g_n.rebooting && !g_rebootFed) {
    g_mood.rebootSent(now);
    g_rebootFed = true;
  }
  if (!g_n.rebooting) g_rebootFed = false;
  if (g_n.polls != g_lastPolls || !g_n.wifiUp) {
    g_lastPolls = g_n.polls;
    model::Observation o;
    o.routerReachable = g_n.wifiUp && g_n.routerReachable;
    o.wanUp = up;
    o.internetOk = !g_n.checksRun || g_n.internetOk;  // not measured yet: trust the WAN state
    o.latencyMs = g_n.checksRun && g_n.internetOk ? g_n.pingMs : -1;
    o.radiosOn = !g_n.haveWlan[0] || on > 0;
    o.routerUptimeReset = g_n.uptimeReset;
    h.mood = g_mood.update(o, now);
  }
  if (h.mood != g_prevMood) {
    g_prevMood = h.mood;
    g_moodSince = now;
  }
  const uint32_t since = (now - g_moodSince) / 1000;
  const bool o_radiosOff = g_n.haveWlan[0] && on == 0;
  const uint32_t okAgo = g_n.lastOkMs ? (now - g_n.lastOkMs) / 1000 : 0;
  switch (h.mood) {
    case Mood::Happy: {
      std::string t = g_n.haveLink && !g_n.link.accessType.empty() ? g_n.link.accessType : "Internet";
      h.moodSub = t + " online" + (g_n.checksRun && g_n.internetOk ? " - ping " + std::to_string(g_n.pingMs) + " ms" : std::string()) +
                  " - router up " + uptimeText(g_n.info.uptimeSeconds);
      h.saverStatus = g_n.checksRun && g_n.internetOk ? "Online  \u00B7  " + std::to_string(g_n.pingMs) + " ms" : "Online";
      break;
    }
    case Mood::Meh:
      if (o_radiosOff) {
        h.moodSub = "Some Wi-Fi radios are off";
        h.saverStatus = "Wi-Fi radio off";
      } else {
        h.moodSub = "Internet is slow - ping " + std::to_string(g_n.pingMs) + " ms";
        h.saverStatus = "Slow - " + std::to_string(g_n.pingMs) + " ms";
      }
      break;
    case Mood::Worried:
      if (up)  // line up but pings fail
        h.moodSub = "Line is up, but the internet does not answer - " + mmss(since);
      else
        h.moodSub = "Router is fine, the line is not (" +
                    (g_n.haveWan ? g_n.wan.connectionStatus : std::string("no WAN status")) + ") - " + mmss(since);
      h.saverStatus = "No internet - " + mmss(since);
      break;
    case Mood::Down:
      if (!g_n.wifiUp || g_n.rssi < kWeakDbm) {
        // The screen's own link is the likely cause: say so, in amber, and
        // do not blame the router (the PC may be online through it right now).
        h.mood = Mood::Worried;
        const int dbm = g_n.wifiUp ? g_n.rssi : g_n.lastRssi;
        const std::string sig = dbm ? " (" + std::to_string(dbm) + " dBm)" : std::string();
        if (!g_n.wifiUp && !g_n.lastRssi) {
          h.title = "Joining Wi-Fi...";
          h.moodSub = "This screen is connecting to the Wi-Fi.";
          h.saverStatus = "Joining Wi-Fi...";
        } else if (!g_n.wifiUp) {
          h.title = "Screen off Wi-Fi";
          h.moodSub = "This screen lost the Wi-Fi" + sig + ". The network is probably fine.";
          h.saverStatus = "Screen off Wi-Fi";
        } else {
          h.title = "Weak Wi-Fi here";
          h.moodSub = "Weak signal at this screen" + sig + ". The router is probably fine.";
          h.saverStatus = "Weak Wi-Fi here";
        }
        break;
      }
      if (g_n.authFailed) h.moodSub = "Router refused the login (check screen-user)";
      else if (g_n.lastOkMs) h.moodSub = "Last answer " + mmss(okAgo) + " ago";
      else h.moodSub = "Not reached yet";
      h.saverStatus = g_n.wifiUp ? "Router silent" : "No Wi-Fi";
      break;
    case Mood::Rebooting: {
      const uint32_t el = now - g_n.rebootSentMs;
      h.moodSub = el < kRebootExpectMs ? "Back in about " + mmss((kRebootExpectMs - el) / 1000)
                                       : "Taking longer than usual - " + mmss(el / 1000);
      h.saverStatus = "Rebooting...";
      break;
    }
  }
  h.latencyMs = g_n.checksRun && g_n.internetOk ? g_n.pingMs : -1;

  // Diagnose
  model::DiagnoseInput di;
  di.screenWifiOk = g_n.wifiUp;
  di.routerReachable = g_n.routerReachable;
  di.rebooting = g_n.rebooting;
  di.wanUp = up;
  const bool measured = g_n.checksRun;
  di.internetOk = measured ? g_n.internetOk : up;
  di.internetMs = measured && g_n.internetOk ? g_n.pingMs : -1;
  di.dnsOk = measured ? g_n.dnsOk : up;
  di.dnsMs = measured && g_n.dnsOk ? g_n.dnsMs : -1;
  const model::DiagnoseResult dr = model::diagnose(di);
  for (int i = 0; i < 5; ++i) g_st.check[i] = dr.node[i];
  g_st.checkText[0] = g_n.wifiUp ? "Wi-Fi OK" : "no Wi-Fi";
  g_st.checkText[1] = g_n.rebooting ? "restarting"
                      : g_n.authFailed ? "login refused"
                      : g_n.routerReachable ? "answers"
                                            : "no answer";
  if (!g_n.routerReachable || g_n.rebooting) {
    g_st.checkText[2] = g_st.checkText[3] = g_st.checkText[4] = "unknown";
  } else if (!up) {
    g_st.checkText[2] = g_n.haveWan ? g_n.wan.connectionStatus : "no status";
    g_st.checkText[3] = "no route";
    g_st.checkText[4] = "no route";
  } else {
    g_st.checkText[2] = std::to_string(g_st.lineDn) + "/" + std::to_string(g_st.lineUp);
    if (!measured) {
      g_st.check[3] = g_st.check[4] = Check::Unknown;
      g_st.checkText[3] = g_st.checkText[4] = "checking...";
    } else {
      g_st.checkText[3] = g_n.internetOk ? std::to_string(g_n.pingMs) + " ms" : "no answer";
      g_st.checkText[4] = g_n.dnsOk ? std::to_string(g_n.dnsMs) + " ms" : "no answer";
    }
  }
  switch (dr.verdict) {
    case model::Verdict::ScreenOffline:
      g_st.verdict = "This screen is not on Wi-Fi. Check that the router's 2.4 GHz Wi-Fi is on and in range.";
      break;
    case model::Verdict::Rebooting: g_st.verdict = "Wait for the router to finish restarting."; break;
    case model::Verdict::RouterDown:
      g_st.verdict = g_n.authFailed ? "The router answers but refuses the screen's login. Check the screen-user password."
                                    : "The router is not answering. Check its power and the Wi-Fi link to this screen.";
      break;
    case model::Verdict::WanDown:
      g_st.verdict = "The router is fine but has no internet connection. If a line is connected, try Reconnect; "
                     "if it stays down, call your provider.";
      break;
    case model::Verdict::Slow:
      g_st.verdict = "Everything works, but the internet answers slowly. Heavy use in the house, or a busy line.";
      break;
    case model::Verdict::DnsDown:
      g_st.verdict = "The internet answers, but name lookups (DNS) fail, so websites will not open. "
                     "Try Reconnect; if it stays, restart the router.";
      break;
    default:
      g_st.verdict = measured && !g_n.internetOk && up
                         ? "The line is up, but the internet does not answer. Try Reconnect."
                         : "Everything is working: screen, router, line, internet and DNS.";
      break;
  }
  if (measured) {
    const uint32_t ago = (now - g_n.checksAtMs) / 1000;
    g_st.checkedAt = ago < 3 ? std::string("checked just now") : "checked " + std::to_string(ago) + " s ago";
  } else {
    g_st.checkedAt = "first check running...";
  }
  g_st.lastReboot = g_n.everReached ? "Router up " + uptimeText(g_n.info.uptimeSeconds) : "Router not reached yet";

  fillAbout();
  trackEvents(now);
  fillLog();

  // Toast from the last user action
  if (g_n.toastVersion != g_lastToast) {
    g_lastToast = g_n.toastVersion;
    if (!g_n.toast.empty()) ui::toast(g_n.toast.c_str());
  }

  // Rebuild the page only when something visible changed
  std::string devSig;
  for (const auto& d : g_st.devices) devSig += d.name + d.conn + static_cast<char>('0' + d.signal) + (d.away ? "a" : "p") + (d.blocked ? "b" : "");
  std::string sig = g_st.ssid + "|" + g_st.guestSsid + "|" + g_st.guestPw + "|" + std::to_string(g_st.guestOn) +
                    std::to_string(g_st.guestKnown) + "|" + devSig + "|" +
                    std::to_string(g_st.guestCount) + "|" +
                    std::to_string(static_cast<int>(h.mood)) + "|" + g_st.verdict + "|" + g_st.devicesNote +
                    std::to_string(g_st.routerStale);
  // Ping/DNS times change every check: only redraw for them while Diagnose is open.
  const bool diag = ui::showingDiagnose();
  for (int i = 0; i < 5; ++i)
    sig += "|" + std::to_string(static_cast<int>(g_st.check[i])) + (i < 3 || diag ? g_st.checkText[i] : "");
  if (diag) sig += g_st.checkedAt.substr(0, 10);
  sig += "|log" + std::to_string(evlog::version());
  if (ui::showingLog()) sig += "|" + std::to_string(millis() / 10000);  // ongoing durations every 10 s
  if (sig != g_structSig) {
    g_structSig = sig;
    ui::rebuild();
  }
}

void updateClock() {
  ui::HomeData& h = g_st.home;
  time_t t = time(nullptr);
  if (t > 1700000000) {
    struct tm lt;
    localtime_r(&t, &lt);
    strftime(h.clock, sizeof h.clock, "%H:%M", &lt);
    h.minuteOfDay = lt.tm_hour * 60 + lt.tm_min;
    char d[40];
    strftime(d, sizeof d, "%A, %d %B", &lt);
    g_st.dateText = d;
  } else {
    snprintf(h.clock, sizeof h.clock, "--:--");
    h.minuteOfDay = -1;
    g_st.dateText = "No time yet - the router has no internet";
  }
}

void logStatus(uint32_t now) {
  static uint32_t last = 0;
  if (now - last < 5000) return;
  last = now;
  Serial.printf("wifi=%d ip=%s rssi=%d time=%d | router=%d last=%s auth_failed=%d model='%s' fw='%s' up=%lus | "
                "wan=%s link=%s %lu/%lu | rate=%d %.2f/%.2f | hosts=%u wlan=%d%d%d%d guest_pw=%d guests=%d sta=%u | ping=%d dns=%d | mood=%s polls=%lu\n",
                g_n.wifiUp, g_n.ip.c_str(), g_n.rssi, g_n.timeValid, g_n.routerReachable,
                tr064::resultName(g_n.lastResult), g_n.authFailed, g_n.info.modelName.c_str(),
                g_n.info.softwareVersion.c_str(), static_cast<unsigned long>(g_n.info.uptimeSeconds),
                g_n.haveWan ? g_n.wan.connectionStatus.c_str() : "-",
                g_n.haveLink ? g_n.link.physicalLinkStatus.c_str() : "-",
                static_cast<unsigned long>(g_n.link.downstreamMaxBitRate),
                static_cast<unsigned long>(g_n.link.upstreamMaxBitRate), g_n.rateValid, g_n.downMbps, g_n.upMbps,
                static_cast<unsigned>(g_n.hosts.size()), g_n.haveWlan[0], g_n.haveWlan[1], g_n.haveWlan[2],
                g_n.haveWlan[3], g_n.haveGuestPw, g_n.guestCount, static_cast<unsigned>(g_n.stations.size()),
                g_n.checksRun && g_n.internetOk ? g_n.pingMs : -1, g_n.checksRun && g_n.dnsOk ? g_n.dnsMs : -1,
                model::moodName(g_st.home.mood),
                static_cast<unsigned long>(g_n.polls));
}

void saveSettingsIfDue(uint32_t now);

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
  for (size_t off = 0, n = kW * kH * 2; off < n; off += 2048) Serial.write(b + off, std::min<size_t>(2048, n - off));
  Serial.println("\nENDSHOT");
}

void runCommand(const std::string& c) {
  if (c.rfind("demo", 0) == 0) {
    const std::string arg = c.size() > 5 ? c.substr(5) : "happy";
    const int scene = demo::sceneFor(arg.c_str());
    if (scene < 0) {
      Serial.println("demo: happy slow nointernet weak down reboot off");
      return;
    }
    g_demo = scene;
    g_structSig.clear();
    ui::rebuild();
    Serial.printf("demo %s\n", demo::kScenes[scene]);
  } else if (c.rfind("page ", 0) == 0) {
    Serial.println(ui::showPage(c.c_str() + 5) ? "page ok" : "page unknown");
  } else if (c == "shot") {
    sendShot();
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
    g_n = net::snapshot();
    updateClock();
    if (g_demo) {
      demo::fill(g_st, g_demo, now, g_tgtDn, g_tgtUp);
    } else {
      applySnapshot(now);
      logStatus(now);
    }
    saveSettingsIfDue(now);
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

// ---- Settings survive a restart (NVS). Saved 3 s after the last change, so a
// brightness drag writes the flash once, not on every step.
Preferences g_prefs;
uint32_t g_saveAt = 0;

void loadSettings() {
  if (!g_prefs.begin("screen", true)) return;
  ui::State& s = g_st;
  s.brightness = g_prefs.getInt("bright", s.brightness);
  s.smileys = g_prefs.getBool("smileys", s.smileys);
  s.dark = g_prefs.getBool("dark", s.dark);
  s.clockSaver = g_prefs.getBool("clocksav", s.clockSaver);
  s.autoDim = g_prefs.getBool("autodim", s.autoDim);
  s.nightOn = g_prefs.getBool("night", s.nightOn);
  s.wakeKnock = g_prefs.getBool("knock", s.wakeKnock);
  s.wakeAlert = g_prefs.getBool("alert", s.wakeAlert);
  s.chime = g_prefs.getBool("chime", s.chime);
  s.speedAuto = g_prefs.getBool("spdauto", s.speedAuto);
  s.planDn = g_prefs.getInt("plandn", s.planDn);
  s.planUp = g_prefs.getInt("planup", s.planUp);
  s.saverAfterS = g_prefs.getInt("saver", s.saverAfterS);
  if (s.brightness < 10) s.brightness = 10;  // older saves allowed 5 %
  g_prefs.end();
}

void saveSettingsIfDue(uint32_t now) {
  if (!g_saveAt || static_cast<int32_t>(now - g_saveAt) < 0) return;
  g_saveAt = 0;
  if (!g_prefs.begin("screen", false)) return;
  const ui::State& s = g_st;
  g_prefs.putInt("bright", s.brightness);
  g_prefs.putBool("smileys", s.smileys);
  g_prefs.putBool("dark", s.dark);
  g_prefs.putBool("clocksav", s.clockSaver);
  g_prefs.putBool("autodim", s.autoDim);
  g_prefs.putBool("night", s.nightOn);
  g_prefs.putBool("knock", s.wakeKnock);
  g_prefs.putBool("alert", s.wakeAlert);
  g_prefs.putBool("chime", s.chime);
  g_prefs.putBool("spdauto", s.speedAuto);
  g_prefs.putInt("plandn", s.planDn);
  g_prefs.putInt("planup", s.planUp);
  g_prefs.putInt("saver", s.saverAfterS);
  g_prefs.end();
  Serial.println("settings saved");
}

// ---- BOOT button (GPIO 0; RST and download mode stay hardware functions) ----
// short press: clock screen / wake; hold 3 s: restart; hold 10 s: factory reset
// (saved settings and the outage log; Wi-Fi and router login are in the firmware).
void factoryReset() {
  Preferences p;
  if (p.begin("screen", false)) {
    p.clear();
    p.end();
  }
  evlog::clear();
}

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
      if (stage == 2) factoryReset();
      Serial.println(stage == 2 ? "button: factory reset, restarting" : "button: restarting");
      Serial.flush();
      delay(200);
      ESP.restart();
    }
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

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BOOT_BUTTON, INPUT_PULLUP);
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

  loadSettings();
  evlog::begin();
  hw::backlightSet(static_cast<uint8_t>(g_st.brightness));
  net::begin();
  g_n = net::snapshot();
  updateClock();
  applySnapshot(millis());

  ui::Callbacks cb;
  cb.setBacklight = [](int pct) { hw::backlightSet(static_cast<uint8_t>(pct)); };
  cb.reconnect = [] {
    net::request(net::Action::Reconnect);
    ui::toast("Sending reconnect to the router...");
  };
  cb.reboot = [] {
    net::request(net::Action::Reboot);
    ui::toast("Sending reboot to the router...");
  };
  cb.guestToggle = [] {
    net::request(net::Action::GuestToggle);
    ui::toast(g_st.guestOn ? "Turning guest Wi-Fi off..." : "Turning guest Wi-Fi on...");
  };
  cb.guestNewPassword = [] {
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
    net::request(block ? net::Action::Block : net::Action::Unblock, ip);
    ui::toast(block ? "Blocking internet for this device..." : "Allowing internet again...");
  };
  cb.settingsChanged = [] {
    fillAbout();
    g_saveAt = millis() + 3000;
  };
  g_st.rebootPin = REBOOT_PIN;
  ui::begin(&g_st, cb);
  Serial.printf("router_screen app: display %s, touch %s, buffers %s\n", disp ? "ok" : "FAILED",
                touch ? "ok" : "not found", (b1 && b2) ? "ok" : "FAILED");
}

void loop() {
  pollSerial();
  pollButton(millis());
  tick();
  ui::tick(millis());
  lv_timer_handler();
  delay(5);
}
