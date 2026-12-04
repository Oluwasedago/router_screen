#!/usr/bin/env python3
"""Mock TR-064 router for router_screen.

Speaks enough TR-064 (HTTP digest auth + SOAP 1.1) for the screen's client, and
replays the situations the screen has to show:

  normal     everything up, steady live traffic
  slow       router answers slowly (default 2.5 s per call) and the line is degraded
  wan_down   router answers, but the internet connection is down
  silent     router accepts connections and never answers (client sees a timeout)
  rebooting  off (silent) -> HTTP 503 while booting -> WAN connecting -> normal,
             with uptime and byte counters starting again from zero

Standard library only. All data is made-up example data.

    python3 tools/mock_router/mock_router.py --scenario normal
    python3 tools/mock_router/mock_router.py --sequence normal:30,slow:20,wan_down:15,rebooting

Switch scenario while running (no auth, for tests and demos):

    curl 'http://127.0.0.1:49000/_mock/scenario?name=wan_down'
    curl 'http://127.0.0.1:49000/_mock/state'

The service types, control URLs, action and argument names imitate what AVM documents
for the FRITZ!Box. They are NOT a recording of a real router and must be checked against
the real box's tr64desc.xml (see docs/router-tr064.md).
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import re
import secrets
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

SCENARIOS = ("normal", "slow", "wan_down", "silent", "rebooting")

# Mock-only credentials. Not a real password; override with --user/--password.
DEFAULT_USER = "screen"
DEFAULT_PASSWORD = "mock-only-password"

# Rebooting timeline in seconds (before --time-scale): off, booting (503), WAN connecting.
REBOOT_OFF_S = 20.0
REBOOT_BOOTING_S = 15.0
REBOOT_CONNECTING_S = 10.0

# ---------------------------------------------------------------- services
# serviceType -> (controlURL, serviceId). TO VERIFY against a real tr64desc.xml.
SERVICES = {
    "urn:dslforum-org:service:DeviceInfo:1": ("/upnp/control/deviceinfo", "urn:DeviceInfo-com:serviceId:DeviceInfo1"),
    "urn:dslforum-org:service:DeviceConfig:1": ("/upnp/control/deviceconfig", "urn:DeviceConfig-com:serviceId:DeviceConfig1"),
    "urn:dslforum-org:service:Hosts:1": ("/upnp/control/hosts", "urn:LanDeviceHosts-com:serviceId:Hosts1"),
    "urn:dslforum-org:service:WLANConfiguration:1": ("/upnp/control/wlanconfig1", "urn:WLANConfiguration-com:serviceId:WLANConfiguration1"),
    "urn:dslforum-org:service:WLANConfiguration:2": ("/upnp/control/wlanconfig2", "urn:WLANConfiguration-com:serviceId:WLANConfiguration2"),
    "urn:dslforum-org:service:WLANConfiguration:3": ("/upnp/control/wlanconfig3", "urn:WLANConfiguration-com:serviceId:WLANConfiguration3"),
    "urn:dslforum-org:service:WANCommonInterfaceConfig:1": ("/upnp/control/wancommonifconfig1", "urn:WANCIfConfig-com:serviceId:WANCommonInterfaceConfig1"),
    "urn:dslforum-org:service:WANPPPConnection:1": ("/upnp/control/wanpppconn1", "urn:WANPPPConnection-com:serviceId:WANPPPConnection1"),
    "urn:dslforum-org:service:WANIPConnection:1": ("/upnp/control/wanipconnection1", "urn:WANIPConnection-com:serviceId:WANIPConnection1"),
}
URL_TO_SERVICE = {url: st for st, (url, _sid) in SERVICES.items()}

# Example devices, same names as the browser simulator. MACs are locally administered.
HOSTS = [
    ("Laptop", "Ethernet", True), ("Phone", "802.11", True), ("Phone-2", "802.11", True),
    ("Dashboard-tablet", "802.11", True), ("Kids-tablet", "802.11", True), ("Living-room-TV", "802.11", True),
    ("Access-point", "Ethernet", True), ("Repeater", "Ethernet", True), ("NAS", "Ethernet", True),
    ("Printer", "802.11", True), ("Washing-machine", "802.11", True), ("Doorbell", "802.11", True),
    ("Thermostat", "802.11", True), ("Smart-plug", "802.11", True), ("Guest-phone", "802.11", False),
    ("Old-laptop", "Ethernet", False),
]

# Line profiles: (down sync bit/s, up sync bit/s, down traffic bit/s, up traffic bit/s)
LINE_NORMAL = (250_000_000, 40_000_000, 45_000_000, 6_000_000)
LINE_SLOW = (16_000_000, 2_400_000, 1_500_000, 300_000)


def description_xml() -> str:
    services = "".join(
        f"<service><serviceType>{st}</serviceType><serviceId>{sid}</serviceId>"
        f"<controlURL>{url}</controlURL><eventSubURL>/upnp/control/x</eventSubURL>"
        f"<SCPDURL>/{url.rsplit('/', 1)[-1]}SCPD.xml</SCPDURL></service>"
        for st, (url, sid) in SERVICES.items()
    )
    return (
        '<?xml version="1.0"?>\n'
        '<root xmlns="urn:dslforum-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>'
        "<device><deviceType>urn:dslforum-org:device:InternetGatewayDevice:1</deviceType>"
        "<friendlyName>Mock Router</friendlyName><manufacturer>router_screen mock</manufacturer>"
        "<modelName>Mock Router 1000</modelName>"
        f"<serviceList>{services}</serviceList></device></root>\n"
    )


def soap_response(service_type: str, action: str, values: dict) -> str:
    args = "".join(f"<{k}>{html.escape(str(v), quote=False)}</{k}>" for k, v in values.items())
    return (
        '<?xml version="1.0"?>\n'
        '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
        's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
        f'<u:{action}Response xmlns:u="{service_type}">{args}</u:{action}Response>'
        "</s:Body></s:Envelope>\n"
    )


def soap_fault(code: int, text: str) -> str:
    return (
        '<?xml version="1.0"?>\n'
        '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
        's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><s:Fault>'
        "<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>"
        '<UPnPError xmlns="urn:dslforum-org:control-1-0">'
        f"<errorCode>{code}</errorCode><errorDescription>{html.escape(text)}</errorDescription>"
        "</UPnPError></detail></s:Fault></s:Body></s:Envelope>\n"
    )


class RouterState:
    """Simulated router. Thread-safe; time is real time multiplied by time_scale."""

    def __init__(self, scenario: str = "normal", time_scale: float = 1.0, slow_delay: float = 2.5,
                 sequence: list[tuple[str, float | None]] | None = None):
        self.lock = threading.Lock()
        self.time_scale = time_scale
        self.slow_delay = slow_delay
        self.sequence = sequence or []
        self.seq_index = 0
        self.boot_t = self.now() - 3 * 86400.0  # "up for 3 days" at start
        self.wan_t = self.boot_t + 60.0
        self.counter_t = self.wan_t  # traffic counted from here (counters reset on reconnect)
        self.counter_base = (0.0, 0.0)  # bytes accumulated in earlier phases
        self.scenario = ""
        self.scenario_t = self.now()
        self.reconnect_until = 0.0
        self.set_scenario(self.sequence[0][0] if self.sequence else scenario)

    # time ---------------------------------------------------------------
    def now(self) -> float:
        return time.monotonic() * self.time_scale

    # scenario control ---------------------------------------------------
    def set_scenario(self, name: str) -> None:
        if name not in SCENARIOS:
            raise ValueError(f"unknown scenario {name!r}; choose from {', '.join(SCENARIOS)}")
        with self.lock:
            self._bank_counters()
            prev = self.scenario
            self.scenario = name
            self.scenario_t = self.now()
            if name == "rebooting":
                # Reboot: everything restarts once the router is back.
                boot = self.scenario_t + REBOOT_OFF_S
                self.boot_t = boot
                self.wan_t = boot + REBOOT_BOOTING_S + REBOOT_CONNECTING_S
                self.counter_t = self.wan_t
                self.counter_base = (0.0, 0.0)
            elif name == "wan_down":
                self.counter_base = (0.0, 0.0)
            elif prev == "wan_down" and name in ("normal", "slow"):
                self.wan_t = self.now()  # connection comes back now
                self.counter_t = self.wan_t
                self.counter_base = (0.0, 0.0)

    def _advance_sequence(self) -> None:
        if not self.sequence:
            return
        name, dur = self.sequence[self.seq_index]
        if dur is None:
            return
        if (self.now() - self.scenario_t) / self.time_scale >= dur:
            self.seq_index = (self.seq_index + 1) % len(self.sequence)
            self.set_scenario(self.sequence[self.seq_index][0])

    def phase(self) -> str:
        """Fine-grained state: up, slow, wan_down, silent, off, booting, connecting."""
        self._advance_sequence()
        with self.lock:
            t = self.now()
            if self.scenario == "rebooting":
                dt = t - self.scenario_t
                if dt < REBOOT_OFF_S:
                    return "off"
                if dt < REBOOT_OFF_S + REBOOT_BOOTING_S:
                    return "booting"
                if dt < REBOOT_OFF_S + REBOOT_BOOTING_S + REBOOT_CONNECTING_S:
                    return "connecting"
                base = "up"
            else:
                base = {"normal": "up", "slow": "slow", "wan_down": "wan_down", "silent": "silent"}[self.scenario]
            if base in ("up", "slow") and t < self.reconnect_until:
                return "connecting"
            return base

    def reboot(self) -> None:
        self.set_scenario("rebooting")

    def reconnect(self, seconds: float = 5.0) -> None:
        with self.lock:
            self._bank_counters()
            self.reconnect_until = self.now() + seconds
            self.wan_t = self.reconnect_until
            self.counter_t = self.wan_t
            self.counter_base = (0.0, 0.0)

    # numbers ------------------------------------------------------------
    def line(self) -> tuple[int, int, int, int]:
        return LINE_SLOW if self.scenario == "slow" else LINE_NORMAL

    def _bank_counters(self) -> None:
        """Fold traffic so far into counter_base before the rate changes."""
        d, u = self._counters_now()
        self.counter_base = (d, u)
        self.counter_t = max(self.counter_t, self.now()) if self.scenario else self.counter_t

    def _counters_now(self) -> tuple[float, float]:
        if self.scenario in ("wan_down", "silent") or not self.scenario:
            return self.counter_base
        _, _, down_bps, up_bps = self.line()
        dt = max(0.0, self.now() - self.counter_t)
        return (self.counter_base[0] + dt * down_bps / 8, self.counter_base[1] + dt * up_bps / 8)

    def counters(self) -> tuple[int, int]:
        with self.lock:
            d, u = self._counters_now()
        return int(d) & 0xFFFFFFFF, int(u) & 0xFFFFFFFF  # ui4: wraps at 2^32

    def uptime(self) -> int:
        return max(0, int(self.now() - self.boot_t))

    def wan_uptime(self) -> int:
        return max(0, int(self.now() - self.wan_t))

    def snapshot(self) -> dict:
        d, u = self.counters()
        return {"scenario": self.scenario, "phase": self.phase(), "uptime_s": self.uptime(),
                "wan_uptime_s": self.wan_uptime(), "bytes_received": d, "bytes_sent": u}


# ---------------------------------------------------------------- actions
def handle_action(state: RouterState, service: str, action: str, args: dict, phase: str):
    """Returns (http_status, body)."""
    connected = phase in ("up", "slow")
    down_sync, up_sync, down_bps, up_bps = state.line()
    st = service

    def ok(values: dict):
        return 200, soap_response(st, action, values)

    if st.endswith("DeviceInfo:1") and action == "GetInfo":
        return ok({"NewManufacturerName": "router_screen mock", "NewModelName": "Mock Router 1000",
                   "NewDescription": "Mock Router 1000", "NewProductClass": "Mock",
                   "NewSerialNumber": "000000000000", "NewSoftwareVersion": "0.0.1",
                   "NewHardwareVersion": "Mock Router 1000", "NewSpecVersion": "1.0",
                   "NewProvisioningCode": "", "NewUpTime": state.uptime(), "NewDeviceLog": ""})
    if st.endswith("DeviceInfo:1") and action == "GetSecurityPort":
        return ok({"NewSecurityPort": 49443})
    if st.endswith("DeviceConfig:1") and action == "Reboot":
        threading.Timer(0.2, state.reboot).start()  # answer first, then go down
        return ok({})

    if "WANPPPConnection" in st or "WANIPConnection" in st:
        is_ppp = "WANPPPConnection" in st  # mock line is PPPoE; the IP service reports idle
        if action == "GetStatusInfo":
            if not is_ppp:
                return ok({"NewConnectionStatus": "Unconfigured", "NewLastConnectionError": "ERROR_NONE",
                           "NewUptime": 0})
            status = "Connected" if connected else ("Connecting" if phase == "connecting" else "Disconnected")
            err = "ERROR_NONE" if phase != "wan_down" else "ERROR_NO_CARRIER"
            return ok({"NewConnectionStatus": status, "NewLastConnectionError": err,
                       "NewUptime": state.wan_uptime() if connected else 0})
        if action == "GetExternalIPAddress":
            # 203.0.113.0/24 is reserved for documentation examples.
            return ok({"NewExternalIPAddress": "203.0.113.45" if (connected and is_ppp) else "0.0.0.0"})
        if action == "ForceTermination":
            if not is_ppp:
                return 500, soap_fault(707, "DisconnectInProgress")
            state.reconnect()
            return ok({})

    if st.endswith("WANCommonInterfaceConfig:1"):
        if action == "GetCommonLinkProperties":
            phys = "Down" if phase == "wan_down" else "Up"
            return ok({"NewWANAccessType": "DSL",
                       "NewLayer1UpstreamMaxBitRate": up_sync if phys == "Up" else 0,
                       "NewLayer1DownstreamMaxBitRate": down_sync if phys == "Up" else 0,
                       "NewPhysicalLinkStatus": phys})
        if action == "GetTotalBytesReceived":
            return ok({"NewTotalBytesReceived": state.counters()[0]})
        if action == "GetTotalBytesSent":
            return ok({"NewTotalBytesSent": state.counters()[1]})
        if action == "X_AVM-DE_GetOnlineMonitor":
            if args.get("NewSyncGroupIndex", "0") != "0":
                return 500, soap_fault(713, "SpecifiedArrayIndexInvalid")
            ds = down_bps // 8 if connected else 0
            us = up_bps // 8 if connected else 0
            # 20 samples, documented as bytes/s. Newest-first is an ASSUMPTION.
            ds_list = ",".join(str(int(ds * (0.9 + 0.01 * (i % 7)))) for i in range(20))
            us_list = ",".join(str(int(us * (0.9 + 0.01 * (i % 5)))) for i in range(20))
            return ok({"NewTotalNumberSyncGroups": 1, "NewSyncGroupName": "sync_dsl",
                       "NewSyncGroupMode": "VDSL", "Newmax_ds": down_sync // 8, "Newmax_us": up_sync // 8,
                       "Newds_current_bps": ds_list, "Newmc_current_bps": ",".join(["0"] * 20),
                       "Newus_current_bps": us_list, "Newprio_realtime_bps": ",".join(["0"] * 20),
                       "Newprio_high_bps": ",".join(["0"] * 20), "Newprio_default_bps": us_list,
                       "Newprio_low_bps": ",".join(["0"] * 20)})

    if st.endswith("Hosts:1"):
        if action == "GetHostNumberOfEntries":
            return ok({"NewHostNumberOfEntries": len(HOSTS)})
        if action == "GetGenericHostEntry":
            try:
                i = int(args.get("NewIndex", "-1"))
            except ValueError:
                i = -1
            if not 0 <= i < len(HOSTS):
                return 500, soap_fault(713, "SpecifiedArrayIndexInvalid")
            name, itype, active = HOSTS[i]
            return ok({"NewIPAddress": f"192.168.178.{20 + i}", "NewAddressSource": "DHCP",
                       "NewLeaseTimeRemaining": 0, "NewMACAddress": f"02:00:00:00:00:{i + 1:02X}",
                       "NewInterfaceType": itype, "NewActive": 1 if active else 0, "NewHostName": name})

    m = re.search(r"WLANConfiguration:(\d)$", st)
    if m:
        idx = int(m.group(1))
        ssid = {1: "HomeNet", 2: "HomeNet", 3: "HomeNet-Guest"}[idx]
        if action == "GetInfo":
            return ok({"NewEnable": 1, "NewStatus": "Up", "NewSSID": ssid, "NewBeaconType": "11i",
                       "NewStandard": "ax", "NewChannel": {1: 6, 2: 36, 3: 6}[idx]})
        if action == "GetSecurityKeys":
            # Example passphrase from the simulator, not a real key.
            return ok({"NewWEPKey0": "", "NewWEPKey1": "", "NewWEPKey2": "", "NewWEPKey3": "",
                       "NewPreSharedKey": "", "NewKeyPassphrase": "Maple-Harbor-4821" if idx == 3 else "example-home-key"})

    return 500, soap_fault(401, "Invalid Action")


# ---------------------------------------------------------------- HTTP
class DigestAuth:
    """Server side of RFC 2617 digest, MD5, qop=auth. Nonces expire after nonce_life seconds."""

    def __init__(self, user: str, password: str, realm: str = "Mock Router SOAP-Auth", nonce_life: float = 60.0):
        self.user, self.password, self.realm, self.nonce_life = user, password, realm, nonce_life
        self.nonces: dict[str, float] = {}
        self.lock = threading.Lock()

    def challenge(self, stale: bool = False) -> str:
        nonce = secrets.token_hex(8)
        with self.lock:
            self.nonces[nonce] = time.monotonic()
        return (f'Digest realm="{self.realm}", nonce="{nonce}", algorithm=MD5, qop="auth"'
                + (", stale=true" if stale else ""))

    @staticmethod
    def parse(header: str) -> dict:
        if not header.lower().startswith("digest "):
            return {}
        return {k.lower(): v1 or v2 for k, v1, v2 in re.findall(r'(\w+)\s*=\s*(?:"([^"]*)"|([^,\s]*))', header[7:])}

    def check(self, header: str, method: str) -> str:
        """Returns 'ok', 'stale' or 'bad'."""
        f = self.parse(header or "")
        if not f or f.get("username") != self.user or f.get("realm") != self.realm:
            return "bad"
        with self.lock:
            born = self.nonces.get(f.get("nonce", ""))
        if born is None:
            return "stale" if f.get("nonce") else "bad"
        md5 = lambda s: hashlib.md5(s.encode()).hexdigest()  # noqa: E731
        ha1 = md5(f"{self.user}:{self.realm}:{self.password}")
        ha2 = md5(f"{method}:{f.get('uri', '')}")
        if f.get("qop") == "auth":
            want = md5(f"{ha1}:{f['nonce']}:{f.get('nc', '')}:{f.get('cnonce', '')}:auth:{ha2}")
        else:
            want = md5(f"{ha1}:{f['nonce']}:{ha2}")
        if f.get("response") != want:
            return "bad"
        if time.monotonic() - born > self.nonce_life:
            with self.lock:
                self.nonces.pop(f["nonce"], None)
            return "stale"
        return "ok"


class Handler(BaseHTTPRequestHandler):
    server_version = "MockRouter/0.1"
    protocol_version = "HTTP/1.1"

    # set by make_server
    state: RouterState
    auth: DigestAuth
    quiet: bool = True
    stats: dict

    def log_message(self, fmt, *args):  # noqa: N802
        if not self.quiet:
            super().log_message(fmt, *args)

    # helpers -------------------------------------------------------------
    def _send(self, code: int, body: str = "", ctype: str = 'text/xml; charset="utf-8"', headers=None):
        data = body.encode()
        self.close_connection = True
        try:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            for k, v in (headers or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass  # the client gave up (e.g. its timeout in the slow scenario)

    def _hang(self) -> None:
        """Say nothing until the client gives up or the scenario changes."""
        self.close_connection = True
        start = time.monotonic()
        while time.monotonic() - start < 120:
            if self.state.phase() not in ("silent", "off"):
                break
            time.sleep(0.05)
        # Drop the connection without an answer.
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass

    def _gate(self) -> str | None:
        """Common scenario behaviour for router endpoints. Returns phase, or None if handled."""
        phase = self.state.phase()
        self.stats["requests"] = self.stats.get("requests", 0) + 1
        if phase in ("silent", "off"):
            self._hang()
            return None
        if phase == "booting":
            self._send(503, "booting", "text/plain")
            return None
        if phase == "slow":
            time.sleep(self.state.slow_delay)
        return phase

    def _control(self, url) -> None:
        q = parse_qs(url.query)
        if url.path == "/_mock/scenario":
            name = (q.get("name") or [""])[0]
            try:
                self.state.set_scenario(name)
            except ValueError as e:
                self._send(400, str(e), "text/plain")
                return
        if url.path in ("/_mock/scenario", "/_mock/state"):
            self._send(200, json.dumps(self.state.snapshot()), "application/json")
            return
        self._send(404, "not found", "text/plain")

    # verbs ---------------------------------------------------------------
    def do_GET(self):  # noqa: N802
        url = urlparse(self.path)
        if url.path.startswith("/_mock/"):
            return self._control(url)
        if self._gate() is None:
            return
        if url.path == "/tr64desc.xml":
            return self._send(200, description_xml())
        self._send(404, "not found", "text/plain")

    def do_POST(self):  # noqa: N802
        url = urlparse(self.path)
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length).decode("utf-8", "replace") if length else ""
        if url.path.startswith("/_mock/"):
            return self._control(url)
        phase = self._gate()
        if phase is None:
            return

        service = URL_TO_SERVICE.get(url.path)
        if service is None:
            return self._send(404, "not found", "text/plain")

        verdict = self.auth.check(self.headers.get("Authorization", ""), "POST")
        if verdict != "ok":
            self.stats["challenges"] = self.stats.get("challenges", 0) + 1
            return self._send(401, "", "text/plain",
                              {"WWW-Authenticate": self.auth.challenge(stale=verdict == "stale")})

        soap_action = (self.headers.get("SOAPACTION") or "").strip('"')
        st, _, action = soap_action.partition("#")
        if st != service or not action:
            return self._send(500, soap_fault(401, "Invalid Action"))
        m = re.search(rf"<(?:\w+:)?{re.escape(action)}\b[^>]*>(.*?)</(?:\w+:)?{re.escape(action)}>", body, re.S)
        args = {}
        if m:
            args = {k: html.unescape(v) for k, v in re.findall(r"<(\w+)>([^<]*)</\1>", m.group(1))}
        code, resp = handle_action(self.state, service, action, args, phase)
        self._send(code, resp)


def make_server(host: str, port: int, state: RouterState, user: str, password: str,
                nonce_life: float = 60.0, quiet: bool = True) -> ThreadingHTTPServer:
    handler = type("BoundHandler", (Handler,), {
        "state": state, "auth": DigestAuth(user, password, nonce_life=nonce_life), "quiet": quiet, "stats": {},
    })
    srv = ThreadingHTTPServer((host, port), handler)
    srv.daemon_threads = True
    return srv


def parse_sequence(text: str) -> list[tuple[str, float | None]]:
    out = []
    for part in text.split(","):
        name, _, dur = part.strip().partition(":")
        if name not in SCENARIOS:
            raise SystemExit(f"unknown scenario {name!r}")
        out.append((name, float(dur) if dur else None))
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1", help="bind address (default 127.0.0.1)")
    ap.add_argument("--port", type=int, default=49000)
    ap.add_argument("--user", default=DEFAULT_USER)
    ap.add_argument("--password", default=DEFAULT_PASSWORD)
    ap.add_argument("--scenario", choices=SCENARIOS, default="normal")
    ap.add_argument("--sequence", help="replay, e.g. normal:30,slow:20,wan_down:15,rebooting (seconds; last may loop)")
    ap.add_argument("--time-scale", type=float, default=1.0, help="speed up the reboot timeline and uptimes")
    ap.add_argument("--slow-delay", type=float, default=2.5, help="seconds added to each reply in 'slow'")
    ap.add_argument("--nonce-life", type=float, default=60.0, help="seconds before a digest nonce goes stale")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args()

    state = RouterState(a.scenario, a.time_scale, a.slow_delay, parse_sequence(a.sequence) if a.sequence else None)
    srv = make_server(a.host, a.port, state, a.user, a.password, a.nonce_life, quiet=not a.verbose)
    print(f"mock router on http://{a.host}:{a.port}/tr64desc.xml  scenario={state.scenario}  user={a.user}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
