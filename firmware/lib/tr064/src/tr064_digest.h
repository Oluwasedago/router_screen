// HTTP digest authentication (RFC 2617, MD5, qop=auth or none).
#pragma once
#include <cstdint>
#include <string>

namespace tr064 {

struct DigestChallenge {
  std::string realm;
  std::string nonce;
  std::string opaque;
  std::string algorithm;  // empty or "MD5"; anything else is unsupported
  bool qopAuth = false;   // server offered qop="auth"
  bool stale = false;
  bool valid = false;
};

// Parses a WWW-Authenticate header value such as
//   Digest realm="x", nonce="y", algorithm=MD5, qop="auth"
// Returns false if it is not a usable MD5 digest challenge.
bool parseDigestChallenge(const std::string& header, DigestChallenge& out);

// Builds the Authorization header value for one request.
// nc is the nonce count (1 for the first use of a nonce).
std::string digestAuthorization(const DigestChallenge& ch, const std::string& user,
                                const std::string& password, const std::string& method,
                                const std::string& uri, uint32_t nc, const std::string& cnonce);

}  // namespace tr064
