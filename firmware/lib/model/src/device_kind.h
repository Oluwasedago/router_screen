// Guess what a device is from the name the router knows it by, for its icon.
// The router gives no device type, only a host name ("Galaxy-S23",
// "LGwebOSTV", "PC-66-61-..."), so this is a best guess and falls back to
// phone (Wi-Fi) or computer (cable).
#pragma once

#include <string>

namespace model {

enum class DeviceKind : unsigned char {
  Phone, Tablet, Laptop, Computer, Tv, Console, Printer, Speaker, Camera, Light, Plug, Network, Server, Bell,
};

DeviceKind guessKind(const std::string& name, bool wifi);

}  // namespace model
