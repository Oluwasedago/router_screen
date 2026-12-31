# UI spec

Screen: 480×320 landscape. Left rail 56 px, icons only (5 pages; the active one on an accent tint). Home, Devices, Diagnose and Actions have no top bar; sub-pages keep a 36 px top bar with a back button. Content padding 12 px, gaps 8 px, cards flat with a 1 px border, radius 12. Design source: `docs/design/ui-refresh/` (approved 2026-12-13). The browser prototype (`simulator/index.html`) holds the original design; this file describes the firmware. `tools/ui_render` renders the real pages on a PC.

## Pages
| Page | Content |
|---|---|
| Home | Mood card (98 px, tinted with the mood colour): face, a status line ("Internet online", "DNS failing since 12:04"), large title (34, then 26 or 22 px rather than cutting), one line of detail; clock top right, and "Guest on/off" while things work. Tiles: Ping, Loss (a red DNS "fail" tile when names fail), Devices, Wi-Fi of this screen (rating word plus dBm). Then "Speed now" (down and up on a log scale, full bar = the usable line rate), or in a fault "What to do" with advice that follows the DNS model (restart only when the router is the cause). |
| Devices | Header "14 online · 3 away · guest 2". 10 per page, two columns × 5 rows of 46 px (name, address), pager if more. Signal bars, away devices dimmed and sorted last (they say only "away": the router gives no last-seen time). Blocked devices: red tint, a ban icon, "internet blocked". Tap a device: details and Block / Allow internet (PIN). |
| Diagnose | Verdict card (title and sentence) + the chain as five cards: Screen, Router, Line, Internet, DNS, each with icon, value and a word pill: ok / poor / fail / ?. Buttons History, Log (n events), Run again (with "checked ... ago"). History and Log open their pages (the log: hold to clear). History: tabs 30 min / 24 h / 7 days in the top bar; ping chart, a strip of the worst state per slot (green, amber, red, grey = no data), traffic chart (orange down, grey up), and a summary line (median ping, loss, outages). 10-s rounds, 5-min periods and hours; peaks are kept, so a short burst still shows. A fourth tab, Drops: DSL sync losses copied from the router's own event log (kept on the screen across router restarts), as 24 bars by hour of day over 30 days (the busiest hour red when it has 2 or more), a summary line and the address of the screen's web page. |
| Actions | Four cards, each an icon on a tinted square, name and one line: Reconnect (hold 1.5 s: it drops everyone's internet for a few seconds), Guest Wi-Fi (opens page), Screensaver now, Reboot router (PIN pad; last, on a red tint). Guest page: name, password, QR (`WIFI:T:WPA;S:..;P:..;;`) on a white tile with a 16 px quiet zone, Turn off (hold), new password (hold). A quick tap on a hold button says "Hold the button to confirm". Router update (2026-12-16): when the router reports new firmware, the cards get shorter and a strip under them reads "FRITZ!OS x.y is ready / Installs only when you approve" with "Tonight 3:00" (accent) and "Now"; both go through the PIN pad. Approved: "x.y approved / Installs tonight at 03:00" with Cancel. Running: "Router update running". While one waits, the Actions rail item carries an accent dot and a "ding-dong" chime sounds at once and then hourly, never 22-07 or with sound off. |
| Settings | Brightness (10-100 %), Smileys, Always dark (off by default: light by day), Clock saver, Saver after (15 s - 10 min, same day and night), Auto-dim, Dark at night (22:00-06:30 dark theme and dimmer backlight, on by default), Wake on alert, Sound alerts (Off / Low / Medium / High, a tap steps and plays a preview; Medium by default), Quiet 22-07 (no sound 22:00-07:00, on by default; Wake on knock returns when the IMU is driven); sub-pages Speed, About router, About screen. |
| Start-up | From power-on until Wi-Fi, router and internet are known: "Router Screen", below it "Developed by [S logo] Oluwasedago" (the owner's S logo at text height, brand blue #4169E1 in both themes; asset in `assets/brand`, not MIT), the version on the bottom line, and a checklist Screen / Wi-Fi / Router / Internet, each with a dot (green, amber, red; blue pulsing while working) and a result ("-65 dBm, fair", "FRITZ!Box 5690 Pro", "online, 7 ms"). Leaves 1.5 s after the last step, after 30 s at most, or on a tap. No rail. |
| About screen | Two columns of cards. Chip temp, Memory and Wi-Fi signal carry a coloured rating in the card's corner: normal / warm / hot (65 and 80 C), good / low / very low (40 and 20 KB internal RAM, or a low point under 10 KB), strong / fair / weak (-67 and -78 dBm). Thresholds in `model::rate*`. |
| Screensaver | Inter SemiBold 168 px clock, date, a 92 px mood face and the status in 34 px bold, readable across a room. Always dark, also in the light theme. Backlight at most 25 % by day and 12 % at night. First touch only wakes. |

## PIN pad
Needed for reboot and device block when `REBOOT_PIN` is set. Three wrong tries lock it for 60 s, doubling each time.

## Buttons
BOOT short press: clock screen or wake. Hold 3 s: restart. Hold 10 s: factory reset (settings, log, history and the copied DSL drops). RST and BOOT+RST are hardware functions.

## Palette and type
From `docs/design/ui-refresh/tokens.json`.
Light: bg `#F1F3F7`, card `#FFFFFF`, line `#DADFE8`, ink `#12141A`, muted `#545B6A`, accent `#C24E00`, ok `#0F6E42`, warn `#8A5A00`, bad `#C0283C`, info `#2A62A8`.
Dark (also the night window): bg `#0D0E12`, card `#16181F`, line `#262A34`, ink `#F4F5F8`, muted `#A3A9B8`, accent `#FF9A4D`, ok `#5FD08F`, warn `#E9C46A`, bad `#FF7B7B`, info `#7FB2FF`.
Fonts: Inter with tabular digits, 12 / 14 / 14 semibold / 18 / 22 / 26 / 34 bold, 168 semibold (digits and colon only) for the saver clock; nothing under 12 px. Icons: Lucide line icons at 16 and 22 px. Built by `tools/fonts/make_fonts.ps1`.

## Moods
happy (All good), meh (A bit slow, or slow DNS), worried (No internet, or "Websites won't open" when DNS fails), down (Router not answering), rebooting. Change only after 3 agreeing samples. A weak or lost screen link overrides the title: "Weak Wi-Fi here", "Screen off Wi-Fi", "Joining Wi-Fi...".

## Power states (simulator planning figures, not measurements)
| State | Backlight | CPU | Poll |
|---|---|---|---|
| Active | user brightness (night: night level) | 240 MHz | 2 s |
| Clock saver | 25 % day / 12 % night, never above the user level | 80 MHz | 5 s |
| Off | 0 | 80 MHz, light sleep | 15 s |
Power model: core 0.50 / 0.32 / 0.22 W + backlight up to 0.45 W. Replace with measured values.

## Web page (v0.7)

`http://<screen IP>:8032/`, open to anyone on the home network, no login (owner decision, v0.7.1). Shows the DSL drop summary, the drops-by-hour chart, every DSL drop from the router's log (time, seconds without DSL, sync rate afterwards) and the screen's outage log. Downloads: `/dsl.csv`, `/log`, `/hist?r=1` (24 h), `/hist?r=2` (7 days, both with traffic speeds). Only `/diag` and `/update` need the update login (user `screen`, `OTA_PASSWORD` from secrets.h). The open pages hold: no device names, no addresses of other devices, no passwords. Serial: `dsldump`. v0.7.2: always light, and a "Back to dashboard" button when another page led here.
