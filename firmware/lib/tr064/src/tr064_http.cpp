#include "tr064_http.h"

#include <cctype>
#include <cstdlib>

namespace tr064 {
namespace {

bool iequals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  return true;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

bool decodeChunked(const std::string& in, std::string& out) {
  out.clear();
  size_t pos = 0;
  for (;;) {
    const size_t lineEnd = in.find("\r\n", pos);
    if (lineEnd == std::string::npos) return false;
    // Size may be followed by ";extension".
    const unsigned long size = std::strtoul(in.substr(pos, lineEnd - pos).c_str(), nullptr, 16);
    pos = lineEnd + 2;
    if (size == 0) return true;  // trailers ignored
    if (pos + size > in.size()) return false;
    out.append(in, pos, size);
    pos += size + 2;  // skip CRLF after the chunk
  }
}

}  // namespace

std::string HttpResponse::header(const std::string& name) const {
  for (const auto& h : headers)
    if (iequals(h.first, name)) return h.second;
  return std::string();
}

std::string httpSerialize(const HttpRequest& req, const std::string& hostHeader) {
  std::string out = req.method + " " + req.path + " HTTP/1.1\r\nHost: " + hostHeader + "\r\n";
  for (const auto& h : req.headers) out += h.first + ": " + h.second + "\r\n";
  if (req.method != "GET" || !req.body.empty())
    out += "Content-Length: " + std::to_string(req.body.size()) + "\r\n";
  out += "Connection: close\r\n\r\n";
  out += req.body;
  return out;
}

bool httpParseResponse(const std::string& raw, HttpResponse& out) {
  out = HttpResponse();
  const size_t headEnd = raw.find("\r\n\r\n");
  if (headEnd == std::string::npos) return false;
  const size_t firstEnd = raw.find("\r\n");
  const std::string statusLine = raw.substr(0, firstEnd);
  if (statusLine.compare(0, 5, "HTTP/") != 0) return false;
  const size_t sp = statusLine.find(' ');
  if (sp == std::string::npos) return false;
  out.status = std::atoi(statusLine.c_str() + sp + 1);
  if (out.status < 100 || out.status > 599) return false;

  size_t pos = firstEnd + 2;
  while (pos < headEnd) {
    size_t lineEnd = raw.find("\r\n", pos);
    if (lineEnd == std::string::npos || lineEnd > headEnd) lineEnd = headEnd;
    const std::string line = raw.substr(pos, lineEnd - pos);
    const size_t colon = line.find(':');
    if (colon != std::string::npos) out.headers.emplace_back(trim(line.substr(0, colon)), trim(line.substr(colon + 1)));
    pos = lineEnd + 2;
  }

  const std::string rest = raw.substr(headEnd + 4);
  if (iequals(out.header("Transfer-Encoding"), "chunked")) return decodeChunked(rest, out.body);
  const std::string len = out.header("Content-Length");
  if (!len.empty()) {
    const unsigned long n = std::strtoul(len.c_str(), nullptr, 10);
    if (rest.size() < n) return false;  // connection dropped mid-body
    out.body = rest.substr(0, n);
  } else {
    out.body = rest;  // body ends when the connection closes
  }
  return true;
}

}  // namespace tr064
