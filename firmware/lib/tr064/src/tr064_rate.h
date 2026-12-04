// Turns two samples of the router's 32-bit byte counters into a rate.
// These are live traffic rates, not a speed test.
//
// AVM documents the counters as ui4 that reset to 0 on a new connection. A drop in the
// counter is therefore either a 32-bit wrap or a reset. We treat it as a wrap only when
// the old value was in the top quarter of the range and the implied traffic is plausible;
// otherwise the sample is dropped and the meter restarts.
#pragma once
#include <cstdint>

namespace tr064 {

class RateMeter {
 public:
  // maxPlausibleBps: anything faster is treated as a reset, e.g. 2x the line rate.
  explicit RateMeter(double maxPlausibleBps = 20e9) : maxBps_(maxPlausibleBps) {}

  // Feed a counter value and the time it was read. Returns true when bitsPerSecond is valid.
  bool sample(uint32_t counter, uint32_t nowMs, double& bitsPerSecond);
  void reset() { have_ = false; }

 private:
  double maxBps_;
  bool have_ = false;
  uint32_t lastCounter_ = 0;
  uint32_t lastMs_ = 0;
};

}  // namespace tr064
