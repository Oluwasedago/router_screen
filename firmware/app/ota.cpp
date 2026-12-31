#include "ota.h"

#include <Arduino.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <lvgl.h>

#include <cstdlib>

#include "config.h"
#include "dsllog.h"
#include "eventlog.h"
#include "histstore.h"
#include "status.h"
#include "touchguard.h"
#include "ui.h"
#include "version.h"
#include "webpage.h"

// Without this the Arduino core marks every new firmware good before setup().
extern "C" bool verifyRollbackLater() { return true; }

// The PC sends the firmware to the screen (POST /update, digest auth), so the
// PC needs no open inbound port. tools/ota_upload.ps1 does it with curl.
namespace ota {
namespace {

constexpr uint16_t kPort = 8032;
constexpr const char* kUser = "screen";
constexpr const char* kLine = "Keep it plugged in. It restarts when done.";

WebServer* g_srv = nullptr;
bool g_marked = false;
bool g_failed = false;
bool g_authed = false;
size_t g_size = 0;
int g_lastPct = -1;
const char* g_note = "off (no OTA_PASSWORD in secrets.h)";

void draw(int pct, const char* line) {
  ui::updateScreen(pct, line);
  lv_timer_handler();  // the loop is inside the upload handler while it writes
  feedLoopWDT();
}

void fail(const char* why) {
  if (g_failed) return;
  g_failed = true;
  Update.abort();
  Serial.printf("ota: failed, %s\n", why);
  ui::updateScreen(-1, nullptr);
  char b[96];
  snprintf(b, sizeof b, "Update failed: %s. The current software keeps running.", why);
  ui::toast(b);
}

// The firmware comes as the raw request body (curl --data-binary). The web
// server calls this for raw bodies and for multipart forms alike; only raw is
// accepted (upload() would be empty for a raw body and the reverse).
bool isMultipart() { return g_srv->header("Content-Type").startsWith("multipart/"); }

void onChunk() {
  if (isMultipart()) return;  // answered 400 in onDone
  HTTPRaw& up = g_srv->raw();
  if (up.status == RAW_START) {
    g_failed = false;
    g_lastPct = -1;
    g_authed = g_srv->authenticate(kUser, OTA_PASSWORD);
    if (!g_authed) return;  // the final handler answers 401 (curl's first digest round has no body)
    g_size = static_cast<size_t>(g_srv->clientContentLength());
    if (!g_size) {
      g_authed = false;
      return;
    }
    evlog::flush();
    histstore::flush();
    Serial.printf("ota: update started, %u bytes\n", static_cast<unsigned>(g_size));
    draw(0, kLine);
    if (!Update.begin(g_size ? g_size : UPDATE_SIZE_UNKNOWN)) fail("could not start (too big?)");
  } else if (!g_authed || g_failed) {
    return;
  } else if (up.status == RAW_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) return fail("flash write failed");
    const int pct = g_size ? static_cast<int>(100ull * Update.progress() / g_size) : 0;
    if (pct != g_lastPct) {
      g_lastPct = pct;
      draw(pct, kLine);
    } else {
      feedLoopWDT();
    }
  } else if (up.status == RAW_END) {
    if (!Update.end(true)) return fail("the file was not a valid firmware");
    draw(100, "Done. Restarting...");
  } else if (up.status == RAW_ABORTED) {
    fail("transfer broke off");
  }
}

void onDone() {
  if (!g_srv->authenticate(kUser, OTA_PASSWORD)) return g_srv->requestAuthentication(DIGEST_AUTH);
  if (isMultipart()) return g_srv->send(400, "text/plain", "send the firmware as the raw body\n");
  if (!g_authed || g_failed || !Update.isFinished()) {
    g_srv->send(500, "text/plain", "update failed\n");
    g_authed = false;
    return;
  }
  g_srv->send(200, "text/plain", "ok, restarting\n");
  Serial.println("ota: done, restarting");
  delay(300);
  ESP.restart();
}

constexpr const char* kPlain = "text/plain; charset=utf-8";

// The outages page and all its downloads: open to anyone on the home network,
// no login (owner decision 2026-12-31, history included). Never add device
// names, addresses, passwords or anything that changes the screen here.
void sendOpen(const std::string& body, const char* type) { g_srv->send(200, type, body.c_str()); }

// Everything else needs the update login. Log in first, then build the text.
void sendLocked(std::string (*make)()) {
  if (!g_srv->authenticate(kUser, OTA_PASSWORD)) return g_srv->requestAuthentication(DIGEST_AUTH);
  g_srv->send(200, kPlain, make().c_str());
}

}  // namespace

void loop(uint32_t) {
  if (!g_srv) {
    if (!*OTA_PASSWORD || !WiFi.isConnected()) return;
    g_srv = new WebServer(kPort);
    const char* hdrs[] = {"Content-Type"};
    g_srv->collectHeaders(hdrs, 1);
    g_srv->on("/update", HTTP_POST, onDone, onChunk);
    g_srv->on("/", HTTP_GET, [] { sendOpen(webpage::home(), "text/html; charset=utf-8"); });
    g_srv->on("/dsl.csv", HTTP_GET, [] { sendOpen(dsllog::csv(), "text/csv; charset=utf-8"); });
    g_srv->on("/log", HTTP_GET, [] { sendOpen(status::logText(), kPlain); });
    g_srv->on("/diag", HTTP_GET, [] {
      sendLocked([] { return std::string("firmware " FW_VERSION "\n") + touchguard::text() + status::loadText(); });
    });
    g_srv->on("/hist", HTTP_GET, [] {
      const int r = g_srv->arg("r") == "2" ? 2 : 1;
      sendOpen(histstore::csv(r, static_cast<uint32_t>(time(nullptr))), kPlain);
    });
    g_srv->onNotFound([] { g_srv->send(404, "text/plain", "not here\n"); });
    g_srv->begin();
    g_note = "update page on port 8032";
  }
  g_srv->handleClient();
}

void markGood() {
  if (g_marked) return;
  g_marked = true;
  esp_ota_img_states_t st;
  const esp_partition_t* run = esp_ota_get_running_partition();
  if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
    Serial.println("ota: new firmware confirmed (rollback cancelled)");
  }
}

bool good() { return g_marked; }

std::string webAddress() {
  if (!*OTA_PASSWORD || !WiFi.isConnected()) return "";
  return "http://" + std::string(WiFi.localIP().toString().c_str()) + ":" + std::to_string(kPort) + "/";
}
const char* note() { return g_note; }

}  // namespace ota
