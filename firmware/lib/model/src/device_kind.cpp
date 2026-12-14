#include "device_kind.h"

#include <cctype>

namespace model {
namespace {

using K = DeviceKind;

struct Rule {
  const char* word;  // lower case; matched anywhere in the name, or as a whole word if it starts with '='
  K kind;
};

// Pass 1: words that say what the thing is ("Carlos-laptop" is a laptop even
// though it contains "arlo"). First match wins, so the order matters.
constexpr Rule kTypeWords[] = {
    {"repeater", K::Network}, {"router", K::Network}, {"mesh", K::Network}, {"access-point", K::Network},
    {"ipad", K::Tablet}, {"tablet", K::Tablet}, {"galaxy-tab", K::Tablet}, {"galaxytab", K::Tablet},
    {"iphone", K::Phone}, {"phone", K::Phone}, {"handy", K::Phone}, {"watch", K::Phone},
    {"macbook", K::Laptop}, {"laptop", K::Laptop}, {"notebook", K::Laptop}, {"chromebook", K::Laptop},
    {"desktop", K::Computer}, {"workstation", K::Computer}, {"imac", K::Computer}, {"=pc", K::Computer},
    {"playstation", K::Console}, {"xbox", K::Console}, {"nintendo", K::Console}, {"console", K::Console},
    {"=ps4", K::Console}, {"=ps5", K::Console}, {"steamdeck", K::Console}, {"steam-deck", K::Console},
    {"printer", K::Printer}, {"drucker", K::Printer},
    {"soundbar", K::Speaker}, {"speaker", K::Speaker}, {"lautsprecher", K::Speaker},
    {"doorbell", K::Bell}, {"klingel", K::Bell},
    {"camera", K::Camera}, {"kamera", K::Camera}, {"webcam", K::Camera}, {"=cam", K::Camera},
    {"tv", K::Tv}, {"fernseher", K::Tv}, {"beamer", K::Tv}, {"projector", K::Tv},
    {"light", K::Light}, {"lamp", K::Light}, {"licht", K::Light}, {"bulb", K::Light},
    {"server", K::Server}, {"=nas", K::Server},
    {"plug", K::Plug}, {"steckdose", K::Plug}, {"washer", K::Plug}, {"dryer", K::Plug}, {"vacuum", K::Plug},
    {"thermostat", K::Plug}, {"fridge", K::Plug}, {"=oven", K::Plug}, {"waschmaschine", K::Plug},
    {"trockner", K::Plug},
};

// Pass 2: brands and models.
constexpr Rule kBrands[] = {
    {"fritz", K::Network}, {"tl-wa", K::Network}, {"esp32", K::Plug}, {"esp8266", K::Plug},
    {"kindle", K::Tablet}, {"fire-hd", K::Tablet},
    {"galaxy", K::Phone}, {"pixel", K::Phone}, {"android", K::Phone}, {"redmi", K::Phone}, {"xiaomi", K::Phone},
    {"oneplus", K::Phone}, {"huawei", K::Phone}, {"oppo", K::Phone}, {"motorola", K::Phone}, {"nokia", K::Phone},
    {"=sm", K::Phone},  // Samsung model names: SM-G991B
    {"webos", K::Tv}, {"bravia", K::Tv}, {"chromecast", K::Tv}, {"firestick", K::Tv}, {"fire-stick", K::Tv},
    {"roku", K::Tv}, {"appletv", K::Tv}, {"shield", K::Tv},
    {"epson", K::Printer}, {"brother", K::Printer}, {"canon", K::Printer}, {"=hp", K::Printer},
    {"officejet", K::Printer}, {"laserjet", K::Printer}, {"deskjet", K::Printer}, {"kyocera", K::Printer},
    {"sonos", K::Speaker}, {"echo", K::Speaker}, {"alexa", K::Speaker}, {"homepod", K::Speaker},
    {"google-home", K::Speaker}, {"googlehome", K::Speaker}, {"nest-mini", K::Speaker}, {"nest-audio", K::Speaker},
    {"bose", K::Speaker}, {"denon", K::Speaker}, {"yamaha", K::Speaker},
    {"=ring", K::Bell},
    {"reolink", K::Camera}, {"arlo", K::Camera}, {"tapo-c", K::Camera}, {"eufy", K::Camera}, {"=blink", K::Camera},
    {"=hue", K::Light}, {"wled", K::Light}, {"nanoleaf", K::Light}, {"tradfri", K::Light}, {"yeelight", K::Light},
    {"synology", K::Server}, {"diskstation", K::Server}, {"qnap", K::Server}, {"raspberry", K::Server},
    {"raspi", K::Server}, {"pihole", K::Server}, {"pi-hole", K::Server}, {"homeassistant", K::Server},
    {"home-assistant", K::Server}, {"unraid", K::Server},
    {"thinkpad", K::Laptop}, {"=xps", K::Laptop}, {"surface", K::Laptop}, {"zenbook", K::Laptop},
    {"vivobook", K::Laptop}, {"ideapad", K::Laptop}, {"latitude", K::Laptop}, {"elitebook", K::Laptop},
    {"probook", K::Laptop}, {"matebook", K::Laptop},
    {"mac-mini", K::Computer}, {"macmini", K::Computer},
    {"shelly", K::Plug}, {"tasmota", K::Plug}, {"tapo-p", K::Plug}, {"meross", K::Plug}, {"roborock", K::Plug},
    {"roomba", K::Plug}, {"=tado", K::Plug},
};

bool isWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }

// "=pc" matches "pc" in "PC-66-61" or "Jonas-PC", not in "Epcot"; digits
// after the word are allowed ("pc2", "nas01"), letters are not.
bool hasWord(const std::string& n, const char* w) {
  const std::string word(w);
  for (size_t at = n.find(word); at != std::string::npos; at = n.find(word, at + 1)) {
    const size_t end = at + word.size();
    const bool startOk = at == 0 || !isWordChar(n[at - 1]);
    const bool endOk = end == n.size() || !std::isalpha(static_cast<unsigned char>(n[end]));
    if (startOk && endOk) return true;
  }
  return false;
}

template <size_t N>
bool match(const std::string& n, const Rule (&rules)[N], K& out) {
  for (const auto& r : rules) {
    const bool hit = r.word[0] == '=' ? hasWord(n, r.word + 1) : n.find(r.word) != std::string::npos;
    if (hit) {
      out = r.kind;
      return true;
    }
  }
  return false;
}

}  // namespace

DeviceKind guessKind(const std::string& name, bool wifi) {
  std::string n;
  n.reserve(name.size());
  for (char c : name) n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  K k;
  if (match(n, kTypeWords, k) || match(n, kBrands, k)) return k;
  return wifi ? K::Phone : K::Computer;
}

}  // namespace model
