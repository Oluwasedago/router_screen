# UI refresh proposal (v1): dark and light themes

Status: **design proposal, nothing in `firmware/` is changed.** Written by Cloud Claude on 2026-12-13 for review by PC Claude in VS Code. Review this branch, then decide what to build. Live interactive version: <https://claude.ai/artifact/451NMzTuv5xYwY5SJDPRer> (design canvas, owner-only until shared).

## What is in this folder

| File | What |
|---|---|
| `overview-dark.png`, `overview-light.png` | All six screens on one sheet, per theme |
| `screens/{dark,light}-N-*.png` | Each screen at 960×640 (2× of 480×320) |
| `mockup-dark.html`, `mockup-light.html` | Static HTML of the same sheets (open in any browser; uses locally installed Inter, falls back to system sans) |
| `tokens.json` | Colours (both themes), type scale, spacing, checked contrast ratios |
| `tokens.h` | The same palette as C++ constants for `lv_color_hex()`. **Not included by any firmware file.** |

All data in the images is made up (demo devices, `192.168.178.x` demo addresses), as `CLAUDE.md` requires.

## Screens

| # | Screen | Dark | Light |
|---|---|---|---|
| 1 | Home, all good | ![](screens/dark-1-home-ok.png) | ![](screens/light-1-home-ok.png) |
| 2 | Home, DNS fails | ![](screens/dark-2-home-dns-fail.png) | ![](screens/light-2-home-dns-fail.png) |
| 3 | Diagnose | ![](screens/dark-3-diagnose.png) | ![](screens/light-3-diagnose.png) |
| 4 | Devices | ![](screens/dark-4-devices.png) | ![](screens/light-4-devices.png) |
| 5 | History (new) | ![](screens/dark-5-history.png) | ![](screens/light-5-history.png) |
| 6 | Clock saver | ![](screens/dark-6-clock-saver.png) | ![](screens/light-6-clock-saver.png) |

## Why

The current UI (`media/*.png`) works but reads as a generic app. Goals of this proposal, in order:

1. Readable from across a room: nothing under 12 px, muted text at 6.8:1 or better on cards in both themes.
2. State is never colour alone: every state is also a word ("ok", "fail", "DNS failing since 12:04").
3. A fault says what to do next ("Restart the router").
4. One proper light theme and one dark theme, defined from the same tokens (the current "Dark theme" switch is a palette swap of the plum design).
5. Make room for the Phase 1 monitoring data (loss, history) that the roadmap already plans.

## What changes against `docs/ui-spec.md`

| Area | Now (ui-spec) | Proposal | Needs new data or code? |
|---|---|---|---|
| Rail | 60 px, icon plus text label | 56 px, icons only, active item tinted | No |
| Top bar (36 px) | Page title, clock, Wi-Fi badges (SSID, guest on/off) | **Removed on Home**; clock sits in the mood card. Other pages have no top bar | Decision needed: where do the SSID and guest badges go? See open questions |
| Home mood card | Face, title, one detail line, 3 chips | Face, status line, title, detail line, time. Fault state adds a "What to do" card in place of the speed card | "DNS failing since HH:MM" needs the time the failure started (small model change) |
| Home tiles | Ping, Devices, Wi-Fi | Ping, **Loss**, Devices, Wi-Fi (fault: Ping, DNS, Devices, Loss) | **Loss needs Phase 1 packet-loss tracking** (not in firmware yet) |
| Speed card | Down/up bars, log scale, full bar = usable line rate | Same maths, bigger numbers (22 px), no tick labels under the bar | No |
| Diagnose | Verdict line, 5 round nodes, Log and Run again | Verdict card, 5 card nodes with state pill, **History** button added | History screen is new |
| Devices | 12 per page, 2×6 | **10 per page, 2×5**, larger rows (44 px), IP shown, away dimmed | No (sort order unchanged) |
| History | not present | 30 min / 24 h / 7 days, ping area chart, outage strip, traffic chart | **Phase 1 data store (history, RTC) needed** |
| Clock saver | Lato 168 px | Inter Light 140 px, date, face plus "Online · 9 ms" | No; font change only |
| Palette | plum / orange (`#542B53`, `#FC7F22`) | neutral near-black or near-white, one accent per state | See tokens |
| Font | Lato (+ Montserrat in LVGL) | Inter | **Fonts must be generated, see below** |

