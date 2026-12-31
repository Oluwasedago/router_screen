// DSL drops copied from the router's event log into the screen's flash
// (model::DslLog), so they survive router restarts. The poll task feeds the
// log text in; the UI and the web page read copies. A flash write happens only
// when a new drop appears (a few a day at worst), never per poll.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "dsl_log.h"

namespace dsllog {

void begin();                           // load from flash (before the poll task starts)
void ingest(const std::string& log);    // router log text (any task)
void clear();                           // factory reset
uint32_t version();                     // bumps on every change
std::vector<model::DslDrop> drops();    // oldest first
uint32_t nowLocal();                    // local seconds since 2000 (model::localSeconds), 0 = clock not set
// Drops per hour of day over the last `days` days.
std::array<int, 24> byHour(int days);
std::string csv();                      // newest first, for the web page
std::string summary(int days);          // one line for the screen

}  // namespace dsllog
