/* g++ -O1 -fsanitize=address,undefined -o lt relay-test.cpp -lssl -lcrypto -lz && JPG=any.jpg PNG=any.png ./lt          the relay with a pretend website, over a bad line
   ./lt http://en.wikipedia.org/wiki/Amiga        fetches a real page the way the Pico does (TLS 1.2 only) and prints it
   ./lt serve 7000        plays the Pico for an emulator: SLIP on a TCP port
   ./lt proxy 7080        only the relay, for a browser on 127.0.0.1: every byte still goes through web.h as packets */
#include <stdio.h>
#include <ctype.h>
#include <vector>
#include <map>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <openssl/ssl.h>
#include <zlib.h>
#include "../pico/pico-modem/router.h"
#include "../pico/pico-modem/relay.h"
typedef std::vector<uint8_t> Pkt;
static std::vector<Pkt> wire; static uint32_t T = 5; static int fails = 0; static bool real = false;
static void out(uint8_t *p, int n) { wire.push_back(Pkt(p, p + n)); }
static uint32_t clk() { if (!real) return T; timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000u + t.tv_nsec / 1000000; }
static uint32_t rnd() { return 0xfffffc00u + rand() % 2000; }
static std::string page(const std::string &, const std::string &p, const std::string &, const std::string &) { return "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<title>Pico</title>own page " + p; }
static Web web(out, page, clk, rnd);
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }

