/* Makes a web page of today fit for an Amiga browser while it passes through, a few characters at a time:
   scripts, styles, drawings and comments go, https:// becomes http:// (so the next click comes back to the Pico),
   attributes an old browser cannot use go, and UTF-8 becomes Latin-1.
   With `simple` a page of today (its first line is <!doctype html>) also loses its menus, footers, hidden text, references and
   most of its photos, and gets a link to the whole page. Older pages suit an old browser already, and stay as they are.
   Plain C++ with no Arduino calls, so test/slim-test.cpp can check it on a PC. It never keeps more than one tag. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <string>
#include <vector>

struct Slim {
  enum { TEXT, TAG, COMMENT, SKIP };
  enum { MOST = 3000 };                       // characters of one tag
  int state = TEXT; bool utf8 = true; char quote = 0;
  std::string tag, until, tail;
  uint32_t code = 0; int more = 0;            // UTF-8, half way
  bool space = false;

  static bool is(const std::string &a, const char *b) { return !strcasecmp(a.c_str(), b); }

  static void letter(uint32_t c, std::string &o) {
    if (c < 256 && !(c >= 128 && c < 160)) { o += (char)c; return; }
    static const struct { uint16_t c; const char *s; } T[] = {
      { 0x2018, "'" }, { 0x2019, "'" }, { 0x201a, "," }, { 0x201b, "'" }, { 0x201c, "\"" }, { 0x201d, "\"" }, { 0x201e, "\"" }, { 0x2032, "'" }, { 0x2033, "\"" },
      { 0x2010, "-" }, { 0x2011, "-" }, { 0x2012, "-" }, { 0x2013, "-" }, { 0x2014, " - " }, { 0x2015, "-" }, { 0x2212, "-" }, { 0x2022, "\xb7" }, { 0x2026, "..." },
      { 0x2039, "&lt;" }, { 0x203a, "&gt;" }, { 0x20ac, "EUR" }, { 0x2122, "(TM)" }, { 0x2190, "&lt;-" }, { 0x2192, "-&gt;" }, { 0x2191, "^" }, { 0x2193, "v" },
      { 0x0152, "OE" }, { 0x0153, "oe" }, { 0x0160, "S" }, { 0x0161, "s" }, { 0x017d, "Z" }, { 0x017e, "z" }, { 0x0178, "Y" }, { 0x0141, "L" }, { 0x0142, "l" }, { 0x2713, "x" }, { 0x2714, "x" } };
    for (auto &t : T) if (t.c == c) { o += t.s; return; }
    if (c >= 0x2000 && c <= 0x200a) { o += ' '; return; }
    static const char low[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi";      // 0x100 to 0x131, without their marks
    if (c >= 0x100 && c < 0x100 + sizeof low - 1) { o += low[c - 0x100]; return; }
    if ((c >= 0x200b && c <= 0x200f) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || (c >= 0xfe00 && c <= 0xfe0f) || c == 0xfeff || (c >= 128 && c < 160) || c >= 0x1f000) return;
    o += '?';
  }
  /* bytes to Latin-1. Something that is not UTF-8 after all is passed on as it is */
  void byte(uint8_t c, std::string &o) {
    if (!utf8 || (c < 128 && !more)) { o += (char)c; return; }
    if (more) {
      if ((c & 0xc0) == 0x80) { code = code << 6 | (c & 63); if (!--more) letter(code, o); return; }
      more = 0; o += '?'; byte(c, o); return;
    }
    if (c >= 0xf0 && c < 0xf8) { code = c & 7; more = 3; } else if (c >= 0xe0 && c < 0xf0) { code = c & 15; more = 2; } else if (c >= 0xc2 && c < 0xe0) { code = c & 31; more = 1; }
    else o += (char)c;
  }
  static void plainHttp(std::string &s) {
    for (size_t p = 0; (p = s.find("ttps", p)) != std::string::npos; p += 3)
      if (p && (s[p - 1] == 'h' || s[p - 1] == 'H') && (s.compare(p + 4, 3, "://") == 0 || s.compare(p + 4, 3, "%3A") == 0 || s.compare(p + 4, 3, "%3a") == 0)) s.erase(p + 3, 1);
  }
  static bool drop(const std::string &a, const std::string &name) {       // attributes that only cost time
    static const char *D[] = { "class", "style", "srcset", "sizes", "id", "role", "tabindex", "loading", "decoding", "integrity", "crossorigin", "fetchpriority", "nonce", "target", "rel", "referrerpolicy", "itemprop",
      "itemscope", "itemtype", "itemid", "property", "typeof", "about", "ping", "hreflang", "dir", "lang", "xml:lang", "title", "jsaction", "jsname", "slot", "part", "is", "hidden", "translate", "accesskey", "autocomplete" };
    if (is(a, "id") && (name == "a" || name == "input")) return false;
    if (!strncasecmp(a.c_str(), "data-", 5) || !strncasecmp(a.c_str(), "aria-", 5) || !strncasecmp(a.c_str(), "on", 2) || strchr("@:_*", a[0])) return true;
    for (auto d : D) if (is(a, d)) return true;
    return false;
  }
  /* ---- simple pages ---- */
  enum { PHOTOS = 12, BOX = 320 };            // so many photos on a page, and this wide or high at most
  bool simple = false, on = false, tall = false; std::string site, address;            // http://its.name, and where the whole page is
  struct Held { std::string name, text; bool block; }; std::vector<Held> held;       // opened, but nothing in it yet: when it stays empty it never goes out
  std::string gone; int depth = 0, photos = 0, brk = 0; bool heading = false, gap = false, start = true, noted = false, title = false, link = false, inMain = false; uint32_t letters = 0;
  static bool in(const std::string &n, const char *list) { return !n.empty() && strstr(list, (" " + n + " ").c_str()); }
  /* the next name="value" of the tag. false = there are no more */
  bool next(size_t &p, std::string &a, std::string &v, bool &has) {
    const size_t n = tag.size(); a.clear(); v.clear(); has = false;
    while (p < n && (isspace((uint8_t)tag[p]) || tag[p] == '/')) p++;
    if (p >= n) return false;
    while (p < n && !isspace((uint8_t)tag[p]) && tag[p] != '=' && !(tag[p] == '/' && p + 1 == n)) a += (char)tolower((uint8_t)tag[p++]);
    while (p < n && isspace((uint8_t)tag[p])) p++;
    if (p < n && tag[p] == '=') {
      has = true; p++; while (p < n && isspace((uint8_t)tag[p])) p++;
      if (p < n && (tag[p] == '"' || tag[p] == '\'')) { char q = tag[p++]; for (; p < n && tag[p] != q; p++) if (tag[p] == '"') v += "&quot;"; else v += tag[p]; p++; }
      else while (p < n && !isspace((uint8_t)tag[p])) v += tag[p++];
    }
    return true;
  }
  void note(std::string &o) {
    noted = true; if (address.empty()) return;
    o += "<small><a href=\""; for (char c : address) if (c == '"') o += "%22"; else if (c == '&') o += "&amp;"; else if (c == '<') o += "%3C"; else o += c;
    o += std::string(strchr(address.c_str(), '?') ? "&amp;" : "?") + "pico=whole\">Whole page</a> (this is a simple one, made by your Pico)</small><hr>"; start = true;
  }
  void content(std::string &o) {              // something to see is coming: now what was held back must go out
    if (!noted && !title) note(o);
    bool block = false; for (auto &h : held) block |= h.block;
    if (!block && !start) o += brk > 1 ? "<p>" : brk ? "<br>" : gap ? " " : "";
    for (auto &h : held) o += h.text; held.clear(); gap = start = false; brk = 0;
  }
  void address1(std::string &v) {             // shorter: without our own site's name and without what only counts visitors
    plainHttp(v);
    if (!site.empty() && !v.compare(0, site.size(), site)) { if (v.size() == site.size()) v = "/"; else if (v[site.size()] == '/' && v.compare(site.size(), 2, "//")) v.erase(0, site.size()); }
    size_t q = v.find('?'); if (q == std::string::npos) return;
    size_t e = v.find('#', q); std::string end = e == std::string::npos ? "" : v.substr(e), list = v.substr(q + 1, e == std::string::npos ? e : e - q - 1), keep;
    for (size_t p = 0; p < list.size();) { size_t k = list.find('&', p); std::string one = list.substr(p, k == std::string::npos ? k : k - p); p = k == std::string::npos ? list.size() : k + 1; if (!one.compare(0, 4, "amp;")) one.erase(0, 4);
      if (!one.compare(0, 4, "utm_") || !one.compare(0, 3, "at_") || !one.compare(0, 6, "fbclid") || !one.compare(0, 5, "gclid") || one.empty()) continue; keep += (keep.empty() ? "" : "&amp;") + one; }
    v = v.substr(0, q) + (keep.empty() ? "" : "?" + keep) + end;
  }
  void simpler(const std::string &name, bool shut, size_t p, std::string &o) {
    static const char *ONE = " img br hr input meta link base area col embed param source track wbr frame ";
    if (!gone.empty()) {                      // inside something that is left out
      if (name == "main" && !shut && gone != "div" && gone != "section") gone.clear();        // it was never closed
      else { if (name == gone) { depth += shut ? -1 : 1; if (depth <= 0) gone.clear(); } return; }
    }
    if (name == "main") inMain = !shut;
    if (name == "title") { title = !shut; o += shut ? "</title>" : "<title>"; start = true; return; }
    if (name == "body" && !shut) { o += "<body>"; note(o); return; }
    if (name == "base") site.clear();
    std::string a, v, href, src, lazy, alt, id, rest; int w = 0, h = 0; bool has, hidden = false; const bool img = name == "img";
    if (!shut) while (next(p, a, v, has)) {
      if (a == "hidden") hidden |= v != "until-found";
      else if (a == "role") hidden |= in(v, " navigation banner contentinfo complementary ") && name != "body" && !inMain;
      else if (a == "class") { for (char &c : v) c = tolower((uint8_t)c); if (!inMain && name == "body") continue;
        static const char *C[] = { "visually-hidden", "visuallyhidden", "skip-link", "skiplink", "skip-to", "sr-only", "screen-reader", "navbox", "mw-editsection", "mw-jump-link", "noprint", "catlinks", "printfooter", "vector-dropdown", "vector-page-toolbar", "mw-portlet", "interlanguage" }; for (auto c : C) hidden |= v.find(c) != std::string::npos;
        hidden |= (name == "sup" && v.find("reference") != std::string::npos) || (name == "ol" && v.find("references") != std::string::npos); }
      else if (a == "href" || a == "action") { address1(v); href = v; }
      else if (a == "src") src = v; else if (img && (a == "data-src" || a == "data-original" || a == "data-lazy-src")) lazy = v;
      else if (a == "alt") alt = v; else if (a == "id") id = v;
      else if (img && a == "width") w = v.find('%') == std::string::npos ? atoi(v.c_str()) : 0; else if (img && a == "height") h = v.find('%') == std::string::npos ? atoi(v.c_str()) : 0;
      else if (in(a, " colspan rowspan name value type method checked selected size maxlength border rows cols content http-equiv ") && !in(name, " div section article p li ul ol ") && (name != "a" || a == "name")) rest += " " + a + (has ? "=\"" + v + "\"" : "");
    }
    if (!shut && (in(name, " nav footer aside noscript button ") || (name == "header" && !inMain) || (hidden && in(name, " div span section article ul ol dl table sup a form header figure h1 h2 h3 h4 h5 h6 ")))) { gone = name; depth = 1; brk = brk ? brk : name != "span" && name != "sup" && name != "a"; return; }
    if (hidden && in(name, ONE)) return;
    if (in(name, " div header figure figcaption summary details main address fieldset hgroup ")) { if (!brk) brk = 1; return; }
    if (in(name, " section article ")) { brk = 2; return; }
    if (in(name, " link span picture source path time label wbr track use g abbr bdi mark html head font center legend optgroup data ins nav footer aside noscript button ") || name.find('-') != std::string::npos) { if (name == "html" || name == "head") o += (shut ? "</" : "<") + name + ">"; return; }
    if (name == "meta") { if (rest.find("efresh") != std::string::npos) o += "<meta" + rest + ">"; return; }
    if (img) {
      if (!lazy.empty() && (src.empty() || !strncasecmp(src.c_str(), "data:", 5))) src = lazy;
      if (src.empty() || !strncasecmp(src.c_str(), "data:", 5) || src.find(".svg") != std::string::npos || (w && w < 40) || (h && h < 40)) return;
      address1(src); if (++photos > PHOTOS) { if (!link) { content(o); o += "<a href=\"" + src + "\">[photo]</a>"; } return; }
      if (w > BOX || h > BOX) { const int f = w > h ? w : h; if (w) w = (w * BOX + f / 2) / f; if (h) h = (h * BOX + f / 2) / f; }
      if (tall && h > 1) h = (h + 1) / 2;          // the dots of the screen are twice as tall as wide
      if (alt.size() > 40) { size_t k = alt.rfind(' ', 40); alt = alt.substr(0, k == std::string::npos ? 40 : k) + "..."; k = alt.rfind('&'); if (k != std::string::npos && alt.find(';', k) == std::string::npos) alt.erase(k); }
      content(o); o += "<img src=\"" + src + "\"" + (w > 0 ? " width=" + std::to_string(w) : "") + (h > 0 ? " height=" + std::to_string(h) : "") + (alt.empty() ? "" : " alt=\"" + alt + "\"") + ">"; return;
    }
    if (name[0] == 'h' && name.size() == 2 && isdigit((uint8_t)name[1])) heading = !shut;
    if (name == "p" && (link || heading)) { if (!brk) brk = 1; return; }          // boxes inside a link or a headline: old browsers get lost in them
    if (name == "br") { if (!brk) brk = 1; else if (brk == 1) brk = 2; return; }
    const bool block = in(name, " p li ul ol dl dt dd h1 h2 h3 h4 h5 h6 blockquote "), soft = block || in(name, " a b i em strong small big sup sub tt u s cite q code kbd var samp del strike ");
    if (soft && shut) {
      if (name == "a") link = false;
      if (!held.empty()) { if (held.back().name == name) { held.pop_back(); return; } if (!block) { bool any = false; for (auto &k : held) any |= k.name == name; if (any) return; } }
      if (block) { while (!held.empty() && !held.back().block) held.pop_back(); if (!held.empty()) { for (auto &k : held) o += k.text; held.clear(); } start = true; gap = false; brk = 0; }
      o += "</" + name + ">"; return;
    }
    if (soft) {
      if (name == "a") { if (href.empty() && rest.empty()) return; link = true; }
      if ((name == "p" || name == "li") && !held.empty() && held.back().name == name) held.pop_back();
      std::string t = "<" + name + (href.empty() ? "" : " href=\"" + href + "\"") + rest + ">"; if (name[0] == 'h' && !id.empty()) t += "<a name=\"" + id + "\"></a>";
      if (held.size() > 11) content(o); held.push_back({ name, t, block }); return;
    }
    if (shut) { if (in(name, ONE)) return; if (in(name, " td th tr table tbody thead tfoot caption select option form textarea pre ")) { while (!held.empty()) held.pop_back(); start = true; gap = false; brk = 0; } o += "</" + name + ">"; if (name == "body" || name == "form") start = true; return; }
    if (name == "input" && rest.find("hidden") != std::string::npos) { o += "<input" + rest + ">"; return; }
    content(o); if (!src.empty()) { address1(src); rest += " src=\"" + src + "\""; }
    o += "<" + name + (href.empty() ? "" : (name == "form" ? " action=\"" : " href=\"") + href + "\"") + rest + ">"; if (name != "input" && name != "select") start = true;
  }

  /* &#8217; and &#x2019; : old browsers only know those below 256, and not the ones with an x */
  std::string number;
  bool entity(char c, std::string &o) {       // true = it is taken care of
    if (number.empty()) { if (c != '&') return false; number = "&"; return true; }
    if (c == ';' && number.size() > 2 && number[1] == '#') {
      const bool x = tolower((uint8_t)number[2]) == 'x'; const uint32_t v = strtoul(number.c_str() + (x ? 3 : 2), nullptr, x ? 16 : 10); number.clear();
      if (v == '<') o += "&lt;"; else if (v == '>') o += "&gt;"; else if (v == '&') o += "&amp;"; else if (v == 160) o += "&nbsp;"; else if (v >= 32) letter(v, o);
      return true;
    }
    if ((number.size() == 1 && c == '#') || (number.size() > 1 && number.size() < 10 && isalnum((uint8_t)c))) { number += c; return true; }
    std::string was; was.swap(number); o += was; return false;               // something else after all
  }
  void letters1() {                           // the tag to Latin-1, but an address keeps its letters, as %C3%BC
    std::string t; bool url = false; char q = 0;
    for (size_t i = 0; i < tag.size(); i++) {
      const char c = tag[i];
      if (q) { if (c == q) { q = 0; url = false; } }
      else if (c == '=' && !url) { size_t e = i; while (e && isspace((uint8_t)tag[e - 1])) e--; auto ends = [&](const char *w) { size_t n = strlen(w); return e > n && !strncasecmp(tag.c_str() + e - n, w, n); }; url = ends("href") || ends("src") || ends("action"); }
      else if ((c == '"' || c == '\'') && !t.empty() && (t.back() == '=' || isspace((uint8_t)t.back()))) q = c;
      else if (isspace((uint8_t)c) && !t.empty() && t.back() != '=') url = false;
      if (url && utf8 && (uint8_t)c >= 0x80) { static const char H[] = "0123456789ABCDEF"; t += '%'; t += H[(uint8_t)c >> 4]; t += H[c & 15]; } else byte(c, t);
    }
    tag = t;
  }
  void done(std::string &o) {                 // a whole tag is in `tag`, without < and >
    size_t p = 0, n = tag.size(); bool shut = n && tag[0] == '/'; if (shut) p = 1;
    std::string name; while (p < n && !isspace((uint8_t)tag[p]) && tag[p] != '/') name += (char)tolower((uint8_t)tag[p++]);
    if (simple && !on && name == "!doctype") { std::string t; for (char c : tag) if (!isspace((uint8_t)c)) t += (char)tolower((uint8_t)c); on = t == "!doctypehtml"; }
    if (name.empty() || name[0] == '!' || name[0] == '?') return;
    static const char *S[] = { "script", "style", "svg", "template", "iframe", "video", "audio", "canvas", "math", "object", "dialog" };
    static const char *G[] = { "link", "noscript", "span", "source", "picture", "path", "section", "article", "main", "header", "footer", "nav", "aside", "figure", "figcaption", "button", "label", "time", "wbr", "base-", "track", "use", "g", "details", "summary", "abbr", "bdi", "mark" };
    if (!shut) for (auto s : S) if (name == s) { if (n && tag[n - 1] == '/' && name != "script") return; state = SKIP; until = "</" + name; tail.clear(); return; }
    for (auto s : S) if (name == s) return;
    if (on) { simpler(name, shut, p, o); return; }
    bool block = name == "section" || name == "article" || name == "header" || name == "footer" || name == "nav" || name == "aside" || name == "figure" || name == "figcaption" || name == "summary" || name == "main";
    if (block) { o += shut ? "</div>" : "<div>"; return; }
    for (auto g : G) if (name == g) return;
    if (name.find('-') != std::string::npos) return;                       // home-made tags
    if (name == "meta" && tag.find("efresh") == std::string::npos) return;
    if (shut) { o += "</" + name + ">"; return; }
    std::string r = "<" + name, lazy, src, high; bool anchor = false;
    while (p < n) {
      while (p < n && (isspace((uint8_t)tag[p]) || tag[p] == '/')) p++;
      std::string a, v; bool has = false;
      while (p < n && !isspace((uint8_t)tag[p]) && tag[p] != '=' && !(tag[p] == '/' && p + 1 == n)) a += tag[p++];
      while (p < n && isspace((uint8_t)tag[p])) p++;
      if (p < n && tag[p] == '=') {
        has = true; p++; while (p < n && isspace((uint8_t)tag[p])) p++;
        if (p < n && (tag[p] == '"' || tag[p] == '\'')) { char q = tag[p++]; while (p < n && tag[p] != q) v += tag[p++]; p++; if (v.find('"') != std::string::npos) { std::string w; for (char c : v) if (c == '"') w += "&quot;"; else w += c; v = w; } }
        else while (p < n && !isspace((uint8_t)tag[p])) v += tag[p++];
      }
      if (a.empty()) { if (!has) { if (p < n) p++; } continue; }
      plainHttp(v);
      if (name == "img" && (is(a, "data-src") || is(a, "data-original") || is(a, "data-lazy-src"))) { lazy = v; continue; }
      if (name == "img" && is(a, "src")) { src = v; continue; }
      if (tall && name == "img" && is(a, "height")) { high = v; continue; }
      if (is(a, "id") && has && name != "input" && name != "a") { o += "<a name=\"" + v + "\"></a>"; anchor = true; continue; }
      if (drop(a, name)) continue;
      r += " " + a; if (has) r += "=\"" + v + "\"";
    }
    (void)anchor;
    if (name == "img") {
      if (!lazy.empty() && (src.empty() || !strncasecmp(src.c_str(), "data:", 5))) src = lazy;
      if (src.empty() || !strncasecmp(src.c_str(), "data:", 5) || src.find(".svg") != std::string::npos) return;
      r += " src=\"" + src + "\""; if (!high.empty()) { const int h = atoi(high.c_str()); const bool jpeg = src.find(".jp") != std::string::npos || src.find(".JP") != std::string::npos; r += " height=\"" + (jpeg && h > 1 && high.find('%') == std::string::npos ? std::to_string((h + 1) / 2) : high) + "\""; }
    }
    o += r + ">";
  }
  void add(const char *d, size_t n, std::string &o) {
    for (size_t i = 0; i < n; i++) {
      char c = d[i];
      if (state == TEXT) {
        if (on && !gone.empty() && c != '<') continue;
        if (number.empty() ? c == '&' : true) { if (on && number.empty()) content(o); if (entity(c, o)) { space = false; continue; } }
        if (c == '<') { state = TAG; tag.clear(); quote = 0; continue; }
        if (c == '\n' || c == '\r' || c == '\t') c = c == '\r' ? ' ' : c;
        bool s = c == ' ' || c == '\n' || c == '\t';
        if (on) { if (s && !pre) { gap = true; continue; } if (!more || !((uint8_t)c & 0x80)) content(o); if (!title) letters++; byte(c, o); continue; }
        if (s && space && !pre) continue;
        space = s; byte(c, o);
      } else if (state == TAG) {
        if (tag.empty() && !isalpha((uint8_t)c) && c != '/' && c != '!' && c != '?') { o += "&lt;"; state = TEXT; space = false; i--; continue; }     // just a "less than"
        if (c == '>' && !quote) {
          state = TEXT; letters1();
          if (!strncasecmp(tag.c_str(), "pre", 3) || !strncasecmp(tag.c_str(), "textarea", 8)) pre = true; else if (!strncasecmp(tag.c_str(), "/pre", 4) || !strncasecmp(tag.c_str(), "/textarea", 9)) pre = false;
          done(o); tag.clear(); continue;
        }
        if (quote) { if (c == quote) quote = 0; }
        else if ((c == '"' || c == '\'') && !tag.empty() && (tag.back() == '=' || isspace((uint8_t)tag.back()))) quote = c;
        if (tag.size() < MOST) tag += c;
        if (tag.size() == 3 && tag == "!--") { state = COMMENT; tail.clear(); tag.clear(); }
      } else {
        const std::string end = state == COMMENT ? "-->" : until;
        tail += c; if (tail.size() > end.size()) tail.erase(0, 1);
        if (!strcasecmp(tail.c_str(), end.c_str())) { if (state == COMMENT) state = TEXT; else { state = TAG; tag = "/"; quote = 0; tag += until.substr(2); } }
      }
    }
  }
  void end(std::string &o) { o += number; number.clear(); if (on && letters < 200 && !address.empty()) { held.clear(); content(o); o += "<p>There is little to read here. Try the whole page, at the top."; } }
  bool pre = false;
};
