// Connection history: 30 min of check rounds, 24 h of 5-minute periods and
// 7 days of hours. Portable C++17, host-tested. The firmware keeps it in
// PSRAM and saves the 24 h and 7 day rings once an hour (flash protection:
// one small file write per hour, never per sample).
#pragma once
#include <cstddef>
#include <cstdint>

namespace model {

// Worst state seen in a period, for the coloured strip under the charts.
enum HistState : uint8_t { HsOk = 0, HsMeh = 1, HsNoInternet = 2, HsNoRouter = 3, HsNoData = 255 };

struct HistPoint {
  uint32_t t = 0;            // epoch seconds at the end of the period, 0 = time not known
  int16_t pingMs = -1;       // median internet ping, -1 none
  uint16_t down10 = 0;       // peak download in the period, 0.1 Mbit/s
  uint16_t up10 = 0;         // peak upload, 0.1 Mbit/s
  uint8_t loss = 255;        // % of internet echoes lost, 255 unknown
  uint8_t state = HsNoData;  // HistState
  uint16_t outS = 0;         // seconds without internet or router in the period
  bool empty() const { return state == HsNoData; }
};

// One check round (every 10 s).
struct HistSample {
  int pingMs = -1;  // median of the round, -1 none
  double downMbps = 0, upMbps = 0;
  int lost = 0, sent = 0;  // internet echoes in the round
  uint8_t state = HsNoData;
};

template <int N>
struct HistRing {
  HistPoint p[N];
  int head = 0, n = 0;
  void push(const HistPoint& x) {
    p[head] = x;
    head = (head + 1) % N;
    if (n < N) ++n;
  }
  const HistPoint& at(int i) const { return p[(head - n + i + N) % N]; }  // 0 = oldest
  void clear() { head = n = 0; }
};

class History {
 public:
  static constexpr int kFineN = 180;  // 30 min of 10-s rounds
  static constexpr int kMidN = 288;   // 24 h of 5-min periods
  static constexpr int kHourN = 168;  // 7 days of hours
  static constexpr uint32_t kFineS = 10, kMidS = 300, kHourS = 3600;
  enum class Range { Min30, Day, Week };

  // Adds one round. epochNow 0 = time not known: periods then close by count
  // (30 rounds, 12 periods) instead of on the clock. Returns true when an
  // hour closed (time to save).
  bool add(const HistSample& s, uint32_t epochNow);

  // Fills out[0..n) as time slots, oldest first, each one step of the range;
  // the last slot is the period in progress. Points with a time go to their
  // slot, points without one are laid out backwards from the newest. Slots
  // with nothing stay empty(). n is normally kFineN, kMidN or kHourN.
  void series(Range r, uint32_t epochNow, HistPoint* out, int n) const;

  // Summary over one range: median ping, loss, minutes without internet.
  struct Summary {
    int pingMs = -1;
    double lossPct = -1;
    uint32_t outageS = 0;
    int outages = 0;  // separate stretches of no internet / no router
  };
  // From slots filled by series() (the caller owns the buffer: on the board
  // it lives in PSRAM, not in scarce internal RAM).
  static Summary summarize(const HistPoint* slots, int n);
  // "Ping 9 ms - loss 0.1 % - 1 outage, 6 min" (or "no data yet")
  static void describe(const Summary& s, char* buf, size_t n);

  // The 24 h and 7 day rings with a known time, for the flash file.
  size_t serialize(uint8_t* buf, size_t cap) const;
  bool deserialize(const uint8_t* buf, size_t len);
  static constexpr size_t kPointBytes = 14;
  static constexpr size_t kMaxBytes = 16 + (kMidN + kHourN) * kPointBytes;

  int rounds() const { return fine_.n; }

 private:
  struct Acc {
    int16_t pings[32];
    int np = 0;
    uint16_t down10 = 0, up10 = 0;
    int lost = 0, sent = 0;
    uint8_t state = HsNoData;
    uint32_t outS = 0;
    int count = 0;
    uint32_t bucket = 0;  // epoch / step of the period being filled, 0 = by count
    void add(int ping, uint16_t dn, uint16_t up, int l, int s, uint8_t st, uint32_t out);
    HistPoint close(uint32_t t) const;
    void reset() { *this = Acc(); }
  };
  HistRing<kFineN> fine_;
  HistRing<kMidN> mid_;
  HistRing<kHourN> hour_;
  Acc midAcc_, hourAcc_;
};

}  // namespace model
