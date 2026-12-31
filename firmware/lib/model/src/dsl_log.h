// DSL drops taken from the router's own event log (TR-064 DeviceInfo
// GetDeviceLog). The router wipes that log at every restart, so the screen
// keeps its own copy: evidence for the provider that survives router restarts
// and firmware updates (owner request 2026-12-31, Telekom said "no drops").
//
// A drop is "DSL not responding" followed by "DSL is available ... X/Y kbit/s"
// (English FRITZ!OS 8.5x wording, seen on a 5690 Pro; the German wording is
// also accepted). Times are the router's local wall-clock time, kept as
// seconds since 2000-01-01 00:00 local (no time zone involved).
// Portable C++17, host-tested.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace model {

struct DslDrop {
  uint32_t at = 0;        // local seconds since 2000-01-01: sync lost
  uint32_t lostS = 0;     // seconds until DSL was available again
  uint32_t downKbps = 0;  // sync rate afterwards, 0 unknown
  uint32_t upKbps = 0;
};

// Local wall-clock time <-> seconds since 2000-01-01 (years 2000-2099).
uint32_t localSeconds(int year, int month, int day, int hour, int minute, int second);
void localParts(uint32_t s, int& year, int& month, int& day, int& hour, int& minute, int& second);
std::string localText(uint32_t s);  // "2026-12-25 03:03:02"

// All complete drops in a router log (any line order; FRITZ!Box lists newest
// first). A drop still in progress (no "available" yet) is left out; the next
// read picks it up. Lines with a time before 2024 (router clock not set) are ignored.
std::vector<DslDrop> parseDslDrops(const std::string& log);

class DslLog {
 public:
  static constexpr int kMax = 120;  // oldest dropped first (16 bytes each in NVS)

  // Adds drops newer than the newest one kept. Returns how many were added.
  int merge(const std::vector<DslDrop>& parsed);
  void load(const std::vector<DslDrop>& oldestFirst);
  void clear() { drops_.clear(); }
  const std::vector<DslDrop>& oldestFirst() const { return drops_; }

 private:
  std::vector<DslDrop> drops_;
};

// Drops per hour of day (0-23) since `fromLocal` (local seconds).
std::array<int, 24> dropsByHour(const std::vector<DslDrop>& drops, uint32_t fromLocal);
// The hour with the most drops, -1 if none.
int busiestHour(const std::array<int, 24>& byHour);

}  // namespace model
