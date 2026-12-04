#include "tr064_soap.h"

#include <cstdlib>

namespace tr064 {

std::string xmlEscape(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&apos;"; break;
      default: o += c;
    }
  }
  return o;
}

std::string xmlUnescape(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      o += s[i];
      continue;
    }
    size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      o += s[i];
      continue;
    }
    std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") o += '&';
    else if (ent == "lt") o += '<';
    else if (ent == "gt") o += '>';
    else if (ent == "quot") o += '"';
    else if (ent == "apos") o += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      unsigned long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')
                             ? strtoul(ent.c_str() + 2, nullptr, 16)
                             : strtoul(ent.c_str() + 1, nullptr, 10);
      // UTF-8 encode
      if (cp < 0x80) o += char(cp);
      else if (cp < 0x800) {
        o += char(0xC0 | (cp >> 6));
        o += char(0x80 | (cp & 0x3F));
      } else if (cp < 0x10000) {
        o += char(0xE0 | (cp >> 12));
        o += char(0x80 | ((cp >> 6) & 0x3F));
        o += char(0x80 | (cp & 0x3F));
      } else {
        o += char(0xF0 | (cp >> 18));
        o += char(0x80 | ((cp >> 12) & 0x3F));
        o += char(0x80 | ((cp >> 6) & 0x3F));
        o += char(0x80 | (cp & 0x3F));
      }
    } else {
      o += s.substr(i, semi - i + 1);  // unknown entity, keep as is
    }
    i = semi;
  }
  return o;
}

bool xmlFindText(const std::string& xml, const std::string& name, std::string& out, size_t from,
                 size_t* endPos) {
  size_t i = from;
  while ((i = xml.find('<', i)) != std::string::npos) {
    size_t j = i + 1;
    if (j < xml.size() && (xml[j] == '/' || xml[j] == '?' || xml[j] == '!')) {
      i = j;
      continue;
    }
    size_t nameEnd = xml.find_first_of(" \t\r\n/>", j);
    if (nameEnd == std::string::npos) return false;
    std::string qname = xml.substr(j, nameEnd - j);
    size_t colon = qname.find(':');
    std::string local = colon == std::string::npos ? qname : qname.substr(colon + 1);
    size_t tagEnd = xml.find('>', nameEnd);
    if (tagEnd == std::string::npos) return false;
    if (local != name) {
      i = tagEnd;
      continue;
    }
    if (xml[tagEnd - 1] == '/') {  // <Name/>
      out.clear();
      if (endPos) *endPos = tagEnd + 1;
      return true;
    }
    std::string close = "</" + qname + ">";
    size_t c = xml.find(close, tagEnd + 1);
    if (c == std::string::npos) return false;
    out = xmlUnescape(xml.substr(tagEnd + 1, c - tagEnd - 1));
    if (endPos) *endPos = c + close.size();
    return true;
  }
  return false;
}

std::string soapActionHeader(const std::string& serviceType, const std::string& action) {
  return "\"" + serviceType + "#" + action + "\"";
}

std::string buildSoapEnvelope(const std::string& serviceType, const std::string& action,
                              const Args& args) {
  std::string s =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
      "<s:Body><u:" +
      action + " xmlns:u=\"" + xmlEscape(serviceType) + "\">";
  for (const auto& a : args) s += "<" + a.first + ">" + xmlEscape(a.second) + "</" + a.first + ">";
  s += "</u:" + action + "></s:Body></s:Envelope>";
  return s;
}

bool parseSoapResponse(const std::string& body, const std::string& action, Values& out) {
  out.clear();
  std::string inner;
  if (!xmlFindText(body, action + "Response", inner)) return false;
  // xmlFindText unescaped the whole inner block; re-read children from the raw text instead.
  size_t start = body.find(action + "Response");
  start = body.find('>', start);
  size_t i = start + 1;
  while (true) {
    size_t lt = body.find('<', i);
    if (lt == std::string::npos || body[lt + 1] == '/') break;  // closing tag of the response
    size_t nameEnd = body.find_first_of(" \t\r\n/>", lt + 1);
    if (nameEnd == std::string::npos) break;
    std::string qname = body.substr(lt + 1, nameEnd - lt - 1);
    size_t colon = qname.find(':');
    std::string local = colon == std::string::npos ? qname : qname.substr(colon + 1);
    std::string text;
    size_t end = 0;
    if (!xmlFindText(body, local, text, lt, &end)) break;
    out[local] = text;
    i = end;
  }
  return true;
}

bool parseSoapFault(const std::string& body, int& errorCode, std::string& description) {
  std::string tmp;
  if (!xmlFindText(body, "Fault", tmp)) return false;
  errorCode = 0;
  description.clear();
  std::string code;
  if (xmlFindText(body, "errorCode", code)) errorCode = atoi(code.c_str());
  if (!xmlFindText(body, "errorDescription", description)) xmlFindText(body, "faultstring", description);
  return true;
}

const ServiceEntry* DeviceDescription::find(const std::string& serviceType) const {
  for (const auto& s : services)
    if (s.serviceType == serviceType) return &s;
  return nullptr;
}

bool parseDeviceDescription(const std::string& xml, DeviceDescription& out) {
  out = DeviceDescription();
  xmlFindText(xml, "modelName", out.modelName);
  xmlFindText(xml, "friendlyName", out.friendlyName);
  size_t i = 0;
  std::string block;
  size_t end = 0;
  while (xmlFindText(xml, "service", block, i, &end)) {
    // block is unescaped; URLs and URNs do not contain entities in practice.
    ServiceEntry e;
    xmlFindText(block, "serviceType", e.serviceType);
    xmlFindText(block, "controlURL", e.controlURL);
    xmlFindText(block, "SCPDURL", e.scpdURL);
    if (!e.serviceType.empty() && !e.controlURL.empty()) out.services.push_back(e);
    i = end;
  }
  return !out.services.empty();
}

}  // namespace tr064
