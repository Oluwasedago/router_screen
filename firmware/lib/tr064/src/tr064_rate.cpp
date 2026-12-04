#include "tr064_rate.h"

namespace tr064 {

bool RateMeter::sample(uint32_t counter, uint32_t nowMs, double& bitsPerSecond) {
  if (!have_) {
    have_ = true;
    lastCounter_ = counter;
    lastMs_ = nowMs;
    return false;
  }
  uint32_t dtMs = nowMs - lastMs_;  // millis() wraps too; unsigned maths handles it
  if (dtMs == 0) return false;

  bool ok = true;
  uint64_t delta;
  if (counter >= lastCounter_) {
    delta = counter - lastCounter_;
  } else if (lastCounter_ >= 0xC0000000u) {
    delta = (uint64_t(1) << 32) - lastCounter_ + counter;  // wrap
  } else {
    ok = false;  // reset (reconnect or reboot)
    delta = 0;
  }
  double bps = ok ? double(delta) * 8.0 * 1000.0 / double(dtMs) : 0.0;
  if (bps > maxBps_) ok = false;

  lastCounter_ = counter;
  lastMs_ = nowMs;
  if (ok) bitsPerSecond = bps;
  return ok;
}

}  // namespace tr064
