# router_screen

Your own personal router screen: a small ESP32-S3 touch display that sits beside your home router and shows what is really going on.

> **Status: running on the board.** The firmware (`firmware/app`, env `home`) runs on a Waveshare ESP32-S3-Touch-LCD-3.5-C with live data from a FRITZ!Box 5690 Pro over Wi-Fi. Other FRITZ!Box models and other TR-064 routers are untested.

![Home screen](media/home.png)

| Devices | Diagnose | Guest Wi-Fi |
|---|---|---|
| ![Devices](media/devices.png) | ![Diagnose](media/diagnose.png) | ![Guest Wi-Fi](media/guest.png) |
| **Outage log** | **Actions** | **Clock screensaver** |
| ![Outage log](media/log.png) | ![Actions](media/actions.png) | ![Screensaver](media/saver.png) |

The six moods: all good, a bit slow, no internet, weak Wi-Fi at the screen, router not answering, rebooting.

![Moods](media/moods.png)

Video (36 s, original synthesised music): [media/demo.mp4](media/demo.mp4). Screenshots and video are rendered from the real firmware UI code with made-up demo data (`tools/ui_render`).

## What it does

- **Status first:** a large mood face and title (All good, A bit slow, No internet, Router not answering, Rebooting), with ping, device count and Wi-Fi radios. If the screen's own Wi-Fi is the problem, it says so instead of blaming the router.
- **Live speed:** download and upload bars from the router's own rate (FRITZ!Box online monitor), log-scale, full bar = the usable line rate. This is live traffic, not a speed test.
- **Diagnose:** a chain (this screen, router, line, internet, DNS) with ping, packet loss, jitter and DNS checks every 10 s (router DNS against an outside resolver), plus an outage log kept across restarts.
- **History:** ping, outages and traffic over 30 minutes, 24 hours and 7 days (the week survives restarts).
- **Sound alerts:** one chime when the internet has been out for 30 s, a softer one when it is back; Off / Low / Medium / High, silent 22:00-07:00.
- **Clock chip:** log times stay right after a restart even while the internet is down.
- **Updates over Wi-Fi** with a progress screen; a new version that fails to start is rolled back.
- **Devices:** everything connected, with Wi-Fi signal bars; block or allow one device's internet (PIN).
- **Guest Wi-Fi:** on/off, a new password, and a scan-to-join QR code.
- **Actions:** reconnect the line, reboot the router (PIN).
- **Clock screensaver** with the mood face, auto-dim, night window, settings kept in flash.

## Repository layout

| Path | What |
|---|---|
| `simulator/index.html` | The original design prototype (browser, one HTML file). The firmware has moved on from it. |
| `firmware/` | ESP32-S3 firmware (PlatformIO). `app/` is the screen (env `home`); `lib/tr064` (router client) and `lib/model` (rates, mood, diagnose) are portable C++; `src/` is a bring-up program for the display, touch and backlight. |
| `tools/mock_router/` | Mock TR-064 router for development: five scenarios, digest auth, made-up data. |
| `tools/router_probe.py` | Read-only check of a real router's TR-064 services and actions. |
| `tests/host/` | PC tests for the C++ libraries, including against the mock. |
| `docs/` | Architecture, UI spec, hardware notes, router (TR-064) notes, roadmap; `docs/print/` manual and button labels. |
| `tools/make_stickers.py` | Prints Wi-Fi stickers (with QR) from live router values, to a folder outside the repo. |
| `CLAUDE.md` | Project guide for Claude Code: state, rules, next work. |
| `media/` | Screenshots and a 36-second video, rendered from the firmware UI with demo data. |
| `tools/ui_render/` | Renders the real screen UI on a PC (no board): screenshots, video frames, CI check. |
| `tools/screen_shot.py` | Screenshots from the board over USB (`demo` / `page` / `shot` serial commands). |

## See the UI without a board

```sh
pip install ziglang
cd firmware && pio run -e home && cd ..        # once, downloads LVGL
python tools/ui_render/build.py --out shots happy:home:home weak:home:weak happy:devices:devices
```

Scenes: `happy`, `slow`, `nointernet`, `weak`, `down`, `reboot`, `dns`, `loss`. Pages: `home`, `devices`, `diagnose`, `log`, `history`, `history24h`, `history7d`, `historydrops`, `actions`, `guest`, `settings`, `speed`, `router`, `screen`, `saver`, `start`, `update`. The browser prototype in `simulator/index.html` still opens in any browser but shows the original design.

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
4. Optional, updates without the USB cable: set `OTA_PASSWORD` in `secrets.h`, flash once over USB, then run `tools/ota_upload.ps1 <screen-ip>` (the address is on the About screen page).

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
