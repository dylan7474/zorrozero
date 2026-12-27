/* Turns a PNG picture into a GIF while it streams through, for browsers that have no (working) PNG decoder. The whole picture
   is never in the memory: 32 KB of unpacked data at most, two lines, and the GIF's code table. Pictures wider than WIDE are
   made smaller. Pictures with their own list of colours keep it; others get 216 colours with dots in between, and greys stay
   greys. See-through parts stay see-through, half see-through parts are put on white. Interlaced ones cannot be done.
   After to() it makes rows of a wanted size instead, on white, for Skywave (pocket.h).
   Plain C++ with no Arduino calls: test/pngif-test.cpp */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
#include "gunzip.h"
#include "jpeg.h"

struct PngGif {
  enum { WIDE = 600, CODES = 1024, LINE = 8200 };
  enum Result { HUNGRY, AGAIN, DONE, BAD };      // needs more of the PNG / call again / finished / not possible

  /* Before anything goes out: 0 = not known yet, 1 = it can be done, -1 = it cannot */
  int possible = 0;
  int wide = WIDE;                               // the most it may be; smaller than WIDE only counts for pictures of 480 and more
  bool started = false;

  PngGif() {} PngGif(const PngGif &) = delete; ~PngGif() { free(gz); }
  void to(JpRow row, int w, int h) { rows = row; tw = w; th = h; }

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
    if (gz) return true;
    uint64_t all = (uint64_t)h * (lineLen + 1); uint32_t wsize = 256; while (wsize < 32768 && wsize < all) wsize *= 2;
    const size_t codes = rows ? 1 : CODES; size_t want[] = { sizeof(Gunzip) + wsize, lineLen + 1, lineLen, W * 8u, codes * 2 + tw * 3, codes * 2, codes }; void *got[7]; bool ok = true;
    for (int i = 0; i < 7; i++) { got[i] = malloc(want[i]); ok &= got[i] != nullptr; }
    for (void *g : got) free(g);
    if (!ok) return false;
    if (!(gz = Gunzip::make(wsize))) return false; gz->open(true); if (rows) rgb.assign(tw * 3, 0);
    cur.assign(lineLen + 1, 0); prev.assign(lineLen, 0); sum.assign(W * 4, 0); child.assign(codes, 0); sib.assign(codes, 0); sym.assign(codes, 0);
    return true;
  }

  /* Makes some of the GIF: about 1 KB, or a few lines */
  Result run(std::string &o) {
    if (possible < 0) return BAD;
    if (!possible) return ended ? BAD : HUNGRY;
    if (!started) { if (z.empty()) return ended ? BAD : HUNGRY; if (!prepare()) return BAD; started = true; if (!rows) begin(o); }
    lines = 0;
    while (row < h) {
      if (o.size() > 1000 || lines > 3) return AGAIN;
      int k = std::min<int>(gz->room(), z.size()); gz->put((const uint8_t *)z.data(), k); z.erase(0, k); me = this; into = &o;
      int r = gz->run(give, 300, ended && z.empty());
      if (r == Gunzip::BAD) return BAD;
      if (r == Gunzip::HUNGRY) { if (!z.empty()) continue; return ended ? BAD : HUNGRY; }
      if (r == Gunzip::DONE && row < h) return BAD;
    }
    if (!closed && !rows) { closed = true; code(o, prefix); widen(); code(o, 257); if (nbits) byte(o, bits); flush(o); o += '\0'; o += ';'; }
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
    { const int m = w < 480 ? (int)WIDE : wide; f = (w + m - 1) / m; } if (lineLen > LINE || f > 16) return;
    W = (w + f - 1) / f; H = (h + f - 1) / f;
    if (rows) { if (tw < 1 || th < 1 || w / tw > 14 || h / th > 14) return; f = 1; W = tw < (int)w ? tw : w; H = th < (int)h ? th : h; }
    grey = type == 0 || type == 4; exact = type == 3 && f == 1 && !rows;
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
      int s = depth == 16 ? 2 : 1, cell = 0; uint32_t acc = 0;
      for (uint32_t x = 0; x < w; x++) {
        uint16_t *t = &sum[rows ? cell : x / f * 4]; if (rows && (acc += W) >= w) { acc -= w; cell += 4; } int r, g, b, a = 255;
        if (type == 3) { int v = get(p, x); r = pal[v][0]; g = pal[v][1]; b = pal[v][2]; if (v < ntrns) a = trns[v]; }
        else if (grey) {
          if (type == 0) { int v = depth < 8 ? get(p, x) : p[x * s]; if (ntrns >= 2 && v == (depth == 16 ? trns[0] : trns[1]) && (depth < 16 || p[x * 2 + 1] == trns[1])) a = 0; r = depth < 8 ? v * 255 / ((1 << depth) - 1) : v; }
          else { r = p[x * 2 * s]; a = p[(x * 2 + 1) * s]; }
          g = b = r;
        } else { const uint8_t *q = p + x * ch * s; r = q[0]; g = q[s]; b = q[2 * s]; if (type == 6) a = q[3 * s]; else if (ntrns >= 6 && r == trns[s == 2 ? 0 : 1] && g == trns[s == 2 ? 2 : 3] && b == trns[s == 2 ? 4 : 5]) a = 0; }
        t[0] += white(r, a); t[1] += white(g, a); t[2] += white(b, a); t[3] += rows ? 1 : a;
      }
      if (rows) rowDone();
      else if (++group == f || row == h - 1) {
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

  /* ---- unpacking (gunzip.h) ---- */
  Gunzip *gz = nullptr; std::string *into = nullptr; static PngGif *me;
  static void give(const uint8_t *d, int n) {
    PngGif &p = *me; while (n && p.row < p.h) { uint32_t k = p.lineLen + 1 - p.linePos; if (k > (uint32_t)n) k = n; memcpy(&p.cur[p.linePos], d, k); d += k; n -= k; if ((p.linePos += k) == p.lineLen + 1) p.line(*p.into); }
  }
  /* ---- rows of the wanted size ---- */
  JpRow rows = nullptr; int tw = 0, th = 0, cellY = 0, outY = 0; uint32_t downAcc = 0; std::vector<uint8_t> rgb;
  void rowDone() {
    if (jp_breathe) jp_breathe();
    if ((downAcc += H) < h) return; downAcc -= h;
    for (int x = 0; x < W; x++) { uint16_t *t = &sum[x * 4]; for (int k = 0; k < 3; k++) t[k] /= t[3]; }
    for (int x = 0; x < tw; x++) { const uint16_t *t = &sum[(tw == W ? x : x * W / tw) * 4]; for (int k = 0; k < 3; k++) rgb[x * 3 + k] = t[k]; }
    while (outY < th && outY * H / th == cellY) rows(outY++, rgb.data());
    cellY++; std::fill(sum.begin(), sum.end(), 0);
  }
};
inline PngGif *PngGif::me = nullptr;
