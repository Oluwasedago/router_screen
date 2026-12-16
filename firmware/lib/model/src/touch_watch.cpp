#include "touch_watch.h"

namespace model {

TouchWatch::Action TouchWatch::chipResetIfAllowed(uint32_t nowMs) {
  const uint32_t shift = chipInRow_ < 5 ? chipInRow_ : 5;
  const uint32_t gap = kChipGapMs << shift;
  if (lastChipMs_ != 0 && nowMs - lastChipMs_ < gap) return Action::None;
  return Action::ChipReset;
}

TouchWatch::Action TouchWatch::onRead(bool ok, bool pressed, uint32_t nowMs) {
  ++c_.reads;
  if (!ok) {
    ++c_.errors;
    ++c_.consecutive;
    if (c_.consecutive > c_.maxConsecutive) c_.maxConsecutive = c_.consecutive;
    c_.lastErrorMs = nowMs ? nowMs : 1;
    pressStart_ = 0;  // a failed read is not a press
    if (c_.consecutive == static_cast<uint32_t>(kErrForBusReset)) return Action::BusReset;
    if (c_.consecutive >= static_cast<uint32_t>(kErrForChipReset)) return chipResetIfAllowed(nowMs);
    return Action::None;
  }
  c_.consecutive = 0;
  if (waitingGood_ && !pressed) {  // a clean idle read after a reset: it is back
    waitingGood_ = false;
    chipInRow_ = 0;
    ++c_.recovered;
    recoveredFlag_ = true;
  }
  if (pressed) {
    if (!pressStart_) pressStart_ = nowMs ? nowMs : 1;
    const uint32_t held = nowMs - pressStart_;
    if (held > c_.longestPressMs) c_.longestPressMs = held;
    if (held >= kStuckPressMs) {
      const Action a = chipResetIfAllowed(nowMs);
      if (a != Action::None) {
        ++c_.stuckPresses;
        pressStart_ = 0;
      }
      return a;
    }
  } else if (pressStart_) {
    ++c_.presses;
    pressStart_ = 0;
  }
  return Action::None;
}

TouchWatch::Action TouchWatch::onIdCheck(bool ok, bool same, uint32_t nowMs) {
  if (ok && same) return Action::None;
  if (ok) ++c_.idChanges;  // a failed read is already counted by onRead's errors
  return chipResetIfAllowed(nowMs);
}

void TouchWatch::resetDone(Action a, uint32_t nowMs) {
  if (a == Action::None) return;
  if (a == Action::BusReset) {
    ++c_.busResets;
  } else {
    ++c_.chipResets;
    ++chipInRow_;
    lastChipMs_ = nowMs ? nowMs : 1;
    c_.consecutive = 0;  // count afresh towards the next step
  }
  waitingGood_ = true;
}

bool TouchWatch::takeRecovered() {
  const bool r = recoveredFlag_;
  recoveredFlag_ = false;
  return r;
}

}  // namespace model
