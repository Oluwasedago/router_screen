# Architecture

```
 Internet ── Router ──(Wi-Fi, optionally via a repeater with the same SSID)── ESP32-S3 touch screen
              │  TR-064 over HTTP on the home network (port 49000)
              └─ online monitor, link rate, devices, uptime, Wi-Fi/guest, host filter, reconnect, reboot
```

The screen asks the router directly over the local network. No cloud service and no extra computer are needed. All network specifics (SSID, router address, login, PIN) come from `firmware/include/secrets.h`, which is git-ignored.

## Firmware (`firmware/app`, PlatformIO env `home`)

| File | Job |
|---|---|
| `main.cpp` | Display and touch setup, LVGL loop, BOOT button, serial commands (`demo`, `page`, `shot`), user actions with cooldowns, restart reason, loop watchdog |
| `status.cpp/.h` | Maps the network snapshot to the UI state: mood text, diagnose chain, devices, About rows and ratings, start-up checklist, outage conditions for the log |
| `settings.cpp/.h` | Settings in NVS (saved 3 s after the last change), factory reset |
| `lv_mem_psram.c` | LVGL's allocator: PSRAM first, so internal RAM stays free for Wi-Fi |
| `version.h` | Firmware version (About, boot line) |
| `net.cpp/.h` | Wi-Fi (strongest AP, weak-link re-pick, 20 s rejoin watchdog), the TR-064 poll task (core 0, every 2 s), the checks task (ping and DNS every 10 s), actions queue (reconnect, reboot, guest, block) |
| `ui.cpp/.h` | LVGL pages: Home, Devices (+ device page), Diagnose (+ log), Actions (+ guest, PIN pad), Settings (+ speed, about), screensaver |
| `histstore.cpp/.h` | Connection history (`model::History`) in PSRAM; the 24 h and 7 day rings saved to LittleFS (the 3.4 MB "spiffs" partition) once an hour and before a restart from the screen |
| `rtc.cpp/.h` | PCF85063 clock chip: sets the system clock at start when the chip holds a valid time (codec in `model/rtc_codec`, host-tested); set from NTP at most once a day, from the main loop (I2C is shared with touch) |
| `ota.cpp/.h` | Update over Wi-Fi: once Wi-Fi is up, a small web server on port 8032 takes `POST /update` (digest auth, `OTA_PASSWORD` from secrets.h; empty = off) and shows a full-screen progress page. `tools/ota_upload.ps1 <ip>` sends the build with curl, so the PC opens no inbound port. Rollback: a new firmware is confirmed only after it reaches the router (or runs 3 min); one that crashes before that is undone by the bootloader |
| `sound.cpp/.h` | Speaker chimes: ES8311 set up over I2C at start; I2S and the amplifier run only while a chime plays (task on core 1). When to chime: `model/chime` (host-tested), called from `status.cpp` |
| `eventlog.cpp/.h` | NVS storage and clock for the outage log; the rules are `model::OutageLog` |
| `demo.cpp/.h` | Anonymous demo scenes (serial `demo <scene>`, and the PC renderer in `tools/ui_render`) |
| `config.h` | Includes `secrets.h`, or the example file so CI builds |
| `lib/tr064` | Digest login and SOAP calls (portable C++, host-tested) |
| `lib/model` | Rate meter, mood engine with hysteresis, diagnose chain, screen-link and outage rules, `OutageLog` (debounce, flap merging, 60-event ring, save throttle) (portable C++, host-tested) |

The poll task writes a snapshot under a mutex; the UI loop reads it and rebuilds only what changed.

## Reliability
- Watchdogs: the framework's task watchdog covers core 0 (network tasks); `enableLoopWDT()` covers the UI loop on core 1. A hang of 5 s restarts the chip.
- Every start is logged with its reason (power on or RST, crash, watchdog, power dip, software restart) and shown in About screen.
- A refused router login is retried after 4 s, doubling to 60 s, not every 2 s.
- After a router restart the TR-064 services are discovered again.
- Outage log flash writes: a flap within 60 s reopens the same event, and the log is written at most once every 2 min (a new event after a quiet spell after 15 s). A line flapping all day costs at most ~720 small writes, not ~8,600.
- Cooldowns on actions: reconnect 60 s, reboot 2 min (and not while restarting), guest on/off 5 s, new guest password 10 s, block 3 s.
- Access point that leads nowhere (`model::ApHop`): the router silent for 60 s while the screen's own signal is good means the access point (a repeater) has lost its uplink. The screen joins another access point with the same name and avoids this one for 10 min; at most one hop per 5 min.
- History writes: one file of at most ~6.5 KB per hour (new file, then renamed over the old one, so a power cut keeps the previous hour). About 24 small writes a day on a 3.4 MB wear-levelled LittleFS partition.
- Memory: LVGL allocates from PSRAM (`app/lv_mem_psram.c`). With the C library its many small objects landed in internal RAM and left Wi-Fi without buffers (0 KB internal free, "could not send data: 12", 2026-12-13); after the change 60 KB stays free at the lowest point.

## Poll schedule

| Every | Reads |
|---|---|
| 2 s | DeviceInfo (uptime), WAN status, online monitor rate |
| 10 s | Ping the router (3 echoes), ping 1.1.1.1 (8.8.8.8 fallback, then a TCP 443 connect for networks that block ping), the same name through the router's DNS and through 1.1.1.1 (9.9.9.9 fallback) |
| 15 s | WLAN 1-4 state, associated stations (signal), guest count |
| 30 s | Host list |
| 120 s | Internet block state per device |

## Mood engine

Five faces (happy, meh, worried, down, rebooting). A mood changes only after 3 consecutive samples agree. Loss and jitter come from the last 5 min of echoes (30 rounds, judged after 10): loss of 2.5 % or jitter of 30 ms makes the mood meh, loss of 10 % worried ("Heavy packet loss"). Internet echoes count only in rounds where the router answered all of its own, so loss on this screen's Wi-Fi is shown as Wi-Fi-hop loss and not blamed on the line. The DNS model (`model::dnsState`) tells a failing router DNS (outside DNS works: restart the router) from upstream DNS trouble. The router's DNS decides the mood, because the house uses it. Failing DNS makes the mood worried ("Websites won't open") even when the ping is fine; lookups of 250 ms or more make it meh. The router counts as silent only after 3 failed polls in a row. When the screen's own Wi-Fi is the cause (off Wi-Fi, or below -78 dBm), Home shows "Weak Wi-Fi here" or "Screen off Wi-Fi" in amber instead of blaming the router.

## Speed

Live traffic from the router's online monitor (`X_AVM-DE_GetOnlineMonitor`), not a speed test. Full scale is the usable line rate the router reports (`Newmax_ds/us`). The bars are log-scale (0.1 Mbit/s to the line rate) so light use is visible.

## Power

Backlight levels by setting, auto-dim, a clock screensaver (dimmer at night), and a night window. The simulator's energy numbers are planning figures, not measurements.
