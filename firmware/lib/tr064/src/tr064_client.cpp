#include "tr064_client.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace tr064 {

const char* const Client::kDeviceInfo = "urn:dslforum-org:service:DeviceInfo:1";
const char* const Client::kDeviceConfig = "urn:dslforum-org:service:DeviceConfig:1";
const char* const Client::kWanPpp = "urn:dslforum-org:service:WANPPPConnection:1";
const char* const Client::kWanIp = "urn:dslforum-org:service:WANIPConnection:1";
const char* const Client::kWanCommon = "urn:dslforum-org:service:WANCommonInterfaceConfig:1";
const char* const Client::kHosts = "urn:dslforum-org:service:Hosts:1";
const char* const Client::kHostFilter = "urn:dslforum-org:service:X_AVM-DE_HostFilter:1";
const char* const Client::kUserIf = "urn:dslforum-org:service:UserInterface:1";

std::string Client::wlanService(int n) {
  return "urn:dslforum-org:service:WLANConfiguration:" + std::to_string(n);
}

const char* resultName(Result r) {
  switch (r) {
    case Result::Ok: return "Ok";
    case Result::Unreachable: return "Unreachable";
    case Result::Timeout: return "Timeout";
    case Result::AuthFailed: return "AuthFailed";
    case Result::Fault: return "Fault";
    case Result::BadResponse: return "BadResponse";
    case Result::NoService: return "NoService";
    case Result::Busy: return "Busy";
  }
  return "?";
}

namespace {

std::string get(const Args& a, const char* key) {
  for (const auto& kv : a)
    if (kv.first == key) return kv.second;
  return std::string();
}

uint32_t getU32(const Args& a, const char* key) {
  return static_cast<uint32_t>(std::strtoul(get(a, key).c_str(), nullptr, 10));
}

bool getBool(const Args& a, const char* key) {
  const std::string v = get(a, key);
  return v == "1" || v == "true";
}

}  // namespace

Client::Client(Transport& transport, std::string user, std::string password, uint32_t cnonceSeed)
    : transport_(transport), user_(std::move(user)), password_(std::move(password)),
      rng_(cnonceSeed ? cnonceSeed : 1) {}

void Client::reset() {
  controlUrls_.clear();
  wanService_.clear();
  challenge_ = DigestChallenge();
  nc_ = 0;
}

bool Client::hasService(const std::string& serviceType) const {
  return controlUrls_.count(serviceType) != 0;
}

Result Client::fromTransport(TransportError e) {
  switch (e) {
    case TransportError::None: return Result::Ok;
    case TransportError::Connect: return Result::Unreachable;
    case TransportError::Timeout: return Result::Timeout;
    case TransportError::Protocol: return Result::BadResponse;
  }
  return Result::BadResponse;
}

std::string Client::nextCnonce() {
  // xorshift32: unpredictable enough for a cnonce on the home network.
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  char buf[9];
  std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(rng_));
  return buf;
}

Result Client::discover() {
  HttpRequest req;
  req.method = "GET";
  req.path = "/tr64desc.xml";
  HttpResponse resp;
  const Result r = fromTransport(transport_.send(req, resp));
  if (r != Result::Ok) return r;
  // A FRITZ!Box 5690 Pro answered 404 here for ~5 s late in a reboot (seen
  // 2026-12-04); 503 is the generic "not ready" answer. Both mean booting.
  if (resp.status == 404 || resp.status == 503) return Result::Busy;
  if (resp.status != 200) return Result::BadResponse;

  controlUrls_.clear();
  wanService_.clear();
  std::string inner;
  size_t pos = 0, end = 0;
  while (xmlFindElement(resp.body, "service", inner, pos, &end)) {
    std::string type, url;
    if (xmlFindText(inner, "serviceType", type) && xmlFindText(inner, "controlURL", url))
      controlUrls_[type] = url;
    pos = end;
  }
  return controlUrls_.empty() ? Result::BadResponse : Result::Ok;
}

