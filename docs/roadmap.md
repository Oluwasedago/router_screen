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

## Upgrade plan (audit 2026-12-13, approved)
Built for this FRITZ!Box only; support for other routers is left to forks.

### Phase 0: reliability and safety (v0.4; on the board since 2026-12-13)
- [x] Watchdog on the UI loop; restart reason logged and shown in About
- [x] Outage log: flaps within 60 s merged, flash writes at most every 2 min
- [x] Failing DNS changes the Home mood ("Websites won't open"); slow DNS (250 ms) = a bit slow
- [x] Refused router login retried with backoff (4 s to 60 s); services rediscovered after a router restart
- [x] Hold to confirm on Reconnect and guest Turn off; cooldowns on all router actions
- [x] Switches that did nothing (Wake on knock, Chime) hidden until they work
- [x] Guest QR on a white tile with a proper quiet zone
- [x] Memory and stack figures in the serial log and About
- [x] `main.cpp` split (status, settings); log and status rules in `lib/model` with host tests
- [x] LVGL memory in PSRAM: internal RAM low point 0 KB before, 60 KB after (board, 2026-12-13)
- [x] Leave an access point whose uplink is broken (router silent on a good signal for 60 s); not yet seen live
- [x] Start-up checklist screen instead of a blank or alarming screen while joining
- [x] About screen: chip temperature, uptime, access point, and good / fair / bad ratings for temperature, memory and signal

### Phase 1: monitoring
- [x] Packet loss, jitter, ping to the router itself (board, 2026-12-13: hop 2-10 ms, internet 7-23 ms, jitter 1-4 ms, loss 0 %)
- [x] DNS model: router DNS vs external DNS vs IP reachability (TCP fallback when ping is blocked)
- [x] History: 30 min and 24 h in PSRAM, 7 days on flash (LittleFS, one write per hour); Diagnose > History
- [x] WAN connection uptime (About router), reconnects and heavy loss as log events
- [x] RTC (PCF85063): correct times when the internet is down (board, 2026-12-13: set from NTP, read back after a restart; after a power cut not yet tested)
- [x] Sound alerts: one chime after 30 s out, softer tone on recovery, optional 15-min reminder (rules in `model::ChimeRules`, host-tested); Settings: Sound alerts Off/Low/Medium/High, Quiet 22-07 (on by default). Speaker heard by the user 2026-12-13 (asked for a bit louder: Medium is now 1.4x)
- [ ] Hardware checks by the user: BOOT holds, PWR, PCB revision, speaker
- [x] Firmware update over Wi-Fi with a progress screen (`tools/ota_upload.ps1 <ip>`, password in secrets.h; board 2026-12-13: 2.2 MB in 24 s, came up valid from the second slot). A new firmware is kept only after it reaches the router or runs 3 min, else the bootloader rolls back (rollback itself not yet forced). USB flashing still leaves the screen dark

### Phase 2: redesign (mockups approved 2026-12-13; left rail stays)
- [x] Visual refresh from `docs/design/ui-refresh/` (2026-12-14): tokens light and dark, Inter and Lucide fonts, 56 px icon rail, new Home (mood card, four tiles, speed or What to do), Diagnose (five state cards), Devices (10 per page, blocked style), Actions, saver (always dark). Settings, Guest, About and History keep their layout in the new colours and fonts
- [ ] Home: one status line, 30-min history behind the speed bars, peak tick, tappable pills and clock
- [ ] Diagnose: a value under every step, a card for the worst step with last-good time, 24 h mini history, tap a step to test it
- [ ] Network-plug icon for the line step
- [ ] Health score: rules written (audit), build only after approval

### Phase 3: outage statistics
- [ ] Downtime today / week / month, availability %, most common causes, latency and loss events

### Phase 4: devices
- [ ] First/last seen, new-device alert with Approve, vendor from MAC (private addresses marked), categories, filters, connect history

### Phase 5: hardware UX
- [ ] Wake on knock (IMU), saver extras, power measurements

### Phase 6: updates and hardening
- [ ] Signed over-the-air updates with rollback; secrets out of the firmware image; action audit log

## Later
- [ ] Enclosure or mount design
- [ ] Wi-Fi setup on the screen instead of `secrets.h`
