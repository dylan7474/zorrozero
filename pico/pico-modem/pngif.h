/* Turns a PNG picture into a GIF while it streams through, for browsers that have no (working) PNG decoder. The whole picture
   is never in the memory: 32 KB of unpacked data at most, two lines, and the GIF's code table. Pictures wider than WIDE are
   made smaller. Pictures with their own list of colours keep it; others get 216 colours with dots in between, and greys stay
   greys. See-through parts stay see-through, half see-through parts are put on white. Interlaced ones cannot be done.
   Plain C++ with no Arduino calls: test/pngif-test.cpp */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

struct PngGif {
  enum { WIDE = 600, CODES = 1024, LINE = 8200 };
  enum Result { HUNGRY, AGAIN, DONE, BAD };      // needs more of the PNG / call again / finished / not possible

  /* Before anything goes out: 0 = not known yet, 1 = it can be done, -1 = it cannot */
  int possible = 0;
  bool started = false;

  void feed(const uint8_t *d, size_t n) {        // the file: the packed picture goes to z, the lists of colours are kept
    while (n && possible >= 0 && !ended) {
      if (part == DATA) {
        size_t k = n < left ? n : left;
        if (kind == IDAT) z.append((const char *)d, k);
        else for (size_t i = 0; i < k; i++) {
          if (kind == IHDR && at < 13) head[at] = d[i];
          else if (kind == PLTE && at < 768) pal[at / 3][at % 3] = d[i];
          else if (kind == TRNS && at < 256) { trns[at] = d[i]; ntrns = at + 1; }
          at++;
        }
        d += k; n -= k; left -= k;
        if (!left) { part = CRC; left = 4; if (kind == IHDR) look(); }
        continue;
      }
      uint8_t c = *d++; n--;
      if (part == SIGN) { static const uint8_t S[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 }; if (c != S[at]) { possible = -1; return; } if (++at == 8) { part = NAME; at = 0; } continue; }
      if (part == CRC) { if (!--left) { part = NAME; at = 0; } continue; }
      name[at++] = c;
      if (at < 8) continue;
      left = (uint32_t)name[0] << 24 | name[1] << 16 | name[2] << 8 | name[3]; at = 0;
      kind = !memcmp(name + 4, "IHDR", 4) ? IHDR : !memcmp(name + 4, "PLTE", 4) ? PLTE : !memcmp(name + 4, "tRNS", 4) ? TRNS : !memcmp(name + 4, "IDAT", 4) ? IDAT : OTHER;
      if (!memcmp(name + 4, "IEND", 4)) ended = true;
      if (left > 0x7fffffff || (kind != IHDR && !possible)) { possible = -1; return; }
      part = left ? DATA : CRC; if (!left) left = 4;
    }
  }

  /* Once possible = 1: takes all the memory for the picture. false = there is not enough, and nothing was taken. A `new` that
     fails stops the Pico for good, so everything is tried with malloc first. */
  bool prepare() {
    if (win) return true;
    uint64_t all = (uint64_t)h * (lineLen + 1); wsize = 256; while (wsize < 32768 && wsize < all) wsize *= 2;
    size_t want[] = { wsize, lineLen + 1, lineLen, W * 8u, CODES * 2, CODES * 2, CODES }; void *got[7]; bool ok = true;
    for (int i = 0; i < 7; i++) { got[i] = malloc(want[i]); ok &= got[i] != nullptr; }
    for (void *g : got) free(g);
    if (!ok) return false;
    win.reset(new uint8_t[wsize]);
    cur.assign(lineLen + 1, 0); prev.assign(lineLen, 0); sum.assign(W * 4, 0); child.assign(CODES, 0); sib.assign(CODES, 0); sym.assign(CODES, 0);
    return true;
  }

