#!/usr/bin/env python3
"""Read-only TR-064 probe: checks the names the firmware expects against a router.

Lists every service in the router's tr64desc.xml, then runs the read calls the
screen uses and prints what came back. It never changes anything on the router
(no reconnect, reboot or password changes). Wi-Fi keys are masked unless
--show-secrets is given.

  python tools/router_probe.py --host 192.168.178.1 --user screen-user
  python tools/router_probe.py --host 127.0.0.1 --port 49000      (the mock)

The password is read from the ROUTER_PASS environment variable, or asked for.
Paste the output into docs/router-tr064.md (after removing anything private).
"""

import argparse
import getpass
import os
import re
import sys
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET

NS = "urn:dslforum-org:service:"
SECRET_FIELDS = {"NewKeyPassphrase", "NewPreSharedKey", "NewWEPKey0", "NewWEPKey1", "NewWEPKey2", "NewWEPKey3"}

# (service, action, args) the firmware relies on. All read-only.
CALLS = [
    ("DeviceInfo:1", "GetInfo", {}),
    # A FRITZ!Box lists both; the unused one faults (401 on a 5690 Pro, see docs/router-tr064.md).
    ("WANPPPConnection:1", "GetStatusInfo", {}),
    ("WANPPPConnection:1", "GetExternalIPAddress", {}),
    ("WANIPConnection:1", "GetStatusInfo", {}),
    ("WANIPConnection:1", "GetExternalIPAddress", {}),
    ("WANCommonInterfaceConfig:1", "GetCommonLinkProperties", {}),
    ("WANCommonInterfaceConfig:1", "GetTotalBytesReceived", {}),
    ("WANCommonInterfaceConfig:1", "GetTotalBytesSent", {}),
    ("Hosts:1", "GetHostNumberOfEntries", {}),
    ("Hosts:1", "GetGenericHostEntry", {"NewIndex": "0"}),
]


def local(tag):
    return tag.rsplit("}", 1)[-1]


def envelope(stype, action, args):
    body = "".join("<%s>%s</%s>" % (k, v, k) for k, v in args.items())
    return ('<?xml version="1.0" encoding="utf-8"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><u:%s xmlns:u="%s">%s</u:%s>'
            "</s:Body></s:Envelope>" % (action, stype, body, action)).encode()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=49000)
    ap.add_argument("--user", default="screen-user")
    ap.add_argument("--show-secrets", action="store_true")
    ap.add_argument("--timeout", type=float, default=5)
    a = ap.parse_args()
    password = os.environ.get("ROUTER_PASS") or getpass.getpass("Router password for %s: " % a.user)
    base = "http://%s:%d" % (a.host, a.port)

    try:
        with urllib.request.urlopen(base + "/tr64desc.xml", timeout=a.timeout) as r:
            desc = ET.fromstring(r.read())
    except (urllib.error.URLError, OSError, ET.ParseError) as e:
        sys.exit("Could not read %s/tr64desc.xml: %s" % (base, e))

    services = {}
    for el in desc.iter():
        if local(el.tag) == "service":
            f = {local(c.tag): (c.text or "") for c in el}
            services[f.get("serviceType", "")] = f.get("controlURL", "")
    print("== %d services in tr64desc.xml" % len(services))
    for st in sorted(services):
        print("  %-60s %s" % (st, services[st]))

    pm = urllib.request.HTTPPasswordMgrWithDefaultRealm()
    pm.add_password(None, base, a.user, password)
    opener = urllib.request.build_opener(urllib.request.HTTPDigestAuthHandler(pm))

    calls = list(CALLS)
    for st in sorted(services):
        m = re.match(re.escape(NS) + r"(WLANConfiguration:\d+)$", st)
        if m:
            calls += [(m.group(1), "GetInfo", {}), (m.group(1), "GetSecurityKeys", {})]

    print("\n== calls the firmware expects")
    missing = 0
    for svc, action, args in calls:
        stype = NS + svc
        label = "%s#%s" % (svc, action)
        if stype not in services:
            print("\n[MISSING SERVICE] %s" % label)
            missing += 1
            continue
        req = urllib.request.Request(base + services[stype], data=envelope(stype, action, args), method="POST",
                                     headers={"Content-Type": 'text/xml; charset="utf-8"',
                                              "SOAPAction": '"%s#%s"' % (stype, action)})
        try:
            with opener.open(req, timeout=a.timeout) as r:
                root = ET.fromstring(r.read())
        except urllib.error.HTTPError as e:
            body = e.read().decode(errors="replace")
            code = re.search(r"<errorCode>(\d+)</errorCode>", body)
            print("\n[HTTP %d%s] %s" % (e.code, (" fault %s" % code.group(1)) if code else "", label))
            missing += 1
            continue
        except (urllib.error.URLError, OSError) as e:
            print("\n[ERROR] %s: %s" % (label, e))
            missing += 1
            continue
        print("\n[OK] %s" % label)
        for el in root.iter():
            if local(el.tag) == action + "Response":
                for c in el:
                    v = c.text or ""
                    if local(c.tag) in SECRET_FIELDS and v and not a.show_secrets:
                        v = "*** (%d chars)" % len(v)
                    print("  %-34s %s" % (local(c.tag), v))
    print("\n== %d of %d calls failed or missing" % (missing, len(calls)))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
