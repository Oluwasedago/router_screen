#include "eventlog.h"

#include <Arduino.h>
#include <Preferences.h>
#include <time.h>

namespace evlog {
namespace {

struct Stored {  // packed form in NVS (same layout as v0.3; pad[0] now holds detail)
  uint32_t start;
  uint32_t dur;
  uint8_t type;
  uint8_t open;
  uint8_t detail;
  uint8_t pad;
};

model::OutageLog g_log;
bool g_timeSeen = false;

uint32_t epochNow() {
  const time_t t = time(nullptr);
  return t > 1700000000 ? static_cast<uint32_t>(t) : 0;
}

void save() {
  std::vector<Stored> s;
  s.reserve(g_log.oldestFirst().size());
  for (const auto& e : g_log.oldestFirst())
    s.push_back({e.start, e.dur, static_cast<uint8_t>(e.type), static_cast<uint8_t>(e.open), e.detail, 0});
  Preferences p;
  if (!p.begin("evlog", false)) return;
  if (s.empty()) p.remove("log");
  else p.putBytes("log", s.data(), s.size() * sizeof(Stored));
  p.end();
  g_log.markSaved(millis());
}

}  // namespace

void begin() {
  Preferences p;
  if (!p.begin("evlog", true)) return;
  const size_t n = p.getBytesLength("log") / sizeof(Stored);
  std::vector<Entry> loaded;
  if (n) {
    std::vector<Stored> s(n);
    p.getBytes("log", s.data(), n * sizeof(Stored));
    for (const auto& x : s) {
      if (x.type == 0 || x.type >= static_cast<uint8_t>(Type::Count)) continue;
      Entry e;
      e.start = x.start;
      e.dur = x.dur;
      e.type = static_cast<Type>(x.type);
      e.detail = x.detail;
      loaded.push_back(e);
    }
  }
  p.end();
  g_log.load(loaded);
}

void track(Type t, bool bad, uint32_t nowMs, uint32_t minS) { g_log.track(t, bad, nowMs, epochNow(), minS); }

void instant(Type t, uint8_t detail) { g_log.instant(t, millis(), epochNow(), detail); }

void tick(uint32_t nowMs) {
  if (!g_timeSeen) {
    const uint32_t ep = epochNow();
    if (ep) {
      g_timeSeen = true;
      g_log.timeKnown(nowMs, ep);
    }
  }
  if (g_log.saveDue(nowMs)) save();
}

void flush() {
  if (g_log.dirty()) save();
}

void clear() {
  g_log.clear();
  save();
}

uint32_t version() { return g_log.version(); }

std::vector<Entry> entries() { return g_log.newestFirst(); }

const char* name(const Entry& e) { return model::eventName(e.type, e.detail); }

}  // namespace evlog
