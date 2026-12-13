#include "model.h"

namespace model {

// ---- RateMeter -------------------------------------------------------------

bool RateMeter::sample(uint32_t counter, uint32_t nowMs) {
  if (!have_) {
    have_ = true;
    last_ = counter;
    lastMs_ = nowMs;
    return false;
  }
  const uint32_t dtMs = nowMs - lastMs_;  // unsigned: survives millis() wrap
  if (dtMs == 0) return false;
  const uint32_t delta = counter - last_;  // unsigned: survives one counter wrap
  last_ = counter;
  lastMs_ = nowMs;

  // If the line could have moved 4 GiB in this gap, a wrap is ambiguous.
  const double maxBytesInGap = maxBps_ / 8.0 * (dtMs / 1000.0);
  const double bps = delta * 8000.0 / dtMs;
  if (maxBytesInGap >= 4294967296.0 || bps > maxBps_) {
    valid_ = false;  // treat as a counter reset; next sample gives a rate
    return false;
  }
  bps_ = bps;
  valid_ = true;
  return true;
}

// ---- MoodEngine ------------------------------------------------------------

const char* moodName(Mood m) {
  switch (m) {
    case Mood::Happy: return "happy";
    case Mood::Meh: return "meh";
    case Mood::Worried: return "worried";
    case Mood::Down: return "down";
    case Mood::Rebooting: return "rebooting";
  }
  return "?";
}

Mood MoodEngine::classify(const Observation& o) {
  if (!o.routerReachable) return Mood::Down;
  if (!o.wanUp || !o.internetOk) return Mood::Worried;
  if (!o.dnsOk) return Mood::Worried;  // websites won't open, however good the ping
  if (o.dnsMs >= kMehDnsMs) return Mood::Meh;
  // The simulator also lists "speed under half of normal" for meh. Router
  // counters show traffic, not capacity, so an idle line would look slow:
  // that rule is left out until there is a real throughput signal.
  if ((o.latencyMs >= 0 && o.latencyMs >= kMehLatencyMs) || !o.radiosOn) return Mood::Meh;
  return Mood::Happy;
}

void MoodEngine::rebootSent(uint32_t nowMs) {
  rebooting_ = true;
  rebootSince_ = nowMs;
  mood_ = Mood::Rebooting;
  have_ = true;
  count_ = 0;
}

Mood MoodEngine::update(const Observation& o, uint32_t nowMs) {
  if (o.routerUptimeReset && !rebooting_) {
    rebooting_ = true;
    rebootSince_ = nowMs;
  }
  if (rebooting_) {
    const bool back = o.routerReachable && o.wanUp;
    if (!back && nowMs - rebootSince_ < kRebootHoldMs) {
      mood_ = Mood::Rebooting;
      have_ = true;
      count_ = 0;
      return mood_;
    }
    rebooting_ = false;
    mood_ = classify(o);  // leave Rebooting at once, no hysteresis
    count_ = 0;
    return mood_;
  }

  const Mood m = classify(o);
  if (!have_) {  // first sample after boot: nothing to damp against
    have_ = true;
    mood_ = m;
    return mood_;
  }
  if (m == mood_) {
    count_ = 0;
    return mood_;
  }
  if (m != candidate_ || count_ == 0) {
    candidate_ = m;
    count_ = 0;
  }
  if (++count_ >= kAgreeSamples) {
    mood_ = m;
    count_ = 0;
  }
  return mood_;
}

// ---- Gauge scale -------------------------------------------------------------

namespace {
// Same table as CEIL in simulator/index.html.
const Scale kScales[] = {
    {10, {0, 1, 2, 5, 10}},           {20, {0, 2, 5, 10, 20}},
    {25, {0, 2, 5, 10, 25}},          {40, {0, 4, 10, 20, 40}},
    {50, {0, 5, 10, 25, 50}},         {100, {0, 10, 25, 50, 100}},
    {150, {0, 15, 50, 100, 150}},     {200, {0, 20, 50, 100, 200}},
    {250, {0, 25, 50, 100, 250}},     {300, {0, 30, 100, 200, 300}},
    {500, {0, 50, 100, 250, 500}},    {1000, {0, 100, 250, 500, 1000}},
    {2000, {0, 200, 500, 1000, 2000}}, {5000, {0, 500, 1000, 2500, 5000}},
    {10000, {0, 1000, 2500, 5000, 10000}},
};
constexpr int kScaleCount = sizeof(kScales) / sizeof(kScales[0]);
}  // namespace

const Scale& scaleFor(double baseMbps) {
  for (int i = 0; i < kScaleCount; ++i)
    if (kScales[i].top >= baseMbps) return kScales[i];
  return kScales[kScaleCount - 1];
}

double gaugeFraction(double v, const Scale& s) {
  const int n = 5;
  if (v <= 0) return 0;
  if (v >= s.marks[n - 1]) return 1;
  for (int i = 0; i < n - 1; ++i)
    if (v < s.marks[i + 1])
      return (i + (v - s.marks[i]) / static_cast<double>(s.marks[i + 1] - s.marks[i])) / (n - 1);
  return 1;
}

// ---- Diagnose ------------------------------------------------------------------

DiagnoseResult diagnose(const DiagnoseInput& in) {
  DiagnoseResult r;
  for (auto& c : r.node) c = Check::Unknown;
  auto set = [&r](Node n, Check c) { r.node[static_cast<int>(n)] = c; };

  if (!in.screenWifiOk) {
    set(Node::Screen, Check::Bad);
    r.verdict = Verdict::ScreenOffline;
    return r;
  }
  set(Node::Screen, Check::Ok);

  if (in.rebooting) {
    set(Node::Router, Check::Bad);
    r.verdict = Verdict::Rebooting;
    return r;
  }
  if (!in.routerReachable) {
    set(Node::Router, Check::Bad);
    r.verdict = Verdict::RouterDown;
    return r;
  }
  set(Node::Router, Check::Ok);

  if (!in.wanUp) {
    set(Node::Line, Check::Bad);
    set(Node::Internet, Check::Bad);
    set(Node::Dns, Check::Bad);
    r.verdict = Verdict::WanDown;
    return r;
  }
  set(Node::Line, Check::Ok);

  const bool netSlow = in.internetMs >= kSlowInternetMs;
  const bool dnsSlow = in.dnsMs >= kSlowDnsMs;
  set(Node::Internet, !in.internetOk ? Check::Bad : netSlow ? Check::Warn : Check::Ok);
  set(Node::Dns, !in.dnsOk ? Check::Bad : dnsSlow ? Check::Warn : Check::Ok);

  if (!in.internetOk) r.verdict = Verdict::WanDown;  // line up, but nothing gets through
  else if (!in.dnsOk) r.verdict = Verdict::DnsDown;
  else if (netSlow || dnsSlow) r.verdict = Verdict::Slow;
  else r.verdict = Verdict::Ok;
  return r;
}

// ---- Screen link and outage conditions -----------------------------------------

ScreenLink screenLink(bool wifiUp, int rssi, int lastRssi) {
  if (!wifiUp) return lastRssi ? ScreenLink::Off : ScreenLink::Joining;
  return rssi < kWeakDbm ? ScreenLink::Weak : ScreenLink::Ok;
}

EventConditions eventConditions(const EventInput& in) {
  EventConditions c;
  if (!in.everReached) return c;
  const bool weak = in.wifiUp && in.rssi < kWeakDbm;
  const bool router = in.wifiUp && in.routerReachable;
  const bool up = in.haveWan && in.wanUp;
  c.screenWifi = !in.wifiUp;
  c.screenWeak = weak && !in.routerReachable;
  c.routerSilent = in.wifiUp && !weak && !in.routerReachable && !in.rebooting;
  c.lineDown = router && in.haveWan && !up && !in.rebooting;
  c.noInternet = router && up && in.checksRun && !in.internetOk;
  c.dnsFail = router && up && in.checksRun && in.internetOk && !in.dnsOk;
  return c;
}

bool ApHop::update(bool silentOnGoodLink, uint32_t nowMs) {
  if (!silentOnGoodLink) {
    silentSince_ = 0;
    return false;
  }
  if (!silentSince_) silentSince_ = nowMs ? nowMs : 1;
  if (nowMs - silentSince_ < kSilentMs) return false;
  if (hopped_ && nowMs - lastHop_ < kHopEveryMs) return false;
  hopped_ = true;
  lastHop_ = nowMs;
  silentSince_ = 0;
  return true;
}

// ---- Health ratings ----------------------------------------------------------

Rating rateTemp(float c) {
  if (c >= 80) return {Level::Bad, "hot"};
  if (c >= 65) return {Level::Fair, "warm"};
  return {Level::Good, "normal"};
}

Rating rateMemory(unsigned freeKb, unsigned lowestKb) {
  if (freeKb < 20) return {Level::Bad, "very low"};
  if (freeKb < 40 || lowestKb < 10) return {Level::Fair, "low"};
  return {Level::Good, "good"};
}

Rating rateSignal(int dbm) {
  if (dbm < kWeakDbm) return {Level::Bad, "weak"};
  if (dbm < -67) return {Level::Fair, "fair"};
  return {Level::Good, "strong"};
}

}  // namespace model
