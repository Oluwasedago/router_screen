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

## Bring-up firmware
`firmware/` currently builds a bring-up program. Flash it with `pio run -t upload`, then open `pio device monitor`. At boot it prints the chip, flash, PSRAM and an I²C scan, then shows a landscape test screen. Serial commands: `b <0-100>` backlight, `r <0-3>` rotation, `t <0-7>` touch mapping, `s` I²C scan, `sweep` backlight fade.

## Verify on arrival
- [ ] PCB revision marking (V1 / V2) and that the pins in `board.h` match its schematic
- [ ] Serial report: flash 16 MB and PSRAM ~8 MB
- [ ] I²C scan finds 0x20 expander, 0x38 touch, 0x34 power chip, 0x51 RTC, 0x6B/0x6A IMU, 0x18 codec
- [ ] Display controller works with the ST7796 driver; colour bars match their names (else colour order / inversion is wrong)
- [ ] Landscape rotation: the white border is fully visible, TL/TR/BL/BR in the right corners; pick rotation 1 or 3 by where the USB-C port should end up
- [ ] Touch mapping: dots appear under the finger in all four corners (`t 0`..`t 7` if not; note the value)
- [ ] Backlight dims smoothly across the strip; note the lowest still-readable level and any flicker or whine
- [ ] IMU interrupt wiring (needed for wake on knock); check the schematic
- [ ] RTC backup battery connector
- [ ] Audio path (chime) through the ES8311
- [ ] Idle current in each power state (replace the simulator's planning figures)
