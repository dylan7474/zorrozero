/* The pocket helper of Skywave, the web browser for the Amiga. Skywave has one open line to 10.77.0.1, port 7800, and asks for pages on it.
   Here they are fetched, unpacked (gunzip.h) and read as they stream past (reader.h) and sent on as text, links, search fields and pictures (jpeg.h, pngif.h): no layout.
   It takes turns with the relay: two secure connections do not fit in the memory. Plain C++ with no Arduino calls: test/pocket-test.cpp.

   Skywave -> Pico, lines of text:  HELLO 2 width height yscale zoom | SIZE width height zoom | GO address | CLICK page id | SET page id submit text | BACK | FWD | RELOAD | SEE page y height.  A 1 after the zoom: pictures too
   Pico -> Skywave:  u8 type, u8 0, u16 page, u32 length, content.   P new page  D things to draw  H page height  V go to row  S status  E complete
   A 1 instead of the 0: squeezed (raw deflate, with the real length in front). D and L are
   L rows of a picture, squeezed (raw deflate, the real length in front): u16 number, width, height, first row, then a colour for each dot */
#pragma once
#include "relay.h"
#include "reader.h"
#include "jpeg.h"
#include "squeeze.h"
#include "gunzip.h"

struct Pocket {
  enum { MOST = 1000, KEEP = 8, JUMPS = 8, LINE = 1200 }; enum { IDLE, HEAD, BODY };
  Relay::Net &net; Web &web; uint32_t (*now)();
  static Pocket *me;                          // reader.h calls back without saying who
  Reader *r = nullptr; uint32_t id = 0, heardId = 0; int page = 0, state = IDLE;
  int w = 600, ph = 300, zoom = 100; bool tall = false;
  std::string typed, want, url, line, to, type; bool again = false, second = false, bare = false, wanted = false, longLine = false;    // to = where the website sends us
  std::string hist[KEEP]; int at = -1, top = -1;
  bool chunked = false, counted = false, packed = false, text = false; uint32_t left = 0, last = 0, began = 0, told = 0; int chunk = 0, jumps = 0, status = 0; std::string size;
  uint8_t buf[MOST]; int have = 0, used = 0;
  bool pics = false, ending = false; int pic = 0, viewY = 0; Jpeg *jp = nullptr; PngGif *pg = nullptr; Squeeze *sq = nullptr; uint8_t *dots = nullptr; int pw = 0, phh = 0, row0 = 0, rows = 0; uint32_t picsDone = 0, picMs = 0;    // the picture on its way
  Gunzip *gz = nullptr; bool gzipped = false, held = false, alive = false, skim = false; uint32_t heldAt = 0;       // held: this website was still on the line from the picture before
  uint32_t (*micro)() = nullptr; struct Times { uint32_t open, work, room, all; } t = {}, pageT = {}, picT = {}; uint32_t fullAt = 0;     // where the time goes: ms, but work in microseconds
  uint32_t us() { return micro ? micro() : 0; }
  uint32_t pages = 0, lastKB = 0, lastMs = 0;  // for the settings page
  Pocket(Relay::Net &n, Web &v, uint32_t (*clock)()) : net(n), web(v), now(clock) { me = this; web.heard = heard; }

