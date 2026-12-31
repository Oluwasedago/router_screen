// TR-064 client: service discovery, digest login and the calls the screen needs.
//
// Service and action names are the ones AVM documents and are EXPECTED, not
// verified against a real router yet (see docs/router-tr064.md). The mock in
// tools/mock_router implements the same names.
#pragma once
#include <cstdint>
#include <map>
#include <string>

#include "tr064_digest.h"
#include "tr064_http.h"
#include "tr064_xml.h"

namespace tr064 {

enum class Result {
  Ok,
  Unreachable,  // could not connect: router off, wrong address, or rebooting
  Timeout,      // connected but no reply: router busy or hung
  AuthFailed,   // wrong user or password, or the user lacks the right
  Fault,        // router replied with a SOAP fault; see lastFaultCode()
  BadResponse,  // reply could not be understood
  NoService,    // the router does not offer this service
  Busy,         // router is up but TR-064 is not ready yet (booting): 404 or 503
};

const char* resultName(Result r);

struct DeviceInfo {
  std::string modelName, softwareVersion, hardwareVersion;
  uint32_t uptimeSeconds = 0;
};

struct WanStatus {
  std::string service;           // which connection service answered (PPP or IP URN)
  std::string connectionStatus;  // "Connected", "Connecting", "Disconnected", "Unconfigured", ...
  std::string lastError;
  uint32_t uptimeSeconds = 0;
  bool connected() const { return connectionStatus == "Connected"; }
};

struct LinkProperties {
  std::string accessType;          // e.g. "DSL", "Ethernet", "PON" (router-specific)
  std::string physicalLinkStatus;  // "Up", "Down", "Initializing", ...
  uint32_t downstreamMaxBitRate = 0;
  uint32_t upstreamMaxBitRate = 0;
};

struct HostEntry {
  std::string hostName, ipAddress, macAddress, interfaceType;
  bool active = false;
};

// A station on one Wi-Fi network (WLANConfiguration GetGenericAssociatedDeviceInfo).
// Router firmware update state (UserInterface:1, FRITZ!OS 8.51 on a 5690 Pro,
// read 2026-12-16). autoMode: "all" = installs by itself (factory setting
// there), "important" = installs important ones, "notify" = only reports.
// X_AVM-DE_SetConfig accepted exactly these three there; "check" and "off"
// were refused with fault 402 (tried 2026-12-16).
struct UpdateInfo {
  bool available = false;  // NewUpgradeAvailable
  std::string version;     // NewX_AVM-DE_Version, the new version, may be empty
  std::string state;       // NewX_AVM-DE_UpdateState, e.g. "Stopped"
  std::string autoMode;    // NewX_AVM-DE_AutoUpdateMode
  std::string current;     // NewX_AVM-DE_CurrentFwVersion
};

struct WlanStation {
  std::string macAddress, ipAddress;
  int signal = 0;      // X_AVM-DE_SignalStrength, 0..100 (FRITZ!OS 8.03)
  int speedMbps = 0;   // X_AVM-DE_Speed
};

struct WlanInfo {
  std::string ssid, status;
  std::string bssid;  // the router's MAC for this network (NewBSSID), may be empty
  bool enabled = false;
  int channel = 0;
};

class Client {
 public:
  // cnonceSeed only needs to differ between boots (e.g. esp_random()).
  Client(Transport& transport, std::string user, std::string password, uint32_t cnonceSeed = 1);

  // Reads /tr64desc.xml and records each service's control URL.
  // Called automatically by the first call() if needed.
  Result discover();
  bool hasService(const std::string& serviceType) const;
  // Forget discovered services (e.g. after a router reboot or firmware update).
  void reset();

  // Generic SOAP call. `serviceType` is the full URN.
  Result call(const std::string& serviceType, const std::string& action, const Args& in, Args& out);

