#include "socket_transport.h"

#include <cstring>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
static const sock_t kBad = INVALID_SOCKET;
static void closeSock(sock_t s) { closesocket(s); }
static bool wasTimeout() { return WSAGetLastError() == WSAETIMEDOUT; }
static void netInit() {
  static bool done = false;
  if (!done) {
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    done = true;
  }
}
static void setTimeouts(sock_t s, int ms) {
  DWORD t = static_cast<DWORD>(ms);
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&t), sizeof t);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&t), sizeof t);
}
#else
#include <cerrno>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using sock_t = int;
static const sock_t kBad = -1;
static void closeSock(sock_t s) { close(s); }
static bool wasTimeout() { return errno == EAGAIN || errno == EWOULDBLOCK; }
static void netInit() {}
static void setTimeouts(sock_t s, int ms) {
  timeval t;
  t.tv_sec = ms / 1000;
  t.tv_usec = (ms % 1000) * 1000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
}
#endif

using tr064::TransportError;

SocketTransport::SocketTransport(std::string host, int port, int timeoutMs)
    : host_(std::move(host)), port_(port), timeoutMs_(timeoutMs) {
  netInit();
}

TransportError SocketTransport::send(const tr064::HttpRequest& req, tr064::HttpResponse& resp) {
  addrinfo hints;
  std::memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  const std::string port = std::to_string(port_);
  if (getaddrinfo(host_.c_str(), port.c_str(), &hints, &res) != 0 || !res) return TransportError::Connect;

  sock_t s = kBad;
  for (addrinfo* a = res; a; a = a->ai_next) {
    s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (s == kBad) continue;
    setTimeouts(s, timeoutMs_);
    if (connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) break;
    closeSock(s);
    s = kBad;
  }
  freeaddrinfo(res);
  if (s == kBad) return TransportError::Connect;

  const std::string out = tr064::httpSerialize(req, host_ + ":" + port);
  size_t sent = 0;
  while (sent < out.size()) {
    const int n = ::send(s, out.data() + sent, static_cast<int>(out.size() - sent), 0);
    if (n <= 0) {
      closeSock(s);
      return wasTimeout() ? TransportError::Timeout : TransportError::Protocol;
    }
    sent += static_cast<size_t>(n);
  }

  std::string raw;
  char buf[2048];
  for (;;) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n > 0) {
      raw.append(buf, static_cast<size_t>(n));
      continue;
    }
    if (n < 0 && wasTimeout()) {
      closeSock(s);
      return TransportError::Timeout;
    }
    break;  // closed by the server (n == 0) or reset
  }
  closeSock(s);
  if (raw.empty()) return TransportError::Protocol;  // dropped without a reply
  return tr064::httpParseResponse(raw, resp) ? TransportError::None : TransportError::Protocol;
}
