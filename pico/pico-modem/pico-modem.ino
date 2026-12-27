/* A Wi-Fi modem on a Raspberry Pi Pico W, for THEA1200 or any computer with USB.
   It appears as a USB serial port (/dev/ttyACM0 on Linux) and takes modem commands:

     ATW"network,password"   join a Wi-Fi network and remember it
     ATDT"host:port"         call a bulletin board or telnet service (quotes optional, port 23 if left out)
     ATD"host:port"          the same with nothing changed in the data
     +++ (wait) ATH          hang up        ATO  back to the call
     AT+PING"host"           four pings, with times
     AT+SPEED=960            most characters a second sent to the Amiga (960 = 9600 baud), remembered
     AT+TEST=960,16          sends 2048 numbered groups (Aaaa, Aaab...) between < and >, at that speed
                             and in USB packets of that size, to find out what goes missing and how
     ATI  about, how long it has run, why it last started
     ATE0 / ATE1  echo off / on        ATZ  reset

   In internet mode Skywave, the web browser for the Amiga, gets its pages from port 7800: see pocket.h.
   In internet mode the Amiga finds a settings page at http://10.77.0.1: see web.h.

   Core: earlephilhower/arduino-pico, board rpipicow, with a small file system for the Wi-Fi details. */
#include <WiFi.h>
#include <LittleFS.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/etharp.h>
#include <lwip_wrap.h>
#include <hardware/watchdog.h>
#include <PicoOTA.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "router.h"
#include "web.h"
#include "relay.h"
#include "pocket.h"
#include "update.h"
#include "release.h"
const char VERSION[] = "19, built " __DATE__ " " __TIME__;
String updateNews;
struct Share { String server, share, volume, user, hash; bool write = true; };

const uint32_t GUARD = 1000;            // silence needed around +++
enum { IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240 };

WiFiClient net;
String line, ssid, pass;
bool echo = true, online = false, telnet = false;
int plusses = 0;
uint32_t lastRx = 0;
int tState = 0, tCmd = 0;               // telnet decoder
bool tActive = false;
uint32_t answered[4][8];                // each telnet request is answered once, so two ends cannot loop

/* ---- to the Amiga ----
   THEA1200's emulator opens the port at 115200 whatever the Amiga program chose, and characters
   were lost when we sent that fast. So the speed is set here instead. */
uint32_t cps = 960;
size_t packet = 16;                     // characters in one USB packet
uint32_t paceAt = 0;
void put(const uint8_t *d, size_t n) {
  while (n) {
    size_t c = n > packet ? packet : n;
    while ((int32_t)(micros() - paceAt) < 0) yield();
    paceAt = micros() + c * 1000000ULL / cps;
    // Without DTR the USB library overwrites waiting characters instead of refusing new ones
    for (uint32_t t = millis(); Serial.availableForWrite() < (int)c && millis() - t < 5000;) yield();
    size_t sent = 0;                    // the Amiga may be busy: wait for it up to 5 seconds
    for (uint32_t t = millis(); sent < c && millis() - t < 5000;) sent += Serial.write(d + sent, c - sent);
    Serial.flush();
    d += c; n -= c;
  }
  Serial.flush();
}
void put(const String &s) { put((const uint8_t *)s.c_str(), s.length()); }
void say(const String &s) { put("\r\n" + s + "\r\n"); }

/* ---- Wi-Fi ---- */
void loadWifi() {
  File f = LittleFS.open("/wifi", "r");
  if (!f) return;
  ssid = f.readStringUntil('\n'); pass = f.readStringUntil('\n');
  f.close();
}
extern bool slip;
void slipLoop();
void pump();
bool joinWifi(uint32_t wait) {
  if (!ssid.length()) return false;
  WiFi.disconnect();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("zorrozero-pico");
  WiFi.beginNoBlock(ssid.c_str(), pass.length() ? pass.c_str() : nullptr);
  for (uint32_t t = millis(); millis() - t < wait && WiFi.status() != WL_CONNECTED;) { if (slip) slipLoop(); else delay(50); }    // the settings page keeps working
  WiFi.noLowPowerMode();                // answers come at once instead of up to 0.1 s later
  return WiFi.status() == WL_CONNECTED;
}

/* ---- calls ---- */
void hangup() { net.stop(); online = false; }

void connected() {
  plusses = 0; lastRx = millis(); online = true;
  say("CONNECT " + String(cps * 10));
}

String unquote(String s) {
  s.trim();
  if (s.startsWith("\"")) s = s.substring(1);
  if (s.endsWith("\"")) s.remove(s.length() - 1);
  return s;
}

void dial(String to, bool isTelnet) {
  hangup();
  to = unquote(to);
  int colon = to.lastIndexOf(':'), port = 23;
  if (colon >= 0) { port = to.substring(colon + 1).toInt(); to = to.substring(0, colon); }
  if (WiFi.status() != WL_CONNECTED) joinWifi(15000);
  net.setTimeout(15000);
  if (!to.length() || port < 1 || port > 65535 || WiFi.status() != WL_CONNECTED || !net.connect(to.c_str(), port)) {
    net.stop();
    say("NO CARRIER");
    return;
  }
  net.setNoDelay(true);
  telnet = isTelnet; tState = 0; tActive = false;
  memset(answered, 0, sizeof(answered));
  connected();
}

void command(String s);

/* ---- internet mode: the Amiga has its own IP stack (AmiTCP) and sends packets by SLIP ----
   It starts by itself at the first SLIP byte, and ends when a terminal program says AT. */
extern struct netif *__getCYW43Netif();
bool slip = false;
SlipIn slipIn;
SlipOut<16384> slipOut;
netif_input_fn wifiInput = nullptr;

