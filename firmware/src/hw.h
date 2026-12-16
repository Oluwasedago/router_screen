// Small hardware drivers for bring-up: I/O expander, backlight, touch, I2C scan.
#pragma once
#include <Arduino.h>
#include <Wire.h>

namespace hw {

// ---- TCA9554 I/O expander ----
bool expanderBegin();
bool expanderWrite(uint8_t pin, bool level);
// Pulses the LCD reset line on the expander.
bool lcdReset();

// ---- Backlight ----
void backlightBegin();
// percent 0..100 on a perceptual (gamma 2.2) curve, so steps look even.
void backlightSet(uint8_t percent);
uint8_t backlightGet();
uint32_t backlightDutyFor(uint8_t percent);

// ---- FT6336 touch (polled) ----
struct TouchPoint {
  bool pressed = false;
  uint16_t rawX = 0, rawY = 0;  // as the chip reports them (native portrait frame, expected)
  int16_t x = 0, y = 0;         // mapped to screen coordinates
};
bool touchBegin();
// Mapping from raw to screen: bit0 swap x/y, bit1 mirror x, bit2 mirror y
// (applied in that order). Width/height are the screen's after rotation.
void touchSetMapping(uint8_t mapping, int16_t screenW, int16_t screenH);
uint8_t touchMapping();
// Default mapping for an Arduino_GFX rotation (0..3). Expected, verify on arrival.
uint8_t touchMappingForRotation(uint8_t rotation);
// false = the I2C transfer failed (not "no touch": that is true with p.pressed false).
bool touchRead(TouchPoint& p);
// The 5 status bytes (0x02..0x06) of the last successful read, for diagnostics.
void touchLastRaw(uint8_t out[5]);
// Chip ID 0xA3, firmware 0xA6, vendor 0xA8; false if any read failed.
bool touchIds(uint8_t ids[3]);
// Frees a stuck I2C bus: Wire.end(), up to 9 clock pulses until SDA is
// released, a STOP, then Wire.begin() again with a short timeout. Returns
// whether SDA was high (bus free) at the end.
bool i2cRecover(int sda, int scl, uint32_t hz);

// ---- I2C scan ----
const char* i2cName(uint8_t addr);
// Prints every address that answers; returns how many.
int i2cScan(Print& out, uint8_t* found = nullptr, int maxFound = 0);

}  // namespace hw
