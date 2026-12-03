# Router notes (TR-064)

Developed against a FRITZ!Box. **Every service and action name below is expected, not verified. Check them against your router's own `tr64desc.xml` before relying on them.**

| Need | Expected service |
|---|---|
| Model, firmware, uptime | DeviceInfo |
| WAN state, external address, reconnect | WANIPConnection |
| Link rate, byte counters or rates | WANCommonInterfaceConfig |
| Device list | Hosts |
| Wi-Fi and guest name / key | WLANConfiguration |
| Reboot | DeviceConfig |

## Setup
1. In the router's home-network settings, allow access for applications (TR-064).
2. Create a dedicated user for the screen with only the rights it needs. Reboot is a separate right.
3. Put the address, user and password in `firmware/include/secrets.h` (never commit it).

## Open questions
- Whether the guest password can be read and reset over TR-064 on your model.
- Whether byte-rate fields are available, or counters must be sampled and differenced.
