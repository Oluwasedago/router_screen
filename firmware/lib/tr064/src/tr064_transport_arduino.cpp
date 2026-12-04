#if defined(ARDUINO)
#include "tr064_transport_arduino.h"

#include <Arduino.h>
#include <WiFiClient.h>

namespace tr064 {

NetResult ArduinoTransport::exchange(const std::string& host, uint16_t port,
                                     const std::string& request, std::string& rawResponse,
                                     uint32_t timeoutMs) {
  rawResponse.clear();
  WiFiClient client;
  if (!client.connect(host.c_str(), port, int32_t(timeoutMs))) return NetResult::ConnectFailed;
  if (client.write(reinterpret_cast<const uint8_t*>(request.data()), request.size()) !=
      request.size()) {
    client.stop();
    return NetResult::IoError;
  }
  uint32_t start = millis();
  uint8_t buf[512];
  while (millis() - start < timeoutMs) {
    int avail = client.available();
    if (avail > 0) {
      int n = client.read(buf, avail > int(sizeof buf) ? int(sizeof buf) : avail);
      if (n > 0) rawResponse.append(reinterpret_cast<char*>(buf), size_t(n));
      if (httpResponseComplete(rawResponse)) break;
      continue;
    }
    if (!client.connected()) break;  // peer closed: body read to close
    delay(5);
  }
  bool timedOut = millis() - start >= timeoutMs;
  client.stop();
  if (rawResponse.empty()) return timedOut ? NetResult::Timeout : NetResult::IoError;
  if (timedOut && !httpResponseComplete(rawResponse)) return NetResult::Timeout;
  return NetResult::Ok;
}

}  // namespace tr064
#endif
