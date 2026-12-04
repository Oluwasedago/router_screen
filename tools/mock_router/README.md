# Mock router

A small TR-064 server (Python standard library only) that the screen's client can talk to without a real router. It requires HTTP digest login and answers SOAP calls with made-up example data.

```sh
python3 tools/mock_router/mock_router.py --scenario normal          # http://127.0.0.1:49000/tr64desc.xml
python3 tools/mock_router/mock_router.py --sequence normal:30,slow:20,wan_down:15,rebooting
```

Login: user `screen`, password `mock-only-password` (mock only; change with `--user` / `--password`).

## Scenarios

| Scenario | What the client sees |
|---|---|
| `normal` | Everything answers. PPP connected, 250/40 Mbit/s line, about 45/6 Mbit/s live traffic, 16 example devices. |
| `slow` | Every reply is delayed (`--slow-delay`, default 2.5 s) and the line is degraded (16/2.4 Mbit/s sync, 1.5/0.3 Mbit/s traffic). |
| `wan_down` | Router answers. `NewConnectionStatus=Disconnected`, `ERROR_NO_CARRIER`, physical link `Down`, counters stop. |
| `silent` | Connections are accepted but never answered. The client times out. |
| `rebooting` | 20 s silent, then 15 s of HTTP 503, then 10 s with WAN `Connecting`, then normal. Uptime and byte counters start from 0. |

`--time-scale 10` runs the reboot timeline ten times faster. A `Reboot` call puts the mock into `rebooting`; `ForceTermination` makes the WAN reconnect for 5 s.

## Control endpoints (no login)

```sh
curl 'http://127.0.0.1:49000/_mock/scenario?name=wan_down'
curl 'http://127.0.0.1:49000/_mock/state'
```

The mock binds to 127.0.0.1 by default. Use `--host 0.0.0.0` to let the board reach it over Wi-Fi.

## Limits

- Service types, control URLs and argument names imitate AVM's documentation. They are not checked against a real box (see `docs/router-tr064.md`).
- Plain HTTP only, no TLS on 49443.
- Real routers also answer some actions without login; the mock asks for login on every SOAP call.
