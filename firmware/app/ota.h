// Firmware update over Wi-Fi (ArduinoOTA, password from secrets.h; empty
// password = updates over Wi-Fi are off). Shows a full-screen progress page.
//
// Rollback: the bootloader keeps the previous firmware until the new one calls
// markGood(). A firmware that crashes or hangs before that is undone on the
// next restart.
#pragma once
#include <cstdint>

namespace ota {

void loop(uint32_t nowMs);  // starts the listener once Wi-Fi is up, then serves it
void markGood();            // the app runs fine: keep this firmware
bool good();                // markGood() has run
const char* note();         // one line for the serial log

}  // namespace ota