  static void out(char t, const unsigned char *d, int n) {
    if (t == 'D' && n > 150 && me->sq) {      // packed for the slow cable
      std::string m(n + 8, 0); int k = squeeze(me->sq, d, n, (uint8_t *)&m[12], n - 4);
      if (k) { const char h[12] = { t, 1, (char)(me->page >> 8), (char)me->page, 0, 0, (char)(k + 4 >> 8), (char)(k + 4), 0, 0, (char)(n >> 8), (char)n }; memcpy(&m[0], h, 12); m.resize(12 + k); me->web.feed(me->id, m); return; }
    }
    std::string m; m.reserve(n + 8); const char h[8] = { t, 0, (char)(me->page >> 8), (char)me->page, 0, (char)(n >> 16), (char)(n >> 8), (char)n };
    m.append(h, 8); if (n) m.append((const char *)d, n); me->web.feed(me->id, m);
  }
  /* ---- pictures: after the page, one at a time, and only those that can be seen ---- */
  static void picRow(int y, const uint8_t *c) {
    static const uint8_t T[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 }; Pocket &p = *me; uint8_t *d = p.dots + 8 + p.rows * p.pw; if (!p.rows) p.row0 = y;
    for (int x = 0; x < p.pw; x++, c += 3) { int t = T[(y & 3) * 4 + (x & 3)] * 16; d[x] = 32 + (c[0] * 5 + t >> 8) * 36 + (c[1] * 5 + t >> 8) * 6 + (c[2] * 5 + t >> 8); }
    if (++p.rows * p.pw + p.pw + 8 > SQ_IN || y == p.phh - 1) p.sendRows();
  }
  void sendRows() {
    uint8_t *d = dots; int n = 8 + rows * pw; const int v[4] = { pic, pw, phh, row0 }; for (int i = 0; i < 4; i++) { d[i * 2] = v[i] >> 8; d[i * 2 + 1] = v[i]; } rows = 0;
    uint8_t *o = dots + SQ_IN; int k = squeeze(sq, d, n, o + 12, SQ_IN); bool raw = !k; if (raw) { k = n; memcpy(o + 12, d, n); }
    const int len = raw ? k : k + 4; uint8_t *h = raw ? o + 4 : o; h[0] = 'L'; h[1] = !raw; h[2] = page >> 8; h[3] = page; h[4] = 0; h[5] = 0; h[6] = len >> 8; h[7] = len; if (!raw) { h[8] = h[9] = 0; h[10] = n >> 8; h[11] = n; }
    web.feed(id, std::string((const char *)h, 8 + len));
  }
  bool picBegin() {                           // it has come, and what it says it is counts, not its name
    const bool png = Relay::has(type, "image/png"); if (!png && !Relay::has(type, "image/jp")) return false;
    void *m = malloc(png ? sizeof(PngGif) : sizeof(Jpeg)); if (!m) return false;
    if (png) { pg = new (m) PngGif; pg->to(picRow, pw, phh); } else { jp = (Jpeg *)m; jp_open(jp, picRow, pw, phh); } return true;
  }
  /* as jp_feed(): 0 = needs more, 1 = done, 2 = again, less = no good */
  int picStep() {
    if (jp) return jp_feed(jp, nullptr, 0, ending);
    if (pg->possible > 0 && !pg->started && (!pg->prepare() || net.memory() < 6000)) return JP_MEMORY;
    std::string none; PngGif::Result k = pg->run(none); return k == PngGif::DONE ? JP_DONE : k == PngGif::AGAIN ? 2 : k == PngGif::BAD || ending ? JP_BAD : JP_MORE;
  }
  bool nextPic() {                            // begins the next one that can be seen, or is just below
    if (!pics || !r) return false;
    for (int far = 1; far < 3; far++) for (int i = 1; i <= r->npics; i++) { uint8_t *e = (uint8_t *)r->pool + r->pic[i]; int y = e[2] << 8 | e[3], h = e[6] << 8 | e[7]; if (e[1] || y + h <= viewY || y >= viewY + ph * far) continue;
        e[1] = 1; static char u[512]; rd_join(u, sizeof u, r->base, (char *)e + 8); pw = e[4] << 8 | e[5]; phh = h; rows = 0;
        if (!sq) sq = (Squeeze *)malloc(sizeof(Squeeze)); dots = (uint8_t *)malloc(SQ_IN * 2 + 16); if (!sq || !dots) { picFree(); if (!net.held.empty()) { net.close(); e[1] = 0; } else { picsLost++; lostWhy = "too little memory"; } return false; }
        pic = i; url = u; jumps = 0; second = true; ending = false; began = now(); t = {}; start(); return true; }
    if (!net.held.empty() && now() - heldAt > 4000) net.close();
    return false;
  }
  void picFree() { if (jp) jp_close(jp); free(jp); if (pg) { pg->~PngGif(); free(pg); pg = nullptr; } free(sq); free(dots); jp = nullptr; sq = nullptr; dots = nullptr; pic = 0; ending = false; }
  static constexpr const char *LITTLE = "too little memory"; int retried = 0;
  uint32_t picsLost = 0; std::string lostWhy;      // for the settings page
  void picEnd(bool ok, const std::string &why = "") {
    if (!ok && why == LITTLE && r && pic && pic != retried) { retried = pic; ((uint8_t *)r->pool + r->pic[pic])[1] = 0; stop(); return; }      // once more, with a new connection and nothing else in the memory
    if (!ok) { picsLost++; lostWhy = why == LITTLE ? why + ", " + std::to_string(net.memory() / 1024) + " KB free" : why; }
    const bool keep = ok && alive && counted && !left && used == have; std::string site = origin; if (ok) { picsDone++; picMs = now() - began; t.all = picMs; picT = t; }
    if (keep) { picFree(); idle(); net.held = site; heldAt = now(); } else stop();
  }
  void say(const std::string &s) { out('S', (const unsigned char *)s.data(), s.size()); }
  bool busy() { return state != IDLE || again; }

