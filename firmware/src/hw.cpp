#include "hw.h"

#include <math.h>

#include "board.h"

namespace hw {

// ---- TCA9554 -------------------------------------------------------------
// Registers: 0 input, 1 output, 2 polarity, 3 config (1 = input).

namespace {
uint8_t g_out = 0xFF, g_cfg = 0xFF;

bool regWrite(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool regRead(uint8_t addr, uint8_t reg, uint8_t* buf, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, static_cast<uint8_t>(n)) != n) return false;
  for (size_t i = 0; i < n; ++i) buf[i] = Wire.read();
  return true;
}
}  // namespace

bool expanderBegin() {
  uint8_t v;
  if (!regRead(TCA9554_ADDR, 1, &v, 1)) return false;
  g_out = v;
  if (!regRead(TCA9554_ADDR, 3, &v, 1)) return false;
  g_cfg = v;
  return true;
}

bool expanderWrite(uint8_t pin, bool level) {
  g_out = level ? (g_out | (1u << pin)) : (g_out & ~(1u << pin));
  if (!regWrite(TCA9554_ADDR, 1, g_out)) return false;
  if (g_cfg & (1u << pin)) {  // make it an output after the level is set
    g_cfg &= ~(1u << pin);
    return regWrite(TCA9554_ADDR, 3, g_cfg);
  }
  return true;
}

bool lcdReset() {
  // Same sequence as the vendor example: high, low 10 ms, high, wait 200 ms.
  bool ok = expanderWrite(TCA9554_PIN_LCD_RST, true);
  delay(10);
  ok = expanderWrite(TCA9554_PIN_LCD_RST, false) && ok;
  delay(10);
  ok = expanderWrite(TCA9554_PIN_LCD_RST, true) && ok;
  delay(200);
  return ok;
}

// ---- Backlight -------------------------------------------------------------

namespace {
uint8_t g_bl = 0;
}

void backlightBegin() {
  ledcAttach(LCD_BL, LCD_BL_PWM_HZ, LCD_BL_PWM_BITS);
  backlightSet(0);
}

uint32_t backlightDutyFor(uint8_t percent) {
  if (percent == 0) return 0;
  if (percent > 100) percent = 100;
  const uint32_t maxDuty = (1u << LCD_BL_PWM_BITS) - 1;
  const uint32_t d = static_cast<uint32_t>(lroundf(powf(percent / 100.0f, 2.2f) * maxDuty));
  return d < 1 ? 1 : d;  // never fully dark above 0 %
}

void backlightSet(uint8_t percent) {
  g_bl = percent > 100 ? 100 : percent;
  ledcWrite(LCD_BL, backlightDutyFor(g_bl));
}

uint8_t backlightGet() { return g_bl; }

// ---- FT6336 ----------------------------------------------------------------
// 0x02 TD_STATUS (low nibble = touches), 0x03..0x06 first point:
// XH (bits 3:0), XL, YH (bits 3:0), YL.

namespace {
uint8_t g_map = 0;
int16_t g_w = LCD_NATIVE_W, g_h = LCD_NATIVE_H;
}

bool touchBegin() {
  uint8_t v;
  return regRead(TOUCH_ADDR, 0xA8, &v, 1);  // vendor ID register; just checks it answers
}

void touchSetMapping(uint8_t mapping, int16_t screenW, int16_t screenH) {
  g_map = mapping & 7;
  g_w = screenW;
  g_h = screenH;
}

uint8_t touchMapping() { return g_map; }

uint8_t touchMappingForRotation(uint8_t rotation) {
  switch (rotation & 3) {
    case 1: return 0b101;  // swap + mirror y: (x, y) -> (y, 319 - x)
    case 2: return 0b110;  // mirror x + mirror y
    case 3: return 0b011;  // swap + mirror x: (x, y) -> (479 - y, x)
    default: return 0;
  }
}

namespace {
uint8_t g_raw[5] = {};
}

void touchLastRaw(uint8_t out[5]) { memcpy(out, g_raw, sizeof g_raw); }

bool touchIds(uint8_t ids[3]) {
  return regRead(TOUCH_ADDR, 0xA3, &ids[0], 1) && regRead(TOUCH_ADDR, 0xA6, &ids[1], 1) &&
         regRead(TOUCH_ADDR, 0xA8, &ids[2], 1);
}

bool i2cRecover(int sda, int scl, uint32_t hz) {
  Wire.end();
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, OUTPUT_OPEN_DRAIN);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  for (int i = 0; i < 9 && digitalRead(sda) == LOW; ++i) {  // a slave holding SDA lets go after its byte
    digitalWrite(scl, LOW);
    delayMicroseconds(10);
    digitalWrite(scl, HIGH);
    delayMicroseconds(10);
  }
  // STOP: SDA low to high while SCL is high.
  pinMode(sda, OUTPUT_OPEN_DRAIN);
  digitalWrite(sda, LOW);
  delayMicroseconds(10);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  digitalWrite(sda, HIGH);
  delayMicroseconds(10);
  pinMode(sda, INPUT_PULLUP);
  const bool free = digitalRead(sda) == HIGH;
  Wire.begin(sda, scl, hz);
  Wire.setTimeOut(25);  // one stuck transfer must not hold the loop for long
  return free;
}

bool touchRead(TouchPoint& p) {
  uint8_t b[5];
  p.pressed = false;
  if (!regRead(TOUCH_ADDR, 0x02, b, sizeof b)) return false;
  memcpy(g_raw, b, sizeof b);
  const uint8_t n = b[0] & 0x0F;
  if (n == 0 || n > 2) return true;  // no touch (values above 2 are noise)
  p.pressed = true;
  p.rawX = static_cast<uint16_t>(((b[1] & 0x0F) << 8) | b[2]);
  p.rawY = static_cast<uint16_t>(((b[3] & 0x0F) << 8) | b[4]);
  int16_t x = p.rawX, y = p.rawY;
  if (g_map & 1) {
    const int16_t t = x;
    x = y;
    y = t;
  }
  if (g_map & 2) x = g_w - 1 - x;
  if (g_map & 4) y = g_h - 1 - y;
  p.x = constrain(x, 0, g_w - 1);
  p.y = constrain(y, 0, g_h - 1);
  return true;
}

// ---- I2C scan ----------------------------------------------------------------

const char* i2cName(uint8_t a) {
  switch (a) {
    case TCA9554_ADDR: return "TCA9554 I/O expander";
    case AXP2101_ADDR: return "AXP2101 power chip";
    case TOUCH_ADDR: return "FT6336 touch";
    case PCF85063_ADDR: return "PCF85063 RTC";
    case QMI8658_ADDR_A:
    case QMI8658_ADDR_B: return "QMI8658 IMU";
    case ES8311_ADDR: return "ES8311 audio codec";
    default: return "unknown";
  }
}

int i2cScan(Print& out, uint8_t* found, int maxFound) {
  int n = 0;
  for (uint8_t a = 0x08; a < 0x78; ++a) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      out.printf("  I2C 0x%02X  %s\n", a, i2cName(a));
      if (found && n < maxFound) found[n] = a;
      ++n;
    }
  }
  return n;
}

}  // namespace hw
