# Router notes (TR-064)

Targets a FRITZ!Box. The read calls below were checked on a FRITZ!Box 5690 Pro on 2026-12-04 (see "Probe results"). Write calls (SetSecurityKeys, ForceTermination, Reboot) have **not** been tried on a real router yet. Other models: check against your router's own `tr64desc.xml`.

| Need | Expected service | Expected actions (used by `firmware/lib/tr064`) |
|---|---|---|
| Model, firmware, uptime | DeviceInfo:1 | GetInfo |
| WAN state, external address, reconnect | WANPPPConnection:1, else WANIPConnection:1 | GetStatusInfo, GetExternalIPAddress, ForceTermination |
| Link rate, byte counters | WANCommonInterfaceConfig:1 | GetCommonLinkProperties, GetTotalBytesReceived, GetTotalBytesSent |
| Device list | Hosts:1 | GetHostNumberOfEntries, GetGenericHostEntry |
| Wi-Fi and guest name / key | WLANConfiguration:1..n | GetInfo, GetSecurityKeys, SetSecurityKeys |
| Reboot | DeviceConfig:1 | Reboot |

All service types are prefixed `urn:dslforum-org:service:`. Control URLs are read from `tr64desc.xml` at runtime, not hard-coded.

## Seen on the real router (2026-12-04)
Read from the router's public `tr64desc.xml` only (no login, no SOAP call yet):
- Model **FRITZ!Box 5690 Pro**, firmware `279.08.03` (FRITZ!OS 8.03).
- The description answers on port 49000.
- It lists, among others: DeviceInfo:1, DeviceConfig:1, Hosts:1, **WLANConfiguration:1–4**, WANCommonInterfaceConfig:1, **WANPPPConnection:1 and WANIPConnection:1**, WANDSLInterfaceConfig:1, X_AVM-DE_WANFiber:1, X_AVM-DE_WANMobileConnection:1.

So every service the firmware uses is offered.

## Probe results (2026-12-04, logged in as `screen-user`)
`tools/router_probe.py` from a PC on the router's LAN. Router not yet on the internet (no line connected, internet wizard skipped). `screen-user` has the "FRITZ!Box Settings" right; the UI adds voice messages and Smart Home with it and does not allow unticking them. "Allow access for apps" was already on after first setup.

- **16 of 18 read calls OK.**
- `DeviceInfo:1 GetInfo`: model `FRITZ!Box 5690 Pro`, `NewSoftwareVersion` `279.08.03`, `NewUpTime` in seconds.
- `WANPPPConnection:1`: `GetStatusInfo` answers (`Disconnected`, `ERROR_NONE`, no line yet); `GetExternalIPAddress` answers with an empty address.
- `WANIPConnection:1`: **both calls fail with SOAP fault 401 (Invalid Action)**. The mock now does the same. With the default DSL/PPP setup this service is not usable. The client's PPP-first order is right; it must treat fault 401 on the IP service as "not this one". Re-check once the real line is set up.
- `WANCommonInterfaceConfig:1`: `GetCommonLinkProperties` gives `NewWANAccessType` `DSL`, `NewPhysicalLinkStatus` `Down`, and also AVM extras `NewX_AVM-DE_DownstreamCurrentUtilization` / `Upstream...` (20 comma-separated samples) and `...CurrentMaxSpeed`. `GetTotalBytesReceived/Sent` answer (0, no line).
- `Hosts:1`: both calls work, and also **without a login** (the router answers them anonymously).
- **WLANConfiguration instances:**

  | n | Band | Use | Beacon type |
  |---|---|---|---|
  | 1 | 2.4 GHz | main network | 11iandWPA3 |
  | 2 | 5 GHz | main network | 11iandWPA3 |
  | 3 | 6 GHz | main network | WPA3 (only WPA3 or OWE possible) |
  | 4 | 2.4 GHz | **guest network** | 11iandWPA3 |

  The code (`tr064::Client::kGuestWlan`) and the mock now use 4.
- `GetSecurityKeys` works on all four as `screen-user`, **including the guest key** (`NewKeyPassphrase`; `NewPreSharedKey` is the 64-hex-digit PSK). `GetInfo` also reports `NewMinCharsPSK/NewMaxCharsPSK` = 64 and `NewAllowedCharsSSID`.
- Auth: HTTP digest, `realm="HTTPS Access"`, MD5, qop=auth, as expected. Failed logins are listed in the router's event log as "Login by an app with unknown login name" even when the user exists.

