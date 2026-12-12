#include "eventlog.h"

#include <Arduino.h>
#include <Preferences.h>
#include <time.h>

namespace evlog {
namespace {

struct Stored {  // packed form in NVS
  uint32_t start;
  uint32_t dur;
  uint8_t type;
  uint8_t open;
  uint8_t pad[2];
};

std::vector<Entry> g_log;  // oldest first
uint32_t g_version = 1;

struct Tracker {
  bool bad = false;          // debounced state
  uint32_t edgeMs = 0;       // when the raw condition last changed
  bool raw = false;
  uint32_t badSinceMs = 0;   // first raw-bad sample of the current outage
  int index = -1;            // open entry in g_log
};
Tracker g_tr[9];  // indexed by Type (1..8)

uint32_t epochNow() {
  const time_t t = time(nullptr);
  return t > 1700000000 ? static_cast<uint32_t>(t) : 0;
}

void save() {
  ++g_version;
  std::vector<Stored> s;
  s.reserve(g_log.size());
  for (const auto& e : g_log)
    s.push_back({e.start, e.dur, static_cast<uint8_t>(e.type), static_cast<uint8_t>(e.open), {0, 0}});
  Preferences p;
  if (!p.begin("evlog", false)) return;
  if (s.empty()) p.remove("log");
  else p.putBytes("log", s.data(), s.size() * sizeof(Stored));
  p.end();
}

int add(Type t, uint32_t start, bool open) {
  if (static_cast<int>(g_log.size()) >= kMax) {
    g_log.erase(g_log.begin());
    for (auto& tr : g_tr)
      if (tr.index >= 0) --tr.index;  // shifted; -1 if it was the dropped one
  }
  Entry e;
  e.start = start;
  e.type = t;
  e.open = open;
  g_log.push_back(e);
  return static_cast<int>(g_log.size()) - 1;
}

}  // namespace

void begin() {
  Preferences p;
  if (!p.begin("evlog", true)) return;
  const size_t n = p.getBytesLength("log") / sizeof(Stored);
  if (n) {
    std::vector<Stored> s(n);
    p.getBytes("log", s.data(), n * sizeof(Stored));
    for (const auto& x : s) {
      Entry e;
      e.start = x.start;
      e.dur = x.dur;
      e.type = static_cast<Type>(x.type);
      e.open = false;  // whatever was open ended (or is unknown) when the screen restarted
      g_log.push_back(e);
    }
  }
  p.end();
}

void track(Type t, bool bad, uint32_t nowMs, uint32_t minS) {
  Tracker& tr = g_tr[static_cast<unsigned>(t) % 9];
  if (bad != tr.raw) {
    tr.raw = bad;
    tr.edgeMs = nowMs;
    if (bad && !tr.bad) tr.badSinceMs = nowMs;
  }
  if (tr.raw == tr.bad || nowMs - tr.edgeMs < minS * 1000u) return;
  tr.bad = tr.raw;
  const uint32_t ep = epochNow();
  if (tr.bad) {  // opened: started when the condition first appeared
    const uint32_t ago = (nowMs - tr.badSinceMs) / 1000;
    tr.index = add(t, ep ? ep - ago : 0, true);
  } else if (tr.index >= 0) {  // closed: lasted until the condition first cleared
    Entry& e = g_log[tr.index];
    e.dur = (tr.edgeMs - tr.badSinceMs) / 1000;
    if (!e.start && ep) e.start = ep - (nowMs - tr.badSinceMs) / 1000;  // time arrived meanwhile
    e.open = false;
    tr.index = -1;
  }
  save();
}

void instant(Type t) {
  add(t, epochNow(), false);
  save();
}

void clear() {
  g_log.clear();
  for (auto& tr : g_tr) tr.index = -1;
  save();
}

uint32_t version() { return g_version; }

std::vector<Entry> entries() { return std::vector<Entry>(g_log.rbegin(), g_log.rend()); }

const char* name(Type t) {
  switch (t) {
    case Type::LineDown: return "Internet line down";
    case Type::NoInternet: return "Internet not answering";
    case Type::DnsFail: return "DNS failing";
    case Type::RouterSilent: return "Router not answering";
    case Type::ScreenWifi: return "Screen lost Wi-Fi";
    case Type::RouterRestart: return "Router restarted";
    case Type::RebootFromScreen: return "Reboot sent from screen";
    case Type::ScreenWeak: return "Screen Wi-Fi too weak";
  }
  return "?";
}

}  // namespace evlog
