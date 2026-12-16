// Speaker chimes: ES8311 codec over I2C, tones over I2S, NS4150B amplifier
// switched by the I/O expander. The amplifier and I2S run only while a chime
// plays, so there is no hiss and no DMA memory held the rest of the time.
// Call play() and loop() from the Arduino loop task only (they use the I2C bus).
#pragma once
#include <cstdint>

namespace sound {

enum class Chime : uint8_t { Test, Alert, Recovered, Reminder, Update };  // Update: router update waits

bool begin();             // set up the codec; false = codec not answering
void play(Chime c);       // start a chime unless one is playing (level 0 = silent)
void setLevel(int level);  // 0 off, 1 low, 2 medium, 3 high
void loop();              // switches the amplifier off after a chime
bool ok();                // codec answered at start-up
const char* note();       // one line for the serial log
const char* name(Chime c);

}  // namespace sound
