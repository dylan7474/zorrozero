/* Lets an old browser see the secure web. The browser uses the Pico as its proxy and asks for http://site/page. The relay
   fetches it, with https if the site wants that, makes web pages smaller (slim.h) and passes the answer on as it arrives.
   One page or picture at a time, the others wait their turn. Plain C++ with no Arduino calls, so test/relay-test.cpp can
   use it on a PC with real websites. */
#pragma once
#include "web.h"
#include "slim.h"
#include "pngif.h"
#include "jpegsmall.h"
#include "gunzip.h"

struct Relay {
  struct Net {                                // the connection to a website
    virtual bool open(const std::string &host, int port, bool tls) = 0;
    virtual int read(uint8_t *d, int n) = 0;  // -1 = the other end is done, 0 = nothing yet
    virtual bool write(const std::string &d) = 0;
    virtual void close() = 0;
    virtual size_t memory() { return 1000000; }      // free now
    std::string held;                         // Pocket keeps this website on the line for the next picture; empty after close() and open()
    std::string why;                          // if it knows better why open() failed
  };
  struct Job { uint32_t id = 0; std::string method, host, path, head, body; int port = 80; bool tls = false, whole = false; };
  enum { WAITING = Web::N, HEADING = 7000, LINE = 2500, HOSTS = 12 };
  enum { IDLE, HEAD, BODY }; enum { SPARE = 7000 };              // memory that must stay free next to a picture
  Net &net; Web &web; uint32_t (*now)();
  Job queue[WAITING]; int waiting = 0; Job job; int state = IDLE, tries = 0;
  std::string got, line, secure[HOSTS]; int turn = 0;       // got = the lines of the heading that we use
  bool chunked = false, slimming = false, tried = false; uint32_t left = 0, last = 0, pages = 0; bool counted = false; int chunk = 0; std::string size;
  Slim slim; bool slimEnded = false;
  std::unique_ptr<PngGif> png; std::string heads; bool all = false;      // a PNG on its way to becoming a GIF; heads waits until we know it can be done
  std::unique_ptr<JpegSmall> photo; bool small = true, simple = true, tall = true; uint32_t photos = 0;      // a JPEG on its way to becoming smaller; small, simple, tall (the dots of the screen): the switches on the settings page
  /* a page that comes packed */
  Gunzip *gz = nullptr; bool unpacking = false; std::string packed; static Relay *me;
  static bool page(const std::string &path) {              // does this look like a page? A file to keep must come as it is
    std::string p = path.substr(0, path.find('?')); p.erase(0, p.rfind('/') + 1); const size_t d = p.rfind('.'); if (d == std::string::npos) return true;
    std::string e; for (char c : p.substr(d + 1)) e += (char)tolower((uint8_t)c);
    static const char *P[] = { "html", "htm", "php", "asp", "aspx", "jsp", "shtml", "xhtml", "cgi", "pl" }; for (auto x : P) if (e == x) return true; return e.empty() || e.size() > 5;
  }
  void unzipped() { free(gz); gz = nullptr; unpacking = false; empty(packed); }
  Relay(Net &n, Web &w, uint32_t (*clock)()) : net(n), web(w), now(clock) {}

  bool isSecure(const std::string &h) { for (auto &s : secure) if (s == h) return true; return false; }
  void remember(const std::string &h) { if (!isSecure(h)) { secure[turn] = h; turn = (turn + 1) % HOSTS; } }
  static bool starts(const std::string &s, const char *t) { return !strncasecmp(s.c_str(), t, strlen(t)); }
  static bool has(const std::string &s, const char *t) { size_t n = strlen(t); for (size_t i = 0; i + n <= s.size(); i++) if (!strncasecmp(s.c_str() + i, t, n)) return true; return false; }
  static bool split(const std::string &url, bool &tls, std::string &host, int &port, std::string &path) {
    size_t p = starts(url, "https://") ? 8 : starts(url, "http://") ? 7 : 0; if (!p) return false;
    tls = p == 8; size_t e = url.find_first_of("/?#", p); if (e == std::string::npos) e = url.size();
    host = url.substr(p, e - p); path = e < url.size() ? url.substr(e) : "/"; if (path[0] != '/') path = "/" + path;
    size_t h = path.find('#'); if (h != std::string::npos) path.erase(h);
    size_t at = host.rfind('@'); if (at != std::string::npos) host.erase(0, at + 1);
    port = tls ? 443 : 80; size_t c = host.find(':'); if (c != std::string::npos) { port = atoi(host.c_str() + c + 1); host.erase(c); }
    for (char &k : host) { k = tolower((uint8_t)k); if (!isalnum((uint8_t)k) && k != '-' && k != '.' && k != '_') return false; }
    for (char k : path) if ((uint8_t)k <= 32) return false;
    return !host.empty() && host.size() < 200 && port > 0 && port < 65536;
  }

