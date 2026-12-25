/* g++ -O1 -fsanitize=address,undefined -o wt web-test.cpp && ./wt      a pretend Amiga asks the settings page for things over a bad line */
#include <stdio.h>
#include <ctype.h>
#include <vector>
#include <map>
#include "../pico/pico-modem/web.h"
typedef std::vector<uint8_t> Pkt;
static std::vector<Pkt> wire; static uint32_t T = 5; static int fails = 0;
static std::string big, lastBody, lastMethod, lastPath; static int calls = 0;
static void out(uint8_t *p, int n) { wire.push_back(Pkt(p, p + n)); }
static std::string page(const std::string &m, const std::string &p, const std::string &h, const std::string &b) { calls++; lastMethod = m; lastPath = p; lastBody = b; return big; }
static uint32_t clk() { return T; }
static uint32_t rnd() { return 0xfffffc00u + rand() % 2000; }     // so the numbers wrap round during the answer
static Web web(out, page, clk, rnd);
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }
static void give(uint16_t port, uint32_t seq, uint32_t ack, int fl, int wnd, int mss, const std::string &d, bool spoil = false) {
  Pkt p(40 + (mss ? 4 : 0) + d.size()); int th = 20 + (mss ? 4 : 0), n = p.size();
  p[0] = 0x45; Web::set(&p[2], n); p[8] = 64; p[9] = 6; uint8_t a[8] = { 10, 77, 0, 2, 10, 77, 0, 1 }; memcpy(&p[12], a, 8);
  uint8_t *t = &p[20]; Web::set(t, port); Web::set(t + 2, 80); Web::set4(t + 4, seq); Web::set4(t + 8, ack); t[12] = th << 2; t[13] = fl; Web::set(t + 14, wnd);
  if (mss) { t[20] = 2; t[21] = 4; Web::set(t + 22, mss); }
  memcpy(t + th, d.data(), d.size()); Web::set(t + 16, ~Web::sum(t, n - 20, Web::sum(&p[12], 8) + 6 + n - 20));
  if (spoil) p[n - 1] ^= 1;
  web.packet(&p[0], 20, n);
}
/* one whole visit; loss = percent lost each way; the request goes in pieces of `piece` */
static bool visit(uint16_t port, const std::string &req, std::string &got, int loss, int mss, int wnd, int piece) {
  uint32_t s0 = rand() * 7u, r = 0, una = s0 + 1; bool up = false, fin = false; got.clear(); wire.clear();
  auto lost = [&] { return rand() % 100 < loss; };
  auto tx = [&](uint32_t q, int fl, const std::string &d, int m = 0) { if (!lost()) give(port, q, r, fl, wnd, m, d); };
  uint32_t last = 0; bool done = false; int quiet = 0;
  for (int step = 0; step < 4000; step++) {
    T += 100; web.tick();
    if (T - last > 1000 && !done) {
      last = T;
      if (!up) tx(s0, 2, "", mss);
      else if (una - s0 - 1 < req.size()) for (uint32_t o = una - s0 - 1; o < req.size(); o += piece) tx(s0 + 1 + o, 24, req.substr(o, piece));
    }
    std::vector<Pkt> w; w.swap(wire);
    for (Pkt &p : w) {
      if (lost()) continue;
      uint8_t *t = &p[20]; int n = p.size() - 20, th = (t[12] >> 4) * 4;
      if (Web::sum(&p[0], 20) != 0xffff || Web::sum(t, n, Web::sum(&p[12], 8) + 6 + n) != 0xffff) { printf("bad checksum\n"); return false; }
      if ((int)p.size() - 20 - th > mss) { printf("piece too big\n"); return false; }
      if (t[13] & 4) return fin;                 // after both goodbyes a repeat gets this, and that is right
      if (t[13] & 2) { if (!up) { r = Web::get4(t + 4) + 1; up = true; last = 0; } tx(s0 + 1, 16, ""); continue; }
      uint32_t a = Web::get4(t + 8); if (a - una < 100000) una = a;
      if (!up) continue;
      int d = n - th;
      if (Web::get4(t + 4) == r && !fin) { got.append((char *)t + th, d); r += d; if (t[13] & 1) { r++; fin = true; } }
      if (fin && (d || t[13] & 1)) { tx(s0 + 1 + req.size(), 17, ""); done = true; quiet = 0; } else if (d && !fin) tx(s0 + 1 + req.size(), 16, "");
    }
    if (done && ++quiet > 60) return true;
  }
  return false;
}
int main() {
  srand(1); std::string got;
  for (int i = 0; i < 6000; i++) { big += (char)(i * 7 + i / 251); }
  std::string g = "GET /x HTTP/1.0\r\nHost: 10.77.0.1\r\n\r\n", b = "name=djones&pass=a%26b%3D+c", po = "POST /share HTTP/1.0\r\ncontent-length: " + std::to_string(b.size()) + "\r\n\r\n" + b;
  chk(visit(2000, g, got, 0, 960, 8192, 500) && got == big && lastPath == "/x" && lastMethod == "GET", "a page arrives whole");
  chk(visit(2001, po, got, 0, 512, 2048, 9) && got == big && lastBody == b, "a form in small pieces, small packets back");
  chk(visit(2001, g, got, 0, 960, 8192, 500) && got == big, "the same port again");
  int good = 0; for (int i = 0; i < 300; i++) { calls = 0; good += visit(3000 + i, i & 1 ? po : g, got, 15, 536, 4096, 40) && got == big && calls == 1; }
  chk(good == 300, "300 visits with 15% lost each way, each asked once"); printf("     %d of 300\n", good);
  chk(visit(5000, g, got, 0, 960, 300, 500) && got == big, "a window smaller than a packet");
  calls = 0; chk(visit(5001, "GET / HTTP/1.0\r\nX: " + std::string(9000, 'x'), got, 0, 960, 8192, 500) && calls == 0 && got.substr(9, 3) == "400", "a request that is too long is refused");
  chk(visit(5002, "POST / HTTP/1.0\r\nContent-Length: 4294967290\r\n\r\nx", got, 0, 960, 8192, 500) && calls == 0 && got.substr(9, 3) == "400", "a false length is refused");
  chk(visit(5003, "\r\n\r\n", got, 0, 960, 8192, 500) && calls == 0, "nonsense is refused");
  for (int i = 0; i < 40; i++) give(6000 + i, 1, 0, 2, 8192, 960, "");
  wire.clear();
  chk(visit(7000, g, got, 0, 960, 8192, 500) && got == big, "works with every place taken by calls that went nowhere");
  wire.clear(); give(7100, 5, 77, 16, 100, 0, ""); chk(wire.size() == 1 && wire[0][33] & 4, "an unknown call is told so");
  wire.clear(); give(7101, 5, 0, 2, 100, 960, "x", true); chk(wire.empty(), "a damaged packet is ignored");
  for (int i = 0; i < 200000; i++) { Pkt p(20 + rand() % 90); for (auto &c : p) c = rand(); p[0] = 0x45;
    if (p.size() > 34) p[32] = (5 + rand() % 11) << 4; web.packet(&p[0], 20, p.size()); if (p.size() >= 40) { std::string d((char *)&p[20], p.size() - 20); give(8000 + rand() % 3, rand() % 4, rand(), rand() & 31, rand() & 0xffff, rand() % 3 ? 0 : rand() % 1500, d); } if (i % 50 == 0) { T += 500; web.tick(); } wire.clear(); }
  for (auto &c : web.conn) c = Web::Conn();
  chk(visit(9000, g, got, 0, 960, 8192, 500) && got == big, "still works after 200,000 random packets");
  chk(formValue(b, "pass") == "a&b= c" && formValue(b, "name") == "djones" && formValue(b, "ass").empty() && formValue("a=%", "a") == "%" && formValue("a=%4", "a") == "%4" && formValue("a=%41", "a") == "A", "form values");
  chk(html("<a \"&>") == "&lt;a &quot;&amp;&gt;" && plain("Amiga/x", 60) && !plain("a b", 60) && !plain("a\nb", 60, true) && plain("a b", 60, true), "text made safe");
  chk(ntHash("password") == "8846F7EAEE8FB117AD06BDD830B7586C" && ntHash("") == "31D6CFE0D16AE931B73C59D7E0C089C0" && ntHash(std::string(40, 'a')).size() == 32, "password hash");
  printf("%d failure(s)\n", fails); return fails > 0;
}
