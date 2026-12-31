#!/usr/bin/env python3
"""Mock TR-064 router for router_screen development.

Speaks enough TR-064 (HTTP digest auth + SOAP) for the firmware's client to be
built and tested without a real router. Python 3.8+, standard library only.

Service and action names follow AVM's published TR-064 documentation as
*expected* behaviour. They are not verified against a real FRITZ!Box yet; see
docs/router-tr064.md. All data is made-up example data.

Scenarios (switch with --scenario or GET /_mock/scenario?name=...):
  normal    WAN connected, traffic moves around 5-35 % of the line rate
  slow      WAN connected, low traffic, every reply delayed (--slow-delay)
  wan_down  router answers, WAN disconnected, counters frozen
  silent    router accepts connections but never replies
  rebooting connections dropped for --reboot-secs, then the router comes back
            with uptime 0 and counters reset; WAN takes a few seconds to sync.
            For the last --busy-secs of the reboot it answers HTTP 404
            (web server up, TR-064 not ready yet). A FRITZ!Box 5690 Pro did
            this for ~5 s at the end of a ~72 s reboot (2026-12-04)

WAN connection service (--wan-mode): a FRITZ!Box lists both WANPPPConnection:1
and WANIPConnection:1. On PPPoE lines (typical for DSL) the PPP one is expected
to carry the real state; the unused one answers SOAP fault 401 (seen on a
FRITZ!Box 5690 Pro without a line, 2026-12-04). --wan-mode ip swaps them.

Control endpoints (no auth, mock only):
  GET /_mock/state                 JSON snapshot of the mock's state
  GET /_mock/scenario?name=<name>  switch scenario
"""

import argparse
import hashlib
import json
import random
import secrets
import threading
import time
import xml.etree.ElementTree as ET
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

SCENARIOS = ("normal", "slow", "wan_down", "silent", "rebooting")
WAN_MODES = ("ppp", "ip")
REALM = "HTTPS Access"  # the realm a FRITZ!Box 5690 Pro sends (seen 2026-12-04)
NS = "urn:dslforum-org:service:"
WRAP = 2 ** 32
GUEST_WLAN = 4  # WLANConfiguration instance of the guest network (FRITZ!Box 5690 Pro)

# Line rates in bit/s, matching the simulator's BASE table (Mbit/s).
# Router event log in GetInfo (NewDeviceLog), newest first, FRITZ!OS 8.55 wording
# (5690 Pro, 2026-12-31) with documentation addresses: one complete DSL drop.
DEVICE_LOG = "\n".join([
    "27.12.26 03:01:31 Internet connection established successfully. IP address: 203.0.113.7",
    "27.12.26 03:01:22 DSL is available (DSL synchronized with 116800/36999 kbit/s).",
    "27.12.26 03:00:22 DSL synchronization starting (training).",
    "27.12.26 03:00:05 DSL not responding (no DSL synchronization).",
    "26.12.26 18:00:00 Login to the FRITZ!Box user interface from IP address 192.0.2.10.",
])

LINES = {
    "dsl": (87_000_000, 37_000_000, "DSL"),
    "fibre500": (500_000_000, 250_000_000, "PON"),
    "fibre": (940_000_000, 470_000_000, "PON"),
}

# Example devices (same names as the simulator). Interface types are guesses.
DEVICES = [
    ("Laptop", "Ethernet", True, False),
    ("Phone", "802.11", True, False),
    ("Phone-2", "802.11", True, False),
    ("Dashboard-tablet", "802.11", True, False),
    ("Kids-tablet", "802.11", True, False),
    ("Living-room-TV", "802.11", True, False),
    ("Access-point", "Ethernet", True, False),
    ("Repeater", "Ethernet", True, False),
    ("NAS", "Ethernet", True, False),
    ("Printer", "802.11", True, False),
    ("Washing-machine", "802.11", True, False),
    ("Doorbell", "802.11", True, False),
    ("Thermostat", "802.11", True, False),
    ("Smart-plug", "802.11", True, False),
    ("Guest-phone", "802.11", True, True),
    ("Old-laptop", "Ethernet", False, False),
]