Result Client::sendWithAuth(HttpRequest& req, HttpResponse& resp) {
  const size_t baseHeaders = req.headers.size();
  // Try at most twice: once with what we have, once with a fresh challenge.
  for (int attempt = 0; attempt < 2; ++attempt) {
    req.headers.resize(baseHeaders);
    if (challenge_.valid)
      req.headers.emplace_back("Authorization", digestAuthorization(challenge_, user_, password_, req.method,
                                                                    req.path, ++nc_, nextCnonce()));
    const Result r = fromTransport(transport_.send(req, resp));
    if (r != Result::Ok) return r;
    if (resp.status != 401) return Result::Ok;

    DigestChallenge fresh;
    if (!parseDigestChallenge(resp.header("WWW-Authenticate"), fresh)) return Result::AuthFailed;
    // A second 401 on a fresh nonce means the credentials are wrong,
    // unless the server says the nonce was only stale.
    const bool hadAuth = challenge_.valid;
    challenge_ = fresh;
    nc_ = 0;
    if (hadAuth && attempt == 1 && !fresh.stale) return Result::AuthFailed;
  }
  return Result::AuthFailed;
}

Result Client::call(const std::string& serviceType, const std::string& action, const Args& in, Args& out) {
  out.clear();
  faultCode_ = 0;
  faultText_.clear();
  if (controlUrls_.empty()) {
    const Result r = discover();
    if (r != Result::Ok) return r;
  }
  const auto it = controlUrls_.find(serviceType);
  if (it == controlUrls_.end()) return Result::NoService;

  HttpRequest req;
  req.method = "POST";
  req.path = it->second;
  req.headers.emplace_back("Content-Type", "text/xml; charset=\"utf-8\"");
  req.headers.emplace_back("SOAPAction", "\"" + serviceType + "#" + action + "\"");
  req.body = soapEnvelope(serviceType, action, in);

  HttpResponse resp;
  const Result r = sendWithAuth(req, resp);
  if (r != Result::Ok) return r;
  if (resp.status == 401) return Result::AuthFailed;
  if (resp.status == 503) return Result::Busy;
  if (resp.status == 404) {
    // A control URL that worked before is gone: booting or new firmware.
    // Forget the services so the next call reads tr64desc.xml again.
    controlUrls_.clear();
    wanService_.clear();
    return Result::Busy;
  }

  if (resp.status == 500) {
    std::string code;
    if (!xmlFindText(resp.body, "errorCode", code)) return Result::BadResponse;
    faultCode_ = std::atoi(code.c_str());
    xmlFindText(resp.body, "errorDescription", faultText_);
    // Some routers answer a missing right with fault 606 (Action Not Authorized).
    return faultCode_ == 606 ? Result::AuthFailed : Result::Fault;
  }
  if (resp.status != 200) return Result::BadResponse;

  std::string inner;
  if (!xmlFindElement(resp.body, action + "Response", inner)) return Result::BadResponse;
  out = xmlChildren(inner);
  return Result::Ok;
}

Result Client::getDeviceInfo(DeviceInfo& o, std::string* log) {
  Args a;
  const Result r = call(kDeviceInfo, "GetInfo", {}, a);
  if (r != Result::Ok) return r;
  o.modelName = get(a, "NewModelName");
  o.softwareVersion = get(a, "NewSoftwareVersion");
  o.hardwareVersion = get(a, "NewHardwareVersion");
  o.uptimeSeconds = getU32(a, "NewUpTime");
  if (log) *log = get(a, "NewDeviceLog");
  return r;
}

const std::string& Client::wanService() {
  if (wanService_.empty()) {
    WanStatus ignored;
    getWanStatus(ignored);  // picks the service that answers, if any
    if (wanService_.empty()) wanService_ = hasService(kWanPpp) ? kWanPpp : kWanIp;
  }
  return wanService_;
}

