/* Lets one Amiga share this board's network address, as a home router does (NAT), and
   SLIP (RFC 1055), which carries its packets over the serial cable.
   Plain C++ with no Arduino calls, so test/router-test.cpp can check it on a PC. */
#pragma once
#include <stdint.h>
#include <string.h>

/* ---- SLIP ---- */
enum : uint8_t { S_END = 0xC0, S_ESC = 0xDB, S_ESC_END = 0xDC, S_ESC_ESC = 0xDD };

struct SlipIn {
  uint8_t buf[1600];
  int len = 0;
  bool esc = false, bad = false;
  /* Returns the length of a packet when one is complete, or 0 */
  int add(uint8_t c) {
    if (c == S_END) { int n = bad ? 0 : len; len = 0; esc = bad = false; return n; }
    if (esc) { esc = false; if (c == S_ESC_END) c = S_END; else if (c == S_ESC_ESC) c = S_ESC; else bad = true; }
    else if (c == S_ESC) { esc = true; return 0; }
    if (len < (int)sizeof buf) buf[len++] = c; else bad = true;
    return 0;
  }
};

/* Packets waiting for the Amiga. Whole packets are refused when it is full: TCP sends them again. */
template <uint32_t SIZE> struct SlipOut {
  static_assert((SIZE & (SIZE - 1)) == 0, "a power of two, so the counters can wrap");
  uint8_t q[SIZE];
  volatile uint32_t head = 0, tail = 0;       // written, sent: only ever count up
  uint32_t refused = 0;
  int left = 0;                               // of the packet being sent
  int second = -1;                            // second half of an escape
  bool active = false;
  bool add(const uint8_t *p, int n) {
    if (SIZE - (head - tail) < (uint32_t)n + 2) { refused++; return false; }
    uint32_t h = head;
    q[h++ % SIZE] = n >> 8; q[h++ % SIZE] = n;
    for (int i = 0; i < n; i++) q[h++ % SIZE] = p[i];
    head = h;                                 // last, so the reader never sees half a packet
    return true;
  }
  void clear() { tail = head; left = 0; second = -1; active = false; }
  bool empty() { return !active && head == tail; }
  int take(uint8_t *out, int max) {
    int o = 0;
    while (o < max) {
      if (second >= 0) { out[o++] = second; second = -1; continue; }
      if (!active) {
        if (head == tail) break;
        left = q[tail % SIZE] << 8 | q[(tail + 1) % SIZE];
        tail = tail + 2; active = true;
        out[o++] = S_END;                     // clears any noise on the line
        continue;
      }
      if (!left) { out[o++] = S_END; active = false; continue; }
      uint8_t c = q[tail % SIZE];
      tail = tail + 1; left--;
      if (c == S_END) { out[o++] = S_ESC; second = S_ESC_END; }
      else if (c == S_ESC) { out[o++] = S_ESC; second = S_ESC_ESC; }
      else out[o++] = c;
    }
    return o;
  }
};

/* ---- NAT. Addresses are 4 bytes in network order, as in the packet ---- */
struct Router {
  typedef void (*Send)(uint8_t *packet, int len);
  Send toNet, toAmiga;
  uint32_t (*now)();                          // milliseconds
  uint8_t me[4] = {}, dns[4] = {};            // our own address and name server, from the Wi-Fi
  uint8_t gw[4] = { 10, 77, 0, 1 };           // what the Amiga calls us, for ping and names
  uint8_t amiga[4] = {};                      // learnt from its packets
  uint32_t out = 0, in = 0, bad = 0;

  enum { TCP = 6, UDP = 17, ICMP = 1, N = 96, FIRST = 20000, PORTS = 9600 };
  struct Map { uint8_t proto; bool viaGw; uint16_t aport, eport; uint8_t peer[4]; uint16_t pport; uint32_t used, isn; bool begun; } map[N] = {};
  void (*toSelf)(uint8_t *packet, int heading, int len) = nullptr;      // calls to our own web page
  uint32_t turn = 0;                          // start it at random: after a power cut the old ports must not come back

  Router(Send net, Send ami, uint32_t (*clock)()) : toNet(net), toAmiga(ami), now(clock) {}

