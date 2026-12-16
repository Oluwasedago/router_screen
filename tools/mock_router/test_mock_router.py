"""Tests for the mock router. Run: python -m unittest discover tools/mock_router

Uses urllib's own digest handler as an independent client, so these tests also
check that the mock's digest auth matches a standard implementation.
"""

import json
import os
import sys
import threading
import time
import unittest
import urllib.error
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_router as mr  # noqa: E402

USER, PASS = "screen-user", "screen-user-password"


def envelope(service, action, args=()):
    a = "".join("<%s>%s</%s>" % (k, mr.xml_escape(v), k) for k, v in args)
    return ('<?xml version="1.0" encoding="utf-8"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
            '<u:%s xmlns:u="%s%s">%s</u:%s></s:Body></s:Envelope>' % (action, mr.NS, service, a, action)).encode()


class MockTestCase(unittest.TestCase):
    router_kwargs = {}
    server_kwargs = {}

    def setUp(self):
        self.router = mr.Router(seed=1, **self.router_kwargs)
        kw = dict(slow_delay=0.2, silent_hold=1.0, quiet=True)
        kw.update(self.server_kwargs)
        self.srv = mr.MockServer(("127.0.0.1", 0), self.router, USER, PASS, **kw)
        self.base = "http://127.0.0.1:%d" % self.srv.server_address[1]
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()

    def opener(self, password=PASS):
        pm = urllib.request.HTTPPasswordMgrWithDefaultRealm()
        pm.add_password(None, self.base, USER, password)
        return urllib.request.build_opener(urllib.request.HTTPDigestAuthHandler(pm))

    def soap(self, service, action, args=(), password=PASS, timeout=3):
        url = self.base + dict((s, u) for s, u, _ in mr.SERVICES)[service]
        req = urllib.request.Request(url, data=envelope(service, action, args), method="POST", headers={
            "Content-Type": 'text/xml; charset="utf-8"', "SOAPAction": '"%s%s#%s"' % (mr.NS, service, action)})
        with self.opener(password).open(req, timeout=timeout) as r:
            return self.values(r.read().decode())

    @staticmethod
    def values(xml):
        import xml.etree.ElementTree as ET
        out = {}
        for el in ET.fromstring(xml).iter():
            if el.tag.rsplit("}", 1)[-1].endswith("Response"):
                for c in el:
                    out[c.tag] = c.text or ""
        return out

    def fault_code(self, service, action, args=()):
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.soap(service, action, args)
        self.assertEqual(cm.exception.code, 500)
        body = cm.exception.read().decode()
        return int(body.split("<errorCode>")[1].split("<")[0])

    def scenario(self, name):
        with urllib.request.urlopen(self.base + "/_mock/scenario?name=" + name, timeout=3) as r:
            return json.load(r)


