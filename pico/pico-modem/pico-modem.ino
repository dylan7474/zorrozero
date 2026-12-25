/* A Wi-Fi modem on a Raspberry Pi Pico W, for THEA1200 or any computer with USB.
   It appears as a USB serial port (/dev/ttyACM0 on Linux) and takes modem commands:

     ATW"network,password"   join a Wi-Fi network and remember it
     ATDT"host:port"         call a bulletin board or telnet service (quotes optional, port 23 if left out)
     ATD"host:port"          the same with nothing changed in the data
     +++ (wait) ATH          hang up        ATO  back to the call
     ATI  about              ATE0 / ATE1  echo off / on        ATZ  reset

   Core: earlephilhower/arduino-pico, board rpipicow, with a small file system for the Wi-Fi details. */
#include <WiFi.h>
#include <LittleFS.h>
#include <tusb.h>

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

/* ---- to the Amiga, no faster than the speed it asked for ---- */
uint32_t paceAt = 0;
uint32_t speed() {
  cdc_line_coding_t c;
  tud_cdc_get_line_coding(&c);
  return c.bit_rate < 300 ? 9600 : c.bit_rate;
}
void put(const uint8_t *d, size_t n) {
  while (n) {
    size_t c = n > 16 ? 16 : n;
    while ((int32_t)(micros() - paceAt) < 0) yield();
    paceAt = micros() + c * 10000000ULL / speed();
    size_t sent = 0;                    // the Amiga may be busy: wait for it up to 5 seconds
    for (uint32_t t = millis(); sent < c && millis() - t < 5000;) sent += Serial.write(d + sent, c - sent);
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
bool joinWifi(uint32_t wait) {
  if (!ssid.length()) return false;
  WiFi.disconnect();
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("zorrozero-pico");
  WiFi.begin(ssid.c_str(), pass.length() ? pass.c_str() : nullptr);
  for (uint32_t t = millis(); millis() - t < wait && WiFi.status() != WL_CONNECTED;) delay(50);
  return WiFi.status() == WL_CONNECTED;
}

/* ---- calls ---- */
void hangup() { net.stop(); online = false; }

void connected() {
  plusses = 0; lastRx = millis(); online = true;
  say("CONNECT " + String(speed()));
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

/* ---- commands ---- */
void command(String s) {
  s.trim();
  if (!s.length()) return;
  String up = s; up.toUpperCase();
  if (!up.startsWith("AT")) { say("ERROR"); return; }
  s = s.substring(2); s.trim(); up = up.substring(2); up.trim();
  if (up.startsWith("D")) {
    bool t = up.startsWith("DT") || up.startsWith("DP");
    dial(s.substring(t ? 2 : 1), up.startsWith("DT"));
    return;
  }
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
    say("ZorroZero Pico modem\r\nWi-Fi: " + (WiFi.status() == WL_CONNECTED ? "connected, " + WiFi.localIP().toString() : String("not connected")));
  if (up.indexOf("E0") >= 0) echo = false;
  else if (up.indexOf("E1") >= 0) echo = true;
  say("OK");                            // unknown settings are accepted: terminals send long start strings
}

/* ---- data from the Amiga ---- */
void fromAmiga() {
  uint8_t b[256], out[512];
  int n = 0, o = 0;
  if (!online) {
    int c = Serial.read();
    if (c < 0) return;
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
  pinMode(LED_BUILTIN, OUTPUT);
  Serial.begin(115200);
  Serial.ignoreFlowControl(true);       // some emulators never raise DTR
  LittleFS.begin();
  loadWifi();
  joinWifi(15000);
  say("ZorroZero Pico modem");
  say("READY");
}

void loop() {
  static uint32_t retry = 0;
  if (Serial.available()) fromAmiga();
  if (online) {
    if (net.available()) fromNet();
    else if (!net.connected()) { hangup(); say("NO CARRIER"); }
    if (plusses == 3 && millis() - lastRx >= GUARD) { online = false; plusses = 0; say("OK"); }
  } else if (WiFi.status() != WL_CONNECTED && ssid.length() && !line.length() && millis() - retry > 30000) {
    retry = millis();
    joinWifi(8000);
  }
  // light: on = in a call, off = no Wi-Fi, a short blink every 2 s = ready
  digitalWrite(LED_BUILTIN, online || (WiFi.status() == WL_CONNECTED && millis() % 2000 < 60));
}
