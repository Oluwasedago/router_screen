// Demo mode: anonymous example data for screenshots and videos (serial
// `demo <scene>` on the board, tools/ui_render on the PC). No real names,
// addresses or keys. Portable: no Arduino code.
#include "demo.h"

#include <cmath>
#include <cstring>

namespace demo {

const char* const kScenes[kSceneCount] = {"off", "happy", "slow", "nointernet", "weak", "down", "reboot", "dns", "loss", "update"};

int sceneFor(const char* name) {
  for (int i = 0; i < kSceneCount; ++i)
    if (!strcmp(name, kScenes[i])) return i;
  return -1;
}

// A week of made-up history, built once: ping 8-10 ms with an evening rise,
// traffic peaking in the evenings, one 6-minute line drop yesterday evening
// (matches the demo log) and a slow spell. Ends at the demo clock, 14:32.
void fillHistory(ui::State& st) {
  static model::History* h = nullptr;
  constexpr uint32_t kEnd = 1797168720;  // Sun 13 Dec 2026 14:32 local time (13:32 UTC)
  if (!h) {
    h = new model::History();
    uint32_t seed = 12345;
    auto rnd = [&seed]() {
      seed = seed * 1103515245u + 12345u;
      return static_cast<int>((seed >> 16) & 0x7FFF);
    };
    for (uint32_t t = kEnd - 7 * 86400; t <= kEnd; t += 10) {
      const int hour = static_cast<int>(((t + 3600) % 86400) / 3600);
      const bool evening = hour >= 18 && hour <= 22;
      model::HistSample s;
      s.sent = 3;
      s.pingMs = 8 + rnd() % 3 + (evening ? 4 + rnd() % 4 : 0);
      s.downMbps = (evening ? 8 + rnd() % 40 : hour < 7 ? 0.2 : 1 + rnd() % 8) * (rnd() % 20 == 0 ? 2.5 : 1);
      s.upMbps = s.downMbps / 9 + 0.1;
      s.state = model::HsOk;
      if (t >= kEnd - 70800 && t < kEnd - 70428) {  // Sat 18:54, 6 min 12 s
        s.pingMs = -1;
        s.lost = 3;
        s.state = model::HsNoInternet;
        s.downMbps = s.upMbps = 0;
      } else if (t >= kEnd - 2 * 86400 + 30000 && t < kEnd - 2 * 86400 + 31800) {
        s.pingMs = 75 + rnd() % 40;  // a slow half hour on Friday
        s.state = model::HsMeh;
      }
      h->add(s, t);
    }
  }
  const model::History::Range rs[3] = {model::History::Range::Min30, model::History::Range::Day,
                                       model::History::Range::Week};
  const int ns[3] = {model::History::kFineN, model::History::kMidN, model::History::kHourN};
  // Allocated on first use: a static array would sit in the board's internal
  // RAM (12 KB) even when demo mode never runs.
  using Slots = model::HistPoint[model::History::kMidN];
  static Slots* slots = nullptr;
  if (!slots) slots = new Slots[3];
  for (int i = 0; i < 3; ++i) {
    h->series(rs[i], kEnd, slots[i], ns[i]);
    st.hist[i] = slots[i];
    st.histN[i] = ns[i];
    char b[80];
    model::History::describe(model::History::summarize(slots[i], ns[i]), b, sizeof b);
    st.histSummary[i] = b;
  }
}

void fill(ui::State& g_st, int g_demo, uint32_t now, double& g_tgtDn, double& g_tgtUp) {
  fillHistory(g_st);
  using model::Check;
  using model::Mood;
  ui::HomeData& h = g_st.home;
  g_st.ssid = "Home Wi-Fi";
  g_st.guestKnown = true;
  g_st.guestOn = true;
  g_st.guestSsid = "Home Guest";
  g_st.guestPw = "sunny-mango-42";
  g_st.guestCount = 2;
  g_st.routerStale = g_demo == 5;
  g_st.screenIp = "192.168.178.22";
  g_st.lineKnown = true;
  g_st.lineDn = 113;
  g_st.lineUp = 41;
  struct D { const char* n; const char* c; uint8_t s; bool away; };
  static const D devs[] = {
      {"Living room TV", "Wi-Fi - 192.168.178.40", 3, false},
      {"Work-laptop-5C-2A-91-0F", "Wi-Fi - 192.168.178.41", 3, false},
      {"Ada's phone", "Wi-Fi - 192.168.178.42", 2, false},
      {"Kitchen tablet", "Wi-Fi - 192.168.178.43", 2, false},
      {"Desktop PC", "LAN - 192.168.178.20", 0, false},
      {"Repeater", "LAN - 192.168.178.32", 0, false},
      {"Printer", "Wi-Fi - 192.168.178.44", 1, false},
      {"Router screen", "Wi-Fi - 192.168.178.22", 3, false},
      {"Doorbell", "Wi-Fi - 192.168.178.45", 2, false},
      {"Smart plug", "Wi-Fi - 192.168.178.46", 1, false},
      {"Sonos-Kitchen", "Wi-Fi - 192.168.178.47", 2, false},
      {"Galaxy-S23", "Wi-Fi - 192.168.178.48", 3, false},
      {"Hue-Bridge", "LAN - 192.168.178.23", 0, false},
      {"NAS", "LAN - 192.168.178.24", 0, false},
      {"Game console", "LAN - 192.168.178.21", 0, true},
      {"Old phone", "Wi-Fi", 0, true}};
  g_st.devices.clear();
  for (const auto& d : devs) {
    ui::Device x{d.n, d.c, model::guessKind(d.n, d.c[0] == 'W'), d.s, d.away};
    const char* ip = strstr(d.c, "192.");
    x.ip = ip ? ip : "";
    x.blocked = !strcmp(d.n, "Game console");
    g_st.devices.push_back(x);
  }
  g_st.devicesNote = "from the router";
  h.devices = 10;
  h.radiosOn = 4;
  h.radiosTotal = 4;
  h.title.clear();
  h.screenLink = false;
  // Live-looking usage: a slow swell between light and busy.
  const double t = now / 1000.0;
  const bool idle = g_demo == 3 || g_demo == 5 || g_demo == 6 || g_demo == 7;
  g_tgtDn = idle ? (g_demo == 7 ? 0.4 : 0) : 18 + 14 * sin(t / 3.0) + 4 * sin(t * 1.7);
  g_tgtUp = idle ? (g_demo == 7 ? 0.1 : 0) : 2.5 + 1.5 * sin(t / 2.3);
  for (int i = 0; i < 5; ++i) g_st.check[i] = Check::Ok;
  const char* ok[5] = {"Wi-Fi OK", "answers", "113/41", "9 ms", "11 ms"};
  for (int i = 0; i < 5; ++i) g_st.checkText[i] = ok[i];
  g_st.verdict = "Everything is working: screen, router, line, internet and DNS.";
  g_st.checkedAt = "checked just now";
  h.latencyMs = 9;
  h.status = "Internet online";
  h.todo.clear();
  h.todoHint.clear();
  h.lossPct = 0.0;
  h.dnsBad = false;
  h.wifiDbm = -58;
  h.wifiLevel = 0;
  h.wifiWord = "strong";
  switch (g_demo) {
    case 2:
      h.mood = Mood::Meh;
      h.latencyMs = 180;
      h.moodSub = "Internet is slow - ping 180 ms";
      h.status = "Working, a bit slow";
      h.saverStatus = "Slow - 180 ms";
      g_st.check[3] = Check::Warn;
      g_st.checkText[3] = "180 ms";
      g_st.verdict = "Everything works, but the internet answers slowly. Heavy use in the house, or a busy line.";
      break;
    case 3:
      h.mood = Mood::Worried;
      h.latencyMs = -1;
      h.moodSub = "Router is fine, the line is not (Disconnected)";
      h.status = "Line down since 14:29";
      h.todo = "Check the DSL cable, then wait";
      h.todoHint = "If it lasts, restart the router (Actions)";
      h.lossPct = -1;
      h.saverStatus = "No internet - 3:12";
      g_st.check[2] = Check::Bad;
      g_st.checkText[2] = "Disconnected";
      g_st.check[3] = g_st.check[4] = Check::Unknown;
      g_st.checkText[3] = g_st.checkText[4] = "no route";
      g_st.verdict = "The router is fine but has no internet connection. If a line is connected, try Reconnect; "
                     "if it stays down, call your provider.";
      break;
    case 4:
      h.mood = Mood::Worried;
      h.screenLink = true;
      h.title = "Weak Wi-Fi here";
      h.latencyMs = -1;
      h.moodSub = "Weak signal at this screen (-83 dBm). The router is probably fine.";
      h.status = "This screen's Wi-Fi";
      h.todo = "Move the screen closer to the router";
      h.todoHint = "The rest of the network is probably fine";
      h.wifiDbm = -83;
      h.wifiLevel = 2;
      h.wifiWord = "weak";
      h.lossPct = -1;
      h.saverStatus = "Weak Wi-Fi here";
      break;
    case 5:
      h.mood = Mood::Down;
      h.latencyMs = -1;
      h.devices = h.radiosOn = -1;
      h.moodSub = "Last answer 0:42 ago";
      h.status = "Router silent since 14:31";
      h.todo = "Check that the router has power";
      h.todoHint = "Lights on? If so, wait a minute";
      h.lossPct = -1;
      h.saverStatus = "Router silent";
      g_st.check[1] = Check::Bad;
      g_st.checkText[1] = "no answer";
      for (int i = 2; i < 5; ++i) g_st.check[i] = Check::Unknown, g_st.checkText[i] = "unknown";
      g_st.verdict = "The router is not answering. Check its power and the Wi-Fi link to this screen.";
      break;
    case 6:
      h.mood = Mood::Rebooting;
      h.latencyMs = -1;
      h.moodSub = "Back in about 0:48";
      h.status = "Router restarting";
      h.lossPct = -1;
      h.saverStatus = "Rebooting...";
      g_st.check[1] = Check::Warn;
      g_st.checkText[1] = "restarting";
      for (int i = 2; i < 5; ++i) g_st.check[i] = Check::Unknown, g_st.checkText[i] = "unknown";
      g_st.verdict = "Wait for the router to finish restarting.";
      break;
    case 7:
      h.mood = Mood::Worried;
      h.title = "Websites won't open";
      h.moodSub = "Router DNS fails, outside DNS works";
      h.status = "DNS failing since 12:04";
      h.todo = "Restart the router";
      h.todoHint = "Actions > Reboot router (PIN)";
      h.dnsBad = true;
      h.saverStatus = "DNS failing - 12:04";
      g_st.check[4] = Check::Bad;
      g_st.checkText[4] = "router fails";
      g_st.verdict = "The internet answers and outside DNS works, but the router's DNS fails, so websites will not open. Restart the router.";
      break;
    case 8:
      h.mood = Mood::Meh;
      h.moodSub = "Some packets get lost (4.4 % in 5 min): calls may stutter";
      h.status = "Working, a bit slow";
      h.lossPct = 4.4;
      h.saverStatus = "Packet loss 4.4 %";
      g_st.check[3] = Check::Warn;
      g_st.checkText[3] = "4.4 % loss";
      g_st.verdict = "The internet works, but 4.4 % of packets get lost. If it stays, try Reconnect; if the line keeps losing, call your provider.";
      break;
    default:
      h.mood = Mood::Happy;
      h.moodSub = "DSL 113 / 41 \u00B7 router up 2d 04h";
      h.saverStatus = "Online  ·  9 ms";
      break;
  }
  g_st.lastReboot = "Router up 2d 04h 17m";
  // Scene "update": a router update waits for approval (Actions strip, rail dot).
  g_st.updKnown = true;
  g_st.updAvailable = g_demo == 9;
  g_st.updVersion = g_demo == 9 ? "279.08.60" : "";
  g_st.updMode = "notify";
  g_st.updRunning = false;
  g_st.aboutRouter = {{"Model", "FRITZ!Box 5690 Pro"}, {"Firmware", "8.03"}, {"Updates", "asks on this screen"}, {"Uptime", "2d 04h 17m"},
                      {"Line", "DSL Up, max 140/44"}, {"Usable speed", "113/41 Mbit/s"},
                      {"Internet", "Connected"}, {"WAN address", "203.0.113.24"}, {"Router address", "192.168.178.1"},
                      {"Wi-Fi", "Home Wi-Fi + guest"}, {"Ping", "9 ms, jitter 2 ms"},
                      {"Loss (5 min)", "0.0 %, Wi-Fi hop 0.0 %"}, {"DNS router / 1.1.1.1", "11 ms / 14 ms"}, {"Last answer", "just now"}};
  g_st.aboutScreen = {{"Board", "Waveshare 3.5\" -C"}, {"Firmware", "v0.4"},
                      {"Address", "192.168.178.22"}, {"Wi-Fi signal", "-31 dBm via repeater"}, {"Time source", "NTP - synced"},
                      {"Running for", "3d 02h 41m"}, {"Backlight", std::to_string(g_st.brightness) + " %"},
                      {"Screensaver", "after 30 s, clock stays on"}, {"Chip temp", "41 C"},
                      {"Last start", "power on or RST"}, {"Memory", "142 KB free (low 118)"}, {"Router login", "ok"},
                      {"Touch", "ok, 214 taps, no errors"}, {"Router load", "1.52 calls/s, 2.3 kB/s"}};
  const std::pair<int8_t, std::string> none{-1, ""};
  g_st.aboutScreenRate = {none, none, none, {0, "strong"}, none, none, none, none, {0, "normal"}, none, {0, "good"}, none, none, none};
  // Start-up checklist (page "start"): mid-way, two steps still working
  const char* startText[4] = {"display and touch ok", "-31 dBm, strong", "FRITZ!Box 5690 Pro", "checking..."};
  const int8_t startLevel[4] = {0, 0, 0, -1};
  for (int i = 0; i < 4; ++i) {
    g_st.startText[i] = startText[i];
    g_st.startLevel[i] = startLevel[i];
  }
  g_st.logRows = {{"Sat 12 Dec  18:54:10", "Internet line down", "6 min 12 s", false, true},
                  {"Sat 12 Dec  18:47:55", "Router restarted", "", false, false},
                  {"Sat 12 Dec  16:20:31", "Screen Wi-Fi too weak", "48 s", false, false},
                  {"Fri 11 Dec  23:02:07", "DNS failing", "20 s", false, false},
                  {"Fri 11 Dec  21:15:40", "Reboot sent from screen", "", false, false}};
  g_st.logSummary = "Last 24 h: 1 drop, 6 min 12 s down";
  // History > Drops (example pattern, not real data)
  const int byHour[24] = {0, 0, 0, 5, 1, 0, 0, 0, 0, 0, 1, 1, 0, 2, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0};
  for (int i = 0; i < 24; ++i) g_st.dslByHour[i] = byHour[i];
  g_st.dslSummary = "13 drops in 30 days, 5 of them 03:00-03:59. Last 30.12. 13:19 (77 s)";
  g_st.dslWeb = "http://192.168.0.50:8032/";
  ++g_st.dslVersion;
}

}  // namespace demo
