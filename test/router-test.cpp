/* Checks pico/pico-modem/router.h with made-up packets. No network is used.
   g++ -std=c++17 -g -Wall -Wextra -fsanitize=address,undefined test/router-test.cpp -o /tmp/rt && /tmp/rt */
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "../pico/pico-modem/router.h"
typedef std::vector<uint8_t> P;
static P net, ami; static uint32_t T = 1000; static int fails;
static uint32_t ms() { return T; }
static Router R([](uint8_t *p, int n) { net.assign(p, p + n); }, [](uint8_t *p, int n) { ami.assign(p, p + n); }, ms);
static void ok(bool b, const char *what) { if (!b) fails++; printf("%s  %s\n", b ? "PASS" : "FAIL", what); }
typedef const uint8_t A[4];
static A AMI = { 10, 77, 0, 2 }, GW = { 10, 77, 0, 1 }, ME = { 192, 168, 1, 50 }, DNS = { 192, 168, 1, 1 }, SRV = { 93, 184, 216, 34 }, EVIL = { 6, 6, 6, 6 };
static void l4sum(P &p) {           // fill in the TCP, UDP or ICMP checksum the slow, plain way
  uint8_t *t = &p[20]; int n = p.size() - 20, at = p[9] == 6 ? 16 : p[9] == 17 ? 6 : 2;
  Router::set(t + at, 0);
  uint32_t s = p[9] == 1 ? 0 : Router::sum(&p[12], 8, p[9] + n);
  uint16_t v = ~Router::sum(t, n, s); Router::set(t + at, v ? v : 0xffff);
}
static P mk(int proto, A s, A d, int a, int b, int data = 32, int ttl = 64) {
  int h = proto == 6 ? 20 : 8;
  P p(20 + h + data);
  p[0] = 0x45; Router::set(&p[2], p.size()); p[8] = ttl; p[9] = proto; memcpy(&p[12], s, 4); memcpy(&p[16], d, 4);
  for (int i = 0; i < data; i++) p[20 + h + i] = rand();
  if (proto == 1) { p[20] = a; Router::set(&p[24], b); Router::set(&p[26], 7); }
  else { Router::set(&p[20], a); Router::set(&p[22], b); if (proto == 17) Router::set(&p[24], 8 + data); else p[32] = 0x50; }
  l4sum(p); Router::check(&p[10], &p[0], 20);
  return p;
}
static bool good(P &p) {            // are both checksums right?
  if (p.size() < 28 || Router::sum(&p[0], 20) != 0xffff) return false;
  int n = p.size() - 20;
  return Router::sum(&p[20], n, p[9] == 1 ? 0 : Router::sum(&p[12], 8, p[9] + n)) == 0xffff;
}
static bool from(P &p, A a) { return !memcmp(&p[12], a, 4); }
static bool to(P &p, A a) { return !memcmp(&p[16], a, 4); }
static void send(P p) { net.clear(); ami.clear(); R.fromAmiga(p.data(), p.size()); }
static bool recv(P p) { ami.clear(); return R.fromNet(p.data(), p.size()); }
int main() {
  memcpy(R.me, ME, 4); memcpy(R.dns, DNS, 4); srand(1);
  for (int proto : { 6, 17 }) {
    std::string n = proto == 6 ? "TCP" : "UDP"; bool a = true, b = true, c = true;
    for (int i = 0; i < 2000; i++) {
      int port = 1024 + rand() % 60000, sz = 1 + rand() % 1400; T += 10;
      P p = mk(proto, AMI, SRV, port, 80, sz); send(p);
      a &= good(net) && from(net, ME) && to(net, SRV) && net[8] == 63 && Router::get(&net[22]) == 80 && !memcmp(&net[28 + (proto == 6) * 12], &p[28 + (proto == 6) * 12], sz);
      int e = Router::get(&net[20]);
      P r = mk(proto, SRV, ME, 80, e, sz);
      b &= recv(r) && good(ami) && from(ami, SRV) && to(ami, AMI) && Router::get(&ami[22]) == port;
      c &= !recv(mk(proto, EVIL, ME, 80, e)) && !recv(mk(proto, SRV, ME, 81, e)) && !recv(mk(23 - proto, SRV, ME, 80, e));
    }
    ok(a, (n + " out: address, port, TTL, data and checksums, 2000 times").c_str());
    ok(b, (n + " answer comes back to the right program").c_str());
    ok(c, (n + " strangers, other ports and other protocols are not let in").c_str());
  }
  { P p = mk(17, AMI, SRV, 999, 9); p[26] = p[27] = 0; send(p); ok(net[26] == 0 && net[27] == 0, "UDP without a checksum stays without"); }
  send(mk(1, AMI, GW, 8, 5)); ok(net.empty() && good(ami) && ami[20] == 0 && from(ami, GW) && to(ami, AMI), "ping to the Pico is answered");
  send(mk(1, AMI, SRV, 8, 5)); { int id = Router::get(&net[24]); ok(good(net) && recv(mk(1, SRV, ME, 0, id)) && good(ami) && Router::get(&ami[24]) == 5, "ping to the internet and back"); }
  send(mk(17, AMI, GW, 1234, 53)); { int e = Router::get(&net[20]); ok(good(net) && to(net, DNS) && recv(mk(17, DNS, ME, 53, e)) && good(ami) && from(ami, GW), "names: asked at the Pico, answered by the real server"); }
  send(mk(17, AMI, GW, 1234, 80)); ok(net.empty(), "nothing else on the Pico is passed on");
  send(mk(17, AMI, SRV, 777, 33434)); {
    P e = mk(1, EVIL, ME, 3, 0, 28); memcpy(&e[28], &net[0], 28); l4sum(e);
    ok(recv(e) && good(ami) && to(ami, AMI) && !memcmp(&ami[40], AMI, 4) && Router::get(&ami[48]) == 777 && Router::sum(&ami[28], 20) == 0xffff, "an error message finds its program"); }
  send(mk(17, AMI, SRV, 777, 33434, 32, 1)); ok(net.empty() && good(ami) && ami[20] == 11 && from(ami, GW), "traceroute sees the Pico first");
  { P p = mk(6, AMI, SRV, 5, 80); p[13] ^= 1; uint32_t b = R.bad; send(p); ok(net.empty() && R.bad == b + 1, "a damaged packet is dropped"); }
  { P p = mk(17, AMI, SRV, 5, 80); p[6] = 0x20; Router::check(&p[10], &p[0], 20); send(p); ok(net.empty(), "pieces of packets are dropped"); }
  ok(!recv(mk(6, SRV, ME, 80, 50000)), "the Pico's own connections are left alone");
  { int e[40]; for (int i = 0; i < 40; i++) { T += 5; send(mk(6, AMI, SRV, 3000 + i, 80)); e[i] = Router::get(&net[20]); }
    for (int i = 0; i < 500; i++) { T += 5; if (i % 10 == 0) for (int k = 0; k < 40; k++) recv(mk(6, SRV, ME, 80, e[k])); send(mk(17, AMI, SRV, 9000 + i, 53)); }
    bool a = true; for (int i = 0; i < 40; i++) a &= recv(mk(6, SRV, ME, 80, e[i])) && Router::get(&ami[22]) == 3000 + i;
    ok(a, "40 connections survive 500 name lookups"); }
  { auto tcp = [](int flags, int isn) { P p = mk(6, AMI, SRV, 1024, 445); p[33] = flags; Router::set(&p[26], isn); l4sum(p); send(p); return Router::get(&net[20]); };
    int a = tcp(2, 7), b = tcp(2, 7); ok(a == b, "a SYN sent again keeps its port");
    int c = tcp(16, 8); ok(a == c, "the rest of the call keeps it too");
    int d = tcp(2, 7); ok(d != a, "a restarted Amiga gets a new port, even with the same number");
    int e = tcp(2, 9); ok(e != d, "and with a different number");
    ok(tcp(16, 10) == e && good(net), "the new call then keeps its port");
    P q = mk(6, SRV, ME, 445, a); ok(!recv(q) && ami.empty(), "the dead call no longer reaches the Amiga");
    q = mk(6, SRV, ME, 445, e); ok(recv(q) && Router::get(&ami[22]) == 1024, "the new call does"); }
  { static SlipOut<4096> o; static SlipIn in; bool a = true; int got = 0, sent = 0; std::vector<P> want;
    for (int i = 0; i < 20000; i++) {
      P p(1 + rand() % 1500); for (auto &x : p) x = rand() % 3 ? rand() : rand() % 2 ? 0xC0 : 0xDB;
      if (o.add(p.data(), p.size())) { want.push_back(p); sent++; }
      uint8_t b[64]; for (int k = 0; k < 20; k++) { int n = o.take(b, 1 + rand() % 64); for (int j = 0; j < n; j++) if (int l = in.add(b[j])) { a &= P(in.buf, in.buf + l) == want[got]; got++; } }
    }
    uint8_t b[64]; while (int n = o.take(b, 64)) for (int j = 0; j < n; j++) if (int l = in.add(b[j])) { a &= P(in.buf, in.buf + l) == want[got]; got++; }
    printf("      %d packets, %u refused when full\n", got, o.refused);
    ok(a && got == sent && o.empty(), "SLIP: every packet accepted arrives whole and in order"); }
  { for (int i = 0; i < 400000; i++) { P p(1 + rand() % 90); for (auto &x : p) x = rand(); if (p.size() > 20 && i % 4) { p[0] = 0x45 + rand() % 3; Router::set(&p[2], p.size()); p[6] = p[7] = 0; p[9] = i % 3 ? 1 : 6; memcpy(&p[i % 2 ? 16 : 12], i % 2 ? ME : AMI, 4); if (p.size() >= 60) Router::check(&p[10], &p[0], (p[0] & 15) * 4); }
      if (i & 1) R.fromNet(p.data(), p.size()); else R.fromAmiga(p.data(), p.size()); }
    ok(true, "400,000 nonsense packets do no harm"); }
  printf("%d failure(s)\n", fails); return fails > 0;
}