void packetToNet(uint8_t *d, int n) {
  struct netif *nif = __getCYW43Netif();
  if (!nif) return;
  struct pbuf *p = pbuf_alloc(PBUF_LINK, n, PBUF_RAM);
  if (!p) return;                       // full: TCP will send it again
  pbuf_take(p, d, n);
  ip4_addr_t to;
  memcpy(&to, d + 16, 4);
  nif->output(nif, p, &to);             // finds the neighbour or the home router by itself
  pbuf_free(p);
}
void packetToAmiga(uint8_t *d, int n) { LWIPMutex m; slipOut.add(d, n); }      // the Wi-Fi interrupts us, and has packets for the same queue
uint32_t clockMs() { return millis(); }
Router router(packetToNet, packetToAmiga, clockMs);
std::string page(const std::string &method, const std::string &path, const std::string &head, const std::string &body);
uint32_t randomNumber() { return rp2040.hwrand32(); }
Web web(packetToAmiga, page, clockMs, randomNumber);
void packetToWeb(uint8_t *d, int heading, int n) { web.packet(d, heading, n); }

/* Every packet from the Wi-Fi comes past here first. The Amiga's go into the queue. */
err_t wifiHook(struct pbuf *p, struct netif *nif) {
  static uint8_t b[1520];
  if (slip && p->tot_len > 34 && p->tot_len <= sizeof(b) + 14) {
    uint8_t h[34];
    pbuf_copy_partial(p, h, 34, 0);
    if (h[12] == 8 && h[13] == 0 && !memcmp(h + 30, router.me, 4)) {
      int n = pbuf_copy_partial(p, b, sizeof b, 14);
      if (router.fromNet(b, n)) { pbuf_free(p); return ERR_OK; }
    }
  }
  return wifiInput(p, nif);
}

void slipSetup() {                      // again every second: the Wi-Fi may have come back with a new address
  LWIPMutex m;
  struct netif *nif = __getCYW43Netif();
  if (!nif) return;
  if (nif->input != wifiHook) { wifiInput = nif->input; nif->input = wifiHook; }
  uint32_t a = WiFi.status() == WL_CONNECTED ? (uint32_t)WiFi.localIP() : 0, d = WiFi.dnsIP();
  memcpy(router.me, &a, 4); memcpy(router.dns, &d, 4);
}

void slipStart() {
  router.turn = rp2040.hwrand32(); router.toSelf = packetToWeb;
  { LWIPMutex m; slipOut.clear(); slip = true; }
  slipIn.len = 0; slipIn.esc = slipIn.bad = false;
  slipSetup();
}

void slipLoop() {
  static uint32_t check = 0;
  if (millis() - check > 1000) { check = millis(); slipSetup(); }
  { LWIPMutex m; web.tick(); }
  for (int i = 0; i < 512 && Serial.available(); i++) {
    int c = Serial.read();
    if (c < 0) break;
    int n = slipIn.add(c);
    if (n) { LWIPMutex m; router.fromAmiga(slipIn.buf, n); continue; }
    // a packet starts with 0x45, so this can only be somebody typing
    if (c == 13 && slipIn.len >= 3 && slipIn.len < 250) {
      String l;
      for (int k = 0; k < slipIn.len - 1; k++) l += (char)slipIn.buf[k];
      String u = l; u.toUpperCase();
      int at = u.lastIndexOf("AT");
      if (slipIn.buf[0] != 0x45 && at >= 0) { slip = false; line = ""; command(l.substring(at)); return; }
    }
  }
  pump();
}
void pump() {                           // a little to the Amiga, if its turn has come; also from inside the long sums of a picture
  // Never wait here: if both ends waited for each other, nothing would move
  if ((int32_t)(micros() - paceAt) >= 0 && !slipOut.empty() && Serial.availableForWrite() >= 64) {
    uint8_t b[64];
    int n = slipOut.take(b, 64);
    paceAt = micros() + n * 1000000ULL / cps;
    Serial.write(b, n);
    Serial.flush();
  }
}

/* ---- extras ---- */
/* The library says it found the name even when it did not, and gives 255.255.255.255 */
bool find(const String &host, IPAddress &ip) {
  return WiFi.hostByName(host.c_str(), ip, 8000) && ip != IPAddress(255, 255, 255, 255) && ip != IPAddress(0, 0, 0, 0);
}

void ping(String host) {
  host = unquote(host);
  if (WiFi.status() != WL_CONNECTED) joinWifi(15000);
  IPAddress ip;
  if (!host.length() || WiFi.status() != WL_CONNECTED || !find(host, ip)) { say("Cannot find " + host); say("ERROR"); return; }
  put("\r\nPinging " + host + " (" + ip.toString() + ")\r\n");
  int good = 0, total = 0;
  WiFi.setTimeout(2000);
  for (int i = 1; i <= 4; i++) {
    uint32_t t = millis();
    int ttl = WiFi.ping(ip);                      /* gives the TTL, not the time, so time it here */
    int ms = millis() - t;
    if (ttl > 0) { good++; total += ms; put("  " + String(i) + ": " + String(ms) + " ms\r\n"); }
    else put("  " + String(i) + ": no answer\r\n");
    while (i < 4 && millis() - t < 700) delay(5);
  }
  WiFi.setTimeout(15000);
  put("  " + String(good) + " of 4 answered" + (good ? ", average " + String(total / good) + " ms" : String("")));
  say("OK");
}

