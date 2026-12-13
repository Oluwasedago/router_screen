# UI spec

Screen: 480×320 landscape. Left rail 60 px (5 pages), top bar 36 px, content padding 14 px. The browser prototype (`simulator/index.html`) holds the original design; this file describes the firmware. `tools/ui_render` renders the real pages on a PC.

## Pages
| Page | Content |
|---|---|
| Home | Status card first: mood face, large title (steps down a size rather than cutting), one line of detail, chips PING / DEVICES / WI-FI. Below: "SPEED NOW" with download and upload bars on a log scale, full bar = the usable line rate. Top bar shows the Wi-Fi name and guest name with an on/off ring badge. |
| Devices | 12 per page, two columns × 6 rows, pager if more. Signal bars, away devices dimmed and sorted last. Blocked devices have a red border. Tap a device: details and Block / Allow internet (PIN). |
| Diagnose | Verdict line + chain: This screen, Router, Line, Internet, DNS. Green tick / warning / bad / unknown. "History" and "Log (n)" open their pages (the log: hold to clear). History: tabs 30 min / 24 h / 7 days in the top bar; ping chart, a strip of the worst state per slot (green, amber, red, grey = no data), traffic chart (orange down, purple up), and a summary line (median ping, loss, outages). 10-s rounds, 5-min periods and hours; peaks are kept, so a short burst still shows. |
| Actions | Reconnect (hold 1.5 s: it drops everyone's internet for a few seconds), Guest Wi-Fi (opens page), Screensaver now, Reboot router (PIN pad; last, bottom right). Guest page: name, password, QR (`WIFI:T:WPA;S:..;P:..;;`) on a white tile with a 16 px quiet zone, Turn off (hold), new password (hold). A quick tap on a hold button says "Hold the button to confirm". |
| Settings | Brightness (10-100 %), Smileys, Dark theme, Clock saver, Saver after (15 s - 10 min, same day and night), Auto-dim, Night window, Wake on alert, Sound alerts (Off / Low / Medium / High, a tap steps and plays a preview; Medium by default), Quiet 22-07 (no sound 22:00-07:00, on by default; Wake on knock returns when the IMU is driven); sub-pages Speed, About router, About screen. |
| Start-up | From power-on until Wi-Fi, router and internet are known: "Router Screen", version, and a checklist Screen / Wi-Fi / Router / Internet, each with a dot (green, amber, red; blue pulsing while working) and a result ("-65 dBm, fair", "FRITZ!Box 5690 Pro", "online, 7 ms"). Leaves 1.5 s after the last step, after 30 s at most, or on a tap. No rail. |
| About screen | Two columns of cards. Chip temp, Memory and Wi-Fi signal carry a coloured rating in the card's corner: normal / warm / hot (65 and 80 C), good / low / very low (40 and 20 KB internal RAM, or a low point under 10 KB), strong / fair / weak (-67 and -78 dBm). Thresholds in `model::rate*`. |
| Screensaver | Lato clock 168 px, date, mood face and status line, centred. Backlight at most 25 % by day and 12 % at night. First touch only wakes. |

## PIN pad
Needed for reboot and device block when `REBOOT_PIN` is set. Three wrong tries lock it for 60 s, doubling each time.

## Buttons
BOOT short press: clock screen or wake. Hold 3 s: restart. Hold 10 s: factory reset (settings, log and history). RST and BOOT+RST are hardware functions.

## Palette
Day: bg `#F2F5F9`, card `#FFFFFF`, ink `#3C1E3B`, accent orange `#FC7F22`, plum `#542B53`, track `#B8CEDD`, ok `#2E9E6B`, warn `#E8B31F`, bad `#D6455D`, info `#5B8DB8`.
Dark/night: bg `#1A0D1C`, card `#2A1A2C`, ink `#F6EFF6`, orange `#FF8F3D`, plum-light `#CDAACB`, track `#41294A`, ok `#4CD697`, bad `#FF7A8F`.

## Moods
happy (All good), meh (A bit slow, or slow DNS), worried (No internet, or "Websites won't open" when DNS fails), down (Router not answering), rebooting. Change only after 3 agreeing samples. A weak or lost screen link overrides the title in amber: "Weak Wi-Fi here", "Screen off Wi-Fi", "Joining Wi-Fi...".

## Power states (simulator planning figures, not measurements)
| State | Backlight | CPU | Poll |
|---|---|---|---|
| Active | user brightness (night: night level) | 240 MHz | 2 s |
| Clock saver | 25 % day / 12 % night, never above the user level | 80 MHz | 5 s |
| Off | 0 | 80 MHz, light sleep | 15 s |
Power model: core 0.50 / 0.32 / 0.22 W + backlight up to 0.45 W. Replace with measured values.