Result Client::getWanStatus(WanStatus& o) {
  Result chosen = Result::NoService;
  bool have = false;
  for (const char* service : {kWanPpp, kWanIp}) {
    Args a;
    const Result r = call(service, "GetStatusInfo", {}, a);
    if (r == Result::NoService) continue;
    if (r != Result::Ok) {
      // A network-level failure will not get better on the other service.
      // A fault (the 5690 Pro answers 401 "Invalid Action" on the unused
      // service) or a missing right just means "try the other one".
      if (r != Result::Fault && r != Result::AuthFailed) return r;
      if (!have) chosen = r;
      continue;
    }
    WanStatus w;
    w.service = service;
    w.connectionStatus = get(a, "NewConnectionStatus");
    w.lastError = get(a, "NewLastConnectionError");
    w.uptimeSeconds = getU32(a, "NewUptime");
    // Keep the first answer unless a later one is connected, or the first was
    // just the unused service ("Unconfigured").
    if (!have || w.connected() || o.connectionStatus == "Unconfigured") {
      o = w;
      have = true;
      chosen = Result::Ok;
    }
    if (w.connected()) break;
  }
  if (have && o.connectionStatus != "Unconfigured") wanService_ = o.service;
  return chosen;
}

Result Client::getExternalIp(std::string& o) {
  Args a;
  const Result r = call(wanService(), "GetExternalIPAddress", {}, a);
  if (r == Result::Ok) o = get(a, "NewExternalIPAddress");
  return r;
}

Result Client::getLinkProperties(LinkProperties& o) {
  Args a;
  const Result r = call(kWanCommon, "GetCommonLinkProperties", {}, a);
  if (r != Result::Ok) return r;
  o.accessType = get(a, "NewWANAccessType");
  o.physicalLinkStatus = get(a, "NewPhysicalLinkStatus");
  o.downstreamMaxBitRate = getU32(a, "NewLayer1DownstreamMaxBitRate");
  o.upstreamMaxBitRate = getU32(a, "NewLayer1UpstreamMaxBitRate");
  return r;
}

Result Client::getTotalBytes(uint32_t& received, uint32_t& sent) {
  Args a;
  Result r = call(kWanCommon, "GetTotalBytesReceived", {}, a);
  if (r != Result::Ok) return r;
  received = getU32(a, "NewTotalBytesReceived");
  r = call(kWanCommon, "GetTotalBytesSent", {}, a);
  if (r != Result::Ok) return r;
  sent = getU32(a, "NewTotalBytesSent");
  return r;
}

Result Client::getOnlineRate(uint32_t& rx, uint32_t& tx, uint32_t* maxRx, uint32_t* maxTx) {
  Args a;
  const Result r = call(kWanCommon, "X_AVM-DE_GetOnlineMonitor", {{"NewSyncGroupIndex", "0"}}, a);
  if (r != Result::Ok) return r;
  // Comma-separated history, newest first: "3225,3273,8717,..."
  auto first = [&](const char* key) -> uint32_t {
    const std::string v = get(a, key);
    return static_cast<uint32_t>(strtoul(v.c_str(), nullptr, 10));
  };
  if (get(a, "Newds_current_bps").empty()) return Result::BadResponse;
  rx = first("Newds_current_bps");
  tx = first("Newus_current_bps");
  if (maxRx) *maxRx = getU32(a, "Newmax_ds");
  if (maxTx) *maxTx = getU32(a, "Newmax_us");
  return r;
}

Result Client::getWlanStationCount(int n, int& o) {
  Args a;
  const Result r = call(wlanService(n), "GetTotalAssociations", {}, a);
  if (r == Result::Ok) o = static_cast<int>(getU32(a, "NewTotalAssociations"));
  return r;
}

Result Client::getWlanStation(int n, int index, WlanStation& o) {
  Args a;
  const Result r =
      call(wlanService(n), "GetGenericAssociatedDeviceInfo", {{"NewAssociatedDeviceIndex", std::to_string(index)}}, a);
  if (r != Result::Ok) return r;
  o.macAddress = get(a, "NewAssociatedDeviceMACAddress");
  o.ipAddress = get(a, "NewAssociatedDeviceIPAddress");
  o.signal = static_cast<int>(getU32(a, "NewX_AVM-DE_SignalStrength"));
  o.speedMbps = static_cast<int>(getU32(a, "NewX_AVM-DE_Speed"));
  return r;
}

