// Live data -> ui::State: mood text, diagnose chain, devices, About rows and
// the outage log rules. Moved out of main.cpp (v0.4); the testable rules live
// in lib/model (mood, diagnose, screen link, outage conditions, OutageLog).
#include "status.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <time.h>

#include "config.h"
#include "eventlog.h"
#include "dsllog.h"
#include "settings.h"
#include "histstore.h"
#include "rtc.h"
#include "sound.h"
#include "touchguard.h"
#include "ota.h"
#include "chime.h"
#include "model.h"
#include "version.h"

namespace status {
namespace {

constexpr uint32_t kRebootExpectMs = 75000;  // measured ~72 s on the 5690 Pro (docs/router-tr064.md)

// Free heap now / lowest since boot, PSRAM free, and the network tasks' unused
// stack. Short form for the About page, long form for the serial log.
std::string memText(bool full = false);
std::string loadShort();

// ---- Live data -> ui::State ----
ui::State* g_stp = nullptr;
#define g_st (*g_stp)
model::MoodEngine g_mood;
net::Snapshot g_n;
std::string g_restart = "-";
uint32_t g_lastPolls = 0, g_lastToast = 0, g_moodSince = 0;
model::Mood g_prevMood = model::Mood::Happy;
bool g_rebootFed = false;
double g_tgtDn = 0, g_tgtUp = 0;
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
  d.icon = model::guessKind(h.hostName, wifi);
  d.signal = wifi && h.active ? barsFor(h.macAddress) : 0;
  d.away = !h.active;
  d.ip = h.ipAddress;
  for (const auto& b : g_n.blockedIps)
    if (b == h.ipAddress && !b.empty()) d.blocked = true;
  return d;
}

std::string msOr(bool ok, int ms) { return ok ? std::to_string(ms) + " ms" : std::string("fails"); }

std::string pctText(double p) {
  char b[16];
  snprintf(b, sizeof b, p < 10 ? "%.1f %%" : "%.0f %%", p);
  return b;
}

// "9 ms, jitter 2 ms"; "no echo, TCP ok" when only TCP 443 gets through
std::string pingText() {
  if (!g_n.checksRun) return "not run yet";
  if (g_n.ipViaTcp) return "no echo, TCP 443 ok";
  if (!g_n.internetOk) return "no answer";
  std::string t = std::to_string(g_n.pingMs) + " ms";
  if (g_n.jitterMs >= 0) t += ", jitter " + std::to_string(g_n.jitterMs) + " ms";
  return t;
}

// "0.0 %, Wi-Fi hop 0.0 %" (the hop is this screen's own link to the router)
std::string lossText() {
  if (g_n.lossPct < 0) return "measuring (" + std::to_string(g_n.rounds) + "/10)";
  std::string t = pctText(g_n.lossPct);
  if (g_n.routerLossPct >= 0) t += ", Wi-Fi hop " + pctText(g_n.routerLossPct);
  return t;
}

// "279.08.52" -> "8.52" (FRITZ!OS naming); anything else unchanged.
std::string shortVersion(const std::string& v) {
  const size_t dot = v.find('.');
  if (dot == std::string::npos || dot + 1 >= v.size()) return v;
  std::string r = v.substr(dot + 1);
  if (r.size() > 1 && r[0] == '0') r.erase(0, 1);
  return r;
}

std::string updateText() {
  if (!g_n.updKnown) return "not read yet";
  const std::string& m = g_n.upd.autoMode;
  std::string t = m == "notify" ? "asks on this screen" : m == "all" ? "router installs itself"
                : m == "important" ? "router installs important ones" : m == "off" ? "off" : m;
  if (g_n.updating && g_n.rebooting) return t + ", installing now";
  if (g_n.upd.available)
    t += ", " + (g_n.upd.version.empty() ? std::string("new version") : shortVersion(g_n.upd.version)) + " ready" +
         (g_st.updApproved.empty() ? "" : ", tonight 03:00");
  return t;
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
      {"Updates", updateText()},
      {"Uptime", have && g_n.routerReachable ? uptimeText(i.uptimeSeconds) : "-"},
      {"Line", line},
      {"Usable speed", g_st.lineKnown && g_n.usableDnMbps > 1
                           ? std::to_string(g_st.lineDn) + "/" + std::to_string(g_st.lineUp) + " Mbit/s"
                           : std::string("not reported")},
      {"Internet", !g_n.haveWan ? std::string("-")
                   : g_n.wan.connected() && g_n.wan.uptimeSeconds ? "up " + uptimeText(g_n.wan.uptimeSeconds)
                                                                  : g_n.wan.connectionStatus},
      {"WAN address", g_n.externalIp.empty() ? "none" : g_n.externalIp},
      {"Router address", ROUTER_HOST},
      {"Wi-Fi", wifi},
      {"Ping", pingText()},
      {"Loss (5 min)", lossText()},
      {"DNS router / 1.1.1.1", !g_n.checksRun ? std::string("not run yet") : msOr(g_n.dnsOk, g_n.dnsMs) + " / " + msOr(g_n.extDnsOk, g_n.extDnsMs)},
      {"Last answer", g_n.lastOkMs ? (ago < 5 ? std::string("just now") : std::to_string(ago) + " s ago") : "never"}};

