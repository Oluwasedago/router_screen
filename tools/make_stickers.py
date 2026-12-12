"""Print-ready Wi-Fi stickers, read live from the router over TR-064.

Makes one A4 page for the MAIN Wi-Fi (the guest password changes too often to
print): four small stickers for the router (name, key, join QR, settings address)
and one big card with a large join QR to put up elsewhere, with cut lines.
Writes an HTML page and a PDF of it (via Edge or Chrome, if installed).
Print the PDF at 100 % ("actual size"), not "fit to page".

The key is read from the router at run time, so the page always matches what
the router uses now. Run it again after changing the Wi-Fi password.

The output holds real Wi-Fi keys: it is written outside the repo by default.
Never commit it.

  pip install segno
  python tools/make_stickers.py                       # uses firmware/include/secrets.h
  python tools/make_stickers.py --out C:/somewhere/stickers.html   (PDF lands next to it)

Router login: ROUTER_HOST / ROUTER_USER / ROUTER_PASS from the environment,
else from firmware/include/secrets.h. The screen user can read the keys.
"""
import argparse
import html
import os
import re
import shutil
import subprocess
import sys
import urllib.request
import xml.etree.ElementTree as ET

try:
    import segno
except ImportError:
    sys.exit("Needs the segno QR library: pip install segno")

NS = "urn:dslforum-org:service:"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def secrets():
    vals = {}
    path = os.path.join(ROOT, "firmware", "include", "secrets.h")
    if os.path.exists(path):
        for k, v in re.findall(r'#define\s+(\w+)\s+"([^"]*)"', open(path, encoding="utf-8").read()):
            vals[k] = v
    for k in ("ROUTER_HOST", "ROUTER_USER", "ROUTER_PASS"):
        if os.environ.get(k):
            vals[k] = os.environ[k]
    missing = [k for k in ("ROUTER_HOST", "ROUTER_USER", "ROUTER_PASS") if not vals.get(k)]
    if missing:
        sys.exit("Missing %s (set them in the environment or in firmware/include/secrets.h)" % ", ".join(missing))
    return vals


class Router:
    def __init__(self, host, user, password, timeout=6):
        self.base = "http://%s:49000" % host
        pm = urllib.request.HTTPPasswordMgrWithDefaultRealm()
        pm.add_password(None, self.base, user, password)
        self.opener = urllib.request.build_opener(urllib.request.HTTPDigestAuthHandler(pm))
        self.timeout = timeout

    def call(self, n, action):
        stype = NS + "WLANConfiguration:%d" % n
        body = ('<?xml version="1.0" encoding="utf-8"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"'
                ' s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><u:%s xmlns:u="%s"/>'
                "</s:Body></s:Envelope>" % (action, stype)).encode()
        req = urllib.request.Request(self.base + "/upnp/control/wlanconfig%d" % n, data=body, method="POST",
                                     headers={"Content-Type": 'text/xml; charset="utf-8"',
                                              "SOAPAction": '"%s#%s"' % (stype, action)})
        with self.opener.open(req, timeout=self.timeout) as r:
            root = ET.fromstring(r.read())
        return {el.tag.rsplit("}", 1)[-1]: (el.text or "") for el in root.iter()}

    def wlan(self, n):
        info = self.call(n, "GetInfo")
        keys = self.call(n, "GetSecurityKeys")
        return {"ssid": info.get("NewSSID", ""), "enabled": info.get("NewEnable") == "1",
                "beacon": info.get("NewBeaconType", ""), "key": keys.get("NewKeyPassphrase", "")}


def wifi_qr(ssid, key, beacon):
    esc = lambda v: re.sub(r'([\\;,:"])', r"\\\1", v)
    t = "SAE" if beacon == "WPA3" else "WPA"  # WPA covers WPA2 and WPA2/WPA3 mixed
    qr = segno.make_qr("WIFI:T:%s;S:%s;P:%s;;" % (t, esc(ssid), esc(key)), error="m")
    return qr.svg_inline(border=0, omitsize=True, dark="#1d1424")


def spaced(key):
    """Show the key in groups of 4 so it is easier to type; the QR has the exact key."""
    return " ".join(key[i:i + 4] for i in range(0, len(key), 4))


