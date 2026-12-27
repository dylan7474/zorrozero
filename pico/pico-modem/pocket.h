/* The pocket helper of Skywave, the web browser for the Amiga. Skywave has one open line to 10.77.0.1, port 7800, and asks for pages on it.
   Here they are fetched, read as they stream past (reader.h) and sent on as text, links and search fields: no pictures, no layout.
   It takes turns with the relay: two secure connections do not fit in the memory. Plain C++ with no Arduino calls: test/pocket-test.cpp.

   Skywave -> Pico, lines of text:  HELLO 2 width height yscale zoom | SIZE width height zoom | GO address | CLICK page id | SET page id submit text | BACK | FWD | RELOAD
   Pico -> Skywave:  u8 type, u8 0, u16 page, u32 length, content.   P new page  D things to draw  H page height  V go to row  S status  E complete */
#pragma once
#include "relay.h"
#include "reader.h"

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
  uint32_t pages = 0, lastKB = 0, lastMs = 0;  // for the settings page
  Pocket(Relay::Net &n, Web &v, uint32_t (*clock)()) : net(n), web(v), now(clock) { me = this; web.heard = heard; }

  static void out(char t, const unsigned char *d, int n) {
    std::string m; m.reserve(n + 8); const char h[8] = { t, 0, (char)(me->page >> 8), (char)me->page, 0, (char)(n >> 16), (char)(n >> 8), (char)n };
    m.append(h, 8); if (n) m.append((const char *)d, n); me->web.feed(me->id, m);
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
    if (sscanf(l, "HELLO 2 %d %d %d %d", &a, &b, &c, &d) == 4) { tall = c < 75; sizes(a, b, d); }
    else if (sscanf(l, "SIZE %d %d %d", &a, &b, &d) == 3) { sizes(a, b, d); if (at >= 0) open(hist[at]); }
    else if (!strncmp(l, "GO ", 3)) { l += 3; if (strlen(l) > 500) return; if (!strcmp(l, "home") || strstr(l, "://")) visit(l); else if (strchr(l, '.') && !strchr(l, ' ')) visit(l); else visit(search(l)); }
    else if (sscanf(l, "CLICK %d %d", &a, &b) == 2) follow(a, b, "");
    else if (sscanf(l, "SET %d %d %d%n", &a, &b, &c, &d) == 3) { l += d; if (*l == ' ') l++; if (c) follow(a, b, l); }
    else if (!strcmp(l, "BACK")) { if (at > 0) open(hist[--at]); } else if (!strcmp(l, "FWD")) { if (at < top) open(hist[++at]); } else if (!strcmp(l, "RELOAD")) { if (at >= 0) open(hist[at]); }
  }
  void follow(int p, int n, const char *t) { static char u[512]; if (r && p == page && rd_follow(r, n, t, u, sizeof u)) visit(u); else if (!r && at >= 0) open(hist[at]); }
  void sizes(int a, int b, int z) { w = a < 100 ? 100 : a > 2000 ? 2000 : a; ph = b < 40 ? 40 : b > 2000 ? 2000 : b; zoom = z < 50 ? 50 : z > 300 ? 300 : z; }

  /* ---- pages of our own ---- */
  void begin(const char *address) { page = (page + 1) & 0x7fff; rd_open(r, out, address, w, ph, zoom, tall); }
  void own(const char *address, const std::string &h) { begin(address); rd_feed(r, h.data(), h.size()); rd_end(r); }
  void home() { own("", "<title>Start</title><h1>Skywave Pico</h1><p><b>Wikipedia</b><form action=\"https://en.wikipedia.org/w/index.php\"><input type=hidden name=fulltext value=1><input name=search></form><p><b>Wiby</b>: small, simple websites<form action=\"https://wiby.me/\"><input name=q></form>"
    "<p><b>DuckDuckGo</b>: everything, but it may take the Pico for a robot<form action=\"https://html.duckduckgo.com/html/\"><input name=q></form><h3>Try these</h3><ul><li><a href=\"https://www.bbc.co.uk/news\">BBC News</a>"
    "<li><a href=\"https://en.wikipedia.org/wiki/Amiga\">Wikipedia: Amiga</a><li><a href=\"https://news.ycombinator.com/\">Hacker News</a><li><a href=\"https://aminet.net/\">Aminet</a></ul><p>Your Pico fetches these pages by itself: text, links and searching, no pictures."); }
  void stop() { net.close(); state = IDLE; have = used = 0; line = std::string(); to = std::string(); type = std::string(); size = std::string(); }
  void sorry(const char *what, const char *more) { stop(); own(url.c_str(), "<title>Sorry</title><h1>" + std::string(what) + "</h1><p>" + html(url) + "<p>" + more); }

  /* Gives the memory back, for the update from GitHub. The next click loads the page again */
  void rest() { if (!busy()) { free(r); r = nullptr; } }

  void start() {
    std::string host, path; int port; bool tls;
    line.clear(); to.clear(); type.clear(); size.clear(); chunked = counted = packed = text = false; chunk = 0; left = 0; status = 0; have = used = 0; last = now();
    if (url.size() > 500 || !Relay::split(url, tls, host, port, path)) { sorry("That address cannot be right", "Is there a letter wrong in it?"); return; }
    say("Asking " + host + "...");
    if (!net.open(host, port, tls)) { if (bare) { bare = false; stop(); url.erase(4, 1); start(); return; } std::string y = net.why; sorry("The website does not answer", y.empty() ? "Is the name right? The website may also be down, or ask for a newer kind of encryption than the Pico has." : y.c_str()); return; }
    if (!net.write("GET " + path + " HTTP/1.1\r\nHost: " + host + (port == (tls ? 443 : 80) ? "" : ":" + std::to_string(port)) + "\r\nUser-Agent: Mozilla/5.0 (Skywave)\r\nAccept: text/html, text/plain;q=0.9, */*;q=0.1\r\nAccept-Language: en\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n")) { sorry("The website hung up", "Try again."); return; }
    state = HEAD; last = now();
  }
  void heading() {                            // one line of it is in `line`
    auto val = [&](size_t n) { while (n < line.size() && line[n] == ' ') n++; return line.substr(n); };
    if (!strncasecmp(line.c_str(), "http/", 5)) { size_t s = line.find(' '); status = s == line.npos ? 0 : atoi(line.c_str() + s); }
    else if (Relay::starts(line, "location:")) to = val(9); else if (Relay::starts(line, "content-type:")) type = val(13);
    else if (Relay::starts(line, "transfer-encoding:")) chunked = Relay::has(line, "chunked"); else if (Relay::starts(line, "content-encoding:")) packed = !Relay::has(line, "identity");
    else if (Relay::starts(line, "content-length:")) { counted = true; left = strtoul(val(15).c_str(), nullptr, 10); }
  }
  void headed() {                             // the empty line after it
    if (!status) { sorry("The website's answer makes no sense", "Try another page."); return; }
    if (status < 200) { status = 0; chunked = counted = packed = false; return; }       // "100 go on": the real one follows
    if (status >= 300 && status < 400 && !to.empty()) {
      if (++jumps > JUMPS) { sorry("This page sends us round in circles", "It may need cookies or scripts, and the Pico has none."); return; }
      static char u[512]; rd_join(u, sizeof u, url.c_str(), to.c_str()); stop(); url = u; again = true; return;
    }
    if (packed) { sorry("This page comes packed", "The Pico cannot unpack it."); return; }
    text = Relay::starts(type, "text/plain");
    if (!type.empty() && !text && !Relay::has(type, "html") && !Relay::has(type, "xml")) { sorry("This is a picture or a file, not a page", html(type).c_str()); return; }
    if (chunked) counted = false;
    begin(url.c_str()); if (text) r->pre = 1; state = BODY; told = now(); if (counted && !left) done();
  }
  /* The website hung up or fell silent. A page in chunks or with a length says where it ends, so we know when some of it is missing */
  void cut(const char *what, const char *more) {
    bool early = state == HEAD || r->y < 3 * ph;                                                 // later it would pull the page away from somebody who reads
    if (state == BODY && !chunked && !(counted && left)) { done(); return; }
    if (!second && early) { second = true; say("The website stopped half way. Once more..."); stop(); again = true; return; }
    if (state == HEAD) { sorry(what, more); return; }
    static const char m[] = "<hr><p><b>The website stopped here, before the end of the page. Reload tries again.</b>";
    r->st = 0; r->skip[0] = 0; r->intitle = r->pre = 0; rd_feed(r, m, sizeof m - 1); done();
  }
  void done() { stop(); rd_end(r); pages++; lastKB = r->read / 1024; lastMs = now() - began; }
  void pass(const uint8_t *d, int n) { if (text) { r->read += n; while (n--) rd_byte(r, *d++); } else rd_feed(r, (const char *)d, n); }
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
    int room = web.room(heardId); if (room < 2000) { last = now(); return; }                     // the Amiga has enough to read for now
    if (wanted) {
      if (busy()) stop();
      wanted = again = second = false; id = heardId; url = want; jumps = 0; began = now();
      if (!r) r = (Reader *)malloc(sizeof(Reader));
      if (!r) { page++; say("The Pico has too little memory free now. Close other browsers and try again."); out('E', nullptr, 0); return; }
      bare = url != "home" && url.find("://") == url.npos; if (bare) url = "https://" + url;      // typed without it: http if https does not answer
      if (url == "home") home(); else start();
      return;
    }
    if (again) { again = false; start(); return; }                                               // from here, not from headed(): the Pico has a small stack
    if (state == IDLE) return;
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
    int n = have - used < 250 ? have - used : 250; const uint8_t *d = buf + used; used += n; body(d, n);
    if (state == BODY && r->y > 64000) { done(); return; }                                       // as long as a page can be
    if (state == BODY && now() - told > 1000) { told = now(); say("Reading: " + std::to_string(r->read / 1024) + " KB"); }
  }
};
inline Pocket *Pocket::me = nullptr;
