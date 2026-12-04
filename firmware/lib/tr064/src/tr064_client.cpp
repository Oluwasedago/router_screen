#include "tr064_client.h"

#include <cstdio>

#if defined(ESP_PLATFORM)
#include <esp_random.h>
#else
#include <random>
#endif

namespace tr064 {
namespace {

std::string defaultCnonce() {
  uint32_t a, b;
#if defined(ESP_PLATFORM)
  a = esp_random();
  b = esp_random();
#else
  static std::random_device rd;
  a = rd();
  b = rd();
#endif
  char buf[17];
  snprintf(buf, sizeof buf, "%08x%08x", (unsigned)a, (unsigned)b);
  return buf;
}

Status fromNet(NetResult r) {
  switch (r) {
    case NetResult::Ok: return Status::Ok;
    case NetResult::ConnectFailed: return Status::Unreachable;
    case NetResult::Timeout: return Status::Timeout;
    case NetResult::IoError: return Status::NetError;
  }
  return Status::NetError;
}

}  // namespace

const char* statusName(Status s) {
  switch (s) {
    case Status::Ok: return "ok";
    case Status::Unreachable: return "unreachable";
    case Status::Timeout: return "timeout";
    case Status::NetError: return "net_error";
    case Status::BadResponse: return "bad_response";
    case Status::HttpError: return "http_error";
    case Status::AuthFailed: return "auth_failed";
    case Status::SoapFault: return "soap_fault";
    case Status::NotSupported: return "not_supported";
  }
  return "?";
}

Client::Client(Transport& transport, const Config& cfg, NonceSource cnonce)
    : transport_(transport), cfg_(cfg), cnonce_(cnonce ? cnonce : NonceSource(defaultCnonce)) {}

void Client::reset() {
  desc_ = DeviceDescription();
  discovered_ = false;
  challenge_ = DigestChallenge();
  nc_ = 0;
}

NetResult Client::send(const HttpRequest& req, HttpResponse& resp, Status& failStatus) {
  std::string raw;
  NetResult r = transport_.exchange(cfg_.host, cfg_.port, buildHttpRequest(req, cfg_.host, cfg_.port),
                                    raw, cfg_.timeoutMs);
  if (r != NetResult::Ok) {
    failStatus = fromNet(r);
    return r;
  }
  if (!parseHttpResponse(raw, resp)) {
    failStatus = raw.empty() ? Status::NetError : Status::BadResponse;
    return NetResult::IoError;
  }
  failStatus = Status::Ok;
  return NetResult::Ok;
}

Status Client::discover() {
  HttpRequest req;
  req.method = "GET";
  req.path = cfg_.descPath;
  HttpResponse resp;
  Status st;
  if (send(req, resp, st) != NetResult::Ok) return st;
  if (resp.status != 200) return Status::HttpError;
  DeviceDescription d;
  if (!parseDeviceDescription(resp.body, d)) return Status::BadResponse;
  desc_ = d;
  discovered_ = true;
  return Status::Ok;
}

CallResult Client::call(const std::string& serviceType, const std::string& action, const Args& args) {
  CallResult res;
  if (!discovered_) {
    Status st = discover();
    if (st != Status::Ok) {
      res.status = st;
      return res;
    }
  }
  const ServiceEntry* svc = desc_.find(serviceType);
  if (!svc) {
    res.status = Status::NotSupported;
    return res;
  }
  return callAt(svc->controlURL, serviceType, action, args);
}

CallResult Client::callAt(const std::string& controlURL, const std::string& serviceType,
                          const std::string& action, const Args& args) {
  CallResult res;
  HttpRequest req;
  req.method = "POST";
  req.path = controlURL;
  req.body = buildSoapEnvelope(serviceType, action, args);
  const auto baseHeaders = std::vector<std::pair<std::string, std::string>>{
      {"Content-Type", "text/xml; charset=\"utf-8\""},
      {"SOAPACTION", soapActionHeader(serviceType, action)},
      {"User-Agent", "router_screen TR-064 client"}};

  HttpResponse resp;
  // Attempt 0 uses the cached challenge if we have one (or no auth at all).
  // On 401 we take the new challenge and try once more.
  for (int attempt = 0; attempt < 2; ++attempt) {
    req.headers = baseHeaders;
    if (challenge_.valid && !cfg_.user.empty()) {
      ++nc_;
      req.headers.push_back({"Authorization",
                             buildDigestAuthorization(challenge_, cfg_.user, cfg_.password, "POST",
                                                      controlURL, nc_, cnonce_())});
    }
    Status st;
    if (send(req, resp, st) != NetResult::Ok) {
      res.status = st;
      return res;
    }
    res.httpStatus = resp.status;
    if (resp.status != 401) break;

    DigestChallenge c = parseDigestChallenge(resp.header("www-authenticate"));
    bool hadChallenge = challenge_.valid;
    if (!digestSupported(c) || cfg_.user.empty()) {
      res.status = Status::AuthFailed;
      return res;
    }
    // A second 401 for a fresh (non-stale) nonce means the credentials are wrong.
    if (attempt == 1 || (hadChallenge && !c.stale && c.nonce == challenge_.nonce)) {
      challenge_ = DigestChallenge();
      res.status = Status::AuthFailed;
      return res;
    }
    challenge_ = c;
    nc_ = 0;
  }
  if (resp.status == 401) {
    res.status = Status::AuthFailed;
    return res;
  }

  if (resp.status == 200) {
    if (!parseSoapResponse(resp.body, action, res.values)) {
      res.status = Status::BadResponse;
      return res;
    }
    res.status = Status::Ok;
    return res;
  }
  if (parseSoapFault(resp.body, res.faultCode, res.faultText)) {
    // UPnP 606 "Action not authorized" is a login/rights problem, not a protocol one.
    res.status = res.faultCode == 606 ? Status::AuthFailed : Status::SoapFault;
    return res;
  }
  res.status = Status::HttpError;
  return res;
}

}  // namespace tr064