  // Which access point: the router's own (its BSSIDs come over TR-064) or another one (the repeater)
  std::string via;
  bool known = false;
  for (int i = 0; i < 3; ++i)
    if (g_n.haveWlan[i] && !g_n.wlan[i].bssid.empty()) {
      known = true;
      if (strcasecmp(g_n.wlan[i].bssid.c_str(), g_n.bssid.c_str()) == 0) via = "router";
    }
  if (known && via.empty() && !g_n.bssid.empty()) via = "repeater";
  char rssi[40];
  snprintf(rssi, sizeof rssi, "%d dBm%s%s", g_n.rssi, via.empty() ? "" : " via ", via.c_str());
  char temp[16];
  const float tc = temperatureRead();
  snprintf(temp, sizeof temp, "%.0f C", tc);
  g_st.aboutScreen = {{"Board", "Waveshare 3.5\" -C"},
                      {"Firmware", FW_VERSION},
                      {"Address", g_n.wifiUp ? g_n.ip : "not connected"},
                      {"Wi-Fi signal", g_n.wifiUp ? rssi : "-"},
                      {"Time source", !strcmp(rtc::source(), "NTP") ? std::string("NTP - synced")
                                      : !strcmp(rtc::source(), "RTC") ? std::string("clock chip (no NTP yet)")
                                                                       : std::string("none yet (no internet)")},
                      {"Running for", uptimeText(millis() / 1000)},
                      {"Backlight", std::to_string(g_st.brightness) + " %"},
                      {"Screensaver", "after " + (g_st.saverAfterS < 60 ? std::to_string(g_st.saverAfterS) + " s" : std::to_string(g_st.saverAfterS / 60) + " min") +
                                     (g_st.clockSaver ? ", clock stays on" : ", then screen off")},
                      {"Chip temp", temp},
                      {"Last start", g_restart},
                      {"Memory", memText()},
                      {"Router login", g_n.authFailed ? "REFUSED" : (g_n.everReached ? "ok" : "not yet")},
                      {"Touch", touchguard::summary()},
                      {"Router load", loadShort()}};
  // Good / fair / bad next to the hardware values (thresholds in model.h)
  auto r = [](model::Rating x) { return std::make_pair(static_cast<int8_t>(x.level), std::string(x.word)); };
  const std::pair<int8_t, std::string> none{-1, ""};
  const model::Rating mem = model::rateMemory(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
                                              heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
  g_st.aboutScreenRate = {none, none, none, g_n.wifiUp ? r(model::rateSignal(g_n.rssi)) : none, none, none,
                          none, none, r(model::rateTemp(tc)), none, r(mem), none,
                          touchguard::counters().errors ? std::make_pair(int8_t(1), std::string("errors")) : none, none};
}

// "since 12:04" when the clock is set, else "for 3:20".
std::string sinceText(uint32_t sinceS) {
  const time_t now = time(nullptr);
  if (now < 1700000000) return "for " + mmss(sinceS);
  const time_t t0 = now - static_cast<time_t>(sinceS);
  struct tm lt;
  localtime_r(&t0, &lt);
  char b[16];
  snprintf(b, sizeof b, "since %02d:%02d", lt.tm_hour, lt.tm_min);
  return b;
}

// Home (redesign): the status line above the title, the "What to do" card in
// a fault, and the tile values. Advice follows the DNS model: restarting the
// router helps only when the router itself is the broken part.
void fillHomeExtras(ui::HomeData& h, uint32_t since, model::DnsState dstate, bool up, bool dnsDown) {
  using model::Mood;
  const std::string when = sinceText(since);
  h.todo.clear();
  h.todoHint.clear();
  h.lossPct = g_n.checksRun && g_n.internetOk ? g_n.lossPct : -1;
  h.dnsBad = dnsDown;
  h.wifiDbm = g_n.wifiUp ? g_n.rssi : 0;
  if (h.wifiDbm) {
    const model::Rating sig = model::rateSignal(h.wifiDbm);
    h.wifiLevel = static_cast<int>(sig.level);
    h.wifiWord = sig.word;
  } else {
    h.wifiLevel = -1;
    h.wifiWord.clear();
  }
  const bool screenTrouble = model::screenLink(g_n.wifiUp, g_n.rssi, g_n.lastRssi) != model::ScreenLink::Ok;
  h.screenLink = screenTrouble && (h.mood == Mood::Worried || h.mood == Mood::Down);
  switch (h.mood) {
    case Mood::Happy: h.status = "Internet online"; break;
    case Mood::Meh: h.status = "Working, a bit slow"; break;
    case Mood::Rebooting: h.status = "Router restarting"; break;
    case Mood::Worried:
    case Mood::Down:
      if (screenTrouble) {
        h.status = "This screen's Wi-Fi";
        h.todo = g_n.wifiUp ? "Move the screen closer to the router" : "Wait, the screen reconnects by itself";
        h.todoHint = "The rest of the network is probably fine";
      } else if (h.mood == Mood::Down) {
        h.status = "Router silent " + when;
        h.todo = "Check that the router has power";
        h.todoHint = g_n.authFailed ? "The router refused the screen's login (screen-user)" : "Lights on? If so, wait a minute";
      } else if (up && dnsDown) {
        h.status = "DNS failing " + when;
        if (dstate == model::DnsState::RouterBroken) {
          h.todo = "Restart the router";
          h.todoHint = "Actions > Reboot router (PIN)";
        } else {
          h.todo = "Wait: the outside DNS fails too";
          h.todoHint = "Not your router. Your provider or the DNS service";
        }
      } else if (up && g_n.checksRun && g_n.internetOk && g_n.lossPct >= model::kBadLossPct) {
        h.status = "Packet loss " + when;
        h.todo = "Restart the router if it lasts";
        h.todoHint = "Actions > Reboot router (PIN)";
      } else if (up) {
        h.status = "Offline " + when;
        h.todo = "Restart the router";
        h.todoHint = "Line is up, the internet does not answer";
      } else {
        h.status = "Line down " + when;
        h.todo = "Check the DSL cable, then wait";
        h.todoHint = "If it lasts, restart the router (Actions)";
      }
      break;
  }
}

// ---- Start-up screen steps (Screen is set by main) ----
void updateStartup(uint32_t now) {
  if (!g_st.starting) return;
  auto set = [](int i, int lvl, const std::string& t) {
    g_st.startLevel[i] = static_cast<int8_t>(lvl);
    g_st.startText[i] = t;
  };
  char b[48];
  if (g_n.wifiUp) {
    const model::Rating sig = model::rateSignal(g_n.rssi);
    snprintf(b, sizeof b, "%d dBm, %s", g_n.rssi, sig.word);
    set(1, static_cast<int>(sig.level), b);
  } else {
    set(1, -1, "joining...");
  }
  if (g_n.authFailed) set(2, 2, "login refused");
  else if (g_n.everReached) set(2, 0, g_n.info.modelName.empty() ? "answering" : g_n.info.modelName);
  else if (!g_n.wifiUp) set(2, -1, "waiting for Wi-Fi");
  else if (g_n.polls >= 3) set(2, 2, "not answering");
  else set(2, -1, "connecting...");
  if (g_n.checksRun && g_n.internetOk && g_n.dnsOk) {
    snprintf(b, sizeof b, "online, %d ms", g_n.pingMs);
    set(3, 0, b);
  } else if (g_n.checksRun && g_n.internetOk) {
    set(3, 1, "online, DNS not answering");
  } else if (g_n.checksRun) {
    set(3, 2, "no answer");
  } else {
    set(3, -1, g_n.wifiUp ? "checking..." : "waiting for Wi-Fi");
  }
  // Leave 1.5 s after every step has a result, or after 30 s whatever the
  // state (Home then shows the real problem).
  static uint32_t doneAt = 0;
  bool done = true;
  for (int i = 0; i < 4; ++i) done = done && g_st.startLevel[i] >= 0;
  if (done && !doneAt) doneAt = now;
  if ((doneAt && now - doneAt >= 1500) || now >= 30000) {
    g_st.starting = false;
    Serial.printf("start-up screen done after %.1f s: wifi=%s router=%s internet=%s\n", now / 1000.0,
                  g_st.startText[1].c_str(), g_st.startText[2].c_str(), g_st.startText[3].c_str());
  }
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
  static bool prevWanUp = false;
  static uint32_t prevWanUptime = 0;
  if (g_n.rebooting && !prevRebooting) evlog::instant(g_n.updating ? Type::RouterUpdate : Type::RebootFromScreen);
  static uint32_t prevHops = 0;
  if (g_n.apHops != prevHops) {
    prevHops = g_n.apHops;
    evlog::instant(Type::ApLeft, static_cast<uint8_t>(std::min(g_n.apStrikes, 255)));
  }
  prevRebooting = g_n.rebooting;
  if (g_n.routerReachable && g_n.info.uptimeSeconds) {
    const bool restarted = prevUptime && g_n.info.uptimeSeconds + 10 < prevUptime;
    if (restarted) evlog::instant(Type::RouterRestart);
    prevUptime = g_n.info.uptimeSeconds;
    if (g_n.haveWan) {
      const bool wanUpNow = g_n.wan.connected();
      if (model::wanReconnected(prevWanUp, prevWanUptime, wanUpNow, g_n.wan.uptimeSeconds, restarted))
        evlog::instant(Type::WanReconnect);
      prevWanUp = wanUpNow;
      prevWanUptime = g_n.wan.uptimeSeconds;
    }
  }
  // Rules in model::eventConditions (host-tested): a weak screen link is the
  // screen's problem and is logged apart from the router's.
  model::EventInput in;
  in.everReached = g_n.everReached;
  in.wifiUp = g_n.wifiUp;
  in.rssi = g_n.rssi;
  in.routerReachable = g_n.routerReachable;
  in.rebooting = g_n.rebooting;
  in.haveWan = g_n.haveWan;
  in.wanUp = wanUp();
  in.checksRun = g_n.checksRun;
  in.internetOk = g_n.internetOk;
  in.dnsOk = g_n.dnsOk;
  if (!in.everReached) return;  // start-up: Wi-Fi joining is not an outage
  const model::EventConditions c = model::eventConditions(in);
  evlog::track(Type::ScreenWifi, c.screenWifi, now, 5);
  evlog::track(Type::ScreenWeak, c.screenWeak, now, 10);
  evlog::track(Type::RouterSilent, c.routerSilent, now, 6);
  evlog::track(Type::LineDown, c.lineDown, now, 4);
  // One failed check round (3 pings) is enough; the next good round ends it.
  // A return within a minute reopens the same event (model::OutageLog).
  evlog::track(Type::NoInternet, c.noInternet, now, 0);
  evlog::track(Type::DnsFail, c.dnsFail, now, 0);
  // Loss is already a 5-min figure: no extra debounce.
  evlog::track(Type::HeavyLoss, g_n.checksRun && g_n.internetOk && g_n.lossPct >= model::kBadLossPct, now, 0);

  // Chimes (model::ChimeRules, host-tested). The screen's own Wi-Fi trouble and
  // a reboot sent from this screen are "unknown", never an alert.
  static model::ChimeRules chimes;
  const model::NetSense sense = (c.screenWifi || g_n.rebooting) ? model::NetSense::Unknown
                                : (c.lineDown || c.noInternet || c.dnsFail || c.routerSilent) ? model::NetSense::Down
                                                                                               : model::NetSense::Up;
  model::ChimeConfig cfg;
  cfg.enabled = g_st.soundLevel > 0;
  cfg.reminder = g_st.chimeReminder;
  const bool quiet = g_st.chimeQuiet && model::inQuietHours(g_st.home.minuteOfDay, ui::kQuietStartMin, ui::kQuietEndMin);
  switch (chimes.step(now, sense, quiet, cfg)) {
    case model::ChimeOut::Alert: sound::play(sound::Chime::Alert); break;
    case model::ChimeOut::Recovered: sound::play(sound::Chime::Recovered); break;
    case model::ChimeOut::Reminder: sound::play(sound::Chime::Reminder); break;
    case model::ChimeOut::None: break;
  }
}

// DSL drops from the router's log (dsllog): hour chart and summary for
// History > Drops. Refilled when a drop is added, else once a minute (the
// 30-day window moves).
void fillDsl() {
  static uint32_t lastV = 0, lastMs = 0;
  const uint32_t now = millis();
  if (lastV == dsllog::version() && lastMs && now - lastMs < 60000) return;
  lastV = dsllog::version();
  lastMs = now;
  const auto h = dsllog::byHour(ui::kDslDays);
  for (int i = 0; i < 24; ++i) g_st.dslByHour[i] = h[i];
  g_st.dslSummary = dsllog::summary(ui::kDslDays);
  g_st.dslWeb = ota::webAddress();
  ++g_st.dslVersion;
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
    r.what = evlog::name(e);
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
    const bool instant = e.type == Type::RouterRestart || e.type == Type::RebootFromScreen ||
                         e.type == Type::ScreenRestart || e.type == Type::WanReconnect ||
                         e.type == Type::TouchRecovered || e.type == Type::ApLeft ||
                         e.type == Type::RouterUpdate;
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

// One history point per check round (every 10 s): ping, the traffic peak
// since the last round, echo loss, and the worst state (model::HistState).
void feedHistory() {
  static int lastRound = 0;
  static bool filled = false;
  static double peakDn = 0, peakUp = 0;
  if (g_n.rateValid && g_n.routerReachable) {
    peakDn = std::max(peakDn, g_n.downMbps);
    peakUp = std::max(peakUp, g_n.upMbps);
  }
  const time_t tn = time(nullptr);
  const uint32_t epoch = tn > 1700000000 ? static_cast<uint32_t>(tn) : 0;
  if (g_n.rounds == lastRound) {
    if (!filled) {  // the file's 24 h and 7 days before the first round
      filled = true;
      histstore::fill(g_st, epoch);
    }
    return;
  }
  if (lastRound == 0) {  // start-up lines are lost before USB reopens
    Serial.printf("history: %s\n", histstore::note());
    Serial.printf("rtc: %s; time source now %s\n", rtc::note(), *rtc::source() ? rtc::source() : "none");
    Serial.printf("sound: %s\n", sound::note());
    Serial.printf("ota: %s\n", ota::note());
  }
  lastRound = g_n.rounds;
  model::HistSample s;
  s.pingMs = g_n.internetOk && !g_n.ipViaTcp ? g_n.pingMs : -1;
  s.downMbps = peakDn;
  s.upMbps = peakUp;
  peakDn = peakUp = 0;
  s.lost = g_n.roundLost;
  s.sent = g_n.roundSent;
  if (model::screenLink(g_n.wifiUp, g_n.rssi, g_n.lastRssi) != model::ScreenLink::Ok) {
    s.state = model::HsNoData;  // this screen's own link: the network can't be judged
  } else {
    switch (g_st.home.mood) {
      case model::Mood::Happy: s.state = model::HsOk; break;
      case model::Mood::Meh: s.state = model::HsMeh; break;
      case model::Mood::Worried: s.state = model::HsNoInternet; break;
      default: s.state = model::HsNoRouter; break;  // down or rebooting
    }
  }
  histstore::addRound(s, epoch);
  histstore::fill(g_st, epoch);
  if (ui::showingHistory()) ui::rebuild();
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
    o.dnsOk = !g_n.checksRun || g_n.dnsOk;
    o.dnsMs = g_n.checksRun && g_n.dnsOk ? g_n.dnsMs : -1;
    o.lossPct = g_n.checksRun && g_n.internetOk ? g_n.lossPct : -1;
    o.jitterMs = g_n.checksRun && g_n.internetOk ? g_n.jitterMs : -1;
    h.mood = g_mood.update(o, now);
  }
  if (h.mood != g_prevMood) {
    g_prevMood = h.mood;
    g_moodSince = now;
  }
  const uint32_t since = (now - g_moodSince) / 1000;
  const bool o_radiosOff = g_n.haveWlan[0] && on == 0;
  const bool dnsDown = g_n.checksRun && g_n.internetOk && !g_n.dnsOk;
  const bool dnsSlow = g_n.checksRun && g_n.dnsOk && g_n.dnsMs >= model::MoodEngine::kMehDnsMs;
  model::DnsInput dn;
  dn.ran = g_n.checksRun;
  dn.routerOk = g_n.dnsOk;
  dn.routerMs = g_n.dnsMs;
  dn.externalOk = g_n.extDnsOk;
  dn.ipOk = g_n.internetOk;
  const model::DnsState dstate = model::dnsState(dn);
  const bool lossy = g_n.checksRun && g_n.internetOk && g_n.lossPct >= model::kMehLossPct;
  const bool jittery = g_n.checksRun && g_n.internetOk && g_n.jitterMs >= model::kMehJitterMs;
  const uint32_t okAgo = g_n.lastOkMs ? (now - g_n.lastOkMs) / 1000 : 0;
  switch (h.mood) {
    case Mood::Happy: {
      std::string t = g_n.haveLink && !g_n.link.accessType.empty() ? g_n.link.accessType : "Internet";
      h.moodSub = t + (g_st.lineKnown ? " " + std::to_string(g_st.lineDn) + " / " + std::to_string(g_st.lineUp) : std::string(" online")) +
                  " · router up " + uptimeText(g_n.info.uptimeSeconds);
      h.saverStatus = g_n.checksRun && g_n.internetOk ? "Online  \u00B7  " + std::to_string(g_n.pingMs) + " ms" : "Online";
      break;
    }
    case Mood::Meh:
      if (o_radiosOff) {
        h.moodSub = "Some Wi-Fi radios are off";
        h.saverStatus = "Wi-Fi radio off";
      } else if (lossy) {
        h.moodSub = "Some packets get lost (" + pctText(g_n.lossPct) + " in 5 min): calls may stutter";
        h.saverStatus = "Packet loss " + pctText(g_n.lossPct);
      } else if (jittery && !(g_n.pingMs >= model::MoodEngine::kMehLatencyMs) && !dnsSlow) {
        h.moodSub = "Unsteady connection - jitter " + std::to_string(g_n.jitterMs) + " ms";
        h.saverStatus = "Unsteady - jitter " + std::to_string(g_n.jitterMs) + " ms";
      } else if (dnsSlow && !(g_n.internetOk && g_n.pingMs >= model::MoodEngine::kMehLatencyMs)) {
        h.moodSub = "Name lookups are slow (DNS " + std::to_string(g_n.dnsMs) + " ms): websites open late";
        h.saverStatus = "Slow DNS - " + std::to_string(g_n.dnsMs) + " ms";
      } else {
        h.moodSub = "Internet is slow - ping " + std::to_string(g_n.pingMs) + " ms";
        h.saverStatus = "Slow - " + std::to_string(g_n.pingMs) + " ms";
      }
      break;
    case Mood::Worried:
      if (up && dnsDown) {  // the internet answers, names do not
        h.title = "Websites won't open";
        h.moodSub = dstate == model::DnsState::RouterBroken
                        ? "Router's DNS fails (outside works). Restart router - " + mmss(since)
                        : "DNS fails, also outside the house; internet is fine - " + mmss(since);
        h.saverStatus = "DNS failing - " + mmss(since);
        break;
      }
      if (up && g_n.checksRun && g_n.internetOk && g_n.lossPct >= model::kBadLossPct) {
        h.title = "Heavy packet loss";
        h.moodSub = pctText(g_n.lossPct) + " of packets lost in 5 min: calls and games break up";
        h.saverStatus = "Packet loss " + pctText(g_n.lossPct);
        break;
      }
      if (up)  // line up but pings fail
        h.moodSub = "Line is up, but the internet does not answer - " + mmss(since);
      else
        h.moodSub = "Router is fine, the line is not (" +
                    (g_n.haveWan ? g_n.wan.connectionStatus : std::string("no WAN status")) + ") - " + mmss(since);
      h.saverStatus = "No internet - " + mmss(since);
      break;
    case Mood::Down:
      if (model::screenLink(g_n.wifiUp, g_n.rssi, g_n.lastRssi) != model::ScreenLink::Ok) {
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
  fillHomeExtras(h, since, dstate, up, dnsDown);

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
  di.lossPct = measured && g_n.internetOk ? g_n.lossPct : -1;
  di.jitterMs = measured && g_n.internetOk ? g_n.jitterMs : -1;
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
      g_st.checkText[3] = !g_n.internetOk ? std::string("no answer")
                          : g_n.ipViaTcp ? std::string("TCP only")
                          : lossy        ? pctText(g_n.lossPct) + " loss"
                          : jittery      ? "jitter " + std::to_string(g_n.jitterMs) + " ms"
                                         : std::to_string(g_n.pingMs) + " ms";
      g_st.checkText[4] = g_n.dnsOk ? std::to_string(g_n.dnsMs) + " ms"
                          : dstate == model::DnsState::RouterBroken ? std::string("router fails")
                                                                     : std::string("no answer");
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
      g_st.verdict = jittery && g_n.pingMs < model::kSlowInternetMs
                         ? "Everything works, but reply times jump around (jitter). Video calls may stutter; often heavy use in the house."
                         : "Everything works, but the internet answers slowly. Heavy use in the house, or a busy line.";
      break;
    case model::Verdict::Lossy:
      g_st.verdict = "The internet works, but " + pctText(g_n.lossPct) +
                     " of packets get lost. If it stays, try Reconnect; if the line keeps losing, call your provider.";
      break;
    case model::Verdict::DnsDown:
      g_st.verdict = dstate == model::DnsState::RouterBroken
                         ? "The internet answers and outside DNS works, but the router's DNS fails, so websites will not open. Restart the router."
                         : "The internet answers, but name lookups fail, also outside the house: provider DNS trouble or filtering. Try Reconnect.";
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
  fillDsl();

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
                    std::to_string(g_st.routerStale) + "|" + std::to_string(g_st.updAvailable) +
                    std::to_string(g_st.updRunning) + g_st.updApproved + g_st.updVersion;
  // Ping/DNS times change every check: only redraw for them while Diagnose is open.
  const bool diag = ui::showingDiagnose();
  for (int i = 0; i < 5; ++i)
    sig += "|" + std::to_string(static_cast<int>(g_st.check[i])) + (i < 3 || diag ? g_st.checkText[i] : "");
  if (diag) sig += g_st.checkedAt.substr(0, 10);
  sig += "|log" + std::to_string(evlog::version());
  if (ui::showingHistory()) sig += "|dsl" + std::to_string(g_st.dslVersion);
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
                "wan=%s link=%s %lu/%lu | rate=%d %.2f/%.2f | hosts=%u wlan=%d%d%d%d guest_pw=%d guests=%d sta=%u | ping=%d dns=%d ext=%d tcp=%d gw=%d loss=%.1f hop=%.1f jit=%d | mood=%s polls=%lu | %s\n",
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
                g_n.extDnsOk ? g_n.extDnsMs : -1, g_n.ipViaTcp, g_n.routerPingMs, g_n.lossPct, g_n.routerLossPct,
                g_n.jitterMs, model::moodName(g_st.home.mood),
                static_cast<unsigned long>(g_n.polls), memText(true).c_str());
}
// "1.5 calls/s, 2.1 kB/s" over the time since start.
std::string loadShort() {
  const net::Load l = net::load();
  const double s = l.sinceMs / 1000.0;
  if (s < 10) return "measuring...";
  char b[64];
  snprintf(b, sizeof b, "%.2f calls/s, %.1f kB/s", l.tr064Requests / s, (l.tr064BytesOut + l.tr064BytesIn) / 1024.0 / s);
  return b;
}

std::string memText(bool full) {
  char b[160];
  const unsigned heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
  const unsigned minHeap = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
  const unsigned psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
  if (!full) {
    snprintf(b, sizeof b, "%u KB free (low %u)", heap, minHeap);
  } else {
    int poll = -1, checks = -1;
    net::stackFree(poll, checks);
    snprintf(b, sizeof b, "heap=%uK min=%uK psram=%uK stack_free tr064=%d checks=%d loop=%u temp=%.0fC ap=%s", heap,
             minHeap, psram, poll, checks, static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), temperatureRead(),
             g_n.bssid.c_str());
  }
  return b;
}

}  // namespace

