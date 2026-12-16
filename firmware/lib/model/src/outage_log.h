// Outage log rules: debounce, merge flaps, ring of the last kMax events, and
// when to write it to flash. Portable C++17 (host-tested); the board's
// firmware/app/eventlog.cpp only adds NVS storage and the clock.
//
// Flash wear: every save rewrites the whole log (up to 60 x 12 bytes). A line
// that drops and returns every 10 s used to cause ~8,600 saves a day. Now:
//  - a condition that returns within kMergeS of clearing reopens the same
//    event instead of adding a new one;
//  - saves are throttled to one per kSaveEveryMs (a first outage after a
//    quiet spell is saved after kFirstSaveMs, so a restart soon after it
//    does not lose it).
#pragma once
#include <cstdint>
#include <vector>

namespace model {

enum class EventType : uint8_t {
  LineDown = 1,          // router reports the internet connection is not Connected
  NoInternet = 2,        // line up, but pings to the internet get no answer
  DnsFail = 3,           // internet answers, name lookups fail
  RouterSilent = 4,      // the router does not answer this screen
  ScreenWifi = 5,        // this screen lost its Wi-Fi
  RouterRestart = 6,     // router uptime went back to zero (instant)
  RebootFromScreen = 7,  // reboot sent from the screen (instant)
  ScreenWeak = 8,        // this screen's Wi-Fi too weak to reach the router
  ScreenRestart = 9,     // this screen started; detail = RestartKind (instant)
  WanReconnect = 10,     // the internet connection restarted without a seen outage (instant)
  HeavyLoss = 11,        // 10 % or more of internet echoes lost over 5 min
  TouchRecovered = 12,   // touch stopped answering and the screen brought it back; detail 1 = bus, 2 = chip (instant)
  ApLeft = 13,           // the screen left an access point that did not reach the router; detail = strikes (instant)
  RouterUpdate = 14,     // router firmware update started from the screen (approved by the owner) (instant)
  Count                  // keep last
};
constexpr int kEventTypes = static_cast<int>(EventType::Count);

// Why the screen restarted (stored in the event's detail byte).
enum class RestartKind : uint8_t { PowerOn = 0, Crash = 1, Watchdog = 2, PowerDip = 3, Other = 4 };

struct LogEntry {
  uint32_t start = 0;  // epoch seconds, 0 = time not known
  uint32_t dur = 0;    // seconds; 0 while ongoing or for instant events
  EventType type = EventType::LineDown;
  bool open = false;
  uint8_t detail = 0;  // type-specific (RestartKind for ScreenRestart)
  // RAM only: when this entry was added in this session (for late time fill)
  bool timeless = false;
  uint32_t addedMs = 0;
};

class OutageLog {
 public:
  static constexpr int kMax = 60;                  // oldest dropped first
  static constexpr uint32_t kMergeS = 60;          // flap within this: same event
  static constexpr uint32_t kSaveEveryMs = 120000;  // at most one flash write per 2 min
  static constexpr uint32_t kFirstSaveMs = 15000;   // ...but a new event after a quiet spell sooner

  // Restored entries; anything open ended (or is unknown) when the screen restarted.
  void load(const std::vector<LogEntry>& oldestFirst);
  // Call every sample with the current condition. A condition must hold for
  // minS seconds to open an event and be clear as long to close it.
  // epochNow: wall-clock seconds, 0 if not known yet.
  void track(EventType t, bool bad, uint32_t nowMs, uint32_t epochNow, uint32_t minS);
  void instant(EventType t, uint32_t nowMs, uint32_t epochNow, uint8_t detail = 0);
  void clear();
  // The clock became valid: give entries added without time their start.
  void timeKnown(uint32_t nowMs, uint32_t epochNow);

  // Flash: true if a save is due now. Call markSaved() after writing.
  bool saveDue(uint32_t nowMs) const;
  void markSaved(uint32_t nowMs);
  bool dirty() const { return dirty_; }

  uint32_t version() const { return version_; }
  const std::vector<LogEntry>& oldestFirst() const { return log_; }
  std::vector<LogEntry> newestFirst() const { return {log_.rbegin(), log_.rend()}; }

 private:
  struct Tracker {
    bool bad = false;           // debounced state
    bool raw = false;
    uint32_t edgeMs = 0;        // when the raw condition last changed
    uint32_t badSinceMs = 0;    // first raw-bad sample of the current outage
    uint32_t eventStartMs = 0;  // start of the logged event (kept across a merge)
    uint32_t clearedMs = 0;     // when the event last closed
    int index = -1;             // entry in log_ (open, or closed and still mergeable)
  };
  int add(EventType t, uint32_t start, bool open, uint32_t nowMs, uint8_t detail);
  void changed(uint32_t nowMs);

  std::vector<LogEntry> log_;
  Tracker tr_[kEventTypes];
  uint32_t version_ = 1;
  bool dirty_ = false;
  uint32_t dirtySinceMs_ = 0;
  bool everSaved_ = false;
  uint32_t lastSaveMs_ = 0;
};

const char* eventName(EventType t, uint8_t detail = 0);

}  // namespace model