class Basics(MockTestCase):
    def test_description_lists_all_services(self):
        with urllib.request.urlopen(self.base + "/tr64desc.xml", timeout=3) as r:
            xml = r.read().decode()
        for svc, url, _ in mr.SERVICES:
            self.assertIn("<serviceType>%s%s</serviceType>" % (mr.NS, svc), xml)
            self.assertIn("<controlURL>%s</controlURL>" % url, xml)

    def test_no_auth_gets_digest_challenge(self):
        req = urllib.request.Request(self.base + "/upnp/control/deviceinfo", data=envelope("DeviceInfo:1", "GetInfo"),
                                     method="POST", headers={"SOAPAction": mr.NS + "DeviceInfo:1#GetInfo"})
        with self.assertRaises(urllib.error.HTTPError) as cm:
            urllib.request.urlopen(req, timeout=3)
        self.assertEqual(cm.exception.code, 401)
        chal = cm.exception.headers["WWW-Authenticate"]
        self.assertTrue(chal.startswith("Digest "))
        self.assertIn('qop="auth"', chal)

    def test_wrong_password_rejected(self):
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.soap("DeviceInfo:1", "GetInfo", password="wrong")
        self.assertEqual(cm.exception.code, 401)

    def test_device_info(self):
        v = self.soap("DeviceInfo:1", "GetInfo")
        self.assertEqual(v["NewModelName"], "Mock Router")
        self.assertGreaterEqual(int(v["NewUpTime"]), 0)

    def test_wan_connected_and_link(self):
        # Default --wan-mode ppp: the PPP service carries the state, the IP one is unused.
        self.assertEqual(self.soap("WANPPPConnection:1", "GetStatusInfo")["NewConnectionStatus"], "Connected")
        self.assertEqual(self.fault_code("WANIPConnection:1", "GetStatusInfo"), 401)  # as on the real router
        self.assertEqual(self.fault_code("WANIPConnection:1", "ForceTermination"), 501)
        link = self.soap("WANCommonInterfaceConfig:1", "GetCommonLinkProperties")
        self.assertEqual(link["NewPhysicalLinkStatus"], "Up")
        self.assertEqual(int(link["NewLayer1DownstreamMaxBitRate"]), 87_000_000)

    def test_hosts(self):
        n = int(self.soap("Hosts:1", "GetHostNumberOfEntries")["NewHostNumberOfEntries"])
        self.assertEqual(n, len(mr.DEVICES))
        h = self.soap("Hosts:1", "GetGenericHostEntry", [("NewIndex", 0)])
        self.assertEqual(h["NewHostName"], "Laptop")
        self.assertEqual(self.fault_code("Hosts:1", "GetGenericHostEntry", [("NewIndex", n)]), 713)

    def test_unknown_action_faults(self):
        self.assertEqual(self.fault_code("DeviceInfo:1", "NoSuchAction"), 401)

    def test_guest_password_reset_disconnects_guests(self):
        guest = "WLANConfiguration:%d" % mr.GUEST_WLAN
        self.assertEqual(self.soap(guest, "GetInfo")["NewSSID"], "Maple-Guest")
        self.soap(guest, "SetSecurityKeys", [("NewKeyPassphrase", "new-guest-pass")])
        self.assertEqual(self.soap(guest, "GetSecurityKeys")["NewKeyPassphrase"], "new-guest-pass")
        guests = [h for h in self.router.hosts if h["guest"]]
        self.assertTrue(guests and not any(h["active"] for h in guests))
        self.assertEqual(self.fault_code(guest, "SetSecurityKeys", [("NewKeyPassphrase", "short")]), 402)

    def test_bad_scenario_name(self):
        with self.assertRaises(urllib.error.HTTPError) as cm:
            self.scenario("nope")
        self.assertEqual(cm.exception.code, 400)


class CounterWrap(MockTestCase):
    def test_counter_wraps_at_32_bits(self):
        with self.router.lock:
            self.router.tick(time.monotonic())
            self.router.rx = mr.WRAP - 10  # 10 bytes below the wrap
            self.router.rate_dn = 8_000_000.0  # ~1 MB/s, so it wraps almost at once
        time.sleep(0.1)
        v = int(self.soap("WANCommonInterfaceConfig:1", "GetTotalBytesReceived")["NewTotalBytesReceived"])
        self.assertLess(v, 50_000_000)  # wrapped to a small value, not 2**32 or more


