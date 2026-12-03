# Architecture

```
 Internet ── Router ──(Wi-Fi / LAN)── ESP32-S3 touch screen
              │  TR-064 over HTTP(S) on the home network
              └─ speed counters, link rate, devices, uptime, Wi-Fi/guest, reconnect, reboot
```

The screen asks the router directly over the local network. No cloud service and no extra computer are needed.

## Modules (firmware plan)

| Module | Job |
|---|---|
| `net` | Wi-Fi, NTP time, retry with back-off and jitter |
| `tr064` | Digest login and SOAP calls to the router |
| `model` | Turns raw counters into Mbit/s, mood and diagnose results |
| `ui` | LVGL screens: Home, Devices, Diagnose, Actions (guest), Settings |
| `power` | Backlight, auto-dim, clock screensaver, night window, polling rate |
| `input` | Touch, optional wake on knock (IMU) |

## Mood engine

Five faces (happy, meh, worried, down, rebooting). A mood changes only after 3 consecutive samples agree.

## Gauge scale

Auto: the scale is the nearest "nice" ceiling above max(router-reported line rate, highest rate seen). Manual: the plan chosen in Settings. Rates are live traffic from the router's byte counters, not a speed test.

## Power

Active, clock screensaver and off states, each with its own backlight level, CPU frequency and polling interval. The simulator's energy numbers are planning figures, not measurements.