  /* From web.h: only puts it in the queue */
  bool ask(uint32_t id, const std::string &method, const std::string &url, const std::string &head, const std::string &body) {
    Job j; j.id = id; j.method = method; j.head = head; j.body = body;
    if (waiting >= WAITING || (method != "GET" && method != "POST" && method != "HEAD") || !split(url, j.tls, j.host, j.port, j.path)) return false;
    static const char W[] = "pico=whole"; const size_t k = sizeof W - 1, n = j.path.size();                 // the link on top of a simple page
    if (n > k && !j.path.compare(n - k, k, W) && strchr("?&", j.path[n - k - 1])) { j.path.erase(n - k - 1); j.whole = true; }
    queue[waiting++] = j; return true;
  }

  void send(const std::string &d) { web.feed(job.id, d); }
  void end() { unzipped(); png.reset(); photo.reset(); empty(heads); all = busy = false; net.close(); web.finish(job.id); empty(job); empty(got); empty(line); state = IDLE; }
  void sorry(const char *what, const char *more) {
    send("HTTP/1.0 502 Sorry\r\nContent-Type: text/html\r\n\r\n<html><head><title>Sorry</title></head><body><h1>" + std::string(what) + "</h1>\n<p>" + html(job.host) + "\n<p>" + more + "\n<p><small>This message is from your Pico.</small></body></html>\n");
    end();
  }

  bool connect() {                            // and asks. With http first, unless we know better
    if (job.method != "HEAD" && page(job.path)) { if (!gz && net.memory() > 38000 + 46000) gz = Gunzip::make(32768); if (gz) gz->open(); } else unzipped();       // room for it and for a secure connection
    bool on = net.open(job.host, job.port, job.tls); if (!on && gz) { unzipped(); on = net.open(job.host, job.port, job.tls); }               // perhaps it was the memory
    if (!on) {
      net.close();
      if (!job.tls && job.port == 80 && !tried) { tried = true; job.tls = true; job.port = 443; return connect(); }
      return false;
    }
    std::string r = job.method + " " + job.path + " HTTP/1.1\r\nHost: " + job.host + (job.port == (job.tls ? 443 : 80) ? "" : ":" + std::to_string(job.port)) + "\r\n";
    size_t p = job.head.find("\r\n");
    while (p != std::string::npos && p + 2 < job.head.size()) {
      size_t e = job.head.find("\r\n", p + 2); std::string l = job.head.substr(p + 2, e == std::string::npos ? e : e - p - 2); p = e;
      static const char *NO[] = { "host:", "connection:", "proxy-", "keep-alive:", "accept-encoding:", "accept:", "accept-charset:", "te:", "upgrade", "content-length:", "transfer-encoding:" };
      bool skip = l.empty(); for (auto n : NO) skip |= starts(l, n);
      if (!skip) r += l + "\r\n";
    }
    r += "Accept: text/html, text/plain, image/gif, image/jpeg, image/png;q=0.8, */*;q=0.1\r\nAccept-Encoding: " + std::string(gz ? "gzip" : "identity") + "\r\nConnection: close\r\n";
    if (job.method == "POST") r += "Content-Length: " + std::to_string(job.body.size()) + "\r\n";
    if (!net.write(r + "\r\n" + job.body)) { net.close(); return false; }
    state = HEAD; got.clear(); line.clear(); last = now(); return true;
  }

