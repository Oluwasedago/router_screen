// Just enough XML for TR-064: find elements by local name, read text,
// build SOAP envelopes. Not a general XML parser (no attributes, no CDATA).
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace tr064 {

using Args = std::vector<std::pair<std::string, std::string>>;

std::string xmlEscape(const std::string& s);
std::string xmlUnescape(const std::string& s);

// Finds the first element at or after `from` whose local name (namespace
// prefix ignored) equals `localName`. On success, `inner` gets the raw
// content between the tags and `*end` (if given) the position after the
// closing tag. Self-closing elements give an empty `inner`.
bool xmlFindElement(const std::string& xml, const std::string& localName, std::string& inner,
                    size_t from = 0, size_t* end = nullptr);

// Same, but returns the unescaped text content.
bool xmlFindText(const std::string& xml, const std::string& localName, std::string& text,
                 size_t from = 0);

// Direct child elements of `inner` as (local name, unescaped text) pairs.
Args xmlChildren(const std::string& inner);

std::string soapEnvelope(const std::string& serviceType, const std::string& action,
                         const Args& args);

}  // namespace tr064
