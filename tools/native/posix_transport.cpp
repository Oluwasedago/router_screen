#include "posix_transport.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstring>

namespace tr064 {
namespace {

using Clock = std::chrono::steady_clock;

int msLeft(Clock::time_point deadline) {
  auto d = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
  return d > 0 ? int(d) : 0;
}

}  // namespace

NetResult PosixTransport::exchange(const std::string& host, uint16_t port, const std::string& request,
                                   std::string& rawResponse, uint32_t timeoutMs) {
  rawResponse.clear();
  auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res)
    return NetResult::ConnectFailed;

  int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (fd < 0) {
    freeaddrinfo(res);
    return NetResult::ConnectFailed;
  }
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  int rc = connect(fd, res->ai_addr, res->ai_addrlen);
  freeaddrinfo(res);
  if (rc != 0 && errno != EINPROGRESS) {
    close(fd);
    return NetResult::ConnectFailed;
  }
  if (rc != 0) {
    pollfd p{fd, POLLOUT, 0};
    int n = poll(&p, 1, msLeft(deadline));
    if (n == 0) {
      close(fd);
      return NetResult::Timeout;
    }
    int err = 0;
    socklen_t len = sizeof err;
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
    if (n < 0 || err != 0) {
      close(fd);
      return NetResult::ConnectFailed;
    }
  }

  size_t sent = 0;
  while (sent < request.size()) {
    pollfd p{fd, POLLOUT, 0};
    if (poll(&p, 1, msLeft(deadline)) <= 0) {
      close(fd);
      return NetResult::Timeout;
    }
    ssize_t n = send(fd, request.data() + sent, request.size() - sent, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
      close(fd);
      return NetResult::IoError;
    }
    sent += size_t(n);
  }

  char buf[2048];
  while (true) {
    int left = msLeft(deadline);
    if (left == 0) {
      close(fd);
      return NetResult::Timeout;
    }
    pollfd p{fd, POLLIN, 0};
    int n = poll(&p, 1, left);
    if (n == 0) continue;  // loop re-checks the deadline
    if (n < 0) {
      close(fd);
      return NetResult::IoError;
    }
    ssize_t r = recv(fd, buf, sizeof buf, 0);
    if (r < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
      close(fd);
      return rawResponse.empty() ? NetResult::IoError : NetResult::Ok;
    }
    if (r == 0) break;  // peer closed
    rawResponse.append(buf, size_t(r));
    if (httpResponseComplete(rawResponse)) break;
  }
  close(fd);
  return rawResponse.empty() ? NetResult::IoError : NetResult::Ok;
}

}  // namespace tr064
