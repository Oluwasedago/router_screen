#include "history.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace model {

namespace {

uint8_t worse(uint8_t a, uint8_t b) {
  if (a == HsNoData) return b;
  if (b == HsNoData) return a;
  return a > b ? a : b;
}

uint16_t tenths(double mbps) {
  const double v = mbps * 10 + 0.5;
  return v <= 0 ? 0 : v >= 65535 ? 65535 : static_cast<uint16_t>(v);
}

void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t get32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
void put16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

void putPoint(uint8_t* p, const HistPoint& x) {
  put32(p, x.t);
  put16(p + 4, static_cast<uint16_t>(x.pingMs));
  put16(p + 6, x.down10);
  put16(p + 8, x.up10);
  p[10] = x.loss;
  p[11] = x.state;
  put16(p + 12, x.outS);
}
HistPoint getPoint(const uint8_t* p) {
  HistPoint x;
  x.t = get32(p);
  x.pingMs = static_cast<int16_t>(get16(p + 4));
  x.down10 = get16(p + 6);
  x.up10 = get16(p + 8);
  x.loss = p[10];
  x.state = p[11];
  x.outS = get16(p + 12);
  return x;
}

constexpr uint8_t kMagic[4] = {'R', 'S', 'H', '2'};

template <int N>
void place(const HistRing<N>& ring, uint32_t step, uint32_t epochNow, HistPoint* out, int n, bool partialSlot) {
  // Untimed points (and all points while the clock is unknown) go backwards
  // from the newest slot that holds closed periods.
  int next = partialSlot ? n - 2 : n - 1;
  for (int i = ring.n - 1; i >= 0; --i) {
    const HistPoint& x = ring.at(i);
    int k;
    if (x.t && epochNow) {
      if (x.t > epochNow + step) continue;  // from a clock that was wrong
      // With a period in progress, slot n-1 ends at the end of that period;
      // without one (10-s rounds), slot n-1 is the latest round itself.
      const uint32_t end = partialSlot ? (epochNow / step + 1) * step : epochNow;
      const uint32_t back = (end - x.t + step / 2) / step;
      k = n - 1 - static_cast<int>(back);
    } else {
      k = next--;
    }
    if (k >= 0 && k < n && out[k].empty()) out[k] = x;
  }
}

}  // namespace

void History::Acc::add(int ping, uint16_t dn, uint16_t up, int l, int s, uint8_t st, uint32_t out) {
  outS += out;
  if (ping >= 0 && np < 32) pings[np++] = static_cast<int16_t>(ping > 30000 ? 30000 : ping);
  down10 = std::max(down10, dn);
  up10 = std::max(up10, up);
  lost += l;
  sent += s;
  state = worse(state, st);
  ++count;
}

HistPoint History::Acc::close(uint32_t t) const {
  HistPoint x;
  x.t = t;
  if (np) {
    int16_t v[32];
    std::memcpy(v, pings, sizeof(int16_t) * np);
    std::sort(v, v + np);
    x.pingMs = v[np / 2];
  }
  x.down10 = down10;
  x.up10 = up10;
  x.loss = sent ? static_cast<uint8_t>((100 * lost + sent / 2) / sent) : 255;
  x.state = state;
  x.outS = static_cast<uint16_t>(outS > 65535 ? 65535 : outS);
  return x;
}

bool History::add(const HistSample& s, uint32_t epochNow) {
  HistPoint f;
  f.t = epochNow;
  f.pingMs = static_cast<int16_t>(s.pingMs < 0 ? -1 : s.pingMs > 30000 ? 30000 : s.pingMs);
  f.down10 = tenths(s.downMbps);
  f.up10 = tenths(s.upMbps);
  f.loss = s.sent ? static_cast<uint8_t>((100 * s.lost + s.sent / 2) / s.sent) : 255;
  f.state = s.state;
  const bool down = s.state == HsNoInternet || s.state == HsNoRouter;
  f.outS = down ? kFineS : 0;
  fine_.push(f);

  // Close the 5-min period when the clock enters the next one (or after 30
  // rounds without a clock). The round that crosses starts the new period.
  bool hourClosed = false;
  const uint32_t midB = epochNow ? epochNow / kMidS : 0;
  const bool midDue = midAcc_.count && (midB ? midB != midAcc_.bucket : midAcc_.count >= 30);
  if (midDue) {
    const HistPoint m = midAcc_.close(midAcc_.bucket ? (midAcc_.bucket + 1) * kMidS : 0);
    mid_.push(m);
    if (m.pingMs >= 0 && hourAcc_.np < 32) hourAcc_.pings[hourAcc_.np++] = m.pingMs;
    midAcc_.reset();
  }
  const uint32_t hourB = epochNow ? epochNow / kHourS : 0;
  const bool hourDue = hourAcc_.count && (hourB ? hourB != hourAcc_.bucket : hourAcc_.count >= 360);
  if (hourDue) {
    hour_.push(hourAcc_.close(hourAcc_.bucket ? (hourAcc_.bucket + 1) * kHourS : 0));
    hourAcc_.reset();
    hourClosed = true;
  }
  if (!midAcc_.count) midAcc_.bucket = midB;
  if (!hourAcc_.count) hourAcc_.bucket = hourB;
  midAcc_.add(s.pingMs, f.down10, f.up10, s.lost, s.sent, s.state, f.outS);
  hourAcc_.add(-1, f.down10, f.up10, s.lost, s.sent, s.state, f.outS);  // hour ping = median of the 5-min medians
  return hourClosed;
}