  static uint16_t get(const uint8_t *p) { return p[0] << 8 | p[1]; }
  static void set(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
  static uint32_t sum(const uint8_t *p, int n, uint32_t s = 0) {
    for (; n > 1; p += 2, n -= 2) s += get(p);
    if (n) s += p[0] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return s;
  }
  static void check(uint8_t *at, const uint8_t *p, int n) { set(at, 0); set(at, ~sum(p, n)); }
  /* Change some 16 bit words and keep the checksums that cover them right (RFC 1624) */
  static void change(uint8_t *p, const uint8_t *to, int n, uint8_t *c1, uint8_t *c2 = nullptr) {
    for (int i = 0; i < n; i += 2) {
      for (uint8_t *c : { c1, c2 }) if (c) {
        uint32_t s = (uint16_t)~get(c) + (uint16_t)~get(p + i) + get(to + i);
        while (s >> 16) s = (s & 0xffff) + (s >> 16);
        uint16_t v = ~s;
        set(c, v ? v : 0xffff);               // the same number, but in UDP 0 means "no checksum"
      }
      p[i] = to[i]; p[i + 1] = to[i + 1];
    }
  }
  static void changePort(uint8_t *p, uint16_t v, uint8_t *c) { uint8_t b[2]; set(b, v); change(p, b, 2, c); }
  static bool same(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, 4); }

  /* The checksum that covers the ports, or nullptr if the sender did not use one */
  static uint8_t *l4check(uint8_t *t, int proto) {
    if (proto == TCP) return t + 16;
    if (proto == UDP) return get(t + 6) ? t + 6 : nullptr;
    return t + 2;
  }

  Map *find(int proto, uint16_t aport, const uint8_t *peer, uint16_t pport, bool viaGw, const uint8_t *tcp = nullptr) {
    /* A restarted Amiga uses the same ports again. The far end may still have the old call open, so a new
       call gets a new port. A SYN that is only sent again (same number, nothing else sent yet) keeps its port. */
    bool syn = tcp && (tcp[13] & 0x12) == 2;
    uint32_t isn = tcp ? (uint32_t)get(tcp + 4) << 16 | get(tcp + 6) : 0;
    Map *old = map;
    uint32_t t = now(), oldest = 0;
    for (Map &m : map) {
      if (m.proto == proto && m.aport == aport && m.pport == pport && m.viaGw == viaGw && same(m.peer, peer)) {
        if (syn && (m.begun || m.isn != isn)) { old = &m; break; }
        if (!syn) m.begun = true;
        m.used = t; return &m;
      }
      uint32_t age = m.proto ? (t - m.used) * (m.proto == TCP ? 1 : 8) : 0xffffffff;     // short-lived ones go first
      if (age > oldest) { oldest = age; old = &m; }
    }
    int slot = old - map;
    turn++;
    *old = Map{ (uint8_t)proto, viaGw, aport, (uint16_t)(FIRST + slot + N * (turn % (PORTS / N))), {}, pport, t, isn, !syn };
    memcpy(old->peer, peer, 4);
    return old;
  }
  /* Only the computer the Amiga is talking to may answer */
  Map *lookup(int proto, uint16_t eport, const uint8_t *peer, int pport) {
    if (eport < FIRST || eport >= FIRST + PORTS) return nullptr;
    Map &m = map[(eport - FIRST) % N];
    if (m.proto != proto || m.eport != eport || !same(m.peer, peer) || (pport >= 0 && m.pport != pport)) return nullptr;
    m.used = now();
    return &m;
  }

  void timeExceeded(uint8_t *p, int hl) {     // the Amiga's traceroute sees us as the first hop
    uint8_t r[96] = { 0x45, 0, 0, 0, 0, 0, 0, 0, 64, ICMP };
    int n = hl + 8;                           // at most 68
    set(r + 2, 28 + n);
    memcpy(r + 12, gw, 4); memcpy(r + 16, amiga, 4);
    r[20] = 11;
    memcpy(r + 28, p, n);
    check(r + 22, r + 20, 8 + n); check(r + 10, r, 20);
    toAmiga(r, 28 + n);
  }