  /* Makes some of the GIF: about 1 KB, or a few lines */
  Result run(std::string &o) {
    if (possible < 0) return BAD;
    if (!possible) return ended ? BAD : HUNGRY;
    if (!started) { if (z.empty()) return ended ? BAD : HUNGRY; if (!prepare()) return BAD; begin(o); }
    lines = 0;
    while (row < h) {
      if (o.size() > 1000 || lines > 3) { trim(); return AGAIN; }
      Result r = inflate(o);
      if (r == BAD) return BAD;
      if (r == HUNGRY) { trim(); return ended ? BAD : HUNGRY; }
      if (r == DONE && row < h) return BAD;
    }
    if (!closed) { closed = true; code(o, prefix); widen(); code(o, 257); if (nbits) byte(o, bits); flush(o); o += '\0'; o += ';'; }
    return DONE;
  }

private:
  enum { SIGN, NAME, DATA, CRC }; enum { OTHER, IHDR, PLTE, TRNS, IDAT };
  int part = SIGN, kind = OTHER; uint32_t at = 0, left = 0; uint8_t name[8], head[13]; bool ended = false, closed = false;
  uint8_t pal[256][3] = {}, trns[256] = {}; int ntrns = 0;
  uint32_t w = 0, h = 0, row = 0, lineLen = 0, linePos = 0; int depth = 0, type = 0, ch = 0, bpp = 1, f = 1, W = 0, H = 0, lines = 0, group = 0;
  bool exact = false, grey = false;              // the GIF has the PNG's own colours / 255 greys
  std::vector<uint8_t> cur, prev; std::vector<uint16_t> sum;
  std::string z;

