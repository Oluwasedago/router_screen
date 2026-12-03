// Minimal HTTP types and a transport interface, so the TR-064 client can run
// on the ESP32 (WiFiClient) and on a PC (sockets) with the same code.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace tr064 {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpRequest {
  std::string method;  // "GET" or "POST"
  std::string path;    // e.g. "/upnp/control/deviceinfo"
  Headers headers;
  std::string body;
};

struct HttpResponse {
  int status = 0;
  Headers headers;
  std::string body;
  // Case-insensitive header lookup; empty if missing.
  std::string header(const std::string& name) const;
};

enum class TransportError {
  None,
  Connect,   // could not connect (refused, no route, host down)
  Timeout,   // connected but no complete reply in time
  Protocol,  // connection dropped or the reply was not valid HTTP
};

class Transport {
 public:
  virtual ~Transport() = default;
  // Sends one request and fills `resp`. Implementations add Host,
  // Content-Length and Connection: close themselves.
  virtual TransportError send(const HttpRequest& req, HttpResponse& resp) = 0;
};

// Serialises a request (with Host, Content-Length and Connection: close).
std::string httpSerialize(const HttpRequest& req, const std::string& hostHeader);

// Parses a complete raw HTTP/1.x response (read until the server closed the
// connection). Handles Content-Length and chunked bodies.
bool httpParseResponse(const std::string& raw, HttpResponse& out);

}  // namespace tr064
