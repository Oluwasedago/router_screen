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

// ---- Ping quality: loss and jitter ----------------------------------------

// The last 5 minutes of echo replies: 30 rounds of 3 echoes, one round every
// 10 s. Loss and jitter are judged only after 10 rounds. Jitter is the mean
// difference between consecutive answered echoes (as in RFC 3550, unsmoothed).
class PingWindow {
 public:
  static constexpr int kMax = 90;
  static constexpr int kMinSamples = 30;
  void add(int ms);  // -1 = no reply
  void clear() { n_ = head_ = 0; }
  int count() const { return n_; }
  bool enough() const { return n_ >= kMinSamples; }
  double lossPct() const;  // 0..100, 0 when empty
  int jitterMs() const;    // -1 if no two answered echoes in a row

 private:
  int16_t at(int i) const { return s_[(head_ - n_ + i + kMax) % kMax]; }  // 0 = oldest
  int16_t s_[kMax] = {};
  int head_ = 0, n_ = 0;
};

// Thresholds (the audit's score points where a component drops to 50).
constexpr double kMehLossPct = 2.5;  // a bit unreliable
constexpr double kBadLossPct = 10;   // calls and games break up: worried
constexpr int kMehJitterMs = 30;

// ---- DNS model --------------------------------------------------------------

// Each check round looks a name up through the router's DNS and through an
// external resolver (1.1.1.1, then 9.9.9.9), and tests IP reachability (ping,
// then TCP 443 for networks that block ping). Devices in the house use the
// router's DNS, so that one decides whether websites open.
enum class DnsState {
  Unknown,          // no round yet
  Healthy,          // router DNS answers in time
  RouterSlow,       // router DNS answers, >= kSlowDnsMs: websites open late
  RouterBroken,     // router DNS fails, external works: restart the router
  UpstreamBroken,   // both fail, IP works: provider DNS or filtering upstream
  ExternalBlocked,  // router works, external fails: info only, house unaffected
  NoInternet,       // IP does not get through (answers may come from the router's cache)
};
struct DnsInput {
  bool ran = false;
  bool routerOk = true;
  int routerMs = -1;
  bool externalOk = true;
  bool ipOk = true;
};
DnsState dnsState(const DnsInput& in);
const char* dnsStateName(DnsState s);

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
  double lossPct = -1;           // internet echo loss over 5 min, -1 if not enough samples
  int jitterMs = -1;             // internet echo jitter over 5 min, -1 if unknown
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
enum class Verdict { Ok, Slow, Lossy, DnsDown, WanDown, RouterDown, Rebooting, ScreenOffline };

struct DiagnoseInput {
  bool screenWifiOk = true;
  bool routerReachable = true;
  bool rebooting = false;  // reboot sent or uptime reset, router not back yet
  bool wanUp = true;
  bool internetOk = true;
  int internetMs = -1;     // -1 unknown
  bool dnsOk = true;
  int dnsMs = -1;          // -1 unknown
  double lossPct = -1;     // -1 not enough samples
  int jitterMs = -1;       // -1 unknown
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

// ---- Leaving an access point that leads nowhere -----------------------------

// A repeater can keep a strong link to the screen while its own link to the
// router is broken (seen 2026-12-13: -47 dBm to the repeater, router silent).
// Signal alone never shows that. Rule: the router silent for kSilentMs on a
// good link (not weak, no reboot running) -> join another access point and
// avoid this one for kAvoidMs. At most one hop per kHopEveryMs, so a router
// that is really off does not make the screen bounce.
class ApHop {
 public:
  static constexpr uint32_t kSilentMs = 60000;
  static constexpr uint32_t kHopEveryMs = 300000;
  static constexpr uint32_t kAvoidMs = 600000;
  // Call once per poll. silentOnGoodLink: Wi-Fi up, signal not weak, router
  // not answering (no login refusal), no reboot running. True: hop now.
  bool update(bool silentOnGoodLink, uint32_t nowMs);

 private:
  uint32_t silentSince_ = 0;
  uint32_t lastHop_ = 0;
  bool hopped_ = false;
};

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

// The internet connection restarted between two polls without the screen
// seeing it down: connected both times, its uptime went back (by more than
// 5 s), and the router itself did not restart. Providers force this about
// once a day on many DSL lines; it usually brings a new public address.
bool wanReconnected(bool prevConnected, uint32_t prevUptimeS, bool connected, uint32_t uptimeS,
                    bool routerRestarted);

// ---- Health ratings for the About screen -------------------------------------

// A word and a colour next to a raw value, so "41 C" or "75 KB" reads as good
// or bad at a glance. Thresholds:
//  - Chip temp (ESP32-S3 die sensor, about +-3 C): normal below 65 C, warm
//    65-79 C, hot from 80 C. It idles at 34-40 C on the desk (2026-12-13).
//  - Memory (internal RAM, which Wi-Fi and the TCP stack need): good from
//    40 KB free, low 20-39 KB, very low under 20 KB. A low point under 10 KB
//    since start also makes it "low" (sends failed at 0 KB on 2026-12-13).
//  - Wi-Fi signal: strong from -67 dBm, fair down to kWeakDbm, weak below it.
enum class Level : uint8_t { Good, Fair, Bad };
struct Rating {
  Level level;
  const char* word;
};
Rating rateTemp(float celsius);
Rating rateMemory(unsigned freeKb, unsigned lowestKb);
Rating rateSignal(int dbm);

}  // namespace model
