"""Build the PC renderer of the screen UI and turn its frames into PNGs.

Compiles LVGL (from the PlatformIO download), firmware/app/ui.cpp, demo.cpp,
the UI fonts (firmware/app/fonts) and the model library with any clang (default: `python -m ziglang`,
`pip install ziglang`), then runs render.cpp. No board needed.

  python tools/ui_render/build.py --out media happy:home:home happy:devices:devices

LVGL is looked up in firmware/.pio/libdeps/home/lvgl (run `pio run -e home`
once) or given with --lvgl. Objects are cached in tools/ui_render/build/.
"""
import argparse
import concurrent.futures as cf
import glob
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
FW = os.path.join(ROOT, "firmware")
sys.path.insert(0, os.path.join(ROOT, "tools"))
from screen_shot import write_png  # noqa: E402

W, H = 480, 320


def sh(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(" ".join(cmd) + "\n" + r.stdout + r.stderr)
        raise SystemExit(1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lvgl", default=os.path.join(FW, ".pio", "libdeps", "home", "lvgl"))
    ap.add_argument("--cc", default=f'"{sys.executable}" -m ziglang')
    ap.add_argument("--out", default=os.path.join(ROOT, "media"))
    ap.add_argument("--keep-raw", action="store_true")
    ap.add_argument("items", nargs="+", help="scene:page:name[:frames]")
    a = ap.parse_args()
    cc = a.cc.replace('"', "").split(" -m ") if " -m " in a.cc else [a.cc]
    cc = [cc[0], "-m", cc[1]] if len(cc) == 2 else cc
    if not os.path.isfile(os.path.join(a.lvgl, "lvgl.h")):
        raise SystemExit(f"LVGL not found in {a.lvgl}: run `pio run -e home` once or pass --lvgl")

    build = os.path.join(HERE, "build")
    os.makedirs(build, exist_ok=True)
    inc = ["-DLV_CONF_INCLUDE_SIMPLE", "-I", os.path.join(FW, "include"), "-I", a.lvgl,
           "-I", os.path.join(a.lvgl, "src"), "-I", os.path.join(FW, "app"),
           "-I", os.path.join(FW, "lib", "model", "src")]

    jobs = []
    for src in glob.glob(os.path.join(a.lvgl, "src", "**", "*.c"), recursive=True):
        obj = os.path.join(build, os.path.relpath(src, a.lvgl).replace(os.sep, "_") + ".o")
        if not os.path.exists(obj) or os.path.getmtime(obj) < os.path.getmtime(src):
            jobs.append(cc + ["cc", "-c", "-O1", "-w"] + inc + [src, "-o", obj])
    if jobs:
        print(f"compiling LVGL: {len(jobs)} files")
        with cf.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            list(ex.map(sh, jobs))

    # The UI fonts (Inter, Lucide icons) are C files: compiled once, kept apart from LVGL's objects.
    fdir = os.path.join(build, "fonts")
    os.makedirs(fdir, exist_ok=True)
    fobjs, fjobs = [], []
    for src in glob.glob(os.path.join(FW, "app", "fonts", "*.c")) + glob.glob(os.path.join(FW, "app", "brand", "*.c")):
        obj = os.path.join(fdir, os.path.basename(src) + ".o")
        fobjs.append(obj)
        if not os.path.exists(obj) or os.path.getmtime(obj) < os.path.getmtime(src):
            fjobs.append(cc + ["cc", "-c", "-O1", "-w"] + inc + [src, "-o", obj])
    if fjobs:
        print(f"compiling fonts: {len(fjobs)} files")
        with cf.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            list(ex.map(sh, fjobs))
    srcs = [os.path.join(HERE, "render.cpp"), os.path.join(FW, "app", "ui.cpp"), os.path.join(FW, "app", "demo.cpp"),
            os.path.join(FW, "lib", "model", "src", "model.cpp"),
            os.path.join(FW, "lib", "model", "src", "history.cpp"),
            os.path.join(FW, "lib", "model", "src", "device_kind.cpp")] + fobjs
    # One archive keeps the link command short (Windows limits its length).
    lib = os.path.join(build, "liblvgl.a")
    objs = glob.glob(os.path.join(build, "*.o"))
    if jobs or not os.path.exists(lib):
        rsp = os.path.join(build, "objs.rsp")
        with open(rsp, "w") as f:
            f.write("\n".join(o.replace("\\", "/") for o in objs))
        if os.path.exists(lib):
            os.remove(lib)
        sh(cc + ["ar", "rcs", lib, "@" + rsp])
    exe = os.path.join(build, "render.exe" if os.name == "nt" else "render")
    print("building the renderer")
    sh(cc + ["c++", "-std=c++17", "-O1", "-w"] + inc + srcs + [lib, "-o", exe])

    frames = os.path.join(build, "frames")
    os.makedirs(frames, exist_ok=True)
    for f in glob.glob(os.path.join(frames, "*.raw")):
        os.remove(f)
    sh([exe, frames] + a.items)

    os.makedirs(a.out, exist_ok=True)
    for raw in sorted(glob.glob(os.path.join(frames, "*.raw"))):
        png = os.path.join(a.out, os.path.basename(raw)[:-4] + ".png")
        with open(raw, "rb") as f:
            write_png(png, W, H, f.read())
        if not a.keep_raw:
            os.remove(raw)
    print("PNGs in", a.out)


if __name__ == "__main__":
    main()