  /* The heading of the answer is complete. true = go on with the body */
  bool heading(const std::string &h) {
    int code = h.size() > 12 ? atoi(h.c_str() + 9) : 0;
    if (code == 100 || code == 103) { state = HEAD; return true; }
    std::string to = Web::field(h, "Location:"), type = Web::field(h, "Content-Type:"), enc = Web::field(h, "Content-Encoding:");
    if (code >= 300 && code < 400 && !to.empty()) {
      if (starts(to, "//")) to = (job.tls ? "https:" : "http:") + to;
      bool tls; std::string host, path; int port;
      if (split(to, tls, host, port, path)) {
        if (tls && port == 443) remember(host);
        bool same = host == job.host && path == job.path && tls && !job.tls;
        if (same && ++tries < 4) {            // only "the same, but secure": no need to tell the browser
          net.close(); job.tls = true; job.port = port;
          if (!connect()) { sorry("The secure connection did not work", "The website may ask for a newer kind of encryption than the Pico has."); return false; }
          return false;
        }
        if (host == job.host && path == job.path && tls == job.tls && port == job.port && code != 304 && Web::field(h, "Set-Cookie:").empty()) { sorry("This page keeps sending us round in circles", "It may need a newer browser."); return false; }
      }
    }
    unpacking = gz && has(enc, "gzip"); if (!unpacking) unzipped();
    if (!unpacking && !enc.empty() && !has(enc, "identity")) { sorry("The page came packed", "The Pico cannot unpack this one."); return false; }
    if (has(type, "image/webp") || has(type, "image/avif") || has(type, "image/svg")) { send("HTTP/1.0 415 Not for the Amiga\r\nContent-Type: text/plain\r\n\r\nA kind of picture the Amiga does not know.\n"); end(); return false; }
    /* only for AWeb: its own PNG decoder needs a maths chip. Newer browsers show PNG by themselves, and better */
    if (code == 200 && job.method == "GET" && has(type, "image/png") && !unpacking && has(Web::field(job.head, "User-Agent:"), "AWeb")) { png.reset(new PngGif); if (simple) png->wide = Slim::BOX; }
    if (small && code == 200 && job.method == "GET" && has(type, "image/jp") && !unpacking) photo.reset(new JpegSmall);
    slimming = has(type, "text/html") || has(type, "application/xhtml"); slim = Slim(); slimEnded = false;
    slim.utf8 = !has(type, "charset=iso-8859") && !has(type, "charset=windows-125");
    std::string len = Web::field(h, "Content-Length:"), o = "HTTP/1.0 " + h.substr(9, h.find("\r\n") - 9) + "\r\nConnection: close\r\n";
    chunked = has(Web::field(h, "Transfer-Encoding:"), "chunked"); counted = !chunked && !len.empty(); left = counted ? strtoul(len.c_str(), nullptr, 10) : 0; chunk = 0; size.clear();
    if (slimming) o += "Content-Type: text/html\r\n"; else if (png) o += "Content-Type: image/gif\r\n"; else if (!type.empty()) o += "Content-Type: " + type + "\r\n";
    if (photo && counted && left < 6000) photo.reset();                    // small enough
    if (photo) photo->flat = tall; if (slimming) slim.tall = tall;
    if (slimming && simple && !job.whole && code == 200) { slim.simple = true; slim.site = "http://" + job.host + (job.port == 80 || job.port == 443 ? "" : ":" + std::to_string(job.port)); if (job.method == "GET") slim.address = slim.site + job.path; }
    if (photo && simple) photo->wide = photo->high = Slim::BOX;
    if (photo) { me = this; photo->length = left; photo->spare = SPARE; photo->memory = [] { return me->net.memory(); }; }
    if (counted && !slimming && !png && !photo && !unpacking) o += "Content-Length: " + len + "\r\n";
    for (size_t p = h.find("\r\n"); p != std::string::npos && p + 2 < h.size();) {
      size_t e = h.find("\r\n", p + 2); std::string l = h.substr(p + 2, e == std::string::npos ? e : e - p - 2); p = e;
      static const char *YES[] = { "location:", "set-cookie:", "last-modified:", "expires:", "www-authenticate:", "refresh:", "content-disposition:" };
      bool ok = false; for (auto y : YES) ok |= starts(l, y); if (!ok) continue;
      Slim::plainHttp(l);
      if (starts(l, "set-cookie:")) for (size_t s; (s = l.find(';', 1)) != std::string::npos;) {       // the browser must give it back to us without https
        std::string keep = l.substr(0, s), rest = l.substr(s); l = keep;
        while (!rest.empty()) { size_t n = rest.find(';', 1); std::string a = rest.substr(0, n); rest = n == std::string::npos ? "" : rest.substr(n); if (!has(a, "secure") && !has(a, "samesite") && !has(a, "partitioned") && !has(a, "httponly")) l += a; }
        break;
      }
      o += l + "\r\n";
    }
    if (png) heads = o + "\r\n"; else send(o + "\r\n");
    pages++;
    if (job.method == "HEAD" || code == 204 || code == 304 || (counted && !left)) { end(); return false; }
    state = BODY; return true;
  }

  bool busy = false;                          // the picture has more to give before it needs more
  void picture() {                            // some of the GIF
    if (png->possible > 0 && !heads.empty()) {
      if (!png->prepare() || net.memory() < SPARE) png->possible = -1;
      else { send(heads); empty(heads); }
    }
    std::string o; PngGif::Result r = png->run(o); send(o); last = now();
    busy = r == PngGif::AGAIN;
    if (busy || (r == PngGif::HUNGRY && !all)) return;
    if (!heads.empty()) send("HTTP/1.0 415 Not for the Amiga\r\nContent-Type: text/plain\r\n\r\nThe Pico cannot change this picture.\n");
    end();
  }
  void smaller() {
    std::string o; const int way = photo->way; JpegSmall::Result r = photo->run(o, all); if (!way && photo->way > 0) photos++; if (o.size()) send(o); last = now();
    busy = r == JpegSmall::AGAIN; if (!busy && (r != JpegSmall::HUNGRY || all)) end();
  }
  void unpack() {                             // a little of the page
    std::string o; int k = Gunzip::AGAIN; me = this; static std::string *into; into = &o; last = now();
    for (int i = 0; i < 8 && k == Gunzip::AGAIN && o.size() < 700; i++) {
      const int n = std::min<int>(gz->room(), packed.size()); gz->put((const uint8_t *)packed.data(), n); packed.erase(0, n);
      k = gz->run([](const uint8_t *d, int n) { if (me->slimming) me->slim.add((const char *)d, n, *into); else into->append((const char *)d, n); }, 250, all && packed.empty());
      if (k == Gunzip::HUNGRY && !packed.empty()) k = Gunzip::AGAIN;
    }
    if (o.size()) send(o); busy = k == Gunzip::AGAIN; if (busy || (k == Gunzip::HUNGRY && !all)) return;
    if (k != Gunzip::DONE && slimming) send("\n<p>The page stopped here.");
    closing(); end();
  }
  void closing() { if (slimming && !slimEnded) { slimEnded = true; std::string o; slim.end(o); if (o.size()) send(o); } }
  void over() { if ((png || photo || unpacking) && !all) all = busy = true; else { if (state == BODY) closing(); end(); } }          // the website has sent everything