void test(uint32_t at, size_t size) {
  uint32_t was = cps;
  cps = at; packet = size;
  put("\r\n<");
  static uint8_t b[256];
  for (int i = 0; i < 2048; i += 64) {
    for (int k = 0; k < 64; k++) {
      int v = i + k;
      b[k * 4 + 3] = 'a' + v % 26; v /= 26;
      b[k * 4 + 2] = 'a' + v % 26; v /= 26;
      b[k * 4 + 1] = 'a' + v; b[k * 4] = 'A';
    }
    put(b, sizeof b);
  }
  put(">");
  cps = was; packet = 16;
  say("OK");
}

bool setSpeed(uint32_t v) {
  if (v < 30 || v > 11520) return false;
  cps = v;
  File f = LittleFS.open("/speed", "w");
  bool ok = f && f.print(String(v) + "\n") > 0;
  f.close();
  return ok;
}

/* ---- commands ---- */
/* ---- black box: why did it last start, and how long did it run before that? ----
   The scratch registers survive a software restart and are lost with the power. */
const uint32_t MARK = 0x5A5A2026;
String started;
String span(uint32_t s) { return s < 120 ? String(s) + " s" : s < 7200 ? String(s / 60) + " min" : String(s / 3600) + " h " + String(s / 60 % 60) + " min"; }
uint32_t upSeconds() { return time_us_64() / 1000000; }
void readBlackBox() {
  auto why = rp2040.getResetReason();
  started = why == RP2040::PWRON_RESET ? "power came on, or dipped" : why == RP2040::RUN_PIN_RESET ? "reset pin"
          : why == RP2040::SOFT_RESET ? "software restart" : why == RP2040::WDT_RESET ? "watchdog" : "unknown (" + String((int)why) + ")";
  if (watchdog_hw->scratch[0] == MARK) started += ", after running " + span(watchdog_hw->scratch[1]);
  watchdog_hw->scratch[1] = 0; watchdog_hw->scratch[0] = MARK;
}

void command(String s) {
  s.trim();
  if (!s.length()) return;
  String up = s; up.toUpperCase();
  int at = up.indexOf("AT");              // skip anything left over in front of the command
  if (at < 0) { say("ERROR"); return; }
  s = s.substring(at); up = up.substring(at);
  s = s.substring(2); s.trim(); up = up.substring(2); up.trim();
  if (up.startsWith("D")) {
    bool t = up.startsWith("DT") || up.startsWith("DP");
    dial(s.substring(t ? 2 : 1), up.startsWith("DT"));
    return;
  }
  if (up.startsWith("+PING")) { ping(s.substring(5)); return; }
  if (up.startsWith("+TEST=")) {
    long v = s.substring(6).toInt();
    int comma = s.indexOf(','), size = comma > 0 ? s.substring(comma + 1).toInt() : 16;
    if (v < 30 || v > 11520 || size < 1 || size > 64) say("ERROR"); else test(v, size);
    return;
  }
  if (up.startsWith("+SPEED=")) { say(setSpeed(s.substring(7).toInt()) ? "OK" : "ERROR"); return; }
  if (up.startsWith("W\"")) {
    String v = unquote(s.substring(1));
    int comma = v.indexOf(',');
    ssid = comma < 0 ? v : v.substring(0, comma);
    pass = comma < 0 ? "" : v.substring(comma + 1);
    if (!joinWifi(25000)) { loadWifi(); say("ERROR"); return; }      // not saved unless it worked
    File f = LittleFS.open("/wifi", "w");
    bool ok = f && f.print(ssid + "\n" + pass + "\n") > 0;
    f.close();
    say(ok ? "OK" : "ERROR");
    return;
  }
  if (up.startsWith("O")) {
    if (net.connected()) connected(); else say("NO CARRIER");
    return;
  }
  if (up.startsWith("H")) hangup();
  else if (up.startsWith("Z")) { hangup(); echo = true; }
  else if (up.startsWith("I"))
    say("ZorroZero Pico modem\r\nWi-Fi: " + (WiFi.status() == WL_CONNECTED ? "connected, " + WiFi.localIP().toString() : String("not connected")) + "\r\nSpeed: " + String(cps * 10)
        + "\r\nPackets: " + String(router.out) + " out, " + String(router.in) + " in, " + String(router.bad) + " damaged, " + String(slipOut.refused) + " refused"
        + "\r\nRunning: " + span(upSeconds()) + "\r\nLast start: " + started + "\r\nProgram: " + VERSION + updateNews);
  if (up.indexOf("E0") >= 0) echo = false;
  else if (up.indexOf("E1") >= 0) echo = true;
  say("OK");                            // unknown settings are accepted: terminals send long start strings
}

/* ---- a new program over the cable ----
   /new.gz = arrived now, /good.gz = the last one that proved itself, /trial = how often the new one was started without
   proving itself. After three such starts the good one is put back. It has proved itself when the Amiga has talked to
   it, or after a minute. The core's own small loader does the copying, and starts again if the power fails meanwhile. */
