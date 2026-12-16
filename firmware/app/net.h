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
  int lastRssi = 0;  // signal while last connected (0 = never connected)
  std::string bssid;  // access point this screen is on (MAC), empty off Wi-Fi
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
  double usableDnMbps = 0, usableUpMbps = 0;  // router's usable maximum (online monitor), 0 unknown
  bool haveHosts = false;
  uint32_t hostsVersion = 0;
  std::vector<tr064::HostEntry> hosts;
  bool haveWlan[4] = {};
  tr064::WlanInfo wlan[4];  // WLANConfiguration 1..4 (4 = guest on the 5690 Pro)
  bool haveGuestPw = false;
  std::string guestPw;
  std::vector<std::string> blockedIps;  // devices whose internet is blocked (HostFilter)
  int guestCount = -1;  // devices on the guest Wi-Fi, -1 unknown
  uint32_t stationsVersion = 0;
  std::vector<tr064::WlanStation> stations;  // main Wi-Fi (networks 1-3): signal per MAC

  // Internet checks (separate task, every 10 s; independent of TR-064)
  bool checksRun = false;   // at least one round done
  bool internetOk = false;  // ping answered
  int pingMs = -1;          // median of 3, -1 none
  bool dnsOk = false;       // the router's DNS answered with an address
  int dnsMs = -1;
  bool extDnsOk = false;    // an external resolver (1.1.1.1, then 9.9.9.9) answered
  int extDnsMs = -1;
  bool ipViaTcp = false;    // pings failed but TCP 443 to 1.1.1.1 connected
  double lossPct = -1;      // internet echo loss over 5 min, -1 until 10 rounds
  int jitterMs = -1;        // internet echo jitter over 5 min, -1 unknown
  int routerPingMs = -1;    // echo to the router itself, median, -1 none
  double routerLossPct = -1;  // loss on the hop to the router (this screen's Wi-Fi), -1 until 10 rounds
  int rounds = 0;           // check rounds since start
  int roundLost = 0, roundSent = 0;  // internet echoes of the last round that counted for loss
  uint32_t checksAtMs = 0;

  bool rebooting = false;  // reboot sent, router not back yet
  uint32_t rebootSentMs = 0;
  uint32_t rebootHoldMs = 240000;  // how long "rebooting" may last (longer for a firmware update)
  bool updating = false;           // the reboot is a router firmware update sent from the screen

  // Router firmware update (read every 6 h; the router is asked to look once a day).
  bool updKnown = false;
  tr064::UpdateInfo upd;
  uint32_t updAtMs = 0;

  // Access points left because they did not reach the router (model::ApHop).
  uint32_t apHops = 0;
  int apStrikes = 0;            // times in a row the last one failed
  uint32_t apAvoidMin = 0;      // how long it is avoided, minutes

  uint32_t toastVersion = 0;  // result of the last user action
  std::string toast;
};

// Block/Unblock: arg = IPv4. UpdateMode: arg = "notify" (only report) or "all".
enum class Action { Reconnect, Reboot, GuestToggle, GuestNewPassword, Refresh, Block, Unblock,
                    UpdateRead, UpdateNow, UpdateMode };

// Run the internet checks now (Diagnose "check again").
// What the screen has sent since it started (owner question 2026-12-16: is
// the screen a load on the router?). One TR-064 request = one TCP connection.
struct Load {
  uint32_t tr064Requests = 0, tr064Failures = 0, tr064Unauthorized = 0, tr064MsTotal = 0, tr064MsMax = 0;
  uint64_t tr064BytesOut = 0, tr064BytesIn = 0;
  uint32_t echoRouter = 0, echoRouterLost = 0, echoInet = 0, echoInetLost = 0;
  uint32_t dnsQueries = 0, dnsFailures = 0, tcpProbes = 0, checkRounds = 0;
  uint32_t sinceMs = 0;
};
Load load();
void checkNow();

void begin();
Snapshot snapshot();
// Unused stack (bytes) of the polling and checks tasks, -1 if not started.
void stackFree(int& poll, int& checks);
void request(Action a, const std::string& arg = "");

}  // namespace net
