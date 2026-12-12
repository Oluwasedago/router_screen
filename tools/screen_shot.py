"""Screenshots from the real screen over USB serial.

The firmware (firmware/app, env `home`) understands three serial commands:
  demo <happy|slow|nointernet|weak|down|reboot|off>  anonymous example data
  page <home|devices|diagnose|log|actions|guest|settings|speed|router|screen|saver>
  shot                                               sends the frame (480x320 RGB565)

Each argument here is either a command, `wait:<seconds>`, or `shot:<name>`,
which saves <out>/<name>.png. Example:

  python tools/screen_shot.py --port COM4 --out media "demo happy" "page home" shot:home

Use demo mode for anything published: live mode shows your real network names,
devices and addresses. Needs pyserial (PlatformIO's Python has it).
"""
import argparse
import os
import struct
import sys
import time
import zlib


def write_png(path, w, h, rgb565_le):
    rows = bytearray()
    for y in range(h):
        rows.append(0)  # filter: none
        line = rgb565_le[y * w * 2:(y + 1) * w * 2]
        for x in range(w):
            v = line[2 * x] | (line[2 * x + 1] << 8)
            r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
            rows += bytes(((r * 527 + 23) >> 6, (g * 259 + 33) >> 6, (b * 527 + 23) >> 6))

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows), 9)))
        f.write(chunk(b"IEND", b""))


def read_until(port, marker, timeout):
    buf = bytearray()
    end = time.time() + timeout
    while time.time() < end:
        buf += port.read(port.in_waiting or 1)
        i = buf.find(marker)
        if i >= 0:
            return buf, i
    raise TimeoutError(f"no {marker!r} from the screen")


def take_shot(port, tries=3):
    for _ in range(tries):
        port.reset_input_buffer()
        port.write(b"shot\n")
        buf, i = read_until(port, b"SHOT ", 10)
        buf = buf[i:]
        while b"\n" not in buf:
            buf += port.read(1)
        head, _, rest = bytes(buf).partition(b"\n")
        w, h = (int(v) for v in head.split()[1:3])
        need = w * h * 2
        data = bytearray(rest)
        end = time.time() + 20
        while len(data) < need + 9 and time.time() < end:
            data += port.read(max(1, port.in_waiting))
        if data[need:need + 9].strip().startswith(b"ENDSHOT"):
            return w, h, bytes(data[:need])
        # a log line from another task landed inside the frame: try again
    raise RuntimeError("frame damaged three times")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default="COM4")
    ap.add_argument("--out", default="media")
    ap.add_argument("steps", nargs="+")
    a = ap.parse_args()
    import serial  # only needed for the board, not for write_png

    os.makedirs(a.out, exist_ok=True)
    port = serial.Serial()
    port.port, port.baudrate, port.timeout = a.port, 115200, 0.2
    port.dtr = port.rts = False  # do not reset the board
    port.open()
    time.sleep(0.5)
    for s in a.steps:
        if s.startswith("wait:"):
            time.sleep(float(s[5:]))
        elif s.startswith("shot:"):
            w, h, px = take_shot(port)
            path = os.path.join(a.out, s[5:] + ".png")
            write_png(path, w, h, px)
            print("saved", path)
        else:
            port.write(s.encode() + b"\n")
            time.sleep(1.5)  # the page rebuilds and the backlight settles
    port.close()


if __name__ == "__main__":
    sys.exit(main())
