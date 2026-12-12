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
bool touchRead(TouchPoint& p);

// ---- I2C scan ----
const char* i2cName(uint8_t addr);
// Prints every address that answers; returns how many.
int i2cScan(Print& out, uint8_t* found = nullptr, int maxFound = 0);

}  // namespace hw