  void pass(const char *d, size_t n) {
    if (unpacking) { packed.append(d, n); busy = true; return; }
    if (png) { png->feed((const uint8_t *)d, n); busy = true; return; }
    if (photo) { photo->feed(d, n); busy = true; return; }
    if (!slimming) { send(std::string(d, n)); return; } std::string o; slim.add(d, n, o); send(o); }
  /* false = that was all */
  bool body(const char *d, size_t n) {
    if (!chunked) { if (counted && n > left) n = left; pass(d, n); if (counted) { left -= n; return left > 0; } return true; }
    while (n) {                               // chunk: 0 = its length, 1 = its contents, 2 = the line end after it
      if (chunk == 1) { size_t k = n < left ? n : left; pass(d, k); d += k; n -= k; left -= k; if (!left) chunk = 2; continue; }
      char c = *d++; n--;
      if (chunk == 2) { if (c == '\n') { chunk = 0; size.clear(); } continue; }
      if (c == '\n') { left = strtoul(size.c_str(), nullptr, 16); if (!left) return false; chunk = 1; } else if (size.size() < 12) size += c;
    }
    return true;
  }

  void step() {                               // often
    if (state == IDLE) {                      // the last one must be nearly gone first: the Pico has little memory
      bool any = waiting > 0 && web.held() < 4000; if (any) { job = queue[0]; for (int i = 1; i < waiting; i++) queue[i - 1] = queue[i]; empty(queue[--waiting]); } int r = any ? web.room(job.id) : 0;
      if (!any) return;
      if (r < 0) { empty(job); return; }     // the Amiga changed its mind
      web.reserve(job.id); tries = 0; tried = false; if (!job.tls && job.port == 80 && isSecure(job.host)) { job.tls = true; job.port = 443; }
      if (!connect()) sorry("The website does not answer", net.why.empty() ? "Is the name right? The website may also be down, or ask for a newer kind of encryption than the Pico has." : net.why.c_str());
      return;
    }
    int room = web.room(job.id);
    if (room < 0) { end(); return; }
    if (room < 1500) { last = now(); return; }                             // the Amiga has enough to read for now
    if (state == BODY && busy) { if (unpacking) unpack(); else if (png) picture(); else smaller(); return; }
    uint8_t b[1024]; int n = net.read(b, sizeof b);
    if (n < 0) { if (state == HEAD) sorry("The website hung up", "Try again."); else over(); return; }
    if (!n) { if (now() - last > 25000) { if (state == HEAD) sorry("The website takes too long", "Try again later."); else over(); } return; }
    last = now();
    if (state == BODY) { if (!body((char *)b, n)) over(); return; }
    for (int i = 0; i < n; i++) {              // some websites send 10 KB of heading, so only the lines we use are kept
      if (b[i] != '\n') { if (line.size() < LINE) line += (char)b[i]; continue; }
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) {
        static const char *USE[] = { "http/", "location:", "content-type:", "content-encoding:", "content-length:", "transfer-encoding:", "set-cookie:", "last-modified:", "expires:", "www-authenticate:", "refresh:", "content-disposition:" };
        bool use = false; for (auto u : USE) use |= starts(line, u);
        if (use && line.size() < LINE && got.size() + line.size() < HEADING) got += line + "\r\n";
        line.clear(); continue;
      }
      std::string h = got; got.clear();
      if (h.empty()) continue;
      if (!starts(h, "http/")) { sorry("The website's answer makes no sense", "Try another page."); return; }
      if (!heading(h)) return;
      if (state == HEAD) continue;             // "100 go on": the real one follows
      if (i + 1 < n && !body((char *)b + i + 1, n - i - 1)) over();
      return;
    }
  }
};
inline Relay *Relay::me = nullptr;
