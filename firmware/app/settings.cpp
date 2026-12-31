#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>

#include "dsllog.h"
#include "eventlog.h"

namespace settings {
namespace {
uint32_t g_saveAt = 0;
}

void load(ui::State& s) {
  Preferences p;
  if (!p.begin("screen", true)) return;
  s.brightness = p.getInt("bright", s.brightness);
  s.smileys = p.getBool("smileys", s.smileys);
  s.dark = p.getBool("alwaysdark", s.dark);  // new key 2026-12-14: light by day for everyone, dark at night
  s.clockSaver = p.getBool("clocksav", s.clockSaver);
  s.autoDim = p.getBool("autodim", s.autoDim);
  s.nightOn = p.getBool("night", s.nightOn);
  s.wakeKnock = p.getBool("knock", s.wakeKnock);
  s.wakeAlert = p.getBool("alert", s.wakeAlert);
  s.soundLevel = p.getInt("sndlvl", p.getBool("chime", true) ? s.soundLevel : 0);
  s.chimeQuiet = p.getBool("chimequiet", s.chimeQuiet);
  s.chimeReminder = p.getBool("chimerem", s.chimeReminder);
  s.speedAuto = p.getBool("spdauto", s.speedAuto);
  s.planDn = p.getInt("plandn", s.planDn);
  s.planUp = p.getInt("planup", s.planUp);
  s.saverAfterS = p.getInt("saver", s.saverAfterS);
  s.updApproved = p.getString("updappr", "").c_str();
  if (s.soundLevel < 0 || s.soundLevel > 3) s.soundLevel = 2;
  if (s.brightness < 10) s.brightness = 10;  // older saves allowed 5 %
  p.end();
}

void changed() { g_saveAt = millis() + 3000; }

void saveIfDue(const ui::State& s, uint32_t nowMs) {
  if (!g_saveAt || static_cast<int32_t>(nowMs - g_saveAt) < 0) return;
  g_saveAt = 0;
  Preferences p;
  if (!p.begin("screen", false)) return;
  p.putInt("bright", s.brightness);
  p.putBool("smileys", s.smileys);
  p.putBool("alwaysdark", s.dark);
  p.putBool("clocksav", s.clockSaver);
  p.putBool("autodim", s.autoDim);
  p.putBool("night", s.nightOn);
  p.putBool("knock", s.wakeKnock);
  p.putBool("alert", s.wakeAlert);
  p.putInt("sndlvl", s.soundLevel);
  p.putBool("chimequiet", s.chimeQuiet);
  p.putBool("chimerem", s.chimeReminder);
  p.putBool("spdauto", s.speedAuto);
  p.putInt("plandn", s.planDn);
  p.putInt("planup", s.planUp);
  p.putInt("saver", s.saverAfterS);
  p.putString("updappr", s.updApproved.c_str());
  p.end();
  Serial.println("settings saved");
}

void factoryReset() {
  Preferences p;
  if (p.begin("screen", false)) {
    p.clear();
    p.end();
  }
  evlog::clear();
  dsllog::clear();
}

}  // namespace settings
