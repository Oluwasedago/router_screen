# router_screen

Your own personal router screen: a small ESP32-S3 touch display that sits beside your home router and shows what is really going on.

> **Status: running on the board.** The firmware (`firmware/app`, env `home`) runs on a Waveshare ESP32-S3-Touch-LCD-3.5-C with live data from a FRITZ!Box 5690 Pro over Wi-Fi. Other FRITZ!Box models and other TR-064 routers are untested.

![Home screen](media/home.png)

## What it will do

- **Live speed:** two arc gauges (download, upload) from the router's own traffic counters. The scale follows the line rate the router reports (auto) or the plan you pick (manual). This is live traffic, not a speed test.
- **Mood faces:** happy, meh, worried, down, rebooting, with hysteresis so it does not flicker.
- **Diagnose:** a chain (this screen, router, line, internet, DNS) that shows where the break is.
- **Devices:** up to 14 at a glance, with paging.
- **Guest Wi-Fi:** name, password and a scan-to-join QR code; hold a button to set a new password and disconnect every guest.
- **Power management:** auto-dim, clock screensaver with the connection smiley, night window, wake on knock or alert, adjustable polling.
- **Actions:** reconnect, reboot (hold to confirm).

## Repository layout

| Path | What |
|---|---|
| `simulator/index.html` | The whole UI and power logic as one HTML file. Open it in a browser. |
| `firmware/` | ESP32-S3 firmware (PlatformIO). `lib/tr064` (router client) and `lib/model` (rates, mood, scale, diagnose) are portable C++; `src/` is a bring-up program for the display, touch and backlight. |
| `tools/mock_router/` | Mock TR-064 router for development: five scenarios, digest auth, made-up data. |
| `tools/router_probe.py` | Read-only check of a real router's TR-064 services and actions. |
| `tests/host/` | PC tests for the C++ libraries, including against the mock. |
| `docs/` | Architecture, UI spec, hardware notes, router (TR-064) notes, verify-on-arrival checklist, roadmap. |
| `CLAUDE.md` | Project guide for Claude Code: state, rules, next work. |
| `media/` | Screenshots and a 30-second demo video. |

## Try the simulator

Open `simulator/index.html` in any modern browser. The controls let you switch line types, simulate faults, knock on the wall, skip time and see the energy estimate. All data in it is made-up example data.

## Set it up for your own network

Nothing about your network is in the code. Everything specific lives in one ignored file.

1. Copy `firmware/include/secrets.example.h` to `firmware/include/secrets.h` and fill in:
   - `WIFI_SSID` / `WIFI_PASSWORD`: the Wi-Fi the screen joins (2.4 GHz). If you have a repeater, give it the same name and password; the screen picks the strongest one.
   - `ROUTER_HOST`: the router's address (FRITZ!Box: `192.168.178.1`).
   - `ROUTER_USER` / `ROUTER_PASS`: a router user for the screen. On a FRITZ!Box: System > FRITZ!Box Users, add a user with the "FRITZ!Box settings" right, and allow access from the home network (Home Network > Network > Network Settings > "Allow access for applications", TR-064).
   - `REBOOT_PIN`: digits needed on the screen to reboot the router or block a device. Leave empty to disable reboot.
2. Build and flash with PlatformIO (on Windows from PowerShell, not Git Bash):
   `pio run -e home -t upload --upload-port COM4` (use your own port).
3. If the Wi-Fi name or password changes later, edit `secrets.h` and flash again. Nothing else changes.

Printable manual and button labels: [docs/print/](docs/print/) (open in a browser, print to PDF).

## Hardware

- Waveshare ESP32-S3-Touch-LCD-3.5 (3.5", 480×320 capacitive touch, landscape).
- A router that exposes TR-064 (tested on a FRITZ!Box 5690 Pro, FRITZ!OS 8.03).

Details and open questions are in [docs/hardware.md](docs/hardware.md).

## Roadmap

See [docs/roadmap.md](docs/roadmap.md).

## Contributing

Issues and pull requests are welcome. Please keep example data anonymous and never commit router passwords or Wi-Fi keys. Copy `firmware/include/secrets.example.h` to `secrets.h` (ignored by git) and fill it in locally.

## Licence

MIT. See [LICENSE](LICENSE).
