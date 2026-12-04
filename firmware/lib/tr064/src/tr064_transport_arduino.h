// Transport over the ESP32 Arduino WiFiClient: plain HTTP to the router's
// TR-064 port (49000). Adapted from the cloud PR #1 version.
// Compiles for the ESP32-S3; NOT YET RUN ON HARDWARE.
#pragma once
#if defined(ARDUINO)
#include <cstdint>
#include <string>
#include <utility>

#include "tr064_http.h"

namespace tr064 {

class ArduinoTransport : public Transport {
 public:
  ArduinoTransport(std::string host, uint16_t port = 49000, uint32_t timeoutMs = 3000)
      : host_(std::move(host)), port_(port), timeoutMs_(timeoutMs) {}
  void setTimeoutMs(uint32_t ms) { timeoutMs_ = ms; }
  TransportError send(const HttpRequest& req, HttpResponse& resp) override;

 private:
  std::string host_;
  uint16_t port_;
  uint32_t timeoutMs_;
};

}  // namespace tr064
#endif