  // log (optional): the router's event log, newest line first. A FRITZ!Box
  // sends it in every GetInfo reply (5690 Pro, 2026-12-31: 13.6 KB for 10
  // days), so GetInfo is a heavy call; it is wiped at every router restart.
  Result getDeviceInfo(DeviceInfo& out, std::string* log = nullptr);
  // A FRITZ!Box lists both WANPPPConnection and WANIPConnection; which one
  // carries the real state depends on the line (PPPoE on most DSL). Tries PPP
  // first, then IP, prefers the one that says Connected and remembers it for
  // getExternalIp() and reconnect(). The unused one may fault (seen on a 5690
  // Pro without a line: IP answers fault 401) or say "Unconfigured".
  Result getWanStatus(WanStatus& out);
  Result getExternalIp(std::string& out);
  Result getLinkProperties(LinkProperties& out);
  // Standard 32-bit counters: they wrap, so compute rates with RateMeter.
  Result getTotalBytes(uint32_t& received, uint32_t& sent);
  // AVM extension: the router's own current rate in bytes per second (newest of
  // its 5 s samples). Smoother than the totals, which a 5690 Pro only refreshes
  // about every 5 s (2026-12-12: polling them every 2 s mostly read zero deltas).
  // maxRx/maxTx (optional): the usable maximum in bytes/s (Newmax_ds/us); on DSL
  // close to the provider's bitrate (2026-12-12: 113/41 Mbit/s vs 110/42 in the
  // router log), unlike Layer1 max (140), the line's attainable rate.
  Result getOnlineRate(uint32_t& rxBytesPerSec, uint32_t& txBytesPerSec, uint32_t* maxRx = nullptr,
                       uint32_t* maxTx = nullptr);
  Result getHostCount(int& out);
  Result getHost(int index, HostEntry& out);
  // n is the WLANConfiguration instance (1, 2, 3...). Which one is the guest
  // network depends on the router model: see kGuestWlan.
  Result getWlanInfo(int n, WlanInfo& out);
  Result getWlanPassphrase(int n, std::string& out);
  // Devices connected to Wi-Fi network n (count, then one by index).
  Result getWlanStationCount(int n, int& out);
  Result getWlanStation(int n, int index, WlanStation& out);
  Result setWlanPassphrase(int n, const std::string& passphrase);
  // Per-device internet block (X_AVM-DE_HostFilter, by IPv4 address). The device
  // stays on the LAN/Wi-Fi but gets no internet, IPv4 and IPv6 (5690 Pro,
  // FRITZ!OS 8.03: took effect within 3 s, screen-user may set it; 2026-12-12).
  Result getWanBlocked(const std::string& ip, bool& blocked);
  Result setWanBlocked(const std::string& ip, bool block);
  Result reconnect();  // ForceTermination on the remembered WAN connection service
  Result reboot();     // DeviceConfig Reboot (needs its own user right)
  // Router firmware updates (UserInterface:1). getUpdateInfo makes two calls.
  Result getUpdateInfo(UpdateInfo& out);
  Result checkForUpdate();  // ask the router to look for a new version now
  Result startUpdate();     // install the available version; the router restarts
  Result setAutoUpdateMode(const std::string& mode);

  int lastFaultCode() const { return faultCode_; }
  const std::string& lastFaultText() const { return faultText_; }

  // Guest network instance on a FRITZ!Box 5690 Pro (FRITZ!OS 8.03), seen in a
  // probe on 2026-12-04: 1 = 2.4 GHz, 2 = 5 GHz, 3 = 6 GHz, 4 = guest.
  // Other models may differ: run tools/router_probe.py and check the SSIDs.
  static constexpr int kGuestWlan = 4;

  static const char* const kDeviceInfo;
  static const char* const kDeviceConfig;
  static const char* const kWanPpp;
  static const char* const kWanIp;
  static const char* const kWanCommon;
  static const char* const kHosts;
  static const char* const kHostFilter;
  static const char* const kUserIf;
  static std::string wlanService(int n);

 private:
  Result sendWithAuth(HttpRequest& req, HttpResponse& resp);
  static Result fromTransport(TransportError e);
  std::string nextCnonce();
  const std::string& wanService();

  Transport& transport_;
  std::string user_, password_;
  std::map<std::string, std::string> controlUrls_;  // service type -> control URL
  std::string wanService_;                          // chosen by getWanStatus()
  DigestChallenge challenge_;
  uint32_t nc_ = 0;
  uint32_t rng_;
  int faultCode_ = 0;
  std::string faultText_;
};

}  // namespace tr064