  /* ---- what Skywave says. Only noted here: the work is done in step() ---- */
  static void heard(uint32_t who, const char *d, size_t n) {
    Pocket &p = *me; if (who != p.heardId) { p.heardId = who; p.typed.clear(); p.longLine = false; p.wanted = false; p.at = p.top = -1; }
    while (n--) { char c = *d++;
      if (c == '\n') { if (!p.longLine) p.command(p.typed.c_str()); p.typed.clear(); p.longLine = false; }
      else if (c == '\r') ; else if (p.typed.size() < LINE) p.typed += c; else p.longLine = true; }
  }
  void open(const std::string &u) { want = u; wanted = true; }
  void visit(std::string u) {
    size_t g = u.find("duckduckgo.com/l/?uddg="); if (g != u.npos) { std::string v = formValue(u.substr(g + 18), "uddg"); if (v.find("://") != v.npos) u = v; }      // its results go by way of a page with a script
    if (at < KEEP - 1) at++; else for (int i = 1; i < KEEP; i++) hist[i - 1] = hist[i];
    hist[at] = u; top = at; open(u);
  }
  static std::string search(const char *l) { std::string u = "https://en.wikipedia.org/w/index.php?fulltext=1&search=";      /* the big search sites take us for a robot */ char b[4]; for (; *l && u.size() < 480; l++) if (isalnum((uint8_t)*l)) u += *l; else { snprintf(b, sizeof b, "%%%02X", (uint8_t)*l); u += b; } return u; }
  void command(const char *l) {
    int a, b, c, d;
    if (int e = 0; sscanf(l, "HELLO 2 %d %d %d %d %d", &a, &b, &c, &d, &e) >= 4) { pics = e == 1; tall = c < 75; sizes(a, b, d); }
    else if (sscanf(l, "SIZE %d %d %d", &a, &b, &d) == 3) { sizes(a, b, d); if (at >= 0) open(hist[at]); }
    else if (!strncmp(l, "GO ", 3)) { l += 3; if (strlen(l) > 500) return; if (!strcmp(l, "home") || strstr(l, "://")) visit(l); else if (strchr(l, '.') && !strchr(l, ' ')) visit(l); else visit(search(l)); }
    else if (sscanf(l, "SEE %d %d", &a, &b) == 2) { if (a == page) viewY = b; }
    else if (sscanf(l, "CLICK %d %d", &a, &b) == 2) follow(a, b, "");
    else if (sscanf(l, "SET %d %d %d%n", &a, &b, &c, &d) == 3) { l += d; if (*l == ' ') l++; if (c) follow(a, b, l); }
    else if (!strcmp(l, "BACK")) { if (at > 0) open(hist[--at]); } else if (!strcmp(l, "FWD")) { if (at < top) open(hist[++at]); } else if (!strcmp(l, "RELOAD")) { if (at >= 0) open(hist[at]); }
  }
  void follow(int p, int n, const char *t) { static char u[512]; if (r && p == page && rd_follow(r, n, t, u, sizeof u)) visit(u); else if (!r && at >= 0) open(hist[at]); }
  void sizes(int a, int b, int z) { w = a < 100 ? 100 : a > 2000 ? 2000 : a; ph = b < 40 ? 40 : b > 2000 ? 2000 : b; zoom = z < 50 ? 50 : z > 300 ? 300 : z; }

