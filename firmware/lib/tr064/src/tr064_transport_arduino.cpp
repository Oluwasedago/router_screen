#if defined(ARDUINO)
#include "tr064_transport_arduino.h"

#include <Arduino.h>
#include <WiFiClient.h>

namespace tr064 {

TransportError ArduinoTransport::send(const HttpRequest& req, HttpResponse& resp) {
  WiFiClient client;
  if (!client.connect(host_.c_str(), port_, static_cast<int32_t>(timeoutMs_))) return TransportError::Connect;

  const std::string out = httpSerialize(req, host_ + ":" + std::to_string(port_));
  if (client.write(reinterpret_cast<const uint8_t*>(out.data()), out.size()) != out.size()) {
    client.stop();
    return TransportError::Protocol;
  }

  // The request says "Connection: close", so the reply ends when the router
  // closes the connection.
  std::string raw;
  uint8_t buf[512];
  const uint32_t start = millis();
  bool timedOut = false;
  for (;;) {
    const int avail = client.available();
    if (avail > 0) {
      const int n = client.read(buf, avail > static_cast<int>(sizeof buf) ? static_cast<int>(sizeof buf) : avail);
      if (n > 0) raw.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
      continue;
    }
    if (!client.connected()) break;
    if (millis() - start >= timeoutMs_) {
      timedOut = true;
      break;
    }
    delay(5);
  }
  client.stop();
  if (timedOut) return TransportError::Timeout;
  if (raw.empty()) return TransportError::Protocol;  // dropped without a reply
  return httpParseResponse(raw, resp) ? TransportError::None : TransportError::Protocol;
}

}  // namespace tr064
#endif