/* a pretend website */
struct Fake : Relay::Net {
  size_t free = 1000000; size_t memory() override { return free; } std::string answer, tlsAnswer, asked, host; size_t at = 0; bool tls = false, up = false, closed80 = false, down = false; int opens = 0, piece = 700;
  bool stay = false, hangs = false, on = false;                                       // it answers again on the same connection
  bool open(const std::string &h, int, bool s) override { held.clear(); on = true; opens++; host = h; tls = s; at = 0; asked.clear(); up = !down && !(closed80 && !s); return up; }
  int read(uint8_t *d, int n) override { const std::string &a = tls ? tlsAnswer : answer; if (rand() % 3 == 0) return 0; if (at >= a.size()) return stay && !tls && !gone ? 0 : -1; int k = 1 + rand() % piece; if (k > n) k = n; if ((size_t)k > a.size() - at) k = a.size() - at; memcpy(d, a.data() + at, k); at += k; return k; }
  bool write(const std::string &d) override { if (stay && !tls && at) { asked.clear(); if (hangs) gone = true; else at = 0; } asked += d; return true; }
  bool gone = false; void close() override { held.clear(); on = up = gone = false; }
} fake;
/* a real one */
struct Real : Relay::Net {
  int fd = -1; SSL *ssl = nullptr; SSL_CTX *ctx = nullptr;
  bool open(const std::string &h, int port, bool tls) override {
    addrinfo hint = {}, *r; hint.ai_socktype = SOCK_STREAM; if (getaddrinfo(h.c_str(), std::to_string(port).c_str(), &hint, &r)) return false;
    bool ok = false; for (addrinfo *i = r; i && !ok; i = i->ai_next) { fd = socket(i->ai_family, SOCK_STREAM, 0); timeval tv = { 8, 0 }; setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); ok = !connect(fd, i->ai_addr, i->ai_addrlen); if (!ok) { ::close(fd); fd = -1; } }
    freeaddrinfo(r); if (!ok) return false;
    if (tls) {
      if (!ctx) { ctx = SSL_CTX_new(TLS_client_method()); SSL_CTX_set_max_proto_version(ctx, TLS1_2_VERSION); }
      ssl = SSL_new(ctx); SSL_set_fd(ssl, fd); SSL_set_tlsext_host_name(ssl, h.c_str()); if (SSL_connect(ssl) != 1) return false;
    }
    fcntl(fd, F_SETFL, O_NONBLOCK); return true;
  }
  int read(uint8_t *d, int n) override {
    if (ssl) { int r = SSL_read(ssl, d, n); if (r > 0) return r; int e = SSL_get_error(ssl, r); return e == SSL_ERROR_WANT_READ ? 0 : -1; }
    int r = ::recv(fd, d, n, 0); return r > 0 ? r : r < 0 && errno == EAGAIN ? 0 : -1;
  }
  bool write(const std::string &d) override { return (ssl ? SSL_write(ssl, d.data(), d.size()) : ::send(fd, d.data(), d.size(), 0)) == (int)d.size(); }
  void close() override { if (ssl) SSL_free(ssl); ssl = nullptr; if (fd >= 0) ::close(fd); fd = -1; }
} site;
static Relay relayFake(fake, web, clk), relayReal(site, web, clk); static Relay *relay = &relayFake;
static bool other(uint32_t id, const std::string &m, const std::string &u, const std::string &h, const std::string &b) { return relay->ask(id, m, u, h, b); }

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
  for (int step = 0; step < (real ? 200000 : 60000); step++) {
    T += real ? 0 : 100; if (real) usleep(300); web.tick(); for (int k = 0; k < 6; k++) relay->step();
    if (clk() - last > 1000 && !done) {
      last = clk();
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

static std::string body(const std::string &s) { size_t e = s.find("\r\n\r\n"); return e == std::string::npos ? "" : s.substr(e + 4); }
static std::string chunks(const std::string &s) { std::string o; char b[16]; for (size_t i = 0; i < s.size();) { size_t n = 1 + rand() % 900; if (n > s.size() - i) n = s.size() - i; snprintf(b, sizeof b, "%zx\r\n", n); o += b + s.substr(i, n) + "\r\n"; i += n; } return o + "0\r\n\r\n"; }

static void show(const char *w, const uint8_t *p, int n) { if (p[9] == 6) fprintf(stderr, "%s %u %d>%d fl %02x seq %u ack %u win %d len %d\n", w, clk() % 100000, Web::get(p + 20), Web::get(p + 22), p[33], Web::get4(p + 24), Web::get4(p + 28), Web::get(p + 34), n - 20 - (p[32] >> 4) * 4); else fprintf(stderr, "%s %u protocol %d len %d\n", w, clk() % 100000, p[9], n); }
static uint32_t mostHeld = 0;
static int serve(int port) {                  // the main loop of the Pico, more or less, at 11520 characters a second
  signal(SIGPIPE, SIG_IGN); real = true; relay = &relayReal; int l = socket(AF_INET, SOCK_STREAM, 0), y = 1; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &y, 4);
  sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); if (bind(l, (sockaddr *)&a, sizeof a) || listen(l, 1)) { perror("port"); return 1; }
  static SlipOut<16384> so; static uint32_t sent = 0, from = 0;
  for (;;) {
    int c = accept(l, nullptr, nullptr); if (c < 0) return 1; fcntl(c, F_SETFL, O_NONBLOCK); setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &y, 4); SlipIn in; so.clear(); fprintf(stderr, "the Amiga is here\n"); from = clk(); sent = 0;
    for (;;) {
      uint8_t b[512]; int n = ::recv(c, b, sizeof b, 0); if (!n || (n < 0 && errno != EAGAIN)) break;
      for (int i = 0; i < n; i++) { int k = in.add(b[i]); if (k >= 28 && in.buf[0] == 0x45) { uint8_t *p = in.buf; int hl = 20; if (getenv("TRACE")) show("<", p, k);
          if (p[9] == 6 && !memcmp(p + 16, "\x0a\x4d\x00\x01", 4) && Web::get(p + 22) == 80) web.packet(p, hl, k);
          else if (p[9] == 17 && Web::get(p + 22) == 53 && k + 16 < 1000) {                                      // every name is 1.2.3.4: only the relay is tried here
            uint8_t t[6]; memcpy(t, p + 12, 4); memcpy(p + 12, p + 16, 4); memcpy(p + 16, t, 4); memcpy(t, p + 20, 2); memcpy(p + 20, p + 22, 2); memcpy(p + 22, t, 2);
            p[30] = 0x81; p[31] = 0x80; p[34] = 0; p[35] = 1; static const uint8_t A[16] = { 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4 }; memcpy(p + k, A, 16); k += 16;
            Web::set(p + 24, k - 20); Web::set(p + 26, 0); Web::set(p + 2, k); Web::set(p + 10, 0); Web::set(p + 10, ~Web::sum(p, 20)); so.add(p, k); }
          else if (p[9] == 1 && p[20] == 8) { p[20] = 0; uint8_t t[4]; memcpy(t, p + 12, 4); memcpy(p + 12, p + 16, 4); memcpy(p + 16, t, 4); p[22] = p[23] = 0; Web::set(p + 22, ~Web::sum(p + 20, k - 20)); so.add(p, k); } } }
      if (web.held() > mostHeld) { mostHeld = web.held(); fprintf(stderr, "held %u\n", mostHeld); }
      web.tick(); int was = relay->state; relay->step(); if (was == Relay::IDLE && relay->state != was) fprintf(stderr, "%6u ms  %s %s%s\n", clk() - from, relay->job.tls ? "https" : "http ", relay->job.host.c_str(), relay->job.path.c_str());
      for (Pkt &p : wire) { if (getenv("TRACE")) show(">", p.data(), p.size()); if (!so.add(p.data(), p.size()) && getenv("TRACE")) fprintf(stderr, "no room\n"); } wire.clear();
      static uint32_t t0 = 0; static double due = 0; if (!t0 || clk() - t0 > 200) t0 = clk(), due = 0; due += 0; static double rate = getenv("RATE") ? atof(getenv("RATE")) : 11.52; double may = (clk() - t0) * rate; if (!so.empty() && due <= may) { int k = so.take(b, 64); due += k; if (::send(c, b, k, 0) < 0 && errno != EAGAIN) break; sent += k; }
      if (n <= 0 && so.empty()) usleep(200);
    }
    ::close(c); fprintf(stderr, "the Amiga is gone\n");
  }
}
static int proxy(int port) {
  signal(SIGPIPE, SIG_IGN); real = true; relay = &relayReal; int l = socket(AF_INET, SOCK_STREAM, 0), y = 1; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &y, 4);
  sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); if (bind(l, (sockaddr *)&a, sizeof a) || listen(l, 9)) { perror("port"); return 1; } fcntl(l, F_SETFL, O_NONBLOCK);
  struct One { int fd; uint32_t seq, r; bool up, fin; uint32_t t0; size_t bytes; std::string todo, back; }; std::map<int, One> all; int next = 2000; uint32_t line = clk(); double budget = 0;
  for (;;) {
    int c = accept(l, nullptr, nullptr); if (c >= 0) { fcntl(c, F_SETFL, O_NONBLOCK); if (++next > 60000) next = 2000; all[next] = One{ c, 1000, 0, false, false, clk(), 0, "", "" }; give(next, 999, 0, 2, 8192, 960, ""); }
    for (auto &k : all) { One &o = k.second; char b[500]; int n; if (o.up && !o.fin && (n = ::recv(o.fd, b, sizeof b, 0)) > 0) { give(k.first, o.seq, o.r, 24, 8192, 0, std::string(b, n)); o.seq += n; } else if (o.up && n == 0 && !o.fin) { give(k.first, o.r ? o.seq : 0, o.r, 4, 0, 0, ""); Web::Conn *w = nullptr; for (auto &q : web.conn) if (q.used && q.port == k.first) w = &q; if (w) web.drop(*w); o.fin = true; o.back.clear(); } }
    web.tick(); int was = relay->state; relay->step(); if (was == Relay::IDLE && relay->state != was) fprintf(stderr, "[%s] ", Web::field(relay->job.head, "User-Agent:").c_str()), fprintf(stderr, "%s %s://%s%s\n", relay->job.method.c_str(), relay->job.tls ? "https" : "http", relay->job.host.c_str(), relay->job.path.c_str());
    std::vector<Pkt> w; w.swap(wire);
    for (Pkt &p : w) { uint8_t *q = &p[20]; int port = Web::get(q + 2), th = (q[12] >> 4) * 4, d = p.size() - 20 - th; auto f = all.find(port); if (f == all.end() || q[13] & 4) continue; One &o = f->second;
      if (q[13] & 2) { o.r = Web::get4(q + 4) + 1; o.up = true; give(port, o.seq, o.r, 16, 8192, 0, ""); continue; }
      if (Web::get4(q + 4) == o.r) { o.back.append((char *)q + th, d); o.r += d; o.bytes += d; if (q[13] & 1) { o.r++; o.fin = true; give(port, o.seq, o.r, 17, 8192, 0, ""); } } }
    budget += (clk() - line) * 11.0; line = clk(); if (budget > 400) budget = 400;                       // the speed of the cable
    for (auto i = all.begin(); i != all.end();) { One &o = i->second; if (!o.back.empty() && budget > 0) { int k = ::send(o.fd, o.back.data(), o.back.size() < 128 ? o.back.size() : 128, 0); if (k > 0) { o.back.erase(0, k); budget -= k; } else if (errno != EAGAIN) o.back.clear(), o.fin = true; }
      else if (o.back.empty() && !o.fin && o.r && o.bytes) give(i->first, o.seq, o.r, 16, 8192, 0, "");
      if (o.fin && o.back.empty()) { fprintf(stderr, "   %zu bytes in %.1f s\n", o.bytes, (clk() - o.t0) / 1000.0); ::close(o.fd); i = all.erase(i); } else ++i; }
    usleep(300);
  }
}
int main(int n, char **v) {
  web.other = other; std::string got;
  if (getenv("WHOLE")) relayReal.small = false;                        // photos as they are
  if (n > 2 && !strcmp(v[1], "serve")) return serve(atoi(v[2]));
  if (n > 2 && !strcmp(v[1], "proxy")) return proxy(atoi(v[2]));
  if (n > 1) {
    real = true; relay = &relayReal; std::string u = v[1];
    for (int i = 0; i < 6; i++) { if (!visit(2000 + i, "GET " + u + " HTTP/1.0\r\nHost: x\r\nUser-Agent: Mozilla/4.0 (compatible; AWeb/3.5; AmigaOS)\r\n\r\n", got, 0, 960, 8192, 500)) { fprintf(stderr, "did not finish\n"); return 1; }
      std::string to = Web::field(got.substr(0, got.find("\r\n\r\n") + 2), "Location:"); if (to.empty()) break; if (to[0] == '/') to = u.substr(0, u.find('/', 8)) + to; u = to; }
    fwrite(got.data(), 1, got.size(), stdout); return 0;
  }
  srand(1);
  auto ask = [&](const std::string &u, int loss = 0, const std::string &m = "GET", const std::string &b = "") { return visit(1024 + rand() % 60000, m + " " + u + " HTTP/1.0\r\nHost: a.b\r\nUser-Agent: Amiga-AWeb/3.5\r\nCookie: k=1\r\nAccept-Encoding: gzip\r\nProxy-Connection: x\r\n" + (b.empty() ? "" : "Content-Length: " + std::to_string(b.size()) + "\r\n") + "\r\n" + b, got, loss, 536, 4096, 300); };
  std::string raw; for (int i = 0; i < 60000; i++) raw += (char)rand();
  const std::string gif = "HTTP/1.1 200 OK\r\nContent-Type: image/gif\r\nContent-Length: 60000\r\n\r\n" + raw;
  fake.answer = gif; chk(ask("http://a.b/x.gif") && body(got) == raw, "a picture arrives unchanged");
  chk(fake.asked.find("Cookie: k=1") != std::string::npos && fake.asked.find("gzip") == std::string::npos && fake.asked.find("Proxy") == std::string::npos && fake.asked.compare(0, 12, "GET /x.gif H") == 0, "asks the website the right way");
  int good = 0; for (int i = 0; i < 40; i++) { fake.answer = i & 1 ? gif : "HTTP/1.1 200 OK\r\nContent-Type: image/gif\r\nTransfer-Encoding: chunked\r\n\r\n" + chunks(raw); good += ask("http://a.b/" + std::to_string(i), 10) && body(got) == raw; }
  chk(good == 40, "40 pictures with 10% lost each way, half of them in chunks"); printf("     %d of 40\n", good);
  fake.answer = "HTTP/1.1 301 Moved\r\nLocation: https://s.b/p\r\nContent-Length: 0\r\n\r\n"; fake.tlsAnswer = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nSet-Cookie: a=b; Path=/; Secure; SameSite=None\r\n\r\n<html><head><script>if (a<b) x('</div>')</script><style>p{}</style></head><body><p class=x>Caf\xc3\xa9 <a href=\"https://s.b/q?u=https%3A//z\">go</a><!-- > --><img data-src='https://s.b/i.png' src='data:x'></body></html>";
  chk(ask("http://s.b/p") && body(got) == "<html><head></head><body><p>Caf\xe9 <a href=\"http://s.b/q?u=http%3A//z\">go</a><img src=\"http://s.b/i.png\"></body></html>", "goes over to https by itself, and makes the page smaller"); if (fails) printf("%s\n", got.c_str());
  chk(got.find("Set-Cookie: a=b; Path=/\r\n") != std::string::npos, "cookies come back without https");
  int o = fake.opens; chk(ask("http://s.b/p") && fake.opens == o + 1 && fake.tls, "remembers which sites want https");
  fake.answer = "HTTP/1.1 302 Found\r\nLocation: https://www.t.b/\r\n\r\n"; chk(ask("http://t.b/") && got.find("Location: http://www.t.b/\r\n") != std::string::npos, "another address: the browser is told, as http"); chk(ask("http://www.t.b/") && fake.tls, "and that one is known to want https");
  fake.closed80 = true; chk(ask("http://c.b/") && fake.tls && body(got).size() > 50, "a site that only has https"); fake.closed80 = false;
  fake.down = true; chk(ask("http://d.b/") && got.find("502") != std::string::npos && got.find("d.b") != std::string::npos, "a site that is down gets a message"); fake.down = false;
  fake.tlsAnswer = fake.answer = "HTTP/1.1 301 M\r\nLocation: https://loop.b/\r\n\r\n"; chk(ask("http://loop.b/") && got.find("circles") != std::string::npos, "does not go round for ever");
  fake.answer = "HTTP/1.1 200 OK\r\nContent-Encoding: br\r\n\r\nxx"; chk(ask("http://z.b/") && got.find("packed") != std::string::npos, "a packed page gets a message");
  fake.answer = "HTTP/1.1 200 OK\r\n\r\nok"; chk(ask("http://f.b/form", 0, "POST", "a=1&b=2") && fake.asked.find("\r\n\r\na=1&b=2") != std::string::npos && fake.asked.find("Content-Length: 7") != std::string::npos && body(got) == "ok", "a form is sent on");
  chk(ask("http://10.77.0.1/s") && got.find("own page /s") != std::string::npos && ask("http://10.77.0.1") && got.find("own page /") != std::string::npos, "the settings page still works through the proxy");
  fake.answer = "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nX: " + std::string(30000, 'y') + "\r\nContent-Type: text/plain\r\n\r\nok"; chk(ask("http://h.b/") && body(got) == "ok" && got.size() < 200, "a heading of 30 KB");
  fake.answer = "junk\n\njunk"; chk(ask("http://j.b/") && got.find("no sense") != std::string::npos || got.find("hung up") != std::string::npos, "nonsense instead of an answer");
  if (FILE *f = fopen(getenv("PNG") ? getenv("PNG") : "", "rb")) {
    std::string p, g; char b[4096]; size_t k; while ((k = fread(b, 1, sizeof b, f)) > 0) p.append(b, k); fclose(f);
    { PngGif x; std::string o; for (size_t i = 0; i < p.size(); i += 777) { x.feed((const uint8_t *)p.data() + i, std::min<size_t>(777, p.size() - i)); while (o.clear(), x.run(o) == PngGif::AGAIN) g += o; g += o; } }
    good = 0; const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n";
    for (int i = 0; i < 12; i++) { fake.answer = i % 3 == 0 ? h + "Content-Length: " + std::to_string(p.size()) + "\r\n\r\n" + p : i % 3 == 1 ? h + "\r\n" + p : h + "Transfer-Encoding: chunked\r\n\r\n" + chunks(p); good += ask("http://p.b/a.png", i > 5 ? 8 : 0) && body(got) == g && got.find("image/gif") != std::string::npos && got.find("Content-Length") == std::string::npos; }
    chk(good == 12 && g.size() > 1000, "a PNG becomes a GIF, 12 ways"); printf("     %d of 12, %zu -> %zu\n", good, p.size(), g.size());
    fake.answer = h + "\r\n" + p.substr(0, p.size() / 2); chk(ask("http://p.b/a.png") && body(got) == g.substr(0, body(got).size()) && body(got).size() > 900, "half a PNG gives the first part");
    fake.answer = h + "\r\nnot a picture"; chk(ask("http://p.b/a.png") && got.find(" 415 ") != std::string::npos, "a PNG that is none gets a message");
    fake.free = 6000; fake.answer = h + "\r\n" + p; chk(ask("http://p.b/a.png") && got.find(" 415 ") != std::string::npos, "too little memory: no picture, no crash"); fake.free = 1000000;
    chk(visit(3333, "GET http://p.b/a.png HTTP/1.0\r\nUser-Agent: Amelinium/2.0\r\n\r\n", got, 0, 536, 4096, 300) && body(got) == p, "another browser gets the PNG itself");
  } else chk(false, "PNG=file.png is not set");
  if (FILE *f = fopen(getenv("JPG") ? getenv("JPG") : "", "rb")) {
    std::string p, g; char b[4096]; size_t k; while ((k = fread(b, 1, sizeof b, f)) > 0) p.append(b, k); fclose(f); const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n", n = "Content-Length: " + std::to_string(p.size()) + "\r\n\r\n";
    fake.answer = h + n + p; chk(ask("http://p.b/a.jpg"), "a photo"); g = body(got); good = 0; const uint32_t before = relay->photos;
    chk(g.size() < p.size() * 3 / 4 && g.size() > 1500 && !g.compare(0, 2, "\xff\xd8") && !g.compare(g.size() - 2, 2, "\xff\xd9") && got.find("Content-Length") == got.npos && got.find("Content-Type: image/jpeg") != got.npos, "is made smaller"); printf("     %zu -> %zu\n", p.size(), g.size());
    for (int i = 0; i < 12; i++) { fake.answer = i % 3 == 0 ? h + n + p : i % 3 == 1 ? h + "\r\n" + p : h + "Transfer-Encoding: chunked\r\n\r\n" + chunks(p); good += ask("http://p.b/" + std::to_string(i) + ".jpg", i) && body(got) == g; } chk(good == 12 && relay->photos == before + 12, "12 ways, with up to 11% lost: always the same");
    fake.answer = h + n + p.substr(0, p.size() / 2); chk(ask("http://p.b/h.jpg") && body(got).size() > 1500 && body(got).substr(0, 700) == g.substr(0, 700) && !body(got).compare(body(got).size() - 2, 2, "\xff\xd9"), "half a photo is still a picture");
    fake.free = 6000; fake.answer = h + n + p; chk(ask("http://p.b/a.jpg") && body(got).size() > g.size() && !body(got).compare(0, 2, "\xff\xd8"), "too little memory: the photo comes as it was"); fake.free = 1000000;
    relay->small = false; chk(ask("http://p.b/a.jpg") && body(got) == p, "switched off: untouched"); relay->small = true;
    fake.answer = h + "\r\n" + p.substr(0, 2) + std::string("\xff\xc2\0\x0b\x08\0\x40\0\x40\1\1\x11\0", 13) + raw.substr(0, 20000); chk(ask("http://p.b/a.jpg") && body(got) == fake.answer.substr(h.size() + 2), "a progressive one: untouched");
    fake.answer = h + "\r\nnot a picture"; chk(ask("http://p.b/a.jpg") && body(got) == "not a picture", "a photo that is none: untouched");
    good = 0; for (int i = 0; i < 60; i++) { std::string d = p; for (int m = 5; m--;) d[rand() % (i & 1 ? 700 : d.size())] = rand(); fake.answer = h + "\r\n" + d; good += ask("http://p.b/a.jpg"); } chk(good == 60 && !relay->photo, "60 spoiled photos");
  } else chk(false, "JPG=photo.jpg is not set");
  /* a browser that asks for 14 things at once: all come, whole, in some order */
  { std::string body14(9000, 'z'); fake.answer = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n\r\n" + body14; wire.clear();
    struct B { uint32_t s0, r = 0; bool up = false, fin = false; std::string got; uint32_t last = 0; } b[14]; int whole = 0; const std::string q = "GET http://m.b/x.jpg HTTP/1.0\r\n\r\n";
    for (int i = 0; i < 14; i++) b[i].s0 = rand() * 5u;
    for (int step = 0; step < 6000 && whole < 14; step++) {
      T += 50; web.tick(); relay->step();
      for (int i = 0; i < 14; i++) if (!b[i].fin && T - b[i].last > 3000) { b[i].last = T; if (!b[i].up) give(20000 + i, b[i].s0, 0, 2, 4096, 536, ""); else if (b[i].got.empty()) give(20000 + i, b[i].s0 + 1, b[i].r, 24, 4096, 0, q); }
      std::vector<Pkt> w; w.swap(wire);
      for (Pkt &p : w) { uint8_t *t = &p[20]; int i = Web::get(t + 2) - 20000, th = (t[12] >> 4) * 4, d = p.size() - 20 - th; if (i < 0 || i > 13) continue; B &c = b[i];
        if (t[13] & 4) { c.got = "thrown out"; continue; }
        if (t[13] & 2) { c.r = Web::get4(t + 4) + 1; c.up = true; give(20000 + i, c.s0 + 1, c.r, 24, 4096, 0, q); continue; }
        if (Web::get4(t + 4) != c.r || c.fin) continue;
        c.got.append((char *)t + th, d); c.r += d; if (t[13] & 1) { c.r++; c.fin = true; whole += body(c.got) == body14; }
        if (d || c.fin) give(20000 + i, c.s0 + 1 + q.size(), c.r, c.fin ? 17 : 16, 4096, 0, ""); }
    }
    chk(whole == 14, "14 pictures asked for at once all arrive"); if (whole != 14) printf("     %d of 14\n", whole); }
  fake.answer = ""; chk(ask("http://e.b/") && got.find("hung up") != std::string::npos, "a site that says nothing");
  good = 0; for (int i = 0; i < 20000; i++) { Slim s; std::string x, r; const char *w[] = { "<", ">", "\"", "'", "=", "/", "script", "<!--", "-->", " ", "a", "\xc3", "\xa9", "\xf0", "img src", "</", "https://", "style" }; for (int k = rand() % 60; k--;) x += w[rand() % 18]; s.add(x.data(), x.size(), r); good += r.size() < 2000; }
  chk(good == 20000, "20,000 pages of rubbish");
  { auto gz = [](const std::string &x) { z_stream z = {}; deflateInit2(&z, 6, 8, 31, 9, 0); std::string o(x.size() + 1000, 0); z.next_in = (Bytef *)x.data(); z.avail_in = x.size(); z.next_out = (Bytef *)&o[0]; z.avail_out = o.size(); deflate(&z, Z_FINISH); o.resize(z.total_out); deflateEnd(&z); return o; };
    std::string l = "<!doctype html><title>Z</title><body><nav>Menu</nav>"; for (int i = 0; i < 2500; i++) l += "<div class='x" + std::to_string(i * 7919 % 10007) + "'><p>line " + std::to_string(i * 7919 % 10007) + " <a href=https://z.b/p" + std::to_string(i) + ">go</a></p></div>"; const std::string z = gz(l), h = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n", e = h + "Content-Encoding: gzip\r\n", len = "Content-Length: " + std::to_string(z.size()) + "\r\n\r\n";
    fake.answer = h + "\r\n" + l; ask("http://y.b/"); const std::string want = body(got); int n = 0; chk(want.size() > 50000 && fake.asked.find("Encoding: gzip") != l.npos, "asks for packed pages");
    for (int i = 0; i < 9; i++) { fake.answer = i % 3 == 0 ? e + len + z : i % 3 == 1 ? e + "\r\n" + z : e + "Transfer-Encoding: chunked\r\n\r\n" + chunks(z); n += ask("http://y.b/", i) && body(got) == want && got.find("Content-Length") == l.npos && !relay->gz; } chk(n == 9, "a packed page, 9 ways: the same text"); if (n != 9) printf("     %d, %zu of %zu\n", n, body(got).size(), want.size());
    fake.answer = e + "\r\n" + z.substr(0, z.size() / 2); chk(ask("http://y.b/") && got.find("line") != l.npos && got.find("stopped here") != l.npos && !relay->gz, "half a packed page says so");
    n = 0; for (int i = 0; i < 100; i++) { std::string q = z; for (int k = 3; k--;) q[rand() % (i & 1 ? 300 : q.size())] = rand(); fake.answer = e + "\r\n" + q; n += ask("http://y.b/") && !relay->gz; } chk(n == 100, "100 spoiled packed pages");
    fake.answer = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Encoding: gzip\r\n\r\n" + gz(l); chk(ask("http://y.b/list.php") && body(got) == l, "packed text");
    fake.free = 80000; fake.answer = h + "\r\n" + l; chk(ask("http://y.b/") && body(got) == want && fake.asked.find("Encoding: identity") != l.npos, "too little memory: asks for a plain page"); fake.free = 1000000;
    n = 0; for (auto u : { "a.lha", "a.tar.gz", "a.jpg?x=1", "A.ADF", "x/b.txt" }) { ask(std::string("http://y.b/") + u); n += fake.asked.find("Encoding: identity") != l.npos; } for (auto u : { "", "a", "a/", "a.html", "a.php?f=x.lha", "wiki/St._Albans" }) { ask(std::string("http://y.b/") + u); n += fake.asked.find("Encoding: gzip") != l.npos; } chk(n == 11, "files come as they are, pages packed");
    auto t = [](std::string p) { Slim s; s.tall = s.simple = true; std::string o; s.add(p.data(), p.size(), o); return o; };
    chk(t("<img height=101 src=a.jpg width=200><img src=b.gif height=50>") == "<img width=\"200\" src=\"a.jpg\" height=\"51\"><img src=\"b.gif\" height=\"50\">" && t("<!doctype html><body><img src=a.png width=640 height=640>").find("width=320 height=160") != l.npos, "tall dots: photos half as high"); }
  { auto sim = [](const std::string &p, int piece = 100000, bool want = true) { Slim s; s.simple = want; s.site = "http://a.b"; s.address = "http://a.b/p?x=1&y=2"; std::string o; for (size_t i = 0; i < p.size(); i += piece) s.add(p.data() + i, std::min<size_t>(piece, p.size() - i), o); s.letters = 1000; s.end(o); size_t k = o.find("<hr>"); return k == o.npos ? o : o.substr(k + 4); };
    auto is = [&](const std::string &in, const std::string &out, const char *what) { const std::string p = "<!DOCTYPE html>\n<body>" + in, r = sim(p), q = sim(p, 1); chk(r == out && q == out, what); if (r != out || q != out) printf("     %s\n     %s\n", r.c_str(), q.c_str()); };
    is("<div><div>One <b>two</b> three</div></div><div></div><div>four</div>", "One <b>two</b> three<br>four", "simple: empty boxes go, the others become new lines");
    is("<header><nav><ul><li>Menu<li>Shop</ul></nav></header><nav>x<nav>y</nav>z</nav><main><header><h1 id=t>Head</h1></header><p>Text</p></main><footer>(c)</footer>", "<h1><a name=\"t\"></a>Head</h1><p>Text</p>", "simple: menus and footers go, headlines stay");
    is("<header>never closed<main><p>Text</main>", "<p>Text", "simple: a menu that is never closed");
    is("<a href=/x><svg></svg></a><a href='https://a.b/y?utm_source=q&amp;k=1#z'>go</a> <a href=https://a.bc/>on</a>", "<a href=\"/y?k=1#z\">go</a> <a href=\"http://a.bc/\">on</a>", "simple: empty links go, addresses get shorter");
    is("<img src=a.jpg width=1080 height=1920 alt=Tall><img src=b.png width=16 height=16><img src=c.jpg width=300 height=200>", "<img src=\"a.jpg\" width=180 height=320 alt=\"Tall\"><img src=\"c.jpg\" width=300 height=200>", "simple: photos fit the screen, tiny ones go");
    is("It&#x27;s &#8217;so&#8217; &amp; &lt;b&gt; &#60;i&#62; AT&T &copy &#", "It's 'so' &amp; &lt;b&gt; &lt;i&gt; AT&T &copy &#", "numbered letters");
    is("<a class='govuk-skip-link' href=#c>Skip</a><h3><a href=/n><p>News</p></a></h3><p>Caf\xc3\xa9 <span class='visually-hidden'>secret <span>x</span></span>end</p><p> </p><ul><li></li></ul>", "<h3><a href=\"/n\">News</a></h3><p>Caf\xe9 end</p>", "simple: hidden text and empty lines go");
    is("<form action=/s><input type=hidden name=a value=1><input name=q><button>Go</button></form><table><tr><td colspan=2>c</td></tr></table><pre> a\n  b</pre>", "<form action=\"/s\"><input type=\"hidden\" name=\"a\" value=\"1\"><input name=\"q\"></form><table><tr><td colspan=\"2\">c</td></tr></table><pre> a\n  b</pre>", "simple: forms, tables and typed text stay");
    is("<a href='/K\xc3\xbc' type=x>K\xc3\xbc</a><sup class='mw-ref reference'><a href=#c>[1]</a></sup> end <a href=/\xc3\xa9>e</a>", "<a href=\"/K%C3%BC\">K\xfc</a> end <a href=\"/%C3%A9\">e</a>", "accents in an address; no reference marks");
    std::string many; for (int i = 0; i < 15; i++) many += "<img src=p.jpg>"; many = sim("<!doctype html><body>" + many); chk(many.find("[photo]") != many.npos && many.rfind("<img") < many.find("[photo]"), "simple: the photos after the twelfth are links");
    const std::string old = "<html><body><nav>Menu</nav><p>Text</body>", o3 = "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01//EN\">" + old; chk(sim(old) == sim(old, 9, false) && sim(o3) == sim(o3, 9, false) && sim(old).find("Menu") != old.npos, "older pages stay as they are");
    fake.answer = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<!doctype html><title>T</title><body><nav>Menu</nav><p>Short"; chk(ask("http://w.b/a?b=1") && got.find("Menu") == got.npos && got.find("http://w.b/a?b=1&amp;pico=whole") != got.npos && got.find("little to read") != got.npos, "a simple page has a link to the whole one");
    chk(ask("http://w.b/a?b=1&pico=whole") && fake.asked.find("GET /a?b=1 H") == 0 && got.find("Menu") != got.npos && got.find("pico=whole") == got.npos, "and that gives the whole page"); chk(ask("http://w.b/a?pico=whole") && fake.asked.find("GET /a H") == 0, "also without other questions");
    relay->simple = false; chk(ask("http://w.b/a") && got.find("Menu") != got.npos, "switched off: whole pages"); relay->simple = true;
    int fine = 0; for (int i = 0; i < 20000; i++) { const char *w[] = { "<", ">", "\"", "=", "/", "<nav>", "</nav>", "<main>", " ", "a", "\xc3", "\xa9", "&", "#", "x27;", "<a href=", "</a>", "<p>", "</p>", "<li>", "<img src=", "<h1 id=q>", "</h1>", "<div class=navbox>", "</div>", "<ul>", "</ul>", "<title>", "</title>", "<b>", "</b>", "<td>", "?" }; std::string r = "<!doctype html>"; for (int k = rand() % 60; k--;) r += w[rand() % 33]; const std::string x = sim(r), y = sim(r, 1); fine += x == y; } chk(fine == 20000, "20,000 pages of rubbish, simple"); if (fine != 20000) printf("     %d\n", fine); }
  std::string d = fake.tlsAnswer = "", h1, h2; std::string pg = "<p>One &amp; two < three <b title='x>y'>four</b> \xe2\x80\x9cquoted\xe2\x80\x9d<script src=a/></script><svg><path d='1'/></svg><pre>  a  b</pre>"; { Slim s; s.add(pg.data(), pg.size(), h1); } { Slim s; for (char c : pg) s.add(&c, 1, h2); }
  chk(h1 == h2 && h1 == "<p>One &amp; two &lt; three <b>four</b> \"quoted\"<pre>  a  b</pre>", "the same in one piece or by the letter"); if (h1 != h2 || fails) printf("%s\n", h1.c_str());
  bool idle = true; for (auto &c : web.conn) idle &= !c.used || c.theirFin || c.id == 0 || !c.more; chk(idle && relay->state == Relay::IDLE, "nothing is left hanging");
  printf("%d failure(s)\n", fails); return fails > 0;
}