class Scenarios(MockTestCase):
    router_kwargs = dict(reboot_secs=1.0, wan_sync_secs=3.0)

    def test_wan_down(self):
        self.scenario("wan_down")
        self.assertEqual(self.soap("WANPPPConnection:1", "GetStatusInfo")["NewConnectionStatus"], "Disconnected")
        self.assertEqual(self.soap("WANPPPConnection:1", "GetExternalIPAddress")["NewExternalIPAddress"], "0.0.0.0")
        self.assertEqual(self.soap("WANCommonInterfaceConfig:1", "GetCommonLinkProperties")["NewPhysicalLinkStatus"], "Down")
        self.scenario("normal")
        self.assertEqual(self.soap("WANPPPConnection:1", "GetStatusInfo")["NewConnectionStatus"], "Connecting")

    def test_slow_delays_replies(self):
        self.scenario("slow")
        t = time.monotonic()
        self.soap("DeviceInfo:1", "GetInfo")
        self.assertGreaterEqual(time.monotonic() - t, 0.2)

    def test_silent_never_answers(self):
        self.scenario("silent")
        with self.assertRaises(Exception):  # timeout or dropped connection
            self.soap("DeviceInfo:1", "GetInfo", timeout=0.5)
        self.scenario("normal")
        self.soap("DeviceInfo:1", "GetInfo")

    def test_reboot_action(self):
        before = int(self.soap("DeviceInfo:1", "GetInfo")["NewUpTime"])
        self.soap("DeviceConfig:1", "Reboot")
        time.sleep(0.7)
        with self.assertRaises(Exception):
            self.soap("DeviceInfo:1", "GetInfo", timeout=1)
        time.sleep(1.0)
        v = self.soap("DeviceInfo:1", "GetInfo")
        self.assertLessEqual(int(v["NewUpTime"]), max(before, 1))
        rx = int(self.soap("WANCommonInterfaceConfig:1", "GetTotalBytesReceived")["NewTotalBytesReceived"])
        self.assertLess(rx, 100_000_000)  # counters restarted from zero


    def test_router_update(self):
        v = self.soap("UserInterface:1", "GetInfo")
        self.assertEqual(v["NewUpgradeAvailable"], "0")
        self.assertEqual(self.soap("UserInterface:1", "X_AVM-DE_GetInfo")["NewX_AVM-DE_AutoUpdateMode"], "all")
        self.soap("UserInterface:1", "X_AVM-DE_SetConfig", [("NewX_AVM-DE_AutoUpdateMode", "notify")])
        self.assertEqual(self.soap("UserInterface:1", "X_AVM-DE_GetInfo")["NewX_AVM-DE_AutoUpdateMode"], "notify")
        with self.router.lock:
            self.router.update_version = "279.08.60"
        v = self.soap("UserInterface:1", "GetInfo")
        self.assertEqual((v["NewUpgradeAvailable"], v["NewX_AVM-DE_Version"]), ("1", "279.08.60"))
        self.soap("UserInterface:1", "X_AVM-DE_DoUpdate")
        time.sleep(0.7)
        with self.assertRaises(Exception):  # restarting
            self.soap("DeviceInfo:1", "GetInfo", timeout=1)
        time.sleep(1.0)
        self.assertEqual(self.soap("UserInterface:1", "X_AVM-DE_GetInfo")["NewX_AVM-DE_CurrentFwVersion"], "279.08.60")


class IpMode(MockTestCase):
    router_kwargs = dict(wan_mode="ip")

    def test_ip_service_carries_state(self):
        self.assertEqual(self.soap("WANIPConnection:1", "GetStatusInfo")["NewConnectionStatus"], "Connected")
        self.assertEqual(self.fault_code("WANPPPConnection:1", "GetStatusInfo"), 401)
        self.assertTrue(self.soap("WANIPConnection:1", "GetExternalIPAddress")["NewExternalIPAddress"]
                        .startswith("203.0.113."))


class BusyWhileBooting(MockTestCase):
    router_kwargs = dict(reboot_secs=1.0, busy_secs=0.5)

    def test_404_late_in_reboot(self):
        self.scenario("rebooting")
        with self.assertRaises(Exception):  # first half: connection dropped
            self.soap("DeviceInfo:1", "GetInfo", timeout=1)
        time.sleep(0.6)
        with self.assertRaises(urllib.error.HTTPError) as cm:  # second half: 404, like the real router
            self.soap("DeviceInfo:1", "GetInfo", timeout=1)
        self.assertEqual(cm.exception.code, 404)
        time.sleep(0.6)
        self.soap("DeviceInfo:1", "GetInfo")


if __name__ == "__main__":
    unittest.main()
