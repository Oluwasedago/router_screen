// tr064probe: run the firmware's TR-064 client from a PC.
//
// Use it against the mock router (tests) or against your real router to check which
// services, actions and fields it really offers, before the board arrives.
//
//   TR064_PASSWORD=... ./tr064probe --host 192.168.178.1 --user screen-user
//   ./tr064probe --host 127.0.0.1 --port 49000 --user demo     (mock; password from env)
//
// The password is read from the TR064_PASSWORD environment variable only, so it does
// not end up in shell history or process lists.
//
// Output is one "key=value" per line, stable for scripts and tests.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "posix_transport.h"
#include "tr064.h"

using namespace tr064;

namespace {

void usage() {
  fprintf(stderr,
          "usage: tr064probe --host H [--port P] [--user U] [--timeout MS] [--wlan N]\n"
          "                  [--rates SECONDS] [--hosts] [--passphrase]\n"
          "                  [--reboot --yes] [--reconnect --yes]\n"
          "password: environment variable TR064_PASSWORD\n");
}

void line(const char* k, const std::string& v) { printf("%s=%s\n", k, v.c_str()); }
void line(const char* k, unsigned long v) { printf("%s=%lu\n", k, v); }

void result(const char* what, const CallResult& r) {
  printf("%s.status=%s\n", what, statusName(r.status));
  if (r.status == Status::SoapFault || (r.status == Status::AuthFailed && r.faultCode))
    printf("%s.fault=%d %s\n", what, r.faultCode, r.faultText.c_str());
  if (r.status == Status::HttpError) printf("%s.http=%d\n", what, r.httpStatus);
}

uint32_t nowMs() {
  using namespace std::chrono;
  return uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

}  // namespace

int main(int argc, char** argv) {
  Config cfg;
  int wlanIndex = 3;
  int ratesS = 0;
  bool hosts = false, passphrase = false, doReboot = false, doReconnect = false, yes = false;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        usage();
        exit(2);
      }
      return argv[++i];
    };
    if (a == "--host") cfg.host = next();
    else if (a == "--port") cfg.port = uint16_t(atoi(next().c_str()));
    else if (a == "--user") cfg.user = next();
    else if (a == "--timeout") cfg.timeoutMs = uint32_t(atoi(next().c_str()));
    else if (a == "--wlan") wlanIndex = atoi(next().c_str());
    else if (a == "--rates") ratesS = atoi(next().c_str());
    else if (a == "--hosts") hosts = true;
    else if (a == "--passphrase") passphrase = true;
    else if (a == "--reboot") doReboot = true;
    else if (a == "--reconnect") doReconnect = true;
    else if (a == "--yes") yes = true;
    else {
      usage();
      return 2;
    }
  }
  if (cfg.host.empty()) {
    usage();
    return 2;
  }
  if (const char* pw = getenv("TR064_PASSWORD")) cfg.password = pw;

  PosixTransport transport;
  Client client(transport, cfg);

  Status d = client.discover();
  line("discover", statusName(d));
  if (d != Status::Ok) return 1;
  line("model", client.description().modelName);
  line("services", client.description().services.size());

  if ((doReboot || doReconnect) && !yes) {
    fprintf(stderr, "refusing a write action without --yes\n");
    return 2;
  }
  if (doReboot) {
    result("reboot", reboot(client));
    return 0;
  }

  DeviceInfo info;
  CallResult r = getDeviceInfo(client, info);
  result("deviceinfo", r);
  if (r.ok()) {
    line("deviceinfo.model", info.model);
    line("deviceinfo.software", info.softwareVersion);
    line("deviceinfo.uptime_s", info.uptimeS);
  }

  WanStatus wan;
  r = getWanStatus(client, wan);
  result("wan", r);
  if (r.ok()) {
    line("wan.service", wan.service);
    line("wan.connection", wan.connection);
    line("wan.last_error", wan.lastError);
    line("wan.uptime_s", wan.uptimeS);
    line("wan.external_ip", wan.externalIp);
  }
  if (doReconnect) {
    result("reconnect", reconnect(client, wan.service.empty() ? svc::WANPPPConn : wan.service));
    return 0;
  }

  LinkProperties link;
  r = getLinkProperties(client, link);
  result("link", r);
  if (r.ok()) {
    line("link.access_type", link.accessType);
    line("link.physical", link.physicalStatus);
    line("link.down_max_bps", link.downMaxBps);
    line("link.up_max_bps", link.upMaxBps);
  }

  ByteCounters bytes;
  r = getByteCounters(client, bytes);
  result("bytes", r);
  if (r.ok()) {
    line("bytes.received", bytes.received);
    line("bytes.sent", bytes.sent);
  }

  OnlineMonitor mon;
  r = getOnlineMonitor(client, mon);
  result("monitor", r);
  if (r.ok()) {
    line("monitor.samples", mon.downBytesPerS.size());
    if (!mon.downBytesPerS.empty()) line("monitor.ds_first_Bps", mon.downBytesPerS.front());
    if (!mon.upBytesPerS.empty()) line("monitor.us_first_Bps", mon.upBytesPerS.front());
  }

  WlanInfo wl;
  r = getWlanInfo(client, wlanIndex, wl);
  result("wlan", r);
  if (r.ok()) {
    line("wlan.ssid", wl.ssid);
    line("wlan.enabled", wl.enabled ? "1" : "0");
  }
  if (passphrase) {
    std::string key;
    r = getWlanPassphrase(client, wlanIndex, key);
    result("wlan.passphrase", r);
    // Never print the key itself: only whether it could be read.
    if (r.ok()) line("wlan.passphrase.length", key.size());
  }

  if (hosts) {
    uint32_t n = 0;
    r = getHostCount(client, n);
    result("hosts", r);
    if (r.ok()) {
      line("hosts.count", n);
      for (uint32_t i = 0; i < n && i < 64; ++i) {
        HostEntry h;
        if (!getHost(client, i, h).ok()) break;
        printf("host.%u=%s %s %s %s\n", i, h.active ? "active" : "idle", h.ip.c_str(),
               h.interfaceType.c_str(), h.name.c_str());
      }
    }
  }

  if (ratesS > 0) {
    RateMeter down, up;
    double bps = 0;
    for (int s = 0; s <= ratesS; ++s) {
      ByteCounters b;
      CallResult rr = getByteCounters(client, b);
      uint32_t t = nowMs();
      if (!rr.ok()) {
        result("rate", rr);
      } else {
        if (down.sample(b.received, t, bps)) printf("rate.down_mbps=%.2f\n", bps / 1e6);
        if (up.sample(b.sent, t, bps)) printf("rate.up_mbps=%.2f\n", bps / 1e6);
      }
      if (s < ratesS) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
  }
  return 0;
}
