// Network side of the screen: Wi-Fi, time (NTP) and a background task that
// polls the router over TR-064 and runs user actions. The UI thread only
// reads snapshots, so a slow or dead router never freezes the screen.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "tr064_client.h"

namespace net {

struct Snapshot {
  uint32_t version = 0;  // bumps on every change
  uint32_t polls = 0;    // completed router polls (one mood sample each)

  // This screen
  bool wifiUp = false;
  int rssi = 0;
  std::string ip;
  bool timeValid = false;

  // Router
  bool routerReachable = false;
  bool everReached = false;
  tr064::Result lastResult = tr064::Result::Unreachable;
  bool authFailed = false;
  uint32_t lastOkMs = 0;
  tr064::DeviceInfo info;
  bool uptimeReset = false;  // uptime went down since the previous poll
  bool haveWan = false;
  tr064::WanStatus wan;
  bool haveLink = false;
  tr064::LinkProperties link;
  std::string externalIp;
  bool rateValid = false;
  double downMbps = 0, upMbps = 0;
  bool haveHosts = false;
  uint32_t hostsVersion = 0;
  std::vector<tr064::HostEntry> hosts;
  bool haveWlan[4] = {};
  tr064::WlanInfo wlan[4];  // WLANConfiguration 1..4 (4 = guest on the 5690 Pro)
  bool haveGuestPw = false;
  std::string guestPw;
  bool rebooting = false;  // reboot sent, router not back yet
  uint32_t rebootSentMs = 0;

  uint32_t toastVersion = 0;  // result of the last user action
  std::string toast;
};

enum class Action { Reconnect, Reboot, GuestToggle, GuestNewPassword, Refresh };

void begin();
Snapshot snapshot();
void request(Action a, const std::string& arg = "");

}  // namespace net