  /* ---- pages of our own ---- */
  void begin(const char *address) { page = (page + 1) & 0x7fff; rd_open(r, out, address, w, ph, zoom, tall); if (!sq && net.memory() > sizeof(Squeeze) + 12000) sq = (Squeeze *)malloc(sizeof(Squeeze)); r->wantpics = pics; viewY = 0; retried = 0; }
  void own(const char *address, const std::string &h) { begin(address); rd_feed(r, h.data(), h.size()); rd_end(r); free(sq); sq = nullptr; r = rd_shrink(r); }
  void home() { own("", "<title>Start</title><h1>Skywave Pico</h1><p><b>Wikipedia</b><form action=\"https://en.wikipedia.org/w/index.php\"><input type=hidden name=fulltext value=1><input name=search></form><p><b>Wiby</b>: small, simple websites<form action=\"https://wiby.me/\"><input name=q></form>"
    "<p><b>DuckDuckGo</b>: everything, but it may take the Pico for a robot<form action=\"https://html.duckduckgo.com/html/\"><input name=q></form><h3>Try these</h3><ul><li><a href=\"https://www.bbc.co.uk/news\">BBC News</a>"
    "<li><a href=\"https://en.wikipedia.org/wiki/Amiga\">Wikipedia: Amiga</a><li><a href=\"https://news.ycombinator.com/\">Hacker News</a><li><a href=\"https://aminet.net/\">Aminet</a></ul><p>Your Pico fetches these pages by itself: text, links, searching and photos."); }
  std::string origin;
  void stop() { if (pic) picFree(); free(sq); sq = nullptr; net.close(); idle(); }
  void idle() { free(gz); gz = nullptr; gzipped = skim = false; fullAt = 0; state = IDLE; have = used = 0; empty(line); empty(to); empty(type); empty(size); }
  void sorry(const char *what, const char *more) { if (pic) { picEnd(false, what); return; } stop(); own(url.c_str(), "<title>Sorry</title><h1>" + std::string(what) + "</h1><p>" + html(url) + "<p>" + more); }

  /* Gives the memory back, for the update from GitHub. The next click loads the page again */
  void rest() { if (!busy()) { if (!net.held.empty()) net.close(); free(r); r = nullptr; } }

