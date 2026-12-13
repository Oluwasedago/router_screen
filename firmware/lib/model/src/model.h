// Turns raw router readings into what the screen shows: rates, mood,
// gauge scale and the diagnose chain. Portable C++17, no Arduino calls.
// Rules follow docs/ui-spec.md, docs/architecture.md and the simulator.
#pragma once
#include <cstdint>

namespace model {

// ---- Rates from byte counters ------------------------------------------

// Rate from a 32-bit byte counter that wraps. Handles single wraps, and
// re-baselines (no rate for that sample) when the reading is implausible or
// the gap is so long that the counter could have wrapped more than once.
// Call reset() when the router's uptime goes down (it rebooted).
class RateMeter {
 public:
  // maxBitsPerSecond: highest plausible rate; set it to ~1.2 x the line rate
  // the router reports. Gaps longer than 2^32 bytes at this rate (about 28 s at
  // the 1.2 Gbit/s default) give no rate, because the counter may have wrapped twice.
  explicit RateMeter(double maxBitsPerSecond = 1.2e9) : maxBps_(maxBitsPerSecond) {}
  void setMaxBitsPerSecond(double bps) { maxBps_ = bps; }
  void reset() { have_ = valid_ = false; bps_ = 0; }
  // nowMs: monotonic milliseconds (may wrap). Returns true if a new rate is ready.
  bool sample(uint32_t counter, uint32_t nowMs);
  bool valid() const { return valid_; }
  double bitsPerSecond() const { return bps_; }
  double mbps() const { return bps_ / 1e6; }

 private:
  double maxBps_;
  bool have_ = false, valid_ = false;
  uint32_t last_ = 0, lastMs_ = 0;
  double bps_ = 0;
};

// ---- Mood ----------------------------------------------------------------

enum class Mood { Happy, Meh, Worried, Down, Rebooting };
const char* moodName(Mood m);

struct Observation {
  bool routerReachable = false;  // TR-064 (or ping) answered
  bool wanUp = false;            // WANIPConnection status is Connected
  bool internetOk = true;        // internet ping answered (true if not measured)
  int latencyMs = -1;            // internet ping time, -1 if unknown
  bool radiosOn = true;          // all Wi-Fi radios that should be on are on
  bool routerUptimeReset = false;  // uptime went down since the last sample
  bool dnsOk = true;             // name lookups answer (true if not measured)
  int dnsMs = -1;                // lookup time, -1 if unknown
};

class MoodEngine {
 public:
  static constexpr int kAgreeSamples = 3;           // docs: change after 3 agreeing samples
  static constexpr int kMehLatencyMs = 60;          // happy needs latency under 60 ms
  static constexpr int kMehDnsMs = 250;             // lookups this slow make websites open late
  static constexpr uint32_t kRebootHoldMs = 180000;  // show "rebooting" for up to 3 min

  // Mood for one sample, without hysteresis.
  static Mood classify(const Observation& o);

  // Feeds one sample; returns the (damped) mood to show.
  Mood update(const Observation& o, uint32_t nowMs);
  // The screen sent a reboot: show Rebooting at once.
  void rebootSent(uint32_t nowMs);
  Mood mood() const { return mood_; }

 private:
  bool have_ = false;
  Mood mood_ = Mood::Happy;
  Mood candidate_ = Mood::Happy;
  int count_ = 0;
  bool rebooting_ = false;
  uint32_t rebootSince_ = 0;
};

// ---- Gauge scale ---------------------------------------------------------

struct Scale {
  int top;       // Mbit/s at the end of the arc
  int marks[5];  // non-linear marks, marks[0] = 0, marks[4] = top
};

// Smallest "nice" ceiling >= baseMbps (largest one if beyond the table).
// Auto mode: base = max(router line rate, peak seen). Manual: the chosen plan.
const Scale& scaleFor(double baseMbps);
// Position on the arc, 0..1. Each gap between marks gets an equal share.
double gaugeFraction(double mbps, const Scale& s);

// ---- Diagnose chain --------------------------------------------------------

enum class Check { Ok, Warn, Bad, Unknown };
enum class Node { Screen = 0, Router, Line, Internet, Dns, Count };
enum class Verdict { Ok, Slow, DnsDown, WanDown, RouterDown, Rebooting, ScreenOffline };

struct DiagnoseInput {
  bool screenWifiOk = true;
  bool routerReachable = true;
  bool rebooting = false;  // reboot sent or uptime reset, router not back yet
  bool wanUp = true;
  bool internetOk = true;
  int internetMs = -1;     // -1 unknown
  bool dnsOk = true;
  int dnsMs = -1;          // -1 unknown
};

struct DiagnoseResult {
  Check node[static_cast<int>(Node::Count)];
  Verdict verdict;
};

constexpr int kSlowInternetMs = 60;  // warn at or above (matches the mood rule)
// Warn at or above. Uncached lookups through the router took 6-226 ms on the
// real line (2026-12-12), so 100 ms flagged normal ones; 250 matches the mood.
constexpr int kSlowDnsMs = 250;

DiagnoseResult diagnose(const DiagnoseInput& in);

// ---- This screen's own Wi-Fi link -------------------------------------------

// Below this the screen's own link drops router answers (seen at -80..-84 dBm).
constexpr int kWeakDbm = -78;
enum class ScreenLink { Ok, Joining, Off, Weak };
// lastRssi: signal while last connected, 0 = never connected since boot.
ScreenLink screenLink(bool wifiUp, int rssi, int lastRssi);

// ---- Outage conditions (what the outage log tracks) -------------------------

struct EventInput {
  bool everReached = false;  // the router answered at least once since boot
  bool wifiUp = false;
  int rssi = 0;
  bool routerReachable = false;
  bool rebooting = false;
  bool haveWan = false, wanUp = false;
  bool checksRun = false, internetOk = false, dnsOk = false;
};
struct EventConditions {
  bool screenWifi = false, screenWeak = false, routerSilent = false;
  bool lineDown = false, noInternet = false, dnsFail = false;
};
// One condition per cause; a weak screen link is the screen's problem and is
// never logged as the router's. Nothing is logged before the router was first
// reached (joining Wi-Fi at start-up is not an outage).
EventConditions eventConditions(const EventInput& in);

}  // namespace model
