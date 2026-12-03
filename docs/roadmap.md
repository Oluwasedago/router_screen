# Roadmap

Same order as "Next work" in `CLAUDE.md`.

- [x] UI design and browser simulator
- [x] Power logic and energy estimate (simulated)

## 1. Router link (no hardware needed)
- [x] Mock router server that replays: normal, slow, WAN down, router silent, rebooting (`tools/mock_router`, tested)
- [x] TR-064 client: digest login, SOAP, DeviceInfo, counters (`firmware/lib/tr064`, tested against the mock)
- [x] Model: byte counters to Mbit/s, mood engine, diagnose chain, gauge scale (`firmware/lib/model`)
- [x] Host tests compile and pass, including against the mock (`tests/host`)
- [ ] Check every service and action name against a real router (`tools/router_probe.py`)

## 2. Board bring-up
- [x] PlatformIO project builds for the board (bring-up firmware, Arduino-ESP32 3.3.11 via pioarduino)
- [ ] Flashes and boots on the board
- [ ] Display, touch and backlight working in landscape (bring-up firmware written; verify list in `hardware.md`)

## 3. UI
- [ ] LVGL port of the Home screen with fake data
- [ ] LVGL PC simulator

## 4. System and live data
- [ ] Wi-Fi + NTP + clock screensaver
- [ ] Live gauges from real counters
- [ ] Devices, Diagnose, Guest Wi-Fi (name, password, QR)
- [ ] Reconnect and reboot actions

## Later
- [ ] Enclosure design
