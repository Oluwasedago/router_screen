#include "rtc.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

#include <string>

#include "board.h"
#include "rtc_codec.h"

namespace rtc {
namespace {

volatile bool g_synced = false;  // set from the SNTP task; the chip is written from the loop
bool g_ntp = false, g_fromChip = false;
uint32_t g_lastWriteMs = 0;
bool g_written = false;
std::string g_note = "not read";

bool readRegs(uint8_t r[7]) {
  Wire.beginTransmission(PCF85063_ADDR);
  Wire.write(0x04);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint8_t>(PCF85063_ADDR), static_cast<uint8_t>(7)) != 7) return false;
  for (int i = 0; i < 7; ++i) r[i] = static_cast<uint8_t>(Wire.read());
  return true;
}

bool writeTime(uint32_t epoch) {
  // Control_1 bit 5 (STOP) must be clear for the clock to run.
  Wire.beginTransmission(PCF85063_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<uint8_t>(PCF85063_ADDR), static_cast<uint8_t>(1)) != 1) return false;
  const uint8_t c1 = static_cast<uint8_t>(Wire.read());
  if (c1 & 0x20) {
    Wire.beginTransmission(PCF85063_ADDR);
    Wire.write(0x00);
    Wire.write(static_cast<uint8_t>(c1 & ~0x20));
    if (Wire.endTransmission() != 0) return false;
  }
  uint8_t r[7];
  model::rtcEncode(epoch, r);
  Wire.beginTransmission(PCF85063_ADDR);
  Wire.write(0x04);
  Wire.write(r, 7);
  return Wire.endTransmission() == 0;
}

}  // namespace

void begin() {
  sntp_set_time_sync_notification_cb([](struct timeval*) { g_synced = true; });
  uint8_t r[7];
  uint32_t epoch = 0;
  if (!readRegs(r)) {
    g_note = "chip not answering";
  } else if (!model::rtcDecode(r, epoch)) {
    g_note = (r[0] & 0x80) ? "time lost (no backup power), waiting for NTP" : "never set, waiting for NTP";
  } else {
    timeval tv{static_cast<time_t>(epoch), 0};
    settimeofday(&tv, nullptr);
    g_fromChip = true;
    g_note = "clock set from the chip";
  }
}

void loop() {
  if (!g_synced) return;
  g_synced = false;
  g_ntp = true;
  // SNTP syncs about every hour; the chip drifts seconds a day, so once a day is plenty.
  if (g_written && millis() - g_lastWriteMs < 86400000UL) return;
  const time_t now = time(nullptr);
  if (now < 1700000000) return;
  const bool ok = writeTime(static_cast<uint32_t>(now));
  g_written = ok || g_written;
  g_lastWriteMs = millis();
  Serial.printf("rtc: %s from NTP\n", ok ? "chip set" : "chip write FAILED");
}

const char* source() { return g_ntp ? "NTP" : g_fromChip ? "RTC" : ""; }
const char* note() { return g_note.c_str(); }

}  // namespace rtc
