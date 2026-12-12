# router_screen: project guide for Claude Code

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design + browser simulator (`simulator/index.html`, one HTML file, vanilla JS, example data only).
- Phase 1 in progress: mock router (`tools/mock_router`, Python, tests pass), read-only probe (`tools/router_probe.py`), TR-064 client (`firmware/lib/tr064`, with an ESP32 `ArduinoTransport`) and model layer (`firmware/lib/model`) in portable C++17 with host tests in `tests/host`. Host tests pass (zig c++ locally, g++ in CI), including against the mock. Both libraries compile for the ESP32-S3 (`firmware/lib/tr064/examples/basic`) but have not run on the board.
- Router: a FRITZ!Box 5690 Pro (FRITZ!OS 8.03) is on the desk, first setup done (2026-12-04), not yet the live internet router. The probe ran as `screen-user`: 16 of 18 calls OK, guest Wi-Fi is WLANConfiguration 4, guest key readable and resettable, TR-064 reboot timed (see `docs/router-tr064.md`).
- CI (`.github/workflows/tests.yml`): mock tests, host tests against the mock, and ESP32-S3 compile of the bring-up firmware and the libraries.
- Phase 2 in progress: `firmware/` bring-up program flashed and running on the board (2026-12-12, PC Claude): display, touch (map 5), backlight, I2C scan all verified in landscape rotation 1. The panel needs SPI mode 0 (see `docs/hardware.md`). Board is the cased -C variant on COM4.
- Build on Windows from PowerShell, not Git Bash: pioarduino's tool installer refuses MSys/Mingw shells.
- Board: Waveshare ESP32-S3-Touch-LCD-3.5 (480×320 landscape). Router: FRITZ!Box via TR-064.

## Ground rules
- Never present unverified hardware or router facts as confirmed. Items in `docs/hardware.md` and `docs/router-tr064.md` are expected, not verified, until tested.
- No secrets in git. Real values go in `firmware/include/secrets.h` (ignored). Keep example data anonymous.
- The gauges show live traffic from router counters, not a speed test (the ESP32 cannot saturate a fast line).
- Match the UI to `docs/ui-spec.md` and the simulator.

## Working across Claude sessions
Two kinds of Claude work on this repo. Before starting, each one fetches, checks open PRs and branches on GitHub, and does not redo work that exists there. PR #1 was the same Phase 1 work done twice because local commits had not been pushed.