def md5(s):
    return hashlib.md5(s.encode("utf-8")).hexdigest()


def xml_escape(s):
    return (str(s).replace("&", "&amp;").replace("<", "&lt;")
            .replace(">", "&gt;").replace('"', "&quot;"))


class SoapFault(Exception):
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code
        self.text = text


class Router:
    """The mock's state. All methods are called under self.lock."""

    def __init__(self, scenario="normal", line="dsl", reboot_secs=20.0,
                 wan_sync_secs=5.0, counter_start=WRAP - 200_000_000, seed=None,
                 wan_mode="ppp", busy_secs=0.0):
        self.lock = threading.RLock()
        self.rng = random.Random(seed)
        self.line = line
        self.reboot_secs = reboot_secs
        self.wan_sync_secs = wan_sync_secs
        self.counter_start = counter_start
        if wan_mode not in WAN_MODES:
            raise ValueError("unknown wan mode: %s" % wan_mode)
        self.wan_mode = wan_mode
        self.busy_secs = busy_secs
        # Router firmware update (UserInterface:1), like a FRITZ!Box 5690 Pro on
        # FRITZ!OS 8.51 (read 2026-12-16). set_update_available() offers a version.
        self.fw = "279.08.51"
        self.update_mode = "all"
        self.update_version = ""
        self.scenario = "normal"
        self.ext_ip_n = 1
        # Same layout as a FRITZ!Box 5690 Pro (probe, 2026-12-04): one main
        # network on three bands, then the guest network as instance 4.
        self.wlan = {
            1: {"ssid": "Maple-Window", "enable": True, "channel": 6, "key": "example-key-24"},
            2: {"ssid": "Maple-Window", "enable": True, "channel": 36, "key": "example-key-5"},
            3: {"ssid": "Maple-Window", "enable": True, "channel": 5, "key": "example-key-6"},
            GUEST_WLAN: {"ssid": "Maple-Guest", "enable": True, "channel": 6, "key": "guest-example-1"},
        }
        self.hosts = [dict(name=n, iface=i, active=a, guest=g) for n, i, a, g in DEVICES]
        self._boot(time.monotonic(), counters=counter_start)
        self.wan_up_at = self.boot_time  # already online when the mock starts
        self.reboot_until = 0.0
        self.set_scenario(scenario)

    # -- time-driven state ------------------------------------------------
    def _boot(self, now, counters):
        self.boot_time = now
        self.rx = float(counters)  # bytes, unwrapped
        self.tx = float(counters) * 0.4
        self.last_tick = now
        self.rate_dn = 0.0  # bit/s
        self.rate_up = 0.0
        self.wan_up_at = now + self.wan_sync_secs if self.wan_sync_secs else now

    def set_scenario(self, name):
        if name not in SCENARIOS:
            raise ValueError("unknown scenario: %s" % name)
        now = time.monotonic()
        self.tick(now)
        if name == "rebooting":
            self.reboot_until = now + self.reboot_secs
        elif self.scenario == "wan_down" and name != "wan_down":
            self.wan_up_at = now + self.wan_sync_secs  # line resyncs
        self.scenario = name

    def tick(self, now):
        if self.scenario == "rebooting" and now >= self.reboot_until:
            self._boot(self.reboot_until, counters=0)
            self.scenario = "normal"
        dt = now - self.last_tick
        self.last_tick = now
        if dt <= 0:
            return
        if not self.wan_connected(now) or self.scenario in ("rebooting",):
            self.rate_dn = self.rate_up = 0.0
            return
        dn_max, up_max, _ = LINES[self.line]
        fac = 0.25 if self.scenario == "slow" else 1.0
        # Random walk towards a target share of the line, like the simulator.
        for attr, mx in (("rate_dn", dn_max * fac), ("rate_up", up_max * fac)):
            target = mx * (0.05 + self.rng.random() * 0.3)
            cur = getattr(self, attr)
            setattr(self, attr, cur + (target - cur) * min(1.0, dt / 2))
        self.rx += self.rate_dn / 8 * dt
        self.tx += self.rate_up / 8 * dt

    def wan_connected(self, now):
        return self.scenario not in ("wan_down", "rebooting") and now >= self.wan_up_at

    def reboot_phase(self, now):
        """None when not rebooting, else "down" (no reply) or "busy" (HTTP 404)."""
        if self.scenario != "rebooting":
            return None
        return "busy" if now >= self.reboot_until - self.busy_secs else "down"

    def wan_status(self, now):
        if self.scenario == "wan_down":
            return "Disconnected"
        return "Connected" if now >= self.wan_up_at else "Connecting"

    def snapshot(self):
        now = time.monotonic()
        self.tick(now)
        return {
            "scenario": self.scenario,
            "wan_mode": self.wan_mode,
            "line": self.line,
            "uptime_s": int(now - self.boot_time),
            "wan": self.wan_status(now),
            "rate_dn_bps": round(self.rate_dn),
            "rate_up_bps": round(self.rate_up),
            "bytes_rx_32": int(self.rx) % WRAP,
            "bytes_tx_32": int(self.tx) % WRAP,
            "reboot_left_s": max(0.0, round(self.reboot_until - now, 1)) if self.scenario == "rebooting" else 0,
        }

    # -- SOAP actions ------------------------------------------------------
    def handle(self, service, action, args):
        now = time.monotonic()
        self.tick(now)
        key = (service, action)
        dn_max, up_max, access = LINES[self.line]
        connected = self.wan_connected(now)

        if key == ("DeviceInfo:1", "GetInfo"):
            return [("NewManufacturerName", "Mock"), ("NewModelName", "Mock Router"),
                    ("NewDescription", "router_screen mock"), ("NewProductClass", "Mock"),
                    ("NewSerialNumber", "000000000000"), ("NewSoftwareVersion", "0.0.1-mock"),
                    ("NewHardwareVersion", "mock-1"), ("NewSpecVersion", "1.0"),
                    ("NewProvisioningCode", ""), ("NewUpTime", int(now - self.boot_time)),
                    ("NewDeviceLog", DEVICE_LOG)]

        if service in ("WANPPPConnection:1", "WANIPConnection:1"):
            active = service == ("WANPPPConnection:1" if self.wan_mode == "ppp" else "WANIPConnection:1")
            if not active and action in ("GetStatusInfo", "GetExternalIPAddress"):
                raise SoapFault(401, "Invalid Action")  # like the real router
            if action == "GetStatusInfo":
                st = self.wan_status(now)
                return [("NewConnectionStatus", st),
                        ("NewLastConnectionError", "ERROR_NONE" if st != "Disconnected" else "ERROR_NO_CARRIER"),
                        ("NewUptime", int(now - self.wan_up_at) if connected else 0)]
            if action == "GetExternalIPAddress":
                # 203.0.113.0/24 is a documentation range (RFC 5737).
                ok = active and connected
                return [("NewExternalIPAddress", "203.0.113.%d" % self.ext_ip_n if ok else "0.0.0.0")]
            if action == "ForceTermination":
                if self.scenario == "wan_down" or not active:
                    raise SoapFault(501, "Action Failed")
                self.wan_up_at = now + max(3.0, self.wan_sync_secs)
                self.ext_ip_n = self.ext_ip_n % 250 + 1
                return []

        if key == ("WANCommonInterfaceConfig:1", "GetCommonLinkProperties"):
            phys = "Down" if self.scenario == "wan_down" else ("Up" if connected else "Initializing")
            return [("NewWANAccessType", access),
                    ("NewLayer1UpstreamMaxBitRate", up_max if phys == "Up" else 0),
                    ("NewLayer1DownstreamMaxBitRate", dn_max if phys == "Up" else 0),
                    ("NewPhysicalLinkStatus", phys)]
        # Standard counters are 32 bit and wrap; the mock starts near the wrap on purpose.
        if key == ("WANCommonInterfaceConfig:1", "GetTotalBytesReceived"):
            return [("NewTotalBytesReceived", int(self.rx) % WRAP)]
        if key == ("WANCommonInterfaceConfig:1", "GetTotalBytesSent"):
            return [("NewTotalBytesSent", int(self.tx) % WRAP)]

        if key == ("Hosts:1", "GetHostNumberOfEntries"):
            return [("NewHostNumberOfEntries", len(self.hosts))]
        if key == ("Hosts:1", "GetGenericHostEntry"):
            try:
                i = int(args.get("NewIndex", ""))
            except ValueError:
                raise SoapFault(402, "Invalid Args")
            if not 0 <= i < len(self.hosts):
                raise SoapFault(713, "SpecifiedArrayIndexInvalid")
            h = self.hosts[i]
            sub = 179 if h["guest"] else 178
            return [("NewIPAddress", "192.168.%d.%d" % (sub, 20 + i)), ("NewAddressSource", "DHCP"),
                    ("NewLeaseTimeRemaining", 0), ("NewMACAddress", "02:00:00:00:00:%02X" % i),
                    ("NewInterfaceType", h["iface"]), ("NewActive", 1 if h["active"] else 0),
                    ("NewHostName", h["name"])]

        if service.startswith("WLANConfiguration:"):
            n = int(service.split(":")[1])
            if n not in self.wlan:
                raise SoapFault(401, "Invalid Action")
            w = self.wlan[n]
            if action == "GetInfo":
                return [("NewEnable", 1 if w["enable"] else 0), ("NewStatus", "Up" if w["enable"] else "Disabled"),
                        ("NewChannel", w["channel"]), ("NewSSID", w["ssid"]),
                        ("NewBeaconType", "11i"), ("NewStandard", "ax")]
            if action == "GetSecurityKeys":
                return [("NewWEPKey0", ""), ("NewWEPKey1", ""), ("NewWEPKey2", ""), ("NewWEPKey3", ""),
                        ("NewPreSharedKey", ""), ("NewKeyPassphrase", w["key"])]
            if action == "SetSecurityKeys":
                key_ = args.get("NewKeyPassphrase", "")
                if not 8 <= len(key_) <= 63:
                    raise SoapFault(402, "Invalid Args")
                w["key"] = key_
                if n == GUEST_WLAN:  # guest network: every guest has to rejoin
                    for h in self.hosts:
                        if h["guest"]:
                            h["active"] = False
                return []
            if action == "SetEnable":
                w["enable"] = args.get("NewEnable", "1") in ("1", "true")
                return []

        if service == "UserInterface:1":
            if action == "GetInfo":
                return [("NewUpgradeAvailable", "1" if self.update_version else "0"),
                        ("NewPasswordRequired", "0"), ("NewPasswordUserSelectable", "1"),
                        ("NewWarrantyDate", "0001-01-01T00:00:00"),
                        ("NewX_AVM-DE_Version", self.update_version), ("NewX_AVM-DE_DownloadURL", ""),
                        ("NewX_AVM-DE_InfoURL", ""), ("NewX_AVM-DE_UpdateState", "Stopped"),
                        ("NewX_AVM-DE_BuildType", "Release"), ("NewX_AVM-DE_SetupAssistantStatus", "0")]
            if action == "X_AVM-DE_GetInfo":
                return [("NewX_AVM-DE_AutoUpdateMode", self.update_mode), ("NewX_AVM-DE_UpdateTime", ""),
                        ("NewX_AVM-DE_LastFwVersion", ""), ("NewX_AVM-DE_LastInfoUrl", ""),
                        ("NewX_AVM-DE_CurrentFwVersion", self.fw), ("NewX_AVM-DE_UpdateSuccessful", "unknown")]
            if action == "X_AVM-DE_SetConfig":
                mode = args.get("NewX_AVM-DE_AutoUpdateMode", "")
                if mode not in ("notify", "important", "all"):  # the 5690 Pro refuses "check" and "off" (402)
                    raise SoapFault(402, "Invalid Args")
                self.update_mode = mode
                return []
            if action == "X_AVM-DE_CheckUpdate":
                return []
            if action == "X_AVM-DE_DoUpdate":
                if not self.update_version:
                    return [("NewUpgradeAvailable", "0"), ("NewX_AVM-DE_UpdateState", "Stopped")]
                self.fw, self.update_version = self.update_version, ""
                threading.Timer(0.5, self._reboot_now).start()  # installs, then restarts
                return [("NewUpgradeAvailable", "1"), ("NewX_AVM-DE_UpdateState", "Started")]

        if key == ("DeviceConfig:1", "Reboot"):
            # Reply first, then go down shortly after, like a real router.
            threading.Timer(0.5, self._reboot_now).start()
            return []

        raise SoapFault(401, "Invalid Action")

    def _reboot_now(self):
        with self.lock:
            self.set_scenario("rebooting")


