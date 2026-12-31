#include "net.h"
#include "dsllog.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <WiFiUdp.h>
#include <lwip/ip_addr.h>
#include <ping/ping_sock.h>
#include <time.h>

#include <algorithm>
#include <atomic>

#include "model.h"
#include "config.h"
#include "tr064_counting.h"
#include "tr064_transport_arduino.h"

namespace net {
namespace {

// Time zone: Germany (the FRITZ!Box setup is German). Assumption; change if needed.
constexpr const char* kTz = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr uint32_t kPollMs = 2000;
constexpr uint32_t kChecksEveryMs = 10000, kBlocksEveryMs = 120000;
constexpr uint32_t kUpdEveryMs = 6 * 3600000u, kUpdCheckEveryMs = 24 * 3600000u;
constexpr uint32_t kInfoEveryMs = 30000;  // GetInfo (with the router's event log)
constexpr uint32_t kLinkEveryMs = 30000, kHostsEveryMs = 30000, kWlanEveryMs = 15000, kGuestPwEveryMs = 60000;

struct Req {
  Action a;
  char arg[64];
};

SemaphoreHandle_t g_mu;
QueueHandle_t g_q;
Snapshot g_snap;  // guarded by g_mu

tr064::ArduinoTransport g_wire(ROUTER_HOST, 49000, 3000);
uint32_t msNow() { return millis(); }
// Every TR-064 request goes through this, so the router load is counted.
tr064::CountingTransport g_transport(g_wire, std::string(ROUTER_HOST) + ":49000", msNow);
tr064::Client* g_client = nullptr;

// Check traffic counters (checks task writes, UI reads). Echo payload is the
// ESP-IDF default (64 bytes) plus 28 bytes of IP and ICMP headers each way.
std::atomic<uint32_t> g_echoRouter{0}, g_echoRouterLost{0}, g_echoInet{0}, g_echoInetLost{0};
std::atomic<uint32_t> g_dnsQ{0}, g_dnsFail{0}, g_tcpProbes{0}, g_checkRounds{0};
const uint32_t g_startMs = millis();
model::RateMeter g_rxMeter, g_txMeter;
bool g_onlineRateOk = true;  // cleared if the router lacks X_AVM-DE_GetOnlineMonitor

template <typename F>
void edit(F f) {
  xSemaphoreTake(g_mu, portMAX_DELAY);
  f(g_snap);
  ++g_snap.version;
  xSemaphoreGive(g_mu);
}

void toast(const std::string& t) {
  edit([&](Snapshot& s) {
    s.toast = t;
    ++s.toastVersion;
  });
}

bool down(tr064::Result r) {
  return r == tr064::Result::Unreachable || r == tr064::Result::Timeout || r == tr064::Result::Busy;
}

// One slow or lost answer is not an outage (a weak screen link drops single
// requests). The router counts as silent after 3 failures in a row (~10 s).
constexpr int kDownAfter = 3;
int g_failsInRow = 0;
// A refused login is retried with growing pauses (4 s .. 60 s), not every 2 s:
// each try is a failed login in the router's event log, and FRITZ!OS slows
// down logins after repeated failures.
uint32_t g_authWaitMs = 0;
uint32_t g_offSince = 0, g_lastBegin = 0;  // Wi-Fi rejoin watchdog (pollTask)
model::ApHop g_hop;                           // leave an access point that leads nowhere
uint8_t g_avoid[6] = {};                      // BSSID to skip until g_avoidUntil
uint32_t g_avoidUntil = 0;

// Join the network again. While an access point is being avoided, scan and
// pick the strongest other one with the same name; else let the stack pick
// the strongest (WIFI_CONNECT_AP_BY_SIGNAL).
void joinBest(const char* why) {
  const uint32_t now = millis();
  const bool avoiding = g_avoidUntil && static_cast<int32_t>(g_avoidUntil - now) > 0;
  WiFi.disconnect(false, false);
  if (avoiding) {
    vTaskDelay(pdMS_TO_TICKS(200));
    const int n = WiFi.scanNetworks();
    int best = -1;
    for (int i = 0; i < n; ++i) {
      if (WiFi.SSID(i) != WIFI_SSID || !memcmp(WiFi.BSSID(i), g_avoid, 6)) continue;
      if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
    }
    if (best >= 0) {
      uint8_t bssid[6];
      memcpy(bssid, WiFi.BSSID(best), 6);
      const int32_t ch = WiFi.channel(best);
      Serial.printf("wifi: %s, joining %s (%ld dBm) instead\n", why, WiFi.BSSIDstr(best).c_str(),
                    static_cast<long>(WiFi.RSSI(best)));
      WiFi.scanDelete();
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD, ch, bssid);
      return;
    }
    WiFi.scanDelete();
    Serial.printf("wifi: %s, but no other access point is in range\n", why);
  } else {
    Serial.printf("wifi: %s, joining the strongest access point\n", why);
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void markResult(tr064::Result r) {
  if (r == tr064::Result::Ok) g_failsInRow = 0;
  else if (down(r)) ++g_failsInRow;
  edit([&](Snapshot& s) {
    s.lastResult = r;
    s.authFailed = r == tr064::Result::AuthFailed;
    if (r == tr064::Result::Ok) {
      s.routerReachable = true;
      s.everReached = true;
      s.lastOkMs = millis();
    } else if (r == tr064::Result::AuthFailed || (down(r) && g_failsInRow >= kDownAfter)) {
      s.routerReachable = false;
    }
  });
}

// ---- Internet checks: ping and DNS ----
// Ping: 3 echoes to 1.1.1.1, then 8.8.8.8 if none came back; median time.
// DNS: one A query sent straight to the DNS server the router handed out, for
// a rotating list of names. lwip's own resolver caches answers, which would
// hide a broken DNS; a raw query does not.
TaskHandle_t g_checksTask = nullptr, g_pollTask = nullptr;

struct PingRun {
  SemaphoreHandle_t done;
  int times[8];  // in order sent, -1 = no reply
  int n;
};

// 3 echoes; each reply time (or -1) goes to out[] in order. Returns the median
// of the answered ones, -1 if none answered.
int pingRound(const char* target, int out[3], bool router) {
  PingRun run{xSemaphoreCreateBinary(), {}, 0};
  esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
  ipaddr_aton(target, &cfg.target_addr);
  cfg.count = 3;
  cfg.interval_ms = 250;
  cfg.timeout_ms = 1500;
  cfg.task_stack_size = 3072;
  esp_ping_callbacks_t cbs = {};
  cbs.cb_args = &run;
  cbs.on_ping_success = [](esp_ping_handle_t h, void* a) {
    auto* r = static_cast<PingRun*>(a);
    uint32_t ms = 0;
    esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &ms, sizeof ms);
    if (r->n < 8) r->times[r->n++] = static_cast<int>(ms);
  };
  cbs.on_ping_timeout = [](esp_ping_handle_t, void* a) {
    auto* r = static_cast<PingRun*>(a);
    if (r->n < 8) r->times[r->n++] = -1;
  };
  cbs.on_ping_end = [](esp_ping_handle_t, void* a) { xSemaphoreGive(static_cast<PingRun*>(a)->done); };
  esp_ping_handle_t h = nullptr;
  int result = -1;
  if (esp_ping_new_session(&cfg, &cbs, &h) == ESP_OK) {
    esp_ping_start(h);
    xSemaphoreTake(run.done, pdMS_TO_TICKS(8000));
    esp_ping_stop(h);
    esp_ping_delete_session(h);
    int ok[8], k = 0;
    for (int i = 0; i < run.n; ++i)
      if (run.times[i] >= 0) ok[k++] = run.times[i];
    if (k) {
      std::sort(ok, ok + k);
      result = ok[k / 2];
    }
  }
  for (int i = 0; i < 3; ++i) out[i] = i < run.n ? run.times[i] : -1;
  int lost = 0;
  for (int i = 0; i < 3; ++i) lost += out[i] < 0;
  (router ? g_echoRouter : g_echoInet).fetch_add(3);
  (router ? g_echoRouterLost : g_echoInetLost).fetch_add(lost);
  vSemaphoreDelete(run.done);
  return result;
}

// Some networks drop ping while browsing works: a TCP connect to 443 proves
// the internet is reachable. Returns the connect time, -1 if it failed.
int tcpReachMs(IPAddress ip) {
  g_tcpProbes.fetch_add(1);
  WiFiClient c;
  const uint32_t t0 = millis();
  const int ok = c.connect(ip, 443, 1500);
  const int ms = static_cast<int>(millis() - t0);
  c.stop();
  return ok ? ms : -1;
}

// Returns the answer time in ms, or -1 if no usable answer within 2 s.
int dnsQueryMs(IPAddress server, const char* name) {
  uint8_t q[300];
  const uint16_t id = static_cast<uint16_t>(esp_random());
  size_t n = 0;
  const uint8_t head[12] = {static_cast<uint8_t>(id >> 8), static_cast<uint8_t>(id), 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0};
  memcpy(q, head, 12);
  n = 12;
  for (const char* p = name; *p;) {  // QNAME as length-prefixed labels
    const char* dot = strchr(p, '.');
    const size_t len = dot ? static_cast<size_t>(dot - p) : strlen(p);
    if (len == 0 || len > 63 || n + len + 6 > sizeof q) return -1;
    q[n++] = static_cast<uint8_t>(len);
    memcpy(q + n, p, len);
    n += len;
    p += len + (dot ? 1 : 0);
  }
  const uint8_t tail[5] = {0, 0, 1, 0, 1};  // root, QTYPE A, QCLASS IN
  memcpy(q + n, tail, 5);
  n += 5;

  WiFiUDP udp;
  if (!udp.begin(0)) return -1;
  const uint32_t t0 = millis();
  int ms = -1;
  if (udp.beginPacket(server, 53) && udp.write(q, n) == n && udp.endPacket()) {
    while (millis() - t0 < 2000) {
      if (udp.parsePacket() >= 12) {
        uint8_t r[12];
        udp.read(r, 12);
        const bool mine = r[0] == (id >> 8) && r[1] == (id & 0xFF) && (r[2] & 0x80);
        const int rcode = r[3] & 0x0F, answers = (r[6] << 8) | r[7];
        if (mine) {
          if (rcode == 0 && answers > 0) ms = static_cast<int>(millis() - t0);
          break;
        }
      }
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  udp.stop();
  g_dnsQ.fetch_add(1);
  if (ms < 0) g_dnsFail.fetch_add(1);
  return ms;
}

void checksTask(void*) {
  static const char* const kNames[] = {"www.google.com", "www.wikipedia.org", "www.cloudflare.com",
                                       "www.apple.com",  "www.microsoft.com", "www.amazon.de"};
  unsigned next = 0;
  // Loss and jitter over the last 5 min. Internet echoes count only in rounds
  // where the router answered all of its own: a loss on this screen's Wi-Fi is
  // not the internet's fault (it shows as router loss instead).
  static model::PingWindow inet, hop;
  bool routerPings = false;  // the router has answered an echo at least once
  int rounds = 0;
  for (;;) {
    if (WiFi.isConnected()) {
      int r[3], a[3], b[3];
      const String gw = WiFi.gatewayIP().toString();
      const int routerMs = pingRound(gw.c_str(), r, true);
      routerPings = routerPings || routerMs >= 0;
      const bool hopClean = r[0] >= 0 && r[1] >= 0 && r[2] >= 0;
      if (routerPings)
        for (int x : r) hop.add(x);
      int ping = pingRound("1.1.1.1", a, false);
      const int* got = a;
      if (ping < 0) {
        ping = pingRound("8.8.8.8", b, false);
        got = b;
      }
      int lost = 0, sent = 0;
      if (hopClean || !routerPings)
        for (int i = 0; i < 3; ++i) {
          inet.add(got[i]);
          ++sent;
          lost += got[i] < 0;
        }
      bool viaTcp = false;
      if (ping < 0) {
        const int t = tcpReachMs(IPAddress(1, 1, 1, 1));
        viaTcp = t >= 0;
      }
      const char* name = kNames[next++ % 6];
      IPAddress dns = WiFi.dnsIP(0);
      if (dns == IPAddress(0, 0, 0, 0)) dns = WiFi.gatewayIP();
      int dnsMs = dnsQueryMs(dns, name);
      if (dnsMs < 0) {  // one retry with another name
        name = kNames[next++ % 6];
        dnsMs = dnsQueryMs(dns, name);
      }
      int extMs = dnsQueryMs(IPAddress(1, 1, 1, 1), name);
      if (extMs < 0) extMs = dnsQueryMs(IPAddress(9, 9, 9, 9), name);
      ++rounds;
      g_checkRounds.fetch_add(1);
      edit([&](Snapshot& s) {
        s.checksRun = true;
        s.internetOk = ping >= 0 || viaTcp;
        s.ipViaTcp = ping < 0 && viaTcp;
        s.pingMs = ping;
        s.dnsOk = dnsMs >= 0;
        s.dnsMs = dnsMs;
        s.extDnsOk = extMs >= 0;
        s.extDnsMs = extMs;
        s.lossPct = inet.enough() ? inet.lossPct() : -1;
        s.jitterMs = inet.jitterMs();
        s.routerPingMs = routerMs;
        s.routerLossPct = hop.enough() ? hop.lossPct() : -1;
        s.rounds = rounds;
        s.roundLost = lost;
        s.roundSent = sent;
        s.checksAtMs = millis();
      });
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kChecksEveryMs));  // checkNow() wakes it early
  }
}

void readUpdate(tr064::Client& c) {
  tr064::UpdateInfo u;
  if (c.getUpdateInfo(u) != tr064::Result::Ok) return;
  Serial.printf("router update: available=%d version='%s' mode=%s current=%s\n", u.available, u.version.c_str(),
                u.autoMode.c_str(), u.current.c_str());
  edit([&](Snapshot& s) {
    s.upd = u;
    s.updKnown = true;
    s.updAtMs = millis();
  });
}

void runAction(const Req& q) {
  tr064::Client& c = *g_client;
  tr064::Result r = tr064::Result::Ok;
  switch (q.a) {
    case Action::Reconnect:
      r = c.reconnect();
      toast(r == tr064::Result::Ok ? "Reconnect sent to the router."
                                   : std::string("Reconnect failed: ") + tr064::resultName(r));
      break;
    case Action::Reboot:
      r = c.reboot();
      if (r == tr064::Result::Ok) {
        edit([](Snapshot& s) {
          s.rebooting = true;
          s.rebootSentMs = millis();
        });
        c.reset();
        g_rxMeter.reset();
        g_txMeter.reset();
        toast("Reboot sent. The router takes about 72 s.");
      } else {
        toast(std::string("Reboot failed: ") + tr064::resultName(r));
      }
      break;
    case Action::UpdateRead:
      readUpdate(c);
      break;
    case Action::UpdateNow:
      r = c.startUpdate();
      if (r == tr064::Result::Ok) {
        edit([](Snapshot& s) {
          s.rebooting = true;
          s.updating = true;
          s.rebootSentMs = millis();
          s.rebootHoldMs = 600000;  // download, install, restart: a few minutes
          s.upd.available = false;
        });
        c.reset();
        g_rxMeter.reset();
        g_txMeter.reset();
        toast("Router update started. It restarts by itself; allow about 5 min.");
      } else {
        toast(std::string("Update not started: ") + tr064::resultName(r));
      }
      break;
    case Action::UpdateMode:
      r = c.setAutoUpdateMode(q.arg);
      readUpdate(c);
      toast(r == tr064::Result::Ok ? (std::string(q.arg) == "notify" ? "Router now asks before updating."
                                                                    : "Router updates itself again.")
                                   : std::string("Change failed: ") + tr064::resultName(r));
      break;
    case Action::GuestToggle: {
      tr064::WlanInfo w;
      r = c.getWlanInfo(tr064::Client::kGuestWlan, w);
      if (r == tr064::Result::Ok) {
        tr064::Args in{{"NewEnable", w.enabled ? "0" : "1"}}, out;
        r = c.call(tr064::Client::wlanService(tr064::Client::kGuestWlan), "SetEnable", in, out);
        if (r == tr064::Result::Ok) {
          tr064::WlanInfo after;
          if (c.getWlanInfo(tr064::Client::kGuestWlan, after) == tr064::Result::Ok)
            edit([&](Snapshot& s) {
              s.wlan[tr064::Client::kGuestWlan - 1] = after;
              s.haveWlan[tr064::Client::kGuestWlan - 1] = true;
            });
          toast(w.enabled ? "Guest Wi-Fi turned off." : "Guest Wi-Fi turned on.");
          break;
        }
      }
      toast(std::string("Guest Wi-Fi change failed: ") + tr064::resultName(r));
      break;
    }
    case Action::GuestNewPassword:
      r = c.setWlanPassphrase(tr064::Client::kGuestWlan, q.arg);
      if (r == tr064::Result::Ok) {
        std::string pw;
        if (c.getWlanPassphrase(tr064::Client::kGuestWlan, pw) == tr064::Result::Ok)
          edit([&](Snapshot& s) {
            s.guestPw = pw;
            s.haveGuestPw = true;
          });
        toast("New guest password set. Guests must rejoin.");
      } else {
        toast(std::string("Password change failed: ") + tr064::resultName(r));
      }
      break;
    case Action::Block:
    case Action::Unblock: {
      const bool block = q.a == Action::Block;
      r = c.setWanBlocked(q.arg, block);
      bool now = !block;
      if (r == tr064::Result::Ok && c.getWanBlocked(q.arg, now) == tr064::Result::Ok && now == block) {
        const std::string ip = q.arg;
        edit([&](Snapshot& s) {
          auto& v = s.blockedIps;
          v.erase(std::remove(v.begin(), v.end(), ip), v.end());
          if (block) v.push_back(ip);
        });
        toast(block ? "Internet blocked for this device." : "Internet allowed again for this device.");
      } else {
        toast(std::string(block ? "Block failed: " : "Unblock failed: ") +
              (r == tr064::Result::Ok ? "router did not confirm" : tr064::resultName(r)));
      }
      break;
    }
    case Action::Refresh: break;
  }
  if (r != tr064::Result::Ok) markResult(r);
}

void pollTask(void*) {
  uint32_t lastLink = 0, lastHosts = 0, lastWlan = 0, lastGuestPw = 0, lastBlocks = 0;
  uint32_t lastUpdCheck = 0, nextUpd = 60000;  // first update check a minute after start
  uint32_t prevUptime = 0;
  bool first = true;
  for (;;) {
    const uint32_t t0 = millis();
    const bool wifi = WiFi.isConnected();
    edit([&](Snapshot& s) {
      s.wifiUp = wifi;
      s.rssi = wifi ? WiFi.RSSI() : 0;
      s.ip = wifi ? WiFi.localIP().toString().c_str() : "";
      s.bssid = wifi ? WiFi.BSSIDstr().c_str() : "";
      s.timeValid = time(nullptr) > 1700000000;  // after Nov 2023: NTP has set the clock
      if (wifi) s.lastRssi = s.rssi;
      if (!wifi) s.routerReachable = false;
    });
    if (!wifi) {
      // The stack's own auto-reconnect can give up (seen when the repeater
      // restarted). Off Wi-Fi for 20 s: start a fresh join, which also scans
      // and picks the strongest access point again.
      const uint32_t now = millis();
      if (!g_offSince) g_offSince = now;
      if (now - g_offSince > 20000 && now - g_lastBegin > 20000) {
        g_lastBegin = now;
        joinBest("still off after 20 s");
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    g_offSince = 0;
    // Stuck on a far access point? After 2 min below -80 dBm, reconnect so the
    // strongest one (router or repeater) is picked again. At most every 10 min.
    {
      static uint32_t weakSince = 0, lastRoam = 0;
      const int rssi = WiFi.RSSI();
      const uint32_t now = millis();
      const bool avoiding = g_avoidUntil && static_cast<int32_t>(g_avoidUntil - now) > 0;
      if (rssi < -80 && !avoiding) {  // while one is avoided, the weak one is the choice
        if (!weakSince) weakSince = now;
        if (now - weakSince > 120000 && (!lastRoam || now - lastRoam > 600000)) {
          lastRoam = now;
          weakSince = 0;
          char why[48];
          snprintf(why, sizeof why, "weak (%d dBm) for 2 min", rssi);
          joinBest(why);
          vTaskDelay(pdMS_TO_TICKS(1000));
          continue;
        }
      } else {
        weakSince = 0;
      }
    }

    Req q;
    while (xQueueReceive(g_q, &q, 0) == pdTRUE) runAction(q);

    bool counted = false;
    tr064::Client& c = *g_client;
    // GetInfo carries the router's whole event log (13.6 KB on 2026-12-31), so
    // it is read every 30 s (uptime, restarts, DSL drops for dsllog); the 2 s
    // "is the router there" check is the small WAN status call instead.
    bool rebootingNow = false;
    xSemaphoreTake(g_mu, portMAX_DELAY);
    rebootingNow = g_snap.rebooting;
    xSemaphoreGive(g_mu);
    static tr064::DeviceInfo lastInfo;
    static uint32_t lastInfoMs = 0;
    const bool infoDue = !lastInfoMs || millis() - lastInfoMs >= kInfoEveryMs || rebootingNow;
    tr064::DeviceInfo info = lastInfo;
    tr064::WanStatus wan;
    bool haveWanNow = false;
    tr064::Result r = tr064::Result::Unreachable;
    bool askInfo = infoDue;
    if (!infoDue) {
      r = c.getWanStatus(wan);
      haveWanNow = r == tr064::Result::Ok;
      // No usable WAN service (other routers): GetInfo is the check then.
      if (r == tr064::Result::Fault || r == tr064::Result::NoService || r == tr064::Result::BadResponse) askInfo = true;
    }
    bool infoRead = false;
    if (askInfo) {
      std::string log;
      r = c.getDeviceInfo(info, &log);
      if (r == tr064::Result::Ok) {
        infoRead = true;
        lastInfo = info;
        lastInfoMs = millis();
        dsllog::ingest(log);
      }
    }
    markResult(r);
    {
      // A repeater can keep a strong link here while its own link to the
      // router is gone: then leave it (model::ApHop) and avoid it for 10 min.
      using S = model::ApHop::Sample;
      const S sample = (rebootingNow || WiFi.RSSI() < model::kWeakDbm || r == tr064::Result::AuthFailed) ? S::Skip
                       : r == tr064::Result::Ok                                                        ? S::Ok
                                                                                                        : S::Fail;
      if (g_hop.update(sample, millis())) {
        const uint8_t* b = WiFi.BSSID();
        uint64_t id = 0;
        for (int i = 0; i < 6; ++i) id = id << 8 | (b ? b[i] : 0);
        if (b) memcpy(g_avoid, b, 6);
        const uint32_t ms = g_hop.avoidMs(id, millis());
        g_avoidUntil = millis() + ms;
        edit([&](Snapshot& s) {
          ++s.apHops;
          s.apStrikes = g_hop.strikes();
          s.apAvoidMin = ms / 60000;
        });
        char why[80];
        snprintf(why, sizeof why, "router mostly not answering for 60 s on a good link (avoid %lu min)",
                 static_cast<unsigned long>(ms / 60000));
        joinBest(why);
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
    }
    if (r == tr064::Result::AuthFailed) {
      g_authWaitMs = g_authWaitMs ? std::min<uint32_t>(g_authWaitMs * 2, 60000) : 4000;
      Serial.printf("router: login refused, next try in %lu s\n", static_cast<unsigned long>(g_authWaitMs / 1000));
    } else if (r == tr064::Result::Ok) {
      g_authWaitMs = 0;
    }
    if (r == tr064::Result::Ok) {
      const bool reset = infoRead && !first && info.uptimeSeconds < prevUptime;
      if (infoRead) {
        prevUptime = info.uptimeSeconds;
        first = false;
      }
      if (reset) {
        g_rxMeter.reset();
        g_txMeter.reset();
        c.reset();  // services may move after a router firmware update: discover again
        lastLink = lastHosts = lastWlan = lastGuestPw = lastBlocks = 0;  // re-read everything
        nextUpd = millis() + 120000;  // after a restart or an update: read the version again
      }
      edit([&](Snapshot& s) {
        s.info = info;
        s.uptimeReset = reset;
        if (s.rebooting && (reset || info.uptimeSeconds < 300 || millis() - s.rebootSentMs > s.rebootHoldMs)) {
          s.rebooting = false;
          s.updating = false;
          s.rebootHoldMs = 240000;
        }
      });

      if (haveWanNow || c.getWanStatus(wan) == tr064::Result::Ok)
        edit([&](Snapshot& s) {
          s.wan = wan;
          s.haveWan = true;
        });

      // Prefer the router's own rate (AVM online monitor); fall back to the
      // 32-bit totals (other routers, the mock). The 5690 Pro refreshes its
      // totals only every ~5 s, so totals polled every 2 s jump between 0 and 2.5x.
      uint32_t rx = 0, tx = 0, rxRate = 0, txRate = 0, maxRx = 0, maxTx = 0;
      const tr064::Result om = g_onlineRateOk ? c.getOnlineRate(rxRate, txRate, &maxRx, &maxTx) : tr064::Result::NoService;
      if (om == tr064::Result::Fault || om == tr064::Result::NoService || om == tr064::Result::BadResponse)
        g_onlineRateOk = false;  // not offered: use the totals from now on
      if (om == tr064::Result::Ok) {
        edit([&](Snapshot& s) {
          s.rateValid = true;
          s.downMbps = rxRate * 8.0 / 1e6;
          s.upMbps = txRate * 8.0 / 1e6;
          s.usableDnMbps = maxRx * 8.0 / 1e6;
          s.usableUpMbps = maxTx * 8.0 / 1e6;
        });
      } else if (!g_onlineRateOk && c.getTotalBytes(rx, tx) == tr064::Result::Ok) {
        const uint32_t now = millis();
        const bool a = g_rxMeter.sample(rx, now), b = g_txMeter.sample(tx, now);
        edit([&](Snapshot& s) {
          s.rateValid = a && b && g_rxMeter.valid() && g_txMeter.valid();
          if (s.rateValid) {
            s.downMbps = g_rxMeter.mbps();
            s.upMbps = g_txMeter.mbps();
          }
        });
      }

      // The essentials are in (router, WAN, rate): count the poll now so the mood
      // gets its sample even when the slower extras below take long (weak Wi-Fi).
      edit([](Snapshot& s) { ++s.polls; });
      counted = true;

      const uint32_t now = millis();
      // Router firmware update: once a day ask the router to look (it needs a
      // while), read the answer 2 min later, and read again every 6 h.
      if (static_cast<int32_t>(now - nextUpd) >= 0) {
        if (!lastUpdCheck || now - lastUpdCheck >= kUpdCheckEveryMs) {
          lastUpdCheck = now;
          c.checkForUpdate();
          nextUpd = now + 120000;
        } else {
          readUpdate(c);
          nextUpd = now + kUpdEveryMs;
        }
      }
      if (!lastLink || now - lastLink >= kLinkEveryMs) {
        lastLink = now;
        tr064::LinkProperties lp;
        if (c.getLinkProperties(lp) == tr064::Result::Ok) {
          const double maxBps = lp.downstreamMaxBitRate ? lp.downstreamMaxBitRate * 1.2 : 1.2e9;
          g_rxMeter.setMaxBitsPerSecond(maxBps);
          g_txMeter.setMaxBitsPerSecond(lp.upstreamMaxBitRate ? lp.upstreamMaxBitRate * 1.2 : 1.2e9);
          edit([&](Snapshot& s) {
            s.link = lp;
            s.haveLink = true;
          });
        }
        std::string ext;
        const bool okIp = wan.connected() && c.getExternalIp(ext) == tr064::Result::Ok;
        edit([&](Snapshot& s) { s.externalIp = okIp ? ext : ""; });
      }
      if (!lastWlan || now - lastWlan >= kWlanEveryMs) {
        lastWlan = now;
        for (int n = 1; n <= 4; ++n) {
          tr064::WlanInfo w;
          const tr064::Result wr = c.getWlanInfo(n, w);
          edit([&](Snapshot& s) {
            s.haveWlan[n - 1] = wr == tr064::Result::Ok;
            if (wr == tr064::Result::Ok) s.wlan[n - 1] = w;
          });
        }
        // Who is on which Wi-Fi: signal per device (main networks), guest count
        std::vector<tr064::WlanStation> st;
        bool stOk = true;
        for (int n = 1; n <= 3; ++n) {
          int cnt = 0;
          if (c.getWlanStationCount(n, cnt) != tr064::Result::Ok) {
            stOk = false;
            continue;
          }
          for (int i = 0; i < cnt && i < 32; ++i) {
            tr064::WlanStation ws;
            if (c.getWlanStation(n, i, ws) == tr064::Result::Ok) st.push_back(ws);
          }
        }
        int guests = -1;
        const bool gOk = c.getWlanStationCount(tr064::Client::kGuestWlan, guests) == tr064::Result::Ok;
        edit([&](Snapshot& s) {
          if (stOk) {
            s.stations = std::move(st);
            ++s.stationsVersion;
          }
          s.guestCount = gOk ? guests : -1;
        });
      }
      if (!lastGuestPw || now - lastGuestPw >= kGuestPwEveryMs) {
        lastGuestPw = now;
        std::string pw;
        if (c.getWlanPassphrase(tr064::Client::kGuestWlan, pw) == tr064::Result::Ok)
          edit([&](Snapshot& s) {
            s.guestPw = pw;
            s.haveGuestPw = true;
          });
      }
      if (!lastHosts || now - lastHosts >= kHostsEveryMs) {
        lastHosts = now;
        int n = 0;
        if (c.getHostCount(n) == tr064::Result::Ok) {
          std::vector<tr064::HostEntry> hosts;
          for (int i = 0; i < n && i < 64; ++i) {
            tr064::HostEntry h;
            if (c.getHost(i, h) != tr064::Result::Ok) break;
            hosts.push_back(h);
            if (!(i % 4)) {  // let queued actions in during a long list
              Req q2;
              while (xQueueReceive(g_q, &q2, 0) == pdTRUE) runAction(q2);
            }
          }
          // Which devices are blocked from the internet: one call per device, so
          // only every 2 min (blocks made on the screen update at once anyway).
          const bool checkBlocks = !lastBlocks || now - lastBlocks >= kBlocksEveryMs;
          std::vector<std::string> blocked;
          if (checkBlocks) {
            lastBlocks = now;
            for (const auto& h : hosts) {
              bool b = false;
              if (!h.ipAddress.empty() && c.getWanBlocked(h.ipAddress, b) == tr064::Result::Ok && b)
                blocked.push_back(h.ipAddress);
            }
          }
          edit([&](Snapshot& s) {
            s.hosts = std::move(hosts);
            s.haveHosts = true;
            if (checkBlocks) s.blockedIps = std::move(blocked);
            ++s.hostsVersion;
          });
        }
      }
    } else if (r == tr064::Result::Busy) {
      // 404/503 while the router boots: keep the rebooting state
    }

    if (!counted) edit([](Snapshot& s) { ++s.polls; });
    const uint32_t spent = millis() - t0;
    const uint32_t period = std::max(kPollMs, g_authWaitMs);
    if (spent < period) {
      // Wait for the next poll, but run user actions at once.
      if (xQueueReceive(g_q, &q, pdMS_TO_TICKS(period - spent)) == pdTRUE) runAction(q);
    }
  }
}

}  // namespace

void begin() {
  g_mu = xSemaphoreCreateMutex();
  g_q = xQueueCreate(4, sizeof(Req));
  g_client = new tr064::Client(g_transport, ROUTER_USER, ROUTER_PASS, esp_random());
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("router-screen");
  WiFi.setAutoReconnect(true);
  // Router and repeater share the network name: join the strongest of them,
  // not the first one found (the ESP32 does not roam by itself).
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  // Log why a join fails (reason codes: 201 = network not found, 15/204 = wrong password).
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
    Serial.printf("wifi: disconnected, reason %u\n", info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) {
    Serial.printf("wifi: got IP via %s, %d dBm\n", WiFi.BSSIDstr().c_str(), static_cast<int>(WiFi.RSSI()));
  },
               ARDUINO_EVENT_WIFI_STA_GOT_IP);
  // One scan at boot: does the configured network appear, and on which channel? (names are not printed)
  const int n = WiFi.scanNetworks();
  bool seen = false;
  for (int i = 0; i < n; ++i)
    if (WiFi.SSID(i) == WIFI_SSID) {
      seen = true;
      Serial.printf("wifi scan: configured network seen, %s, ch %ld, %ld dBm, auth %d\n",
                    WiFi.BSSIDstr(i).c_str(), static_cast<long>(WiFi.channel(i)),
                    static_cast<long>(WiFi.RSSI(i)), static_cast<int>(WiFi.encryptionType(i)));
    }
  if (!seen) Serial.printf("wifi scan: %d networks, configured network NOT seen on 2.4 GHz\n", n);
  WiFi.scanDelete();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // The router as time server first (works once it has internet time), then public pools.
  configTzTime(kTz, ROUTER_HOST, "pool.ntp.org", "time.cloudflare.com");
  xTaskCreatePinnedToCore(pollTask, "tr064", 12288, nullptr, 1, &g_pollTask, 0);
  xTaskCreatePinnedToCore(checksTask, "checks", 8192, nullptr, 1, &g_checksTask, 0);
}

void stackFree(int& poll, int& checks) {
  poll = g_pollTask ? static_cast<int>(uxTaskGetStackHighWaterMark(g_pollTask)) : -1;
  checks = g_checksTask ? static_cast<int>(uxTaskGetStackHighWaterMark(g_checksTask)) : -1;
}

Load load() {
  Load l;
  const tr064::LoadCounters c = g_transport.read();
  l.tr064Requests = c.requests;
  l.tr064Failures = c.failures;
  l.tr064Unauthorized = c.unauthorized;
  l.tr064BytesOut = c.bytesOut;
  l.tr064BytesIn = c.bytesIn;
  l.tr064MsTotal = c.totalMs;
  l.tr064MsMax = c.maxMs;
  l.echoRouter = g_echoRouter;
  l.echoRouterLost = g_echoRouterLost;
  l.echoInet = g_echoInet;
  l.echoInetLost = g_echoInetLost;
  l.dnsQueries = g_dnsQ;
  l.dnsFailures = g_dnsFail;
  l.tcpProbes = g_tcpProbes;
  l.checkRounds = g_checkRounds;
  l.sinceMs = millis() - g_startMs;
  return l;
}

void checkNow() {
  if (g_checksTask) xTaskNotifyGive(g_checksTask);
}

Snapshot snapshot() {
  xSemaphoreTake(g_mu, portMAX_DELAY);
  Snapshot s = g_snap;
  xSemaphoreGive(g_mu);
  return s;
}

void request(Action a, const std::string& arg) {
  Req q{};
  q.a = a;
  strncpy(q.arg, arg.c_str(), sizeof q.arg - 1);
  xQueueSend(g_q, &q, 0);
}

}  // namespace net
