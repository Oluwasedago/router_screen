// Outage log on the board: the rules live in model::OutageLog (host-tested);
// this adds the clock and NVS storage. Saves are throttled (at most one per
// 2 min, flaps merged), so a flapping line cannot wear out the flash.
#pragma once
#include <cstdint>
#include <vector>

#include "outage_log.h"

namespace evlog {

using Type = model::EventType;
using Entry = model::LogEntry;
constexpr int kMax = model::OutageLog::kMax;

void begin();  // load from flash
// Interval events: call every sample with the current condition. A condition
// must hold for minS seconds to open an event and be clear as long to close it.
void track(Type t, bool bad, uint32_t nowMs, uint32_t minS);
void instant(Type t, uint8_t detail = 0);
// Call often: fills in times once the clock is set, writes to flash when due.
void tick(uint32_t nowMs);
// Write now if anything changed (before a deliberate restart).
void flush();
void clear();  // also written at once
uint32_t version();  // bumps on every change
std::vector<Entry> entries();  // newest first
const char* name(const Entry& e);

}  // namespace evlog
