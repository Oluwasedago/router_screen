// PCF85063 real-time clock registers <-> Unix time (UTC). Portable, host-tested.
// Registers 0x04..0x0A: seconds (bit 7 = OS, oscillator stopped: the time is
// not reliable), minutes, hours (24 h), day, weekday, month, year (00-99 =
// 2000-2099). All BCD.
#pragma once
#include <cstdint>

namespace model {

// False if the chip says the time is unreliable (OS flag), a field is not
// valid BCD or out of range, or the year is before 2026 (never set).
bool rtcDecode(const uint8_t reg[7], uint32_t& epochUtc);
// Fills the 7 registers; the OS flag is cleared.
void rtcEncode(uint32_t epochUtc, uint8_t reg[7]);

}  // namespace model