bool storeClear() { LittleFS.remove("/new.gz"); File f = LittleFS.open("/new.gz", "w"); bool ok = f; f.close(); return ok; }
bool storeAdd(const uint8_t *d, size_t n) { File f = LittleFS.open("/new.gz", "a"); bool ok = f && f.write(d, n) == n; f.close(); return ok; }
size_t storeRead(uint32_t at, uint8_t *d, size_t n) { File f = LittleFS.open("/new.gz", "r"); if (!f || !f.seek(at)) return 0; size_t g = f.read(d, n); f.close(); return g; }
NewProgram update({ storeClear, storeAdd, storeRead });
bool onTrial = false;
uint32_t restartAt = 0;
bool writeSmall(const char *name, const String &t) { File f = LittleFS.open(name, "w"); bool ok = f && f.print(t) == t.length(); f.close(); return ok; }
bool install(const char *file) {
  picoOTA.begin();
  return picoOTA.addFile(file) && picoOTA.commit();
}
void checkTrial() {                       // first thing at every start
  File f = LittleFS.open("/trial", "r");
  if (!f) return;
  int n = f.readStringUntil('\n').toInt(); f.close();
  if (n >= 3) {
    LittleFS.remove("/trial"); LittleFS.remove("/new.gz");
    if (LittleFS.exists("/good.gz") && writeSmall("/back", "1") && install("/good.gz")) rp2040.reboot();
    return;
  }
  onTrial = writeSmall("/trial", String(n + 1) + "\n");
}
void provedGood() {
  onTrial = false;
  if (LittleFS.exists("/new.gz")) LittleFS.rename("/new.gz", "/good.gz");
  LittleFS.remove("/trial");
}
bool startNew() {
  if (!writeSmall("/trial", "0\n") || !install("/new.gz")) { LittleFS.remove("/trial"); return false; }
  restartAt = millis() | 1;
  return true;
}
enum { HUB_IDLE, HUB_CHECK, HUB_GET };
int hubJob = HUB_IDLE;                    // done from loop(), after the page has gone out
std::string updatePage(const std::string &path, const std::string &body) {
  const std::string top = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n";
  if (path == "/update/version") return top + "OK " + VERSION + "\n";
  if (restartAt && path != "/update/end") return top + "NO it is restarting\n";
  if (path == "/update/begin") {
    if (hubJob) return top + "NO it is busy with GitHub\n";
    if (onTrial) provedGood();            // being asked for this proves it. Later, it would take the half-sent file for the good one
    return top + update.begin(body);
  }
  if (path.compare(0, 13, "/update/data/") == 0) return top + update.data(path.substr(13), body);
  if (path == "/update/end") {
    if (restartAt) return top + "OK restarting\n";       // asked twice: the answer got lost
    std::string e = update.check();
    if (!e.empty()) return top + e;
    return top + (startNew() ? "OK restarting\n" : "NO it could not be installed\n");
  }
  return "HTTP/1.0 404 Not found\r\n\r\n";
}
/* Version 1 had a file system of 64 KB, at the end of what is ours now. Its files are taken over, once. */
void fromVersion1() {
  if (LittleFS.exists("/wifi")) return;
  FS old = FS(FSImplPtr(new littlefs_impl::LittleFSImpl((uint8_t *)0x101EF000, 0x10000, 256, 4096, 16)));
  LittleFSConfig c; c.setAutoFormat(false); old.setConfig(c);
  if (!old.begin()) return;
  const char *name[] = { "/wifi", "/share", "/speed" }; String text[3];
  for (int i = 0; i < 3; i++) { File f = old.open(name[i], "r"); if (f) { text[i] = f.readString(); f.close(); } }
  old.end();                              // all read before anything is written: the new files may land on the old ones
  for (int i = 1; i < 4; i++) if (text[i % 3].length()) writeSmall(name[i % 3], text[i % 3]);       // the Wi-Fi last: it marks the end
}

/* ---- the secure web for an old browser (relay.h): the browser has http://10.77.0.1 as its proxy ----
   The certificates of the websites are not checked: this is for reading, not for banking. */
size_t leastFree = 1000000;               // the least memory that was free: shown on the settings page
struct SiteNet : Relay::Net {
  enum { KNOWN = 6 };
  WiFiClient *c = nullptr;
  BearSSL::Session keys[KNOWN]; String keyOf[KNOWN]; bool full[KNOWN] = {}; int turn = 0;         // a site we were at lately connects much faster
  bool open(const std::string &host, int port, bool tls) override {
    close(); why.clear(); held.clear();
    if (WiFi.status() != WL_CONNECTED) { why = "The Pico is not on the Wi-Fi."; return false; }
    if (tls) {
      if (rp2040.getFreeHeap() < 42000) { why = "The Pico has too little memory free. Restart it."; return false; }
      int k = 0; while (k < KNOWN && keyOf[k] != host.c_str()) k++;
      if (k == KNOWN) { k = turn; turn = (turn + 1) % KNOWN; keyOf[k] = host.c_str(); keys[k] = BearSSL::Session(); full[k] = false; }
      for (;;) {                              // most sites agree to send small pieces: that needs 4 KB here, and not 16
        WiFiClientSecure *s = new WiFiClientSecure; s->setInsecure(); s->setSession(&keys[k]); if (!full[k]) s->setBufferSizes(4096, 512); c = s; c->setTimeout(10000);
        const bool ok = c->connect(host.c_str(), port); if (full[k] || (ok && s->getMFLNStatus()) || (!ok && !s->getLastSSLError())) return ok;
        c->stop(); delete c; c = nullptr; full[k] = true;
      }
    } else c = new WiFiClient;
    c->setTimeout(10000);
    return c->connect(host.c_str(), port);
  }
  int read(uint8_t *d, int n) override { memory(); int a = c->available(); return a > 0 ? max(0, c->read(d, min(a, n))) : c->connected() ? 0 : -1; }
  bool write(const std::string &d) override { return c->write((const uint8_t *)d.data(), d.size()) == d.size(); }
  size_t memory() override { size_t m = rp2040.getFreeHeap(); if (m < leastFree) leastFree = m; return m; }
  void close() override { held.clear(); if (c) { memory(); c->stop(); delete c; c = nullptr; } }
} siteNet;
Relay relay(siteNet, web, [] { return (uint32_t)millis(); });
bool askRelay(uint32_t id, const std::string &method, const std::string &url, const std::string &head, const std::string &body) { return relay.ask(id, method, url, head, body); }

/* ---- pages for Skywave, the browser on the Amiga (pocket.h) ---- */
Pocket pocket(siteNet, web, [] { return (uint32_t)millis(); });

