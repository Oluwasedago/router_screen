// Transport over POSIX sockets, for running the TR-064 client on a PC
// (unit/integration tests and the tr064probe tool). Plain HTTP only.
#pragma once
#include "tr064_http.h"

namespace tr064 {

class PosixTransport : public Transport {
 public:
  NetResult exchange(const std::string& host, uint16_t port, const std::string& request,
                     std::string& rawResponse, uint32_t timeoutMs) override;
};

}  // namespace tr064
