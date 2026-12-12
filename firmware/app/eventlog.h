// Outage log: internet drops, line drops, router restarts and the like, kept
// across restarts in NVS (flash). Events are rare (a few a day), so the flash
// sees a few small writes a day: decades of wear headroom on the 16 MB chip.
#pragma once
#include <cstdint>
#include <vector>

namespace evlog {

enum class Type : uint8_t {
  LineDown = 1,        // router reports the internet connection is not Connected
  NoInternet = 2,      // line up, but pings to the internet get no answer
  DnsFail = 3,         // internet answers, name lookups fail
  RouterSilent = 4,    // the router does not answer this screen
  ScreenWifi = 5,      // this screen lost its Wi-Fi
  RouterRestart = 6,   // router uptime went back to zero (instant event)
  RebootFromScreen = 7, // reboot sent from the screen (instant event)
  ScreenWeak = 8        // this screen's Wi-Fi too weak to reach the router
};

struct Entry {
  uint32_t start = 0;  // epoch seconds, 0 = time was not known
  uint32_t dur = 0;    // seconds; 0 while ongoing or for instant events
  Type type = Type::LineDown;
  bool open = false;   // still ongoing
};

constexpr int kMax = 60;  // oldest dropped first

void begin();  // load from flash
// Interval events: call every sample with the current condition. A condition
// must hold for minS seconds to open an event and be clear as long to close it.
void track(Type t, bool bad, uint32_t nowMs, uint32_t minS);
void instant(Type t);
void clear();
uint32_t version();  // bumps on every change
std::vector<Entry> entries();  // newest first
const char* name(Type t);

}  // namespace evlog
