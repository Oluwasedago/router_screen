"""Tests for the mock router itself, using an independent Python digest client.

Run: python3 -m unittest -v tools/mock_router/test_mock_router.py
"""

import hashlib
import http.client
import os
import re
import sys
import threading
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_router as mr  # noqa: E402

DEVINFO = "urn:dslforum-org:service:DeviceInfo:1"


def md5(s):
    return hashlib.md5(s.encode()).hexdigest()


class Router:
    """Starts a mock router on a free port in a background thread."""

    def __init__(self, scenario="normal", time_scale=1.0, slow_delay=0.3, nonce_life=60.0):
        self.state = mr.RouterState(scenario, time_scale, slow_delay)
        self.srv = mr.make_server("127.0.0.1", 0, self.state, mr.DEFAULT_USER, mr.DEFAULT_PASSWORD, nonce_life)
        self.port = self.srv.server_address[1]
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()


def soap(port, url, service, action, args=None, user=mr.DEFAULT_USER, password=mr.DEFAULT_PASSWORD, timeout=3):
    """One SOAP call with digest auth. Returns (status, body)."""
    inner = "".join(f"<{k}>{v}</{k}>" for k, v in (args or {}).items())
    body = (f'<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
            f'<u:{action} xmlns:u="{service}">{inner}</u:{action}></s:Body></s:Envelope>')
    headers = {"Content-Type": 'text/xml; charset="utf-8"', "SOAPACTION": f'"{service}#{action}"'}
    for _ in range(2):
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
        c.request("POST", url, body, headers)
        r = c.getresponse()
        data = r.read().decode()
        if r.status != 401:
            return r.status, data
        ch = dict(re.findall(r'(\w+)="?([^",]*)"?', r.getheader("WWW-Authenticate")[7:]))
        ha1 = md5(f"{user}:{ch['realm']}:{password}")
        ha2 = md5(f"POST:{url}")
        resp = md5(f"{ha1}:{ch['nonce']}:00000001:abcd:auth:{ha2}")
        headers["Authorization"] = (f'Digest username="{user}", realm="{ch["realm"]}", nonce="{ch["nonce"]}", '
                                    f'uri="{url}", response="{resp}", qop=auth, nc=00000001, cnonce="abcd"')
    return r.status, data


class MockRouterTests(unittest.TestCase):
    def setUp(self):
        self.r = None

    def tearDown(self):
        if self.r:
            self.r.close()

    def start(self, **kw):
        self.r = Router(**kw)
        return self.r.port

    def test_description_lists_services(self):
        port = self.start()
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
        c.request("GET", "/tr64desc.xml")
        r = c.getresponse()
        body = r.read().decode()
        self.assertEqual(r.status, 200)
        self.assertIn(DEVINFO, body)
        self.assertIn("/upnp/control/deviceinfo", body)

    def test_auth_required_and_checked(self):
        port = self.start()
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
        c.request("POST", "/upnp/control/deviceinfo", "<x/>", {"SOAPACTION": f'"{DEVINFO}#GetInfo"'})
        r = c.getresponse()
        r.read()
        self.assertEqual(r.status, 401)
        self.assertIn('qop="auth"', r.getheader("WWW-Authenticate"))
        status, _ = soap(port, "/upnp/control/deviceinfo", DEVINFO, "GetInfo", password="wrong")
        self.assertEqual(status, 401)
        status, body = soap(port, "/upnp/control/deviceinfo", DEVINFO, "GetInfo")
        self.assertEqual(status, 200)
        self.assertIn("<NewModelName>Mock Router 1000</NewModelName>", body)

    def test_unknown_action_is_soap_fault(self):
        port = self.start()
        status, body = soap(port, "/upnp/control/deviceinfo", DEVINFO, "Nope")
        self.assertEqual(status, 500)
        self.assertIn("<errorCode>401</errorCode>", body)

    def test_wan_down(self):
        port = self.start(scenario="wan_down")
        _, body = soap(port, "/upnp/control/wanpppconn1", "urn:dslforum-org:service:WANPPPConnection:1", "GetStatusInfo")
        self.assertIn("<NewConnectionStatus>Disconnected</NewConnectionStatus>", body)

    def test_slow_adds_delay(self):
        port = self.start(scenario="slow", slow_delay=0.4)
        t = time.monotonic()
        status, _ = soap(port, "/upnp/control/deviceinfo", DEVINFO, "GetInfo")
        self.assertEqual(status, 200)
        self.assertGreaterEqual(time.monotonic() - t, 0.8)  # two round trips (401 + authed)

    def test_silent_never_answers(self):
        port = self.start(scenario="silent")
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=0.5)
        try:
            with self.assertRaises(OSError):  # socket.timeout is an OSError
                c.request("GET", "/tr64desc.xml")
                c.getresponse()
        finally:
            c.close()

    def test_counters_grow_and_wrap_to_32_bit(self):
        port = self.start()
        svc = "urn:dslforum-org:service:WANCommonInterfaceConfig:1"
        _, b1 = soap(port, "/upnp/control/wancommonifconfig1", svc, "GetTotalBytesReceived")
        v1 = int(re.search(r"<NewTotalBytesReceived>(\d+)<", b1).group(1))
        self.assertLess(v1, 2 ** 32)
        time.sleep(0.3)
        _, b2 = soap(port, "/upnp/control/wancommonifconfig1", svc, "GetTotalBytesReceived")
        v2 = int(re.search(r"<NewTotalBytesReceived>(\d+)<", b2).group(1))
        self.assertGreater((v2 - v1) % 2 ** 32, 0)

    def test_rebooting_timeline(self):
        # time_scale 40: off 0.5 s, booting 0.375 s, connecting 0.25 s.
        port = self.start(scenario="rebooting", time_scale=40)
        self.assertEqual(self.r.state.phase(), "off")
        time.sleep(0.6)
        self.assertEqual(self.r.state.phase(), "booting")
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=2)
        c.request("GET", "/tr64desc.xml")
        self.assertEqual(c.getresponse().status, 503)
        time.sleep(0.4)
        self.assertEqual(self.r.state.phase(), "connecting")
        time.sleep(0.3)
        self.assertEqual(self.r.state.phase(), "up")
        self.assertLess(self.r.state.uptime(), 120)  # scaled seconds since boot

    def test_scenario_switch_endpoint(self):
        port = self.start()
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=2)
        c.request("GET", "/_mock/scenario?name=wan_down")
        r = c.getresponse()
        self.assertEqual(r.status, 200)
        self.assertIn('"scenario": "wan_down"', r.read().decode())
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=2)
        c.request("GET", "/_mock/scenario?name=bogus")
        self.assertEqual(c.getresponse().status, 400)

    def test_sequence_replay(self):
        st = mr.RouterState(time_scale=1.0, sequence=mr.parse_sequence("normal:0.2,wan_down"))
        self.assertEqual(st.phase(), "up")
        time.sleep(0.3)
        self.assertEqual(st.phase(), "wan_down")


if __name__ == "__main__":
    unittest.main()
