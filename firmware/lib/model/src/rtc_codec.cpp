#include "rtc_codec.h"

namespace model {
namespace {

bool fromBcd(uint8_t v, int& out) {
  if ((v & 0x0F) > 9 || (v >> 4) > 9) return false;
  out = (v >> 4) * 10 + (v & 0x0F);
  return true;
}
uint8_t toBcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }

// Days since 1970-01-01 for a civil date (H. Hinnant's algorithm).
long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const long yoe = y - era * 400;
  const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void civilFromDays(long z, int& y, int& m, int& d) {
  z += 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const long doe = z - era * 146097;
  const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const long mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(yoe + era * 400 + (m <= 2));
}

}  // namespace

bool rtcDecode(const uint8_t r[7], uint32_t& epoch) {
  if (r[0] & 0x80) return false;  // oscillator stopped since the time was set
  int s, mi, h, d, mo, y;
  if (!fromBcd(r[0] & 0x7F, s) || !fromBcd(r[1] & 0x7F, mi) || !fromBcd(r[2] & 0x3F, h) ||
      !fromBcd(r[3] & 0x3F, d) || !fromBcd(r[5] & 0x1F, mo) || !fromBcd(r[6], y))
    return false;
  if (s > 59 || mi > 59 || h > 23 || d < 1 || d > 31 || mo < 1 || mo > 12 || y < 26) return false;
  const long days = daysFromCivil(2000 + y, mo, d);
  epoch = static_cast<uint32_t>(days * 86400L + h * 3600L + mi * 60L + s);
  return true;
}

void rtcEncode(uint32_t epoch, uint8_t r[7]) {
  const long days = static_cast<long>(epoch / 86400);
  const int secs = static_cast<int>(epoch % 86400);
  int y, m, d;
  civilFromDays(days, y, m, d);
  r[0] = toBcd(secs % 60);  // OS flag cleared
  r[1] = toBcd(secs / 60 % 60);
  r[2] = toBcd(secs / 3600);
  r[3] = toBcd(d);
  r[4] = static_cast<uint8_t>((days + 4) % 7);  // 1970-01-01 was a Thursday (4)
  r[5] = toBcd(m);
  r[6] = toBcd(y % 100);
}

}  // namespace model
