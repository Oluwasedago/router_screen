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
  if (o.lossPct >= kBadLossPct) return Mood::Worried;
  if (o.dnsMs >= kMehDnsMs) return Mood::Meh;
  if (o.lossPct >= kMehLossPct || o.jitterMs >= kMehJitterMs) return Mood::Meh;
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

  const bool netSlow = in.internetMs >= kSlowInternetMs || in.jitterMs >= kMehJitterMs;
  const bool dnsSlow = in.dnsMs >= kSlowDnsMs;
  const bool lossy = in.lossPct >= kMehLossPct;
  set(Node::Internet, !in.internetOk || in.lossPct >= kBadLossPct ? Check::Bad
                      : netSlow || lossy                          ? Check::Warn
                                                                  : Check::Ok);
  set(Node::Dns, !in.dnsOk ? Check::Bad : dnsSlow ? Check::Warn : Check::Ok);

  if (!in.internetOk) r.verdict = Verdict::WanDown;  // line up, but nothing gets through
  else if (!in.dnsOk) r.verdict = Verdict::DnsDown;
  else if (lossy) r.verdict = Verdict::Lossy;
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

bool ApHop::update(Sample s, uint32_t nowMs) {
  if (s == Sample::Skip) {  // not this access point's fault: forget the window
    n_ = 0;
    return false;
  }
  at_[head_] = nowMs;
  fail_[head_] = s == Sample::Fail;
  head_ = (head_ + 1) % kRing;
  if (n_ < kRing) ++n_;
  int total = 0, failed = 0;
  uint32_t oldest = nowMs;
  for (int i = 0; i < n_; ++i) {
    const int k = (head_ - 1 - i + kRing) % kRing;
    if (nowMs - at_[k] > kWindowMs) break;
    ++total;
    failed += fail_[k];
    oldest = at_[k];
  }
  // Need the window mostly filled, so a short burst right after joining is not enough.
  if (total < kMinSamples || nowMs - oldest < kWindowMs / 2) return false;
  if (failed * 100 < kBadPct * total) return false;
  if (hopped_ && nowMs - lastHop_ < kHopEveryMs) return false;
  hopped_ = true;
  lastHop_ = nowMs;
  n_ = 0;
  return true;
}

uint32_t ApHop::avoidMs(uint64_t apId, uint32_t nowMs) {
  if (apId == badId_ && strikes_ > 0 &&
      static_cast<int32_t>(nowMs - banEnd_) < static_cast<int32_t>(kStrikeMemoryMs))  // also while still banned
    ++strikes_;
  else
    strikes_ = 1;
  badId_ = apId;
  uint32_t ms = kAvoidMs;
  for (int i = 1; i < strikes_ && ms < kMaxAvoidMs; ++i) ms *= 2;
  if (ms > kMaxAvoidMs) ms = kMaxAvoidMs;
  banEnd_ = nowMs + ms;
  return ms;
}

UpdateStep updateStep(const UpdateGate& g) {
  if (!g.approved) return UpdateStep::Wait;
  if (g.infoKnown && (!g.available || g.version != g.approvedVersion)) return UpdateStep::Drop;
  if (!g.infoKnown || !g.timeKnown || !g.routerOk || g.sentRecently) return UpdateStep::Wait;
  if (g.hour == kUpdateHour && g.minute < 30) return UpdateStep::Install;
  return UpdateStep::Wait;
}

bool UpdateChime::step(bool waiting, bool maySound, uint32_t nowMs) {
  if (!waiting) {
    had_ = false;
    return false;
  }
  if (!maySound) return false;
  if (had_ && nowMs - last_ < kEveryMs) return false;
  had_ = true;
  last_ = nowMs;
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

// ---- Ping window ---------------------------------------------------------------

void PingWindow::add(int ms) {
  s_[head_] = static_cast<int16_t>(ms < 0 ? -1 : ms > 30000 ? 30000 : ms);
  head_ = (head_ + 1) % kMax;
  if (n_ < kMax) ++n_;
}

double PingWindow::lossPct() const {
  if (!n_) return 0;
  int lost = 0;
  for (int i = 0; i < n_; ++i) lost += at(i) < 0;
  return 100.0 * lost / n_;
}

int PingWindow::jitterMs() const {
  long sum = 0;
  int pairs = 0;
  for (int i = 1; i < n_; ++i) {
    const int a = at(i - 1), b = at(i);
    if (a < 0 || b < 0) continue;
    sum += a > b ? a - b : b - a;
    ++pairs;
  }
  return pairs ? static_cast<int>((sum + pairs / 2) / pairs) : -1;
}

// ---- DNS model ----------------------------------------------------------------

DnsState dnsState(const DnsInput& in) {
  if (!in.ran) return DnsState::Unknown;
  if (!in.ipOk) return DnsState::NoInternet;
  if (!in.routerOk) return in.externalOk ? DnsState::RouterBroken : DnsState::UpstreamBroken;
  if (!in.externalOk) return DnsState::ExternalBlocked;
  if (in.routerMs >= kSlowDnsMs) return DnsState::RouterSlow;
  return DnsState::Healthy;
}

const char* dnsStateName(DnsState s) {
  switch (s) {
    case DnsState::Unknown: return "unknown";
    case DnsState::Healthy: return "healthy";
    case DnsState::RouterSlow: return "router-slow";
    case DnsState::RouterBroken: return "router-broken";
    case DnsState::UpstreamBroken: return "upstream-broken";
    case DnsState::ExternalBlocked: return "external-blocked";
    case DnsState::NoInternet: return "no-internet";
  }
  return "?";
}

bool wanReconnected(bool prevConnected, uint32_t prevUptimeS, bool connected, uint32_t uptimeS,
                    bool routerRestarted) {
  return prevConnected && connected && !routerRestarted && uptimeS + 5 < prevUptimeS;
}

}  // namespace model
