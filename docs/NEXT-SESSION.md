# Next session: read this first

Written 2026-12-16 by Cloud Claude from the owner's messages and a read of `origin/main` (`dd1cab5`). Nothing here was run on the board. Anything about the board or router is marked **observed by owner**, **read in code**, **assumed** or **to verify**. When an item is done, tick it here and move its result into `CLAUDE.md` or `docs/`. Delete this file's sections once they are all done.

No secrets or network details are in this file on purpose.

## Status 2026-12-16 evening (PC Claude, v0.5 on the board)
- Done (sections 1A, 1B code, 2, 3 counters): `model::TouchWatch` + `app/touchguard` (counters, bus and chip reset, `TouchRecovered` event), `touchdiag`, `netload`, `logdump` serial commands, `/log` `/diag` `/hist` pages on the update server, Touch and Router load rows in About, start-up page "Developed by [S] Oluwasedago" (owner changed "Designed" to "Developed", logo small in front of the name).
- Observed results are in `CLAUDE.md` under "Findings 2026-12-16".
- Still open: touch recovery not yet seen on the board; PCB revision; router CPU with the screen on and off (owner, web UI); trim `screen-user` rights (web UI, owner types the password); WireGuard status in the web UI; the repeater problem; the 3 KB heap dip and one watchdog restart.

## 1. Screen sometimes ignores touch (hang)

**Observed by owner (2026-12-16):** now and then the screen stops reacting to touches, anywhere. **Things on screen keep moving** (live data and animations carry on). Only a power off and on brings touch back.

**What that tells us**
- The UI loop and the display are alive. A frozen loop would be restarted by the 5 s loop watchdog (`enableLoopWDT()` in `app/main.cpp`), and the picture would stop moving. So a loop stall, a display crash and a power dip are now **unlikely**.
- The fault is on the **touch path**: FT6336 chip, the I²C bus, or the way the firmware reads them. Not yet confirmed which.

**Read in code (`firmware/src/hw.cpp` `touchRead`, `firmware/app/main.cpp` `readTouch`)**
| Weakness | Effect |
|---|---|
| `touchRead` returns `false` on any I²C error and `readTouch` treats that as "finger lifted" | A dead chip or stuck bus looks like "nobody is touching"; no error is counted, shown or logged |
| No bus recovery: no `Wire` timeout, no re-init, no clock pulses to free a stuck SDA line | A bus lock-up stays until power-off |
| No touch-chip reset at run time (reset line is on the I/O expander, `docs/hardware.md`: expander pin 1; **documented for V2, PCB revision not yet read**) | A confused chip is never reset |
| No "stuck press" timeout: if the chip reports a touch that never ends, LVGL sees one endless press | New taps are never recognised |
| Checked and ruled out: all `Wire` users run in the loop task, so no multi-task I²C collisions; the network mutex is only held briefly | |

**Task A: make it observable (do first, small)**
- [x] In `hw`, split "I²C error" from "no touch". Keep counters: total reads, errors, consecutive errors, longest press, last error time.
- [x] Serial command `touchdiag` printing those counters and the raw FT6336 status bytes.
- [x] Show the counters in the About screen (extend the existing health ratings, do not add a new page).
- [x] Host-test any decision logic you can put in `lib/model` (thresholds, state machine), as for `OutageLog`.

**Task B: recover by itself (after A, needs the board)**
- [x] On N consecutive I²C errors, or a press held for over about 20 s: re-init the bus (`Wire.end()`, up to 9 SCL pulses on the SCL pin, `Wire.begin()`), re-test with `touchBegin()`.
- [x] If still failing: pulse the touch reset via the expander, wait for the chip to boot, re-test.
- [x] Set `Wire.setTimeOut()` so one stuck transaction cannot block the loop.
- [x] Log each recovery as a new event type in `eventlog` ("touch recovered"). Throttle so a flapping chip cannot write flash in a loop (ground rule).
- [x] Respect the **screen-saver rule**: a recovery must not wake the screen or move the backlight.

**Verify on the board (PC Claude only)**
- [ ] Confirm the reset line really is expander pin 1 on this board (read the PCB revision label inside the case first; it is still an open question).
- [ ] Provoke the fault if possible (ESD-free ways: hold SDA low with a jumper for a second; unplug and replug USB) and confirm recovery and the log entry.
- [ ] Leave the screen running for a day or more with `touchdiag` counters visible, and record the error count.

**Owner: when it hangs again, please note**
1. Does a short press of the BOOT button still wake it or show the clock? (Yes means the loop is alive.)
2. Does the screen show the firmware version in About, and which one?
3. After power-on, what is in Diagnose > Log?

## 2. Start-up page branding

**Request (owner):** the start-up page currently shows only "Router screen" and the start-up checks. It should also say **"Developed by Oluwasedago"** (first asked as "Designed by") and show the owner's **S logo**.

**Where:** the start-up checklist is drawn while `g_st.starting` is set (`app/main.cpp`; UI in `app/ui.cpp`).