  static uint32_t be(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
  void look() {
    w = be(head); h = be(head + 4); depth = head[8]; type = head[9];
    static const int8_t CH[7] = { 1, 0, 3, 1, 2, 0, 4 };
    possible = -1;
    if (!w || !h || w > 20000 || h > 20000 || type > 6 || !CH[type] || head[10] || head[11] || head[12]) return;
    if (depth != 8 && !(depth == 16 && type != 3) && !((depth == 1 || depth == 2 || depth == 4) && (type == 0 || type == 3))) return;
    ch = CH[type]; lineLen = (w * ch * depth + 7) / 8; bpp = ch * depth / 8; if (!bpp) bpp = 1;
    f = (w + WIDE - 1) / WIDE; if (lineLen > LINE || f > 16) return;
    W = (w + f - 1) / f; H = (h + f - 1) / f;
    grey = type == 0 || type == 4; exact = type == 3 && f == 1;
    possible = 1;
  }

  /* ---- the GIF ---- */
  std::vector<uint16_t> child, sib; std::vector<uint8_t> sym; int next = 258, size = 9, prefix = -1, nbits = 0, nblock = 0; uint32_t bits = 0; uint8_t block[256]; int clear = 255;
  void byte(std::string &o, uint8_t b) { block[nblock++] = b; if (nblock == 255) flush(o); }
  void flush(std::string &o) { if (nblock) { o += (char)nblock; o.append((char *)block, nblock); nblock = 0; } }
  void code(std::string &o, int c) { bits |= (uint32_t)c << nbits; nbits += size; while (nbits >= 8) { byte(o, bits); bits >>= 8; nbits -= 8; } }
  void widen() { if (next == 1 << size) size++; }      // the reader is one code behind, and catches up here
  void fresh() { std::fill(child.begin(), child.end(), 0); next = 258; size = 9; }
  void pixel(std::string &o, uint8_t c) {
    if (prefix < 0) { prefix = c; return; }
    for (int i = child[prefix]; i; i = sib[i]) if (sym[i] == c) { prefix = i; return; }
    code(o, prefix);
    if (next < CODES) { sym[next] = c; sib[next] = child[prefix]; child[prefix] = next; if (next == 1 << size) size++; next++; }
    else { widen(); code(o, 256); fresh(); }
    prefix = c;
  }
  void begin(std::string &o) {
    started = true;
    if (exact) { clear = -1; for (int i = 0; i < ntrns; i++) { if (trns[i] < 128 && clear < 0) clear = i; for (int k = 0; k < 3; k++) pal[i][k] = trns[i] < 128 ? 255 : white(pal[i][k], trns[i]); } }
    else clear = type == 4 || type == 6 || ntrns ? 255 : -1;
    o += "GIF89a"; put16(o, W); put16(o, H); o += (char)0xf7; o += '\0'; o += '\0';
    for (int i = 0; i < 256; i++) for (int k = 0; k < 3; k++)
      o += exact ? (char)pal[i][k] : grey ? (char)i : i < 216 ? (char)(51 * (k == 0 ? i / 36 : k == 1 ? i / 6 % 6 : i % 6)) : '\0';
    if (clear >= 0) { o.append("\x21\xf9\x04\x01\0\0", 6); o += (char)clear; o += '\0'; }
    o += ','; put16(o, 0); put16(o, 0); put16(o, W); put16(o, H); o += '\0'; o += '\x08'; code(o, 256);
  }
  static void put16(std::string &o, int v) { o += (char)v; o += (char)(v >> 8); }
  static uint8_t white(int c, int a) { return (c * a + 255 * (255 - a) + 127) / 255; }

  void line(std::string &o) {                    // one line of the PNG is complete
    uint8_t *p = &cur[1], *u = prev.data();
    switch (cur[0]) {
      case 1: for (uint32_t i = bpp; i < lineLen; i++) p[i] += p[i - bpp]; break;
      case 2: for (uint32_t i = 0; i < lineLen; i++) p[i] += u[i]; break;
      case 3: for (uint32_t i = 0; i < lineLen; i++) p[i] += ((i >= (uint32_t)bpp ? p[i - bpp] : 0) + u[i]) / 2; break;
      case 4: for (uint32_t i = 0; i < lineLen; i++) {
        int a = i >= (uint32_t)bpp ? p[i - bpp] : 0, b = u[i], c = i >= (uint32_t)bpp ? u[i - bpp] : 0, q = a + b - c, pa = abs(q - a), pb = abs(q - b), pc = abs(q - c);
        p[i] += pa <= pb && pa <= pc ? a : pb <= pc ? b : c; } break;
    }
    memcpy(u, p, lineLen);
    if (exact) for (uint32_t x = 0; x < w; x++) { int v = get(p, x); if (clear >= 0 && v < ntrns && trns[v] < 128) v = clear; pixel(o, v); }
    else {
      int s = depth == 16 ? 2 : 1;
      for (uint32_t x = 0; x < w; x++) {
        uint16_t *t = &sum[x / f * 4]; int r, g, b, a = 255;
        if (type == 3) { int v = get(p, x); r = pal[v][0]; g = pal[v][1]; b = pal[v][2]; if (v < ntrns) a = trns[v]; }
        else if (grey) {
          if (type == 0) { int v = depth < 8 ? get(p, x) : p[x * s]; if (ntrns >= 2 && v == (depth == 16 ? trns[0] : trns[1]) && (depth < 16 || p[x * 2 + 1] == trns[1])) a = 0; r = depth < 8 ? v * 255 / ((1 << depth) - 1) : v; }
          else { r = p[x * 2 * s]; a = p[(x * 2 + 1) * s]; }
          g = b = r;
        } else { const uint8_t *q = p + x * ch * s; r = q[0]; g = q[s]; b = q[2 * s]; if (type == 6) a = q[3 * s]; else if (ntrns >= 6 && r == trns[s == 2 ? 0 : 1] && g == trns[s == 2 ? 2 : 3] && b == trns[s == 2 ? 4 : 5]) a = 0; }
        t[0] += white(r, a); t[1] += white(g, a); t[2] += white(b, a); t[3] += a;
      }
      if (++group == f || row == h - 1) {
        static const int8_t B[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        int y = row / f;
        for (int x = 0; x < W; x++) {
          uint16_t *t = &sum[x * 4]; int n = group * (x == W - 1 ? (int)w - (W - 1) * f : f);
          if (clear >= 0 && t[3] / n < 128) { pixel(o, 255); continue; }
          if (grey) { int v = t[0] / n; pixel(o, clear >= 0 && v == 255 ? 254 : v); continue; }
          int c = 0; for (int k = 0; k < 3; k++) { int v = (t[k] / n * 16 + (B[y & 3][x & 3] * 2 + 1) * 51 / 2) / (51 * 16); c = c * 6 + (v > 5 ? 5 : v); }
          pixel(o, c);
        }
        group = 0; std::fill(sum.begin(), sum.end(), 0);
      }
    }
    row++; lines++; linePos = 0;
  }
  int get(const uint8_t *p, uint32_t x) { return depth == 8 ? p[x] : p[x * depth / 8] >> (8 - depth - x * depth % 8) & ((1 << depth) - 1); }

  /* ---- unpacking: goes on where it was when more has arrived ---- */
  struct Huff { uint16_t count[16], symbol[288]; };
  std::unique_ptr<uint8_t[]> win; uint32_t wsize = 0, wmask = 0, wpos = 0, used = 0; size_t zp = 0; int zb = 0; bool last = false, dry = false; uint32_t stored = 0; int mode = 0;
  Huff lit, dist;
  int take(int n) { int v = 0; for (int i = 0; i < n; i++) { if (zp >= z.size()) { dry = true; return 0; } v |= ((uint8_t)z[zp] >> zb & 1) << i; if (++zb == 8) { zb = 0; zp++; } } return v; }
  void trim() { z.erase(0, zp); zp = 0; }
  static bool build(Huff &t, const uint8_t *len, int n) {
    memset(t.count, 0, sizeof t.count); for (int i = 0; i < n; i++) t.count[len[i]]++;
    int over = 1; for (int i = 1; i < 16; i++) { over = over * 2 - t.count[i]; if (over < 0) return false; }
    uint16_t off[16]; off[1] = 0; for (int i = 1; i < 15; i++) off[i + 1] = off[i] + t.count[i];
    for (int i = 0; i < n; i++) if (len[i]) t.symbol[off[len[i]]++] = i;
    t.count[0] = 0; return true;
  }
  int decode(const Huff &t) { int c = 0, first = 0, idx = 0; for (int l = 1; l < 16; l++) { c |= take(1); if (dry) return 0; int n = t.count[l]; if (c - n < first) return t.symbol[idx + c - first]; idx += n; first = (first + n) << 1; c <<= 1; } return -1; }
  void give(std::string &o, uint8_t b) { win[wpos & wmask] = b; wpos++; if (used <= wmask) used++; if (row >= h) return; cur[linePos++] = b; if (linePos == lineLen + 1) line(o); }
  Result tables() {
    static const uint8_t ORD[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t len[320] = {}; int nl = take(5) + 257, nd = take(5) + 1, nc = take(4) + 4; if (dry) return HUNGRY; if (nl > 286 || nd > 30) return BAD;
    for (int i = 0; i < nc; i++) len[ORD[i]] = take(3); if (dry) return HUNGRY; if (!build(lit, len, 19)) return BAD;
    memset(len, 0, sizeof len);
    for (int i = 0; i < nl + nd;) {
      int s = decode(lit); if (dry) return HUNGRY; if (s < 0) return BAD;
      if (s < 16) { len[i++] = s; continue; }
      int v = 0, k; if (s == 16) { if (!i) return BAD; v = len[i - 1]; k = 3 + take(2); } else k = s == 17 ? 3 + take(3) : 11 + take(7);
      if (dry) return HUNGRY; if (i + k > nl + nd) return BAD; while (k--) len[i++] = v;
    }
    return build(lit, len, nl) && build(dist, len + nl, nd) ? DONE : BAD;
  }
  Result inflate(std::string &o) {               // one step
    size_t p = zp; int b = zb; dry = false; Result r = AGAIN;
    if (mode == 0) { int c = take(8), g = take(8); if (!dry) { if ((c & 15) != 8 || c >> 4 > 7 || (c * 256 + g) % 31 || g & 32) return BAD; wmask = std::min<uint32_t>(256u << (c >> 4), wsize) - 1; mode = 1; } }      // a small picture never looks back further than its own size
    else if (mode == 1) {
      if (last) return DONE;
      bool l = take(1); int t = take(2);
      if (!dry && t == 0) { if (zb) { zb = 0; zp++; } int n = take(16), m = take(16); if (!dry) { if ((n ^ m) != 0xffff) return BAD; stored = n; last = l; mode = 2; } }
      else if (!dry && t == 1) { uint8_t len[288]; for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; build(lit, len, 288); memset(len, 5, 30); build(dist, len, 30); last = l; mode = 3; }
      else if (!dry && t == 2) { r = tables(); if (r == BAD) return BAD; if (r == DONE) { last = l; mode = 3; r = AGAIN; } }
      else if (!dry) return BAD;
    } else if (mode == 2) { if (!stored) mode = 1; else { int c = take(8); if (!dry) { stored--; give(o, c); } } }
    else {
      static const uint16_t LB[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 }, DB[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
      static const uint8_t LE[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 }, DE[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
      int s = decode(lit);
      if (!dry) {
        if (s < 0 || s > 285) return BAD;
        if (s < 256) give(o, s); else if (s == 256) mode = 1;
        else {
          int n = LB[s - 257] + take(LE[s - 257]), d = decode(dist);
          if (!dry) { if (d < 0 || d > 29) return BAD; uint32_t back = DB[d] + take(DE[d]); if (!dry) { if (back > used) return BAD; while (n--) give(o, win[(wpos - back) & wmask]); } }
        }
      }
    }
    if (dry) { zp = p; zb = b; return HUNGRY; }
    return r;
  }
};
