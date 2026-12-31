// The screen's own web page (port 8032, open on the home network, no login):
// DSL drops from the router's log, the drops-by-hour chart and the screen's
// outage log, with CSV downloads to attach to a complaint to the provider.
// Owner request 2026-12-31. Outage times only: no device names, no addresses
// of other devices, no passwords.
#pragma once
#include <string>

namespace webpage {

std::string home();  // HTML

}  // namespace webpage
