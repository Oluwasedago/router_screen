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
| `main.cpp` | Display and touch setup, LVGL loop, maps the network snapshot to the UI state (mood, diagnose, devices, log), settings in NVS, BOOT button, serial commands (`demo`, `page`, `shot`) |
| `net.cpp/.h` | Wi-Fi (strongest AP, weak-link re-pick, 20 s rejoin watchdog), the TR-064 poll task (core 0, every 2 s), the checks task (ping and DNS every 10 s), actions queue (reconnect, reboot, guest, block) |
| `ui.cpp/.h` | LVGL pages: Home, Devices (+ device page), Diagnose (+ log), Actions (+ guest, PIN pad), Settings (+ speed, about), screensaver |
| `eventlog.cpp/.h` | Debounced outage log, up to 60 events in NVS |
| `demo.cpp/.h` | Anonymous demo scenes (serial `demo <scene>`, and the PC renderer in `tools/ui_render`) |
| `config.h` | Includes `secrets.h`, or the example file so CI builds |
| `lib/tr064` | Digest login and SOAP calls (portable C++, host-tested) |
| `lib/model` | Rate meter, mood engine with hysteresis, diagnose chain (portable C++, host-tested) |

The poll task writes a snapshot under a mutex; the UI loop reads it and rebuilds only what changed.

## Poll schedule

| Every | Reads |
|---|---|
| 2 s | DeviceInfo (uptime), WAN status, online monitor rate |
| 10 s | Ping 1.1.1.1 (8.8.8.8 fallback), raw DNS query to the router's DNS |
| 15 s | WLAN 1-4 state, associated stations (signal), guest count |
| 30 s | Host list |
| 120 s | Internet block state per device |

## Mood engine

Five faces (happy, meh, worried, down, rebooting). A mood changes only after 3 consecutive samples agree. The router counts as silent only after 3 failed polls in a row. When the screen's own Wi-Fi is the cause (off Wi-Fi, or below -78 dBm), Home shows "Weak Wi-Fi here" or "Screen off Wi-Fi" in amber instead of blaming the router.

## Speed

Live traffic from the router's online monitor (`X_AVM-DE_GetOnlineMonitor`), not a speed test. Full scale is the usable line rate the router reports (`Newmax_ds/us`). The bars are log-scale (0.1 Mbit/s to the line rate) so light use is visible.

## Power

Backlight levels by setting, auto-dim, a clock screensaver (dimmer at night), and a night window. The simulator's energy numbers are planning figures, not measurements.