**The logo file is missing.** Cloud Claude could not find a real image:
- The Drive doc "Oluwasedago Logo" (owner's account, last edited 2026-01-08) holds only **text descriptions / AI prompts**, no image. Its "Icon Detail" entry describes a geometric S made of two intersecting diagonal strokes in royal blue `#4169E1`, outlined (inline) strokes, chamfered corners. That is a description, not an asset. Do **not** redraw it from the text and call it the logo.
- Nothing in this repo.
- [x] Ask the owner for the S logo file (SVG preferred, otherwise a PNG of at least 256 px with transparent background). Put it in `assets/brand/` (new folder), not under `firmware/`.

**Licence question to settle with the owner:** the repo is MIT. A personal or foundation logo is usually not meant to be reusable by everyone. Suggestion: add `assets/brand/README.md` saying the logo is **not** covered by the MIT licence (all rights reserved), and make forks replace it. Owner to confirm.

**Implementation notes**
- [x] Convert to an LVGL image about 56–72 px tall (`lv_img_conv` or LVGL's `LVGLImage.py`). Prefer an alpha-only mask (A8) so it can be tinted from the theme token, which works in both the light and dark themes.
- [x] Layout: logo plus "Designed by Oluwasedago" in the caption size (12 px minimum), below or beside the title; keep the checklist readable on 480×320.
- [x] Check with `python tools/ui_render/build.py` in both themes (and the saver-always-dark setting). Flash size is to be checked.
- [x] Publish only demo-mode images.

## 3. Is the Diagnose page's pinging too much?

**Short answer: no. It is far too small to disturb traffic, and it does not depend on the Diagnose page.** All figures are **estimates from the code**, not measurements.

**Read in code (`firmware/app/net.cpp`)**
- A background task runs a check cycle every **10 s whatever page is open** (`kChecksEveryMs`). "Run again" on Diagnose only triggers one extra cycle.
- Per cycle: 3 echoes to the router, 3 to `1.1.1.1` (3 more to `8.8.8.8` only if those fail), plus 2 small raw DNS queries.
- Separately, the TR-064 poll talks to the router every **2 s**, and every request opens a **new TCP connection** (`Connection: close`, `tr064_http.cpp`).

| Source | Calls | Rough load (estimate) | Share of the 113/41 Mbit/s line |
|---|---|---|---|
| Ping and DNS checks | about 6 echoes plus 2 DNS per 10 s, assuming the ESP-IDF default 64-byte payload | about 1.4 kB per 10 s, about 1 kbit/s | well under 0.01 % |
| TR-064 poll every 2 s | 3 calls (device info, WAN status, online rate), each a new connection | about 2 kB/s, about 20 kbit/s, about 1.5 new connections per second | about 0.02 to 0.05 % |
| Slower TR-064 reads | WLAN every 15 s, link every 30 s, host list every 30 s (one call per host), guest password every 60 s, block states every 120 s | short bursts of up to about 20 calls | negligible on average |

**Conclusion:** bandwidth is not the concern. The only thing worth checking is the **router's CPU** with roughly 1.5 TR-064 connections per second plus digest authentication, and the **screen's weak Wi-Fi link** (about -78 to -84 dBm directly, much better via the repeater) causing retries. Neither is measured.

**Tasks**
- [x] Add counters (TR-064 calls, bytes, failures; echoes sent, lost) to the About screen and `touchdiag`-style serial output, so the load is measured, not guessed.
- [ ] Measure the router: note the FRITZ!Box CPU or system load with the screen on and off for a few minutes. **To verify:** where the FRITZ!Box shows this (menu path not checked).
- [ ] Possible reductions if the router load is noticeable, none urgent: reuse the TCP connection or combine calls, poll every 3 to 5 s while the saver is on, skip the host list while the saver is on.

## 4. Router VPN: where are we?

**Known from the owner's notes and chats (not seen on the router):**
- Plan: **WireGuard remote access on the FRITZ!Box**, then optionally a small VPN router behind it with a separate "Home-VPN" Wi-Fi; the normal Wi-Fi stays without VPN.
- Also planned with it: NextDNS over DNS-over-TLS on the FRITZ!Box, and a NextDNS profile on the wife's phone.
- The FRITZ!Box 5690 Pro has been the live router since 2026-12-12. An earlier chat quoted the datasheet as listing WireGuard and IPSec (not re-checked here).
- **No record anywhere** (repo, notes, chats) that any of it has been configured. **Status: planned, not started, as far as the records show.** Owner to confirm.

**Not in the screen firmware.** The screen does not read VPN state today. If wanted later, it would need a new TR-064 read (to verify that the 5690 Pro exposes it).

**Next steps (a PC session with Chrome, or the owner, on the router's web interface; Cloud Claude cannot reach the LAN)**
- [ ] Decide order: DNS filtering first (simplest, covers all devices) or WireGuard first.
- [x] Check the router's firmware version and that WireGuard is offered (menu path not checked).
- [ ] Keep keys and configs out of the repo and out of chat logs.
- [ ] Re-check that the status screen still works after each change (TR-064 user, DNS check, device list).

## Standing rules (from `CLAUDE.md`, repeated because they bite here)
- Hardware and router facts are only confirmed by a PC session that observed them.
- Protect the flash: no NVS writes in loops; throttle new log events.
- Match `docs/ui-spec.md`; check UI changes with `tools/ui_render`; publish demo images only.
