/* g++ -O1 -fsanitize=address,undefined -o pt pocket-test.cpp -lssl -lcrypto -lz && JPG=photo.jpg ./pt      the page service for Skywave, with a pretend website, over a bad line
   ./pt serve 7802 [KB a second from the website]     for a real Skywave: real websites, and every byte goes through web.h as packets at the speed of the cable */
#include <functional>
#include <zlib.h>
#define main relay_main
#include "relay-test.cpp"
#undef main
#include "../pico/pico-modem/pocket.h"
static Pocket *pk;
/* the Amiga's end of an open line */
struct Line {
  uint16_t port; uint32_t s, una, r = 0; bool up = false, fin = false; std::string todo, got; uint32_t last = 0; int loss = 0, wnd = 4096, mss = 536; bool stopped = false;
  Line(uint16_t p) : port(p) { s = una = rand() * 3u; }
  bool lost() { return rand() % 100 < loss; }
  void tx(uint32_t q, int fl, const std::string &d = "", int m = 0) {
    if (lost()) return; Pkt p(40 + (m ? 4 : 0) + d.size()); int th = 20 + (m ? 4 : 0), n = p.size();
    p[0] = 0x45; Web::set(&p[2], n); p[8] = 64; p[9] = 6; uint8_t a[8] = { 10, 77, 0, 2, 10, 77, 0, 1 }; memcpy(&p[12], a, 8);
    uint8_t *t = &p[20]; Web::set(t, port); Web::set(t + 2, 7800); Web::set4(t + 4, q); Web::set4(t + 8, r); t[12] = th << 2; t[13] = fl; Web::set(t + 14, stopped ? 0 : wnd);
    if (m) { t[20] = 2; t[21] = 4; Web::set(t + 22, m); } memcpy(t + th, d.data(), d.size()); Web::set(t + 16, ~Web::sum(t, n - 20, Web::sum(&p[12], 8) + 6 + n - 20)); web.packet(&p[0], 20, n);
  }
  void tick() { if (last && clk() - last < 900) return; if (!up) { last = clk(); tx(s, 2, "", mss); } else if (!todo.empty()) { last = clk(); tx(una, 24, todo.substr(0, 400)); } }
  void say(const std::string &l) { todo += l + "\n"; last = 0; }
  void take(const Pkt &p) {
    const uint8_t *t = &p[20]; if (Web::get(t + 2) != port || Web::get(t) != 7800 || lost()) return; int n = p.size() - 20, th = (t[12] >> 4) * 4, d = n - th;
    chk0(Web::sum(t, n, Web::sum(&p[12], 8) + 6 + n) == 0xffff && d <= mss);
    if (t[13] & 4) { fin = true; return; } if (t[13] & 2) { if (!up) { r = Web::get4(t + 4) + 1; una = s + 1; up = true; last = 0; } tx(una, 16); return; } if (!up) return;
    uint32_t a = Web::get4(t + 8) - una; if (a && a <= todo.size()) { una += a; todo.erase(0, a); last = 0; }
    if (stopped) { tx(una, 16); return; }
    if (Web::get4(t + 4) == r) { got.append((const char *)t + th, d); r += d; if (t[13] & 1) { r++; fin = true; } } if (d || t[13] & 1) tx(una, 16);
  }
  static void chk0(bool ok) { if (!ok) { chk(false, "a good packet"); exit(1); } }
};
static void round(std::vector<Line *> l) { if (!real) T += 20; web.tick(); for (int i = 0; i < 4; i++) { if (!pk->busy()) relay->step(); if (relay->state == Relay::IDLE) pk->step(); } for (auto k : l) k->tick(); std::vector<Pkt> w; w.swap(wire); for (auto &p : w) for (auto k : l) k->take(p); }
/* the messages, taken apart and checked */
struct Seen { std::string text, address, title, status; int page = -1, ends = 0, height = 0, go = -1, links = 0, fields = 0; bool sound = true; int firstLink = 0, fieldId = 0, places = 0, linked = 0; };
struct Shot { int w = 0, h = 0, next = 0; std::string dots; bool ok = true; }; static std::map<int, Shot> shots;
static Seen look(std::string &g) {
  Seen s; while (g.size() >= 8) { const uint8_t *h = (const uint8_t *)g.data(); uint32_t n = Web::get4(h + 4); if (n > 5000 || h[1] > (*h == 'L')) { s.sound = false; return s; } if (g.size() < 8 + n) break; int pg = Web::get(h + 2); const uint8_t *p = h + 8, *e = p + n;
    if (*h == 'P') { std::string st = s.status; s = Seen(); s.status = st; s.page = pg; s.title.assign((const char *)p + 5, p[4]); s.address.assign((const char *)p + 5 + p[4], e - p - 5 - p[4]); s.height = Web::get(p); }
    else if (*h == 'D') while (p < e) { if (*p == 'T') { int k = p[12], l = Web::get(p + 10); s.text.append((const char *)p + 13, k); s.text += '\n'; if (l) { s.links++; if (!s.firstLink) s.firstLink = l; } p += 13 + k; } else if (*p == 'F') { s.fields++; s.fieldId = Web::get(p + 11); p += 14 + p[13]; } else if (*p == 'B') p += 10; else if (*p == 'I') { s.places++; if (Web::get(p + 11)) s.linked++; p += 13; } else { s.sound = false; break; } if (p > e) s.sound = false; }
    else if (*h == 'L') { std::string d(p, e); if (h[1]) { std::string o(Web::get4(p), 0); z_stream z = {}; inflateInit2(&z, -15); z.next_in = (Bytef *)p + 4; z.avail_in = n - 4; z.next_out = (Bytef *)&o[0]; z.avail_out = o.size(); int q = inflate(&z, Z_FINISH); inflateEnd(&z); if (q != Z_STREAM_END || z.total_out != o.size()) s.sound = false; d = o; }
      const uint8_t *b = (const uint8_t *)d.data(); Shot &t = shots[Web::get(b)]; t.w = Web::get(b + 2); t.h = Web::get(b + 4); if (Web::get(b + 6) != t.next || (d.size() - 8) % t.w) t.ok = false; t.next += (d.size() - 8) / t.w; t.dots += d.substr(8); for (size_t i = 8; i < d.size(); i++) if (b[i] < 32 || b[i] > 247) t.ok = false; }
    else if (*h == 'H') s.height = Web::get(p); else if (*h == 'V') s.go = Web::get(p); else if (*h == 'S') s.status.assign((const char *)p, n); else if (*h == 'E') s.ends++; else s.sound = false;
    g.erase(0, 8 + n); }
  return s;
}
static bool until(std::vector<Line *> l, Line &a, Seen &s, int most = 200000) { std::string all; s = Seen(); for (int i = 0; i < most; i++) { round(l); if (a.got.size() >= 8 && a.got.find(std::string("E\0", 2)) != std::string::npos) { std::string c = a.got; Seen t = look(c); if (t.ends) { s = t; a.got = c; return true; } } } return false; }

