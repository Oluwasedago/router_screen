// Minimal HTTP/1.1 request building and response parsing, plus the transport
// interface. The transport only moves bytes over TCP; everything else is here so
// it can be tested on a PC.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace tr064 {

struct HttpRequest {
  std::string method = "POST";
  std::string path = "/";
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

struct HttpResponse {
  int status = 0;
  std::map<std::string, std::string> headers;  // keys in lower case
  std::string body;
  std::string header(const std::string& lowerName) const {
    auto it = headers.find(lowerName);
    return it == headers.end() ? std::string() : it->second;
  }
};

// What happened at the network level.
enum class NetResult {
  Ok,             // got bytes and the connection closed (or the body completed)
  ConnectFailed,  // refused, no route, DNS failure
  Timeout,        // connected but no complete answer in time
  IoError,        // reset or broken pipe mid-way
};

// Sends one request on a fresh connection ("Connection: close") and returns the raw reply.
class Transport {
 public:
  virtual ~Transport() = default;
  virtual NetResult exchange(const std::string& host, uint16_t port, const std::string& request,
                             std::string& rawResponse, uint32_t timeoutMs) = 0;
};

// Serialises a request. Adds Host, Content-Length and Connection: close.
std::string buildHttpRequest(const HttpRequest& req, const std::string& host, uint16_t port);

// Parses a complete raw response. Handles Content-Length, chunked and read-to-close bodies.
bool parseHttpResponse(const std::string& raw, HttpResponse& out);

// True once raw holds a whole response (used by transports to stop reading early).
bool httpResponseComplete(const std::string& raw);

}  // namespace tr064
