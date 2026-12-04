#include "tr064_http.h"

#include <cctype>
#include <cstdlib>

namespace tr064 {
namespace {

std::string lower(std::string s) {
  for (auto& ch : s) ch = char(tolower((unsigned char)ch));
  return s;
}

std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

// Decodes a chunked body. Returns false if it is incomplete or malformed.
bool dechunk(const std::string& in, std::string& out) {
  out.clear();
  size_t i = 0;
  while (true) {
    size_t eol = in.find("\r\n", i);
    if (eol == std::string::npos) return false;
    std::string sizeLine = in.substr(i, eol - i);
    size_t semi = sizeLine.find(';');
    if (semi != std::string::npos) sizeLine = sizeLine.substr(0, semi);
    sizeLine = trim(sizeLine);
    if (sizeLine.empty()) return false;
    char* end = nullptr;
    unsigned long n = strtoul(sizeLine.c_str(), &end, 16);
    if (end == sizeLine.c_str()) return false;
    i = eol + 2;
    if (n == 0) return true;  // trailers ignored
    if (i + n + 2 > in.size()) return false;
    out.append(in, i, n);
    i += n + 2;
  }
}

}  // namespace

std::string buildHttpRequest(const HttpRequest& req, const std::string& host, uint16_t port) {
  std::string s = req.method + " " + req.path + " HTTP/1.1\r\n";
  s += "Host: " + host + ":" + std::to_string(port) + "\r\n";
  for (const auto& h : req.headers) s += h.first + ": " + h.second + "\r\n";
  if (!req.body.empty() || req.method == "POST")
    s += "Content-Length: " + std::to_string(req.body.size()) + "\r\n";
  s += "Connection: close\r\n\r\n";
  s += req.body;
  return s;
}

bool parseHttpResponse(const std::string& raw, HttpResponse& out) {
  out = HttpResponse();
  size_t headEnd = raw.find("\r\n\r\n");
  if (headEnd == std::string::npos) return false;
  size_t lineEnd = raw.find("\r\n");
  std::string statusLine = raw.substr(0, lineEnd);
  if (statusLine.compare(0, 5, "HTTP/") != 0) return false;
  size_t sp = statusLine.find(' ');
  if (sp == std::string::npos) return false;
  out.status = atoi(statusLine.c_str() + sp + 1);
  if (out.status < 100 || out.status > 599) return false;

  size_t i = lineEnd + 2;
  while (i < headEnd) {
    size_t e = raw.find("\r\n", i);
    if (e == std::string::npos || e > headEnd) e = headEnd;
    std::string line = raw.substr(i, e - i);
    size_t colon = line.find(':');
    if (colon != std::string::npos) {
      std::string k = lower(trim(line.substr(0, colon)));
      std::string v = trim(line.substr(colon + 1));
      if (out.headers.count(k)) out.headers[k] += ", " + v;  // e.g. two WWW-Authenticate
      else out.headers[k] = v;
    }
    i = e + 2;
  }

  std::string body = raw.substr(headEnd + 4);
  if (lower(out.header("transfer-encoding")).find("chunked") != std::string::npos) {
    return dechunk(body, out.body);
  }
  std::string cl = out.header("content-length");
  if (!cl.empty()) {
    size_t n = strtoul(cl.c_str(), nullptr, 10);
    if (body.size() < n) return false;
    out.body = body.substr(0, n);
  } else {
    out.body = body;  // read until close
  }
  return true;
}

bool httpResponseComplete(const std::string& raw) {
  HttpResponse r;
  size_t headEnd = raw.find("\r\n\r\n");
  if (headEnd == std::string::npos) return false;
  // Without Content-Length or chunking the body ends only when the peer closes.
  std::string head = lower(raw.substr(0, headEnd));
  bool framed = head.find("content-length:") != std::string::npos ||
                head.find("transfer-encoding:") != std::string::npos;
  return framed && parseHttpResponse(raw, r);
}

}  // namespace tr064
