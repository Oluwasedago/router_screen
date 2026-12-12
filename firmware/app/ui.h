// Screen UI built with LVGL. Layout and colours follow docs/ui-spec.md and
// simulator/index.html. Only Home is built so far; other rail pages show a
// placeholder.
#pragma once
#include <cstdint>

#include "model.h"

namespace ui {

struct HomeData {
  double downMbps = 0, upMbps = 0;
  double downBase = 100, upBase = 40;  // scale base (auto: max(line rate, peak))
  bool scaleAuto = true;
  model::Mood mood = model::Mood::Happy;
  const char* moodSub = "";
  int devices = -1;    // -1 unknown
  int latencyMs = -1;  // -1 unknown
  int radiosOn = -1, radiosTotal = -1;
  const char* ssid = "";
  const char* guestSsid = nullptr;  // nullptr: guest off
  char clock[6] = "--:--";
};

void begin();
void showHome(const HomeData& d);  // update Home with new values
// Called when the user taps the mood strip (demo hook).
void onMoodTap(void (*cb)());

}  // namespace ui