  /* A packet from the Amiga */
  void fromAmiga(uint8_t *p, int len) {
    int hl = (p[0] & 15) * 4, total = len >= 20 ? get(p + 2) : 0;
    if (len < 20 || p[0] >> 4 != 4 || hl < 20 || total < hl + 8 || total > len || sum(p, hl) != 0xffff) { bad++; return; }
    uint8_t *t = p + hl;
    int proto = p[9];
    if (p[16] >= 224 || (get(p + 6) & 0x3fff)) return;                  // broadcasts and pieces of packets
    memcpy(amiga, p + 12, 4);
    if (same(p + 16, gw) && proto == ICMP && t[0] == 8) {               // a ping to us
      uint8_t reply[2] = { 0, t[1] };
      change(t, reply, 2, t + 2);
      memcpy(p + 12, gw, 4); memcpy(p + 16, amiga, 4);
      p[8] = 64; check(p + 10, p, hl);
      toAmiga(p, total);
      return;
    }
    if (p[8] <= 1) { timeExceeded(p, hl); return; }
    if (proto == TCP ? total < hl + 20 : proto == ICMP ? t[0] != 8 : proto != UDP) return;
    if (toSelf && same(p + 16, gw) && proto == TCP && (get(t + 2) == 80 || get(t + 2) == 7800)) { toSelf(p, hl, total); return; }
    if (!me[0]) return;                                                 // no Wi-Fi yet
    uint8_t *c = l4check(t, proto), *pseudo = proto == ICMP ? nullptr : c, *port = proto == ICMP ? t + 4 : t;
    uint16_t pport = proto == ICMP ? 0 : get(t + 2);
    bool viaGw = same(p + 16, gw);
    if (viaGw && pport != 53) return;                                   // we only pass on name lookups
    if (viaGw) change(p + 16, dns, 4, p + 10, pseudo);
    if (same(p + 16, me)) return;
    Map *m = find(proto, get(port), p + 16, pport, viaGw, proto == TCP ? t : nullptr);
    change(p + 12, me, 4, p + 10, pseudo);
    changePort(port, m->eport, c);
    uint8_t ttl[2] = { (uint8_t)(p[8] - 1), p[9] };
    change(p + 8, ttl, 2, p + 10);
    out++;
    toNet(p, total);
  }

  /* A packet from the network. False if it is not for the Amiga */
  bool fromNet(uint8_t *p, int len) {
    if (len < 28 || p[0] >> 4 != 4 || !amiga[0] || !same(p + 16, me)) return false;
    int hl = (p[0] & 15) * 4, total = get(p + 2), proto = p[9];
    if (hl < 20 || total > len || total < hl + 8 || (get(p + 6) & 0x1fff)) return false;
    uint8_t *t = p + hl;
    if (proto == ICMP && (t[0] == 3 || t[0] == 11 || t[0] == 12)) {     // an error about one of our packets
      uint8_t *q = t + 8;
      if (total < hl + 8 + 20) return false;
      int ql = (q[0] & 15) * 4;
      if (ql < 20 || total < hl + 8 + ql + 8 || !same(q + 12, me)) return false;
      uint8_t *u = q + ql, *port = q[9] == ICMP ? u + 4 : u;
      Map *m = lookup(q[9], get(port), q + 16, q[9] == ICMP ? -1 : get(u + 2));
      if (!m) return false;
      set(port, m->aport);
      memcpy(q + 12, amiga, 4);
      if (m->viaGw) memcpy(q + 16, gw, 4);
      check(q + 10, q, ql);
      memcpy(p + 16, amiga, 4);
      check(t + 2, t, total - hl); check(p + 10, p, hl);
      in++;
      toAmiga(p, total);
      return true;
    }
    if (proto == TCP ? total < hl + 20 : proto == ICMP ? t[0] != 0 : proto != UDP) return false;
    uint8_t *c = l4check(t, proto), *pseudo = proto == ICMP ? nullptr : c, *port = proto == ICMP ? t + 4 : t + 2;
    Map *m = lookup(proto, get(port), p + 12, proto == ICMP ? -1 : get(t));
    if (!m) return false;
    changePort(port, m->aport, c);
    change(p + 16, amiga, 4, p + 10, pseudo);
    if (m->viaGw) change(p + 12, gw, 4, p + 10, pseudo);
    in++;
    toAmiga(p, total);
    return true;
  }
};