| PC Claude (Claude Code on the user's Windows PC, optionally with Claude in Chrome) | Cloud Claude (claude.ai / Claude Code on the web) |
|---|---|
| Anything on the home network: router probe, router web UI and settings | Code and docs that the PC tests and the mock can check |
| The board: flashing, serial monitor, the `docs/hardware.md` checklist | LVGL screens against the simulator, refactors, new tests |
| Browser tasks (needs `claude --chrome`) | Reviewing PRs and CI results |
| Windows builds (PlatformIO from PowerShell) | No LAN, no USB, no ESP32 toolchain; relies on CI for board builds |

Rules:
- **GitHub is the single source of truth.** Work is not handed over until it is pushed (with the user's OK). One session at a time owns a branch; the other works from a fresh branch off the latest one.
- **Say when to switch.** If the next step needs the router, the board, the browser or the PC's network, the cloud session stops and says, as its first line, "Switch to PC Claude: <reason>". If the next step is pure code and the PC is not needed, the PC session may suggest the cloud. The PC session suggests `claude --chrome` when it needs the browser.
- **Leave a handover.** Before a switch, write: what is done and verified, what is only assumed, the exact next steps, and anything the user must undo later. For the cloud, put it in the PR description. For another PC session, use `HANDOVER.md` in the repo root. That file is git-ignored because it may hold local network details.
- **Hardware and router facts are only confirmed by a PC session that observed them.** A cloud session marks such facts as documented or assumed.

## Next work (in order)
1. Real-router check: done (2026-12-04). Reads OK, guest key reset OK, reboot takes ~72 s and shows HTTP 404 while booting. Still open: anything that needs a live internet line (after switch-over).
2. PlatformIO project builds and flashes; display, touch, backlight in landscape: done (2026-12-12). Still open: USB-C side (rotation 1 or 3), PCB revision, lowest backlight level, IMU interrupt, RTC battery, audio, idle current.
3. LVGL port with fake data: all pages (Home, Devices, Diagnose, Actions + Guest with QR, Settings + Speed/About, screensaver) run on the board (2026-12-12, `firmware/app`, `pio run -e home`). Next: visual polish against the simulator, then a PC simulator.
4. Wi-Fi + live data: verified on the board (2026-12-12). The board joins the 5690 Pro over 2.4 GHz Wi-Fi (RSSI -22 on the desk) and polls TR-064 every 2 s as `screen-user` (`firmware/app/net.cpp`, FreeRTOS task on core 0). Model, uptime, WAN status, link, hosts, WLAN 1-4 and guest key all read OK, and the mood shows Worried because the line is down. The router's Wi-Fi was off at first: serial reason 201 means the network was not found. The screensaver clock is 150 px TinyTTF (bigger than the simulator, at the user's request). Later the same day the router went live: WAN Connected, line 139.7/44.4 Mbit/s, NTP time synced, mood Happy. The rate showed 0.00 with no load, so the byte counters are not yet checked under traffic. Rebooting from the screen now needs a PIN pad (`REBOOT_PIN` in the ignored secrets.h; empty disables it; 3 wrong tries lock the pad). `app/config.h` falls back to secrets.example.h so CI builds. The saver clock is 168 px, centred, with the saver backlight at least 60 % by day. `tools/make_stickers.py` prints the router and guest Wi-Fi stickers from live router values, writing outside the repo. The speed comes from the router's own rate (`X_AVM-DE_GetOnlineMonitor`), because the 5690 Pro refreshes its byte totals only every ~5 s. Home shows the live usage and the contracted line rate (a caption plus a ring marker on the arc). Ping (1.1.1.1, then 8.8.8.8) and a raw DNS query to the router's DNS run every 10 s in their own task: 7 ms and 11 ms on the board. Device signal bars come from WLAN 1-3 associations (`X_AVM-DE_SignalStrength` 0-100; 60/35 are the 3/2-bar thresholds), and the guest count from WLAN 4 associations. Settings persist in NVS. Stickers cover the main Wi-Fi only and come as a PDF. Verified by the user: the guest toggle (SetEnable) and the PIN pad, including the wrong-PIN lock. Outage log: `app/eventlog.*`, up to 60 events in NVS, shown at Diagnose > Log (line down, internet not answering, DNS, router silent, screen Wi-Fi, router restart, reboot from the screen). The line mark uses the online monitor's usable maximum (`Newmax_ds/us`, 113/41), not Layer1 max (140); the router log shows a provider bitrate of 109.9/42.3. Brightness never goes below 10 %. The screensaver delay is the same day and night. Per-device internet block from the Devices page (`X_AVM-DE_HostFilter` by IP, behind the PIN): verified on the PC, which lost IPv4 and IPv6 within 3 s and got them back on unblock. The BOOT button in the app: short press shows the clock or wakes the screen, hold 3 s to restart, hold 10 s to clear settings and the log. RST and BOOT+RST still work at hardware level. Wi-Fi joins the strongest access point with the same SSID, and reconnects after 2 min below -80 dBm. The router counts as silent only after 3 failed polls in a row. When the screen's own link is the cause (off Wi-Fi, or below -78 dBm), Home says so in amber ("Weak Wi-Fi here", "Screen off Wi-Fi") instead of "Router not answering", and the log records it as its own event. At the desk spot the screen gets only -78 to -84 dBm from the router; the TL-WA850RE repeater (192.168.178.32) still broadcasts "Ejigbo Zone_EXT", so the screen could not use it. Later the same day the repeater was set to copy the main SSID: the boot scan sees both (repeater -31 dBm, router -76) and the screen joins the repeater, ping 10 ms. The stack's auto-reconnect gave up once when the repeater restarted, so `pollTask` now rejoins after 20 s off Wi-Fi. Printable manual and button labels: `docs/print/` (no secrets); network specifics live only in secrets.h.

## Open questions
- On the board: PCB revision (V1/V2, label inside the case), final rotation (1 or 3, by mounting), lowest usable backlight level, IMU interrupt wiring (V2 schematic: IMU INT1 and SD card-detect share expander pin 3 through R60, a 0R/NC option; check which is fitted).
- Router: PPP vs IP connection service on the final line, byte-rate fields with a live line, and the final line's behaviour after switch-over.
