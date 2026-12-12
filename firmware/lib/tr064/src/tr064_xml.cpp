#include "tr064_xml.h"

#include <cstdlib>

namespace tr064 {
namespace {

bool isNameEnd(char c) { return c == ' ' || c == '>' || c == '/' || c == '\t' || c == '\r' || c == '\n'; }

std::string localPart(const std::string& name) {
  const size_t colon = name.find(':');
  return colon == std::string::npos ? name : name.substr(colon + 1);
}

void appendUtf8(std::string& out, unsigned long cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x110000) {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

}  // namespace

std::string xmlEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default: out.push_back(c);
    }
  }
  return out;
}

std::string xmlUnescape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out.push_back(s[i]);
      continue;
    }
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      out.push_back('&');
      continue;
    }
    const std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") out.push_back('&');
    else if (ent == "lt") out.push_back('<');
    else if (ent == "gt") out.push_back('>');
    else if (ent == "quot") out.push_back('"');
    else if (ent == "apos") out.push_back('\'');
    else if (ent.size() > 1 && ent[0] == '#') {
      const bool hex = ent[1] == 'x' || ent[1] == 'X';
      appendUtf8(out, std::strtoul(ent.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
    } else {
      out.append(s, i, semi - i + 1);  // unknown entity: keep as is
    }
    i = semi;
  }
  return out;
}

bool xmlFindElement(const std::string& xml, const std::string& localName, std::string& inner,
                    size_t from, size_t* end) {
  size_t pos = from;
  while ((pos = xml.find('<', pos)) != std::string::npos) {
    const size_t nameStart = pos + 1;
    if (nameStart >= xml.size()) return false;
    const char first = xml[nameStart];
    if (first == '/' || first == '?' || first == '!') {
      ++pos;
      continue;
    }
    size_t nameEnd = nameStart;
    while (nameEnd < xml.size() && !isNameEnd(xml[nameEnd])) ++nameEnd;
    const std::string name = xml.substr(nameStart, nameEnd - nameStart);
    const size_t tagClose = xml.find('>', nameEnd);
    if (tagClose == std::string::npos) return false;
    if (localPart(name) != localName) {
      pos = tagClose;
      continue;
    }
    if (xml[tagClose - 1] == '/') {  // <name/>
      inner.clear();
      if (end) *end = tagClose + 1;
      return true;
    }
    // Find the matching close tag, counting nested elements of the same name.
    const std::string open = "<" + name, close = "</" + name + ">";
    int depth = 1;
    size_t scan = tagClose + 1;
    while (depth > 0) {
      const size_t nextClose = xml.find(close, scan);
      if (nextClose == std::string::npos) return false;
      size_t nextOpen = xml.find(open, scan);
      while (nextOpen != std::string::npos && nextOpen < nextClose &&
             !isNameEnd(xml[nextOpen + open.size()]))
        nextOpen = xml.find(open, nextOpen + 1);  // longer name with same prefix
      if (nextOpen != std::string::npos && nextOpen < nextClose) {
        const size_t gt = xml.find('>', nextOpen);
        if (gt != std::string::npos && xml[gt - 1] != '/') ++depth;
        scan = nextOpen + open.size();
      } else {
        --depth;
        if (depth == 0) {
          inner = xml.substr(tagClose + 1, nextClose - tagClose - 1);
          if (end) *end = nextClose + close.size();
          return true;
        }
        scan = nextClose + close.size();
      }
    }
  }
  return false;
}

bool xmlFindText(const std::string& xml, const std::string& localName, std::string& text,
                 size_t from) {
  std::string inner;
  if (!xmlFindElement(xml, localName, inner, from)) return false;
  text = xmlUnescape(inner);
  return true;
}

Args xmlChildren(const std::string& inner) {
  Args out;
  size_t pos = 0;
  while ((pos = inner.find('<', pos)) != std::string::npos) {
    const size_t nameStart = pos + 1;
    if (nameStart >= inner.size()) break;
    const char first = inner[nameStart];
    if (first == '/' || first == '?' || first == '!') {
      ++pos;
      continue;
    }
    size_t nameEnd = nameStart;
    while (nameEnd < inner.size() && !isNameEnd(inner[nameEnd])) ++nameEnd;
    const std::string local = localPart(inner.substr(nameStart, nameEnd - nameStart));
    std::string content;
    size_t after = 0;
    if (!xmlFindElement(inner, local, content, pos, &after)) break;
    out.emplace_back(local, xmlUnescape(content));
    pos = after;
  }
  return out;
}

std::string soapEnvelope(const std::string& serviceType, const std::string& action,
                         const Args& args) {
  std::string body;
  for (const auto& a : args) body += "<" + a.first + ">" + xmlEscape(a.second) + "</" + a.first + ">";
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
         "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
         "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
         "<u:" + action + " xmlns:u=\"" + serviceType + "\">" + body + "</u:" + action +
         "></s:Body></s:Envelope>";
}

}  // namespace tr064