SERVICES = [
    # (service type suffix, control URL, device it lives under)
    ("DeviceInfo:1", "/upnp/control/deviceinfo", "root"),
    ("DeviceConfig:1", "/upnp/control/deviceconfig", "root"),
    ("UserInterface:1", "/upnp/control/userif", "root"),
    ("Hosts:1", "/upnp/control/hosts", "lan"),
    ("WLANConfiguration:1", "/upnp/control/wlanconfig1", "lan"),
    ("WLANConfiguration:2", "/upnp/control/wlanconfig2", "lan"),
    ("WLANConfiguration:3", "/upnp/control/wlanconfig3", "lan"),
    ("WLANConfiguration:4", "/upnp/control/wlanconfig4", "lan"),
    ("WANCommonInterfaceConfig:1", "/upnp/control/wancommonifconfig1", "wan"),
    ("WANPPPConnection:1", "/upnp/control/wanpppconn1", "wanconn"),
    ("WANIPConnection:1", "/upnp/control/wanipconnection1", "wanconn"),
]
CONTROL = {url: svc for svc, url, _ in SERVICES}


def _services_xml(where):
    out = []
    for svc, url, dev in SERVICES:
        if dev != where:
            continue
        name = url.rsplit("/", 1)[1]
        out.append("<service><serviceType>%s%s</serviceType><serviceId>urn:mock:serviceId:%s</serviceId>"
                   "<controlURL>%s</controlURL><eventSubURL>/upnp/control/%s</eventSubURL>"
                   "<SCPDURL>/%sSCPD.xml</SCPDURL></service>" % (NS, svc, name, url, name, name))
    return "<serviceList>%s</serviceList>" % "".join(out)