### Write tests (2026-12-04, as `screen-user`, router not yet live)
- **Guest key reset works**: `SetSecurityKeys` on WLANConfiguration 4 answered in 0.2 s; `GetSecurityKeys` returned the new key 2 s later. The original key was then restored and checked.
- **Reboot works** (`DeviceConfig:1 Reboot`, answered in 0.2 s). Timeline seen by polling `tr64desc.xml` every 0.5 s:

  | Time after Reboot | What the router did |
  |---|---|
  | 0–4.5 s | still answering, then SOAP calls start to fail |
  | ~7–66 s | no reply at all (timeouts; the Ethernet link drops) |
  | ~66–72 s | web server up, **`tr64desc.xml` answers HTTP 404** (TR-064 not ready) |
  | 72 s | TR-064 back, `NewUpTime` restarted (21 s) |

  So "booting" shows up as **404, not 503**. The client maps 404/503 on `tr64desc.xml` to `Result::Busy`. A 404 on a known control URL also gives `Busy` and makes the client re-read `tr64desc.xml` on the next call. The screen's 3-minute "rebooting" hold covers the ~72 s comfortably.

Not tried yet: `ForceTermination`, and anything with a live internet line (byte counters, external address, PPP vs IP on the final line).

## Setup
1. In the router's home-network settings, allow access for applications (TR-064).
2. Create a dedicated user for the screen with only the rights it needs. Reboot is a separate right.
3. Put the address, user and password in `firmware/include/secrets.h` (never commit it).

## Checking a real router
Run the read-only probe from a PC on the home network:

```sh
python tools/router_probe.py --host 192.168.178.1 --user screen-user
```

It lists every service, runs each read call above (never reconnect, reboot or password changes), and masks Wi-Fi keys. Record what it finds here, without private values.

## Design assumptions to confirm
- **Counters are 32 bit and wrap** (every ~6 min at 87 Mbit/s full load, ~34 s at 1 Gbit/s). The firmware differences samples and handles one wrap (`model::RateMeter`). Larger 64-bit counters may exist as AVM extensions; worth checking in the probe output.
- **Which WLANConfiguration instance is the guest network** depends on the model. On the 5690 Pro it is 4 (seen, see above). Other models: the probe prints the SSID of each.
- **WAN connection service**: both PPP and IP services are listed. On the 5690 Pro without a line, PPP answers and IP returns fault 401 (seen). Which one reports `Connected` on the final line is still to check. The client tries PPP first, prefers whichever says `Connected`, and uses that one for the external address and reconnect.
- **Busy while booting**: seen on the 5690 Pro as HTTP 404 on `tr64desc.xml` for ~5 s before TR-064 is back (see the write tests above); 503 is handled the same way. The client reports this as `Result::Busy` (screen: still rebooting), separate from no answer at all.
- **Rebooting** is detected from `NewUpTime` going down, plus the screen's own reboot command.
- **Auth**: HTTP digest (MD5, qop=auth). A nonce may expire at any time; the client then retries once with the fresh challenge.

## Used with the live line (2026-12-12)
- **Online monitor** (`WANCommonInterfaceConfig:1` `X_AVM-DE_GetOnlineMonitor`, `NewSyncGroupIndex` 0): `Newds_current_bps` / `Newus_current_bps` are comma lists, newest first, read as bytes/s (AVM documentation); `Newmax_ds` / `Newmax_us` give the usable line rate (113 / 41 Mbit/s here, against 140 Layer1 max and a provider bitrate of 109.9 / 42.3 in the router log). The firmware uses this instead of the byte totals, which the 5690 Pro refreshes only every ~5 s. Readings are plausible; not compared against a measured transfer.
- **Associated stations**: `WLANConfiguration:1-4` `GetTotalAssociations` and `GetGenericAssociatedDeviceInfo` give `NewAssociatedDeviceIPAddress` and `NewX_AVM-DE_SignalStrength` (0-100). WLAN 4 gives the guest count.
- **Host filter** (`X_AVM-DE_HostFilter:1`): `GetWANAccessByIP` and `DisallowWANAccessByIP` (`NewDisallow` 1/0). Tested from the PC: IPv4 and IPv6 blocked within 3 s, restored on unblock. `screen-user` is allowed to set it.
- **Ping and DNS**: not TR-064; the screen pings 1.1.1.1 (8.8.8.8 fallback) and sends a raw DNS query to the DNS server the router hands out. 7-11 ms on the board.

## Open questions
- Which service the 5690 Pro reports as connected (PPP or IP) depends on the line it ends up on.

## Mock router
`tools/mock_router/mock_router.py` implements the same names with made-up data and five scenarios (normal, slow, WAN down, silent, rebooting, with HTTP 404 for the last `--busy-secs` of a reboot, as the real router did). It uses the real router's digest realm (`HTTPS Access`), and the unused WAN service faults with 401 like the real one. `--wan-mode ppp|ip` picks which connection service carries the state. It mirrors these expectations; it is not evidence that a real router behaves the same.
