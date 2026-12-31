# router_screen: project guide for Claude Code

**At the start of every session, read `docs/NEXT-SESSION.md` first.** It lists the open tasks and findings the owner wants handled next (touch hangs, start-up page branding, ping load, VPN status). Tick items off there and move lasting facts into this file.

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design prototype in the browser (`simulator/index.html`, example data only). The firmware has moved on from it; the real UI is rendered on the PC by `tools/ui_render` (demo data from `firmware/app/demo.cpp`), which also makes the README screenshots.
- Done: mock router (`tools/mock_router`), read-only probe (`tools/router_probe.py`), TR-064 client (`firmware/lib/tr064`) and model layer (`firmware/lib/model`) in portable C++17 with host tests in `tests/host` (zig c++ locally, g++ in CI), including against the mock.
- Router: FRITZ!Box 5690 Pro (FRITZ!OS 8.51 since an automatic update on 2026-12-15 02:05; auto-update mode "all", readable and settable over TR-064 `UserInterface:1 X_AVM-DE_GetInfo/SetConfig`, no install-time setting there), live internet router since 2026-12-12 (DSL, usable 113/41 Mbit/s). TL-WA850RE repeater (2.4 GHz) copies the main SSID. Details in `docs/router-tr064.md`.
- Board: Waveshare ESP32-S3-Touch-LCD-3.5-C (cased, 480×320 landscape, rotation 1, touch map 5, SPI mode 0) on COM4. The screen app (`firmware/app`, env `home`) runs on it with live data (2026-12-12, PC Claude). The bring-up program (`firmware/src`) stays for hardware checks.
- CI (`.github/workflows/tests.yml`): mock tests, host tests against the mock, ESP32-S3 builds.
- Build on Windows from PowerShell, not Git Bash: pioarduino's tool installer refuses MSys/Mingw shells. `pio run -e home -t upload --upload-port COM4`.
- Network specifics (SSID, router, login, PIN) live only in the git-ignored `firmware/include/secrets.h`; `app/config.h` falls back to `secrets.example.h` so CI builds.

## Ground rules
- Never present unverified hardware or router facts as confirmed. Items in `docs/hardware.md` and `docs/router-tr064.md` are expected, not verified, until tested.
- No secrets in git. Real values go in `firmware/include/secrets.h` (ignored). Keep example data anonymous.
- The gauges show live traffic from router counters, not a speed test (the ESP32 cannot saturate a fast line).
- Protect the flash: no NVS or flash writes in a loop or on every sample; throttle and batch (see `model::OutageLog`).
- Match the UI to `docs/ui-spec.md`. Check UI changes with `python tools/ui_render/build.py` (no board needed) before flashing; publish only demo-mode images, never live ones (real names and addresses).

## Working across Claude sessions
Two kinds of Claude work on this repo. Before starting, each one fetches, checks open PRs and branches on GitHub, and does not redo work that exists there. PR #1 was the same Phase 1 work done twice because local commits had not been pushed.

