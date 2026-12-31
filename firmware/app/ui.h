// Screen UI built with LVGL. Layout and colours follow docs/ui-spec.md and
// simulator/index.html. The UI draws from ui::State and reports user actions
// through ui::Callbacks; it holds no router logic and no example data.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "device_kind.h"
#include "history.h"
#include "model.h"

namespace ui {

// Quiet hours for sound alerts: 22:00 to 07:00.
constexpr int kQuietStartMin = 22 * 60;
constexpr int kQuietEndMin = 7 * 60;

struct HomeData {
  double downMbps = 0, upMbps = 0;
  double downBase = 100, upBase = 40;  // speed scale base (auto: max(line rate, peak))
  model::Mood mood = model::Mood::Happy;
  std::string title;        // replaces the mood's own title when set ("Weak Wi-Fi here")
  bool screenLink = false;  // the fault is this screen's own Wi-Fi: amber, not red
  std::string moodSub;      // line under the mood title (Home)
  std::string saverStatus;  // status pill on the screensaver
  std::string status;       // short line above the title ("Internet online", "DNS failing since 12:04")
  std::string todo, todoHint;  // fault: what to do ("Restart the router") and how; empty = show speed
  double lossPct = -1;      // 5-min internet packet loss, -1 unknown
  bool dnsBad = false;      // DNS fails: the Loss tile becomes a red DNS tile
  int wifiDbm = 0;          // this screen's signal, 0 unknown
  int wifiLevel = -1;       // model::Level of wifiDbm (0 good, 1 fair, 2 weak), -1 unknown
  std::string wifiWord;     // "strong", "fair", "weak"
  int devices = -1;         // -1 unknown
  int latencyMs = -1;       // -1 unknown
  int radiosOn = -1, radiosTotal = -1;
  char clock[6] = "--:--";
  int minuteOfDay = -1;  // for the night window; -1 unknown
};

using DevIcon = model::DeviceKind;  // guessed from the name (model::guessKind)
struct Device {
  std::string name;
  std::string conn;
  DevIcon icon;
  uint8_t signal;  // 0..3, 0 = not known (no bars shown)
  bool away;
  std::string ip;        // IPv4, empty if unknown (needed to block)
  bool blocked = false;  // internet blocked on the router
};

using Rows = std::vector<std::pair<std::string, std::string>>;

// One line of the outage log (Diagnose > Log), already formatted.
struct LogRow {
  std::string when, what, dur;
  bool open = false;    // still ongoing
  bool severe = false;  // internet/line/router down (red), else amber/grey
};

struct State {
  HomeData home;
  std::string ssid;
  bool routerStale = false;  // router not answering: lists are last known

  std::vector<Device> devices;

  model::Check check[5] = {};
  std::string checkText[5];
  std::string verdict;
  std::string checkedAt;

  bool guestOn = true;
  std::string guestSsid, guestPw;
  int guestCount = -1;  // -1 not known
  bool guestKnown = false;  // guest network state read from the router
  std::string lastReboot;
  std::string rebootPin;  // also guards blocking a device and approving router updates

  // Router firmware update (Actions page). The router only reports updates when
  // its auto-update mode is "notify"; the owner approves one on the screen.
  bool updKnown = false;      // read from the router since start
  bool updAvailable = false;
  std::string updVersion;     // as the router names it, e.g. "279.08.52"
  std::string updMode;        // router auto-update mode: "notify", "important" or "all"
  std::string updApproved;    // version approved for tonight (saved in NVS); empty = none
  bool updRunning = false;    // install sent, router not back yet
  std::string screenIp;   // this screen's address (it can't block itself)  // from secrets.h; empty = reboot from the screen is disabled

  // Settings (defaults from the simulator)
  int brightness = 70;
  bool smileys = true, dark = false, clockSaver = true, autoDim = true, nightOn = true, wakeKnock = true,
       wakeAlert = true;
  int soundLevel = 2;          // sound alerts: 0 off, 1 low, 2 medium, 3 high
  bool chimeQuiet = true;      // no sound in quiet hours (kQuietStartMin-kQuietEndMin)
  bool chimeReminder = false;  // repeat every 15 min while the internet stays out
  int saverAfterS = 30;  // idle seconds before the screensaver (Settings)
  bool speedAuto = true;
  int planDn = 100, planUp = 40;
  int lineDn = 100, lineUp = 40;  // router-reported line rate (Mbit/s)
  bool lineKnown = false;         // lineDn/lineUp came from the router (else defaults)

