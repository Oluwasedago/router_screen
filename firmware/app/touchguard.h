// Touch reads with health counters and self-recovery (NEXT-SESSION.md section 1).
// Decisions in model::TouchWatch (host-tested); this file does the hardware:
// an I2C bus reset, or a reset of the touch chip. The chip shares its reset
// line with the display (expander pin 1, V2 schematic; PCB revision not yet
// read), so a chip reset also restarts the panel through displayRestart().
// Neither step touches the backlight, so a recovery never wakes the screen.
#pragma once
#include <Arduino.h>

#include <string>

#include "hw.h"
#include "touch_watch.h"

namespace touchguard {

void begin(bool (*displayRestart)());
// One touch read for LVGL; true = a finger is down.
bool read(hw::TouchPoint& p, uint32_t nowMs);
// Call every loop: the ID check every 60 s and the log entry after a recovery.
void tick(uint32_t nowMs);
const model::TouchWatch::Counters& counters();
std::string summary();         // one line for the About screen
void print(Print& out);        // serial `touchdiag`
std::string text();            // the same as text, for the diagnostics page

}  // namespace touchguard
