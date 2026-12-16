// Counts what the screen sends to the router, so its load is measured, not
// guessed (owner question 2026-12-16: can the screen's polling hurt the
// router?). Wraps any Transport. One request = one TCP connection (the client
// always says "Connection: close"); a digest login costs an extra round trip
// with a 401 answer, counted separately.
#pragma once
#include <atomic>
#include <cstdint>

#include "tr064_http.h"

namespace tr064 {

struct LoadCounters {
  uint32_t requests = 0;      // HTTP requests = TCP connections opened
  uint32_t failures = 0;      // connect, timeout or bad reply
  uint32_t unauthorized = 0;  // 401 answers (digest challenge or refused login)
  uint64_t bytesOut = 0;      // request bytes (headers and body)
  uint64_t bytesIn = 0;       // reply bytes (status line, headers, body; estimate for headers)
  uint32_t totalMs = 0;       // summed time spent in send()
  uint32_t maxMs = 0;         // slowest single request
};

class CountingTransport : public Transport {
 public:
  // nowMs: a millisecond clock (millis() on the board, steady_clock on a PC).
  CountingTransport(Transport& inner, const std::string& hostHeader, uint32_t (*nowMs)())
      : inner_(inner), host_(hostHeader), now_(nowMs) {}
  TransportError send(const HttpRequest& req, HttpResponse& resp) override;
  // A consistent copy (the poll task writes, the UI task reads).
  LoadCounters read() const;

 private:
  Transport& inner_;
  std::string host_;
  uint32_t (*now_)();
  std::atomic<uint32_t> requests_{0}, failures_{0}, unauthorized_{0}, totalMs_{0}, maxMs_{0};
  std::atomic<uint64_t> bytesOut_{0}, bytesIn_{0};
};

}  // namespace tr064
