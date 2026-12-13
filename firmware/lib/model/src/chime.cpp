#include "chime.h"

namespace model {

bool inQuietHours(int m, int startMin, int endMin) {
  if (m < 0) return true;
  if (startMin == endMin) return false;
  if (startMin < endMin) return m >= startMin && m < endMin;
  return m >= startMin || m < endMin;
}

ChimeOut ChimeRules::step(uint32_t now, NetSense net, bool quiet, const ChimeConfig& cfg) {
  if (net == NetSense::Unknown) return ChimeOut::None;
  const bool silent = quiet || !cfg.enabled;
  if (net == NetSense::Down) {
    if (!down_) {
      down_ = true;
      downSince_ = now;
    }
    if (silent || now - downSince_ < kChimeAfterMs) return ChimeOut::None;
    if (!alerted_) {
      alerted_ = true;
      lastMs_ = now;
      return ChimeOut::Alert;
    }
    if (cfg.reminder && now - lastMs_ >= kChimeReminderMs) {
      lastMs_ = now;
      return ChimeOut::Reminder;
    }
    return ChimeOut::None;
  }
  // Up
  const bool wasAlerted = alerted_;
  down_ = false;
  alerted_ = false;
  return wasAlerted && !silent ? ChimeOut::Recovered : ChimeOut::None;
}

}  // namespace model
