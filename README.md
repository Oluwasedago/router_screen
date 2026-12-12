# router_screen

Your own personal router screen: a small ESP32-S3 touch display that sits beside your home router and shows what is really going on.

> **Status: running on the board.** The firmware (`firmware/app`, env `home`) runs on a Waveshare ESP32-S3-Touch-LCD-3.5-C with live data from a FRITZ!Box 5690 Pro over Wi-Fi. Other FRITZ!Box models and other TR-064 routers are untested.

![Home screen in the browser simulator (original design)](media/home.png)

## What it does

- **Status first:** a large mood face and title (All good, A bit slow, No internet, Router not answering, Rebooting), with ping, device count and Wi-Fi radios. If the screen's own Wi-Fi is the problem, it says so instead of blaming the router.
- **Live speed:** download and upload bars from the router's own rate (FRITZ!Box online monitor), log-scale, full bar = the usable line rate. This is live traffic, not a speed test.
- **Diagnose:** a chain (this screen, router, line, internet, DNS) with ping and DNS checks every 10 s, plus an outage log kept across restarts.
- **Devices:** everything connected, with Wi-Fi signal bars; block or allow one device's internet (PIN).
- **Guest Wi-Fi:** on/off, a new password, and a scan-to-join QR code.
- **Actions:** reconnect the line, reboot the router (PIN).
- **Clock screensaver** with the mood face, auto-dim, night window, settings kept in flash.

## Repository layout

| Path | What |
|---|---|
| `simulator/index.html` | The whole UI and power logic as one HTML file. Open it in a browser. |
| `firmware/` | ESP32-S3 firmware (PlatformIO). `app/` is the screen (env `home`); `lib/tr064` (router client) and `lib/model` (rates, mood, diagnose) are portable C++; `src/` is a bring-up program for the display, touch and backlight. |
| `tools/mock_router/` | Mock TR-064 router for development: five scenarios, digest auth, made-up data. |
| `tools/router_probe.py` | Read-only check of a real router's TR-064 services and actions. |
| `tests/host/` | PC tests for the C++ libraries, including against the mock. |
| `docs/` | Architecture, UI spec, hardware notes, router (TR-064) notes, roadmap; `docs/print/` manual and button labels. |
| `tools/make_stickers.py` | Prints Wi-Fi stickers (with QR) from live router values, to a folder outside the repo. |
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