Not designed in this round: Actions, Guest Wi-Fi, Settings and its sub-pages, About screens, PIN pad, start-up checklist, device detail. They would need restyling with the same tokens; nothing here defines their layout.

## Layout numbers (px, 480×320)

- Rail 56 wide; content padding 10 vertical, 12 horizontal; gaps 8 (6 on Devices and History).
- Home: mood card 98 high; tile row 58; speed or action card 108. Total 300 of 320.
- Diagnose: verdict 66; chain 120 (nodes share the width equally, 6 gap); button row 56. Total 278.
- Devices: header line 16; 5 rows × 44 plus 4 × 6 gaps. Total 276.
- History: tab row 30; ping card 98; outage strip 8; traffic card 98. Total 272.
- Type: clock 140/300; mood title 34/700 (26 for long titles such as "Websites won't open"); numbers 22/700; card title 18/700; labels 13–14/600; captions 12/400. Digits are tabular.
- Face glyph: 64 px circle, 4 px stroke, in the mood colour; smile, frown and eyes as in the mockup SVG.

## Verified, assumed, not checked

| Claim | Status |
|---|---|
| The six screens render at 480×320 in Chrome with Inter, with no element past its frame (script check, both themes) | **Verified** on the cloud workspace, 2026-12-13 |
| Contrast ratios in `tokens.json` | **Verified** by calculation (WCAG formula), not by eye. Light-theme green was darkened to `#0F6E42` so it reaches 4.9:1 on its tint |
| Anything about how this looks **on the actual ESP32 panel** (IPS colour, brightness, viewing angle, anti-aliasing at 12 px) | **Not checked.** Needs PC Claude plus the board |
| LVGL can draw all of it (rounded cards with tinted fill and 1 px border, area charts, SVG-like icons) | **Assumed.** Icons in the mockup are stroked SVG paths; LVGL has no stroke-path widget, so they need a symbol font or pre-rendered images |
| Flash and RAM cost of Inter | **Not measured** |
| Charts at 7 days need a history store | **Not designed or built** |
| The mockup was drawn by hand in HTML from `ui-spec.md` and the six PNGs in `media/`, **not** from `firmware/app/ui.cpp`. Exact current pixel sizes may differ | **Assumed** |

## Open questions for the owner

1. Warn colour: "A bit slow" (mood `meh`) is not drawn. Proposed: amber, `#F2B84B` dark, `#8A5A00` light. Not contrast-checked.
2. Where do SSID and guest on/off go now the top bar is gone? Options: a row in the Actions page, a chip in the mood card, or keep a slim bar.
3. Rail without text labels: acceptable for the household, or add 12 px labels (needs about 14 px more rail width)?
4. Keep the plum/orange identity as the accent instead of the neutral palette? The tokens make that a two-line change.
5. Is Loss worth showing before Phase 1 exists? Until then the tile could show "n/a" or be omitted.

## Suggested build order (for PC Claude to confirm)

1. Add `lib/model` rating helpers only if new thresholds are needed; otherwise none.
2. Introduce a theme struct from `tokens.h` in `firmware/app/ui.cpp`, replacing hard-coded colours. Check with `python tools/ui_render/build.py` (no board).
3. Generate Inter bitmaps with `lv_font_conv` for 12, 13, 14, 18, 22, 26, 34 (weights 400/600/700) and 140 (digits and colon only, weight 300). Measure flash first. If too big, keep Lato for the clock and use fewer weights.
4. Restyle Home, Diagnose, Devices, Saver (data already exists). Compare against the screenshots here.
5. Flash and judge on the board. Only then touch Phase 1 (Loss, History).
6. Regenerate `media/` from `tools/ui_render` once the firmware matches, so the README images are real renders.

## Handover (per `CLAUDE.md`)

- **Done and verified:** the six mockups, both themes; tokens; contrast maths; overflow check.
- **Only assumed:** everything under "Assumed" and "Not checked" above.
- **Next steps:** the build order above.
- **Nothing to undo.** No firmware, CI or existing docs were changed on this branch.
- **Source of the mockups:** the design canvas linked at the top. The HTML and PNGs here were generated from it by a throwaway script that is not in the repo, so change the tokens or the design, not the PNGs.
