#include "dsllog.h"

#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <time.h>

namespace dsllog {
namespace {

struct Stored {  // NVS layout, 16 bytes
  uint32_t at, lostS, dn, up;
};

model::DslLog g_log;
SemaphoreHandle_t g_mu = nullptr;
uint32_t g_version = 1;

struct Lock {
  Lock() { xSemaphoreTake(g_mu, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mu); }
};

void save() {  // caller holds the lock
  std::vector<Stored> s;
  for (const auto& d : g_log.oldestFirst()) s.push_back({d.at, d.lostS, d.downKbps, d.upKbps});
  Preferences p;
  if (!p.begin("dsllog", false)) return;
  if (s.empty()) p.remove("drops");
  else p.putBytes("drops", s.data(), s.size() * sizeof(Stored));
  p.end();
}

std::string durText(uint32_t s) {
  char b[16];
  if (s < 120) snprintf(b, sizeof b, "%lu s", static_cast<unsigned long>(s));
  else snprintf(b, sizeof b, "%lu min", static_cast<unsigned long>((s + 30) / 60));
  return b;
}

}  // namespace

void begin() {
  if (!g_mu) g_mu = xSemaphoreCreateMutex();
  Preferences p;
  std::vector<model::DslDrop> loaded;
  if (p.begin("dsllog", true)) {
    const size_t n = p.getBytesLength("drops") / sizeof(Stored);
    if (n) {
      std::vector<Stored> s(n);
      p.getBytes("drops", s.data(), n * sizeof(Stored));
      for (const auto& x : s) loaded.push_back({x.at, x.lostS, x.dn, x.up});
    }
    p.end();
  }
  Lock l;
  g_log.load(loaded);
}

void ingest(const std::string& log) {
  if (log.empty() || !g_mu) return;
  const std::vector<model::DslDrop> parsed = model::parseDslDrops(log);
  if (parsed.empty()) return;
  int added;
  {
    Lock l;
    added = g_log.merge(parsed);
    if (added) {
      save();
      ++g_version;
    }
  }
  if (added) Serial.printf("dsl: %d new drop(s) from the router log, newest %s\n", added,
                           model::localText(parsed.back().at).c_str());
}

void clear() {
  if (!g_mu) begin();
  Lock l;
  g_log.clear();
  save();
  ++g_version;
}

uint32_t version() { return g_version; }

std::vector<model::DslDrop> drops() {
  if (!g_mu) return {};
  Lock l;
  return g_log.oldestFirst();
}

uint32_t nowLocal() {
  const time_t t = time(nullptr);
  if (t < 1700000000) return 0;
  struct tm lt;
  localtime_r(&t, &lt);
  return model::localSeconds(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
}

std::array<int, 24> byHour(int days) {
  const uint32_t now = nowLocal();
  const uint32_t from = now > static_cast<uint32_t>(days) * 86400u ? now - days * 86400u : 0;
  return model::dropsByHour(drops(), now ? from : 0);
}

std::string csv() {
  std::string out = "sync lost (router time),seconds without DSL,down kbit/s after,up kbit/s after\n";
  const auto d = drops();
  for (auto it = d.rbegin(); it != d.rend(); ++it) {
    char b[96];
    snprintf(b, sizeof b, "%s,%lu,%lu,%lu\n", model::localText(it->at).c_str(), static_cast<unsigned long>(it->lostS),
             static_cast<unsigned long>(it->downKbps), static_cast<unsigned long>(it->upKbps));
    out += b;
  }
  return out;
}

std::string summary(int days) {
  const auto d = drops();
  const uint32_t now = nowLocal();
  if (d.empty()) return "No DSL drops in the router log yet.";
  const uint32_t from = now > static_cast<uint32_t>(days) * 86400u ? now - days * 86400u : 0;
  int n = 0;
  for (const auto& x : d) n += x.at >= from;
  const auto h = model::dropsByHour(d, from);
  const int top = model::busiestHour(h);
  const model::DslDrop& last = d.back();
  int y, mo, dd, hh, mi, ss;
  model::localParts(last.at, y, mo, dd, hh, mi, ss);
  char b[160];
  if (top >= 0 && h[top] >= 2)
    snprintf(b, sizeof b, "%d drops in %d days, %d of them %02d:00-%02d:59. Last %02d.%02d. %02d:%02d (%s)", n, days, h[top],
             top, top, dd, mo, hh, mi, durText(last.lostS).c_str());
  else
    snprintf(b, sizeof b, "%d drop%s in %d days. Last %02d.%02d. %02d:%02d (%s)", n, n == 1 ? "" : "s", days, dd, mo, hh, mi,
             durText(last.lostS).c_str());
  return b;
}

}  // namespace dsllog