| PC Claude (Claude Code on the user's Windows PC, optionally with Claude in Chrome) | Cloud Claude (claude.ai / Claude Code on the web) |
|---|---|
| Anything on the home network: router probe, router web UI and settings | Code and docs that the PC tests and the mock can check |
| The board: flashing, serial monitor, the `docs/hardware.md` checklist | LVGL screens checked with `tools/ui_render`, refactors, new tests |
| Browser tasks (needs `claude --chrome`) | Reviewing PRs and CI results |
| Windows builds (PlatformIO from PowerShell) | No LAN, no USB, no ESP32 toolchain; relies on CI for board builds |

Rules:
- **GitHub is the single source of truth.** Work is not handed over until it is pushed (with the user's OK). One session at a time owns a branch; the other works from a fresh branch off the latest one.
- **Say when to switch.** If the next step needs the router, the board, the browser or the PC's network, the cloud session stops and says, as its first line, "Switch to PC Claude: <reason>". If the next step is pure code and the PC is not needed, the PC session may suggest the cloud. The PC session suggests `claude --chrome` when it needs the browser.
- **Leave a handover.** Before a switch, write: what is done and verified, what is only assumed, the exact next steps, and anything the user must undo later. For the cloud, put it in the PR description. For another PC session, use `HANDOVER.md` in the repo root. That file is git-ignored because it may hold local network details.
- **Hardware and router facts are only confirmed by a PC session that observed them.** A cloud session marks such facts as documented or assumed.

## Next work (in order)
1. Real-router check: done (2026-12-04). Reboot takes ~72 s and shows HTTP 404 while booting. Still open: PPP or IP service on the final line.
2. Board bring-up: done (2026-12-12). Still open: USB-C side (rotation 1 or 3), PCB revision, IMU interrupt, RTC across a power cut (keeps time across a restart), idle current. Audio verified 2026-12-13.
3. LVGL UI: all pages run on the board. `tools/ui_render` renders them on the PC (also in CI); `tools/screen_shot.py` grabs the same frames from the board (verified 2026-12-13, identical apart from the clock). Next: an interactive PC simulator.
4. Wi-Fi + live data: done and verified on the board (2026-12-12). What is in, and how it was checked:
   - Polls TR-064 every 2 s as `screen-user` (`app/net.cpp`, task on core 0). Speed from `X_AVM-DE_GetOnlineMonitor` (the 5690 Pro refreshes byte totals only every ~5 s); full scale is its usable max (`Newmax_ds/us`, 113/41), not Layer1 max (140).
   - Home is status-first (mood card) with log-scale speed bars. Long titles step down a font size.
   - Ping (1.1.1.1, then 8.8.8.8) and a raw DNS query to the router's DNS every 10 s in their own task: 7-11 ms on the board.
   - Devices: signal bars from WLAN 1-3 associations (`X_AVM-DE_SignalStrength`, 60/35 = 3/2 bars), guest count from WLAN 4. Per-device internet block via `X_AVM-DE_HostFilter` behind the PIN; verified on the PC (IPv4 and IPv6 cut within 3 s, restored on unblock).
   - Reboot and block need the PIN pad (`REBOOT_PIN`; empty disables reboot; 3 wrong tries lock it). User-verified: PIN pad and lock, guest toggle.
   - Outage log `app/eventlog.*`: up to 60 events in NVS, Diagnose > Log. Types: line down, internet, DNS, router silent, screen Wi-Fi lost, screen Wi-Fi weak, router restart, reboot from screen, screen restart (with reason), internet reconnected, heavy packet loss. Rules in `model::OutageLog` (host-tested).
   - Wi-Fi: joins the strongest AP with the SSID; re-picks after 2 min below -80 dBm; rejoins after 20 s off Wi-Fi (the stack's own reconnect gave up once when the repeater restarted). The router counts as silent only after 3 failed polls; a weak or lost screen link shows amber "Weak Wi-Fi here" / "Screen off Wi-Fi". On the desk: -78 to -84 dBm from the router, -31 dBm via the repeater.
   - Settings persist in NVS. Brightness never below 10 %. Saver: Lato clock 168 px with the mood face, backlight max 25 % day / 12 % night, delay the same day and night.
   - BOOT button: short = clock/wake, 3 s = restart, 10 s = factory reset (settings, log and history). Coded, not yet pressed by the user.
   - `tools/make_stickers.py` prints main Wi-Fi stickers (PDF, outside the repo). `docs/print/` has the manual and the button labels.
5. Upgrade plan from the 2026-12-13 audit, approved by the user, in `docs/roadmap.md`: Phase 0 reliability and safety runs on the board (v0.4, 2026-12-13: loop watchdog, restart reasons, flap-merged and throttled log writes, DNS in the mood, login backoff, hold-to-confirm and cooldowns, QR quiet zone, LVGL in PSRAM, access-point hop, start-up checklist, health ratings in About screen). The access-point hop is coded but not yet seen live. Phase 1 monitoring (branch `phase1-monitoring`): loss, jitter, router ping, DNS model, reconnect events, history (30 min / 24 h / 7 days), RTC, sound alerts (speaker heard by the user; levels Off/Low/Medium/High, quiet 22-07), firmware update over Wi-Fi (`tools/ota_upload.ps1 <ip>`, `OTA_PASSWORD` in secrets.h, rollback until the new firmware reaches the router). Next: the Phase 2 redesign from `docs/design/ui-refresh/` (branch `design/ui-refresh-v1`, approved 2026-12-13 with fixes: device rows just say away, a blocked-device style, saver always dark, What-to-do text from the DNS state, Wi-Fi tile as rating plus dBm, amber #E9C46A for meh). Phase 2 redesign merged 2026-12-14 (branch `phase2-redesign`): Inter and Lucide, rail with icon plus name, light by day and dark at night ("Always dark" off by default), animated Diagnose chain, 12-row Devices list with icons guessed from host names (`model::guessKind`, host-tested), saver clock Inter SemiBold 168 with a 92 px face. Keep the left rail. Only this FRITZ!Box: no multi-router work.

## Findings 2026-12-16 (PC Claude, observed unless marked)
- Internet drops are DSL sync losses ("DSL not responding"), 83-94 s each, then about 5 min of loss on the screen: 14.12 03:14, 15:58, 18:20; 15.12 03:00; 16.12 03:08, 17:45; plus the update reboot 15.12 02:04. Line itself is good (sync 114/37, SNR margin 16/10 dB, low CRC). Cause not known (cabling, impulse noise or provider: assumed).
- The screen's own load, measured by v0.5 counters (`netload`): TR-064 2-2.5 requests/s, about 32-40 kbit/s; pings and DNS about 0.7 kbit/s; about 0.1 % of the upload. LAN traffic cannot cause DSL sync loss. Router CPU not measured (no TR-064 read).
- The TL-WA850RE repeater: joined to it at -53 dBm the screen lost 80 % of router pings and 14 of 16 DNS lookups; on the FRITZ!Box AP at -80 dBm everything worked. The router sees the repeater's uplink as fine (signal 57, 144 Mbit/s). Whether other clients suffer: assumed.
- Free heap normally 64-90 KB (about 104 KB from v0.6); once fell to 3 KB during that repeater trouble (cause unknown).
- Watchdog restarts about 25 s after USB flashes (19:18, 20:34, 20:44): the core dump (flash partition `coredump`, ELF format; read with esptool `read_flash 0xFF0000 0x10000`, decode with `esp_coredump` and the matching ELF) showed loopTask stuck in `HWCDC::write` from the status line: the PC kept the port open without reading. Fixed in v0.6 with `Serial.setTxTimeoutMs(5)`; none in the 2 min after that flash. Two "restarted after a crash" at 19:35 and 19:36 (v0.5, during Wi-Fi trouble) are not explained: their dump was overwritten.
- `screen-user` rights: only "FRITZ!Box Settings" is needed; FRITZ!OS 8.51 forces Phone and Smart Home on (greyed out) for any user with it, so the current set is already the smallest (checked in the web UI by a Chrome session, 2026-12-16). NAS, VPN, internet access off. Remote access, MyFRITZ, DDNS off; WireGuard not visible over TR-064.
- Router updates (v0.6): the router's auto-update mode is "notify" since 2026-12-16 (set from the screen, `rupd ask`; read back by board and PC). `X_AVM-DE_SetConfig` accepts only "notify", "important", "all"; "check" and "off" give fault 402. The screen asks the router to look once a day, reads every 6 h, shows a strip on Actions, chimes hourly (not 22-07), and installs an approved version at 03:00-03:29 (`model::updateStep`) or at once. Not yet seen: a real update offer.
- Access-point hop (v0.6): `model::ApHop` now judges the share of failed router calls over 60 s (>= 60 %, >= 8 calls), not only full silence, and avoids a failing access point 10 min, doubling on repeats up to 8 h; the weak-signal re-pick pauses while one is avoided. Hops are logged ("Screen left a Wi-Fi point..."). The repeater worked again at 20:37 (pings 10-34 ms), so its trouble comes and goes.
- Build size: from this change the local `home` build dropped Matter, BLE and mDNS objects from the framework that the app never calls (image 2.18 MB -> 1.79 MB, static RAM 73 -> 55 KB, free heap about 64 -> 104 KB). Why the linker pulls them in one build and not the other is not understood.
- Touch diagnostics (v0.5): 0 I2C errors in the first reads; self-recovery coded and host-tested, not yet triggered on the board.

## Findings 2026-12-31 (PC Claude, observed unless marked)
- The router-update flow ran for real: the owner approved FRITZ!OS 8.55 on the screen and it installed as it should (owner report). Router now on 279.08.55.
- DSL sync losses continue with the repeater off (since 22.12): 9 between 22.12 and 30.12, four of them 03:00-03:20 on 25-28.12 nights in a row; the old Speedport showed the same pattern in October. Line values stay very good (attenuation 9/8 dB, margin 15 dB, attainable 141/50 Mbit/s, CRC 303 and SES 31 in 10 days), and errors do not build up before a drop. Cause outside the flat is assumed, not proven; Telekom says no drops recorded. The owner swapped the wall-to-router DSL cable on 31.12.
- A FRITZ!Box returns its whole event log (13.6 KB for 10 days) in every `DeviceInfo GetInfo` reply. Up to v0.6 the screen called it every 2 s, which was most of its TR-064 traffic. From v0.7 GetInfo runs every 30 s (and every poll while the router reboots); the 2 s check is the WAN status call.
- v0.7: the screen copies DSL drops from that log into NVS (`model::DslLog`, 120 entries, written only when a drop is new), shows them under History > Drops by hour of day, and serves them at `http://<screen IP>:8032/` (`/dsl.csv`).
- v0.7.1: `/`, `/dsl.csv`, `/log` and `/hist` need no login, so the family dashboard can link to them (owner decision). `/update` and `/diag` keep it. The Arduino web server keeps one digest nonce for all clients, so a second visitor cancels a login somebody is typing (read in code).

## Open questions
- On the board: PCB revision (V1/V2, label inside the case), final rotation (1 or 3, by mounting), lowest usable backlight level, IMU interrupt wiring (V2 schematic: IMU INT1 and SD card-detect share expander pin 3 through R60, a 0R/NC option; check which is fitted).
- Router: PPP vs IP connection service on the final line; online-monitor rate not yet compared against a measured transfer.
- Buttons: BOOT holds and PWR behaviour not yet tried by the user; exact button positions on the case.
