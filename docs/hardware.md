# Hardware notes

Target board: **Waveshare ESP32-S3-Touch-LCD-3.5**.

## Stated by the vendor documentation (re-check when the board arrives)
- Board outline 92.44 × 61.00 mm, corner radius 6 mm, 4 × M2 mounting holes 72.00 × 48.50 mm apart.
- Visible area 73.44 × 48.96 mm, glass 1.10 mm, about 11.5 mm overall thickness.
- 480×320 panel (landscape use), capacitive touch, USB-C.

## Verify on arrival
- [ ] Display controller and the software rotation needed for landscape
- [ ] Touch controller and axis mapping after rotation
- [ ] Backlight control path (PWM pin or power chip) and whether dimming is smooth
- [ ] IMU interrupt wiring (needed for wake on knock)
- [ ] RTC chip and backup battery connector
- [ ] Audio codec path (chime)
- [ ] Which side the USB-C port ends up on once mounted
- [ ] Idle current in each power state (replace the simulator's planning figures)