Result Client::getWanBlocked(const std::string& ip, bool& blocked) {
  Args a;
  const Result r = call(kHostFilter, "GetWANAccessByIP", {{"NewIPv4Address", ip}}, a);
  if (r == Result::Ok) blocked = get(a, "NewDisallow") == "1";
  return r;
}

Result Client::setWanBlocked(const std::string& ip, bool block) {
  Args a;
  return call(kHostFilter, "DisallowWANAccessByIP", {{"NewIPv4Address", ip}, {"NewDisallow", block ? "1" : "0"}}, a);
}

Result Client::getHostCount(int& o) {
  Args a;
  const Result r = call(kHosts, "GetHostNumberOfEntries", {}, a);
  if (r == Result::Ok) o = static_cast<int>(getU32(a, "NewHostNumberOfEntries"));
  return r;
}

Result Client::getHost(int index, HostEntry& o) {
  Args a;
  const Result r = call(kHosts, "GetGenericHostEntry", {{"NewIndex", std::to_string(index)}}, a);
  if (r != Result::Ok) return r;
  o.hostName = get(a, "NewHostName");
  o.ipAddress = get(a, "NewIPAddress");
  o.macAddress = get(a, "NewMACAddress");
  o.interfaceType = get(a, "NewInterfaceType");
  o.active = getBool(a, "NewActive");
  return r;
}

Result Client::getWlanInfo(int n, WlanInfo& o) {
  Args a;
  const Result r = call(wlanService(n), "GetInfo", {}, a);
  if (r != Result::Ok) return r;
  o.ssid = get(a, "NewSSID");
  o.status = get(a, "NewStatus");
  o.enabled = getBool(a, "NewEnable");
  o.channel = static_cast<int>(getU32(a, "NewChannel"));
  o.bssid = get(a, "NewBSSID");
  return r;
}

Result Client::getWlanPassphrase(int n, std::string& o) {
  Args a;
  const Result r = call(wlanService(n), "GetSecurityKeys", {}, a);
  if (r == Result::Ok) o = get(a, "NewKeyPassphrase");
  return r;
}

Result Client::setWlanPassphrase(int n, const std::string& passphrase) {
  // Expected to need all key arguments; WEP keys left empty.
  Args a;
  return call(wlanService(n), "SetSecurityKeys",
              {{"NewWEPKey0", ""}, {"NewWEPKey1", ""}, {"NewWEPKey2", ""}, {"NewWEPKey3", ""},
               {"NewPreSharedKey", ""}, {"NewKeyPassphrase", passphrase}},
              a);
}

Result Client::reconnect() {
  Args a;
  return call(wanService(), "ForceTermination", {}, a);
}

Result Client::reboot() {
  Args a;
  return call(kDeviceConfig, "Reboot", {}, a);
}

Result Client::getUpdateInfo(UpdateInfo& o) {
  Args a;
  Result r = call(kUserIf, "GetInfo", {}, a);
  if (r != Result::Ok) return r;
  o.available = get(a, "NewUpgradeAvailable") == "1";
  o.version = get(a, "NewX_AVM-DE_Version");
  o.state = get(a, "NewX_AVM-DE_UpdateState");
  Args b;
  r = call(kUserIf, "X_AVM-DE_GetInfo", {}, b);
  if (r != Result::Ok) return r;
  o.autoMode = get(b, "NewX_AVM-DE_AutoUpdateMode");
  o.current = get(b, "NewX_AVM-DE_CurrentFwVersion");
  return r;
}

Result Client::checkForUpdate() {
  Args a;
  return call(kUserIf, "X_AVM-DE_CheckUpdate", {}, a);
}

Result Client::startUpdate() {
  Args a;
  return call(kUserIf, "X_AVM-DE_DoUpdate", {}, a);
}

Result Client::setAutoUpdateMode(const std::string& mode) {
  Args a;
  return call(kUserIf, "X_AVM-DE_SetConfig", {{"NewX_AVM-DE_AutoUpdateMode", mode}}, a);
}

}  // namespace tr064
