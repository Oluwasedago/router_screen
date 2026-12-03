# router_screen: project guide for Claude Code

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design + browser simulator (`simulator/index.html`, one HTML file, vanilla JS, example data only).
- Phase 1 in progress: mock router (`tools/mock_router`, Python, tests pass), read-only probe (`tools/router_probe.py`), TR-064 client (`firmware/lib/tr064`) and model layer (`firmware/lib/model`) in portable C++17 with host tests in `tests/host`. Host tests compile (zig c++ / clang) and pass, including against the mock. Not yet built for the ESP32, and nothing has been checked against a real router.
- Phase 2 in progress: `firmware/` builds a bring-up program (display test screen, touch dots, backlight strip, I2C scan, serial commands) using Waveshare's published pins (`firmware/include/board.h`, from their GitHub examples). It builds cleanly; it has NOT been flashed: no board connected yet.
- Build on Windows from PowerShell, not Git Bash: pioarduino's tool installer refuses MSys/Mingw shells.
- Board: Waveshare ESP32-S3-Touch-LCD-3.5 (480×320 landscape). Router: targets a FRITZ!Box via TR-064 (not yet tested against a real one).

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
- On the board: vendor pin map, PCB revision (V1/V2), rotation (1 or 3) and touch mapping, backlight smoothness, IMU interrupt wiring (check on arrival with the bring-up firmware).
- Router service/action names, byte-rate fields, and whether the guest password can be read/reset over TR-064.
