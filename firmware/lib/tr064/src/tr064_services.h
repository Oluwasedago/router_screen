// Typed helpers for the TR-064 calls the screen needs.
//
// STATUS OF THE NAMES BELOW (see docs/router-tr064.md for the full table):
//   - Action and argument names were checked against AVM's published TR-064 PDFs
//     (fritz.support, versions dated 2025/2026). That is "documented", not "tested":
//     nothing here has been run against a real FRITZ!Box yet.
//   - serviceType URNs are the usual AVM ones and are looked up in the router's own
//     tr64desc.xml at run time, so a wrong guess shows up as Status::NotSupported
//     rather than a silent failure. TO VERIFY on the real box.
//   - Which WLANConfiguration index is the guest network is model-dependent. TO VERIFY.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "tr064_client.h"

namespace tr064 {

namespace svc {
// TO VERIFY against the router's tr64desc.xml.
constexpr const char* DeviceInfo = "urn:dslforum-org:service:DeviceInfo:1";
constexpr const char* DeviceConfig = "urn:dslforum-org:service:DeviceConfig:1";
constexpr const char* WANCommonIfc = "urn:dslforum-org:service:WANCommonInterfaceConfig:1";
constexpr const char* WANPPPConn = "urn:dslforum-org:service:WANPPPConnection:1";
constexpr const char* WANIPConn = "urn:dslforum-org:service:WANIPConnection:1";
constexpr const char* Hosts = "urn:dslforum-org:service:Hosts:1";
// WLANConfiguration:<n>. On many 2-band FRITZ!Boxes :3 is the guest network; TO VERIFY.
std::string wlan(int index);
}  // namespace svc

struct DeviceInfo {
  std::string model;
  std::string softwareVersion;
  uint32_t uptimeS = 0;
};

struct WanStatus {
  std::string service;      // which connection service answered (PPP or IP)
  std::string connection;   // NewConnectionStatus: "Connected", "Disconnected", "Connecting", ...
  std::string lastError;    // NewLastConnectionError, e.g. "ERROR_NONE"
  uint32_t uptimeS = 0;     // connection uptime
  std::string externalIp;   // may be empty if the call is not allowed
  bool connected() const { return connection == "Connected"; }
};

struct LinkProperties {
  std::string accessType;     // NewWANAccessType, e.g. "DSL", "X_AVM-DE_Fiber" (TO VERIFY values)
  std::string physicalStatus; // NewPhysicalLinkStatus: "Up", "Down", "Initializing", "Unavailable"
  uint32_t downMaxBps = 0;    // NewLayer1DownstreamMaxBitRate, bits/s
  uint32_t upMaxBps = 0;      // NewLayer1UpstreamMaxBitRate, bits/s
};

struct ByteCounters {
  uint32_t received = 0;  // NewTotalBytesReceived (ui4: wraps at 4 GiB, resets on reconnect)
  uint32_t sent = 0;      // NewTotalBytesSent
};

// AVM online monitor. Documented values are BYTES per second despite the "_bps" names.
// Each value is a comma-separated history; which end is newest is TO VERIFY.
struct OnlineMonitor {
  std::vector<uint32_t> downBytesPerS;  // Newds_current_bps
  std::vector<uint32_t> upBytesPerS;    // Newus_current_bps
  uint32_t maxDownBytesPerS = 0;        // Newmax_ds
  uint32_t maxUpBytesPerS = 0;          // Newmax_us
};

struct HostEntry {
  std::string name;
  std::string ip;
  std::string mac;
  std::string interfaceType;  // "Ethernet", "802.11", ...
  bool active = false;
};

struct WlanInfo {
  std::string ssid;
  bool enabled = false;
  std::string status;  // "Up", "Disabled", ...
};

CallResult getDeviceInfo(Client& c, DeviceInfo& out);
// Tries WANPPPConnection then WANIPConnection and returns the one that is connected,
// or the first one that answered.
CallResult getWanStatus(Client& c, WanStatus& out);
CallResult getLinkProperties(Client& c, LinkProperties& out);
CallResult getByteCounters(Client& c, ByteCounters& out);
CallResult getOnlineMonitor(Client& c, OnlineMonitor& out, int syncGroup = 0);
CallResult getHostCount(Client& c, uint32_t& count);
CallResult getHost(Client& c, uint32_t index, HostEntry& out);
CallResult getWlanInfo(Client& c, int index, WlanInfo& out);
// Needs the "A" (app/admin) right per AVM docs. TO VERIFY that a restricted user can read it.
CallResult getWlanPassphrase(Client& c, int index, std::string& out);

// Write actions. The screen only calls these after a hold-to-confirm.
CallResult reconnect(Client& c, const std::string& connectionService);  // ForceTermination
CallResult reboot(Client& c);                                           // DeviceConfig Reboot

// Comma list "1,2,3" -> numbers. Empty fields are skipped.
std::vector<uint32_t> parseUintList(const std::string& s);

}  // namespace tr064
