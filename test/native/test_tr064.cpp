// Unit tests for the TR-064 library. Plain C++, no framework, no hardware, no network.
// Build and run: make test-unit (from the repo root).
#include <cstdio>
#include <functional>
#include <string>

#include "tr064.h"

using namespace tr064;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    if (cond) {                                                         \
      ++g_pass;                                                         \
    } else {                                                            \
      ++g_fail;                                                         \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
    }                                                                   \
  } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))

// ---------- MD5 ----------
static void testMd5() {
  CHECK_EQ(md5Hex(""), "d41d8cd98f00b204e9800998ecf8427e");
  CHECK_EQ(md5Hex("abc"), "900150983cd24fb0d6963f7d28e17f72");
  CHECK_EQ(md5Hex("The quick brown fox jumps over the lazy dog"), "9e107d9d372bb6826bd81d3542a419d6");
  CHECK_EQ(md5Hex(std::string(1000000, 'a')), "7707d6ae4e027c70eea2a935c2296f21");
  // 56..64 byte boundary
  CHECK_EQ(md5Hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890"),
           "57edf4a22be3c955ac49da2e2107b67a");
}

// ---------- Digest ----------
static void testDigest() {
  // RFC 2617 section 3.5 example.
  DigestChallenge c = parseDigestChallenge(
      "Digest realm=\"testrealm@host.com\", qop=\"auth,auth-int\", "
      "nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"");
  CHECK(c.valid);
  CHECK(digestSupported(c));
  CHECK_EQ(c.realm, "testrealm@host.com");
  CHECK_EQ(c.opaque, "5ccc069c403ebaf9f0171e9517f40e41");
  CHECK_EQ(digestResponse(c, "Mufasa", "Circle Of Life", "GET", "/dir/index.html", "00000001",
                          "0a4f113b", true),
           "6629fae49393a05397450978507c4ef1");
  std::string h = buildDigestAuthorization(c, "Mufasa", "Circle Of Life", "GET", "/dir/index.html",
                                           1, "0a4f113b");
  CHECK(h.find("response=\"6629fae49393a05397450978507c4ef1\"") != std::string::npos);
  CHECK(h.find("nc=00000001") != std::string::npos);
  CHECK(h.find("qop=auth,") != std::string::npos);

  DigestChallenge s = parseDigestChallenge("Digest realm=\"x\", nonce=\"n\", stale=TRUE, algorithm=MD5");
  CHECK(s.stale);
  CHECK(digestSupported(s));
  CHECK(!digestSupported(parseDigestChallenge("Digest realm=\"x\", nonce=\"n\", algorithm=SHA-256")));
  CHECK(!parseDigestChallenge("Basic realm=\"x\"").valid);
}

// ---------- HTTP ----------
static void testHttp() {
  HttpResponse r;
  CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-A: b\r\n\r\nhello", r));
  CHECK_EQ(r.status, 200);
  CHECK_EQ(r.body, "hello");
  CHECK_EQ(r.header("x-a"), "b");
  CHECK(!parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nhello", r));  // short
  CHECK(parseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n", r));
  CHECK_EQ(r.body, "hello world");
  CHECK(parseHttpResponse("HTTP/1.0 503 Busy\r\n\r\nlater", r));
  CHECK_EQ(r.status, 503);
  CHECK_EQ(r.body, "later");
  CHECK(!parseHttpResponse("garbage", r));
  CHECK(!httpResponseComplete("HTTP/1.1 200 OK\r\n\r\nno length"));
  CHECK(httpResponseComplete("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"));

  HttpRequest q;
  q.path = "/upnp/control/x";
  q.body = "abc";
  std::string s = buildHttpRequest(q, "192.0.2.1", 49000);
  CHECK(s.find("POST /upnp/control/x HTTP/1.1\r\n") == 0);
  CHECK(s.find("Host: 192.0.2.1:49000\r\n") != std::string::npos);
  CHECK(s.find("Content-Length: 3\r\n") != std::string::npos);
  CHECK(s.find("\r\n\r\nabc") != std::string::npos);
}

// ---------- SOAP / XML ----------
static const char* kDesc =
    "<?xml version=\"1.0\"?><root xmlns=\"urn:dslforum-org:device-1-0\"><device>"
    "<deviceType>urn:dslforum-org:device:InternetGatewayDevice:1</deviceType>"
    "<friendlyName>Example Box</friendlyName><modelName>Example 1000</modelName>"
    "<serviceList><service><serviceType>urn:dslforum-org:service:DeviceInfo:1</serviceType>"
    "<serviceId>urn:DeviceInfo-com:serviceId:DeviceInfo1</serviceId>"
    "<controlURL>/upnp/control/deviceinfo</controlURL><eventSubURL>/x</eventSubURL>"
    "<SCPDURL>/deviceinfoSCPD.xml</SCPDURL></service></serviceList>"
    "<deviceList><device><serviceList><service>"
    "<serviceType>urn:dslforum-org:service:WANCommonInterfaceConfig:1</serviceType>"
    "<controlURL>/upnp/control/wancommonifconfig1</controlURL><SCPDURL>/w.xml</SCPDURL>"
    "</service></serviceList></device></deviceList></device></root>";

static void testSoap() {
  std::string env = buildSoapEnvelope("urn:x:service:Y:1", "Do", {{"NewA", "a<b&c"}});
  CHECK(env.find("<u:Do xmlns:u=\"urn:x:service:Y:1\"><NewA>a&lt;b&amp;c</NewA></u:Do>") != std::string::npos);
  CHECK_EQ(soapActionHeader("urn:x:service:Y:1", "Do"), "\"urn:x:service:Y:1#Do\"");

  const char* resp =
      "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
      "<s:Body><u:GetInfoResponse xmlns:u=\"urn:dslforum-org:service:DeviceInfo:1\">"
      "<NewModelName>Example &amp; Co</NewModelName>\n<NewEmpty/><NewUpTime>42</NewUpTime>"
      "</u:GetInfoResponse></s:Body></s:Envelope>";
  Values v;
  CHECK(parseSoapResponse(resp, "GetInfo", v));
  CHECK_EQ(v["NewModelName"], "Example & Co");
  CHECK_EQ(v["NewUpTime"], "42");
  CHECK(v.count("NewEmpty") == 1);
  CHECK(!parseSoapResponse(resp, "Other", v));

  const char* fault =
      "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><s:Fault>"
      "<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>"
      "<UPnPError xmlns=\"urn:dslforum-org:control-1-0\"><errorCode>401</errorCode>"
      "<errorDescription>Invalid Action</errorDescription></UPnPError></detail></s:Fault>"
      "</s:Body></s:Envelope>";
  int code = 0;
  std::string desc;
  CHECK(parseSoapFault(fault, code, desc));
  CHECK_EQ(code, 401);
  CHECK_EQ(desc, "Invalid Action");
  CHECK(!parseSoapFault(resp, code, desc));

  CHECK_EQ(xmlUnescape("&#65;&#x42;&lt;"), "AB<");

  DeviceDescription d;
  CHECK(parseDeviceDescription(kDesc, d));
  CHECK_EQ(d.modelName, "Example 1000");
  CHECK_EQ(d.services.size(), 2u);
  const ServiceEntry* w = d.find("urn:dslforum-org:service:WANCommonInterfaceConfig:1");
  CHECK(w && w->controlURL == "/upnp/control/wancommonifconfig1");
  CHECK(d.find("urn:dslforum-org:service:Nope:1") == nullptr);

  auto l = parseUintList("10, 20,,30");
  CHECK_EQ(l.size(), 3u);
  CHECK(l.size() == 3 && l[2] == 30);
}

// ---------- Client with a fake router ----------
// A tiny in-process router: answers the description and GetInfo, requires digest auth.
struct FakeRouter : Transport {
  std::string user = "u", pass = "p", realm = "Example", nonce = "N1";
  int requests = 0;
  NetResult net = NetResult::Ok;
  int forceStatus = 0;        // e.g. 503
  bool rotateNonce = false;   // answer the next authed request with stale=true
  std::function<void(const std::string&)> onRequest;

  static std::string reply(int code, const std::string& extra, const std::string& body) {
    return "HTTP/1.1 " + std::to_string(code) + " X\r\n" + extra +
           "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  }

  NetResult exchange(const std::string&, uint16_t, const std::string& req, std::string& raw,
                     uint32_t) override {
    ++requests;
    if (onRequest) onRequest(req);
    if (net != NetResult::Ok) return net;
    if (forceStatus) {
      raw = reply(forceStatus, "", "");
      return NetResult::Ok;
    }
    if (req.rfind("GET /tr64desc.xml", 0) == 0) {
      raw = reply(200, "", kDesc);
      return NetResult::Ok;
    }
    std::string challenge = "WWW-Authenticate: Digest realm=\"" + realm + "\", nonce=\"" + nonce +
                            "\", algorithm=MD5, qop=\"auth\"\r\n";
    size_t a = req.find("Authorization: ");
    if (a == std::string::npos) {
      raw = reply(401, challenge, "");
      return NetResult::Ok;
    }
    std::string auth = req.substr(a + 15, req.find("\r\n", a) - a - 15);
    auto field = [&](const std::string& k) {
      size_t i = auth.find(k + "=");
      if (i == std::string::npos) return std::string();
      i += k.size() + 1;
      if (auth[i] == '"') {
        ++i;
        return auth.substr(i, auth.find('"', i) - i);
      }
      return auth.substr(i, auth.find(',', i) - i);
    };
    if (rotateNonce) {
      rotateNonce = false;
      nonce = "N2";
      raw = reply(401, "WWW-Authenticate: Digest realm=\"" + realm + "\", nonce=\"" + nonce +
                           "\", stale=true, qop=\"auth\"\r\n", "");
      return NetResult::Ok;
    }
    DigestChallenge c;
    c.realm = realm;
    c.nonce = nonce;
    std::string expect = digestResponse(c, user, pass, "POST", field("uri"), field("nc"),
                                        field("cnonce"), true);
    if (field("nonce") != nonce || field("response") != expect) {
      raw = reply(401, challenge, "");
      return NetResult::Ok;
    }
    if (req.find("#GetInfo\"") != std::string::npos) {
      raw = reply(200, "",
                  "<s:Envelope><s:Body><u:GetInfoResponse><NewModelName>Example 1000</NewModelName>"
                  "<NewSoftwareVersion>1.2.3</NewSoftwareVersion><NewUpTime>3600</NewUpTime>"
                  "</u:GetInfoResponse></s:Body></s:Envelope>");
    } else {
      raw = reply(500, "",
                  "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>401</errorCode>"
                  "<errorDescription>Invalid Action</errorDescription></UPnPError></detail>"
                  "</s:Fault></s:Body></s:Envelope>");
    }
    return NetResult::Ok;
  }
};

static Config cfg(const std::string& user, const std::string& pass) {
  Config c;
  c.host = "192.0.2.1";
  c.user = user;
  c.password = pass;
  return c;
}

static void testClient() {
  {
    FakeRouter r;
    Client c(r, cfg("u", "p"), [] { return std::string("cafe"); });
    DeviceInfo info;
    CallResult res = getDeviceInfo(c, info);
    CHECK(res.ok());
    CHECK_EQ(info.model, "Example 1000");
    CHECK_EQ(info.uptimeS, 3600u);
    CHECK_EQ(r.requests, 3);  // desc, unauth POST -> 401, authed POST
    // Second call reuses the nonce: one request, nc increments.
    std::string seen;
    r.onRequest = [&](const std::string& q) { seen = q; };
    CHECK(getDeviceInfo(c, info).ok());
    CHECK_EQ(r.requests, 4);
    CHECK(seen.find("nc=00000002") != std::string::npos);
    // Stale nonce: router rotates it, client retries once and succeeds.
    r.rotateNonce = true;
    CHECK(getDeviceInfo(c, info).ok());
    CHECK_EQ(r.requests, 6);
    // Unknown action -> SOAP fault 401 (Invalid Action).
    CallResult f = c.call("urn:dslforum-org:service:DeviceInfo:1", "Nope");
    CHECK(f.status == Status::SoapFault);
    CHECK_EQ(f.faultCode, 401);
    // Service the router does not list.
    CHECK(c.call("urn:dslforum-org:service:Hosts:1", "GetHostNumberOfEntries").status ==
          Status::NotSupported);
  }
  {
    FakeRouter r;
    Client c(r, cfg("u", "wrong"));
    DeviceInfo info;
    CallResult res = getDeviceInfo(c, info);
    CHECK(res.status == Status::AuthFailed);
    CHECK(r.requests <= 3);  // gives up, no endless retry loop
  }
  {
    FakeRouter r;
    Client c(r, cfg("", ""));
    DeviceInfo info;
    CHECK(getDeviceInfo(c, info).status == Status::AuthFailed);  // no user configured
  }
  {
    FakeRouter r;
    r.net = NetResult::ConnectFailed;
    Client c(r, cfg("u", "p"));
    CHECK(c.discover() == Status::Unreachable);
    r.net = NetResult::Timeout;
    CHECK(c.discover() == Status::Timeout);
    r.net = NetResult::Ok;
    r.forceStatus = 503;
    CHECK(c.discover() == Status::HttpError);
  }
}

// ---------- Rates ----------
static void testRate() {
  RateMeter m(10e9);
  double bps = -1;
  CHECK(!m.sample(1000, 0, bps));                // first sample only primes
  CHECK(m.sample(1000 + 125000, 1000, bps));     // 125 kB in 1 s = 1 Mbit/s
  CHECK(bps > 0.999e6 && bps < 1.001e6);
  CHECK(m.sample(0xFFFFFF00u, 2000, bps) == false);  // implausible jump (~34 Gbit/s) -> dropped
  CHECK(m.sample(0x00000100u, 3000, bps));       // wrap: 512 bytes in 1 s
  CHECK(bps > 4095 && bps < 4097);
  CHECK(!m.sample(50, 4000, bps));               // counter dropped from low value: reset
  CHECK(m.sample(50 + 1250000, 5000, bps));      // 10 Mbit/s
  CHECK(bps > 9.99e6 && bps < 10.01e6);
  RateMeter w;
  CHECK(!w.sample(0, 0xFFFFFC18u, bps));         // millis() about to wrap
  CHECK(w.sample(125000, 0x000003E8u, bps));     // 2 s later, 0.5 Mbit/s
  CHECK(bps > 0.499e6 && bps < 0.501e6);
}

int main() {
  testMd5();
  testDigest();
  testHttp();
  testSoap();
  testClient();
  testRate();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