# Nested like a real gateway description, so clients must search the whole tree.
DESC_XML = (
    '<?xml version="1.0"?>\n<root xmlns="urn:dslforum-org:device-1-0">'
    "<specVersion><major>1</major><minor>0</minor></specVersion>"
    "<device><deviceType>urn:dslforum-org:device:InternetGatewayDevice:1</deviceType>"
    "<friendlyName>Mock Router</friendlyName><manufacturer>Mock</manufacturer>"
    "<modelName>Mock Router</modelName>" + _services_xml("root") +
    "<deviceList>"
    "<device><deviceType>urn:dslforum-org:device:LANDevice:1</deviceType>" + _services_xml("lan") + "</device>"
    "<device><deviceType>urn:dslforum-org:device:WANDevice:1</deviceType>" + _services_xml("wan") +
    "<deviceList><device><deviceType>urn:dslforum-org:device:WANConnectionDevice:1</deviceType>" +
    _services_xml("wanconn") + "</device></deviceList></device>"
    "</deviceList></device></root>\n"
)


def soap_response(service, action, values):
    body = "".join("<%s>%s</%s>" % (k, xml_escape(v), k) for k, v in values)
    return ('<?xml version="1.0"?>\n<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
            '<u:%sResponse xmlns:u="%s%s">%s</u:%sResponse></s:Body></s:Envelope>\n'
            % (action, NS, service, body, action))


