#include "tr064_digest.h"

#include <cctype>
#include <cstdio>

#include "tr064_md5.h"

namespace tr064 {
namespace {

std::string lower(std::string s) {
  for (auto& ch : s) ch = char(tolower((unsigned char)ch));
  return s;
}

bool hasToken(const std::string& list, const std::string& token) {
  size_t i = 0;
  while (i <= list.size()) {
    size_t j = list.find(',', i);
    if (j == std::string::npos) j = list.size();
    std::string t = list.substr(i, j - i);
    size_t a = t.find_first_not_of(" \t");
    size_t b = t.find_last_not_of(" \t");
    if (a != std::string::npos && lower(t.substr(a, b - a + 1)) == token) return true;
    i = j + 1;
  }
  return false;
}

}  // namespace

DigestChallenge parseDigestChallenge(const std::string& v) {
  DigestChallenge c;
  size_t i = v.find_first_not_of(" \t");
  if (i == std::string::npos || lower(v.substr(i, 6)) != "digest") return c;
  i += 6;
  while (i < v.size()) {
    while (i < v.size() && (v[i] == ' ' || v[i] == '\t' || v[i] == ',')) ++i;
    size_t eq = v.find('=', i);
    if (eq == std::string::npos) break;
    std::string key = lower(v.substr(i, eq - i));
    while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
    i = eq + 1;
    while (i < v.size() && (v[i] == ' ' || v[i] == '\t')) ++i;
    std::string val;
    if (i < v.size() && v[i] == '"') {
      ++i;
      while (i < v.size() && v[i] != '"') {
        if (v[i] == '\\' && i + 1 < v.size()) ++i;
        val += v[i++];
      }
      ++i;  // closing quote
    } else {
      size_t end = v.find(',', i);
      if (end == std::string::npos) end = v.size();
      val = v.substr(i, end - i);
      while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) val.pop_back();
      i = end;
    }
    if (key == "realm") c.realm = val;
    else if (key == "nonce") c.nonce = val;
    else if (key == "opaque") c.opaque = val;
    else if (key == "qop") c.qop = val;
    else if (key == "algorithm") c.algorithm = val;
    else if (key == "stale") c.stale = lower(val) == "true";
  }
  c.valid = !c.nonce.empty();
  return c;
}

bool digestSupported(const DigestChallenge& c) {
  if (!c.valid) return false;
  if (!c.algorithm.empty() && lower(c.algorithm) != "md5") return false;
  if (!c.qop.empty() && !hasToken(c.qop, "auth")) return false;
  return true;
}

std::string digestResponse(const DigestChallenge& c, const std::string& user,
                           const std::string& password, const std::string& method,
                           const std::string& uri, const std::string& ncHex,
                           const std::string& cnonce, bool useQop) {
  std::string ha1 = md5Hex(user + ":" + c.realm + ":" + password);
  std::string ha2 = md5Hex(method + ":" + uri);
  if (useQop) return md5Hex(ha1 + ":" + c.nonce + ":" + ncHex + ":" + cnonce + ":auth:" + ha2);
  return md5Hex(ha1 + ":" + c.nonce + ":" + ha2);
}

std::string buildDigestAuthorization(const DigestChallenge& c, const std::string& user,
                                     const std::string& password, const std::string& method,
                                     const std::string& uri, uint32_t nc,
                                     const std::string& cnonce) {
  bool useQop = !c.qop.empty();
  char ncHex[9];
  snprintf(ncHex, sizeof ncHex, "%08x", (unsigned)nc);
  std::string resp = digestResponse(c, user, password, method, uri, ncHex, cnonce, useQop);
  std::string h = "Digest username=\"" + user + "\", realm=\"" + c.realm + "\", nonce=\"" +
                  c.nonce + "\", uri=\"" + uri + "\", response=\"" + resp + "\"";
  if (!c.algorithm.empty()) h += ", algorithm=" + c.algorithm;
  if (!c.opaque.empty()) h += ", opaque=\"" + c.opaque + "\"";
  if (useQop) h += ", qop=auth, nc=" + std::string(ncHex) + ", cnonce=\"" + cnonce + "\"";
  return h;
}

}  // namespace tr064
