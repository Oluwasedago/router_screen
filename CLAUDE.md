# router_screen: project guide for Claude Code

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design + browser simulator (`simulator/index.html`, one HTML file, vanilla JS, example data only).
- Done: TR-064 client library (`firmware/lib/tr064/`, digest auth + SOAP) and mock router (`tools/mock_router/`). Tested on a PC against the mock only (`make test`).
- Not done: everything on real hardware. `firmware/src` is a skeleton. Nothing has run on the board or against a real router yet.
- Board: Waveshare ESP32-S3-Touch-LCD-3.5 (480×320 landscape). Router: developed against a FRITZ!Box via TR-064.

## Ground rules
- Run `make test` (g++ and python3, no hardware) before pushing changes to the TR-064 library or mock.
- Never present unverified hardware or router facts as confirmed. Items in `docs/hardware.md` and `docs/router-tr064.md` are expected, not verified, until tested.
- No secrets in git. Real values go in `firmware/include/secrets.h` (ignored). Keep example data anonymous.
- The gauges show live traffic from router counters, not a speed test (the ESP32 cannot saturate a fast line).
- Match the UI to `docs/ui-spec.md` and the simulator.

## Next work (in order)
1. Run `tr064probe` against the real router and record results in `docs/router-tr064.md` (when the router is available).
2. PlatformIO project builds and flashes; display, touch, backlight in landscape (verify list in `docs/hardware.md`).
3. LVGL port of Home with fake data, then a PC simulator.
4. Wi-Fi + NTP + clock screensaver; then live data and the remaining pages.

## Open questions
- Display controller, backlight path, IMU wiring, rotation and touch mapping (check on arrival).
- Router service/action names, byte-rate fields, and whether the guest password can be read/reset over TR-064.