/* ---- a new program from GitHub: only when asked for, and only with our signature on it (release.h) ----
   The signature is what we trust, so the certificates of the servers are not checked: they change, and need the date. */
const char HUB[] = "https://github.com/dylan7474/zorrozero/releases/latest/download/";
const char SIGNER[] = R"(-----BEGIN PUBLIC KEY-----
MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAjbQBqM+/xQHj6wu0TAEH
KbCwUYs3Fm6xcJZJ7GM6spyr4Pd15N8BLL1UXXW1p1VUJGdy0PjXUjZsMLaTyKlu
UtY45BsA3ATGbRRor9VZjd5CCJJ8by5bpU+2vwaITs7EUxRnCqFUso/4D2WsNeFS
su1X9BIzZ+1bDuO5obwk8D5rGfNEYXhbycSpTHiIgwI4L5u0Va3P2GGKfglB/I4+
+igqfS9lVvq1rpCGNwc8WLBUDi/1V0CSfRXGDskikLx/HwwM44V6MFKI/bWmsvZS
8HkNPX3UwCvlfygvmvoa+IqOk7OpyOkoiVzY2vFaSDdVI6un43GbuZkNiIBEpczR
VwIDAQAB
-----END PUBLIC KEY-----
)";
String hubNews;
Release offer;
uint32_t hubAt = 0, hubGot = 0;
void hubStart(int job) { hubJob = job; hubAt = millis(); hubGot = 0; hubNews = ""; }
String fetch(const char *name, uint32_t most, std::function<bool(const uint8_t *, size_t)> take) {
  static uint8_t b[1024];
  if (WiFi.status() != WL_CONNECTED) return "The Pico is not on the Wi-Fi.";
  if (rp2040.getFreeHeap() < 60000) return "There is too little memory free. Restart the Pico and try again.";
  WiFiClientSecure tls; HTTPClient http;
  tls.setInsecure(); tls.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS); http.setTimeout(15000); http.setReuse(false); http.setUserAgent("zorrozero-pico");
  if (!http.begin(tls, String(HUB) + name)) return "GitHub could not be reached.";
  int code = http.GET();
  if (code == 404) { http.end(); return "There is no release for this Pico on GitHub yet."; }
  if (code != 200) { http.end(); return "GitHub did not answer as it should (" + String(code) + ")."; }
  int all = http.getSize();
  if (all <= 0 || (uint32_t)all > most) { http.end(); return "The file on GitHub has the wrong size."; }
  WiFiClient *in = http.getStreamPtr();
  uint32_t got = 0, last = millis(); bool ok = true;
  while (ok && got < (uint32_t)all && millis() - last < 20000) {
    int n = in->available() ? in->read(b, min(sizeof b, (size_t)(all - got))) : 0;
    if (n > 0) { got += n; last = millis(); ok = take(b, n); }
    else if (!in->connected() && !in->available()) break;
    if (slip) slipLoop(); else delay(1);  // the Amiga goes on working
  }
  http.end();
  return !ok ? "It could not be saved." : got < (uint32_t)all ? "The connection to GitHub stopped half way. Try again." : "";
}
bool signedByUs(const Release &r) {
  BearSSL::PublicKey key(SIGNER); BearSSL::HashSHA256 h; BearSSL::SigningVerifier v(&key);
  h.begin(); h.add(r.line.data(), r.line.size()); h.end();
  return key.isRSA() && v.verify(&h, r.sig.data(), r.sig.size());
}
String hubCheck() {
  std::string t; Release r; offer = Release();
  String e = fetch("latest.txt", 1000, [&](const uint8_t *d, size_t n) { t.append((const char *)d, n); return true; });
  if (e.length()) return e;
  if (!r.read(t)) return "The release on GitHub is not one this Pico understands.";
  if (!signedByUs(r)) return "The release on GitHub does not have the right signature, so it is not used.";
  if (r.version <= atoi(VERSION)) return "This is the newest version.";
  offer = r;
  return "Version " + String(r.version) + " is ready to install.";
}
String hubGet() {
  if (!offer.version) return "Check for updates first.";
  if (onTrial) provedGood();
  Intake into(update, offer.size); BearSSL::HashSHA256 h; h.begin();
  String e = fetch("pico-modem.pup", offer.size, [&](const uint8_t *d, size_t n) { h.add(d, n); hubGot += n; return into.add(d, n); });
  h.end();
  if (e.length()) return into.bad.empty() ? e : "Not installed: " + String(into.bad.c_str() + 3);
  if (memcmp(h.hash(), offer.sha.data(), 32)) return "Not installed: the file is not the one that was signed. Check again.";
  std::string bad = into.end();
  if (!bad.empty()) return "Not installed: " + String(bad.c_str() + 3);
  int v = offer.version; offer = Release();
  return startNew() ? "Version " + String(v) + " is being installed. Wait a minute, then switch the Amiga off and on." : String("It could not be installed.");
}
void hubWork() {
  hubNews = hubJob == HUB_CHECK ? hubCheck() : hubGet();
  hubJob = HUB_IDLE;
}

