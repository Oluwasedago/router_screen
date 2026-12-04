// SOAP 1.1 envelopes for TR-064, a tiny XML reader for the flat replies the router
// sends, and the device description (tr64desc.xml) parser.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace tr064 {

using Args = std::vector<std::pair<std::string, std::string>>;
using Values = std::map<std::string, std::string>;

std::string xmlEscape(const std::string& s);
std::string xmlUnescape(const std::string& s);

// Text of the first element whose local name (prefix ignored) is `name`, unescaped.
// Returns false if absent. Nested markup inside the element is returned raw.
bool xmlFindText(const std::string& xml, const std::string& name, std::string& out,
                 size_t from = 0, size_t* endPos = nullptr);

// Builds the SOAP envelope for one action.
std::string buildSoapEnvelope(const std::string& serviceType, const std::string& action,
                              const Args& args);

// The SOAPACTION header value: "<serviceType>#<action>" in double quotes.
std::string soapActionHeader(const std::string& serviceType, const std::string& action);

// Reads the out-arguments of <u:ActionResponse>. Returns false if that element is missing.
bool parseSoapResponse(const std::string& body, const std::string& action, Values& out);

// Reads a SOAP fault. errorCode is the UPnP error code (e.g. 401, 402, 606, 714).
bool parseSoapFault(const std::string& body, int& errorCode, std::string& description);

struct ServiceEntry {
  std::string serviceType;  // e.g. urn:dslforum-org:service:DeviceInfo:1
  std::string controlURL;   // e.g. /upnp/control/deviceinfo
  std::string scpdURL;
};

struct DeviceDescription {
  std::string modelName;
  std::string friendlyName;
  std::vector<ServiceEntry> services;
  // Exact serviceType match. Returns nullptr if the router does not offer it.
  const ServiceEntry* find(const std::string& serviceType) const;
};

// Parses tr64desc.xml. Collects services from all nested devices.
bool parseDeviceDescription(const std::string& xml, DeviceDescription& out);

}  // namespace tr064
