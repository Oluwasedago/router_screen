// TR-064 client: reads the router's description, then makes SOAP calls with
// HTTP digest login. Network I/O goes through a Transport so the same code runs
// on the ESP32 (WiFiClient) and on a PC (POSIX sockets, for tests and the probe tool).
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include "tr064_digest.h"
#include "tr064_http.h"
#include "tr064_soap.h"

namespace tr064 {

struct Config {
  std::string host;         // router address on the LAN
  uint16_t port = 49000;    // TR-064 HTTP port (AVM docs: 49000; HTTPS 49443, not supported here)
  std::string user;
  std::string password;
  uint32_t timeoutMs = 4000;
  std::string descPath = "/tr64desc.xml";
};

// One outcome per call. The UI's diagnose chain maps these to "router" vs "line" faults.
enum class Status {
  Ok,
  Unreachable,   // TCP connect failed: router off, rebooting, wrong address
  Timeout,       // connected (or trying) but no answer in time: router silent or overloaded
  NetError,      // connection broke mid-way
  BadResponse,   // not HTTP, or not the SOAP we expected
  HttpError,     // HTTP status other than 200/401/500-with-fault (e.g. 503 while booting)
  AuthFailed,    // still 401 after answering the digest challenge: wrong user/password/rights
  SoapFault,     // router said no (unknown action, no permission, bad argument)
  NotSupported,  // service not in the router's description
};

const char* statusName(Status s);

struct CallResult {
  Status status = Status::BadResponse;
  int httpStatus = 0;
  int faultCode = 0;       // UPnP error code from a SOAP fault
  std::string faultText;
  Values values;           // out-arguments, e.g. values["NewModelName"]
  bool ok() const { return status == Status::Ok; }
  std::string get(const std::string& k) const {
    auto it = values.find(k);
    return it == values.end() ? std::string() : it->second;
  }
};

class Client {
 public:
  using NonceSource = std::function<std::string()>;

  Client(Transport& transport, const Config& cfg, NonceSource cnonce = nullptr);

  // Fetches and parses the description. Called automatically by call() when needed.
  Status discover();
  bool discovered() const { return discovered_; }
  const DeviceDescription& description() const { return desc_; }
  bool hasService(const std::string& serviceType) const { return desc_.find(serviceType) != nullptr; }

  // Calls an action on a service listed in the description.
  CallResult call(const std::string& serviceType, const std::string& action, const Args& args = {});

  // Calls an action at a known control URL (no discovery).
  CallResult callAt(const std::string& controlURL, const std::string& serviceType,
                    const std::string& action, const Args& args = {});

  // Forget the cached description and digest nonce (e.g. after the router rebooted).
  void reset();

  const Config& config() const { return cfg_; }

 private:
  NetResult send(const HttpRequest& req, HttpResponse& resp, Status& failStatus);

  Transport& transport_;
  Config cfg_;
  NonceSource cnonce_;
  DeviceDescription desc_;
  bool discovered_ = false;
  DigestChallenge challenge_;
  uint32_t nc_ = 0;
};

}  // namespace tr064