/* ---- the settings page: http://10.77.0.1 on the Amiga ---- */
String newSsid, newPass, wifiNews;        // tried from loop(), after the page has gone out
bool newWifi = false;
uint32_t newWifiAt = 0;
bool loadShare(Share &s) {
  File f = LittleFS.open("/share", "r");
  if (!f) return false;
  s.server = f.readStringUntil('\n'); s.share = f.readStringUntil('\n'); s.volume = f.readStringUntil('\n');
  s.user = f.readStringUntil('\n'); s.hash = f.readStringUntil('\n'); s.write = f.readStringUntil('\n') == "write";
  f.close();
  return s.hash.length() == 32;
}
/* Only after the new file is complete does it take the old one's place */
bool saveFile(const char *name, const String &text) {
  File f = LittleFS.open("/new", "w");
  bool ok = f && f.print(text) == text.length();
  f.close();
  return ok && LittleFS.rename("/new", name);
}
std::string webText(const String &s) { return html(std::string(s.c_str(), s.length())); }
std::string box(const char *label, const char *name, const String &value, bool secret = false) {
  return std::string("<tr><td>") + label + "<td><input type=" + (secret ? "password" : "text") + " name=" + name + " size=32 maxlength=63 value=\"" + webText(value) + "\">\n";
}
std::string webText2(const char *label, const String &s) { return std::string("\n<tr><td>") + label + "<td>" + webText(s); }
std::string changeSettings(const std::string &path, const std::string &body) {
  auto v = [&](const char *n) { return String(formValue(body, n).c_str()); };
  if (path == "/wifi") {
    std::string n = formValue(body, "ssid"), p = formValue(body, "pass");
    if (n.empty() || !plain(n, 32, true)) return "That network name cannot be right.";
    if (p.empty() && n == ssid.c_str()) return "Nothing was changed: type a password, or another network.";
    if (!p.empty() && (p.size() < 8 || !plain(p, 63, true))) return "A Wi-Fi password has 8 to 63 characters.";
    newSsid = n.c_str(); newPass = p.c_str(); newWifi = true; newWifiAt = millis(); wifiNews = "Trying " + newSsid + " now...";
    return "Trying that network now. Wait half a minute, then open this page again. If it does not work, the old network stays.";
  }
  if (path == "/share") {
    Share old, s;
    bool had = loadShare(old);
    for (const char *n : { "server", "share", "volume", "user" })
      if (formValue(body, n).empty() || !plain(formValue(body, n), 60)) return std::string("Not saved: \"") + n + "\" is empty, or has a space or a quote in it.";
    if (v("volume").indexOf(':') >= 0 || v("volume").indexOf('/') >= 0 || v("volume").length() > 30) return "Not saved: the disk name can only be a simple word.";
    s.server = v("server"); s.share = v("share"); s.volume = v("volume"); s.user = v("user"); s.write = v("write") == "yes";
    while (s.share.startsWith("/")) s.share.remove(0, 1);
    if (!s.share.length()) return "Not saved: which share?";
    std::string p = formValue(body, "pass");
    if (p.empty() && !(had && old.user == s.user && old.server == s.server)) return "Not saved: type the password too.";
    s.hash = p.empty() ? old.hash : String(ntHash(p).c_str());
    return saveFile("/share", s.server + "\n" + s.share + "\n" + s.volume + "\n" + s.user + "\n" + s.hash + "\n" + (s.write ? "write" : "read") + "\n")
      ? "Saved. Now open Phobos drive, in the Internet drawer." : "It could not be saved.";
  }
  if (path == "/forget") { LittleFS.remove("/share"); return LittleFS.exists("/share") ? "It could not be removed." : "The network drive is forgotten."; }
  if (path == "/hub/check" || path == "/hub/install") {
    if (hubJob || restartAt) return "It is busy with that already.";
    if (path == "/hub/install" && !offer.version) return "Check for updates first.";
    hubStart(path == "/hub/check" ? HUB_CHECK : HUB_GET);
    return path == "/hub/check" ? "Asking GitHub. This page looks again by itself." : "Fetching the new version. This page looks again by itself. Leave the Amiga and the Pico on.";
  }
  if (path == "/photos") { relay.small = v("small") == "yes"; relay.simple = v("simple") == "yes"; relay.tall = v("tall") == "yes"; return saveFile("/photos", String(relay.small ? "small\n" : "whole\n") + (relay.simple ? "simple\n" : "whole\n") + (relay.tall ? "tall\n" : "square\n")) ? "Saved." : "It could not be saved."; }
  if (path == "/speed") return setSpeed(v("speed").toInt() / 10) ? "Speed changed." : "That speed cannot be used.";
  return "";
}
std::string page(const std::string &method, const std::string &path, const std::string &head, const std::string &body) {
  static const std::string token = std::to_string(rp2040.hwrand32());     // a form on somebody else's page does not know it
  const std::string top = "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nPragma: no-cache\r\nExpires: Thu, 01 Jan 1970 00:00:00 GMT\r\n\r\n";
  Share s;
  if (path == "/drive") {                 // for the Drive program. No web page can make a browser send this line
    if (Web::field(head, "X-Drive:") != "1") return "HTTP/1.0 403 No\r\n\r\n";
    if (!loadShare(s)) return "HTTP/1.0 404 None\r\n\r\n";
    return std::string("HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n") + (s.server + "/" + s.share + "\n" + s.volume + "\n" + s.user + "\n" + s.hash + "\n" + (s.write ? "write" : "read") + "\n").c_str();
  }
  if (path.compare(0, 8, "/update/") == 0) return Web::field(head, "X-Update:") == "1" ? updatePage(path, body) : "HTTP/1.0 403 No\r\n\r\n";
  std::string news;
  if (method == "POST") {
    news = formValue(body, "token") == token ? changeSettings(path, body) : "That page was too old. Try again from here.";
    if (news.empty()) return "HTTP/1.0 404 Not found\r\n\r\nThere is no such page.";
  } else if (method != "GET" || path != "/") return "HTTP/1.0 404 Not found\r\n\r\nThere is no such page.";
  bool on = WiFi.status() == WL_CONNECTED, had = loadShare(s);
  if (!had) { s = Share(); s.server = "192.168.50.2"; s.share = "Amiga"; s.volume = "Phobos"; s.user = "amiga"; }
  const std::string form = " method=post><input type=hidden name=token value=" + token + "><table>\n";
  std::string o = top + "<html><head><title>Pico settings</title>" + std::string(hubJob ? "<meta http-equiv=refresh content=\"8; url=/\">" : "") + "</head><body><h1>Pico settings</h1>\n";
  if (!news.empty()) o += "<p><b>" + html(news) + "</b>\n<p><a href=\"/\">Back to the settings</a><hr>\n";
  o += "<table>\n<tr><td>Wi-Fi<td>" + (on ? webText("connected to " + ssid + ", address " + WiFi.localIP().toString()) : std::string("<b>not connected</b>"));
  if (wifiNews.length()) o += "\n<tr><td>Last change<td>" + webText(wifiNews);
  o += webText2("Running for", span(upSeconds())) + webText2("Last start", started) + webText2("Program", VERSION + updateNews)
     + webText2("Packets", String(router.out) + " out, " + String(router.in) + " in, " + String(router.bad) + " damaged, " + String(slipOut.refused) + " refused")
     + webText2("Memory free", String(rp2040.getFreeHeap() / 1024) + " KB" + (leastFree < 1000000 ? ", at least " + String(leastFree / 1024) + " KB so far" : ""));
  if (pocket.pages) o += webText2("Skywave", String(pocket.pages) + " pages, the last one " + String(pocket.lastKB) + " KB in " + String(pocket.lastMs / 1000.0, 1) + " s" + (pocket.picsDone ? "; " + String(pocket.picsDone) + " pictures, the last one in " + String(pocket.picMs / 1000.0, 1) + " s" : ""));
  auto times = [](const Pocket::Times &t) { auto s = [](uint32_t ms) { return String(ms / 1000.0, 1); }; uint32_t w = t.work / 1000, k = t.open + w + t.room; return s(t.all) + " s = connecting " + s(t.open) + ", sums " + s(w) + ", cable full " + s(t.room) + ", waiting for the website " + s(t.all > k ? t.all - k : 0); };
  if (pocket.pages) o += webText2("Last page", times(pocket.pageT)); if (pocket.picsDone) o += webText2("Last photo", times(pocket.picT));
  if (relay.photos) o += webText2("Photos made smaller", String(relay.photos));
  if (pocket.picsLost) o += webText2("Photos that failed", String(pocket.picsLost) + ", the last one: " + String(pocket.lostWhy.c_str()));
  o += "</table>\n<h2>Network drive</h2>\n<p>" + std::string(had ? "Saved. Leave the password empty to keep it." : "Nothing is saved yet.")
     + "\n<form action=\"/share\"" + form + box("Server", "server", s.server) + box("Share", "share", s.share) + box("Name on Workbench", "volume", s.volume)
     + box("User", "user", s.user) + box("Password", "pass", "", true) + "<tr><td>Allow writing<td><input type=checkbox name=write value=yes" + (s.write ? " checked" : "")
     + ">\n<tr><td><td><input type=submit value=\"Save the drive\"></table></form>\n";
  if (had) o += "<form action=\"/forget\"" + form + "<tr><td><input type=submit value=\"Forget the drive\"></table></form>\n";
  o += "<h2>Wi-Fi</h2>\n<form action=\"/wifi\"" + form + box("Network", "ssid", ssid) + box("Password", "pass", "", true) + "<tr><td><td><input type=submit value=\"Change the Wi-Fi\"></table></form>\n";
  o += "<h2>Speed</h2>\n<form action=\"/speed\"" + form + "<tr><td>Most bits a second to the Amiga<td><select name=speed>";
  for (int v : { 9600, 19200, 38400, 57600, 115200, 230400, 115200 }) o += "<option" + std::string((uint32_t)v == cps * 10 ? " selected" : "") + ">" + std::to_string(v);
  o += "</select>\n<tr><td><td><input type=submit value=\"Change the speed\"></table></form>\n<h2>AWeb and other browsers</h2>\n<form action=\"/photos\"" + form + "<tr><td>Make photos smaller, so that they come faster<td><input type=checkbox name=small value=yes" + (relay.small ? " checked" : "") + ">\n<tr><td>Make pages simpler: no menus, fewer photos<td><input type=checkbox name=simple value=yes" + (relay.simple ? " checked" : "") + ">\n<tr><td>The screen has tall dots, as a normal Workbench has<td><input type=checkbox name=tall value=yes" + (relay.tall ? " checked" : "") + ">\n<tr><td><td><input type=submit value=\"Save\"></table></form>\n<h2>Updates</h2>\n<p>";
  if (hubJob == HUB_GET && hubGot) o += "Fetching: " + std::to_string(hubGot / 1024) + " of " + std::to_string(offer.size / 1024) + " KB";
  else o += hubJob ? "Asking GitHub..." : hubNews.length() ? webText(hubNews) : "New versions of the Pico's program are on GitHub.";
  if (!hubJob && !restartAt) {
    if (offer.version) o += "\n<form action=\"/hub/install\"" + form + "<tr><td><input type=submit value=\"Install version " + std::to_string(offer.version) + "\"></table></form>";
    o += "\n<form action=\"/hub/check\"" + form + "<tr><td><input type=submit value=\"Check for updates\"></table></form>";
  }
  return o + "\n</body></html>\n";
}
void tryNewWifi() {
  newWifi = false;
  ssid = newSsid; pass = newPass; newPass = "";
  bool ok = joinWifi(25000);
  String name = ssid;
  if (ok) wifiNews = saveFile("/wifi", ssid + "\n" + pass + "\n") ? name + " works, and is saved" : name + " works, but could not be saved";
  else { loadWifi(); joinWifi(15000); wifiNews = name + " did not work, so the old network is back"; }
}

