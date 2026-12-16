#include "tr064_counting.h"

namespace tr064 {

TransportError CountingTransport::send(const HttpRequest& req, HttpResponse& resp) {
  const uint32_t t0 = now_();
  const TransportError e = inner_.send(req, resp);
  const uint32_t ms = now_() - t0;
  requests_.fetch_add(1, std::memory_order_relaxed);
  bytesOut_.fetch_add(httpSerialize(req, host_).size(), std::memory_order_relaxed);
  totalMs_.fetch_add(ms, std::memory_order_relaxed);
  uint32_t prev = maxMs_.load(std::memory_order_relaxed);
  while (ms > prev && !maxMs_.compare_exchange_weak(prev, ms, std::memory_order_relaxed)) {
  }
  if (e != TransportError::None) {
    failures_.fetch_add(1, std::memory_order_relaxed);
    return e;
  }
  size_t in = 17 + resp.body.size();  // "HTTP/1.1 200 OK\r\n"
  for (const auto& h : resp.headers) in += h.first.size() + h.second.size() + 4;
  bytesIn_.fetch_add(in + 2, std::memory_order_relaxed);
  if (resp.status == 401) unauthorized_.fetch_add(1, std::memory_order_relaxed);
  return e;
}

LoadCounters CountingTransport::read() const {
  LoadCounters c;
  c.requests = requests_.load(std::memory_order_relaxed);
  c.failures = failures_.load(std::memory_order_relaxed);
  c.unauthorized = unauthorized_.load(std::memory_order_relaxed);
  c.bytesOut = bytesOut_.load(std::memory_order_relaxed);
  c.bytesIn = bytesIn_.load(std::memory_order_relaxed);
  c.totalMs = totalMs_.load(std::memory_order_relaxed);
  c.maxMs = maxMs_.load(std::memory_order_relaxed);
  return c;
}

}  // namespace tr064
