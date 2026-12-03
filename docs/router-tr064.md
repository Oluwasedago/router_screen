# Router notes (TR-064)

Targets a FRITZ!Box. Nothing here has been tested against a real router yet. **Every service and action name below is expected, not verified. Check them against your router's own `tr64desc.xml` before relying on them.**

| Need | Expected service | Expected actions (used by `firmware/lib/tr064`) |
|---|---|---|
| Model, firmware, uptime | DeviceInfo:1 | GetInfo |
| WAN state, external address, reconnect | WANIPConnection:1 | GetStatusInfo, GetExternalIPAddress, ForceTermination |
| Link rate, byte counters | WANCommonInterfaceConfig:1 | GetCommonLinkProperties, GetTotalBytesReceived, GetTotalBytesSent |
| Device list | Hosts:1 | GetHostNumberOfEntries, GetGenericHostEntry |
| Wi-Fi and guest name / key | WLANConfiguration:1..n | GetInfo, GetSecurityKeys, SetSecurityKeys |
| Reboot | DeviceConfig:1 | Reboot |

All service types are prefixed `urn:dslforum-org:service:`. Control URLs are read from `tr64desc.xml` at runtime, not hard-coded.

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
- **Which WLANConfiguration instance is the guest network** depends on the model (often the last one). The probe prints the SSID of each.
- **Rebooting** is detected from `NewUpTime` going down, plus the screen's own reboot command.
- **Auth**: HTTP digest (MD5, qop=auth). A nonce may expire at any time; the client then retries once with the fresh challenge.

## Open questions
- Whether the guest password can be read and reset over TR-064 on your model.
- Whether byte-rate fields are available, or counters must be sampled and differenced (the firmware assumes the latter).

## Mock router
`tools/mock_router/mock_router.py` implements the same names with made-up data and five scenarios (normal, slow, WAN down, silent, rebooting). It mirrors these expectations; it is not evidence that a real router behaves the same.
