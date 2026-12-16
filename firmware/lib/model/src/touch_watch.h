// Touch health: tells an I2C error apart from "nobody is touching", counts
// both, and decides when the firmware should try to bring the touch chip back.
// Pure logic (no Arduino), host-tested; app/touchguard.cpp does the hardware.
//
// Owner report 2026-12-16: now and then touch stops until a power cycle while
// the picture keeps moving. Three ways that can look like that:
//  - the I2C bus or the chip stops answering (every read fails),
//  - the chip keeps reporting one press that never ends (stuck press),
//  - the chip answers but has lost its configuration (ID registers change).
// Steps: bus reset first (cheap, no visible effect), then a chip reset (the
// reset line is shared with the display, so the panel is restarted too). Chip
// resets back off (30 s, 60 s, ... up to 16 min) so a broken chip cannot make
// the screen flicker all the time.
#pragma once

#include <cstdint>

namespace model {

class TouchWatch {
 public:
  enum class Action : uint8_t { None, BusReset, ChipReset };

  static constexpr int kErrForBusReset = 10;   // consecutive failed reads (about 0.3 s)
  static constexpr int kErrForChipReset = 40;  // still failing well after the bus reset
  static constexpr uint32_t kStuckPressMs = 20000;
  static constexpr uint32_t kChipGapMs = 30000;  // doubles per chip reset in a row, up to 32x

  struct Counters {
    uint32_t reads = 0, errors = 0, presses = 0;
    uint32_t consecutive = 0, maxConsecutive = 0;
    uint32_t longestPressMs = 0, lastErrorMs = 0;  // lastErrorMs 0 = never
    uint32_t busResets = 0, chipResets = 0, recovered = 0, stuckPresses = 0, idChanges = 0;
  };

  // Every touch read: ok = the I2C transfer worked, pressed = a finger seen.
  Action onRead(bool ok, bool pressed, uint32_t nowMs);
  // Periodic check of the chip's ID registers against the values at start-up.
  Action onIdCheck(bool ok, bool same, uint32_t nowMs);
  // The hardware side reports what happened after an action.
  void resetDone(Action a, uint32_t nowMs);

  // True once after reads work again following a reset: log it then.
  bool takeRecovered();
  const Counters& counters() const { return c_; }
  bool pressing() const { return pressStart_ != 0; }

 private:
  Action chipResetIfAllowed(uint32_t nowMs);

  Counters c_;
  uint32_t pressStart_ = 0;   // 0 = no press
  uint32_t lastChipMs_ = 0;   // 0 = never
  uint32_t chipInRow_ = 0;    // chip resets without a good read in between
  bool waitingGood_ = false;  // a reset was done, waiting for a good read
  bool recoveredFlag_ = false;
};

}  // namespace model
