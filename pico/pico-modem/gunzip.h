/* gunzip.h: unpacks a web page (gzip, RFC 1951 and 1952) or the inside of a PNG (zlib, RFC 1950) while it arrives, a little at a time. Most websites pack a page to a fifth or less.
   put() what came, at most room(); then run() until it says HUNGRY. What came out must be remembered, 32 KB of it at most: make(size) takes the memory for both, and free() gives it back.
   Plain C++ with no Arduino calls: test/gunzip-test.cpp. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#pragma GCC push_options
#pragma GCC optimize("O2")
struct Gunzip {
  enum { IN = 1500, HEADER = 700 }; enum Result { BAD = -1, HUNGRY = 0, DONE = 1, AGAIN = 2 };
  typedef void (*Sink)(const uint8_t *d, int n);
  struct Huff { uint16_t fast[512], count[16], sym[288]; } lit, dist;
  uint8_t in[IN], lens[320], *win; int WIN; bool zlib; int have, at, nb, state; uint32_t bits, stored, total; bool final, over; int pos, from;
  enum { START, BLOCK, STORED, CODES, END };
  static Gunzip *make(int size) { Gunzip *g = (Gunzip *)malloc(sizeof(Gunzip) + size); if (g) { g->WIN = size; g->win = (uint8_t *)(g + 1); g->open(); } return g; }      // size: a power of 2
  void open(bool z = false) { zlib = z; pad = have = at = nb = 0; bits = stored = total = 0; final = over = false; pos = from = 0; state = START; }
  int room() { if (at) { memmove(in, in + at, have - at); have -= at; at = 0; } return IN - have; }
  void put(const uint8_t *d, int n) { memcpy(in + have, d, n); have += n; }
  void fill() { while (nb <= 24) { uint32_t b = 0; if (at < have) b = in[at++]; else if (++pad > 4) over = true;       /* a few zeros after the end do no harm */ bits |= b << nb; nb += 8; } }
  int pad;
  uint32_t get(int n) { if (!n) return 0; if (nb < n) fill(); uint32_t v = bits & ((1u << n) - 1); bits >>= n; nb -= n; return v; }
  static bool build(Huff &h, const uint8_t *l, int n) {
    uint16_t offs[16], next[16]; int left = 1; memset(h.count, 0, sizeof h.count); memset(h.fast, 0, sizeof h.fast); for (int i = 0; i < n; i++) h.count[l[i]]++; h.count[0] = 0;
    for (int i = 1; i < 16; i++) { left = left * 2 - h.count[i]; if (left < 0) return false; }
    offs[1] = 0; next[1] = 0; for (int i = 1; i < 15; i++) { offs[i + 1] = offs[i] + h.count[i]; next[i + 1] = (next[i] + h.count[i]) << 1; }
    for (int i = 0; i < n; i++) if (int k = l[i]) { h.sym[offs[k]++] = i; int c = next[k]++; if (k < 10) { int r = 0; for (int b = 0; b < k; b++) r |= (c >> b & 1) << (k - 1 - b); for (; r < 512; r += 1 << k) h.fast[r] = k << 9 | i; } }
    return true;
  }
  int symbol(const Huff &h) {
    if (nb < 15) fill(); int e = h.fast[bits & 511]; if (e) { bits >>= e >> 9; nb -= e >> 9; return e & 511; }
    int code = 0, first = 0, index = 0; uint32_t b = bits; for (int k = 1; k < 16; k++) { code |= b & 1; b >>= 1; int c = h.count[k]; if (code - c < first) { bits = b; nb -= k; return h.sym[index + code - first]; } index += c; first = (first + c) << 1; code <<= 1; } return -1;
  }
  bool tables(int kind) {                     // the codes of a block
    if (kind == 1) { int i = 0; for (; i < 144; i++) lens[i] = 8; for (; i < 256; i++) lens[i] = 9; for (; i < 280; i++) lens[i] = 7; for (; i < 288; i++) lens[i] = 8; build(lit, lens, 288); memset(lens, 5, 30); return build(dist, lens, 30); }
    static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 }; int nl = get(5) + 257, nd = get(5) + 1, nc = get(4) + 4, n = 0; if (nl > 286 || nd > 30) return false;
    memset(lens, 0, 19); for (int i = 0; i < nc; i++) lens[order[i]] = get(3); if (!build(lit, lens, 19)) return false;
    while (n < nl + nd) { int s = symbol(lit), v = 0, k; if (s < 0 || over) return false; if (s < 16) { lens[n++] = s; continue; } if (s == 16) { if (!n) return false; v = lens[n - 1]; k = 3 + get(2); } else k = s == 17 ? 3 + get(3) : 11 + get(7); if (n + k > nl + nd) return false; while (k--) lens[n++] = v; }
    return lens[256] && build(lit, lens, nl) && build(dist, lens + nl, nd);
  }
  int header(bool last) {                     // what stands before a gzip file: its length, 0 = more needed, -1 = this is something else
    if (zlib) return have < 2 ? last ? -1 : 0 : (in[0] & 15) != 8 || in[0] >> 4 > 7 || (in[0] * 256 + in[1]) % 31 || in[1] & 32 ? -1 : 2;
    if (have < 10) return last ? -1 : 0; if (in[0] != 31 || in[1] != 139 || in[2] != 8) return -1; int f = in[3], p = 10;
    if (f & 4) { if (have < p + 2) return last ? -1 : 0; p += 2 + (in[p] | in[p + 1] << 8); } for (int k = 8; k <= 16; k *= 2) if (f & k) { while (p < have && in[p]) p++; p++; } if (f & 2) p += 2;
    return p <= have ? p : last || have > IN - 300 ? -1 : 0;
  }
  void flush(Sink out) { if (pos > from) out(win + from, pos - from); if (pos == WIN) pos = 0; from = pos; }
  /* About `most` bytes to out(), up to 258 more. last: nothing will come after what we have */
  Result run(Sink out, int most, bool last) {
    static const uint16_t lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 }, db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const uint8_t le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 }, de[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    uint32_t stop = total + most;
    for (;;) {
      if (state == END) return DONE;
      if (total >= stop) { flush(out); return AGAIN; }
      if (state == START) { int k = header(last); if (k < 1) return k ? BAD : HUNGRY; at = k; state = BLOCK; continue; }
      if (state == BLOCK) {
        if (final) { flush(out); state = END; return DONE; } if (!last && have - at < HEADER) { flush(out); return HUNGRY; }
        final = get(1); int kind = get(2); if (kind == 3 || over) return BAD;
        if (!kind) { get(nb & 7); uint32_t a = get(16), b = get(16); if (over || a != (b ^ 0xFFFF)) return BAD; stored = a; state = STORED; } else { if (!tables(kind) || over) return BAD; state = CODES; }
        continue;
      }
      if (state == STORED) { if (!stored) { state = BLOCK; continue; } if (nb < 8 && at >= have) { flush(out); return last ? BAD : HUNGRY; } win[pos++] = nb >= 8 ? get(8) : in[at++]; stored--; total++; if (pos == WIN) flush(out); continue; }
      while (total < stop) {
        if (!last && nb + (have - at) * 8 < 64) { flush(out); return HUNGRY; }
        int s = symbol(lit); if (s < 256) { if (s < 0 || over) return BAD; win[pos++] = s; total++; if (pos == WIN) flush(out); continue; }
        if (s == 256) { state = BLOCK; break; } s -= 257; if (s > 28) return BAD; int len = lb[s] + get(le[s]); s = symbol(dist); if (s < 0 || s > 29) return BAD; uint32_t far = db[s] + get(de[s]); if (over || far > total || far > (uint32_t)WIN) return BAD;
        total += len; int p = (pos - far) & (WIN - 1); while (len--) { win[pos++] = win[p]; p = (p + 1) & (WIN - 1); if (pos == WIN) flush(out); }
      }
    }
  }
};
#pragma GCC pop_options
