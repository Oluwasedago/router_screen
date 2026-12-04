#include "tr064_services.h"

#include <cstdlib>

namespace tr064 {

namespace svc {
std::string wlan(int index) {
  return "urn:dslforum-org:service:WLANConfiguration:" + std::to_string(index);
}
}  // namespace svc

namespace {
uint32_t u32(const std::string& s) { return uint32_t(strtoul(s.c_str(), nullptr, 10)); }
}  // namespace

std::vector<uint32_t> parseUintList(const std::string& s) {
  std::vector<uint32_t> v;
  size_t i = 0;
  while (i <= s.size()) {
    size_t j = s.find(',', i);
    if (j == std::string::npos) j = s.size();
    std::string t = s.substr(i, j - i);
    if (t.find_first_of("0123456789") != std::string::npos) v.push_back(u32(t));
    i = j + 1;
  }
  return v;
}

CallResult getDeviceInfo(Client& c, DeviceInfo& out) {
  CallResult r = c.call(svc::DeviceInfo, "GetInfo");
  if (r.ok()) {
    out.model = r.get("NewModelName");
    out.softwareVersion = r.get("NewSoftwareVersion");
    out.uptimeS = u32(r.get("NewUpTime"));
  }
  return r;
}

CallResult getWanStatus(Client& c, WanStatus& out) {
  // A FRITZ!Box lists both connection services; on PPPoE lines (typical for DSL and
  // Telekom fibre) the PPP one carries the real state. Prefer whichever says Connected.
  CallResult chosen;
  chosen.status = Status::NotSupported;
  bool haveOk = false;
  for (const char* service : {svc::WANPPPConn, svc::WANIPConn}) {
    CallResult r = c.call(service, "GetStatusInfo");
    if (r.status == Status::NotSupported) continue;
    if (!r.ok()) {
      // Network-level failures will not get better on the second service.
      if (r.status != Status::SoapFault && r.status != Status::AuthFailed) return r;
      if (!haveOk && chosen.status == Status::NotSupported) chosen = r;
      continue;
    }
    WanStatus w;
    w.service = service;
    w.connection = r.get("NewConnectionStatus");
    w.lastError = r.get("NewLastConnectionError");
    w.uptimeS = u32(r.get("NewUptime"));
    if (!haveOk || w.connected()) {
      out = w;
      chosen = r;
      haveOk = true;
    }
    if (w.connected()) break;
  }
  if (haveOk && out.connected()) {
    CallResult ip = c.call(out.service, "GetExternalIPAddress");
    if (ip.ok()) out.externalIp = ip.get("NewExternalIPAddress");
  }
  return chosen;
}

CallResult getLinkProperties(Client& c, LinkProperties& out) {
  CallResult r = c.call(svc::WANCommonIfc, "GetCommonLinkProperties");
  if (r.ok()) {
    out.accessType = r.get("NewWANAccessType");
    out.physicalStatus = r.get("NewPhysicalLinkStatus");
    out.downMaxBps = u32(r.get("NewLayer1DownstreamMaxBitRate"));
    out.upMaxBps = u32(r.get("NewLayer1UpstreamMaxBitRate"));
  }
  return r;
}

CallResult getByteCounters(Client& c, ByteCounters& out) {
  CallResult r = c.call(svc::WANCommonIfc, "GetTotalBytesReceived");
  if (!r.ok()) return r;
  out.received = u32(r.get("NewTotalBytesReceived"));
  r = c.call(svc::WANCommonIfc, "GetTotalBytesSent");
  if (r.ok()) out.sent = u32(r.get("NewTotalBytesSent"));
  return r;
}

CallResult getOnlineMonitor(Client& c, OnlineMonitor& out, int syncGroup) {
  CallResult r = c.call(svc::WANCommonIfc, "X_AVM-DE_GetOnlineMonitor",
                        {{"NewSyncGroupIndex", std::to_string(syncGroup)}});
  if (r.ok()) {
    out.downBytesPerS = parseUintList(r.get("Newds_current_bps"));
    out.upBytesPerS = parseUintList(r.get("Newus_current_bps"));
    out.maxDownBytesPerS = u32(r.get("Newmax_ds"));
    out.maxUpBytesPerS = u32(r.get("Newmax_us"));
  }
  return r;
}

CallResult getHostCount(Client& c, uint32_t& count) {
  CallResult r = c.call(svc::Hosts, "GetHostNumberOfEntries");
  if (r.ok()) count = u32(r.get("NewHostNumberOfEntries"));
  return r;
}

CallResult getHost(Client& c, uint32_t index, HostEntry& out) {
  CallResult r = c.call(svc::Hosts, "GetGenericHostEntry", {{"NewIndex", std::to_string(index)}});
  if (r.ok()) {
    out.name = r.get("NewHostName");
    out.ip = r.get("NewIPAddress");
    out.mac = r.get("NewMACAddress");
    out.interfaceType = r.get("NewInterfaceType");
    out.active = r.get("NewActive") == "1";
  }
  return r;
}

CallResult getWlanInfo(Client& c, int index, WlanInfo& out) {
  CallResult r = c.call(svc::wlan(index), "GetInfo");
  if (r.ok()) {
    out.ssid = r.get("NewSSID");
    out.enabled = r.get("NewEnable") == "1";
    out.status = r.get("NewStatus");
  }
  return r;
}

CallResult getWlanPassphrase(Client& c, int index, std::string& out) {
  CallResult r = c.call(svc::wlan(index), "GetSecurityKeys");
  if (r.ok()) out = r.get("NewKeyPassphrase");
  return r;
}

CallResult reconnect(Client& c, const std::string& connectionService) {
  return c.call(connectionService, "ForceTermination");
}

CallResult reboot(Client& c) { return c.call(svc::DeviceConfig, "Reboot"); }

}  // namespace tr064
