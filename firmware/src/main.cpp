// router_screen firmware skeleton. Nothing here has run on hardware yet.
#include <Arduino.h>

void setup() {
  Serial.begin(115200);
  Serial.println("router_screen: skeleton boot");
  // TODO: display + touch init (see docs/hardware.md), then Wi-Fi, NTP, TR-064 client, LVGL UI.
}

void loop() {
  delay(1000);
}