void begin(ui::State* st) { g_stp = st; }

void setRestart(const std::string& text) { g_restart = text; }

// Router firmware update: copy the router's answer, and install an approved
// version at night (model::updateStep). The approval is one NVS write when
// given and one when used or dropped.
void routerUpdate(uint32_t now) {
  g_st.updKnown = g_n.updKnown;
  g_st.updAvailable = g_n.updKnown && g_n.upd.available;
  g_st.updVersion = g_n.upd.version;
  g_st.updMode = g_n.upd.autoMode;
  g_st.updRunning = g_n.updating && g_n.rebooting;
  static uint32_t sentAt = 0;
  model::UpdateGate gt;
  gt.approved = !g_st.updApproved.empty();
  gt.approvedVersion = g_st.updApproved;
  gt.infoKnown = g_n.updKnown && !g_n.updating;
  gt.available = g_n.upd.available;
  gt.version = g_n.upd.version;
  const time_t t = time(nullptr);
  gt.timeKnown = t > 1700000000;
  if (gt.timeKnown) {
    struct tm lt;
    localtime_r(&t, &lt);
    gt.hour = lt.tm_hour;
    gt.minute = lt.tm_min;
  }
  gt.routerOk = g_n.routerReachable && !g_n.rebooting;
  gt.sentRecently = sentAt && now - sentAt < 2 * 3600000u;
  // Hourly "ding-dong" while an update waits for approval; never in quiet
  // hours (22-07, whatever the quiet setting) or with sound off.
  static model::UpdateChime chime;
  const bool waiting = g_st.updAvailable && g_st.updApproved.empty() && !g_st.updRunning;
  const bool night = g_st.home.minuteOfDay < 0 ||
                     model::inQuietHours(g_st.home.minuteOfDay, ui::kQuietStartMin, ui::kQuietEndMin);
  if (chime.step(waiting, g_st.soundLevel > 0 && !night, now)) sound::play(sound::Chime::Update);
  switch (model::updateStep(gt)) {
    case model::UpdateStep::Install:
      sentAt = now;
      Serial.printf("router update: installing approved %s\n", g_st.updApproved.c_str());
      g_st.updApproved.clear();  // used: the router reports the result after its restart
      settings::changed();
      net::request(net::Action::UpdateNow);
      break;
    case model::UpdateStep::Drop:
      Serial.printf("router update: approval for %s dropped (router now offers '%s')\n", g_st.updApproved.c_str(),
                    g_n.upd.available ? g_n.upd.version.c_str() : "nothing");
      g_st.updApproved.clear();
      settings::changed();
      break;
    case model::UpdateStep::Wait:
      break;
  }
}

