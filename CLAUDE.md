# router_screen: project guide for Claude Code

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design + browser simulator (`simulator/index.html`, one HTML file, vanilla JS, example data only).
- Not done: everything on real hardware. `firmware/` is a skeleton. Nothing has run on the board yet.
- Board: Waveshare ESP32-S3-Touch-LCD-3.5 (480×320 landscape). Router: developed against a FRITZ!Box via TR-064.

## Ground rules
- Never present unverified hardware or router facts as confirmed. Items in `docs/hardware.md` and `docs/router-tr064.md` are expected, not verified, until tested.
- No secrets in git. Real values go in `firmware/include/secrets.h` (ignored). Keep example data anonymous.
- The gauges show live traffic from router counters, not a speed test (the ESP32 cannot saturate a fast line).
- Match the UI to `docs/ui-spec.md` and the simulator.

## Next work (in order)
1. TR-064 client (digest auth, SOAP) plus a mock router server replaying: normal, slow, WAN down, router silent, rebooting.
2. PlatformIO project builds and flashes; display, touch, backlight in landscape (verify list in `docs/hardware.md`).
3. LVGL port of Home with fake data, then a PC simulator.
4. Wi-Fi + NTP + clock screensaver; then live data and the remaining pages.

## Open questions
- Display controller, backlight path, IMU wiring, rotation and touch mapping (check on arrival).
- Router service/action names, byte-rate fields, and whether the guest password can be read/reset over TR-064.