static int bridge(int port, int slow) {
  signal(SIGPIPE, SIG_IGN); real = true; relay = &relayReal; static struct Slow : Relay::Net { double kb = 0; uint32_t t = 0; double may = 0;
    bool open(const std::string &h, int p, bool s) override { t = clk(); may = 0; return site.open(h, p, s); } int read(uint8_t *d, int n) override { if (kb) { may += (clk() - t) * kb; t = clk(); if (may > 3000) may = 3000; if (may < 1) return 0; if (n > may) n = may; } int k = site.read(d, n); if (k > 0) may -= k; return k; } bool write(const std::string &d) override { return site.write(d); } void close() override { site.close(); } } sl; sl.kb = slow;
  pk = new Pocket(sl, web, clk); int l = socket(AF_INET, SOCK_STREAM, 0), y = 1; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &y, 4); sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_ANY); if (bind(l, (sockaddr *)&a, sizeof a) || listen(l, 2)) { perror("port"); return 1; }
  int next = 3000; for (;;) { int c = accept(l, 0, 0); if (c < 0) continue; fcntl(c, F_SETFL, O_NONBLOCK); Line ln(next++); ln.mss = 966; uint32_t t = clk(); double may = 0; bool gone = false; uint32_t was = pk->pages;
    while (!gone) { char b[500]; int n = ::recv(c, b, sizeof b, 0); if (!n || (n < 0 && errno != EAGAIN)) break; if (n > 0) { ln.todo.append(b, n); ln.last = 0; } round({ &ln }); if (ln.fin) break;
      may += (clk() - t) * 11.0; t = clk(); if (may > 400) may = 400; ln.stopped = ln.got.size() > 8000; if (!ln.got.empty() && may > 0) { int k = ::send(c, ln.got.data(), ln.got.size() < 128 ? ln.got.size() : 128, 0); if (k > 0) { ln.got.erase(0, k); may -= k; } else if (errno != EAGAIN) gone = true; }
      if (pk->pages != was) { was = pk->pages; fprintf(stderr, "%s: %u KB in %.1f s, height %d, links %d, pool %d\n", pk->url.c_str(), pk->lastKB, pk->lastMs / 1000.0, pk->r->y, pk->r->nlinks, pk->r->pooln); } usleep(200); }
    ln.tx(ln.una, 17); for (int i = 0; i < 50; i++) { web.tick(); pk->step(); } wire.clear(); ::close(c); }
}
int main(int n, char **v) {
  web.other = other; if (n > 2 && !strcmp(v[1], "serve")) return bridge(atoi(v[2]), n > 3 ? atoi(v[3]) : 0);
  srand(3); Pocket p(fake, web, clk); pk = &p; Seen s; printf("the reader needs %zu bytes\n", sizeof(Reader));
  Line a(2000); a.say("HELLO 2 430 200 50 100"); a.say("FAVS"); a.say("FAV https://x.y/\tName"); a.say("GO home");
  chk(until({ &a }, a, s) && s.title == "Start" && s.links == 4 && s.fields == 3 && s.sound, "the start page");
  const std::string head = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"; std::string pg = "<title>News &amp; more</title><nav><a href=/m>Menu</a></nav><main><h1>Big</h1><nav>no</nav><ul><li><a hreflang=fr href=/f>no</a></ul><h2 class='x sr-only'>no</h2><span class=\"visually-hidden y\">no<br>no</span><p class='not-sr-only'>shown <a href='#top'>plain</a><p>Caf\xc3\xa9 <a href='/one?a=1&amp;b=2'>first</a><script>no</script><form action=/find><input type=hidden name=k value=v><input name=q></form></main>";
  fake.tlsAnswer = head + "Transfer-Encoding: chunked\r\n\r\n" + chunks(pg); a.say("GO site.b/dir/"); chk(until({ &a }, a, s) && s.title == "News & more" && s.address == "https://site.b/dir/" && s.text.find("first") != s.text.npos && s.text.find("Caf\xe9") != s.text.npos && s.text.find("no") == s.text.npos && s.text.find("shown plain") != s.text.npos && s.links == 2 && s.go > 0 && s.sound && fake.tls, "a page in chunks, starting at its main part");
  chk(fake.asked.compare(0, 13, "GET /dir/ HTT") == 0 && fake.asked.find("Host: site.b\r\n") != std::string::npos, "asks for it the right way");
  int fid = s.fieldId, pgno = s.page; a.say("CLICK " + std::to_string(pgno) + " 2"); chk(until({ &a }, a, s) && fake.asked.compare(0, 18, "GET /one?a=1&b=2 H") == 0, "a click on a link");
  a.say("CLICK " + std::to_string(pgno) + " 1"); a.say("BACK"); chk(until({ &a }, a, s) && s.address == "https://site.b/dir/", "a click on a page that has gone is ignored, and Back");
  a.say("SET " + std::to_string(s.page) + " " + std::to_string(fid) + " 1 two words&"); chk(until({ &a }, a, s) && fake.asked.compare(0, 34, "GET /find?k=v&q=two%20words%26 HTT") == 0, "a search on the page"); if (fails) printf("%s\n", fake.asked.c_str());
  a.say("BACK"); until({ &a }, a, s); a.say("FWD"); chk(until({ &a }, a, s) && s.address.find("find?") != s.address.npos, "Forward"); a.say("RELOAD"); chk(until({ &a }, a, s), "Reload"); a.say("SIZE 200 100 150"); chk(until({ &a }, a, s), "another size"); a.say("SIZE 900 200 100"); until({ &a }, a, s);
  a.say("GO how tall is ben nevis"); chk(until({ &a }, a, s) && fake.host == "en.wikipedia.org" && fake.asked.find("&search=how%20tall%20is%20ben%20nevis ") != std::string::npos, "words are looked up");
  fake.tlsAnswer = head + "\r\n<a href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fr.b%2Fx%3Fy%3D1&amp;rut=zz\">result</a>"; a.say("GO some words"); until({ &a }, a, s); a.say("CLICK " + std::to_string(s.page) + " 1"); chk(until({ &a }, a, s) && s.address == "https://r.b/x?y=1", "a search result goes straight to its website");
  auto one = [&](const char *u, const std::string &r) { fake.tlsAnswer = fake.answer = r; a.say(std::string("GO ") + u); return until({ &a }, a, s) && s.sound; };
  chk(one("j.b", head + "Content-Length: 11\r\n\r\n<p>one two!") && s.text == "one two!\n", "a page with its length"); chk(one("j.b", "HTTP/1.1 302 F\r\nLocation: /again\r\n\r\n") && s.text.find("circles") != s.text.npos, "round in circles");
  chk(one("j.b", "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n\r\nxx") && s.text.find("picture or a file") != s.text.npos, "a picture"); chk(one("j.b", "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\nxx") && s.text.find("packed") != s.text.npos, "a packed page");
  chk(one("j.b", "junk\n\njunk") && s.text.find("no sense") != s.text.npos, "nonsense"); chk(one("j.b", "") && s.text.find("hung up") != s.text.npos, "silence"); chk(one("j.b/a.txt", "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\na < b\n<b>two") && s.text.find("<b>two") != s.text.npos, "plain text"); chk(one("http://!!", "x") && s.text.find("cannot be right") != s.text.npos, "a wrong address");
  chk(one("j.b", head + "X: " + std::string(30000, 'y') + "\r\n\r\n<p>ok") && s.text == "ok\n", "a heading of 30 KB"); chk(one("j.b", "HTTP/1.1 100 C\r\n\r\n" + head + "\r\n<p>ok") && s.text == "ok\n", "100 go on");
  fake.down = true; chk(one("j.b", "") && s.text.find("does not answer") != s.text.npos && s.address == "http://j.b", "a site that is down: https, then http"); fake.down = false;
  { const std::string whole = head + "Transfer-Encoding: chunked\r\n\r\n9\r\n<p>first \r\n6\r\nsecond\r\n0\r\n\r\n"; auto twice = [&](const std::string &part, const std::string &then) { fake.tlsAnswer = part; int o = fake.opens; a.say("GO cut.b"); for (int i = 0; i < 4000 && fake.opens < o + 2; i++) round({ &a }); fake.tlsAnswer = then; bool ok = until({ &a }, a, s); return ok && fake.opens == o + 2; };
    chk(twice(whole.substr(0, whole.size() - 12), whole) && s.text == "first second\n", "a page that was cut short is asked for again"); chk(twice("", whole) && s.text == "first second\n", "and one that never began");
    chk(twice(whole.substr(0, whole.size() - 12), whole.substr(0, whole.size() - 12)) && s.text.find("stopped here") != s.text.npos && s.text.find("first") != s.text.npos, "cut short twice: it says so");
    std::string l = "<p>a", m; for (int i = 0; i < 900; i++) l += "<p>line"; l += "<script>half"; int o = fake.opens; chk(one("j.b", head + "Content-Length: 99999\r\n\r\n" + l) && fake.opens == o + 1 && s.text.find("stopped here") != s.text.npos, "a long one is kept, and says so"); }
  if (FILE *f = fopen(getenv("JPG") ? getenv("JPG") : "", "rb")) {                             /* pictures */
    std::string j; char b[4096]; size_t k; while ((k = fread(b, 1, sizeof b, f)) > 0) j.append(b, k); fclose(f); const std::string jh = "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n"; std::string pp = "<h1>P</h1>"; for (int i = 0; i < 9; i++) pp += "<p>story<a href=/s><img src='http://p.b/" + std::to_string(i) + ".jpg?x=1&amp;y=2' width=240 height=135></a>"; pp += "<img src=http://p.b/x.png width=99 height=99><img src=http://p.b/y.jpg width=9 height=9>";
    auto load = [&](const std::string &pic, int more = 3000) { fake.tlsAnswer = head + "Content-Length: " + std::to_string(pp.size()) + "\r\n\r\n" + pp; fake.answer = pic; shots.clear(); a.say("GO pics.b"); bool ok = until({ &a }, a, s); Seen t = s; for (int i = 0; i < more; i++) round({ &a }); Seen u = look(a.got); return ok && u.sound && t.sound; }; auto whole = [&] { int n = 0; for (auto &x : shots) n += x.second.ok && x.second.next == x.second.h && x.second.w == 240 && x.second.h == 135; return n; };
    chk(load(jh + "\r\n" + j) && s.places == 0 && shots.empty(), "an old Skywave gets no pictures"); a.say("HELLO 2 900 200 100 100 1");
    chk(load(jh + "Content-Length: " + std::to_string(j.size()) + "\r\n\r\n" + j) && s.places == 9 && s.linked == 9 && whole() == 2 && shots.size() == 2 && fake.asked.find("GET /1.jpg?x=1&y=2 H") == 0, "the pictures that can be seen come, and no others"); std::string dots = shots[1].dots;
    a.say("SEE " + std::to_string(s.page) + " 1000 200"); for (int i = 0; i < 4000; i++) round({ &a }); look(a.got); chk(whole() > 4 && whole() < 9 && shots.count(7), "and more after scrolling"); 
    int g = 0; for (int i = 0; i < 6; i++) { a.loss = i * 3; g += load(i & 1 ? jh + "\r\n" + j : jh + "Transfer-Encoding: chunked\r\n\r\n" + chunks(j), 12000) && whole() == 2 && shots[1].dots == dots; } a.loss = 0; chk(g == 6, "whole with up to 15% lost, in chunks or not");
    chk(load("HTTP/1.1 404 No\r\nContent-Type: text/html\r\n\r\nno") && shots.empty() && load("HTTP/1.1 200 OK\r\nContent-Type: image/webp\r\n\r\nRIFF") && shots.empty() && load("") && shots.empty() && !p.busy() && !p.jp, "pictures that are not there, or of another kind");
    chk(load(jh + "\r\n" + j.substr(0, j.size() / 2)) && whole() == 0 && shots[1].next > 20 && shots[1].ok && !p.busy(), "half a picture"); g = 0; for (int i = 0; i < 150; i++) { std::string q = j; for (int n = 5; n--;) q[rand() % (i & 1 ? 700 : q.size())] = rand(); g += load(jh + "\r\n" + q, 500); } chk(g == 150, "150 spoiled pictures");
    g = 0; for (int i = 0; i < 40; i++) { load(jh + "\r\n" + j, 1 + i * 2); a.got.clear(); std::string keep = fake.tlsAnswer; a.say("GO home"); a.stopped = false; std::string all; for (int q = 0; q < 1500; q++) round({ &a }); g += p.r && !strcmp(p.r->title, "Start") && !p.jp; a.got.clear(); } chk(g == 40, "leaving while a picture comes"); a.say("HELLO 2 900 200 50 100");
  } else chk(false, "JPG=photo.jpg is not set");
  std::string big = "<h1>Long</h1>"; int words = 0; for (int i = 0; i < 6000; i++) { big += "<p><a href=/page/" + std::to_string(i) + ">word" + std::to_string(i) + "</a> and some more of it"; words++; }
  int good = 0; for (int i = 0; i < 6; i++) { a.loss = i * 3; good += one("big.b", head + "\r\n" + big.substr(0, 150000)) && s.text.find("word2500 and") != s.text.npos && s.title.empty(); } a.loss = 0; chk(good == 6, "a long page whole, with up to 15% lost each way"); if (good != 6) printf("  %d %s %zu\n", good, s.title.c_str(), s.text.size());
  chk(one("big.b", head + "\r\n" + big) && s.height <= 65000 && s.ends == 1, "a page that is too long is cut");
  fake.tlsAnswer = head + "\r\n" + big; a.say("GO big.b"); for (int i = 0; i < 40; i++) round({ &a }); fake.answer = head + "\r\n<p>short"; int o = fake.opens; a.say("GO http://small.b"); chk(until({ &a }, a, s) && s.text == "short\n" && fake.opens == o + 1, "changing your mind half way");
  fake.tlsAnswer = head + "\r\n" + big; a.say("GO big.b"); for (int i = 0; i < 40; i++) round({ &a }); a.stopped = true; for (int i = 0; i < 6000; i++) round({ &a }); size_t held = web.held(); a.stopped = false; chk(until({ &a }, a, s) && s.ends && s.sound && held < 7500, "the Amiga is busy for two minutes: nothing is lost"); printf("     %zu bytes held\n", held);
  for (int i = 0; i < 40000; i++) round({ &a }); a.say("GO home"); chk(until({ &a }, a, s), "still there after 13 quiet minutes");
  std::string got; fake.answer = "HTTP/1.1 200 OK\r\n\r\nok"; bool v1 = true; { fake.tlsAnswer = head + "\r\n" + big.substr(0, 60000); a.say("GO big.b"); for (int i = 0; i < 9; i++) round({ &a }); uint32_t q = 77, r0 = 0; std::string g; bool up = false, fin = false; const std::string rq = "GET http://a.b/x HTTP/1.0\r\n\r\n";      /* AWeb asks for something meanwhile */
    for (int i = 0; i < 100000 && !fin; i++) { T += 20; web.tick(); if (!pk->busy()) relay->step(); if (relay->state == Relay::IDLE) pk->step(); a.tick(); if (i % 100 == 0) { if (!up) give(2000, q, 0, 2, 4096, 536, ""); else if (g.empty()) give(2000, q + 1, r0, 24, 4096, 0, rq); } std::vector<Pkt> w; w.swap(wire); for (auto &k : w) { uint8_t *t = &k[20]; if (Web::get(t) == 7800) { a.take(k); continue; } int th = (t[12] >> 4) * 4, d = k.size() - 20 - th; if (t[13] & 2) { r0 = Web::get4(t + 4) + 1; up = true; continue; } if (Web::get4(t + 4) == r0) { g.append((char *)t + th, d); r0 += d; if (t[13] & 1) { fin = true; r0++; } give(2000, q + 1 + rq.size(), r0, 16, 4096, 0, ""); } } }
    v1 = body(g) == "ok"; } chk(v1 && until({ &a }, a, s), "AWeb and Skywave at once, even with the same port number, take turns");
  p.rest(); chk(p.r == nullptr, "the memory comes back for an update"); a.say("CLICK 1 1"); chk(until({ &a }, a, s) && s.address == "https://big.b", "and the next click loads the page again");
  Line b(2001); b.say("HELLO 2 600 300 100 100"); b.say("GO home"); chk(until({ &a, &b }, b, s) && s.title == "Start", "Skywave started again after a crash gets the line"); b.tx(b.una, 17); for (int i = 0; i < 100; i++) round({ &b }); chk(b.fin && !p.r && !p.busy(), "goodbye, and the memory is free again");
  Line c(2002); c.say("HELLO 2 600 300 100 100"); c.say("GO home"); until({ &c }, c, s); good = 0; const char *w[] = { "<", ">", "\"", "'", "=", "/", "script", "<!--", "-->", " ", "a", "\xc3", "\xa9", "\xf0", "<a href=x>", "</", "&", "&#", "9999;", "<form action=q method=get>", "<input name=z>", "<ul>", "<li>", "</ul>", "<h1>", "<pre>", "\n", "<title>", "<hr>", "<base href=//>", "http://" };
  for (int i = 0; i < 1500; i++) { std::string x; for (int k = rand() % 400; k--;) x += w[rand() % 31]; fake.tlsAnswer = head + "\r\n" + x; c.say("GO r.b"); good += until({ &c }, c, s) && s.sound; } chk(good == 1500, "1,500 pages of rubbish"); if (good != 1500) printf("  %d\n", good);
  for (int i = 0; i < 1500; i++) { std::string x; for (int k = rand() % 60; k--;) x += (char)(rand() % 6 ? 32 + rand() % 90 : rand()); c.say(x); } c.say("GO home"); for (int i = 0; i < 4000; i++) round({ &c }); c.got.clear(); c.say("GO home"); chk(until({ &c }, c, s) && s.title == "Start", "rubbish from the Amiga");
  c.tx(c.una, 17); for (int i = 0; i < 100; i++) round({ &c }); free(p.r); printf("%d failure(s)\n", fails); return fails > 0;
}
