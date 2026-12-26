/* Makes a web page of today fit for an Amiga browser while it passes through, a few characters at a time:
   scripts, styles, drawings and comments go, https:// becomes http:// (so the next click comes back to the Pico),
   attributes an old browser cannot use go, and UTF-8 becomes Latin-1.
   Plain C++ with no Arduino calls, so test/slim-test.cpp can check it on a PC. It never keeps more than one tag. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <string>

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
  void done(std::string &o) {                 // a whole tag is in `tag`, without < and >
    size_t p = 0, n = tag.size(); bool shut = n && tag[0] == '/'; if (shut) p = 1;
    std::string name; while (p < n && !isspace((uint8_t)tag[p]) && tag[p] != '/') name += (char)tolower((uint8_t)tag[p++]);
    if (name.empty() || name[0] == '!' || name[0] == '?') return;
    static const char *S[] = { "script", "style", "svg", "template", "iframe", "video", "audio", "canvas", "math", "object", "dialog" };
    static const char *G[] = { "link", "noscript", "span", "source", "picture", "path", "section", "article", "main", "header", "footer", "nav", "aside", "figure", "figcaption", "button", "label", "time", "wbr", "base-", "track", "use", "g", "details", "summary", "abbr", "bdi", "mark" };
    if (!shut) for (auto s : S) if (name == s) { if (n && tag[n - 1] == '/' && name != "script") return; state = SKIP; until = "</" + name; tail.clear(); return; }
    for (auto s : S) if (name == s) return;
    bool block = name == "section" || name == "article" || name == "header" || name == "footer" || name == "nav" || name == "aside" || name == "figure" || name == "figcaption" || name == "summary" || name == "main";
    if (block) { o += shut ? "</div>" : "<div>"; return; }
    for (auto g : G) if (name == g) return;
    if (name.find('-') != std::string::npos) return;                       // home-made tags
    if (name == "meta" && tag.find("efresh") == std::string::npos) return;
    if (shut) { o += "</" + name + ">"; return; }
    std::string r = "<" + name, lazy, src; bool anchor = false;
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
      if (is(a, "id") && has && name != "input" && name != "a") { o += "<a name=\"" + v + "\"></a>"; anchor = true; continue; }
      if (drop(a, name)) continue;
      r += " " + a; if (has) r += "=\"" + v + "\"";
    }
    (void)anchor;
    if (name == "img") {
      if (!lazy.empty() && (src.empty() || !strncasecmp(src.c_str(), "data:", 5))) src = lazy;
      if (src.empty() || !strncasecmp(src.c_str(), "data:", 5) || src.find(".svg") != std::string::npos) return;
      r += " src=\"" + src + "\"";
    }
    o += r + ">";
  }
  void add(const char *d, size_t n, std::string &o) {
    for (size_t i = 0; i < n; i++) {
      char c = d[i];
      if (state == TEXT) {
        if (c == '<') { state = TAG; tag.clear(); quote = 0; continue; }
        if (c == '\n' || c == '\r' || c == '\t') c = c == '\r' ? ' ' : c;
        bool s = c == ' ' || c == '\n' || c == '\t';
        if (s && space && !pre) continue;
        space = s; byte(c, o);
      } else if (state == TAG) {
        if (tag.empty() && !isalpha((uint8_t)c) && c != '/' && c != '!' && c != '?') { o += "&lt;"; state = TEXT; space = false; i--; continue; }     // just a "less than"
        if (c == '>' && !quote) {
          state = TEXT; std::string t; for (char k : tag) byte(k, t); tag = t;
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
  bool pre = false;
};
