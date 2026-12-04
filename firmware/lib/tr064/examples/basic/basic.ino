// Minimal use of the tr064 library on the ESP32: join Wi-Fi, read the router's
// model and live download rate every 5 s. Placeholder values only; the real
// firmware reads them from secrets.h. CI compiles this to check the library
// builds for the ESP32-S3. NOT YET RUN ON HARDWARE.
#include <Arduino.h>
#include <WiFi.h>

#include "tr064.h"

static const char* kSsid = "your-wifi-name";
static const char* kWifiPass = "your-wifi-password";

static tr064::ArduinoTransport transport;
static tr064::Client* client = nullptr;
static tr064::RateMeter down;

void setup() {
  Serial.begin(115200);
  WiFi.begin(kSsid, kWifiPass);
  while (WiFi.status() != WL_CONNECTED) delay(250);

  tr064::Config cfg;
  cfg.host = "192.168.178.1";
  cfg.user = "screen-user";
  cfg.password = "screen-user-password";
  client = new tr064::Client(transport, cfg);

  tr064::DeviceInfo info;
  tr064::CallResult r = tr064::getDeviceInfo(*client, info);
  Serial.printf("deviceinfo: %s %s\n", tr064::statusName(r.status), info.model.c_str());
}

void loop() {
  tr064::ByteCounters b;
  tr064::CallResult r = tr064::getByteCounters(*client, b);
  double bps = 0;
  if (r.ok() && down.sample(b.received, millis(), bps)) Serial.printf("down %.1f Mbit/s\n", bps / 1e6);
  else if (!r.ok()) Serial.printf("poll: %s\n", tr064::statusName(r.status));
  delay(5000);
}
