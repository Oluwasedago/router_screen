// Transport over the ESP32 Arduino WiFiClient. Plain HTTP only (port 49000).
// NOT YET RUN ON HARDWARE.
#pragma once
#if defined(ARDUINO)
#include "tr064_http.h"

namespace tr064 {

class ArduinoTransport : public Transport {
 public:
  NetResult exchange(const std::string& host, uint16_t port, const std::string& request,
                     std::string& rawResponse, uint32_t timeoutMs) override;
};

}  // namespace tr064
#endif
