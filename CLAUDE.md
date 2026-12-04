# router_screen: project guide for Claude Code

A small ESP32-S3 touch screen that shows the real status of a home router. Read this first, then `docs/`.

## State
- Done: UI design + browser simulator (`simulator/index.html`, one HTML file, vanilla JS, example data only).
- Phase 1 in progress: mock router (`tools/mock_router`, Python, tests pass), read-only probe (`tools/router_probe.py`), TR-064 client (`firmware/lib/tr064`, with an ESP32 `ArduinoTransport`) and model layer (`firmware/lib/model`) in portable C++17 with host tests in `tests/host`. Host tests pass (zig c++ locally, g++ in CI), including against the mock. Both libraries compile for the ESP32-S3 (`firmware/lib/tr064/examples/basic`) but have not run on the board.
- Router: a FRITZ!Box 5690 Pro (FRITZ!OS 8.03) is on the desk, first setup done (2026-12-04), not yet the live internet router. The read-only probe ran as `screen-user`: 16 of 18 calls OK, guest Wi-Fi is WLANConfiguration 4, guest key readable (see `docs/router-tr064.md`). No write call tried yet.
- CI (`.github/workflows/tests.yml`): mock tests, host tests against the mock, and ESP32-S3 compile of the bring-up firmware and the libraries.
- Phase 2 in progress: `firmware/` builds a bring-up program (display test screen, touch dots, backlight strip, I2C scan, serial commands) using Waveshare's published pins (`firmware/include/board.h`, from their GitHub examples). It builds cleanly; it has NOT been flashed: no board connected yet.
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
1. Real-router check: done for reads (2026-12-04). Still open while the router is unused: guest key reset as `screen-user` and timing a TR-064 reboot (down/503/up). (PC Claude, ask the user first: both change the router)
2. PlatformIO project builds and flashes; display, touch, backlight in landscape (verify list in `docs/hardware.md`).
3. LVGL port of Home with fake data, then a PC simulator.
4. Wi-Fi + NTP + clock screensaver; then live data and the remaining pages.

## Open questions
- On the board: vendor pin map, PCB revision (V1/V2), rotation (1 or 3) and touch mapping, backlight smoothness, IMU interrupt wiring (check on arrival with the bring-up firmware).
- Router: PPP vs IP connection service on the final line, byte-rate fields with a live line, and whether the guest password can be reset over TR-064 (reading works).