CSS = """
@page { size: A4; margin: 10mm; }
* { box-sizing: border-box; }
body { margin: 0; font-family: "Segoe UI", Arial, sans-serif; color: #1d1424; background: #fff; }
.note { font-size: 9pt; color: #6b6070; margin: 0 0 6mm; }
.row { display: flex; gap: 4mm; margin-bottom: 5mm; }
.cut { border: 0.3mm dashed #b9afc0; padding: 1mm; }
.sticker { width: 85mm; height: 55mm; border-radius: 3mm; background: #fff; border: 0.6mm solid #1d1424;
  padding: 4mm; display: flex; gap: 4mm; }
.sticker .qr { width: 30mm; flex: none; display: flex; flex-direction: column; align-items: center; justify-content: center; }
.sticker .qr svg { width: 30mm; height: 30mm; }
.sticker .txt { flex: 1; min-width: 0; display: flex; flex-direction: column; justify-content: center; }
.lbl { font-size: 6.5pt; text-transform: uppercase; letter-spacing: 0.08em; color: #6b6070; margin-top: 1.6mm; }
.val { font-size: 10pt; font-weight: 600; overflow-wrap: anywhere; }
.key { font-family: Consolas, "DejaVu Sans Mono", monospace; font-size: 10.5pt; font-weight: 700; overflow-wrap: anywhere; }
.scan { font-size: 6.5pt; color: #6b6070; margin-top: 1.5mm; }
.head { font-size: 11pt; font-weight: 700; }
.card { width: 186mm; height: 125mm; border-radius: 5mm; border: 0.8mm solid #1d1424; padding: 9mm;
  display: flex; gap: 9mm; align-items: center; }
.card .qr { width: 84mm; flex: none; text-align: center; }
.card .qr svg { width: 84mm; height: 84mm; }
.card .txt { flex: 1; min-width: 0; }
.card .head { font-size: 28pt; line-height: 1.1; }
.card .sub { font-size: 11pt; color: #6b6070; margin: 2mm 0 5mm; }
.card .lbl { font-size: 9pt; margin-top: 4mm; }
.card .val { font-size: 17pt; }
.card .key { font-size: 19pt; }
.card .scan { font-size: 9pt; margin-top: 2.5mm; }
.card .foot { font-size: 8pt; color: #6b6070; margin-top: 5mm; }
@media print { .note { display: none; } }
"""


def router_sticker(m):
    return """<div class="cut"><div class="sticker">
  <div class="qr">%s<div class="scan">scan to join</div></div>
  <div class="txt">
    <div class="head">Home Wi-Fi</div>
    <div class="lbl">Network</div><div class="val">%s</div>
    <div class="lbl">Password (type without spaces)</div><div class="key">%s</div>
    <div class="lbl">Router settings</div><div class="val">http://fritz.box</div>
  </div></div></div>""" % (wifi_qr(m["ssid"], m["key"], m["beacon"]), html.escape(m["ssid"]),
                           html.escape(spaced(m["key"])))


def big_card(g):
    return """<div class="cut"><div class="card">
  <div class="qr">%s<div class="scan">Point your phone camera here to join</div></div>
  <div class="txt">
    <div class="head">Wi-Fi</div>
    <div class="sub">Scan the code, or pick the network and type the password.</div>
    <div class="lbl">Network</div><div class="val">%s</div>
    <div class="lbl">Password</div><div class="key">%s</div>
    <div class="foot">Spaces are only for reading &ndash; type the password without them.</div>
  </div></div></div>""" % (wifi_qr(g["ssid"], g["key"], g["beacon"]), html.escape(g["ssid"]),
                           html.escape(spaced(g["key"])))


def find_browser():
    for name in ("msedge", "chrome", "google-chrome", "chromium"):
        if shutil.which(name):
            return shutil.which(name)
    for path in (r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
                 r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
                 r"C:\Program Files\Google\Chrome\Application\chrome.exe"):
        if os.path.exists(path):
            return path
    return None


def to_pdf(html_path, pdf_path):
    browser = find_browser()
    if not browser:
        return False
    url = "file:///" + os.path.abspath(html_path).replace("\\", "/")
    subprocess.run([browser, "--headless=new", "--disable-gpu", "--no-pdf-header-footer",
                    "--print-to-pdf=" + os.path.abspath(pdf_path), url],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
    return os.path.exists(pdf_path) and os.path.getsize(pdf_path) > 1000


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=os.path.join(os.path.expanduser("~"), "Documents", "wifi-stickers.html"))
    a = ap.parse_args()
    if os.path.abspath(a.out).startswith(ROOT + os.sep):
        sys.exit("Refusing to write Wi-Fi keys inside the repo: choose --out outside %s" % ROOT)

    s = secrets()
    r = Router(s["ROUTER_HOST"], s["ROUTER_USER"], s["ROUTER_PASS"])
    main_net = r.wlan(1)
    if not main_net["key"]:
        sys.exit("The router did not return a Wi-Fi key (does this user have the right to read Wi-Fi settings?)")

    small = router_sticker(main_net)
    page = ["<!doctype html><html><head><meta charset='utf-8'><title>Wi-Fi stickers</title><style>%s</style></head><body>" % CSS,
            "<p class='note'>Print at 100 % (actual size). Cut along the dashed lines. "
            "Made from the router's current settings.</p>",
            "<div class='row'>%s%s</div>" % (small, small),
            "<div class='row'>%s</div>" % big_card(main_net),
            "<div class='row'>%s%s</div>" % (small, small),
            "</body></html>"]
    with open(a.out, "w", encoding="utf-8") as f:
        f.write("\n".join(page))
    pdf = os.path.splitext(a.out)[0] + ".pdf"
    if os.path.exists(pdf):
        os.remove(pdf)
    made = to_pdf(a.out, pdf)
    print("Wrote %s%s (key: %d characters)" % (a.out, (" and " + pdf) if made else " (no Edge/Chrome found for the PDF)",
                                              len(main_net["key"])))


if __name__ == "__main__":
    main()
