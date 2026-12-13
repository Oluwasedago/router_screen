// The board's PCF85063 real-time clock (I2C 0x51). At start the system clock
// is set from it, so log times and history are right before the internet is
// back; after an NTP sync the chip is set (at most once a day). Register
// writes, not flash: no wear. I2C is shared with the touch controller, so
// every access happens in the main loop.
#pragma once

namespace rtc {

void begin();  // read the chip; set the system clock if its time is valid
void loop();   // call from the main loop: writes the chip after an NTP sync
// "NTP" once synced, "RTC" when only the chip set the clock, "" when neither.
const char* source();
const char* note();  // what happened at start, for the log

}  // namespace rtc