  void start() {
    std::string host, path; int port; bool tls;
    line.clear(); to.clear(); type.clear(); size.clear(); chunked = counted = packed = text = gzipped = skim = alive = false; chunk = 0; left = 0; status = 0; have = used = 0; last = now();
    if (url.size() > 500 || !Relay::split(url, tls, host, port, path)) { sorry("That address cannot be right", "Is there a letter wrong in it?"); return; }
    if (!pic) say("Asking " + host + "...");
    origin = std::to_string(tls) + host + ":" + std::to_string(port); held = pic && net.held == origin; if (!held && !net.held.empty()) net.close();
    if (!pic && !gz && net.memory() > 38000 + 46000) gz = Gunzip::make(32768); if (gz) gz->open();       // room for it and for a secure connection
    uint32_t t0 = now(); bool on = held || net.open(host, port, tls); if (!on && gz) { free(gz); gz = nullptr; on = net.open(host, port, tls); }        /* perhaps it was the memory */ t.open += now() - t0;
    if (!on) { if (bare) { bare = false; stop(); url.erase(4, 1); start(); return; } std::string y = net.why; sorry("The website does not answer", y.empty() ? "Is the name right? The website may also be down, or ask for a newer kind of encryption than the Pico has." : y.c_str()); return; }
    if (!net.write("GET " + path + " HTTP/1.1\r\nHost: " + host + (port == (tls ? 443 : 80) ? "" : ":" + std::to_string(port)) + "\r\nUser-Agent: Mozilla/5.0 (Skywave)\r\nAccept: " + (pic ? "image/jpeg, image/png" : "text/html, text/plain;q=0.9, */*;q=0.1") + "\r\nAccept-Language: en\r\nAccept-Encoding: " + (gz ? "gzip" : "identity") + "\r\nConnection: " + (pic ? "keep-alive" : "close") + "\r\n\r\n")) { if (held) { afresh(); return; } sorry("The website hung up", "Try again."); return; }
    state = HEAD; last = now();
  }
  void afresh() { held = false; net.close(); state = IDLE; again = true; }          // a website that was kept on the line had hung up
  void heading() {                            // one line of it is in `line`
    auto val = [&](size_t n) { while (n < line.size() && line[n] == ' ') n++; return line.substr(n); };
    if (!strncasecmp(line.c_str(), "http/", 5)) { size_t s = line.find(' '); status = s == line.npos ? 0 : atoi(line.c_str() + s); alive = !strncasecmp(line.c_str(), "http/1.1", 8); }
    else if (Relay::starts(line, "connection:")) { if (Relay::has(line, "close")) alive = false; }
    else if (Relay::starts(line, "location:")) to = val(9); else if (Relay::starts(line, "content-type:")) type = val(13);
    else if (Relay::starts(line, "transfer-encoding:")) chunked = Relay::has(line, "chunked"); else if (Relay::starts(line, "content-encoding:")) { gzipped = gz && Relay::has(line, "gzip"); packed = !gzipped && !Relay::has(line, "identity"); }
    else if (Relay::starts(line, "content-length:")) { counted = true; left = strtoul(val(15).c_str(), nullptr, 10); }
  }
  void headed() {                             // the empty line after it
    if (!status) { sorry("The website's answer makes no sense", "Try another page."); return; }
    if (status < 200) { status = 0; chunked = counted = packed = false; return; }       // "100 go on": the real one follows
    if (status >= 300 && status < 400 && !to.empty()) {
      if (++jumps > JUMPS) { sorry("This page sends us round in circles", "It may need cookies or scripts, and the Pico has none."); return; }
      static char u[512]; rd_join(u, sizeof u, url.c_str(), to.c_str()); url = u; net.close(); state = IDLE; again = true; return;
    }
    if (!gzipped) { free(gz); gz = nullptr; }
    if (packed) { sorry("This page comes packed", "The Pico cannot unpack it."); return; }
    if (pic) { if (status != 200 || (counted && !chunked && !left) || !picBegin()) { picEnd(false, status == 200 && Relay::has(type, "image/jp") ? LITTLE : "the website answered " + std::to_string(status) + ", " + type.substr(0, 40)); return; } if (chunked) counted = false; state = BODY; return; }
    text = Relay::starts(type, "text/plain");
    if (!type.empty() && !text && !Relay::has(type, "html") && !Relay::has(type, "xml")) { sorry("This is a picture or a file, not a page", html(type).c_str()); return; }
    if (chunked) counted = false;
    begin(url.c_str()); if (text) r->pre = 1; state = BODY; told = now(); if (counted && !left) done();
  }
  /* The website hung up or fell silent. A page in chunks or with a length says where it ends, so we know when some of it is missing */
  void cut(const char *what, const char *more) {
    if (held && state == HEAD && !status && line.empty()) { afresh(); return; }
    if (skim) { left = 1; picEnd(true); return; }
    if (pic) { if (state == BODY) ending = true; else picEnd(false, what); return; }
    bool early = state == HEAD || r->y < 3 * ph;                                                 // later it would pull the page away from somebody who reads
    if (state == BODY && !chunked && !(counted && left)) { done(); return; }
    if (!second && early) { second = true; say("The website stopped half way. Once more..."); stop(); again = true; return; }
    if (state == HEAD) { sorry(what, more); return; }
    static const char m[] = "<hr><p><b>The website stopped here, before the end of the page. Reload tries again.</b>";
    r->st = 0; r->skip[0] = 0; r->intitle = r->pre = 0; rd_feed(r, m, sizeof m - 1); finish();
  }
  void done() { if (skim) { picEnd(true); return; } if (pic || gzipped) { ending = true; return; } finish(); }
  void finish() { ending = false; if (r->go > 0) viewY = r->go; net.close(); rd_end(r); stop(); r = rd_shrink(r); pages++; lastKB = r->read / 1024; lastMs = now() - began; t.all = lastMs; pageT = t; }
  static void plain(const uint8_t *d, int n) { Pocket &p = *me; if (p.text) { p.r->read += n; while (n--) rd_byte(p.r, *d++); } else rd_feed(p.r, (const char *)d, n); }
  void pass(const uint8_t *d, int n) { if (skim) return; if (gzipped) { if (n > gz->room()) n = gz->room(); gz->put(d, n); return; } if (pg) pg->feed(d, n); else if (pic) { memcpy(jp->in + jp->have, d, n); jp->have += n; } else if (text) { r->read += n; while (n--) rd_byte(r, *d++); } else rd_feed(r, (const char *)d, n); }
  void body(const uint8_t *d, int n) {
    if (!chunked) { bool end = false; if (counted) { if ((uint32_t)n >= left) { n = left; end = true; } left -= n; } pass(d, n); if (end) done(); return; }
    while (n > 0) {                           // chunk: 0 = its length, 1 = its contents, 2 = the line end after it
      if (chunk == 1) { int k = (uint32_t)n < left ? n : left; pass(d, k); d += k; n -= k; left -= k; if (!left) chunk = 2; continue; }
      char c = *d++; n--;
      if (chunk == 2) { if (c == '\n') { chunk = 0; size.clear(); } continue; }
      if (c == '\n') { left = strtoul(size.c_str(), nullptr, 16); if (!left) { done(); return; } chunk = 1; } else if (size.size() < 12) size += c;
    }
  }

