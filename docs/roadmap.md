# Roadmap

Same order as "Next work" in `CLAUDE.md`.

- [x] UI design prototype in the browser (`simulator/`)
- [x] Power logic and energy estimate (simulated)

## 1. Router link
- [x] Mock router server that replays: normal, slow, WAN down, router silent, rebooting (`tools/mock_router`, tested)
- [x] TR-064 client: digest login, SOAP, DeviceInfo, counters (`firmware/lib/tr064`, tested against the mock)
- [x] Model: byte counters to Mbit/s, mood engine, diagnose chain, gauge scale (`firmware/lib/model`)
- [x] Host tests compile and pass, including against the mock (`tests/host`)
- [x] WAN state from the PPP or IP connection service, HTTP 404/503 while booting reported as busy
- [x] ESP32 network transport; libraries run on the board
- [x] CI: mock tests, host tests against the mock, ESP32-S3 builds
- [x] Router bought: FRITZ!Box 5690 Pro; public service list read
- [x] Service and action names checked against the real router (`tools/router_probe.py`, 2026-12-04)
- [ ] PPP or IP service on the final line (after switch-over)

## 2. Board bring-up
- [x] PlatformIO project builds for the board (Arduino-ESP32 3.3.11 via pioarduino)
- [x] Flashes and boots on the board (2026-12-12)
- [x] Display, touch and backlight working in landscape (rotation 1, touch map 5, SPI mode 0)
- [ ] PCB revision, final rotation, IMU interrupt, RTC battery, audio, idle current (see `hardware.md`)

## 3. UI
- [x] LVGL port of every page with fake data, then live data (`firmware/app`, env `home`)
- [x] Status-first Home with log-scale speed bars; Lato clock screensaver with mood face
- [x] PC renderer of the real UI with demo data (`tools/ui_render`, screenshots, CI)
- [x] Layout fixes found with it (no split words, no overlaps, About values fit)
- [ ] Interactive PC simulator (mouse as touch)

## 4. System and live data
- [x] Wi-Fi (strongest access point, rejoin watchdog) + NTP + clock screensaver
- [x] Live speed from the router's online monitor, usable line rate as full scale
- [x] Ping and DNS checks every 10 s
- [x] Devices with signal bars, per-device internet block (PIN)
- [x] Diagnose chain and outage log (NVS, 60 events)
- [x] Guest Wi-Fi on/off, new password, QR
- [x] Reconnect and reboot (PIN) actions
- [x] Settings persist in NVS; BOOT button: wake, restart, factory reset
- [x] Weak screen Wi-Fi reported as such, not as a router fault
- [x] Printable manual and button labels (`docs/print/`)

## Later
- [ ] Enclosure or mount design
- [ ] Wake on knock (IMU), chime (audio)
- [ ] Wi-Fi setup on the screen instead of `secrets.h`