/* ---- data from the Amiga ---- */
void fromAmiga() {
  uint8_t b[256], out[512];
  int n = 0, o = 0;
  if (!online) {
    int c = Serial.read();
    if (c < 0) return;
    if (c == S_END) { line = ""; slipStart(); return; }
    if (echo) { uint8_t e = c; put(&e, 1); }
    if (c == 8 || c == 127) { if (line.length()) line.remove(line.length() - 1); }
    else if (c == 13) { String l = line; line = ""; command(l); }
    else if (c != 10 && line.length() < 250) line += (char)c;
    return;
  }
  while (n < (int)sizeof(b) && Serial.available()) b[n++] = Serial.read();
  if (!n) return;
  bool quiet = millis() - lastRx >= GUARD, all = true;
  lastRx = millis();
  for (int i = 0; i < n; i++) {
    if (b[i] != '+') all = false;
    out[o++] = b[i];
    if (telnet && tActive && b[i] == IAC) out[o++] = IAC;
  }
  plusses = all && (quiet || plusses) && plusses + n <= 3 ? plusses + n : 0;
  net.write(out, o);
}

/* ---- data from the internet ---- */
void telnetReply(int cmd, int opt) {
  int r = cmd == WILL ? (opt == 1 || opt == 3 ? DO : DONT) : cmd == DO ? (opt == 3 ? WILL : WONT) : 0;
  if (!r || (answered[r - WILL][opt >> 5] >> (opt & 31) & 1)) return;
  answered[r - WILL][opt >> 5] |= 1UL << (opt & 31);
  uint8_t m[3] = { IAC, (uint8_t)r, (uint8_t)opt };
  net.write(m, 3);
}

