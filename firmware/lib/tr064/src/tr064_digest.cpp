#include "tr064_digest.h"

#include <cctype>
#include <cstdio>

#include "tr064_md5.h"

namespace tr064 {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// True if the comma-separated token list contains `token` (case-insensitive).
bool listHas(const std::string& list, const std::string& token) {
  size_t start = 0;
  while (start <= list.size()) {
    size_t comma = list.find(',', start);
    if (comma == std::string::npos) comma = list.size();
    if (lower(trim(list.substr(start, comma - start))) == token) return true;
    start = comma + 1;
  }
  return false;
}

}  // namespace

bool parseDigestChallenge(const std::string& header, DigestChallenge& out) {
  out = DigestChallenge();
  const std::string h = trim(header);
  if (h.size() < 7 || lower(h.substr(0, 7)) != "digest ") return false;

  std::string qop;
  size_t i = 7;
  while (i < h.size()) {
    while (i < h.size() && (h[i] == ' ' || h[i] == ',' || h[i] == '\t')) ++i;
    const size_t eq = h.find('=', i);
    if (eq == std::string::npos) break;
    const std::string key = lower(trim(h.substr(i, eq - i)));
    i = eq + 1;
    std::string value;
    if (i < h.size() && h[i] == '"') {
      ++i;
      while (i < h.size() && h[i] != '"') {
        if (h[i] == '\\' && i + 1 < h.size()) ++i;
        value.push_back(h[i++]);
      }
      ++i;  // closing quote
    } else {
      size_t comma = h.find(',', i);
      if (comma == std::string::npos) comma = h.size();
      value = trim(h.substr(i, comma - i));
      i = comma;
    }
    if (key == "realm") out.realm = value;
    else if (key == "nonce") out.nonce = value;
    else if (key == "opaque") out.opaque = value;
    else if (key == "algorithm") out.algorithm = value;
    else if (key == "qop") qop = value;
    else if (key == "stale") out.stale = lower(value) == "true";
  }

  if (!out.algorithm.empty() && lower(out.algorithm) != "md5") return false;
  if (!qop.empty() && !listHas(qop, "auth")) return false;  // only auth-int offered
  out.qopAuth = !qop.empty();
  out.valid = !out.nonce.empty();
  return out.valid;
}

std::string digestAuthorization(const DigestChallenge& ch, const std::string& user,
                                const std::string& password, const std::string& method,
                                const std::string& uri, uint32_t nc, const std::string& cnonce) {
  const std::string ha1 = md5Hex(user + ":" + ch.realm + ":" + password);
  const std::string ha2 = md5Hex(method + ":" + uri);
  char ncBuf[9];
  std::snprintf(ncBuf, sizeof ncBuf, "%08x", static_cast<unsigned>(nc));

  std::string response;
  if (ch.qopAuth)
    response = md5Hex(ha1 + ":" + ch.nonce + ":" + ncBuf + ":" + cnonce + ":auth:" + ha2);
  else
    response = md5Hex(ha1 + ":" + ch.nonce + ":" + ha2);

  std::string out = "Digest username=\"" + user + "\", realm=\"" + ch.realm + "\", nonce=\"" +
                    ch.nonce + "\", uri=\"" + uri + "\", algorithm=MD5, response=\"" + response + "\"";
  if (ch.qopAuth) out += std::string(", qop=auth, nc=") + ncBuf + ", cnonce=\"" + cnonce + "\"";
  if (!ch.opaque.empty()) out += ", opaque=\"" + ch.opaque + "\"";
  return out;
}

}  // namespace tr064