  Rows aboutRouter, aboutScreen;
  // Optional rating per aboutScreen row (same index): a coloured word such as
  // "normal" or "low" in the row's corner. Level -1 or a shorter list = none.
  std::vector<std::pair<int8_t, std::string>> aboutScreenRate;

  // Start-up screen: shown from power-on until Wi-Fi, router and internet are
  // known, so the screen is never blank or falsely alarming while it joins.
  // Steps: Screen, Wi-Fi, Router, Internet. A touch hides it early.
  bool starting = false;
  std::string startText[4];
  int8_t startLevel[4] = {-1, -1, -1, -1};  // -1 working, else model::Level
  std::string routerFoot = "From the router over TR-064";
  std::string screenFoot = "This screen";
  std::string devicesNote;  // small note top right of Devices (one page)
  std::string dateText;
  std::vector<LogRow> logRows;  // newest first
  // History (Diagnose > History): time slots of each range, oldest first
  // (model::History::series), and a one-line summary per range.
  int histRange = 0;  // 0 = 30 min, 1 = 24 h, 2 = 7 days, 3 = DSL drops by hour
  const model::HistPoint* hist[3] = {};  // owned by the caller (PSRAM on the board)
  int histN[3] = {};
  std::string histSummary[3];
  std::string logSummary;       // e.g. "Last 24 h: 2 drops, 3 min without internet"
  // History > Drops: DSL sync losses from the router's own log (dsllog),
  // per hour of day over the last kDslDays days.
  int dslByHour[24] = {};
  std::string dslSummary;
  std::string dslWeb;  // where the full list is, e.g. "http://192.168.178.22:8032/"; empty = off
  uint32_t dslVersion = 0;
};

constexpr int kDslDays = 30;

struct Callbacks {
  void (*setBacklight)(int percent) = nullptr;
  void (*reconnect)() = nullptr;
  void (*reboot)() = nullptr;
  void (*guestToggle)() = nullptr;
  void (*guestNewPassword)() = nullptr;
  void (*rerunChecks)() = nullptr;
  void (*moodTap)() = nullptr;          // tap on the mood strip; default opens Diagnose
  void (*settingsChanged)() = nullptr;  // a setting in State changed
  void (*clearLog)() = nullptr;
  void (*blockDevice)(const char* ip, bool block) = nullptr;
  void (*updateApprove)(bool now) = nullptr;  // after the PIN: tonight at 03:00, or now
  void (*updateCancel)() = nullptr;
};

enum class Power { Active, Saver, Off };

void begin(State* state, const Callbacks& cb);
void rebuild();  // after structural changes (lists, guest, theme, mood scenario)
void refresh();  // live values: gauges, chips, mood, clock
// Call often; handles idle -> screensaver -> off (docs/ui-spec.md defaults).
void tick(uint32_t nowMs);
// Feed every touch sample. Returns true if the sample must not reach LVGL
// (the first touch on the screensaver only wakes the screen).
bool touch(bool pressed, uint32_t nowMs);
void toast(const char* text);
// Firmware update over Wi-Fi: full-screen progress (0-100) with a line of
// text under it; pct < 0 hides it.
void updateScreen(int pct, const char* line);
// BOOT button short press: show the clock screen, or wake from it.
void buttonPress();
Power power();
// Jump to a page by name (serial `page` command): home, devices, diagnose, log,
// actions, guest, settings, speed, router, screen, saver, history, start (the start-up
// screen; any other page ends it). False if unknown.
bool showPage(const char* name);
bool showingDiagnose();
bool showingLog();
bool showingHistory();      // the outage log is on screen  // the Diagnose page is on screen (live times may redraw it)
int scaleTopDown();  // gauge ceilings currently shown (for About rows)
int scaleTopUp();

}  // namespace ui
