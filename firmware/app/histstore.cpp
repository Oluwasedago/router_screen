#include "histstore.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>

#include <new>
#include <string>

namespace histstore {
namespace {

model::History* g_h = nullptr;
model::HistPoint* g_slots[3] = {};
bool g_fs = false;  // the partition mounts (checked at start)
std::string g_note = "not started";

// LittleFS keeps ~16 KB of caches in internal RAM while mounted, which Wi-Fi
// needs (2026-12-13: free internal RAM fell from 76 to 59 KB). History only
// touches flash once an hour, so mount for each load or save and unmount after.
bool mount() { return LittleFS.begin(true, "/littlefs", 5, "spiffs"); }
void unmount() { LittleFS.end(); }
constexpr const char* kFile = "/hist.bin";
constexpr const char* kTmp = "/hist.tmp";

void* psram(size_t n) {
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(n);
}

void save() {
  if (!g_fs || !g_h || !mount()) return;
  uint8_t* buf = static_cast<uint8_t*>(psram(model::History::kMaxBytes));
  if (!buf) {
    unmount();
    return;
  }
  const size_t n = g_h->serialize(buf, model::History::kMaxBytes);
  // Write a new file, then rename it over the old one: a power cut mid-write
  // leaves the previous hour's file intact.
  File f = LittleFS.open(kTmp, "w");
  bool ok = f && f.write(buf, n) == n;
  if (f) f.close();
  if (ok) {
    LittleFS.remove(kFile);
    ok = LittleFS.rename(kTmp, kFile);
  }
  free(buf);
  unmount();
  Serial.printf("history: saved %u bytes%s\n", static_cast<unsigned>(n), ok ? "" : " - FAILED");
}

}  // namespace

void begin() {
  const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  struct Cost {  // internal RAM this start-up kept, added to the note
    size_t before;
    ~Cost() {
      const long used = static_cast<long>(before) - static_cast<long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
      g_note += ", internal RAM " + std::to_string(used / 1024) + " KB";
    }
  } cost{before};
  void* mem = psram(sizeof(model::History));
  g_h = mem ? new (mem) model::History() : nullptr;
  const int ns[3] = {model::History::kFineN, model::History::kMidN, model::History::kHourN};
  for (int i = 0; i < 3; ++i) {
    void* s = psram(sizeof(model::HistPoint) * ns[i]);
    g_slots[i] = s ? new (s) model::HistPoint[ns[i]]() : nullptr;
  }
  // The partition table's 3.4 MB "spiffs" data partition, formatted as
  // LittleFS on first use.
  g_fs = mount();
  if (!g_fs || !g_h) {
    g_note = g_fs ? "no memory" : "storage not mounted";
    if (g_fs) unmount();
    return;
  }
  File f = LittleFS.open(kFile, "r");
  if (!f) {
    g_note = "no file yet";
    unmount();
    return;
  }
  const size_t len = f.size();
  uint8_t* buf = static_cast<uint8_t*>(psram(len ? len : 1));
  const bool ok = buf && f.read(buf, len) == len && g_h->deserialize(buf, len);
  f.close();
  free(buf);
  unmount();
  g_note = "loaded " + std::to_string(len) + " bytes" + (ok ? "" : " - unreadable, starting fresh");
}

const char* note() { return g_note.c_str(); }

void addRound(const model::HistSample& s, uint32_t epochNow) {
  if (!g_h) return;
  if (g_h->add(s, epochNow) && epochNow) save();
}

void flush() { save(); }

void erase() {
  if (g_fs && mount()) {
    LittleFS.remove(kFile);
    unmount();
  }
}

void fill(ui::State& st, uint32_t epochNow) {
  if (!g_h) return;
  const model::History::Range rs[3] = {model::History::Range::Min30, model::History::Range::Day,
                                       model::History::Range::Week};
  const int ns[3] = {model::History::kFineN, model::History::kMidN, model::History::kHourN};
  for (int i = 0; i < 3; ++i) {
    if (!g_slots[i]) continue;
    g_h->series(rs[i], epochNow, g_slots[i], ns[i]);
    st.hist[i] = g_slots[i];
    st.histN[i] = ns[i];
    char b[80];
    model::History::describe(model::History::summarize(g_slots[i], ns[i]), b, sizeof b);
    st.histSummary[i] = b;
  }
}

std::string csv(int range, uint32_t epochNow) {
  if (!g_h || range < 1 || range > 2 || !g_slots[range]) return "no history\n";
  const int n = range == 1 ? model::History::kMidN : model::History::kHourN;
  g_h->series(range == 1 ? model::History::Range::Day : model::History::Range::Week, epochNow, g_slots[range], n);
  static const char* const kState[] = {"ok", "slow", "no-internet", "no-router"};
  std::string out = "time,state,ping_ms,loss_pct,out_s,down_mbps,up_mbps\n";
  out.reserve(n * 48);
  for (int i = 0; i < n; ++i) {
    const model::HistPoint& p = g_slots[range][i];
    if (p.empty()) continue;
    char t[24] = "?";
    if (p.t) {
      const time_t tt = p.t;
      struct tm lt;
      localtime_r(&tt, &lt);
      strftime(t, sizeof t, "%Y-%m-%d %H:%M", &lt);
    }
    char b[112];
    snprintf(b, sizeof b, "%s,%s,%d,%s,%u,%.1f,%.1f\n", t, p.state < 4 ? kState[p.state] : "?", p.pingMs,
             p.loss == 255 ? "" : std::to_string(p.loss).c_str(), static_cast<unsigned>(p.outS), p.down10 / 10.0,
             p.up10 / 10.0);
    out += b;
  }
  return out;
}

}  // namespace histstore
