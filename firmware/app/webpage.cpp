#include "webpage.h"

#include <time.h>

#include <cstdio>

#include "dsllog.h"
#include "eventlog.h"
#include "ui.h"
#include "version.h"

namespace webpage {
namespace {

std::string dur(uint32_t s) {
  char b[24];
  if (s < 120) snprintf(b, sizeof b, "%lu s", static_cast<unsigned long>(s));
  else if (s < 7200) snprintf(b, sizeof b, "%lu min %lu s", static_cast<unsigned long>(s / 60), static_cast<unsigned long>(s % 60));
  else snprintf(b, sizeof b, "%lu h %lu min", static_cast<unsigned long>(s / 3600), static_cast<unsigned long>(s / 60 % 60));
  return b;
}

std::string chart(const std::array<int, 24>& h) {
  int top = 1;
  for (int v : h) top = v > top ? v : top;
  const int W = 720, H = 200, bw = W / 24;
  std::string s = "<svg viewBox='0 0 720 230' width='100%' role='img' aria-label='DSL drops by hour of day'>";
  char b[200];
  for (int i = 0; i < 24; ++i) {
    const int bh = h[i] * (H - 20) / top;
    if (h[i]) {
      snprintf(b, sizeof b, "<rect x='%d' y='%d' width='%d' height='%d' rx='3' fill='%s'/><text x='%d' y='%d'>%d</text>",
               i * bw + 4, H - bh, bw - 8, bh, h[i] == top && top >= 2 ? "#c62f3e" : "#c4570a", i * bw + bw / 2, H - bh - 5,
               h[i]);
      s += b;
    }
    if (i % 3 == 0) {
      snprintf(b, sizeof b, "<text class='m' x='%d' y='222'>%02d:00</text>", i * bw + bw / 2, i);
      s += b;
    }
  }
  s += "<line x1='0' y1='200' x2='720' y2='200' stroke='#bbb'/></svg>";
  return s;
}

}  // namespace

std::string home() {
  std::string o;
  o.reserve(16000);
  o += "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
       // "only light": tablets in dark mode otherwise darken the page themselves.
       "<meta name='color-scheme' content='only light'><title>Router screen: outages</title><style>"
       ":root{color-scheme:only light;background:#fff}"
       "body{font:15px/1.45 system-ui,sans-serif;max-width:820px;margin:0 auto 24px;padding:0 16px;color:#222}"
       "#back{position:sticky;top:0;padding:12px 0;background:#fff}#back[hidden]{display:none}"
       "#back button{min-height:48px;padding:0 22px;border:0;border-radius:12px;background:#111827;color:#fff;font:600 16px system-ui,sans-serif}"
       "h1{font-size:22px}h2{font-size:17px;margin-top:28px}table{border-collapse:collapse;width:100%}"
       "td,th{text-align:left;padding:4px 8px;border-bottom:1px solid #eee}th{font-weight:600;color:#555}"
       "td.n{text-align:right;font-variant-numeric:tabular-nums}svg text{font-size:12px;text-anchor:middle;fill:#222}"
       "svg text.m{fill:#777}.note{color:#666;font-size:13px}a{color:#5b3fc4}"
       "</style></head><body><div id='back' hidden><button onclick='history.back()'>&larr; Back to dashboard</button></div>"
       // Only when a page (the family dashboard) led here: then there is something to go back to.
       "<script>document.getElementById('back').hidden=history.length<2</script>"
       "<h1>Router screen: internet outages</h1>";

  const auto drops = dsllog::drops();
  const uint32_t now = dsllog::nowLocal();
  o += "<p>" + dsllog::summary(ui::kDslDays) + "</p>";
  o += "<h2>DSL drops by hour of day (last " + std::to_string(ui::kDslDays) + " days)</h2>";
  o += chart(dsllog::byHour(ui::kDslDays));
  o += "<h2>DSL drops from the router's log</h2><p class='note'>Copied from the router's own event log "
       "(\"DSL not responding\" until \"DSL is available\"), so they survive router restarts. Times are the router's "
       "local time. <a href='/dsl.csv'>Download as CSV</a></p>";
  if (drops.empty()) {
    o += "<p>None recorded yet.</p>";
  } else {
    o += "<table><tr><th>Sync lost</th><th>Without DSL</th><th>Sync afterwards (kbit/s)</th></tr>";
    char b[160];
    for (auto it = drops.rbegin(); it != drops.rend(); ++it) {
      snprintf(b, sizeof b, "<tr><td>%s</td><td class='n'>%s</td><td class='n'>%lu / %lu</td></tr>",
               model::localText(it->at).c_str(), dur(it->lostS).c_str(), static_cast<unsigned long>(it->downKbps),
               static_cast<unsigned long>(it->upKbps));
      o += b;
    }
    o += "</table>";
  }

  o += "<h2>What the screen noticed</h2><p class='note'>The screen's own outage log: internet, DNS, the router "
       "and its own Wi-Fi. <a href='/log'>Download as CSV</a></p><table><tr><th>Start</th><th>Event</th><th>Length</th></tr>";
  for (const auto& e : evlog::entries()) {
    char t[32] = "time not known";
    if (e.start) {
      const time_t tt = e.start;
      struct tm lt;
      localtime_r(&tt, &lt);
      strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", &lt);
    }
    o += "<tr><td>" + std::string(t) + "</td><td>" + evlog::name(e) + "</td><td class='n'>" +
         (e.open ? std::string("ongoing") : e.dur ? dur(e.dur) : std::string()) + "</td></tr>";
  }
  o += "</table><p class='note'>Firmware " FW_VERSION;
  if (now) o += ", page made " + model::localText(now);
  o += ". History as CSV: <a href='/hist?r=1'>24 h</a>, <a href='/hist?r=2'>7 days</a>.</p></body></html>";
  return o;
}

}  // namespace webpage