void History::series(Range r, uint32_t epochNow, HistPoint* out, int n) const {
  for (int i = 0; i < n; ++i) out[i] = HistPoint();
  if (n <= 0) return;
  switch (r) {
    case Range::Min30:
      place(fine_, kFineS, epochNow, out, n, false);
      break;
    case Range::Day:
      if (midAcc_.count) out[n - 1] = midAcc_.close(epochNow ? (epochNow / kMidS + 1) * kMidS : 0);
      place(mid_, kMidS, epochNow, out, n, true);
      break;
    case Range::Week: {
      if (hourAcc_.count) {
        Acc a = hourAcc_;
        if (midAcc_.np) {  // include the 5-min period in progress in the hour's ping
          const HistPoint m = midAcc_.close(0);
          if (m.pingMs >= 0 && a.np < 32) a.pings[a.np++] = m.pingMs;
        }
        out[n - 1] = a.close(epochNow ? (epochNow / kHourS + 1) * kHourS : 0);
      }
      place(hour_, kHourS, epochNow, out, n, true);
      break;
    }
  }
}

History::Summary History::summarize(const HistPoint* buf, int n) {
  Summary s;
  if (n > kMidN) n = kMidN;
  int16_t pings[kMidN];
  int np = 0;
  double lossSum = 0;
  int lossN = 0;
  bool inOutage = false;
  for (int i = 0; i < n; ++i) {
    const HistPoint& x = buf[i];
    if (x.empty()) {
      inOutage = false;
      continue;
    }
    if (x.pingMs >= 0) pings[np++] = x.pingMs;
    if (x.loss != 255) {
      lossSum += x.loss;
      ++lossN;
    }
    const bool out = x.state == HsNoInternet || x.state == HsNoRouter;
    if (out) {
      s.outageS += x.outS;
      if (!inOutage) ++s.outages;
    }
    inOutage = out;
  }
  if (np) {
    std::sort(pings, pings + np);
    s.pingMs = pings[np / 2];
  }
  if (lossN) s.lossPct = lossSum / lossN;
  return s;
}

void History::describe(const Summary& s, char* buf, size_t n) {
  if (s.pingMs < 0 && s.lossPct < 0 && !s.outages) {
    std::snprintf(buf, n, "no data yet");
    return;
  }
  char ping[16] = "-", loss[16] = "-", out[40] = "no outages";
  if (s.pingMs >= 0) std::snprintf(ping, sizeof ping, "%d ms", s.pingMs);
  if (s.lossPct >= 0) std::snprintf(loss, sizeof loss, s.lossPct < 10 ? "%.1f %%" : "%.0f %%", s.lossPct);
  if (s.outages) {
    const uint32_t m = (s.outageS + 30) / 60;
    char d[16];
    if (s.outageS < 60) std::snprintf(d, sizeof d, "%u s", static_cast<unsigned>(s.outageS));
    else if (m < 60) std::snprintf(d, sizeof d, "%u min", static_cast<unsigned>(m));
    else std::snprintf(d, sizeof d, "%u h %02u min", static_cast<unsigned>(m / 60), static_cast<unsigned>(m % 60));
    std::snprintf(out, sizeof out, "%d outage%s, %s", s.outages, s.outages == 1 ? "" : "s", d);
  }
  std::snprintf(buf, n, "Ping %s - loss %s - %s", ping, loss, out);
}

size_t History::serialize(uint8_t* buf, size_t cap) const {
  if (cap < kMaxBytes) return 0;
  std::memcpy(buf, kMagic, 4);
  uint16_t nm = 0, nh = 0;
  uint8_t* p = buf + 8;
  for (int i = 0; i < mid_.n; ++i)
    if (mid_.at(i).t) {
      putPoint(p, mid_.at(i));
      p += kPointBytes;
      ++nm;
    }
  for (int i = 0; i < hour_.n; ++i)
    if (hour_.at(i).t) {
      putPoint(p, hour_.at(i));
      p += kPointBytes;
      ++nh;
    }
  put16(buf + 4, nm);
  put16(buf + 6, nh);
  return static_cast<size_t>(p - buf);
}

bool History::deserialize(const uint8_t* buf, size_t len) {
  if (len < 8 || std::memcmp(buf, kMagic, 4) != 0) return false;
  const uint16_t nm = get16(buf + 4), nh = get16(buf + 6);
  if (nm > kMidN || nh > kHourN || len < 8 + static_cast<size_t>(nm + nh) * kPointBytes) return false;
  mid_.clear();
  hour_.clear();
  const uint8_t* p = buf + 8;
  for (int i = 0; i < nm; ++i, p += kPointBytes) mid_.push(getPoint(p));
  for (int i = 0; i < nh; ++i, p += kPointBytes) hour_.push(getPoint(p));
  return true;
}

}  // namespace model
