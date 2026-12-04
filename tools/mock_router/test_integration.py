"""The firmware's TR-064 client (built for the PC as tr064probe) against the mock router.

Covers the five scenarios plus wrong password, stale nonce, unreachable router and the
reboot action. No hardware needed.

Run: make test-integration   (builds the probe, sets TR064PROBE)
"""

import os
import socket
import subprocess
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_router as mr  # noqa: E402
from test_mock_router import Router  # noqa: E402

PROBE = os.environ.get("TR064PROBE", os.path.join(os.path.dirname(__file__), "..", "native", "build", "tr064probe"))


def probe(port, *args, password=mr.DEFAULT_PASSWORD, timeout_ms=1500):
    env = dict(os.environ, TR064_PASSWORD=password)
    cmd = [PROBE, "--host", "127.0.0.1", "--port", str(port), "--user", mr.DEFAULT_USER,
           "--timeout", str(timeout_ms), *args]
    out = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=60)
    result = {}
    for line in out.stdout.splitlines():
        k, _, v = line.partition("=")
        result[k] = v
    result["_rc"] = out.returncode
    return result


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


@unittest.skipUnless(os.path.exists(PROBE), "build tr064probe first (make probe)")
class ClientAgainstMock(unittest.TestCase):
    def setUp(self):
        self.r = None

    def tearDown(self):
        if self.r:
            self.r.close()

    def start(self, **kw):
        self.r = Router(**kw)
        return self.r.port

    def test_normal(self):
        p = probe(self.start(), "--hosts", "--passphrase", "--rates", "2")
        self.assertEqual(p["discover"], "ok")
        self.assertEqual(p["deviceinfo.status"], "ok")
        self.assertEqual(p["deviceinfo.model"], "Mock Router 1000")
        self.assertGreater(int(p["deviceinfo.uptime_s"]), 86400)
        self.assertEqual(p["wan.status"], "ok")
        self.assertEqual(p["wan.connection"], "Connected")
        self.assertEqual(p["wan.service"], "urn:dslforum-org:service:WANPPPConnection:1")
        self.assertEqual(p["wan.external_ip"], "203.0.113.45")
        self.assertEqual(p["link.physical"], "Up")
        self.assertEqual(p["link.down_max_bps"], "250000000")
        self.assertEqual(p["bytes.status"], "ok")
        self.assertEqual(p["monitor.samples"], "20")
        self.assertEqual(p["wlan.ssid"], "HomeNet-Guest")
        self.assertEqual(p["wlan.passphrase.status"], "ok")
        self.assertEqual(p["hosts.count"], "16")
        # Live traffic from counters: mock pushes 45 Mbit/s down, 6 up.
        self.assertAlmostEqual(float(p["rate.down_mbps"]), 45.0, delta=3.0)
        self.assertAlmostEqual(float(p["rate.up_mbps"]), 6.0, delta=1.0)

    def test_slow_within_timeout(self):
        p = probe(self.start(scenario="slow", slow_delay=0.3), timeout_ms=2000)
        self.assertEqual(p["deviceinfo.status"], "ok")
        self.assertEqual(p["wan.connection"], "Connected")
        self.assertEqual(p["link.down_max_bps"], "16000000")

    def test_slow_beyond_timeout(self):
        p = probe(self.start(scenario="slow", slow_delay=1.0), timeout_ms=300)
        self.assertEqual(p["discover"], "timeout")
        self.assertEqual(p["_rc"], 1)

    def test_wan_down(self):
        p = probe(self.start(scenario="wan_down"))
        self.assertEqual(p["discover"], "ok")  # router itself is fine
        self.assertEqual(p["wan.status"], "ok")
        self.assertEqual(p["wan.connection"], "Disconnected")
        self.assertEqual(p["wan.last_error"], "ERROR_NO_CARRIER")
        self.assertEqual(p["wan.external_ip"], "")
        self.assertEqual(p["link.physical"], "Down")

    def test_router_silent(self):
        port = self.start(scenario="silent")
        t = time.monotonic()
        p = probe(port, timeout_ms=400)
        self.assertEqual(p["discover"], "timeout")
        self.assertLess(time.monotonic() - t, 3.0)

    def test_rebooting(self):
        # time_scale 10: off 2 s, booting 1.5 s, WAN connecting 1 s, then up.
        port = self.start(scenario="rebooting", time_scale=10)
        self.assertEqual(probe(port, timeout_ms=300)["discover"], "timeout")
        self._wait_phase("booting")
        p = probe(port)
        self.assertEqual(p["discover"], "http_error")
        self._wait_phase("connecting")
        p = probe(port)
        self.assertEqual(p["wan.connection"], "Connecting")
        self._wait_phase("up")
        p = probe(port)
        self.assertEqual(p["wan.connection"], "Connected")
        self.assertLess(int(p["deviceinfo.uptime_s"]), 600)  # fresh boot, not 3 days

    def test_reboot_action_takes_router_down(self):
        port = self.start()
        p = probe(port, "--reboot", "--yes")
        self.assertEqual(p["reboot.status"], "ok")
        time.sleep(0.4)
        self.assertEqual(self.r.state.scenario, "rebooting")
        self.assertEqual(probe(port, timeout_ms=300)["discover"], "timeout")

    def test_write_needs_yes(self):
        p = probe(self.start(), "--reboot")
        self.assertEqual(p["_rc"], 2)
        self.assertEqual(self.r.state.scenario, "normal")

    def test_wrong_password(self):
        p = probe(self.start(), password="not-the-password")
        self.assertEqual(p["discover"], "ok")  # description needs no login
        self.assertEqual(p["deviceinfo.status"], "auth_failed")

    def test_stale_nonce_is_renewed(self):
        # Nonces expire after 0.5 s; --rates 3 keeps calling for 3 s.
        p = probe(self.start(nonce_life=0.5), "--rates", "3")
        self.assertEqual(p["deviceinfo.status"], "ok")
        self.assertIn("rate.down_mbps", p)
        self.assertNotIn("rate.status", p)  # no failed sample

    def test_unreachable(self):
        p = probe(free_port())
        self.assertEqual(p["discover"], "unreachable")

    def _wait_phase(self, phase, limit=10.0):
        t = time.monotonic()
        while self.r.state.phase() != phase:
            if time.monotonic() - t > limit:
                self.fail(f"mock never reached phase {phase}")
            time.sleep(0.05)
        time.sleep(0.05)


if __name__ == "__main__":
    unittest.main()
