# Hardware notes

Target board: **Waveshare ESP32-S3-Touch-LCD-3.5**.

## Stated by the vendor (re-check when the board arrives)
Mechanical (from Waveshare's drawing of the Rev 2.0 board):
- Board outline 92.44 × 61.00 mm, corner radius 6 mm, 4 × M2 mounting holes 72.00 × 48.50 mm apart.
- Visible area 73.44 × 48.96 mm, glass 1.10 mm, about 11.5 mm overall thickness.

Electrical, from Waveshare's README and example code ([github.com/waveshareteam/ESP32-S3-Touch-LCD-3.5](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-3.5)). The pin map is in `firmware/include/board.h`.

| Part | Vendor value |
|---|---|
| Memory | 16 MB flash, 8 MB OPI PSRAM |
| Display | ST7796, SPI (SCLK 5, MOSI 1, DC 3, no CS), 320×480 native portrait, IPS (colour inversion on), BGR |
| LCD reset | TCA9554 I/O expander (I²C 0x20), pin 1 |
| Backlight | PWM on GPIO 6 (LEDC, 5 kHz, 10 bit), straight from the ESP32 |
| Touch | FT6336, I²C (SDA 8, SCL 7); INT and RST not wired to the ESP32, so it is polled |
| Other I²C | AXP2101 power chip, QMI8658 IMU, PCF85063 RTC, ES8311 audio codec |
| Vendor software | Arduino-ESP32 3.3.11, ESP-IDF 5.5.4, LVGL 8.4 (examples) / 9.6 (factory app) |

The repo mentions **V1 and V2 PCB revisions** with separate schematics. Check the marking on the board.

## Firmware environments
The screen app is `pio run -e home -t upload --upload-port COM4` (`firmware/app`). The bring-up program below is still there for hardware checks.

## Bring-up firmware
`firmware/` also builds a bring-up program. Flash it with `pio run -t upload`, then open `pio device monitor`. At boot it prints the chip, flash, PSRAM and an I²C scan, then shows a landscape test screen. Serial commands: `b <0-100>` backlight, `r <0-3>` rotation, `t <0-7>` touch mapping, `s` I²C scan, `sweep` backlight fade, `i` board report, `pmu` power-chip rails, `lcd [MHz] [mode]` re-init the panel.

The boot report prints before the PC can reopen the port, so use `i` to see it. If the board was started in download mode (BOOT held), it stays in the ROM loader after flashing until reset (RST button, or `esptool --after watchdog-reset`).

## Verify on arrival
Board on the desk (2026-12-12): **ESP32-S3-Touch-LCD-3.5-C** (cased, OV5640 camera, RST/BOOT/PWR buttons). Native USB: VID 303A, PID 1001, shows as COM4 on the PC.

- [ ] PCB revision marking (V1 / V2): the label is on the PCB inside the case, not yet read. The pins in `board.h` match the V2 schematic (LCD MOSI 1, MISO 2, DC 3, SCLK 5, BL 6, CS pulled to GND, LCD/touch reset on expander pin 1, touch INT on expander pin 2).
- [x] Serial report: ESP32-S3 rev 2, flash 16 MB, PSRAM 8192 KB
- [x] I²C scan finds 0x18 codec, 0x20 expander, 0x34 power chip, 0x38 touch, 0x51 RTC, 0x6B IMU
- [x] Power chip rails at boot (USB power): DC1/3/5, ALDO1-4, DLDO1/2 at 3.3 V; DC2/4 1.0 V; BLDO1 1.5 V; BLDO2 2.8 V (same as Waveshare's ESP-IDF example sets). Read with the `pmu` command.
- [x] Display works with the ST7796 driver **only in SPI mode 0**. Arduino_GFX's ST7796 defaults to mode 3 on ESP32, and with CS tied low the panel never resyncs: backlight on, picture blank. The firmware passes mode 0 explicitly and starts the bus before the reset (`displayBegin()` in `main.cpp`). `paneltest/` is a library-free colour-cycle check (`pio run -e paneltest -t upload`).
- [x] Colour bars match their names (BGR, inversion on are right)
- [x] Landscape rotation 1: white border fully visible, TL/TR/BL/BR in the right corners (user check). USB-C side for mounting still to decide (rotation 1 or 3).
- [x] Touch mapping 5 with rotation 1: dots under the finger; logged touches cover x 16-479, y 14-317
- [x] Backlight PWM dims across the strip, user reports it works well. Lowest readable level, flicker and whine not yet noted.
- MISO (panel SDO) never answered bit-banged read commands (all 1s). Not needed for drawing; do not rely on reading the panel.
- [x] Wi-Fi on the desk: -78 to -84 dBm from the router (unreliable joins); -31 dBm through the TL-WA850RE repeater with the same SSID (2026-12-12)
- [ ] BOOT button (GPIO 0) in the app: short press, 3 s and 10 s holds are coded but not yet pressed by the user
- [ ] PWR button: power chip default (long press off, press on) assumed, not tested
- [ ] Exact button positions on the case (printable labels in `docs/print/` are cut out and placed by hand)
- [ ] IMU interrupt wiring (needed for wake on knock); check the schematic
- [ ] RTC backup battery connector. The chip keeps time across a restart (2026-12-13); across a power cut not yet tested. On first start it reported the oscillator-stopped flag (never set)
- [ ] Audio path (chime): ES8311 at 0x18, I2S MCLK 12 / BCLK 13 / LRCK 15 / DOUT 16, NS4150B amplifier enable on expander pin 7 (V2 schematic, from Waveshare). Verified 2026-12-13: the user heard all four chimes from `app/sound.cpp`
- [ ] Idle current in each power state (replace the simulator's planning figures)
