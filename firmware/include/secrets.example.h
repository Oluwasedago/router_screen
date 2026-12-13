// Copy to secrets.h (ignored by git) and fill in. Never commit real values.
#pragma once
#define WIFI_SSID     "your-wifi-name"
#define WIFI_PASSWORD "your-wifi-password"
#define ROUTER_HOST   "192.168.178.1"
#define ROUTER_USER   "screen-user"
#define ROUTER_PASS   "screen-user-password"
// PIN needed on the screen to reboot the router (digits only, up to 8). Empty = reboot disabled.
#define REBOOT_PIN    ""
// Password for firmware updates over Wi-Fi (tools/ota_upload.ps1). Empty = off.
#define OTA_PASSWORD  ""