void update(uint32_t now, bool live, double& tgtDn, double& tgtUp) {
  g_n = net::snapshot();
  updateClock();
  if (!live) {
    g_st.starting = false;  // demo mode: no start-up checklist
    return;
  }
  updateStartup(now);
  routerUpdate(now);  // before applySnapshot: its fields are in the rebuild signature
  applySnapshot(now);
  feedHistory();
  tgtDn = g_tgtDn;
  tgtUp = g_tgtUp;
  logStatus(now);
}

void refreshAbout() { fillAbout(); }

std::string loadText() {
  const net::Load l = net::load();
  const double s = l.sinceMs / 1000.0 > 1 ? l.sinceMs / 1000.0 : 1;
  const double tr = l.tr064BytesOut + l.tr064BytesIn;
  // Echo: 64 B payload + 28 B headers each way; DNS about 80 B out and back.
  const double echoBytes = (l.echoRouter + l.echoInet) * 92.0 * 2;
  const double dnsBytes = l.dnsQueries * 80.0 * 2;
  char b[900];
  snprintf(b, sizeof b,
           "since start %.0f s (%.1f h)\n"
           "TR-064 to router: %lu requests (%.2f/s, each a new TCP connection), %lu failed, %lu answered 401 (digest login rounds)\n"
           "  bytes out %.1f kB, in %.1f kB, together %.2f kB/s = %.1f kbit/s; time in calls avg %.0f ms, max %lu ms\n"
           "Echo (ping) to router: %lu sent, %lu lost (%.2f %%)\n"
           "Echo to internet: %lu sent, %lu lost (%.2f %%)\n"
           "DNS queries: %lu, %lu failed; TCP probes to 1.1.1.1:443: %lu; check rounds: %lu\n"
           "check traffic about %.3f kB/s = %.2f kbit/s (estimate from counts)\n"
           "all screen traffic about %.1f kbit/s = %.4f %% of a 41 Mbit/s upload\n"
           "memory: %s\n",
           s, s / 3600, static_cast<unsigned long>(l.tr064Requests), l.tr064Requests / s,
           static_cast<unsigned long>(l.tr064Failures), static_cast<unsigned long>(l.tr064Unauthorized),
           l.tr064BytesOut / 1024.0, l.tr064BytesIn / 1024.0, tr / 1024 / s, tr * 8 / 1000 / s,
           l.tr064Requests ? static_cast<double>(l.tr064MsTotal) / l.tr064Requests : 0.0,
           static_cast<unsigned long>(l.tr064MsMax), static_cast<unsigned long>(l.echoRouter),
           static_cast<unsigned long>(l.echoRouterLost), l.echoRouter ? 100.0 * l.echoRouterLost / l.echoRouter : 0.0,
           static_cast<unsigned long>(l.echoInet), static_cast<unsigned long>(l.echoInetLost),
           l.echoInet ? 100.0 * l.echoInetLost / l.echoInet : 0.0, static_cast<unsigned long>(l.dnsQueries),
           static_cast<unsigned long>(l.dnsFailures), static_cast<unsigned long>(l.tcpProbes),
           static_cast<unsigned long>(l.checkRounds), (echoBytes + dnsBytes) / 1024 / s, (echoBytes + dnsBytes) * 8 / 1000 / s,
           (tr + echoBytes + dnsBytes) * 8 / 1000 / s, (tr + echoBytes + dnsBytes) * 8 / s / 41e6 * 100, memText(true).c_str());
  return b;
}

std::string logText() {
  std::string out = "start (local time),duration_s,open,event\n";
  for (const auto& e : evlog::entries()) {
    char t[32] = "time not known";
    if (e.start) {
      const time_t tt = e.start;
      struct tm lt;
      localtime_r(&tt, &lt);
      strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", &lt);
    }
    char b[128];
    snprintf(b, sizeof b, "%s,%lu,%s,%s\n", t, static_cast<unsigned long>(e.dur), e.open ? "open" : "", evlog::name(e));
    out += b;
  }
  return out;
}

void forceRebuild() { g_structSig.clear(); }

}  // namespace status
