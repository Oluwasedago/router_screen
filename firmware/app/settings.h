// Screen settings in NVS (namespace "screen"). Saved 3 s after the last
// change, so a brightness drag writes the flash once, not on every step.
#pragma once
#include <cstdint>

#include "ui.h"

namespace settings {

void load(ui::State& s);
void changed();                  // a setting in State changed: save soon
void saveIfDue(const ui::State& s, uint32_t nowMs);
void factoryReset();             // settings and the outage log

}  // namespace settings
