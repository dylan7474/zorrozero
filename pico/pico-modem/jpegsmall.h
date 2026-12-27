/* Makes a JPEG picture smaller while it streams through, for any browser that uses the Pico as its proxy: at most WIDE dots
   wide, and packed tighter. jpeg.h unpacks it, and this packs it again, 16 rows at a time. What the camera wrote about itself
   is left out. Whatever cannot be made smaller (progressive ones, too little memory) comes out as it was.
   Plain C++ with no Arduino calls: test/jpegsmall-test.cpp */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "jpeg.h"

struct JpegSmall {
  enum { WIDE = 600, HEADER = 4000, QUALITY = 45 };
  enum Result { HUNGRY, AGAIN, DONE, BAD };      // needs more of it / call again / finished / it broke off
  int way = 0;                                   // 0 = not known yet, 1 = it is made smaller, -1 = it goes out as it was
  int w = 0, h = 0;                              // of the original
  int wide = WIDE, high = 0;                     // the most it may be; high = 0: any
  bool flat = false;                             // half as high: for a screen whose dots are twice as tall as wide
  uint32_t length = 0;                           // of the file, if we know
  size_t (*memory)() = nullptr; size_t spare = 0;                   // this much must stay free
  JpegSmall() {} JpegSmall(const JpegSmall &) = delete; ~JpegSmall() { release(); }

  void feed(const char *d, size_t n) { in.append(d, n); }
  /* Gives about 1 KB at a time. ended: no more will come */
  Result run(std::string &o, bool ended) {
    if (ready.size()) { give(o); return AGAIN; }
    if (finished) return DONE;
    if (!way) { header(); if (!way && ended) way = -1; if (!way) return HUNGRY; if (way < 0) { release(); in.insert(0, kept); std::string().swap(kept); } return AGAIN; }
    if (way < 0) { if (in.empty()) return ended ? DONE : HUNGRY; o.swap(in); std::string().swap(in); return AGAIN; }
    int k = jp_room(jp); if (k > (int)in.size()) k = in.size(); if (k > 1024) k = 1024;
    me = this; int r = jp_feed(jp, (const uint8_t *)in.data(), k, ended && k == (int)in.size()); in.erase(0, k);
    if (r == JP_DONE || r < 0) { finish(); finished = true; release(); return AGAIN; }        // broken off: what we have is still a whole picture
    if (r == 2 || ready.size() || in.size()) { if (!r && !k && in.size()) { finish(); finished = true; release(); } return AGAIN; }
    return ended ? BAD : HUNGRY;
  }

private:
  std::string in, kept, ready; Jpeg *jp = nullptr; bool finished = false; static JpegSmall *me;
  struct Code { uint16_t c; uint8_t n; };
  struct Pack { uint8_t q[2][64]; uint16_t inv[2][64]; Code dc[2][12], ac[2][256]; int W, H, mcux, rows, dcs[3]; uint32_t bits; int nbits; uint8_t plane[1]; } *p = nullptr;
  void release() { if (jp) { jp_close(jp); free(jp); jp = nullptr; } free(p); p = nullptr; }
  void give(std::string &o) { size_t k = ready.size() < 1000 ? ready.size() : 1000; o.append(ready, 0, k); ready.erase(0, k); if (ready.empty() && finished) std::string().swap(ready); }

