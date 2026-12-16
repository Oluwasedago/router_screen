// Live router data -> ui::State (mood text, diagnose chain, devices, About,
// outage log). Runs on the UI thread every 250 ms.
#pragma once
#include <cstdint>
#include <string>

#include "net.h"
#include "ui.h"

namespace status {

void begin(ui::State* st);
// Why this screen last started ("power on", "watchdog", ...), for About.
void setRestart(const std::string& text);
// Reads a fresh network snapshot and the clock; with live data (not demo
// mode) fills the state and returns the speed targets the bars ease toward.
void update(uint32_t nowMs, bool live, double& tgtDn, double& tgtUp);
void refreshAbout();   // after a settings change
void forceRebuild();   // next update rebuilds the page (demo mode switched)
std::string loadText();  // what the screen sends to the router and the internet (serial `netload`, /diag)
std::string logText();   // the outage log as CSV, newest first (serial `logdump`, /log)

}  // namespace status
