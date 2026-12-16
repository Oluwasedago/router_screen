// Demo mode: anonymous example data (see demo.cpp).
#pragma once
#include <cstdint>

#include "ui.h"

namespace demo {

constexpr int kSceneCount = 10;
extern const char* const kScenes[kSceneCount];  // 0 = "off" (live data)

// Scene index for a name ("happy", "slow", "nointernet", "weak", "down",
// "reboot", "off" = 0), or -1 if unknown.
int sceneFor(const char* name);

// Fills the whole UI state for a scene (1..6). dn/up get the target speeds
// (Mbit/s), which swell slowly with nowMs so the bars look alive.
void fill(ui::State& st, int scene, uint32_t nowMs, double& dn, double& up);

}  // namespace demo
