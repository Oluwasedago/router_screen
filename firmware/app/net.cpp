#include "net.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <time.h>

#include "model.h"
#include "config.h"
#include "tr064_transport_arduino.h"

namespace net {
namespace {

// Time zone: Germany (the FRITZ!Box setup is German). Assumption; change if needed.
constexpr const char* kTz = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr uint32_t kPollMs = 2000;
constexpr uint32_t kLinkEveryMs = 30000, kHostsEveryMs = 30000, kWlanEveryMs = 15000, kGuestPwEveryMs = 60000;

struct Req {
  Action a;
  char arg[64];
};

SemaphoreHandle_t g_mu;
QueueHandle_t g_q;
Snapshot g_snap;  // guarded by g_mu

tr064::ArduinoTransport g_transport(ROUTER_HOST, 49000, 3000);
tr064::Client* g_client = nullptr;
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

void markResult(tr064::Result r) {
  edit([&](Snapshot& s) {
    s.lastResult = r;
    s.authFailed = r == tr064::Result::AuthFailed;
    if (r == tr064::Result::Ok) {
      s.routerReachable = true;
      s.everReached = true;
      s.lastOkMs = millis();
    } else if (down(r) || r == tr064::Result::AuthFailed) {
      s.routerReachable = false;
    }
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
    case Action::Refresh: break;
  }
  if (r != tr064::Result::Ok) markResult(r);
}

void pollTask(void*) {
  uint32_t lastLink = 0, lastHosts = 0, lastWlan = 0, lastGuestPw = 0;
  uint32_t prevUptime = 0;
  bool first = true;
  for (;;) {
    const uint32_t t0 = millis();
    const bool wifi = WiFi.isConnected();
    edit([&](Snapshot& s) {
      s.wifiUp = wifi;
      s.rssi = wifi ? WiFi.RSSI() : 0;
      s.ip = wifi ? WiFi.localIP().toString().c_str() : "";
      s.timeValid = time(nullptr) > 1700000000;  // after Nov 2023: NTP has set the clock
      if (!wifi) s.routerReachable = false;
    });
    if (!wifi) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    Req q;
    while (xQueueReceive(g_q, &q, 0) == pdTRUE) runAction(q);

    tr064::Client& c = *g_client;
    tr064::DeviceInfo info;
    tr064::Result r = c.getDeviceInfo(info);
    markResult(r);
    if (r == tr064::Result::Ok) {
      const bool reset = !first && info.uptimeSeconds < prevUptime;
      prevUptime = info.uptimeSeconds;
      first = false;
      if (reset) {
        g_rxMeter.reset();
        g_txMeter.reset();
        lastLink = lastHosts = lastWlan = lastGuestPw = 0;  // re-read everything
      }
      edit([&](Snapshot& s) {
        s.info = info;
        s.uptimeReset = reset;
        if (s.rebooting && (reset || info.uptimeSeconds < 300 || millis() - s.rebootSentMs > 240000))
          s.rebooting = false;
      });

      tr064::WanStatus wan;
      if (c.getWanStatus(wan) == tr064::Result::Ok)
        edit([&](Snapshot& s) {
          s.wan = wan;
          s.haveWan = true;
        });

      // Prefer the router's own rate (AVM online monitor); fall back to the
      // 32-bit totals (other routers, the mock). The 5690 Pro refreshes its
      // totals only every ~5 s, so totals polled every 2 s jump between 0 and 2.5x.
      uint32_t rx = 0, tx = 0, rxRate = 0, txRate = 0;
      const tr064::Result om = g_onlineRateOk ? c.getOnlineRate(rxRate, txRate) : tr064::Result::NoService;
      if (om == tr064::Result::Fault || om == tr064::Result::NoService || om == tr064::Result::BadResponse)
        g_onlineRateOk = false;  // not offered: use the totals from now on
      if (om == tr064::Result::Ok) {
        edit([&](Snapshot& s) {
          s.rateValid = true;
          s.downMbps = rxRate * 8.0 / 1e6;
          s.upMbps = txRate * 8.0 / 1e6;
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

      const uint32_t now = millis();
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
          edit([&](Snapshot& s) {
            s.hosts = std::move(hosts);
            s.haveHosts = true;
            ++s.hostsVersion;
          });
        }
      }
    } else if (r == tr064::Result::Busy) {
      // 404/503 while the router boots: keep the rebooting state
    }

    edit([](Snapshot& s) { ++s.polls; });
    const uint32_t spent = millis() - t0;
    if (spent < kPollMs) {
      // Wait for the next poll, but run user actions at once.
      if (xQueueReceive(g_q, &q, pdMS_TO_TICKS(kPollMs - spent)) == pdTRUE) runAction(q);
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
  // Log why a join fails (reason codes: 201 = network not found, 15/204 = wrong password).
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
    Serial.printf("wifi: disconnected, reason %u\n", info.wifi_sta_disconnected.reason);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) { Serial.println("wifi: got IP"); },
               ARDUINO_EVENT_WIFI_STA_GOT_IP);
  // One scan at boot: does the configured network appear, and on which channel? (names are not printed)
  const int n = WiFi.scanNetworks();
  bool seen = false;
  for (int i = 0; i < n; ++i)
    if (WiFi.SSID(i) == WIFI_SSID) {
      seen = true;
      Serial.printf("wifi scan: configured network seen, ch %ld, %ld dBm, auth %d\n",
                    static_cast<long>(WiFi.channel(i)), static_cast<long>(WiFi.RSSI(i)),
                    static_cast<int>(WiFi.encryptionType(i)));
    }
  if (!seen) Serial.printf("wifi scan: %d networks, configured network NOT seen on 2.4 GHz\n", n);
  WiFi.scanDelete();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // The router as time server first (works once it has internet time), then public pools.
  configTzTime(kTz, ROUTER_HOST, "pool.ntp.org", "time.cloudflare.com");
  xTaskCreatePinnedToCore(pollTask, "tr064", 12288, nullptr, 1, nullptr, 0);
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
