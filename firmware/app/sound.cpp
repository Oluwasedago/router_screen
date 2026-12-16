#include "sound.h"

#include <Arduino.h>
#include <ESP_I2S.h>
#include <Wire.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "board.h"
#include "hw.h"

namespace sound {
namespace {

constexpr uint32_t kRate = 16000;  // MCLK = 256 x 16 kHz = 4.096 MHz
constexpr uint8_t kVolumeReg = 0xBF;  // ES8311 DAC volume: 0xBF = 0 dB; loudness is set per chime below

struct Note {
  uint16_t hz, ms;
  uint8_t amp;  // % of full scale
};

// Short, soft bell tones. The alert falls (something went wrong), the recovery rises.
constexpr Note kTest[] = {{523, 220, 30}, {659, 220, 30}, {784, 380, 30}};
constexpr Note kAlert[] = {{880, 260, 34}, {659, 420, 34}};
constexpr Note kRecovered[] = {{659, 200, 18}, {880, 360, 18}};
constexpr Note kReminder[] = {{659, 300, 22}};
// Router update waiting for approval (owner 2026-12-16: hourly, a different sound): "ding-dong, ding-dong".
constexpr Note kUpdate[] = {{988, 180, 26}, {784, 300, 26}, {988, 180, 26}, {784, 420, 26}};

// Loudness per level (Settings): x note amplitude. Medium is 1.4x the first test, which the user found a little quiet.
constexpr float kLevelGain[4] = {0.0f, 0.75f, 1.4f, 2.2f};
int g_level = 2;

bool g_ok = false;
volatile bool g_playing = false;
volatile bool g_done = false;
const char* g_note = "not started";

bool w(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(ES8311_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

// Register values from Espressif's ES8311 driver (esp_codec_dev): slave mode,
// MCLK from its pin at 256 x fs, 16-bit I2S, DAC to the output driver.
bool codecInit() {
  bool ok = w(0x00, 0x1F);  // reset
  delay(20);
  ok = ok && w(0x00, 0x00);
  const uint8_t seq[][2] = {
      {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24}, {0x04, 0x10}, {0x05, 0x00},
      {0x0B, 0x00}, {0x0C, 0x00}, {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80},  // power on, slave
      {0x01, 0x3F},                                                          // clocks on, MCLK from pin
      {0x02, 0x00}, {0x05, 0x00}, {0x03, 0x10}, {0x04, 0x10},                // 256 x fs coefficients
      {0x07, 0x00}, {0x08, 0xFF}, {0x06, 0x03},
      {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A},
      {0x09, 0x0C}, {0x0A, 0x0C},  // I2S, 16 bit, in and out
      {0x17, 0xBF}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, 0x1A}, {0x0D, 0x01}, {0x15, 0x40},
      {0x37, 0x08}, {0x45, 0x00},
      {0x32, kVolumeReg}, {0x31, 0x00},  // volume, unmute
  };
  for (const auto& r : seq) ok = ok && w(r[0], r[1]);
  return ok;
}

struct Job {
  const Note* notes;
  int n;
  float gain;
};

void playTask(void* arg) {
  const Job job = *static_cast<Job*>(arg);
  delete static_cast<Job*>(arg);
  I2SClass i2s;
  i2s.setPins(I2S_BCLK, I2S_LRCK, I2S_DOUT, -1, I2S_MCLK);
  if (i2s.begin(I2S_MODE_STD, kRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    constexpr int kChunk = 128;
    int16_t buf[kChunk * 2];
    // Silence first so the amplifier and codec settle without a click.
    memset(buf, 0, sizeof buf);
    for (int i = 0; i < 10; ++i) i2s.write(reinterpret_cast<uint8_t*>(buf), sizeof buf);
    for (int k = 0; k < job.n; ++k) {
      const Note& nt = job.notes[k];
      const int total = static_cast<int>(kRate * nt.ms / 1000);
      const float step = 2.0f * static_cast<float>(M_PI) * nt.hz / kRate;
      const float peak = std::min(32000.0f, 32767.0f * nt.amp / 100.0f * job.gain);
      const float attack = kRate * 0.006f;
      const float decay = 4.0f / total;  // bell: falls to about 2 % by the end
      for (int s = 0; s < total; s += kChunk) {
        const int m = std::min(kChunk, total - s);
        for (int i = 0; i < m; ++i) {
          const int t = s + i;
          float env = std::exp(-decay * t);
          if (t < attack) env *= t / attack;
          const float ph = step * t;
          const float v = peak * env * (0.85f * std::sin(ph) + 0.15f * std::sin(2.0f * ph));
          buf[2 * i] = buf[2 * i + 1] = static_cast<int16_t>(v);
        }
        i2s.write(reinterpret_cast<uint8_t*>(buf), m * 4);
      }
    }
    memset(buf, 0, sizeof buf);
    for (int i = 0; i < 12; ++i) i2s.write(reinterpret_cast<uint8_t*>(buf), sizeof buf);
    i2s.end();
  } else {
    g_note = "I2S start failed";
  }
  g_done = true;
  vTaskDelete(nullptr);
}

}  // namespace

bool begin() {
  hw::expanderWrite(TCA9554_PIN_PA, false);
  g_ok = codecInit();
  g_note = g_ok ? "codec ready" : "codec not answering";
  return g_ok;
}

void play(Chime c) {
  if (!g_ok || g_playing || g_level <= 0) return;
  Job* job = new Job{};
  switch (c) {
    case Chime::Test: *job = {kTest, 3, 1}; break;
    case Chime::Alert: *job = {kAlert, 2, 1}; break;
    case Chime::Recovered: *job = {kRecovered, 2, 1}; break;
    case Chime::Reminder: *job = {kReminder, 1, 1}; break;
    case Chime::Update: *job = {kUpdate, 4, 1}; break;
  }
  job->gain = kLevelGain[g_level];
  g_playing = true;
  g_done = false;
  hw::expanderWrite(TCA9554_PIN_PA, true);
  if (xTaskCreatePinnedToCore(playTask, "chime", 4096, job, 2, nullptr, 1) != pdPASS) {
    delete job;
    hw::expanderWrite(TCA9554_PIN_PA, false);
    g_playing = false;
    g_note = "no memory for the chime task";
    return;
  }
  Serial.printf("sound: %s\n", name(c));
}

void loop() {
  if (!g_done) return;
  g_done = false;
  hw::expanderWrite(TCA9554_PIN_PA, false);
  g_playing = false;
}

void setLevel(int level) { g_level = level < 0 ? 0 : level > 3 ? 3 : level; }

bool ok() { return g_ok; }
const char* note() { return g_note; }

const char* name(Chime c) {
  switch (c) {
    case Chime::Test: return "test";
    case Chime::Alert: return "alert";
    case Chime::Recovered: return "recovered";
    case Chime::Reminder: return "reminder";
    case Chime::Update: return "update";
  }
  return "?";
}

}  // namespace sound
