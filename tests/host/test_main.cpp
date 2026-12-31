#include <algorithm>
// Host tests for the TR-064 client and the model layer.
//
//   test_host                 unit tests only
//   test_host 127.0.0.1 49000 unit tests, then integration tests against a
//                             running mock (see tests/host/README.md for flags)
//
// Exit code 0 when everything passes.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>

#include "model.h"
#include "history.h"
#include "rtc_codec.h"
#include "chime.h"
#include "device_kind.h"
#include "touch_watch.h"
#include "tr064_counting.h"
#include "outage_log.h"
#include "dsl_log.h"
#include "socket_transport.h"
#include "tr064_client.h"
#include "tr064_digest.h"
#include "tr064_http.h"
#include "tr064_md5.h"
#include "tr064_xml.h"

using namespace tr064;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    if (cond) {                                                         \
      ++g_pass;                                                         \
    } else {                                                            \
      ++g_fail;                                                         \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
    }                                                                   \
  } while (0)
#define CHECK_EQ_STR(a, b) CHECK(std::string(a) == std::string(b))
#define CHECK_RESULT(expr, want)                                                         \
  do {                                                                                   \
    const Result r_ = (expr);                                                            \
    if (r_ != (want)) std::printf("  got %s, want %s\n", resultName(r_), resultName(want)); \
    CHECK(r_ == (want));                                                                 \
  } while (0)

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint32_t nowMs() {
  using namespace std::chrono;
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// ---- unit tests -------------------------------------------------------------

static void testMd5() {
  CHECK_EQ_STR(md5Hex(""), "d41d8cd98f00b204e9800998ecf8427e");
  CHECK_EQ_STR(md5Hex("abc"), "900150983cd24fb0d6963f7d28e17f72");
  CHECK_EQ_STR(md5Hex("The quick brown fox jumps over the lazy dog"), "9e107d9d372bb6826bd81d3542a419d6");
  CHECK_EQ_STR(md5Hex(std::string(64, 'a')), "014842d480b571495a4a0363793f7367");
}

static void testDigest() {
  // RFC 2617 section 3.5 example.
  DigestChallenge ch;
  CHECK(parseDigestChallenge(
      "Digest realm=\"testrealm@host.com\", qop=\"auth,auth-int\", "
      "nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"",
      ch));
  CHECK(ch.qopAuth);
  CHECK_EQ_STR(ch.realm, "testrealm@host.com");
  const std::string h = digestAuthorization(ch, "Mufasa", "Circle Of Life", "GET", "/dir/index.html", 1, "0a4f113b");
  CHECK(h.find("response=\"6629fae49393a05397450978507c4ef1\"") != std::string::npos);
  CHECK(h.find("nc=00000001") != std::string::npos);
  CHECK(h.find("opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"") != std::string::npos);

  CHECK(!parseDigestChallenge("Basic realm=\"x\"", ch));
  CHECK(!parseDigestChallenge("Digest realm=\"x\", nonce=\"n\", algorithm=SHA-256", ch));
  CHECK(parseDigestChallenge("Digest realm=\"x\", nonce=\"n\", stale=TRUE", ch));
  CHECK(ch.stale && !ch.qopAuth);
}

static void testXml() {
  const std::string desc =
      "<root><device><serviceList><service><serviceType>urn:a:1</serviceType>"
      "<controlURL>/a</controlURL></service></serviceList><deviceList><device><serviceList>"
      "<service><serviceType>urn:b:1</serviceType><controlURL>/b</controlURL></service>"
      "</serviceList></device></deviceList></device></root>";
  std::string inner, text;
  size_t end = 0;
  CHECK(xmlFindElement(desc, "service", inner, 0, &end));
  CHECK(xmlFindText(inner, "controlURL", text) && text == "/a");
  CHECK(xmlFindElement(desc, "service", inner, end, &end));
  CHECK(xmlFindText(inner, "serviceType", text) && text == "urn:b:1");
  CHECK(!xmlFindElement(desc, "service", inner, end));

  // Nested same-name elements, prefixes, self-closing tags and entities.
  CHECK(xmlFindElement("<a><a>x</a>y</a>", "a", inner) && inner == "<a>x</a>y");
  CHECK(xmlFindText("<u:R><NewName>A &amp; B &lt;3 &#233;</NewName></u:R>", "NewName", text));
  CHECK_EQ_STR(text, "A & B <3 \xC3\xA9");
  const Args kids = xmlChildren("<NewA>1</NewA><NewEmpty/><NewB>two</NewB>");
  CHECK(kids.size() == 3 && kids[0].first == "NewA" && kids[1].second.empty() && kids[2].second == "two");

  const std::string env = soapEnvelope("urn:x:1", "Do", {{"NewIndex", "3"}, {"NewText", "a<b"}});
  CHECK(env.find("<u:Do xmlns:u=\"urn:x:1\"><NewIndex>3</NewIndex><NewText>a&lt;b</NewText></u:Do>") !=
        std::string::npos);
}

static void testHttp() {
  HttpResponse r;
  CHECK(httpParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-A: b\r\n\r\nhello", r));
  CHECK(r.status == 200 && r.body == "hello" && r.header("x-a") == "b");
  CHECK(httpParseResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;x=y\r\n world\r\n0\r\n\r\n", r));
  CHECK_EQ_STR(r.body, "hello world");
  CHECK(!httpParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nshort", r));
  CHECK(!httpParseResponse("garbage", r));

  HttpRequest q;
  q.method = "POST";
  q.path = "/x";
  q.body = "abc";
  const std::string s = httpSerialize(q, "h:1");
  CHECK(s.find("POST /x HTTP/1.1\r\nHost: h:1\r\n") == 0);
  CHECK(s.find("Content-Length: 3\r\n") != std::string::npos);
}

// Scripted router: answers by "path#action" (or path for GET), no login.
class FakeRouter : public Transport {
 public:
  std::map<std::string, std::pair<int, std::string>> replies;
  std::vector<std::string> calls;
  TransportError send(const HttpRequest& req, HttpResponse& resp) override {
    std::string key = req.path;
    const std::string sa = headerOf(req, "SOAPAction");
    const size_t hash = sa.find('#');
    if (hash != std::string::npos) key += "#" + sa.substr(hash + 1, sa.size() - hash - 2);
    calls.push_back(key);
    const auto it = replies.find(key);
    if (it == replies.end()) return TransportError::Connect;
    resp = HttpResponse();
    resp.status = it->second.first;
    resp.body = it->second.second;
    return TransportError::None;
  }
  static std::string headerOf(const HttpRequest& r, const char* name) {
    for (const auto& h : r.headers)
      if (h.first == name) return h.second;
    return std::string();
  }
};

static std::string fakeDesc(bool withPpp) {
  std::string svc;
  if (withPpp)
    svc += "<service><serviceType>urn:dslforum-org:service:WANPPPConnection:1</serviceType>"
           "<controlURL>/ppp</controlURL></service>";
  svc += "<service><serviceType>urn:dslforum-org:service:WANIPConnection:1</serviceType>"
         "<controlURL>/ip</controlURL></service>";
  return "<root><device><serviceList>" + svc + "</serviceList></device></root>";
}

static std::string fakeStatus(const char* status) {
  return std::string("<s:Envelope><s:Body><u:GetStatusInfoResponse><NewConnectionStatus>") + status +
         "</NewConnectionStatus><NewLastConnectionError>ERROR_NONE</NewLastConnectionError>"
         "<NewUptime>5</NewUptime></u:GetStatusInfoResponse></s:Body></s:Envelope>";
}

static void testWanServiceChoice() {
  const std::string ok = "<s:Envelope><s:Body><u:ForceTerminationResponse/></s:Body></s:Envelope>";
  {  // PPPoE line: PPP carries the state, IP is unused.
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    f.replies["/ppp#GetStatusInfo"] = {200, fakeStatus("Connected")};
    f.replies["/ip#GetStatusInfo"] = {200, fakeStatus("Unconfigured")};
    f.replies["/ppp#ForceTermination"] = {200, ok};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(ws.connected() && ws.service == Client::kWanPpp);
    CHECK(f.calls.back() == "/ppp#GetStatusInfo");  // stopped once connected
    CHECK_RESULT(c.reconnect(), Result::Ok);         // goes to the PPP service
  }
  {  // IP line: PPP unused, IP connected.
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    f.replies["/ppp#GetStatusInfo"] = {200, fakeStatus("Unconfigured")};
    f.replies["/ip#GetStatusInfo"] = {200, fakeStatus("Connected")};
    f.replies["/ip#ForceTermination"] = {200, ok};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(ws.connected() && ws.service == Client::kWanIp);
    CHECK_RESULT(c.reconnect(), Result::Ok);
  }
  {  // Line down on PPP: report PPP's "Disconnected", not IP's "Unconfigured".
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    f.replies["/ppp#GetStatusInfo"] = {200, fakeStatus("Disconnected")};
    f.replies["/ip#GetStatusInfo"] = {200, fakeStatus("Unconfigured")};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(ws.connectionStatus == "Disconnected" && ws.service == Client::kWanPpp);
  }
  {  // As seen on a 5690 Pro: the unused service answers SOAP fault 401.
    const std::string fault401 =
        "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>401</errorCode>"
        "<errorDescription>Invalid Action</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    f.replies["/ppp#GetStatusInfo"] = {200, fakeStatus("Disconnected")};
    f.replies["/ip#GetStatusInfo"] = {500, fault401};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(ws.connectionStatus == "Disconnected" && ws.service == Client::kWanPpp);
    // IP line instead: PPP faults, IP is connected; reconnect goes to IP even
    // when it is the first call.
    FakeRouter g;
    g.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    g.replies["/ppp#GetStatusInfo"] = {500, fault401};
    g.replies["/ip#GetStatusInfo"] = {200, fakeStatus("Connected")};
    g.replies["/ip#ForceTermination"] = {200, ok};
    Client d(g, "u", "p");
    CHECK_RESULT(d.reconnect(), Result::Ok);
    CHECK(g.calls.back() == "/ip#ForceTermination");
  }
  {  // Router without PPP service: IP only.
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(false)};
    f.replies["/ip#GetStatusInfo"] = {200, fakeStatus("Connected")};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(ws.service == Client::kWanIp);
  }
  {  // Network failure on the first service is returned at once.
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    Client c(f, "u", "p");
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Unreachable);
    CHECK(f.calls.back() == "/ppp#GetStatusInfo");
  }
  {  // Booting: 404 (seen on a real 5690 Pro) or 503, on discovery and on calls.
    FakeRouter f;
    f.replies["/tr64desc.xml"] = {404, "not found"};
    Client c(f, "u", "p");
    CHECK_RESULT(c.discover(), Result::Busy);
    f.replies["/tr64desc.xml"] = {503, "booting"};
    CHECK_RESULT(c.discover(), Result::Busy);
    f.replies["/tr64desc.xml"] = {200, fakeDesc(true)};
    f.replies["/ppp#GetStatusInfo"] = {503, "booting"};
    WanStatus ws;
    CHECK_RESULT(c.getWanStatus(ws), Result::Busy);
    // A 404 on a known control URL forgets the services; the next call rediscovers.
    f.replies["/ppp#GetStatusInfo"] = {404, "not found"};
    CHECK_RESULT(c.getWanStatus(ws), Result::Busy);
    CHECK(!c.hasService(Client::kWanPpp));
    f.replies["/ppp#GetStatusInfo"] = {200, fakeStatus("Connected")};
    CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
    CHECK(f.calls[f.calls.size() - 2] == "/tr64desc.xml");
  }
}

static void testRateMeter() {
  model::RateMeter m(100e6);  // 100 Mbit/s max
  CHECK(!m.sample(1000, 0));  // first sample: baseline only
  CHECK(m.sample(1000 + 1250000, 1000));  // 1.25 MB in 1 s = 10 Mbit/s
  CHECK(std::fabs(m.mbps() - 10.0) < 1e-6);
  // Counter wraps: 250000 bytes below 2^32, then 1000000 after the wrap = 1.25 MB.
  model::RateMeter w(100e6);
  w.sample(static_cast<uint32_t>(4294967296ull - 250000u), 5000);
  CHECK(w.sample(1000000u, 6000));  // 1.25 MB across the wrap
  CHECK(std::fabs(w.mbps() - 10.0) < 1e-6);
  // Implausible jump (router rebooted, counter reset) gives no rate.
  CHECK(!w.sample(500u, 7000));
  CHECK(!w.valid());
  CHECK(w.sample(500u + 125000u, 8000));  // then recovers: 1 Mbit/s
  CHECK(std::fabs(w.mbps() - 1.0) < 1e-6);
  // A gap so long the counter may have wrapped twice gives no rate.
  model::RateMeter g(1e9);
  g.sample(0, 0);
  CHECK(!g.sample(1000, 40000));
  // millis() wrap.
  model::RateMeter t(100e6);
  t.sample(0, 0xFFFFFF00u);
  CHECK(t.sample(125000, 0xFFFFFF00u + 1000u));
  CHECK(std::fabs(t.mbps() - 1.0) < 1e-6);
}

static void testMood() {
  using model::Mood;
  model::Observation ok;
  ok.routerReachable = true;
  ok.wanUp = true;
  ok.latencyMs = 12;
  model::Observation slow = ok;
  slow.latencyMs = 140;
  model::Observation wanDown = ok;
  wanDown.wanUp = false;
  model::Observation dead;  // router unreachable

  CHECK(model::MoodEngine::classify(ok) == Mood::Happy);
  CHECK(model::MoodEngine::classify(slow) == Mood::Meh);
  CHECK(model::MoodEngine::classify(wanDown) == Mood::Worried);
  CHECK(model::MoodEngine::classify(dead) == Mood::Down);
  model::Observation radiosOff = ok;
  radiosOff.radiosOn = false;
  CHECK(model::MoodEngine::classify(radiosOff) == Mood::Meh);

  model::MoodEngine e;
  CHECK(e.update(ok, 0) == Mood::Happy);  // first sample sets the mood
  CHECK(e.update(wanDown, 2000) == Mood::Happy);
  CHECK(e.update(wanDown, 4000) == Mood::Happy);
  CHECK(e.update(wanDown, 6000) == Mood::Worried);  // third agreeing sample
  // Flapping does not change the face.
  CHECK(e.update(ok, 8000) == Mood::Worried);
  CHECK(e.update(wanDown, 10000) == Mood::Worried);
  CHECK(e.update(ok, 12000) == Mood::Worried);
  CHECK(e.update(ok, 14000) == Mood::Worried);
  CHECK(e.update(ok, 16000) == Mood::Happy);
  // A disagreeing sample in the middle restarts the count.
  CHECK(e.update(slow, 18000) == Mood::Happy);
  CHECK(e.update(dead, 20000) == Mood::Happy);
  CHECK(e.update(slow, 22000) == Mood::Happy);
  CHECK(e.update(slow, 24000) == Mood::Happy);
  CHECK(e.update(slow, 26000) == Mood::Meh);

  // Reboot from the screen: immediate, held while the router is away,
  // released as soon as it is back with WAN up.
  e.rebootSent(30000);
  CHECK(e.mood() == Mood::Rebooting);
  CHECK(e.update(dead, 32000) == Mood::Rebooting);
  CHECK(e.update(wanDown, 60000) == Mood::Rebooting);
  CHECK(e.update(ok, 62000) == Mood::Happy);
  // Held at most 3 minutes.
  e.rebootSent(100000);
  CHECK(e.update(dead, 100000 + 179000) == Mood::Rebooting);
  CHECK(e.update(dead, 100000 + 181000) == Mood::Down);
  // Uptime reset seen by the poller also means rebooting.
  model::MoodEngine u;
  u.update(ok, 0);
  model::Observation back = wanDown;
  back.routerUptimeReset = true;
  CHECK(u.update(back, 1000) == Mood::Rebooting);
}

static void testScale() {
  CHECK(model::scaleFor(87).top == 100);
  CHECK(model::scaleFor(100).top == 100);
  CHECK(model::scaleFor(101).top == 150);
  CHECK(model::scaleFor(940).top == 1000);
  CHECK(model::scaleFor(1e6).top == 10000);
  const model::Scale& s = model::scaleFor(100);  // 0/10/25/50/100
  CHECK(model::gaugeFraction(0, s) == 0);
  CHECK(std::fabs(model::gaugeFraction(10, s) - 0.25) < 1e-9);
  CHECK(std::fabs(model::gaugeFraction(37.5, s) - 0.625) < 1e-9);
  CHECK(model::gaugeFraction(250, s) == 1);
}

static void testDiagnose() {
  using model::Check;
  using model::Node;
  auto node = [](const model::DiagnoseResult& r, Node n) { return r.node[static_cast<int>(n)]; };
  model::DiagnoseInput in;
  in.internetMs = 11;
  in.dnsMs = 18;
  model::DiagnoseResult r = model::diagnose(in);
  CHECK(r.verdict == model::Verdict::Ok && node(r, Node::Dns) == Check::Ok);

  in.internetMs = 140;
  in.dnsMs = 210;
  r = model::diagnose(in);
  CHECK(r.verdict == model::Verdict::Slow && node(r, Node::Internet) == Check::Warn);

  in.wanUp = false;
  r = model::diagnose(in);
  CHECK(r.verdict == model::Verdict::WanDown && node(r, Node::Line) == Check::Bad && node(r, Node::Dns) == Check::Bad);

  in.routerReachable = false;
  r = model::diagnose(in);
  CHECK(r.verdict == model::Verdict::RouterDown && node(r, Node::Router) == Check::Bad &&
        node(r, Node::Line) == Check::Unknown);

  in.rebooting = true;
  CHECK(model::diagnose(in).verdict == model::Verdict::Rebooting);
  in.screenWifiOk = false;
  r = model::diagnose(in);
  CHECK(r.verdict == model::Verdict::ScreenOffline && node(r, Node::Router) == Check::Unknown);

  model::DiagnoseInput dns;
  dns.dnsOk = false;
  CHECK(model::diagnose(dns).verdict == model::Verdict::DnsDown);
}

static void testMoodDns() {
  using model::Mood;
  model::Observation o;
  o.routerReachable = o.wanUp = true;
  o.latencyMs = 9;
  o.dnsMs = 30;
  CHECK(model::MoodEngine::classify(o) == Mood::Happy);
  o.dnsMs = 260;  // slow lookups: websites open late
  CHECK(model::MoodEngine::classify(o) == Mood::Meh);
  o.dnsOk = false;  // a perfect ping must not hide failing DNS
  o.dnsMs = -1;
  CHECK(model::MoodEngine::classify(o) == Mood::Worried);
  model::DiagnoseInput d;
  d.internetMs = 9;
  d.dnsMs = 226;  // the slowest normal lookup seen on the real line
  CHECK(model::diagnose(d).verdict == model::Verdict::Ok);
}

static void testScreenLinkAndEvents() {
  using model::ScreenLink;
  CHECK(model::screenLink(false, 0, 0) == ScreenLink::Joining);
  CHECK(model::screenLink(false, 0, -60) == ScreenLink::Off);
  CHECK(model::screenLink(true, -83, -83) == ScreenLink::Weak);
  CHECK(model::screenLink(true, -40, -40) == ScreenLink::Ok);

  model::EventInput in;
  in.wifiUp = in.routerReachable = in.haveWan = in.wanUp = in.checksRun = in.internetOk = in.dnsOk = true;
  in.rssi = -40;
  model::EventConditions c = model::eventConditions(in);
  CHECK(!c.screenWifi && !c.routerSilent && !c.lineDown);  // before the router was ever reached: nothing
  in.everReached = true;
  c = model::eventConditions(in);
  CHECK(!c.screenWifi && !c.screenWeak && !c.routerSilent && !c.lineDown && !c.noInternet && !c.dnsFail);
  in.routerReachable = false;  // router silent on a good link
  c = model::eventConditions(in);
  CHECK(c.routerSilent && !c.screenWeak);
  in.rssi = -83;  // same, but on a weak link: the screen's problem
  c = model::eventConditions(in);
  CHECK(c.screenWeak && !c.routerSilent);
  in.rssi = -40;
  in.rebooting = true;  // reboot in progress: not an outage
  CHECK(!model::eventConditions(in).routerSilent);
  in.rebooting = false;
  in.routerReachable = true;
  in.wanUp = false;
  c = model::eventConditions(in);
  CHECK(c.lineDown && !c.noInternet && !c.dnsFail);
  in.wanUp = true;
  in.dnsOk = false;
  c = model::eventConditions(in);
  CHECK(c.dnsFail && !c.noInternet);
  in.internetOk = false;  // nothing answers: internet, not DNS
  c = model::eventConditions(in);
  CHECK(c.noInternet && !c.dnsFail);
  in.wifiUp = false;
  c = model::eventConditions(in);
  CHECK(c.screenWifi && !c.routerSilent && !c.lineDown && !c.noInternet);
}

static void testApHop() {
  using S = model::ApHop::Sample;
  // Silent router: every call fails -> hop once the 60 s window is half full and >= 8 calls
  {
    model::ApHop h;
    bool hop = false;
    uint32_t t = 1000;
    for (; t <= 40000 && !hop; t += 3000) hop = h.update(S::Fail, t);
    CHECK(hop && t > 31000);  // not before 30 s of failures
  }
  // Lossy link as seen 2026-12-16: about 80 % of calls fail -> hop
  {
    model::ApHop h;
    bool hop = false;
    for (int i = 0; i < 30 && !hop; ++i) hop = h.update(i % 5 == 0 ? S::Ok : S::Fail, 1000 + i * 2000);
    CHECK(hop);
  }
  // Mostly fine (30 % fail) -> stay
  {
    model::ApHop h;
    bool hop = false;
    for (int i = 0; i < 100; ++i) hop = hop || h.update(i % 10 < 3 ? S::Fail : S::Ok, 1000 + i * 2000);
    CHECK(!hop);
  }
  // Skip (weak link, reboot) clears the window; at most one hop per 5 min
  {
    model::ApHop h;
    uint32_t t = 1000;
    for (int i = 0; i < 10; ++i, t += 2000) CHECK(!h.update(S::Fail, t));  // 18 s: too short
    h.update(S::Skip, t);
    CHECK(!h.update(S::Fail, t + 2000));
    bool hop = false;
    for (int i = 0; i < 40 && !hop; ++i) { t += 2000; hop = h.update(S::Fail, t); }
    CHECK(hop);
    const uint32_t first = t;
    hop = false;
    for (; t < first + 290000 && !hop; t += 2000) hop = h.update(S::Fail, t + 2000);
    CHECK(!hop);  // within 5 min of the last hop
    for (int i = 0; i < 40 && !hop; ++i) { t += 2000; hop = h.update(S::Fail, t); }
    CHECK(hop && t - first >= model::ApHop::kHopEveryMs);
  }
  // Avoidance doubles for the same access point, resets for another one or after 6 h
  {
    model::ApHop h;
    const uint32_t m = 60000;
    CHECK(h.avoidMs(0xAA, 0) == 10 * m);
    CHECK(h.avoidMs(0xAA, 20 * m) == 20 * m);   // failed again soon after the ban
    CHECK(h.avoidMs(0xAA, 50 * m) == 40 * m);
    CHECK(h.avoidMs(0xBB, 100 * m) == 10 * m);  // another access point
    CHECK(h.avoidMs(0xBB, 100 * m + 10 * m + 7 * 3600000u) == 10 * m);  // long after
    model::ApHop c;
    uint32_t last = 0;
    for (int i = 0; i < 10; ++i) last = c.avoidMs(0xCC, i * m);
    CHECK(last == model::ApHop::kMaxAvoidMs);
  }
}

static void testUpdateStep() {
  using model::UpdateStep;
  model::UpdateGate g;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // nothing approved
  g.approved = true;
  g.approvedVersion = "8.52";
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // info not read yet: keep the approval
  g.infoKnown = true;
  g.available = true;
  g.version = "8.52";
  g.timeKnown = true;
  g.routerOk = true;
  g.hour = 14;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // daytime
  g.hour = 3;
  g.minute = 0;
  CHECK(model::updateStep(g) == UpdateStep::Install);
  g.minute = 29;
  CHECK(model::updateStep(g) == UpdateStep::Install);
  g.minute = 30;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // window over, wait for the next night
  g.minute = 5;
  g.sentRecently = true;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // already sent
  g.sentRecently = false;
  g.routerOk = false;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // router away
  g.routerOk = true;
  g.timeKnown = false;
  CHECK(model::updateStep(g) == UpdateStep::Wait);  // no clock, never guess the night
  g.timeKnown = true;
  g.version = "8.53";
  CHECK(model::updateStep(g) == UpdateStep::Drop);  // another version: ask again
  g.version = "8.52";
  g.available = false;
  CHECK(model::updateStep(g) == UpdateStep::Drop);  // installed some other way
}

static void testUpdateChime() {
  model::UpdateChime c;
  const uint32_t h = model::UpdateChime::kEveryMs;
  CHECK(!c.step(false, true, 1000));
  CHECK(c.step(true, true, 2000));            // at once
  CHECK(!c.step(true, true, 2000 + h - 1));
  CHECK(c.step(true, true, 2000 + h));        // an hour later
  CHECK(!c.step(true, false, 2000 + 2 * h));  // quiet hours: silent...
  CHECK(c.step(true, true, 2000 + 2 * h + 5));  // ...then at the first allowed moment
  CHECK(!c.step(false, true, 2000 + 2 * h + 10));  // approved: stops
  CHECK(c.step(true, true, 2000 + 2 * h + 20));  // a new update: at once again
}

// Router log lines as a FRITZ!Box 5690 Pro (FRITZ!OS 8.55) gave them on
// 2026-12-31, newest first; addresses replaced by documentation values.
static const char* const kRouterLog =
    "31.12.26 11:24:30 Internet connection established successfully. IP address: 203.0.113.7\n"
    "31.12.26 11:24:21 DSL is available (DSL synchronized with 116800/36999 kbit/s).\n"
    "31.12.26 11:23:24 DSL synchronization starting (training).\n"
    "31.12.26 11:23:05 Internet connection cleared.\n"
    "31.12.26 11:23:04 DSL not responding (no DSL synchronization).\n"
    "27.12.26 03:01:22 DSL is available (DSL synchronized with 116800/36999 kbit/s).\n"
    "27.12.26 03:00:22 DSL synchronization starting (training).\n"
    "27.12.26 03:00:05 DSL not responding (no DSL synchronization).\n"
    "22.12.26 13:37:47 DSL is available (DSL synchronized with 116800/36999 kbit/s).\n"
    "22.12.26 13:37:10 PPPoE error: Timeout. \n"
    "22.12.26 13:36:51 DSL synchronization starting (training).\n"
    "22.12.26 13:36:39 DSL not responding (no DSL synchronization).\n"
    "22.12.26 13:36:25 DSL is available (DSL synchronized with 87249/31886 kbit/s).\n"
    "22.12.26 13:35:26 DSL synchronization starting (training).\n"
    "22.12.26 13:35:09 DSL not responding (no DSL synchronization).\n"
    "21.12.26 11:17:20 DSL is available (DSL synchronized with 116800/36999 kbit/s).\n"  // after a router start
    "01.01.70 00:00:12 DSL not responding (no DSL synchronization).\n";                  // clock not set yet

static void testDslLog() {
  using model::DslDrop;
  CHECK(model::localText(model::localSeconds(2026, 12, 31, 11, 23, 4)) == "2026-12-31 11:23:04");
  CHECK(model::localText(model::localSeconds(2028, 2, 29, 0, 0, 0)) == "2028-02-29 00:00:00");
  CHECK(model::localSeconds(2000, 1, 1, 0, 0, 1) == 1);

  std::vector<DslDrop> d = model::parseDslDrops(kRouterLog);
  CHECK(d.size() == 4);
  if (d.size() == 4) {
    CHECK(model::localText(d[0].at) == "2026-12-22 13:35:09");
    CHECK(d[0].lostS == 76 && d[0].downKbps == 87249 && d[0].upKbps == 31886);
    CHECK(model::localText(d[1].at) == "2026-12-22 13:36:39" && d[1].lostS == 68);
    CHECK(model::localText(d[2].at) == "2026-12-27 03:00:05" && d[2].lostS == 77);
    CHECK(d[3].lostS == 77 && d[3].downKbps == 116800 && d[3].upKbps == 36999);
  }
  // German wording and Windows line ends
  d = model::parseDslDrops("05.01.27 03:02:00 DSL ist verf\xc3\xbc" "gbar (DSL-Synchronisierung besteht mit 116800/36999 kbit/s).\r\n"
                           "05.01.27 03:00:30 DSL antwortet nicht (Keine DSL-Synchronisation vorhanden).\r\n");
  CHECK(d.size() == 1 && d[0].lostS == 90 && d[0].downKbps == 116800);
  // Still down: not a drop yet
  CHECK(model::parseDslDrops("05.01.27 03:00:30 DSL not responding (no DSL synchronization).\n").empty());

  model::DslLog log;
  CHECK(log.merge(model::parseDslDrops(kRouterLog)) == 4);
  CHECK(log.merge(model::parseDslDrops(kRouterLog)) == 0);  // read again: nothing new
  // After a router restart its log starts empty and only new drops come back
  CHECK(log.merge(model::parseDslDrops("02.01.27 10:00:50 DSL is available (DSL synchronized with 116800/36999 kbit/s).\n"
                                       "02.01.27 10:00:00 DSL not responding (no DSL synchronization).\n")) == 1);
  CHECK(log.oldestFirst().size() == 5);
  std::vector<DslDrop> many;
  for (int i = 0; i < 200; ++i) many.push_back({model::localSeconds(2027, 3, 1, 0, 0, 0) + i * 60u, 80, 0, 0});
  log.merge(many);
  CHECK(static_cast<int>(log.oldestFirst().size()) == model::DslLog::kMax);
  CHECK(log.oldestFirst().back().at == many.back().at);

  model::DslLog l2;
  l2.load(model::parseDslDrops(kRouterLog));
  const auto h = model::dropsByHour(l2.oldestFirst(), model::localSeconds(2026, 12, 1, 0, 0, 0));
  CHECK(h[3] == 1 && h[13] == 2 && h[11] == 1 && h[0] == 0);
  CHECK(model::busiestHour(h) == 13);
  CHECK(model::dropsByHour(l2.oldestFirst(), model::localSeconds(2026, 12, 30, 0, 0, 0))[13] == 0);
  CHECK(model::busiestHour(std::array<int, 24>{}) == -1);
}

static void testOutageLog() {
  using model::EventType;
  using model::OutageLog;
  const uint32_t ep = 1800000000;  // some epoch second
  // Debounce, duration, back-dated start
  {
    OutageLog l;
    l.track(EventType::LineDown, true, 0, ep, 4);
    l.track(EventType::LineDown, true, 3000, ep + 3, 4);
    CHECK(l.oldestFirst().empty());  // not yet 4 s
    l.track(EventType::LineDown, true, 4000, ep + 4, 4);
    CHECK(l.oldestFirst().size() == 1 && l.oldestFirst()[0].open && l.oldestFirst()[0].start == ep);
    l.track(EventType::LineDown, false, 30000, ep + 30, 4);
    l.track(EventType::LineDown, false, 34000, ep + 34, 4);
    CHECK(!l.oldestFirst()[0].open && l.oldestFirst()[0].dur == 30);
  }
  // A flap within a minute reopens the same event instead of adding one
  {
    OutageLog l;
    uint32_t t = 0;
    for (int i = 0; i < 20; ++i) {  // bad 10 s, good 10 s, twenty times
      l.track(EventType::NoInternet, true, t, ep + t / 1000, 0);
      t += 10000;
      l.track(EventType::NoInternet, false, t, ep + t / 1000, 0);
      t += 10000;
    }
    CHECK(l.oldestFirst().size() == 1);
    CHECK(!l.oldestFirst()[0].open && l.oldestFirst()[0].dur == 390);  // first drop to last return
    t += 70000;  // more than a minute later: a new outage
    l.track(EventType::NoInternet, true, t, ep + t / 1000, 0);
    CHECK(l.oldestFirst().size() == 2 && l.oldestFirst()[1].open);
  }
  // Save throttle: one burst saved after 15 s, then at most every 2 min
  {
    OutageLog l;
    CHECK(!l.saveDue(0));
    l.instant(EventType::RouterRestart, 1000, ep);
    CHECK(!l.saveDue(10000));
    CHECK(l.saveDue(16000));
    l.markSaved(16000);
    l.instant(EventType::RouterRestart, 20000, ep);
    CHECK(!l.saveDue(60000));
    CHECK(!l.saveDue(135000));
    CHECK(l.saveDue(136000));
    // Constant flapping for a day: at most one save per 2 min
    OutageLog f;
    int saves = 0;
    for (uint32_t t = 0; t < 86400000u; t += 10000) {
      f.track(EventType::DnsFail, (t / 10000) % 2 == 0, t, ep + t / 1000, 0);
      f.track(EventType::NoInternet, (t / 90000) % 2 == 0, t, ep + t / 1000, 0);  // 90 s cycles: new events
      if (f.saveDue(t)) {
        f.markSaved(t);
        ++saves;
      }
    }
    CHECK(saves <= 721);
    CHECK(static_cast<int>(f.oldestFirst().size()) <= OutageLog::kMax);
  }
  // Ring: oldest dropped, the open entry still tracked after the shift
  {
    OutageLog l;
    l.track(EventType::LineDown, true, 0, ep, 0);
    for (int i = 0; i < OutageLog::kMax + 5; ++i) l.instant(EventType::RouterRestart, 1000 + i, ep);
    CHECK(static_cast<int>(l.oldestFirst().size()) == OutageLog::kMax);
    l.track(EventType::LineDown, false, 50000, ep + 50, 0);  // its entry was dropped: no crash, no change
    for (const auto& e : l.oldestFirst()) CHECK(e.type == EventType::RouterRestart);
  }
  // Events before the clock is set get their time once it is known
  {
    OutageLog l;
    l.instant(EventType::ScreenRestart, 500, 0, static_cast<uint8_t>(model::RestartKind::Watchdog));
    CHECK(l.oldestFirst()[0].start == 0);
    l.timeKnown(20500, ep);
    CHECK(l.oldestFirst()[0].start == ep - 20);
    CHECK_EQ_STR(model::eventName(EventType::ScreenRestart, l.oldestFirst()[0].detail),
                 "Screen restarted by its watchdog");
    // Loaded entries: open ones are closed, unknown times stay unknown
    std::vector<model::LogEntry> saved = l.oldestFirst();
    saved.push_back({});
    saved.back().open = true;
    OutageLog r;
    r.load(saved);
    CHECK(r.oldestFirst().size() == 2 && !r.oldestFirst()[1].open);
    r.timeKnown(1000, ep);
    CHECK(r.oldestFirst()[1].start == 0);
  }
}

// ---- integration tests against tools/mock_router --------------------------

static bool setScenario(SocketTransport& t, const char* name) {
  HttpRequest q;
  q.method = "GET";
  q.path = std::string("/_mock/scenario?name=") + name;
  HttpResponse r;
  return t.send(q, r) == TransportError::None && r.status == 200;
}

// Expects the mock to run with: --reboot-secs 2 --busy-secs 1 --wan-sync-secs 1 --silent-hold 2
static void testAgainstMock(const std::string& host, int port) {
  SocketTransport t(host, port, 3000);
  SocketTransport control(host, port, 3000);
  Client c(t, "screen-user", "screen-user-password", 12345);
  CHECK(setScenario(control, "normal"));

  CHECK_RESULT(c.discover(), Result::Ok);
  CHECK(c.hasService(Client::kHosts) && c.hasService(Client::wlanService(3)));

  // The mock may still be resyncing its WAN (e.g. after a previous run's
  // reboot test). Wait up to 5 s for it, so runs do not depend on each other.
  WanStatus ws;
  for (int i = 0; i < 50 && !(c.getWanStatus(ws) == Result::Ok && ws.connected()); ++i) sleepMs(100);

  DeviceInfo di;
  CHECK_RESULT(c.getDeviceInfo(di), Result::Ok);
  CHECK_EQ_STR(di.modelName, "Mock Router");

  Client bad(t, "screen-user", "wrong", 1);
  CHECK_RESULT(bad.getDeviceInfo(di), Result::AuthFailed);

  CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
  CHECK(ws.connected());
  CHECK(ws.service == Client::kWanPpp);  // mock default --wan-mode ppp
  LinkProperties lp;
  CHECK_RESULT(c.getLinkProperties(lp), Result::Ok);
  CHECK(lp.physicalLinkStatus == "Up" && lp.downstreamMaxBitRate == 87000000u);
  std::string ip;
  CHECK_RESULT(c.getExternalIp(ip), Result::Ok);
  CHECK(ip.rfind("203.0.113.", 0) == 0);

  // Live rate from counters, the way the firmware will do it.
  model::RateMeter dn(lp.downstreamMaxBitRate * 1.2);
  uint32_t rx = 0, tx = 0;
  CHECK_RESULT(c.getTotalBytes(rx, tx), Result::Ok);
  dn.sample(rx, nowMs());
  sleepMs(1500);
  CHECK_RESULT(c.getTotalBytes(rx, tx), Result::Ok);
  CHECK(dn.sample(rx, nowMs()));
  CHECK(dn.mbps() > 0 && dn.mbps() < 87.0);
  std::printf("  live download rate from mock: %.1f Mbit/s\n", dn.mbps());

  int n = 0;
  CHECK_RESULT(c.getHostCount(n), Result::Ok);
  CHECK(n == 16);
  HostEntry he;
  CHECK_RESULT(c.getHost(0, he), Result::Ok);
  CHECK(he.hostName == "Laptop" && he.active);
  CHECK_RESULT(c.getHost(n, he), Result::Fault);
  CHECK(c.lastFaultCode() == 713);

  WlanInfo wi;
  CHECK_RESULT(c.getWlanInfo(Client::kGuestWlan, wi), Result::Ok);
  CHECK(wi.ssid == "Maple-Guest" && wi.enabled);
  CHECK_RESULT(c.getWlanInfo(3, wi), Result::Ok);  // 6 GHz band of the main network
  CHECK(wi.ssid == "Maple-Window");
  CHECK_RESULT(c.setWlanPassphrase(Client::kGuestWlan, "new-guest-pass"), Result::Ok);
  std::string key;
  CHECK_RESULT(c.getWlanPassphrase(Client::kGuestWlan, key), Result::Ok);
  CHECK_EQ_STR(key, "new-guest-pass");
  CHECK_RESULT(c.getWlanInfo(9, wi), Result::NoService);

  // WAN down: router answers, line is down.
  CHECK(setScenario(control, "wan_down"));
  CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
  CHECK(ws.connectionStatus == "Disconnected");
  CHECK_RESULT(c.getLinkProperties(lp), Result::Ok);
  CHECK(lp.physicalLinkStatus == "Down");

  // Reconnect: WAN goes to Connecting, then back.
  CHECK(setScenario(control, "normal"));
  sleepMs(1200);
  CHECK_RESULT(c.reconnect(), Result::Ok);
  CHECK_RESULT(c.getWanStatus(ws), Result::Ok);
  CHECK(ws.connectionStatus == "Connecting");

  // Silent: connected but no reply.
  CHECK(setScenario(control, "silent"));
  t.setTimeoutMs(800);
  CHECK_RESULT(c.getDeviceInfo(di), Result::Timeout);
  t.setTimeoutMs(3000);
  CHECK(setScenario(control, "normal"));

  // Router update info and auto-update mode (UserInterface:1).
  tr064::UpdateInfo up;
  CHECK_RESULT(c.getUpdateInfo(up), Result::Ok);
  CHECK(!up.available && up.autoMode == "all" && up.current == "279.08.51");
  CHECK_RESULT(c.setAutoUpdateMode("notify"), Result::Ok);
  CHECK_RESULT(c.getUpdateInfo(up), Result::Ok);
  CHECK(up.autoMode == "notify");
  CHECK_RESULT(c.checkForUpdate(), Result::Ok);

  // Router event log (in GetInfo): the mock lists one complete DSL drop.
  std::string devLog;
  CHECK_RESULT(c.getDeviceInfo(di, &devLog), Result::Ok);
  CHECK(model::parseDslDrops(devLog).size() == 1);

  // Reboot: reply, then away, then back with uptime reset.
  sleepMs(1200);
  CHECK_RESULT(c.reboot(), Result::Ok);
  sleepMs(800);
  CHECK(c.getDeviceInfo(di) != Result::Ok);
  // Late in the reboot the mock answers 404 (--busy-secs), like the real router; then it is back.
  bool sawBusy = false;
  Result last = Result::Unreachable;
  for (int i = 0; i < 40 && last != Result::Ok; ++i) {
    last = c.getDeviceInfo(di);
    sawBusy = sawBusy || last == Result::Busy;
    if (last != Result::Ok) sleepMs(100);
  }
  CHECK(sawBusy);
  CHECK_RESULT(last, Result::Ok);
  CHECK(di.uptimeSeconds <= 2);
  CHECK(di.uptimeSeconds <= 2);
}

void testRatings() {
  using model::Level;
  CHECK(model::rateTemp(36).level == Level::Good);
  CHECK(model::rateTemp(64.9f).level == Level::Good);
  CHECK(model::rateTemp(65).level == Level::Fair);
  CHECK(model::rateTemp(80).level == Level::Bad);
  CHECK(model::rateMemory(75, 60).level == Level::Good);
  CHECK(model::rateMemory(40, 10).level == Level::Good);
  CHECK(model::rateMemory(39, 30).level == Level::Fair);
  CHECK(model::rateMemory(75, 0).level == Level::Fair);   // dipped to 0 since start
  CHECK(model::rateMemory(19, 19).level == Level::Bad);
  CHECK(model::rateSignal(-47).level == Level::Good);
  CHECK(model::rateSignal(-67).level == Level::Good);
  CHECK(model::rateSignal(-70).level == Level::Fair);
  CHECK(model::rateSignal(model::kWeakDbm).level == Level::Fair);
  CHECK(model::rateSignal(model::kWeakDbm - 1).level == Level::Bad);
}

void testPingWindowAndDns() {
  model::PingWindow w;
  CHECK(w.jitterMs() == -1);
  CHECK(!w.enough());
  for (int i = 0; i < 29; ++i) w.add(10);
  CHECK(!w.enough());
  w.add(-1);
  CHECK(w.enough());
  CHECK(std::fabs(w.lossPct() - 100.0 / 30) < 0.01);
  CHECK(w.jitterMs() == 0);
  model::PingWindow j;  // 10, 30, 10, 30: every step 20 ms
  for (int i = 0; i < 4; ++i) j.add(i % 2 ? 30 : 10);
  CHECK(j.jitterMs() == 20);
  j.add(-1);
  j.add(100);  // a gap breaks the pair: no 30->100 step
  CHECK(j.jitterMs() == 20);
  model::PingWindow r;  // ring keeps the newest 90
  for (int i = 0; i < 90; ++i) r.add(-1);
  for (int i = 0; i < 90; ++i) r.add(5);
  CHECK(r.count() == 90);
  CHECK(r.lossPct() == 0);
  r.add(-1);
  CHECK(std::fabs(r.lossPct() - 100.0 / 90) < 0.01);

  using model::DnsState;
  model::DnsInput d;
  CHECK(model::dnsState(d) == DnsState::Unknown);
  d.ran = true;
  d.routerMs = 12;
  CHECK(model::dnsState(d) == DnsState::Healthy);
  d.routerMs = 250;
  CHECK(model::dnsState(d) == DnsState::RouterSlow);
  d.routerOk = false;
  CHECK(model::dnsState(d) == DnsState::RouterBroken);
  d.externalOk = false;
  CHECK(model::dnsState(d) == DnsState::UpstreamBroken);
  d.ipOk = false;
  CHECK(model::dnsState(d) == DnsState::NoInternet);
  d.routerOk = true;  // names from the router's cache, no IP: still no internet
  CHECK(model::dnsState(d) == DnsState::NoInternet);
  d.ipOk = true;
  d.routerMs = 20;
  CHECK(model::dnsState(d) == DnsState::ExternalBlocked);

  using model::Mood;
  model::Observation o;
  o.routerReachable = o.wanUp = true;
  o.latencyMs = 10;
  CHECK(model::MoodEngine::classify(o) == Mood::Happy);
  o.lossPct = 2.4;
  CHECK(model::MoodEngine::classify(o) == Mood::Happy);
  o.lossPct = 2.5;
  CHECK(model::MoodEngine::classify(o) == Mood::Meh);
  o.lossPct = 10;
  CHECK(model::MoodEngine::classify(o) == Mood::Worried);
  o.lossPct = 0;
  o.jitterMs = 30;
  CHECK(model::MoodEngine::classify(o) == Mood::Meh);
  o.jitterMs = 3;
  o.dnsOk = false;  // DNS failure is never hidden by good numbers
  CHECK(model::MoodEngine::classify(o) == Mood::Worried);

  model::DiagnoseInput di;
  di.internetMs = 10;
  di.dnsMs = 10;
  di.lossPct = 5;
  model::DiagnoseResult dr = model::diagnose(di);
  CHECK(dr.verdict == model::Verdict::Lossy);
  CHECK(dr.node[static_cast<int>(model::Node::Internet)] == model::Check::Warn);
  di.lossPct = 12;
  dr = model::diagnose(di);
  CHECK(dr.node[static_cast<int>(model::Node::Internet)] == model::Check::Bad);
  di.lossPct = 0;
  di.jitterMs = 40;
  CHECK(model::diagnose(di).verdict == model::Verdict::Slow);
  // WAN reconnect seen only through its uptime
  CHECK(model::wanReconnected(true, 86000, true, 12, false));
  CHECK(!model::wanReconnected(true, 86000, true, 12, true));    // the router restarted
  CHECK(!model::wanReconnected(false, 86000, true, 12, false));  // the outage was seen
  CHECK(!model::wanReconnected(true, 100, true, 98, false));     // clock jitter, not a reconnect
  CHECK(!model::wanReconnected(true, 100, true, 102, false));
  CHECK(std::string(model::eventName(model::EventType::WanReconnect, 0)) == "Internet reconnected");
}

void testHistory() {
  using model::History;
  using model::HistSample;
  using model::HistPoint;
  static History h;
  HistSample ok;
  ok.pingMs = 10;
  ok.downMbps = 5.0;
  ok.upMbps = 0.5;
  ok.sent = 3;
  ok.state = model::HsOk;
  const uint32_t t0 = 1797000000 - 1797000000 % 3600;  // on an hour boundary
  bool saved = false;
  // 2 hours of rounds; the 10th minute of the 2nd hour has no internet
  for (uint32_t t = t0; t < t0 + 7200; t += 10) {
    HistSample s = ok;
    if (t >= t0 + 3600 + 600 && t < t0 + 3600 + 660) {
      s.pingMs = -1;
      s.lost = 3;
      s.state = model::HsNoInternet;
    }
    if (t == t0 + 1200) s.downMbps = 80;
    saved = h.add(s, t) || saved;
  }
  CHECK(saved);  // the first hour closed
  static HistPoint out[History::kMidN];
  const uint32_t now = t0 + 7190;
  h.series(History::Range::Min30, now, out, History::kFineN);
  CHECK(!out[History::kFineN - 1].empty());
  CHECK(out[History::kFineN - 1].pingMs == 10);
  h.series(History::Range::Day, now, out, History::kMidN);
  CHECK(!out[History::kMidN - 1].empty());
  int filled = 0, bad = 0, peak = 0;
  for (int i = 0; i < History::kMidN; ++i) {
    filled += !out[i].empty();
    bad += out[i].state == model::HsNoInternet;
    peak = std::max(peak, static_cast<int>(out[i].down10));
  }
  CHECK(filled == 24);  // 2 h = 24 periods
  CHECK(bad == 1);      // the minute without internet marks one period
  CHECK(peak == 800);   // 80 Mbit/s peak kept
  History::Summary sm = History::summarize(out, History::kMidN);
  CHECK(sm.pingMs == 10);
  CHECK(sm.outages == 1);
  CHECK(sm.outageS == 60);  // the real minute, not the whole period
  char txt[80];
  History::describe(sm, txt, sizeof txt);
  CHECK(std::string(txt) == "Ping 10 ms - loss 0.8 % - 1 outage, 1 min");  // 20 % in 1 of 24 periods
  h.series(History::Range::Week, now, out, History::kHourN);
  CHECK(!out[History::kHourN - 1].empty());  // hour in progress
  CHECK(!out[History::kHourN - 2].empty());  // the closed first hour
  CHECK(out[History::kHourN - 2].t == t0 + 3600);
  CHECK(out[History::kHourN - 1].state == model::HsNoInternet);

  // Save and load: the 24 h and 7 day rings come back in their slots
  static uint8_t buf[History::kMaxBytes];
  const size_t n = h.serialize(buf, sizeof buf);
  CHECK(n == 8 + (23 + 1) * History::kPointBytes);
  static History g;
  CHECK(g.deserialize(buf, n));
  g.series(History::Range::Day, now + 600, out, History::kMidN);  // 10 min later, after a restart
  filled = 0;
  for (int i = 0; i < History::kMidN; ++i) filled += !out[i].empty();
  CHECK(filled == 23);
  CHECK(out[History::kMidN - 1].empty());  // nothing yet in the new period
  CHECK(!g.deserialize(buf, 7));
  buf[0] = 'X';
  CHECK(!g.deserialize(buf, n));

  // No clock: periods close by count and are laid out from the newest
  static History u;
  for (int i = 0; i < 65; ++i) u.add(ok, 0);
  u.series(History::Range::Day, 0, out, History::kMidN);
  filled = 0;
  for (int i = 0; i < History::kMidN; ++i) filled += !out[i].empty();
  CHECK(filled == 3);  // 2 closed periods of 30 rounds + 5 rounds in progress
}

void testRtcCodec() {
  uint8_t r[7];
  uint32_t e = 0;
  model::rtcEncode(1797169920, r);  // Sun 13 Dec 2026 13:52:00 UTC
  CHECK(r[0] == 0x00 && r[1] == 0x52 && r[2] == 0x13 && r[3] == 0x13 && r[5] == 0x12 && r[6] == 0x26);
  CHECK(r[4] == 0);  // Sunday
  CHECK(model::rtcDecode(r, e) && e == 1797169920);
  model::rtcEncode(1835481599, r);  // 2028-02-29 23:59:59 UTC, leap day
  CHECK(r[3] == 0x29 && r[5] == 0x02 && r[2] == 0x23);
  CHECK(model::rtcDecode(r, e) && e == 1835481599);
  r[0] |= 0x80;  // oscillator stopped: not trusted
  CHECK(!model::rtcDecode(r, e));
  const uint8_t never[7] = {0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x00};  // 2000-01-01, never set
  CHECK(!model::rtcDecode(never, e));
  const uint8_t bad[7] = {0x5A, 0x00, 0x00, 0x01, 0x06, 0x01, 0x26};  // not BCD
  CHECK(!model::rtcDecode(bad, e));
}

void testChime() {
  using model::ChimeOut;
  using model::NetSense;
  model::ChimeConfig on;
  model::ChimeRules r;
  CHECK(r.step(0, NetSense::Up, false, on) == ChimeOut::None);
  CHECK(r.step(1000, NetSense::Down, false, on) == ChimeOut::None);
  CHECK(r.step(20000, NetSense::Up, false, on) == ChimeOut::None);  // short blip: silent, no recovery tone
  CHECK(r.step(30000, NetSense::Down, false, on) == ChimeOut::None);
  CHECK(r.step(59999, NetSense::Down, false, on) == ChimeOut::None);
  CHECK(r.step(60000, NetSense::Down, false, on) == ChimeOut::Alert);  // 30 s out
  CHECK(r.step(61000, NetSense::Down, false, on) == ChimeOut::None);   // only once
  CHECK(r.step(2000000, NetSense::Down, false, on) == ChimeOut::None); // reminder off by default
  CHECK(r.step(2001000, NetSense::Unknown, false, on) == ChimeOut::None);  // screen's own Wi-Fi: hold
  CHECK(r.step(2002000, NetSense::Up, false, on) == ChimeOut::Recovered);
  CHECK(r.step(2003000, NetSense::Up, false, on) == ChimeOut::None);

  model::ChimeConfig rem;
  rem.reminder = true;
  model::ChimeRules r2;
  r2.step(0, NetSense::Down, false, rem);
  CHECK(r2.step(30000, NetSense::Down, false, rem) == ChimeOut::Alert);
  CHECK(r2.step(30000 + 15 * 60000 - 1, NetSense::Down, false, rem) == ChimeOut::None);
  CHECK(r2.step(30000 + 15 * 60000, NetSense::Down, false, rem) == ChimeOut::Reminder);

  // Quiet hours: no alert; still out when they end -> alert then. No recovery tone if never alerted.
  model::ChimeRules r3;
  r3.step(0, NetSense::Down, true, on);
  CHECK(r3.step(40000, NetSense::Down, true, on) == ChimeOut::None);
  CHECK(r3.step(50000, NetSense::Down, false, on) == ChimeOut::Alert);
  model::ChimeRules r4;
  r4.step(0, NetSense::Down, true, on);
  r4.step(40000, NetSense::Down, true, on);
  CHECK(r4.step(50000, NetSense::Up, false, on) == ChimeOut::None);
  // Sound off: nothing at all.
  model::ChimeConfig off;
  off.enabled = false;
  model::ChimeRules r5;
  r5.step(0, NetSense::Down, false, off);
  CHECK(r5.step(60000, NetSense::Down, false, off) == ChimeOut::None);
  CHECK(r5.step(70000, NetSense::Up, false, off) == ChimeOut::None);
  // Alerted, then quiet hours start before recovery: no tone at night.
  model::ChimeRules r6;
  r6.step(0, NetSense::Down, false, on);
  CHECK(r6.step(30000, NetSense::Down, false, on) == ChimeOut::Alert);
  CHECK(r6.step(40000, NetSense::Up, true, on) == ChimeOut::None);

  CHECK(model::inQuietHours(22 * 60, 22 * 60, 7 * 60));
  CHECK(model::inQuietHours(3 * 60, 22 * 60, 7 * 60));
  CHECK(!model::inQuietHours(7 * 60, 22 * 60, 7 * 60));
  CHECK(!model::inQuietHours(12 * 60, 22 * 60, 7 * 60));
  CHECK(model::inQuietHours(13 * 60, 12 * 60, 14 * 60));
  CHECK(!model::inQuietHours(15 * 60, 12 * 60, 14 * 60));
  CHECK(model::inQuietHours(-1, 22 * 60, 7 * 60));  // clock unknown: quiet
  CHECK(!model::inQuietHours(3 * 60, 0, 0));        // empty window
}
void testDeviceKind() {
  using model::DeviceKind;
  using model::guessKind;
  CHECK(guessKind("Carlos-laptop", true) == DeviceKind::Laptop);  // type word beats "arlo"
  CHECK(guessKind("Jonas-PC", false) == DeviceKind::Computer);    // "nas" only as a whole word
  CHECK(guessKind("PC-66-61-83-F0-9A-FF", false) == DeviceKind::Computer);
  CHECK(guessKind("DESKTOP-4KQ1", false) == DeviceKind::Computer);
  CHECK(guessKind("Galaxy-S23", true) == DeviceKind::Phone);
  CHECK(guessKind("Galaxy-Tab-S8", true) == DeviceKind::Tablet);
  CHECK(guessKind("iPad", true) == DeviceKind::Tablet);
  CHECK(guessKind("MacBook-Pro", true) == DeviceKind::Laptop);
  CHECK(guessKind("LGwebOSTV", true) == DeviceKind::Tv);
  CHECK(guessKind("Samsung-Washer", true) == DeviceKind::Plug);
  CHECK(guessKind("Nintendo-Switch", true) == DeviceKind::Console);
  CHECK(guessKind("Sonos-Kitchen", true) == DeviceKind::Speaker);
  CHECK(guessKind("NAS", false) == DeviceKind::Server);
  CHECK(guessKind("Hue-Bridge", false) == DeviceKind::Light);
  CHECK(guessKind("FRITZ-Repeater-2400", true) == DeviceKind::Network);
  CHECK(guessKind("HP-OfficeJet", true) == DeviceKind::Printer);
  CHECK(guessKind("esp32s3-74612C", true) == DeviceKind::Plug);
  CHECK(guessKind("Ring-Doorbell", true) == DeviceKind::Bell);
  CHECK(guessKind("Epcot", false) == DeviceKind::Computer);  // no "pc" inside a word
  CHECK(guessKind("", true) == DeviceKind::Phone);           // nothing known: Wi-Fi = phone
  CHECK(guessKind("192.168.178.50", false) == DeviceKind::Computer);
}

void testTouchWatch() {
  using model::TouchWatch;
  using A = TouchWatch::Action;
  {  // errors: bus reset at 10 in a row, chip reset at 40, then back off
    TouchWatch w;
    uint32_t t = 1000;
    A got = A::None;
    for (int i = 0; i < 9; ++i) CHECK(w.onRead(false, false, t += 30) == A::None);
    got = w.onRead(false, false, t += 30);
    CHECK(got == A::BusReset);
    w.resetDone(got, t);
    CHECK(w.counters().busResets == 1);
    for (int i = 0; i < 29; ++i) CHECK(w.onRead(false, false, t += 30) == A::None);
    got = w.onRead(false, false, t += 30);
    CHECK(got == A::ChipReset);
    w.resetDone(got, t);
    CHECK(w.counters().chipResets == 1);
    // still failing: bus reset again at 10, but no chip reset within 60 s (gap doubled)
    bool chip = false;
    for (int i = 0; i < 1500; ++i) {  // 45 s
      const A a = w.onRead(false, false, t += 30);
      if (a == A::ChipReset) chip = true;
      w.resetDone(a, t);
    }
    CHECK(!chip);
    CHECK(w.counters().errors == 1540);
    // it comes back: one clean read counts a recovery once
    CHECK(w.onRead(true, false, t += 30) == A::None);
    CHECK(w.takeRecovered());
    CHECK(!w.takeRecovered());
    CHECK(w.counters().recovered == 1);
    CHECK(w.counters().consecutive == 0);
  }
  {  // a normal tap is counted, a 20 s press is a stuck press
    TouchWatch w;
    uint32_t t = 5000;
    for (int i = 0; i < 10; ++i) CHECK(w.onRead(true, true, t += 30) == A::None);
    CHECK(w.onRead(true, false, t += 30) == A::None);
    CHECK(w.counters().presses == 1);
    CHECK(w.counters().errors == 0);
    A a = A::None;
    while (a == A::None && t < 60000) a = w.onRead(true, true, t += 30);
    CHECK(a == A::ChipReset);
    CHECK(w.counters().stuckPresses == 1);
    CHECK(w.counters().longestPressMs >= TouchWatch::kStuckPressMs);
    w.resetDone(a, t);
    // press continues after the reset: the next reset waits for the doubled gap (60 s)
    const uint32_t first = t;
    a = A::None;
    while (a == A::None && t < first + 200000) a = w.onRead(true, true, t += 30);
    CHECK(a == A::ChipReset);
    CHECK(t - first >= 60000);
  }
  {  // ID registers changed: chip reset; a matching check does nothing
    TouchWatch w;
    CHECK(w.onIdCheck(true, true, 60000) == A::None);
    CHECK(w.onIdCheck(true, false, 120000) == A::ChipReset);
    CHECK(w.counters().idChanges == 1);
  }
}

namespace {
struct FakeTransport : tr064::Transport {
  int status = 200;
  bool fail = false;
  tr064::TransportError send(const tr064::HttpRequest&, tr064::HttpResponse& r) override {
    if (fail) return tr064::TransportError::Timeout;
    r.status = status;
    r.headers = {{"Content-Type", "text/xml"}};
    r.body = std::string(100, 'x');
    return tr064::TransportError::None;
  }
};
uint32_t g_fakeMs = 0;
uint32_t fakeNow() { return g_fakeMs += 7; }
}  // namespace

void testCountingTransport() {
  FakeTransport f;
  tr064::CountingTransport c(f, "192.168.178.1:49000", fakeNow);
  tr064::HttpRequest q;
  q.method = "POST";
  q.path = "/upnp/control/deviceinfo";
  q.body = "<a/>";
  tr064::HttpResponse r;
  CHECK(c.send(q, r) == tr064::TransportError::None);
  f.status = 401;
  CHECK(c.send(q, r) == tr064::TransportError::None);
  f.fail = true;
  CHECK(c.send(q, r) == tr064::TransportError::Timeout);
  const tr064::LoadCounters l = c.read();
  CHECK(l.requests == 3);
  CHECK(l.failures == 1);
  CHECK(l.unauthorized == 1);
  CHECK(l.bytesOut == 3 * tr064::httpSerialize(q, "192.168.178.1:49000").size());
  CHECK(l.bytesIn > 200 && l.bytesIn < 300);  // two replies of 100 B body plus headers
  CHECK(l.totalMs == 21 && l.maxMs == 7);
}

int main(int argc, char** argv) {
  testMd5();
  testDigest();
  testXml();
  testHttp();
  testWanServiceChoice();
  testRateMeter();
  testMood();
  testScale();
  testDiagnose();
  testMoodDns();
  testScreenLinkAndEvents();
  testOutageLog();
  testApHop();
  testUpdateStep();
  testUpdateChime();
  testDslLog();
  testRatings();
  testPingWindowAndDns();
  testHistory();
  testRtcCodec();
  testChime();
  testDeviceKind();
  testTouchWatch();
  testCountingTransport();
  std::printf("unit tests: %d passed, %d failed\n", g_pass, g_fail);

  if (argc >= 3) {
    const int before = g_fail;
    testAgainstMock(argv[1], std::atoi(argv[2]));
    std::printf("mock tests: %s\n", g_fail == before ? "passed" : "FAILED");
  }
  return g_fail == 0 ? 0 : 1;
}
