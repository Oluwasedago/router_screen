// Connection history on the board: model::History in PSRAM, the 24 h and
// 7 day rings saved to LittleFS once an hour (and before a restart from the
// screen). One small file write per hour; never per sample.
#pragma once
#include <string>

#include "history.h"
#include "ui.h"

namespace histstore {

void begin();  // mount LittleFS (the "spiffs" partition) and load the file
// One check round. epochNow 0 = clock not known. Saves when an hour closes.
void addRound(const model::HistSample& s, uint32_t epochNow);
void flush();  // save now (restart or reboot from the screen)
void erase();  // factory reset: delete the file
const char* note();  // what happened at start ("loaded 3412 bytes", "no file yet")
// Slots and summaries of all three ranges into the UI state.
void fill(ui::State& st, uint32_t epochNow);
// One range as CSV for the diagnostics page: 1 = 24 h of 5 min, 2 = 7 days
// of hours. Columns: local time, state, ping ms, loss %, seconds out, peak
// down / up Mbit/s. Empty slots are skipped.
std::string csv(int range, uint32_t epochNow);

}  // namespace histstore
