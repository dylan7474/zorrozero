/* jpeg.h: plain (baseline) JPEG pictures, read as they stream past and made smaller on the way, for a board with little memory. No progressive ones.
   jp_open(), then jp_feed() with whatever arrived; it says what it can take. Rows of the finished size come out through row(): red, green, blue.
   The picture is first made 1/1, 1/2, 1/4 or 1/8 as large while its blocks are unpacked, which is quick, and then averaged down to the wanted size.
   All in struct Jpeg and one malloc of a strip. Plain C: test/jpeg-test.cpp. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#define JP_IN 3072                              /* a group of blocks (MCU) must fit: about 1300 bytes at most in practice */
#pragma GCC push_options
#pragma GCC optimize("O2")
static void (*jp_breathe)() = 0;                /* called often: the cable must not wait for us */
typedef void (*JpRow)(int y, const uint8_t *rgb);
enum { JP_MORE = 0, JP_DONE = 1, JP_BAD = -1, JP_KIND = -2, JP_MEMORY = -3 };
struct JpHuff { uint8_t bits[17], val[256]; uint16_t code[18]; uint16_t at[17], fast[256]; bool ok; };          /* fast: codes of up to 8 bits at once, length << 8 | value */
struct Jpeg {
    JpRow row; int tw, th;                      /* the size we want */
    int w, h, n, mh, mv, shift, size;           /* size: dots of a block after making it smaller: 8 4 2 1 */
    struct { uint8_t id, h, v, tq, td, ta; int dc; uint8_t *s; int bpr; } c[3];
    uint8_t q[4][64]; JpHuff dc[2], ac[2];      /* tables 2 and 3 are not used in baseline */
    uint8_t in[JP_IN]; int have, at; uint32_t skip; bool scan;
    uint32_t bit; int cnt; bool dry, marker;
    int restart, togo, mx, my, mcux, mcuy, sw, sh, out;                                          /* sw, sh: the size after making it smaller; out: finished rows */
    uint8_t *strip; uint32_t *sum; uint8_t *line; int inrows;
};
static const uint8_t jp_zz[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
/* cos((2x+1)u pi/2N) * c(u) * 1024 for N = 8, 4, 2: the rows are x */
static const int16_t jp_c8[64] = { 724,1004,946,851,724,569,392,200, 724,851,392,-200,-724,-1004,-946,-569, 724,569,-392,-1004,-724,200,946,851, 724,200,-946,-569,724,851,-392,-1004, 724,-200,-946,569,724,-851,-392,1004, 724,-569,-392,1004,-724,-200,946,-851, 724,-851,392,200,-724,1004,-946,569, 724,-1004,946,-851,724,-569,392,-200 };
static const int16_t jp_c4[16] = { 724,946,724,392, 724,392,-724,-946, 724,-392,-724,946, 724,-946,724,-392 };
static const int16_t jp_c2[4] = { 724,724, 724,-724 };

static void jp_open(Jpeg *j, JpRow row, int tw, int th) { memset(j, 0, sizeof(*j)); j->row = row; j->tw = tw; j->th = th; }
static void jp_close(Jpeg *j) { free(j->strip); j->strip = 0; }
static int jp_16(const uint8_t *p) { return p[0] << 8 | p[1]; }

/* ---- bits ---- */
static void jp_fill(Jpeg *j)
{
    while (j->cnt <= 24) { int b = 0;
        if (!j->marker) { if (j->at >= j->have) { j->dry = true; } else if ((b = j->in[j->at]) == 0xFF) { if (j->at + 1 >= j->have) { j->dry = true; b = 0; } else if (j->in[j->at + 1]) { j->marker = true; b = 0; } else j->at += 2; } else j->at++; }
        j->bit |= (uint32_t)b << (24 - j->cnt); j->cnt += 8; }
}
static int jp_bits(Jpeg *j, int n) { if (!n) return 0; if (j->cnt < n) jp_fill(j); int v = j->bit >> (32 - n); j->bit <<= n; j->cnt -= n; return v; }
static int jp_sym(Jpeg *j, const JpHuff *t)
{
    if (j->cnt < 16) jp_fill(j); uint32_t v = j->bit >> 16; int e = t->fast[v >> 8]; if (e) { j->bit <<= e >> 8; j->cnt -= e >> 8; return e & 255; }
    for (int l = 9; l <= 16; l++) { uint32_t c = v >> (16 - l); if (t->bits[l] && c < (uint32_t)t->code[l] + t->bits[l] && c >= t->code[l]) { j->bit <<= l; j->cnt -= l; return t->val[(t->at[l] + c - t->code[l]) & 255]; } }
    return -1;
}
static int jp_ext(int v, int n) { return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static bool jp_block(Jpeg *j, int k, int x, int y)                                               /* one block, straight into the strip at its smaller size */
{
    int16_t f[64]; int N = j->size, s, i; const uint8_t *q = j->q[j->c[k].tq & 3]; const JpHuff *d = &j->dc[j->c[k].td & 1], *a = &j->ac[j->c[k].ta & 1]; uint8_t *o = j->c[k].s + y * j->c[k].bpr + x;
    memset(f, 0, sizeof f); if ((s = jp_sym(j, d)) < 0 || s > 11) return false; j->c[k].dc += jp_ext(jp_bits(j, s), s); int v0 = j->c[k].dc * q[0]; f[0] = v0 > 2047 ? 2047 : v0 < -2047 ? -2047 : v0;
    int most = 0; for (i = 1; i < 64; i++) { if ((s = jp_sym(j, a)) < 0) return false; int r = s >> 4; s &= 15; if (!s) { if (r != 15) break; i += 15; continue; } if ((i += r) > 63) return false; int v = jp_ext(jp_bits(j, s), s) * q[i], z = jp_zz[i]; if ((z & 7) < N && z >> 3 < N) { f[z] = v > 2047 ? 2047 : v < -2047 ? -2047 : v; most = 1; } }
    if (N == 1) { int v = (f[0] + 4 >> 3) + 128; *o = v < 0 ? 0 : v > 255 ? 255 : v; return true; }
    if (!most) { int v = ((724 * (724 * f[0] + 32 >> 6)) + (1 << 15) >> 16) + 128; v = v < 0 ? 0 : v > 255 ? 255 : v; for (int y = 0; y < N; y++, o += j->c[k].bpr) memset(o, v, N); return true; }      /* one flat colour */
    const int16_t *c = N == 8 ? jp_c8 : N == 4 ? jp_c4 : jp_c2; int32_t t[64];
    for (int u = 0; u < N; u++) for (int py = 0; py < N; py++) { int32_t m = 0; for (int v = 0; v < N; v++) if (f[v * 8 + u]) m += c[py * N + v] * f[v * 8 + u]; t[py * N + u] = m + 32 >> 6; }        /* columns */
    for (int py = 0; py < N; py++, o += j->c[k].bpr) for (int px = 0; px < N; px++) { int32_t m = 0; for (int u = 0; u < N; u++) m += c[px * N + u] * t[py * N + u]; int v = (m + (1 << 15) >> 16) + 128; o[px] = v < 0 ? 0 : v > 255 ? 255 : v; }
    return true;
}
/* ---- a finished strip: to colours, and averaged down to the wanted size ---- */
static void jp_strip(Jpeg *j)
{
    int rows = j->mv * j->size, sy = -1, sb = -1, sr = -1; const auto shift = [&](int k) { for (int s = 0; s < 3; s++) if (j->c[k].h << s == j->mh) return s; return -1; }; sy = shift(0); if (j->n == 3) { sb = shift(1); sr = shift(2); }     /* dividing is slow */
    for (int y = 0; y < rows && j->inrows < j->sh && j->out < j->th; y++) {
        const uint8_t *Y = j->c[0].s + y * j->c[0].v / j->mv * j->c[0].bpr, *B = 0, *R = 0; if (j->n == 3) { B = j->c[1].s + y * j->c[1].v / j->mv * j->c[1].bpr; R = j->c[2].s + y * j->c[2].v / j->mv * j->c[2].bpr; }
        int x = 0; for (int t = 0; t < j->tw; t++) { int e = j->sw == j->tw ? t + 1 : (int)((uint32_t)(t + 1) * j->sw / j->tw), r = 0, g = 0, b = 0, n = 0; if (e <= x) e = x + 1; if (x >= j->sw) { x = j->sw - 1; e = j->sw; }
            for (; x < e; x++, n++) { int l = Y[sy >= 0 ? x >> sy : x * j->c[0].h / j->mh]; if (B) { int cb = B[sb >= 0 ? x >> sb : x * j->c[1].h / j->mh] - 128, cr = R[sr >= 0 ? x >> sr : x * j->c[2].h / j->mh] - 128; r += l + (359 * cr >> 8); g += l - (88 * cb + 183 * cr >> 8); b += l + (454 * cb >> 8); } else { r += l; g += l; b += l; } }
            uint32_t *s = j->sum + t * 3; if (n > 1) { r /= n; g /= n; b /= n; } s[0] += r + 256; s[1] += g + 256; s[2] += b + 256; }
        j->inrows++; j->sum[j->tw * 3]++;
        while (j->out < j->th && (int64_t)(j->out + 1) * j->sh / j->th <= j->inrows) {                    /* larger than the picture: a row is used twice */
            int n = j->sum[j->tw * 3]; if (n) for (int t = 0; t < j->tw * 3; t++) { int v = (int)(n > 1 ? j->sum[t] / n : j->sum[t]) - 256; j->line[t] = v < 0 ? 0 : v > 255 ? 255 : v; }
            memset(j->sum, 0, (j->tw * 3 + 1) * 4); j->row(j->out++, j->line);
        }
    }
}
static int jp_begin(Jpeg *j)                    /* the size is known */
{
    int i, mem = 0, off[3]; if (!j->w || !j->h || j->w > 8000 || j->h > 8000 || !j->n) return JP_BAD;
    for (i = 0; i < j->n; i++) { if (j->c[i].h > j->mh) j->mh = j->c[i].h; if (j->c[i].v > j->mv) j->mv = j->c[i].v; }
    if (j->th < 1 && j->tw > 0) j->th = (int)((int64_t)j->h * j->tw / j->w); if (j->th < 1) j->th = 1;
    for (j->shift = 3; j->shift && ((j->w >> j->shift) < j->tw || (j->h >> j->shift) < j->th); j->shift--); j->size = 8 >> j->shift; j->sw = (j->w + (1 << j->shift) - 1) >> j->shift; j->sh = (j->h + (1 << j->shift) - 1) >> j->shift;
    j->mcux = (j->w + j->mh * 8 - 1) / (j->mh * 8); j->mcuy = (j->h + j->mv * 8 - 1) / (j->mv * 8);
    for (i = 0; i < j->n; i++) { j->c[i].bpr = j->mcux * j->c[i].h * j->size; off[i] = mem; mem += j->c[i].bpr * j->c[i].v * j->size; } mem = (mem + 3) & ~3;
    int all = mem + (j->tw * 3 + 1) * 4 + j->tw * 3; if (all > 40000 || !(j->strip = (uint8_t *)malloc(all))) return JP_MEMORY;
    memset(j->strip, 0, all); for (i = 0; i < j->n; i++) j->c[i].s = j->strip + off[i]; j->sum = (uint32_t *)(j->strip + mem); j->line = j->strip + mem + (j->tw * 3 + 1) * 4; return 0;
}
static int jp_head(Jpeg *j, int m, const uint8_t *p, int n)                                       /* what stands before the picture */
{
    int i, k; const uint8_t *e = p + n;
    if (m == 0xDB) while (p < e) { int t = *p++; if (t >> 4 || t > 3 || e - p < 64) return JP_KIND; memcpy(j->q[t], p, 64); p += 64; }
    else if (m == 0xC4) while (e - p >= 17) { int t = *p++; if ((t & 15) > 1 || t >> 4 > 1) return JP_KIND; JpHuff *u = t >> 4 ? &j->ac[t & 1] : &j->dc[t & 1]; int all = 0, c = 0; for (i = 1; i < 17; i++) { u->bits[i] = p[i - 1]; u->at[i] = all; u->code[i] = c; all += p[i - 1]; c = (c + p[i - 1]) << 1; } p += 16; if (all > 256 || e - p < all) return JP_BAD; memcpy(u->val, p, all); p += all; u->ok = true;
        memset(u->fast, 0, sizeof u->fast); for (i = 1; i < 9; i++) for (k = 0; k < u->bits[i] && u->code[i] + k < 1 << i; k++) for (c = 0; c < 1 << (8 - i); c++) u->fast[(u->code[i] + k) << (8 - i) | c] = i << 8 | u->val[u->at[i] + k]; }
    else if (m == 0xC0 || m == 0xC1) { if (n < 6 || p[0] != 8 || j->w) return JP_KIND; j->h = jp_16(p + 1); j->w = jp_16(p + 3); j->n = p[5]; if ((j->n != 1 && j->n != 3) || n < 6 + 3 * j->n) return JP_KIND; for (i = 0; i < j->n; i++) { p += i ? 3 : 6; j->c[i].id = p[0]; j->c[i].h = p[1] >> 4; j->c[i].v = p[1] & 15; j->c[i].tq = p[2]; k = j->c[i].h; if (k < 1 || k > 2 || j->c[i].v < 1 || j->c[i].v > 2) return JP_KIND; } if (j->n == 1) j->c[0].h = j->c[0].v = 1; return jp_begin(j); }
    else if (m >= 0xC2 && m <= 0xCF && m != 0xC8 && m != 0xCC) return JP_KIND;
    else if (m == 0xDD && n >= 2) j->restart = jp_16(p);
    else if (m == 0xDA) { if (!j->w || n < 1 + 2 * j->n + 3 || p[0] != j->n) return JP_KIND; for (i = 0; i < j->n; i++) { if (p[1 + 2 * i] != j->c[i].id) return JP_KIND; j->c[i].td = p[2 + 2 * i] >> 4; j->c[i].ta = p[2 + 2 * i] & 15; if (j->c[i].td > 1 || j->c[i].ta > 1 || !j->dc[j->c[i].td].ok || !j->ac[j->c[i].ta].ok) return JP_BAD; } j->scan = true; j->togo = j->restart; }
    return 0;
}
static int jp_mcus(Jpeg *j, bool last)          /* as many groups of blocks as have arrived; one that is not complete is done again later */
{
    while (j->my < j->mcuy) {
        if (jp_breathe) jp_breathe();
        if (j->restart && !j->togo) {           /* a marker RSTn: everything begins again */
            while (j->at + 1 < j->have && !(j->in[j->at] == 0xFF && j->in[j->at + 1] >= 0xD0 && j->in[j->at + 1] <= 0xD7)) { if (j->in[j->at] == 0xFF && j->in[j->at + 1] == 0xD9) return JP_BAD; j->at++; }
            if (j->at + 1 >= j->have) return last ? JP_BAD : JP_MORE; j->at += 2; j->bit = 0; j->cnt = 0; j->marker = false; j->togo = j->restart; for (int i = 0; i < j->n; i++) j->c[i].dc = 0; }
        int at = j->at, cnt = j->cnt, dc[3] = { j->c[0].dc, j->c[1].dc, j->c[2].dc }; uint32_t bit = j->bit; bool mk = j->marker, ok = true; j->dry = false;
        for (int i = 0; ok && i < j->n; i++) for (int v = 0; ok && v < j->c[i].v; v++) for (int h = 0; ok && h < j->c[i].h; h++) ok = jp_block(j, i, (j->mx * j->c[i].h + h) * j->size, v * j->size);
        if (j->dry && !last) { j->at = at; j->cnt = cnt; j->bit = bit; j->marker = mk; for (int i = 0; i < 3; i++) j->c[i].dc = dc[i]; return JP_MORE; }
        if (!ok || j->dry) return JP_BAD;       /* dry: the end of it never came */
        if (j->restart) j->togo--;
        if (++j->mx == j->mcux) { j->mx = 0; j->my++; jp_strip(j); if (j->my < j->mcuy) return 2; }    /* 2: call again, others may want a turn */
    }
    return JP_DONE;
}
static int jp_room(Jpeg *j) { if (j->at) { memmove(j->in, j->in + j->at, j->have - j->at); j->have -= j->at; j->at = 0; } return JP_IN - j->have; }
/* n bytes, at most jp_room(). last: no more will come. JP_MORE, JP_DONE, 2 = call again with n = 0 first, or what is wrong */
static int jp_feed(Jpeg *j, const uint8_t *d, int n, bool last)
{
    if (n) { memcpy(j->in + j->have, d, n); j->have += n; }
    for (;;) {
        if (j->scan) return jp_mcus(j, last);
        if (j->skip) { uint32_t k = j->have - j->at; if (k > j->skip) k = j->skip; j->at += k; j->skip -= k; if (j->skip) { j->at = j->have = 0; return last ? JP_BAD : JP_MORE; } }
        jp_room(j); if (j->have < 4) return last ? JP_BAD : JP_MORE; if (j->in[0] != 0xFF) return JP_BAD; int m = j->in[1]; if (m == 0xD8 || m == 0xFF || m == 1) { j->at = m == 0xFF ? 1 : 2; continue; } if (m == 0xD9) return JP_BAD;
        int k = jp_16(j->in + 2); if (k < 2) return JP_BAD; if ((m >= 0xE0 && m <= 0xEF) || m == 0xFE) { j->skip = k + 2; continue; }      /* cameras write long stories */
        if (k + 2 > JP_IN) return JP_KIND; if (j->have < k + 2) return last ? JP_BAD : JP_MORE; j->at = k + 2; if ((k = jp_head(j, m, j->in + 4, k - 2))) return k;
    }
}
#pragma GCC pop_options
