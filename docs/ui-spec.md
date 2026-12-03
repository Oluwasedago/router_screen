# UI spec (matches simulator/index.html)

Screen: 480×320 landscape. Left rail 60 px (5 pages), top bar 36 px, content padding 14 px.

## Pages
| Page | Content |
|---|---|
| Home | Two arc gauges (download orange, upload plum), status strip with mood face, three chips (devices, latency, radios). Top bar shows Wi-Fi name and guest name. |
| Devices | 14 per page, two columns × 7 rows, pager if more. Away devices dimmed and sorted last. |
| Diagnose | Verdict line + chain: This screen, Router, Line, Internet, DNS. Each node ok / warning / bad / unknown. |
| Actions | Reconnect, Reboot (hold 1.5 s), Guest Wi-Fi (opens page), Screensaver now. Guest page: name, password, QR (`WIFI:T:WPA;S:..;P:..;;`), on/off, new password (hold 1.5 s). |
| Settings | Brightness, Smileys, Dark theme, Clock saver, Auto-dim, Night window, Wake on knock, Wake on alert, Chime; sub-pages Speed, Router, Screen. |
| Screensaver | Big clock, date, live mood face, status pill. First touch only wakes. |

## Palette
Day: bg `#F2F5F9`, card `#FFFFFF`, ink `#3C1E3B`, accent orange `#FC7F22`, plum `#542B53`, track `#B8CEDD`, ok `#2E9E6B`, warn `#E8B31F`, bad `#D6455D`, info `#5B8DB8`.
Dark/night: bg `#1A0D1C`, card `#2A1A2C`, ink `#F6EFF6`, orange `#FF8F3D`, plum-light `#CDAACB`, track `#41294A`, ok `#4CD697`, bad `#FF7A8F`.

## Gauges
270° arc, start lower-left (135°), clockwise. Non-linear scale with 5 marks, e.g. 0/10/25/50/100. Top of scale = smallest "nice" ceiling ≥ max(router-reported line rate, peak seen) in Auto, or the chosen plan in Manual. Ceilings and marks are the `CEIL` table in the simulator. Values are live traffic from router counters, not a speed test.

## Moods
happy, meh, worried, down, rebooting. Change only after 3 agreeing samples. Colours: ok / warn / orange / bad / info.

## Power states (simulator planning figures, not measurements)
| State | Backlight | CPU | Poll |
|---|---|---|---|
| Active | user brightness (night: night level) | 240 MHz | 2 s |
| Clock saver | dim level (night: a third of night level) | 80 MHz | 5 s |
| Off | 0 | 80 MHz, light sleep | 15 s |
Defaults: dim after 30 s (night: 15 s), off after 120 s if clock saver is off, night window 22:00–06:30. Power model: core 0.50 / 0.32 / 0.22 W + backlight up to 0.45 W. Replace with measured values.
