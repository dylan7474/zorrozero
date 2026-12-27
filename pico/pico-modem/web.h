/* The settings page at http://10.77.0.1, for the Amiga only.
   A very small TCP and HTTP server that sits on the SLIP side of the router: it never listens on the Wi-Fi.
   Plain C++ with no Arduino calls, so test/web-test.cpp can check it on a PC. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <string>

/* Empties something and gives its memory back. Do not write x = X() for that: a std::string keeps its memory then, and so the Pico slowly ran out of it */
template <class X> inline void empty(X &x) { X e; std::swap(x, e); }

struct Web {
  typedef void (*Send)(uint8_t *packet, int len);
  typedef std::string (*Page)(const std::string &method, const std::string &path, const std::string &head, const std::string &body);
  Send toAmiga; Page page; uint32_t (*now)(); uint32_t (*random)();
  enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16, N = 10, MSS = 960, FLIGHT = 4, LINE_PORT = 7800, LIMIT = 4096, ROOM = 6000 };
  struct Conn {
    bool used = false, open = false, answered = false, theirFin = false;
    uint16_t port = 0, mss = 536, wnd = 0;
    uint8_t me[4], peer[4];
    uint32_t isn = 0, una = 0, nxt = 0, rcv = 0, sentAt = 0, seen = 0;    // una, nxt: places in the answer
    int tries = 0;
    std::string in, out;
    uint32_t base = 0, id = 0;                  // out starts at this place in the answer; what has arrived is thrown away
    bool more = false;                          // the relay is still adding to it
    uint16_t local = 80; bool line = false;     // line: port 7800, an open line both ways (pocket.h)
    uint32_t end() const { return base + out.size(); }
  } conn[N];
  uint32_t ids = 0;
  /* Set by the relay (relay.h): takes a request for another website. false = it cannot */
  bool (*other)(uint32_t id, const std::string &method, const std::string &url, const std::string &head, const std::string &body) = nullptr;

  /* Set by pocket.h: letters that came down an open line. A new line has a new id */
  void (*heard)(uint32_t id, const char *d, size_t n) = nullptr;

  Web(Send s, Page p, uint32_t (*clock)(), uint32_t (*rnd)()) : toAmiga(s), page(p), now(clock), random(rnd) {}

  static uint16_t get(const uint8_t *p) { return p[0] << 8 | p[1]; }
  static uint32_t get4(const uint8_t *p) { return (uint32_t)get(p) << 16 | get(p + 2); }
  static void set(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
  static void set4(uint8_t *p, uint32_t v) { set(p, v >> 16); set(p + 2, v); }
  static uint32_t sum(const uint8_t *p, int n, uint32_t s = 0) {
    for (; n > 1; p += 2, n -= 2) s += get(p);
    if (n) s += p[0] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return s;
  }

  void send(uint16_t local, const uint8_t *me, const uint8_t *peer, uint16_t port, uint32_t seq, uint32_t ack, int flags, const char *d = nullptr, int n = 0) {
    static uint8_t p[44 + MSS];
    int opt = flags & SYN ? 4 : 0, tcp = 20 + opt + n;
    memset(p, 0, 44);
    p[0] = 0x45; set(p + 2, 20 + tcp); p[8] = 64; p[9] = 6;
    memcpy(p + 12, me, 4); memcpy(p + 16, peer, 4); set(p + 10, ~sum(p, 20));
    uint8_t *t = p + 20;
    set(t, local); set(t + 2, port); set4(t + 4, seq); set4(t + 8, ack);
    t[12] = (20 + opt) << 2; t[13] = flags; set(t + 14, 2048);
    if (opt) { t[20] = 2; t[21] = 4; set(t + 22, MSS); }
    if (n) memcpy(t + 20 + opt, d, n);
    set(t + 16, ~sum(t, tcp, sum(p + 12, 8) + 6 + tcp));
    toAmiga(p, 20 + tcp);
  }
  void ack(Conn &c) { send(c.local, c.me, c.peer, c.port, c.isn + 1 + c.nxt, c.rcv, ACK); }
  void drop(Conn &c) { empty(c); }

  /* The answer, and one more number for the goodbye. `force` sends one piece even if the window is shut. */
  void push(Conn &c, bool force = false) {
    if (!c.answered) return;
    uint32_t end = c.end();
    while (c.nxt < end || (c.nxt == end && !c.more)) {
      int n = end - c.nxt < c.mss ? end - c.nxt : c.mss;
      if (c.more && n < c.mss && c.nxt != c.una) return;                   // wait for a full piece while others are on their way
      uint32_t flying = c.nxt - c.una;
      if (!force && (flying + n > c.wnd || flying >= (uint32_t)FLIGHT * c.mss)) return;
      force = false;
      bool last = c.nxt + n == end && !c.more;
      send(c.local, c.me, c.peer, c.port, c.isn + 1 + c.nxt, c.rcv, ACK | PSH | (last ? FIN : 0), c.out.data() + (c.nxt - c.base), n);
      c.nxt += n + last; c.sentAt = now();
    }
  }

  /* ---- for the relay: an answer that comes in pieces ---- */
  Conn *byId(uint32_t id) { for (Conn &c : conn) if (c.used && c.id == id) return &c; return nullptr; }
  int room(uint32_t id) { Conn *c = byId(id); if (!c) return -1; const int n = c->out.size() - (c->una - c->base); return n >= ROOM ? 0 : ROOM - n; }    // -1 = the Amiga hung up
  void feed(uint32_t id, const std::string &d) { Conn *c = byId(id); if (c && c->more && !d.empty()) { if (c->nxt == c->una) c->sentAt = now(); c->out += d; push(*c); } }
  void reserve(uint32_t id) { Conn *c = byId(id); if (c) c->out.reserve(ROOM + 200); }                 // growing by itself would take three times as much for a moment
  void finish(uint32_t id) { Conn *c = byId(id); if (c && c->more) { if (c->nxt == c->una) c->sentAt = now(); c->more = false; push(*c); c->out.shrink_to_fit(); } }
  size_t held() { size_t n = 0; for (Conn &c : conn) if (c.used) n += c.out.size(); return n; }        // on its way to the Amiga, all together

  static std::string field(const std::string &head, const char *name) {     // a line of the request's heading
    size_t n = strlen(name);
    for (size_t p = head.find("\r\n"); p != std::string::npos; p = head.find("\r\n", p)) {
      p += 2;
      if (!strncasecmp(head.c_str() + p, name, n)) {
        p += n; while (p < head.size() && head[p] == ' ') p++;
        return head.substr(p, head.find("\r\n", p) - p);
      }
    }
    return "";
  }
  void request(Conn &c) {
    size_t e = c.in.find("\r\n\r\n");
    if (c.answered || (e == std::string::npos && c.in.size() < LIMIT)) return;
    if (e != std::string::npos) {
      std::string head = c.in.substr(0, e + 2);
      size_t want = strtoul(field(head, "Content-Length:").c_str(), nullptr, 10);
      if (want <= LIMIT && e + 4 + want <= LIMIT) {
        if (c.in.size() < e + 4 + want) return;
        size_t a = head.find(' '), b = a == std::string::npos ? a : head.find_first_of(" \r", a + 1);
        if (b != std::string::npos && other && !strncasecmp(head.c_str() + a + 1, "http://", 7)) {      // a browser that uses us as its proxy
          std::string url = head.substr(a + 1, b - a - 1), host = url.substr(7, url.find('/', 7) == std::string::npos ? url.npos : url.find('/', 7) - 7);
          if (host == "10.77.0.1" || host == "10.77.0.1:80") { head.erase(a + 1, 7 + host.size()); if (head[a + 1] != '/') head.insert(a + 1, "/"); b = head.find_first_of(" \r", a + 1); }
          else {
            std::string method = head.substr(0, a), body = c.in.substr(e + 4, want);
            c.id = ++ids; c.answered = c.more = true; c.in.assign(c.in.size(), 0); empty(c.in);
            if (!other(c.id, method, url, head, body)) { c.more = false; c.out = "HTTP/1.0 503 Busy\r\nContent-Type: text/html\r\n\r\n<h1>Too much at once</h1>Try again in a moment."; push(c); }
            return;
          }
        }
        if (b != std::string::npos) c.out = page(head.substr(0, a), head.substr(a + 1, b - a - 1), head, c.in.substr(e + 4, want));
      }
    }
    if (c.out.empty()) c.out = "HTTP/1.0 400 Bad request\r\n\r\n";
    c.answered = true; c.in.assign(c.in.size(), 0); c.in.clear();            // it may hold a password
    push(c);
  }

  /* A TCP packet for port 80 of the board. The router has checked the IP part; hl = length of its heading. */
  void packet(uint8_t *p, int hl, int total) {
    uint8_t *t = p + hl;
    int tcp = total - hl, th = tcp < 20 ? 99 : (t[12] >> 4) * 4;
    if (th < 20 || th > tcp || sum(t, tcp, sum(p + 12, 8) + 6 + tcp) != 0xffff) return;
    uint32_t seq = get4(t + 4), ackNo = get4(t + 8);
    uint16_t port = get(t), local = get(t + 2);
    int fl = t[13], n = tcp - th;
    Conn *c = nullptr, *spare = nullptr;       // spare: a free place, or the quietest one that is finished or gives no sign of life
    for (Conn &k : conn) {
      if (k.used && k.port == port && k.local == local && !memcmp(k.peer, p + 12, 4)) c = &k;
      if (k.used && (k.more || (!(k.answered && k.una > k.end()) && now() - k.seen < 10000))) continue;       // still at work
      if (!spare || (spare->used && (!k.used || now() - k.seen > now() - spare->seen))) spare = &k;
    }
    if (fl & RST) { if (c && seq == c->rcv) drop(*c); return; }
    if (fl & SYN) {
      if (fl & ACK) return;
      if (!c || c->rcv != seq + 1) {
        if (!c) c = spare;
        if (!c) return;                          // all busy: the Amiga knocks again by itself in a few seconds
        drop(*c);
        if (local == LINE_PORT) for (Conn &k : conn) if (k.used && k.line) drop(k);       // the Amiga was switched off, or Skywave started again
        c->used = true; c->port = port; c->local = local; c->isn = random(); c->rcv = seq + 1;
        memcpy(c->me, p + 16, 4); memcpy(c->peer, p + 12, 4);
        for (int i = 20; i + 1 < th && t[i];) {
          if (t[i] == 1) { i++; continue; }
          if (t[i + 1] < 2) break;
          if (t[i] == 2 && t[i + 1] == 4 && i + 4 <= th) c->mss = get(t + i + 2);
          i += t[i + 1];
        }
        if (c->mss > MSS) c->mss = MSS;
        if (c->mss < 64) c->mss = 64;
        if (local == LINE_PORT) { c->line = c->answered = c->more = true; c->id = ++ids; c->out.reserve(ROOM + 1500); }
      }
      c->wnd = get(t + 14); c->seen = now();
      send(local, c->me, c->peer, port, c->isn, c->rcv, SYN | ACK);
      return;
    }
    if (!c) { send(local, p + 16, p + 12, port, fl & ACK ? ackNo : 0, seq + n + (fl & FIN), RST | ACK); return; }
    if (!(fl & ACK)) return;
    c->seen = now(); c->open = true; c->wnd = get(t + 14); if (c->line) c->tries = 0;
    uint32_t a = ackNo - (c->isn + 1), end = c->end();
    // after going back to send something again, an answer to what went before may still come
    if (a > c->una && a <= end + 1 && c->answered) { c->una = a; if (c->nxt < a) c->nxt = a; c->tries = 0; c->sentAt = now(); uint32_t old = (a < end ? a : end) - c->base; if (old > 500 || a >= end) { c->out.erase(0, old); c->base += old; } }
    bool tell = false;
    if (n || (fl & FIN)) {
      tell = true;
      if (seq == c->rcv && !c->theirFin) {
        if (c->line) { if (n && c->more && heard) heard(c->id, (char *)t + th, n); }
        else if (!c->answered) c->in.append((char *)t + th, c->in.size() + n <= LIMIT ? n : LIMIT - c->in.size());
        c->rcv += n;
        if (fl & FIN) { c->rcv++; c->theirFin = true; if (c->line) { c->more = false; c->id = 0; empty(c->out); c->base = c->una = c->nxt; } }
      }
    }
    uint32_t was = c->nxt;
    request(*c); push(*c);
    if (c->answered && !c->more && c->una > end && c->una > c->end() && c->theirFin) { if (tell) ack(*c); drop(*c); return; }
    if (tell && c->nxt == was) ack(*c);
    if (c->theirFin && !c->answered) drop(*c);                                 // gone without asking anything
  }

  void tick() {                                // often: sends again what got lost
    for (Conn &c : conn) if (c.used) {
      if (!(c.line && c.more) && now() - c.seen > (c.more ? 240000u : 60000u)) { drop(c); continue; }
      if (c.answered && (c.more ? c.una < c.end() : c.una <= c.end()) && now() - c.sentAt > 1500) {
        if (++c.tries > 15) { drop(c); continue; }
        c.nxt = c.una; push(c, true); c.sentAt = now();
      }
    }
  }
};

