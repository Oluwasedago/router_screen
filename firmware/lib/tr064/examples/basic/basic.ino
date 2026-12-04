// Minimal use of the tr064 library on the ESP32: join Wi-Fi, then print the
// router model, WAN state and download rate every 5 s. Placeholder values
// only; real firmware takes them from secrets.h. CI compiles this to check the
// tr064 and model libraries build for the ESP32-S3. NOT YET RUN ON HARDWARE.
#include <Arduino.h>
#include <WiFi.h>

#include "model.h"
#include "tr064_client.h"
#include "tr064_transport_arduino.h"

static const char* kSsid = "your-wifi-name";
static const char* kWifiPass = "your-wifi-password";

static tr064::ArduinoTransport transport("192.168.178.1");
static tr064::Client client(transport, "screen-user", "screen-user-password");
static model::RateMeter down;  // handles counter wrap and resets

void setup() {
  Serial.begin(115200);
  WiFi.begin(kSsid, kWifiPass);
  while (WiFi.status() != WL_CONNECTED) delay(250);
  tr064::DeviceInfo info;
  const tr064::Result r = client.getDeviceInfo(info);
  Serial.printf("device info: %s %s\n", tr064::resultName(r), info.modelName.c_str());
}

void loop() {
  tr064::WanStatus ws;
  tr064::Result r = client.getWanStatus(ws);
  Serial.printf("wan: %s %s\n", tr064::resultName(r), ws.connectionStatus.c_str());
  uint32_t rx = 0, tx = 0;
  r = client.getTotalBytes(rx, tx);
  if (r == tr064::Result::Ok && down.sample(rx, millis())) Serial.printf("down %.1f Mbit/s\n", down.mbps());
  delay(5000);
}
