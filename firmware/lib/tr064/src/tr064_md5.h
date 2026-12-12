// MD5 for HTTP digest auth. Portable, no platform crypto needed.
// MD5 is weak, but it is what TR-064 digest auth uses.
#pragma once
#include <string>

namespace tr064 {

// Lower-case hex MD5 of the input bytes.
std::string md5Hex(const std::string& data);

}  // namespace tr064
