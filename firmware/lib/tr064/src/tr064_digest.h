// HTTP digest authentication (RFC 2617 / RFC 7616, MD5 and qop=auth only).
// This is what the router asks for on TR-064 calls that need a login.
#pragma once
#include <cstdint>
#include <map>
#include <string>

namespace tr064 {

struct DigestChallenge {
  std::string realm;
  std::string nonce;
  std::string opaque;
  std::string qop;        // as offered, e.g. "auth" or "auth,auth-int"
  std::string algorithm;  // empty means MD5
  bool stale = false;
  bool valid = false;
};

// Parses the value of a WWW-Authenticate header ("Digest realm=..., nonce=...").
DigestChallenge parseDigestChallenge(const std::string& headerValue);

// True if the challenge can be answered by this client (MD5, qop auth or none).
bool digestSupported(const DigestChallenge& c);

// Builds the Authorization header value for one request.
// nc is the nonce count for this nonce (1, 2, 3, ...). cnonce is a fresh random string.
std::string buildDigestAuthorization(const DigestChallenge& c, const std::string& user,
                                     const std::string& password, const std::string& method,
                                     const std::string& uri, uint32_t nc,
                                     const std::string& cnonce);

// The bare "response=" value, exposed for tests against RFC examples.
std::string digestResponse(const DigestChallenge& c, const std::string& user,
                           const std::string& password, const std::string& method,
                           const std::string& uri, const std::string& ncHex,
                           const std::string& cnonce, bool useQop);

}  // namespace tr064
