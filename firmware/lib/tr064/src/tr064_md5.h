// Small portable MD5 (RFC 1321), used only for HTTP digest authentication.
// Kept self-contained so the same code runs on the ESP32 and on a PC for tests.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace tr064 {

class Md5 {
 public:
  Md5();
  void update(const void* data, size_t len);
  void update(const std::string& s) { update(s.data(), s.size()); }
  // Finishes the hash. Call once; the object is spent afterwards.
  void digest(uint8_t out[16]);
  std::string hexdigest();

 private:
  void block(const uint8_t* p);
  uint32_t a_, b_, c_, d_;
  uint64_t bytes_;
  uint8_t buf_[64];
  size_t used_;
};

// Lower-case hex MD5 of a string.
std::string md5Hex(const std::string& s);

}  // namespace tr064
