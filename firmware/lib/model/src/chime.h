// When the speaker sounds. Pure logic, host-tested; the app plays the result.
//
// Rules (approved in the 2026-12-13 audit):
// - one alert when the household's internet has been out for 30 s;
// - a softer tone when it comes back, only if the alert sounded;
// - an optional reminder every 15 min while it stays out;
// - never for the screen's own Wi-Fi: then the household state is unknown
//   and the rules hold still (no alert, no "recovered");
// - nothing in quiet hours or with sound off. An outage that is still on
//   when quiet hours end gets its alert then.
#pragma once
#include <cstdint>

namespace model {

enum class NetSense : uint8_t { Up, Down, Unknown };  // Unknown = the screen itself is off Wi-Fi
enum class ChimeOut : uint8_t { None, Alert, Recovered, Reminder };

struct ChimeConfig {
  bool enabled = true;
  bool reminder = false;
};

constexpr uint32_t kChimeAfterMs = 30000;
constexpr uint32_t kChimeReminderMs = 15 * 60000;

// Quiet-hours window in minutes of the day; start > end wraps midnight.
// minuteOfDay < 0 (clock not set) counts as quiet: better silent than a 3 am chime.
bool inQuietHours(int minuteOfDay, int startMin, int endMin);

class ChimeRules {
 public:
  ChimeOut step(uint32_t nowMs, NetSense net, bool quiet, const ChimeConfig& cfg);

 private:
  bool down_ = false;
  uint32_t downSince_ = 0;
  bool alerted_ = false;
  uint32_t lastMs_ = 0;
};

}  // namespace model
