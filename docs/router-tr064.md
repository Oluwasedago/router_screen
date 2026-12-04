# Router notes (TR-064)

Targets a FRITZ!Box. No authenticated call has been made to a real router yet. **Every service and action name below is expected, not verified. Check them against your router's own `tr64desc.xml` before relying on them.**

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

So every service the firmware uses is offered. Whether the calls work for the screen's user, and what they return, is still unchecked.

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
- **Which WLANConfiguration instance is the guest network** depends on the model. The 5690 Pro has four (probably 2.4, 5 and 6 GHz plus guest, so guest may be 4), but the code and mock still assume 3. The probe prints the SSID of each; fix the index from that.
- **WAN connection service**: both PPP and IP services are listed. On PPPoE lines (most DSL) the PPP one is expected to carry the state and the other to report `Unconfigured`. The client tries PPP first, prefers whichever says `Connected`, and uses that one for the external address and reconnect.
- **Busy while booting**: late in a reboot the router may answer HTTP 503 before TR-064 is ready. The client reports this as `Result::Busy` (screen: still rebooting), separate from no answer at all.
- **Rebooting** is detected from `NewUpTime` going down, plus the screen's own reboot command.
- **Auth**: HTTP digest (MD5, qop=auth). A nonce may expire at any time; the client then retries once with the fresh challenge.

## Open questions
- Whether the guest password can be read and reset over TR-064 on your model.
- Whether byte-rate fields are available, or counters must be sampled and differenced (the firmware assumes the latter). The cloud PR #1 notes cite AVM's documentation saying the online-monitor `_bps` fields are really bytes/s; not checked here.
- Which service the 5690 Pro reports as connected (PPP or IP) depends on the line it ends up on.

## Mock router
`tools/mock_router/mock_router.py` implements the same names with made-up data and five scenarios (normal, slow, WAN down, silent, rebooting, with HTTP 503 for the last `--busy-secs` of a reboot). `--wan-mode ppp|ip` picks which connection service carries the state. It mirrors these expectations; it is not evidence that a real router behaves the same.
