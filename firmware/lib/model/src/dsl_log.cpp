#include "dsl_log.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace model {
namespace {

// Days from 2000-01-01 (proleptic Gregorian), H. Hinnant's algorithm.
int32_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int era = y / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 730425;  // 730425 = days from 0000-03-01 to 2000-01-01
}

void civilFromDays(int32_t z, int& y, int& m, int& d) {
  z += 730425;
  const int era = z / 146097;
  const int doe = z - era * 146097;
  const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp + (mp < 10 ? 3 : -9);
  y = yoe + era * 400 + (m <= 2);
}

bool two(const char* p, int& v) {
  if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return false;
  v = (p[0] - '0') * 10 + (p[1] - '0');
  return true;
}

// "dd.mm.yy hh:mm:ss " at the start of a line.
bool lineTime(const std::string& l, uint32_t& out) {
  if (l.size() < 18) return false;
  const char* p = l.c_str();
  int d, mo, y, h, mi, s;
  if (!two(p, d) || p[2] != '.' || !two(p + 3, mo) || p[5] != '.' || !two(p + 6, y) || p[8] != ' ' ||
      !two(p + 9, h) || p[11] != ':' || !two(p + 12, mi) || p[14] != ':' || !two(p + 15, s))
    return false;
  if (y < 24 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) return false;
  out = localSeconds(2000 + y, mo, d, h, mi, s);
  return true;
}

bool has(const std::string& l, const char* what) { return l.find(what) != std::string::npos; }

// "... with 116800/36999 kbit/s" or "... mit 116800/36999 kbit/s"
void rates(const std::string& l, uint32_t& dn, uint32_t& up) {
  dn = up = 0;
  for (const char* key : {"with ", "mit "}) {
    size_t p = l.find(key);
    if (p == std::string::npos) continue;
    unsigned long a = 0, b = 0;
    if (std::sscanf(l.c_str() + p + std::strlen(key), "%lu/%lu", &a, &b) == 2) {
      dn = static_cast<uint32_t>(a);
      up = static_cast<uint32_t>(b);
      return;
    }
  }
}

}  // namespace

uint32_t localSeconds(int year, int month, int day, int hour, int minute, int second) {
  const int32_t days = daysFromCivil(year, month, day);
  return static_cast<uint32_t>(days) * 86400u + static_cast<uint32_t>(hour * 3600 + minute * 60 + second);
}

void localParts(uint32_t s, int& year, int& month, int& day, int& hour, int& minute, int& second) {
  civilFromDays(static_cast<int32_t>(s / 86400), year, month, day);
  const uint32_t r = s % 86400;
  hour = static_cast<int>(r / 3600);
  minute = static_cast<int>(r / 60 % 60);
  second = static_cast<int>(r % 60);
}

std::string localText(uint32_t s) {
  int y, mo, d, h, mi, se;
  localParts(s, y, mo, d, h, mi, se);
  char b[24];
  std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, h, mi, se);
  return b;
}

std::vector<DslDrop> parseDslDrops(const std::string& log) {
  struct Ev {
    uint32_t t;
    bool down;
    uint32_t dn, up;
    size_t order;  // position in the log, for equal times
  };
  std::vector<Ev> ev;
  size_t pos = 0, n = 0;
  while (pos < log.size()) {
    size_t e = log.find('\n', pos);
    if (e == std::string::npos) e = log.size();
    const std::string l = log.substr(pos, e - pos);
    pos = e + 1;
    ++n;
    uint32_t t;
    if (!lineTime(l, t)) continue;
    const bool down = has(l, "DSL not responding") || has(l, "DSL antwortet nicht");
    const bool up = has(l, "DSL is available") || has(l, "DSL ist verf");
    if (!down && !up) continue;
    Ev x{t, down, 0, 0, n};
    if (up) rates(l, x.dn, x.up);
    ev.push_back(x);
  }
  // Oldest first. The router lists newest first, so at equal seconds a later
  // line is the older event.
  std::sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.t != b.t ? a.t < b.t : a.order > b.order; });
  std::vector<DslDrop> out;
  bool pending = false;
  uint32_t since = 0;
  for (const Ev& x : ev) {
    if (x.down) {
      if (!pending) since = x.t;
      pending = true;
    } else if (pending) {
      pending = false;
      DslDrop d;
      d.at = since;
      d.lostS = x.t - since;
      d.downKbps = x.dn;
      d.upKbps = x.up;
      out.push_back(d);
    }
    // "available" without a loss before it: the sync after a router start, not a drop
  }
  return out;
}

int DslLog::merge(const std::vector<DslDrop>& parsed) {
  int added = 0;
  for (const DslDrop& d : parsed) {  // oldest first
    if (!drops_.empty() && d.at <= drops_.back().at) continue;  // already kept
    drops_.push_back(d);
    ++added;
  }
  if (static_cast<int>(drops_.size()) > kMax) drops_.erase(drops_.begin(), drops_.end() - kMax);
  return added;
}

void DslLog::load(const std::vector<DslDrop>& oldestFirst) {
  drops_.clear();
  for (const DslDrop& d : oldestFirst)
    if (d.at && (drops_.empty() || d.at > drops_.back().at)) drops_.push_back(d);
  if (static_cast<int>(drops_.size()) > kMax) drops_.erase(drops_.begin(), drops_.end() - kMax);
}

std::array<int, 24> dropsByHour(const std::vector<DslDrop>& drops, uint32_t fromLocal) {
  std::array<int, 24> h{};
  for (const DslDrop& d : drops)
    if (d.at >= fromLocal) ++h[d.at % 86400 / 3600];
  return h;
}

int busiestHour(const std::array<int, 24>& byHour) {
  int best = -1, n = 0;
  for (int i = 0; i < 24; ++i)
    if (byHour[i] > n) {
      n = byHour[i];
      best = i;
    }
  return best;
}

}  // namespace model
