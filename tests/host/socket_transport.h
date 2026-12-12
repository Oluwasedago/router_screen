// PC transport for the TR-064 client (Windows Winsock or POSIX sockets).
// Plain HTTP only; one connection per request, like the firmware will do.
#pragma once
#include <string>

#include "tr064_http.h"

class SocketTransport : public tr064::Transport {
 public:
  SocketTransport(std::string host, int port, int timeoutMs = 3000);
  tr064::TransportError send(const tr064::HttpRequest& req, tr064::HttpResponse& resp) override;
  void setTimeoutMs(int ms) { timeoutMs_ = ms; }

 private:
  std::string host_;
  int port_;
  int timeoutMs_;
};
