/* squeeze.h: makes raw deflate (RFC 1951) from at most 2048 bytes at a time, in 11 KB of memory: for the rows of a picture on a slow cable.
   One block with its own codes, or fixed codes if those come out smaller. Plain C: test/jpeg-test.cpp. */
#pragma once
#include <stdint.h>
#include <string.h>
#define SQ_IN 2048
#pragma GCC push_options
#pragma GCC optimize("O2")
static void (*sq_breathe)() = 0;                /* called often: the cable must not wait for us */
struct Squeeze { uint16_t tok[SQ_IN + 2], prev[SQ_IN], head[512]; uint32_t bits; int cnt, n, room; uint8_t *o; uint16_t lf[288], df[30], lc[288], dc[30]; uint8_t ll[288], dl[30]; };
static const uint16_t sq_lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 }, sq_db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const uint8_t sq_le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 }, sq_de[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
static int sq_lsym(int l) { int i = 28; while (sq_lb[i] > l) i--; return i; }
static int sq_dsym(int d) { int i = 29; while (sq_db[i] > d) i--; return i; }
static void sq_put(Squeeze *s, uint32_t v, int n) { s->bits |= v << s->cnt; s->cnt += n; while (s->cnt >= 8) { if (s->n < s->room) s->o[s->n] = s->bits; s->n++; s->bits >>= 8; s->cnt -= 8; } }
/* How long each code is, from how often it is used: a Huffman tree, and when that gets deeper than `most` the counts are made more alike and it is done again */
static void sq_lengths(const uint16_t *freq, int n, int most, uint8_t *len)
{
    static uint16_t f[288]; static uint32_t w[576]; static int16_t up[576], heap[290]; int i;
    memcpy(f, freq, n * 2);
    for (;;) { int k = 0, next = n, deep = 0;
        memset(len, 0, n); for (i = 0; i < n; i++) if (f[i]) { w[i] = f[i]; heap[k++] = i; }
        for (i = 0; k < 2 && i < n; i++) if (!f[i]) { f[i] = 1; w[i] = 1; heap[k++] = i; }       /* two codes at least: some unpackers insist */
        auto down = [&](int p) { int16_t v = heap[p]; for (int c; (c = 2 * p + 1) < k; p = c) { if (c + 1 < k && w[heap[c + 1]] < w[heap[c]]) c++; if (w[v] <= w[heap[c]]) break; heap[p] = heap[c]; } heap[p] = v; };
        for (i = k / 2; i-- > 0;) down(i);
        while (k > 1) { int a = heap[0]; heap[0] = heap[--k]; down(0); int b = heap[0]; w[next] = w[a] + w[b]; up[a] = up[b] = next; heap[0] = next++; down(0); }
        for (i = 0; i < n; i++) if (f[i]) { int d = 0; for (int p = i; p != next - 1; p = up[p]) d++; len[i] = d; if (d > deep) deep = d; }
        if (deep <= most) return; for (i = 0; i < n; i++) if (f[i]) f[i] = (f[i] >> 2) + 1; }
}
static void sq_codes(const uint8_t *len, int n, uint16_t *code) { int c = 0; for (int l = 1; l < 16; l++, c <<= 1) for (int i = 0; i < n; i++) if (len[i] == l) { int v = c++, r = 0; for (int b = 0; b < l; b++) r |= (v >> b & 1) << (l - 1 - b); code[i] = r; } }
/* The length made, or 0 when it does not fit in room */
static int squeeze(Squeeze *s, const uint8_t *d, int n, uint8_t *out, int room)
{
    int i, k, t = 0; if (n > SQ_IN || n < 1) return 0;
    memset(s->head, 0xFF, sizeof s->head); memset(s->lf, 0, sizeof s->lf); memset(s->df, 0, sizeof s->df);
    auto hash = [&](int p) { return ((d[p] * 33 ^ d[p + 1]) * 33 ^ d[p + 2]) & 511; }; auto add = [&](int p) { if (p + 2 < n) { int h = hash(p); s->prev[p] = s->head[h]; s->head[h] = p; } };
    for (i = 0; i < n;) { int best = 0, far = 0; if (sq_breathe && !(t & 30)) sq_breathe();
        if (i + 2 < n) { int tries = 40; for (int p = s->head[hash(i)]; p != 0xFFFF && tries--; p = s->prev[p]) { if (best && (i + best >= n || d[p + best] != d[i + best])) continue; int l = 0; while (l < 258 && i + l < n && d[p + l] == d[i + l]) l++; if (l > best) { best = l; far = i - p; if (l == 258) break; } } }
        if (best > 3 || (best == 3 && far < 512)) { s->tok[t++] = 0x8000 | best; s->tok[t++] = far; s->lf[257 + sq_lsym(best)]++; s->df[sq_dsym(far)]++; while (best--) add(i++); }
        else { s->tok[t++] = d[i]; s->lf[d[i]]++; add(i++); } }
    s->lf[256] = 1; sq_lengths(s->lf, 286, 15, s->ll); sq_lengths(s->df, 30, 15, s->dl);
    /* the lengths themselves, squeezed with a third code */
    static uint8_t all[316], rl[316], rx[316], cl[19]; static uint16_t cf[19], cc[19]; int nl = 286, nd = 30, m = 0, r = 0; while (nl > 257 && !s->ll[nl - 1]) nl--; while (nd > 1 && !s->dl[nd - 1]) nd--; memcpy(all, s->ll, nl); memcpy(all + nl, s->dl, nd); m = nl + nd; memset(cf, 0, sizeof cf);
    for (i = 0; i < m;) { for (k = 1; i + k < m && all[i + k] == all[i]; k++); if (!all[i] && k > 2) { if (k > 138) k = 138; rl[r] = k > 10 ? 18 : 17; rx[r] = k > 10 ? k - 11 : k - 3; } else if (i && all[i - 1] == all[i] && k > 2) { if (k > 6) k = 6; rl[r] = 16; rx[r] = k - 3; } else { k = 1; rl[r] = all[i]; } cf[rl[r++]]++; i += k; }
    sq_lengths(cf, 19, 7, cl); static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 }; int nc = 19; while (nc > 4 && !cl[order[nc - 1]]) nc--;
    uint32_t own = 14 + 3 * nc, fix = 0; for (i = 0; i < r; i++) own += cl[rl[i]] + (rl[i] == 16 ? 2 : rl[i] == 17 ? 3 : rl[i] == 18 ? 7 : 0);
    for (i = 0; i < 286; i++) { int e = i > 256 ? sq_le[i - 257] : 0; own += s->lf[i] * (s->ll[i] + e); fix += s->lf[i] * ((i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8) + e); } for (i = 0; i < 30; i++) { own += s->df[i] * (s->dl[i] + sq_de[i]); fix += s->df[i] * (5 + sq_de[i]); }
    s->bits = 0; s->cnt = 0; s->n = 0; s->o = out; s->room = room;
    if (own < fix) { sq_put(s, 1 | 2 << 1, 3); sq_put(s, nl - 257, 5); sq_put(s, nd - 1, 5); sq_put(s, nc - 4, 4); for (i = 0; i < nc; i++) sq_put(s, cl[order[i]], 3); sq_codes(cl, 19, cc); for (i = 0; i < r; i++) { sq_put(s, cc[rl[i]], cl[rl[i]]); if (rl[i] > 15) sq_put(s, rx[i], rl[i] == 16 ? 2 : rl[i] == 17 ? 3 : 7); } }
    else { sq_put(s, 1 | 1 << 1, 3); for (i = 0; i < 288; i++) s->ll[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; memset(s->dl, 5, 30); }
    sq_codes(s->ll, own < fix ? 286 : 288, s->lc); sq_codes(s->dl, 30, s->dc);
    for (i = 0; i < t; i++) { int v = s->tok[i]; if (v < 256) { sq_put(s, s->lc[v], s->ll[v]); continue; } v &= 0x7FFF; k = sq_lsym(v); sq_put(s, s->lc[257 + k], s->ll[257 + k]); if (sq_le[k]) sq_put(s, v - sq_lb[k], sq_le[k]); v = s->tok[++i]; k = sq_dsym(v); sq_put(s, s->dc[k], s->dl[k]); if (sq_de[k]) sq_put(s, v - sq_db[k], sq_de[k]); }
    sq_put(s, s->lc[256], s->ll[256]); if (s->cnt) sq_put(s, 0, 8 - s->cnt); return s->n <= room ? s->n : 0;
}
#pragma GCC pop_options