  /* ---- what stands before the picture: kept, without the long stories, until we know what to do ---- */
  uint32_t skip = 0;
  void header() {
    for (;;) {
      if (skip) { uint32_t k = in.size() < skip ? in.size() : skip; in.erase(0, k); skip -= k; if (skip) return; }
      if (in.size() < 4) return;
      const uint8_t *b = (const uint8_t *)in.data(); const int m = b[1], n = b[2] << 8 | b[3];
      if (kept.empty()) { if (b[0] != 0xff || m != 0xd8) { way = -1; return; } kept.append(in, 0, 2); in.erase(0, 2); continue; }
      if (b[0] != 0xff || (m >= 0xd0 && m <= 0xd9) || n < 2) { way = -1; return; }
      if (m == 0xff) { in.erase(0, 1); continue; }
      if (((m >= 0xe0 && m <= 0xef) || m == 0xfe) && !(m == 0xe0 && n < 40) && !(m == 0xee && n < 40)) { skip = n + 2; continue; }
      if (kept.size() + n + 2 > HEADER) { way = -1; return; }
      if ((int)in.size() < n + 2) return;
      if (m == 0xee && n >= 14 && !b[15]) { way = -1; return; }                  // not the usual kind of colours
      if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
        if (m > 0xc1 || n < 8 || b[4] != 8 || (b[9] != 1 && b[9] != 3)) { way = -1; return; }
        h = b[5] << 8 | b[6]; w = b[7] << 8 | b[8];
        if (w < 16 || h < 16 || w > 8000 || h > 8000 || (w <= wide && (!high || h <= high) && length && length < 1000 + (uint32_t)w * h / (flat ? 16 : 8))) { way = -1; return; }      // there is little to win
      }
      kept.append(in, 0, n + 2); in.erase(0, n + 2);
      if (m == 0xda) { way = w && start() ? 1 : -1; return; }
    }
  }
  bool start() {
    int W = w > wide ? wide : w, H = (int)((int64_t)h * W / w); if (high && H > high) { H = high; W = (int)((int64_t)w * H / h); } if (flat) H = (H + 1) / 2; if (H < 1) H = 1; if (W < 1) W = 1;
    const int mx = (W + 15) / 16, all = sizeof(Pack) + mx * 384;                 // 16 rows: light, and two colours at half the size
    if (!(jp = (Jpeg *)malloc(sizeof(Jpeg))) || !(p = (Pack *)malloc(all))) return false;
    memset(p, 0, all); p->W = W; p->H = H; p->mcux = mx; jp_open(jp, row, W, H); me = this;
    for (size_t i = 0; i < kept.size();) { int k = jp_room(jp); if (k > (int)(kept.size() - i)) k = kept.size() - i; if (!k || jp_feed(jp, (const uint8_t *)kept.data() + i, k, false) < 0) return false; i += k; }
    if (!jp->scan || (memory && memory() < spare)) return false;
    std::string().swap(kept); begin(); return true;
  }

  /* ---- packing ---- */
  static const uint8_t *counts(int t) {                    // the usual Huffman tables: light DC, colour DC, light AC, colour AC
    static const uint8_t N[4][16] = { { 0,1,5,1,1,1,1,1,1 }, { 0,3,1,1,1,1,1,1,1,1,1 }, { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125 }, { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119 } }; return N[t]; }
  static const uint8_t *values(int t) {
    static const uint8_t D[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
    static const uint8_t A[2][162] = { {
      0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa }, {
      0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa } };
    return t < 2 ? D : A[t - 2]; }
  void put16(int v) { ready += (char)(v >> 8); ready += (char)v; }
  void begin() {
    static const uint8_t Q[2][64] = { {                    // in the order of the lines, not zigzag
      16,11,10,16,24,40,51,61, 12,12,14,19,26,58,60,55, 14,13,16,24,40,57,69,56, 14,17,22,29,51,87,80,62, 18,22,37,56,68,109,103,77, 24,35,55,64,81,104,113,92, 49,64,78,87,103,121,120,101, 72,92,95,98,112,100,103,99 }, {
      17,18,24,47,99,99,99,99, 18,21,26,66,99,99,99,99, 24,26,56,99,99,99,99,99, 47,66,99,99,99,99,99,99, 99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99 } };
    static const uint8_t J[20] = { 0xff,0xd8, 0xff,0xe0,0,16,'J','F','I','F',0,1,1,0,0,1,0,1,0,0 };
    ready.reserve(3500); ready.append((const char *)J, 20); const int s = 5000 / QUALITY;
    for (int t = 0; t < 2; t++) {
      ready += "\xff\xdb"; put16(67); ready += (char)t;
      for (int i = 0; i < 64; i++) { int v = (Q[t][i] * s + 50) / 100; p->q[t][i] = v < 2 ? 2 : v > 255 ? 255 : v; p->inv[t][i] = 65536 / p->q[t][i]; }
      for (int i = 0; i < 64; i++) ready += (char)p->q[t][jp_zz[i]];
    }
    ready += "\xff\xc0"; put16(17); ready += '\x08'; put16(p->H); put16(p->W); static const uint8_t C[10] = { 3, 1,0x22,0, 2,0x11,1, 3,0x11,1 }; ready.append((const char *)C, 10);
    for (int t = 0; t < 4; t++) {
      const uint8_t *n = counts(t), *v = values(t); int all = 0, c = 0; for (int i = 0; i < 16; i++) all += n[i];
      ready += "\xff\xc4"; put16(19 + all); ready += (char)((t & 2 ? 0x10 : 0) | (t & 1)); ready.append((const char *)n, 16); ready.append((const char *)v, all);
      Code *o = t & 2 ? p->ac[t & 1] : p->dc[t & 1]; for (int l = 1; l <= 16; l++, c <<= 1) for (int i = 0; i < n[l - 1]; i++) { o[*v].c = c++; o[*v++].n = l; }
    }
    static const uint8_t S[14] = { 0xff,0xda,0,12,3,1,0,2,0x11,3,0x11,0,63,0 }; ready.append((const char *)S, 14);
  }
  void bits(uint32_t v, int n) { p->bits = p->bits << n | v; p->nbits += n; while (p->nbits >= 8) { uint8_t b = p->bits >> (p->nbits -= 8); ready += (char)b; if (b == 0xff) ready += '\0'; } }
  static int size(int v) { if (v < 0) v = -v; int n = 0; while (v) { n++; v >>= 1; } return n; }
  void number(int v, int n) { if (n) bits((v < 0 ? v + (1 << n) - 1 : v) & ((1 << n) - 1), n); }
  static void turn(const int32_t *s, int32_t *d, int down) {       // eight numbers to eight waves
    int32_t a[4], b[4]; for (int i = 0; i < 4; i++) { a[i] = s[i] + s[7 - i]; b[i] = s[i] - s[7 - i]; }
    const int32_t r = 1 << (down - 1), e0 = a[0] + a[3], e1 = a[1] + a[2], o0 = a[0] - a[3], o1 = a[1] - a[2];
    d[0] = (724 * (e0 + e1) + r) >> down; d[32] = (724 * (e0 - e1) + r) >> down; d[16] = (946 * o0 + 392 * o1 + r) >> down; d[48] = (392 * o0 - 946 * o1 + r) >> down;
    d[8] = (1004 * b[0] + 851 * b[1] + 569 * b[2] + 200 * b[3] + r) >> down; d[24] = (851 * b[0] - 200 * b[1] - 1004 * b[2] - 569 * b[3] + r) >> down;
    d[40] = (569 * b[0] - 1004 * b[1] + 200 * b[2] + 851 * b[3] + r) >> down; d[56] = (200 * b[0] - 569 * b[1] + 851 * b[2] - 1004 * b[3] + r) >> down;
  }
  void block(const uint8_t *s, int bpr, int k) {
    int32_t a[64], b[64]; const int t = k > 0; const uint16_t *inv = p->inv[t];
    for (int y = 0; y < 8; y++, s += bpr) { int32_t l[8]; for (int x = 0; x < 8; x++) l[x] = s[x] - 128; turn(l, a + y, 8); }        // b's lines stand upright now
    for (int y = 0; y < 8; y++) turn(a + y * 8, b + y, 14);
    auto small = [&](int z) { int v = b[z], u = v < 0 ? -v : v; u = ((uint32_t)u * inv[z] + 32768) >> 16; return v < 0 ? -u : u; };
    int v = small(0), d = v - p->dcs[k], n = size(d); p->dcs[k] = v; bits(p->dc[t][n].c, p->dc[t][n].n); number(d, n);
    int zero = 0; const Code *ac = p->ac[t];
    for (int i = 1; i < 64; i++) { if (!(v = small(jp_zz[i]))) { zero++; continue; } for (; zero > 15; zero -= 16) bits(ac[0xf0].c, ac[0xf0].n); n = size(v); const Code &c = ac[zero << 4 | n]; bits(c.c, c.n); number(v, n); zero = 0; }
    if (zero) bits(ac[0].c, ac[0].n);
  }
  static void row(int, const uint8_t *c) { me->take(c); }
  void take(const uint8_t *c) {                            // one row of the smaller picture
    const int X = p->mcux * 16, y = p->rows & 15; uint8_t *Y = p->plane + y * X, *B = p->plane + 16 * X + (y >> 1) * (X / 2), *R = B + 4 * X;
    int b = 0, r = 0; for (int x = 0; x < X; x++) {
      const int g0 = c[0], g1 = c[1], g2 = c[2]; Y[x] = (77 * g0 + 150 * g1 + 29 * g2 + 128) >> 8; b += -43 * g0 - 85 * g1 + 128 * g2; r += 128 * g0 - 107 * g1 - 21 * g2; if (x < p->W - 1) c += 3;
      if (x & 1) { int u = ((b + 256) >> 9) + 128, v = ((r + 256) >> 9) + 128; u = u < 0 ? 0 : u > 255 ? 255 : u; v = v < 0 ? 0 : v > 255 ? 255 : v; if (y & 1) { B[x / 2] = (B[x / 2] + u + 1) >> 1; R[x / 2] = (R[x / 2] + v) >> 1; } else { B[x / 2] = u; R[x / 2] = v; } b = r = 0; } }
    p->rows++; if (y == 15) strip();
  }
  void strip() {
    const int X = p->mcux * 16; for (int m = 0; m < p->mcux; m++) { if (jp_breathe) jp_breathe(); const uint8_t *Y = p->plane + m * 16; block(Y, X, 0); block(Y + 8, X, 0); block(Y + 8 * X, X, 0); block(Y + 8 * X + 8, X, 0); const uint8_t *B = p->plane + 16 * X + m * 8; block(B, X / 2, 1); block(B + 4 * X, X / 2, 2); }
  }
  void finish() {                                          // rows that never came are the last one again
    const int X = p->mcux * 16, all = (p->H + 15) & ~15;
    if (!p->rows) memset(p->plane, 128, X * 24);
    while (p->rows < all) { int y = p->rows & 15; if (p->rows) { int f = (y + 15) & 15; memcpy(p->plane + y * X, p->plane + f * X, X); if (!(y & 1)) for (int k = 0; k < 2; k++) { uint8_t *C = p->plane + 16 * X + k * 4 * X; memcpy(C + (y >> 1) * (X / 2), C + (f >> 1) * (X / 2), X / 2); } } p->rows++; if (y == 15) strip(); if (ready.size() > 6000 && p->rows < p->H) break; }
    if (p->nbits) bits((1 << (8 - p->nbits)) - 1, 8 - p->nbits); ready += "\xff\xd9";
  }
};
inline JpegSmall *JpegSmall::me = nullptr;