def soap_fault(code, text):
    return ('<?xml version="1.0"?>\n<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><s:Fault>'
            "<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>"
            '<UPnPError xmlns="urn:dslforum-org:control-1-0"><errorCode>%d</errorCode>'
            "<errorDescription>%s</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>\n"
            % (code, xml_escape(text)))


def parse_digest(header):
    """Parse 'Digest k=v, k="v"' into a dict. Returns None if not digest."""
    if not header or not header.lower().startswith("digest "):
        return None
    s, out, i = header[7:], {}, 0
    while i < len(s):
        while i < len(s) and s[i] in " ,":
            i += 1
        eq = s.find("=", i)
        if eq < 0:
            break
        k = s[i:eq].strip().lower()
        i = eq + 1
        if i < len(s) and s[i] == '"':
            end = i + 1
            val = []
            while end < len(s) and s[end] != '"':
                if s[end] == "\\" and end + 1 < len(s):
                    end += 1
                val.append(s[end])
                end += 1
            out[k] = "".join(val)
            i = end + 1
        else:
            end = s.find(",", i)
            end = len(s) if end < 0 else end
            out[k] = s[i:end].strip()
            i = end
    return out


class Handler(BaseHTTPRequestHandler):
    server_version = "MockRouter/1.0"
    # The server object carries: router, user, password, nonces, slow_delay, silent_hold, quiet

    def log_message(self, fmt, *args):
        if not self.server.quiet:
            super().log_message(fmt, *args)

    def _send(self, code, body, ctype='text/xml; charset="utf-8"', extra=()):
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Connection", "close")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def _misbehave(self):
        """Apply the scenario's network behaviour. Returns True if the request was swallowed."""
        r = self.server.router
        with r.lock:
            r.tick(time.monotonic())
            scn = r.scenario
        if scn == "silent":
            # Hold the connection open without answering, then drop it.
            deadline = time.monotonic() + self.server.silent_hold
            while time.monotonic() < deadline:
                with r.lock:
                    if r.scenario != "silent":
                        break
                time.sleep(0.1)
            self.close_connection = True
            return True
        if scn == "rebooting":
            with r.lock:
                phase = r.reboot_phase(time.monotonic())
            if phase == "busy":
                self._send(404, "not found", "text/plain")
            self.close_connection = True  # "down": drop without a reply
            return True
        if scn == "slow" and self.server.slow_delay:
            time.sleep(self.server.slow_delay)
        return False

    def do_GET(self):
        u = urlparse(self.path)
        if u.path == "/_mock/state":
            with self.server.router.lock:
                return self._send(200, json.dumps(self.server.router.snapshot()), "application/json")
        if u.path == "/_mock/scenario":
            name = parse_qs(u.query).get("name", [""])[0]
            try:
                with self.server.router.lock:
                    self.server.router.set_scenario(name)
                    return self._send(200, json.dumps(self.server.router.snapshot()), "application/json")
            except ValueError as e:
                return self._send(400, json.dumps({"error": str(e)}), "application/json")
        if self._misbehave():
            return
        if u.path == "/tr64desc.xml":
            return self._send(200, DESC_XML)
        self._send(404, "not found", "text/plain")

    def _check_auth(self):
        d = parse_digest(self.headers.get("Authorization"))
        if not d or d.get("nonce") not in self.server.nonces:
            return False
        if d.get("username") != self.server.user or d.get("realm") != REALM:
            return False
        ha1 = md5("%s:%s:%s" % (self.server.user, REALM, self.server.password))
        ha2 = md5("POST:%s" % d.get("uri", ""))
        if d.get("qop"):
            expect = md5(":".join([ha1, d["nonce"], d.get("nc", ""), d.get("cnonce", ""), d["qop"], ha2]))
        else:
            expect = md5("%s:%s:%s" % (ha1, d["nonce"], ha2))
        return secrets.compare_digest(expect, d.get("response", ""))

    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length) if length else b""
        if self._misbehave():
            return
        u = urlparse(self.path)
        svc = CONTROL.get(u.path)
        if not svc:
            return self._send(404, "not found", "text/plain")
        if not self._check_auth():
            nonce = secrets.token_hex(16)
            with self.server.router.lock:
                self.server.nonces.add(nonce)
            chal = 'Digest realm="%s", nonce="%s", algorithm=MD5, qop="auth"' % (REALM, nonce)
            return self._send(401, "unauthorized", "text/plain", [("WWW-Authenticate", chal)])
        soap_action = (self.headers.get("SOAPAction") or "").strip('"')
        stype, _, action = soap_action.partition("#")
        if stype != NS + svc or not action:
            return self._send(500, soap_fault(401, "Invalid Action"))
        args = {}
        try:
            root = ET.fromstring(body)
            for el in root.iter():
                if el.tag.rsplit("}", 1)[-1] == action:
                    for child in el:
                        args[child.tag.rsplit("}", 1)[-1]] = child.text or ""
                    break
        except ET.ParseError:
            return self._send(500, soap_fault(402, "Invalid Args"))
        try:
            with self.server.router.lock:
                values = self.server.router.handle(svc, action, args)
        except SoapFault as f:
            return self._send(500, soap_fault(f.code, f.text))
        self._send(200, soap_response(svc, action, values))


class MockServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, addr, router, user, password, slow_delay=0.8, silent_hold=30.0, quiet=False):
        super().__init__(addr, Handler)
        self.router = router
        self.user = user
        self.password = password
        self.nonces = set()
        self.slow_delay = slow_delay
        self.silent_hold = silent_hold
        self.quiet = quiet


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1", help="address to listen on (default 127.0.0.1; use 0.0.0.0 for the board)")
    ap.add_argument("--port", type=int, default=49000)
    ap.add_argument("--user", default="screen-user")
    ap.add_argument("--password", default="screen-user-password")
    ap.add_argument("--scenario", choices=SCENARIOS, default="normal")
    ap.add_argument("--line", choices=sorted(LINES), default="dsl")
    ap.add_argument("--reboot-secs", type=float, default=20.0)
    ap.add_argument("--wan-sync-secs", type=float, default=5.0)
    ap.add_argument("--busy-secs", type=float, default=5.0, help="last part of a reboot answered with HTTP 404 (s)")
    ap.add_argument("--wan-mode", choices=WAN_MODES, default="ppp", help="which WAN connection service carries the state")
    ap.add_argument("--slow-delay", type=float, default=0.8, help="reply delay in the slow scenario (s)")
    ap.add_argument("--silent-hold", type=float, default=30.0, help="how long a silent request is held open (s)")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()
    router = Router(a.scenario, a.line, a.reboot_secs, a.wan_sync_secs, wan_mode=a.wan_mode, busy_secs=a.busy_secs)
    srv = MockServer((a.host, a.port), router, a.user, a.password, a.slow_delay, a.silent_hold, a.quiet)
    print("mock router on http://%s:%d  scenario=%s line=%s wan=%s user=%s"
          % (a.host, a.port, a.scenario, a.line, a.wan_mode, a.user))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
