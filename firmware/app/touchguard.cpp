#include "touchguard.h"

#include <Wire.h>

#include <cstdio>

#include "board.h"
#include "eventlog.h"

namespace touchguard {
namespace {

constexpr uint32_t kIdEveryMs = 60000;
constexpr uint32_t kLogGapMs = 10 * 60 * 1000;  // at most one log entry per 10 min (flash)

model::TouchWatch g_w;
bool (*g_displayRestart)() = nullptr;
uint8_t g_ids[3] = {};
bool g_haveIds = false;
uint32_t g_lastId = 0, g_lastLog = 0;
bool g_logPending = false;
uint8_t g_lastKind = 0;  // 1 bus, 2 chip
uint32_t g_lastActionMs = 0;
bool g_lastBusFree = true;

void act(model::TouchWatch::Action a, uint32_t nowMs) {
  using A = model::TouchWatch::Action;
  if (a == A::None) return;
  if (a == A::BusReset) {
    g_lastBusFree = hw::i2cRecover(I2C_SDA, I2C_SCL, 400000);
    Serial.printf("touch: %u failed reads, I2C bus reset (SDA %s)\n",
                  static_cast<unsigned>(g_w.counters().consecutive), g_lastBusFree ? "free" : "still low");
    g_lastKind = 1;
  } else {
    Serial.printf("touch: chip reset (%s)\n", g_w.counters().consecutive ? "still failing" : "stuck press or ID change");
    hw::i2cRecover(I2C_SDA, I2C_SCL, 400000);
    // The reset line is shared with the display: restart both.
    const bool ok = g_displayRestart ? g_displayRestart() : hw::lcdReset();
    Serial.printf("touch: display restart %s, touch %s\n", ok ? "ok" : "FAILED", hw::touchBegin() ? "answers" : "not answering");
    g_lastKind = 2;
  }
  g_lastActionMs = nowMs;
  g_w.resetDone(a, nowMs);
}

std::string ago(uint32_t then, uint32_t now) {
  if (!then) return "never";
  const uint32_t s = (now - then) / 1000;
  char b[24];
  if (s < 120) snprintf(b, sizeof b, "%lu s ago", static_cast<unsigned long>(s));
  else if (s < 7200) snprintf(b, sizeof b, "%lu min ago", static_cast<unsigned long>(s / 60));
  else snprintf(b, sizeof b, "%lu h ago", static_cast<unsigned long>(s / 3600));
  return b;
}

}  // namespace

void begin(bool (*displayRestart)()) {
  g_displayRestart = displayRestart;
  Wire.setTimeOut(25);
  g_haveIds = hw::touchIds(g_ids);
  Serial.printf("touch: ids %s %02X %02X %02X\n", g_haveIds ? "read" : "NOT read", g_ids[0], g_ids[1], g_ids[2]);
}

bool read(hw::TouchPoint& p, uint32_t nowMs) {
  const bool ok = hw::touchRead(p);
  act(g_w.onRead(ok, ok && p.pressed, nowMs), nowMs);
  if (g_w.takeRecovered()) g_logPending = true;
  return ok && p.pressed;
}

void tick(uint32_t nowMs) {
  if (nowMs - g_lastId >= kIdEveryMs && !g_w.pressing()) {
    g_lastId = nowMs;
    uint8_t ids[3];
    const bool ok = hw::touchIds(ids);
    if (ok && !g_haveIds) {  // not read at start (chip slow): take these
      memcpy(g_ids, ids, 3);
      g_haveIds = true;
    }
    const bool same = ok && !memcmp(ids, g_ids, 3);
    if (ok && !same) Serial.printf("touch: IDs changed to %02X %02X %02X\n", ids[0], ids[1], ids[2]);
    act(g_w.onIdCheck(ok, same, nowMs), nowMs);
  }
  if (g_logPending && (!g_lastLog || nowMs - g_lastLog >= kLogGapMs)) {
    g_logPending = false;
    g_lastLog = nowMs;
    evlog::instant(evlog::Type::TouchRecovered, g_lastKind);
    Serial.println("touch: recovered, logged");
  }
}

const model::TouchWatch::Counters& counters() { return g_w.counters(); }

std::string summary() {
  const auto& c = g_w.counters();
  char b[80];
  if (!c.errors && !c.busResets && !c.chipResets)
    snprintf(b, sizeof b, "ok, %lu taps, no errors", static_cast<unsigned long>(c.presses));
  else
    snprintf(b, sizeof b, "%lu errors, %lu+%lu resets, %lu back", static_cast<unsigned long>(c.errors),
             static_cast<unsigned long>(c.busResets), static_cast<unsigned long>(c.chipResets),
             static_cast<unsigned long>(c.recovered));
  return b;
}

std::string text() {
  const auto& c = g_w.counters();
  const uint32_t now = millis();
  uint8_t raw[5];
  hw::touchLastRaw(raw);
  char b[640];
  snprintf(b, sizeof b,
           "touch reads %lu, errors %lu (%.3f %%), now failing %lu in a row, worst run %lu\n"
           "last error %s, taps %lu, longest press %lu ms, pressing now %s\n"
           "bus resets %lu, chip resets %lu, recovered %lu, stuck presses %lu, ID changes %lu\n"
           "last reset %s (%s), SDA after last bus reset %s\n"
           "chip IDs at start %02X %02X %02X (%s), last status bytes %02X %02X %02X %02X %02X\n",
           static_cast<unsigned long>(c.reads), static_cast<unsigned long>(c.errors),
           c.reads ? 100.0 * c.errors / c.reads : 0.0, static_cast<unsigned long>(c.consecutive),
           static_cast<unsigned long>(c.maxConsecutive), ago(c.lastErrorMs, now).c_str(),
           static_cast<unsigned long>(c.presses), static_cast<unsigned long>(c.longestPressMs),
           g_w.pressing() ? "yes" : "no", static_cast<unsigned long>(c.busResets),
           static_cast<unsigned long>(c.chipResets), static_cast<unsigned long>(c.recovered),
           static_cast<unsigned long>(c.stuckPresses), static_cast<unsigned long>(c.idChanges),
           ago(g_lastActionMs, now).c_str(), g_lastKind == 2 ? "chip" : g_lastKind == 1 ? "bus" : "-",
           g_lastBusFree ? "free" : "LOW", g_ids[0], g_ids[1], g_ids[2], g_haveIds ? "read" : "not read", raw[0],
           raw[1], raw[2], raw[3], raw[4]);
  return b;
}

void print(Print& out) { out.print(text().c_str()); }

}  // namespace touchguard