/* ---- forms ---- */
inline std::string formValue(const std::string &body, const char *name) {
  std::string key = std::string(name) + "=", v;
  for (size_t p = 0; p < body.size();) {
    size_t e = body.find('&', p);
    if (e == std::string::npos) e = body.size();
    if (!body.compare(p, key.size(), key)) {
      for (size_t i = p + key.size(); i < e; i++) {
        if (body[i] == '+') v += ' ';
        else if (body[i] == '%' && i + 2 < e && isxdigit((uint8_t)body[i + 1]) && isxdigit((uint8_t)body[i + 2])) { v += (char)strtol(body.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else v += body[i];
      }
      return v;
    }
    p = e + 1;
  }
  return v;
}
inline std::string html(const std::string &s) {
  std::string o;
  for (char c : s) if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c;
  return o;
}
/* Characters that would break the line it is saved on, or the Amiga's mount list */
inline bool plain(const std::string &s, size_t max, bool words = false) {
  if (s.size() > max) return false;
  for (uint8_t c : s) if (c < 32 || c == 127 || (!words && strchr(" \"*'", c))) return false;
  return true;
}

/* MD4 (RFC 1320) of the password in 16 bit letters: what Windows calls the NT hash, in hex */
inline std::string ntHash(const std::string &pass) {
  static const int s[3][4] = { { 3, 7, 11, 19 }, { 3, 5, 9, 13 }, { 3, 9, 11, 15 } };
  static const int o3[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
  std::string m;
  for (char c : pass) { m += c; m += '\0'; }
  uint32_t bits = m.size() * 8, h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
  m += (char)0x80; while (m.size() % 64 != 56) m += '\0';
  for (int i = 0; i < 8; i++) m += i < 4 ? (char)(bits >> i * 8) : '\0';
  for (size_t j = 0; j < m.size(); j += 64) {
    uint32_t v[4], x[16];
    memcpy(v, h, 16);
    for (int i = 0; i < 16; i++) { const uint8_t *b = (const uint8_t *)m.data() + j + i * 4; x[i] = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
    for (int i = 0; i < 48; i++) {
      int r = i / 16, k = i & 15, a = (4 - (i & 3)) & 3;
      uint32_t B = v[(a + 1) & 3], C = v[(a + 2) & 3], D = v[(a + 3) & 3], f;
      if (r == 0) f = ((B & C) | (~B & D)) + x[k];
      else if (r == 1) f = ((B & C) | (B & D) | (C & D)) + x[(k & 3) * 4 + k / 4] + 0x5a827999;
      else f = (B ^ C ^ D) + x[o3[k]] + 0x6ed9eba1;
      f += v[a]; v[a] = f << s[r][i & 3] | f >> (32 - s[r][i & 3]);
    }
    for (int i = 0; i < 4; i++) h[i] += v[i];
  }
  static const char hex[] = "0123456789ABCDEF";
  std::string o;
  for (int i = 0; i < 16; i++) { uint8_t b = h[i / 4] >> (i & 3) * 8; o += hex[b >> 4]; o += hex[b & 15]; }
  return o;
}