  void step() {                               // often, and only while the relay is resting
    if (heardId && web.room(heardId) < 0) { stop(); heardId = 0; wanted = again = false; rest(); return; }       // Skywave has gone
    if (!heardId) return;
    int room = web.room(heardId); if (room < 2000) { last = now(); if (!fullAt) fullAt = last; return; } if (fullAt) { t.room += now() - fullAt; fullAt = 0; }                     // the Amiga has enough to read for now
    if (wanted) {
      if (busy()) stop();
      wanted = again = second = false; id = heardId; url = want; jumps = 0; began = now(); t = {}; if (!net.held.empty()) net.close();
      free(r); r = (Reader *)malloc(sizeof(Reader));
      if (!r) { page++; say("The Pico has too little memory free now. Close other browsers and try again."); out('E', nullptr, 0); return; }
      bare = url != "home" && url.find("://") == url.npos; if (bare) url = "https://" + url;      // typed without it: http if https does not answer
      if (url == "home") home(); else start();
      return;
    }
    if (again) { again = false; start(); return; }                                               // from here, not from headed(): the Pico has a small stack
    if (state == IDLE) { nextPic(); return; }
    if (gzipped && state == BODY) {           // some of what is here already, and only then more of it
      uint32_t t0 = us(); int k = Gunzip::AGAIN; for (int i = 0; i < 6 && k == Gunzip::AGAIN && web.room(id) >= 2000 && r->y <= 64000; i++) k = gz->run(plain, 250, ending); t.work += us() - t0;
      if (r->y > 64000 || k == Gunzip::DONE) { finish(); return; } if (k == Gunzip::AGAIN) { tell(); return; }
      if (k == Gunzip::BAD || ending) { gzipped = ending = false; chunked = true; counted = false; second = true; cut("", ""); return; }      // it says that the page is not whole
    }
    if (pic && state == BODY && !skim) { uint32_t t0 = us(); int k = picStep(); t.work += us() - t0; if (k == 2) return; if (k == JP_DONE && alive && counted && left < 3000 && left + have - used > 0) { skim = true; if (!left) { used = have; picEnd(true); return; } } else if (k || ending || (jp && jp_room(jp) < 250)) { picEnd(k == JP_DONE, k == JP_MEMORY ? LITTLE : k == JP_KIND ? "a kind of JPEG that the Pico cannot read" : "it was damaged, or not complete"); return; } }      // k = 2: some rows went out, and there are more
    if (used == have) {
      used = 0; have = 0; int n = net.read(buf, sizeof buf);
      if (n < 0) { cut("The website hung up", "Try again."); return; }
      if (!n) { if (now() - last > 25000) { cut("The website takes too long", "Try again later."); } return; }
      have = n; last = now();
    }
    if (state == HEAD) {
      while (used < have && state == HEAD) { char c = buf[used++]; if (c != '\n') { if (line.size() < LINE) line += c; continue; }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) { headed(); return; } heading(); line.clear(); }
      return;
    }
    int n = have - used < 250 ? have - used : 250; const uint8_t *d = buf + used; used += n; uint32_t t0 = us(); body(d, n); if (!pic) t.work += us() - t0;
    if (pic || gzipped || state != BODY) return;
    if (r->y > 64000) { finish(); return; }                                       // as long as a page can be
    tell();
  }
  void tell() {
    if (state == BODY && now() - told > 1000) { told = now(); say("Reading: " + std::to_string(r->read / 1024) + " KB"); }
  }
};
inline Pocket *Pocket::me = nullptr;
