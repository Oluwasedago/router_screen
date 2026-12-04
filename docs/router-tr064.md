# Router notes (TR-064)

Developed against a FRITZ!Box. **Nothing here has been tested on a real router yet.** The client runs against the mock router in `tools/mock_router/`, which imitates what AVM documents. It is not a recording of a real box.

Three levels are used below:

| Level | Meaning |
|---|---|
| **Documented** | Stated in AVM's published TR-064 PDFs ([fritz.support](https://fritz.support/resources/TR-064_First_Steps.pdf), versions from 2025 to 2026). Still not tested on our box. |
| **Assumed** | The usual value seen in other open source clients, or a guess. The code looks it up at run time where it can. |
| **To verify** | Open. Check with `tr064probe` against the real router. |

## Transport and login

| Item | Level | Value |
|---|---|---|
| Description file | Documented | `http://<router>:49000/tr64desc.xml` |
| HTTPS port | Documented | 49443 (`DeviceInfo` `GetSecurityPort`). The client speaks plain HTTP only for now. |
| Login | Documented | HTTP digest (MD5). The client supports MD5 with `qop=auth`. |
| Digest realm | To verify | The client takes it from the router's challenge, so the value does not matter to the code. (`F!Box SOAP-Auth` is the realm AVM names for the other login method, SOAP content-level auth.) |
| SOAPACTION header | Documented | `"<serviceType>#<Action>"` |

## Services and actions the screen uses

serviceType URNs are **assumed**. The client finds each control URL in the router's own `tr64desc.xml`, so a wrong URN shows up as `not_supported` rather than a silent failure.

| Need | serviceType (assumed) | Action | Out-arguments used | Level |
|---|---|---|---|---|
| Model, firmware, uptime | `DeviceInfo:1` | `GetInfo` | `NewModelName`, `NewSoftwareVersion`, `NewUpTime` | Action documented; argument names to verify |
| WAN state | `WANPPPConnection:1`, then `WANIPConnection:1` | `GetStatusInfo` | `NewConnectionStatus`, `NewLastConnectionError`, `NewUptime` | Action documented; argument names to verify |
| External address | same | `GetExternalIPAddress` | `NewExternalIPAddress` | Action documented |
| Reconnect | same | `ForceTermination` | | Action documented (right C) |
| Line rate | `WANCommonInterfaceConfig:1` | `GetCommonLinkProperties` | `NewLayer1DownstreamMaxBitRate`, `NewLayer1UpstreamMaxBitRate` (bit/s), `NewPhysicalLinkStatus`, `NewWANAccessType` | Documented |
| Byte counters | same | `GetTotalBytesReceived`, `GetTotalBytesSent` | `NewTotalBytesReceived`, `NewTotalBytesSent` | Documented: **ui4 (32-bit)**, reset to 0 on a new connection. No 64-bit variant is listed. |
| Byte rates | same | `X_AVM-DE_GetOnlineMonitor` (in: `NewSyncGroupIndex`) | `Newds_current_bps`, `Newus_current_bps`, `Newmax_ds`, `Newmax_us` | Documented: **bytes per second** despite the `_bps` names, type string. List format and which end is newest: to verify. |
| Current utilisation | same | `GetCommonLinkProperties` | `NewX_AVM-DE_DownstreamCurrentUtilization`, `NewX_AVM-DE_UpstreamCurrentUtilization` | Documented name; unit and meaning to verify. Not used yet. |
| Device list | `Hosts:1` | `GetHostNumberOfEntries`, `GetGenericHostEntry` (in: `NewIndex`) | `NewHostName`, `NewIPAddress`, `NewMACAddress`, `NewInterfaceType`, `NewActive` | Actions documented; argument names to verify |
| Wi-Fi name | `WLANConfiguration:<n>` | `GetInfo` | `NewSSID`, `NewEnable`, `NewStatus` | Action documented |
| Guest key | `WLANConfiguration:<n>` | `GetSecurityKeys` | `NewKeyPassphrase` | Action documented, needs right **A**. Whether a restricted user may call it: to verify. |
| Guest key reset | `WLANConfiguration:<n>` | `SetSecurityKeys` | | Documented, right **A** for the guest AP. Not implemented yet. |
| Reboot | `DeviceConfig:1` | `Reboot` | | Documented (right C) |

### Which index is the guest network?

**To verify.** On many two-band FRITZ!Boxes `WLANConfiguration:3` is the guest network, and `tr064probe` uses 3 by default (`--wlan N` to change it). The FRITZ!Box 5690 Pro is a Wi-Fi 7 box with more radios, so the guest network may be a higher index such as `:4`. Check the SSIDs that `--wlan 1` to `--wlan 4` report.

## How live speed is measured

The gauges show live traffic, not a speed test.

1. **Primary:** sample `GetTotalBytesReceived` and `GetTotalBytesSent` and take differences (`RateMeter`). The counters are 32 bit, so at 1 Gbit/s they wrap about every 34 s. Poll at least every 10 s. A drop in the counter is a wrap if the old value was in the top quarter of the range, otherwise a reset (reconnect or reboot). After a reset that sample is skipped.
2. **Alternative:** `X_AVM-DE_GetOnlineMonitor` gives rates directly, in bytes/s. Prefer it if it turns out to be reliable on our box, because it avoids the wrap problem.

## Setup

1. In the router's home-network settings, allow access for applications (TR-064).
2. Create a dedicated user for the screen with only the rights it needs. Reboot (C) and guest key (A) are separate rights.
3. Put the address, user and password in `firmware/include/secrets.h` (never commit it).

## Check the real router from a PC (before the board arrives)

```sh
make probe
TR064_PASSWORD='...' tools/native/build/tr064probe --host 192.168.178.1 --user screen-user --hosts --rates 5
```

The password is read only from the environment variable. The probe never prints the Wi-Fi key, only whether it could be read (`wlan.passphrase.length`). Write actions (`--reboot`, `--reconnect`) need `--yes`.

What to record from the first real run:

- [ ] `discover=ok` and the service count
- [ ] Which services report `not_supported` (wrong URN guesses)
- [ ] `wan.service`: PPP or IP on our line
- [ ] Byte counters change, and `rate.down_mbps` is plausible
- [ ] `monitor.*`: values present, list length, which end is newest
- [ ] Guest network index and whether `--passphrase` works for the restricted user
