"""Short project video (1920x1080, 30 fps, no sound) from rendered UI frames.

First render the frames (demo data only):
  python tools/ui_render/build.py --out <frames> happy:home:homeanim:75 \
      happy:home:m0 slow:home:m1 nointernet:home:m2 weak:home:m3 down:home:m4 \
      reboot:home:m5 nointernet:diagnose:diag happy:devices:devices \
      happy:guest:guest happy:log:log happy:saver:saver
Then:
  python tools/ui_render/make_video.py <frames> <silent.mp4>
  python tools/ui_render/make_soundtrack.py <silent.mp4> <out.mp4>   # adds music

Needs Pillow and imageio-ffmpeg (pip). Fonts: Segoe UI (Windows) or DejaVu Sans.
"""
import os
import subprocess
import sys

import imageio_ffmpeg
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, FPS = 1920, 1080, 30
BG_TOP, BG_BOT = (26, 13, 28), (54, 30, 56)  # night palette of the UI
ORANGE, INK, MUTED = (252, 127, 34), (246, 239, 246), (205, 170, 203)
REPO = "github.com/Oluwasedago/router_screen"


def font(bold, size):
    for name in (["seguisb.ttf", "segoeuib.ttf"] if bold else ["segoeui.ttf"]) + ["DejaVuSans.ttf"]:
        for d in (r"C:\Windows\Fonts", "/usr/share/fonts/truetype/dejavu"):
            p = os.path.join(d, name)
            if os.path.exists(p):
                return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def background():
    bg = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(bg)
    for y in range(H):
        t = y / H
        d.line([(0, y), (W, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(BG_TOP, BG_BOT)))
    return bg


def device(screen, scale):
    """The 480x320 screen in a dark bezel with a soft shadow."""
    sw, sh = int(480 * scale), int(320 * scale)
    pad = int(26 * scale / 2.4)
    dev = Image.new("RGBA", (sw + 2 * pad + 80, sh + 2 * pad + 80), (0, 0, 0, 0))
    shadow = Image.new("L", dev.size, 0)
    ImageDraw.Draw(shadow).rounded_rectangle([40, 52, 40 + sw + 2 * pad, 52 + sh + 2 * pad], 34, fill=150)
    dev.paste((0, 0, 0, 255), (0, 0), shadow.filter(ImageFilter.GaussianBlur(24)))
    ImageDraw.Draw(dev).rounded_rectangle([40, 40, 40 + sw + 2 * pad, 40 + sh + 2 * pad], 30, fill=(12, 12, 15, 255))
    dev.paste(screen.resize((sw, sh), Image.LANCZOS), (40 + pad, 40 + pad))
    return dev


def wrap(d, text, f, width):
    words, lines, cur = text.split(), [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if d.textlength(t, font=f) <= width:
            cur = t
        else:
            lines.append(cur)
            cur = w
    return lines + [cur]


class Video:
    def __init__(self, path):
        self.p = subprocess.Popen(
            [imageio_ffmpeg.get_ffmpeg_exe(), "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24",
             "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "slow", "-crf", "20",
             "-pix_fmt", "yuv420p", "-movflags", "+faststart", path], stdin=subprocess.PIPE)
        self.last = None
        self.count = 0

    def frame(self, im):
        self.p.stdin.write(im.convert("RGB").tobytes())
        self.last = im
        self.count += 1

    def close(self):
        self.p.stdin.close()
        self.p.wait()


def main():
    frames, out = sys.argv[1], sys.argv[2]
    img = lambda n: Image.open(os.path.join(frames, n + ".png")).convert("RGB")
    bg = background()
    f_big, f_title, f_body, f_small = font(True, 96), font(True, 60), font(False, 36), font(False, 30)
    v = Video(out)

    def card(lines):
        im = bg.copy()
        d = ImageDraw.Draw(im)
        y = H // 2 - sum(h for _, _, h, _ in lines) // 2
        for text, f, h, col in lines:
            d.text((W // 2, y + h // 2), text, font=f, fill=col, anchor="mm")
            y += h
        return im

    def scene(screen, title, body, zoom_from=1.0, zoom_to=1.04, t=0.0):
        im = bg.copy()
        scale = 2.3 * (zoom_from + (zoom_to - zoom_from) * t)
        dev = device(screen, scale)
        im.paste(dev, (80 + int((2.3 * 1.04 - scale) * 240), H // 2 - dev.size[1] // 2 - 6), dev)
        d = ImageDraw.Draw(im)
        x, wmax = 1340, W - 1340 - 70
        d.rectangle([x, 380, x + 70, 386], fill=ORANGE)
        y = 405
        for line in wrap(d, title, f_title, wmax):
            d.text((x, y), line, font=f_title, fill=INK)
            y += 74
        y += 18
        for line in wrap(d, body, f_body, wmax):
            d.text((x, y), line, font=f_body, fill=MUTED)
            y += 50
        return im

    def hold(make, secs):
        n = int(secs * FPS)
        first = make(0.0)
        if v.last is not None:  # crossfade from the previous shot
            for i in range(1, 11):
                v.frame(Image.blend(v.last, first, i / 10))
            n -= 10
        for i in range(n):
            v.frame(make(i / max(1, n - 1)))

    hold(lambda t: card([("Router screen", f_big, 130, INK),
                         ("A small touch screen that shows what your home internet is really doing", f_body, 70, MUTED),
                         ("ESP32-S3  \u00B7  FRITZ!Box  \u00B7  open source", f_small, 60, ORANGE)]), 3.2)
    anim = [img(f"homeanim_{i:03d}") for i in range(75)]
    hold(lambda t: scene(anim[min(74, int(t * 74))], "One look",
                         "Status first. Live speed straight from the router, full bar = your line."), 5.0)
    moods = [img(f"m{i}") for i in (1, 2, 3, 4, 5)]
    hold(lambda t: scene(moods[min(4, int(t * 5))], "It names the problem",
                         "Slow, no internet, router silent, rebooting, or just weak Wi-Fi at the screen itself."), 6.0)
    hold(lambda t: scene(img("diag"), "Diagnose",
                         "Screen, router, line, internet, DNS. The first red step is where it breaks."), 3.8)
    hold(lambda t: scene(img("devices"), "Every device",
                         "Signal bars for each one. Block a device's internet with a PIN."), 3.8)
    hold(lambda t: scene(img("guest"), "Guest Wi-Fi",
                         "Turn it on, show the QR code, done. New password in one hold."), 3.4)
    hold(lambda t: scene(img("log"), "Outage log",
                         "Every drop is recorded with time and duration, even across restarts."), 3.4)
    hold(lambda t: scene(img("saver"), "Calm at night",
                         "A dimmed clock with the mood face, readable across the room."), 3.4)
    hold(lambda t: card([("Built with ESP32-S3, LVGL and TR-064", f_title, 110, INK),
                         ("No cloud, no app: it asks the router directly", f_body, 70, MUTED),
                         (REPO, f_body, 80, ORANGE)]), 4.0)
    v.close()
    print(f"{out}: {v.count / FPS:.1f} s")


if __name__ == "__main__":
    main()