void fromNet() {
  uint8_t b[128], out[128];
  int n = net.read(b, sizeof(b)), o = 0;
  if (n <= 0) return;
  if (!telnet) { put(b, n); return; }
  for (int i = 0; i < n; i++) {
    uint8_t c = b[i];
    switch (tState) {
      case 0: if (c == IAC) tState = 1; else out[o++] = c; break;
      case 1:
        if (c == IAC) { out[o++] = c; tState = 0; }
        else if (c >= WILL && c <= DONT) { tCmd = c; tState = 2; }
        else tState = c == SB ? 3 : 0;
        break;
      case 2: tActive = true; telnetReply(tCmd, c); tState = 0; break;
      case 3: if (c == IAC) tState = 4; break;
      case 4: tState = c == SE ? 0 : 3; break;
    }
  }
  put(out, o);
}

void setup() {
  readBlackBox();
  pinMode(LED_BUILTIN, OUTPUT);
  Serial.begin(115200);
  Serial.ignoreFlowControl(true);       // some emulators never raise DTR
  web.other = askRelay; jp_breathe = sq_breathe = pump; pocket.micro = [] { return (uint32_t)micros(); };
  LittleFS.begin();
  checkTrial();
  if (LittleFS.exists("/back")) updateNews = " (a newer one did not work, so this one was put back)";
  fromVersion1();
  loadWifi();
  File f = LittleFS.open("/speed", "r");
  if (f) { long v = f.readStringUntil('\n').toInt(); if (v >= 30 && v <= 11520) cps = v; f.close(); }
  f = LittleFS.open("/photos", "r");
  if (f) { relay.small = f.readStringUntil('\n') != "whole"; relay.simple = f.readStringUntil('\n') != "whole"; relay.tall = f.readStringUntil('\n') != "square"; f.close(); }
  joinWifi(15000);
  // no greeting here: the A1200 echoes it back before Dial opens the port, and it spoiled the first command
}

void loop() {
  /* Keep this loop fast. The Amiga's characters come one to a USB packet, and the next packet waits until we have been
     round. Asking for the Wi-Fi and setting the light both go through the Wi-Fi chip: doing that every time round held
     the Amiga to 2000 characters a second. */
  static uint32_t retry = 0, asked = 0;
  static bool up = false;
  static int light = -1;
  if (millis() - asked > 100) { asked = millis(); up = WiFi.status() == WL_CONNECTED; }
  watchdog_hw->scratch[1] = upSeconds();
  if (slip) { slipLoop(); if (!pocket.busy()) relay.step(); if (relay.state == Relay::IDLE) pocket.step(); }      // one of them at a time
  if (onTrial && ((slip && router.out > 5) || upSeconds() > 60)) provedGood();
  if (restartAt && millis() - restartAt > 2500) { LittleFS.remove("/back"); LittleFS.end(); rp2040.reboot(); }
  if (hubJob && relay.state == Relay::IDLE && !pocket.busy() && millis() - hubAt > 3000) { pocket.rest(); hubWork(); return; }        // two secure connections do not fit in the memory
  if (newWifi && millis() - newWifiAt > 3000) { tryNewWifi(); return; }
  if (slip) ;
  else if (Serial.available()) fromAmiga();
  if (slip && up) ;
  else if (online) {
    if (net.available()) fromNet();
    else if (!net.connected()) { hangup(); say("NO CARRIER"); }
    if (plusses == 3 && millis() - lastRx >= GUARD) { online = false; plusses = 0; say("OK"); }
  } else if (!up && ssid.length() && !line.length() && millis() - retry > 30000) {
    retry = millis();
    joinWifi(8000);
  }
  // light: on = in a call, off = no Wi-Fi, a short blink every 2 s = ready
  int want = online || (slip && up) || (up && millis() % 2000 < 60);
  if (want != light) digitalWrite(LED_BUILTIN, light = want);
}
