/* g++ -O1 -fsanitize=address,undefined -o jt jpeg-test.cpp -lz && ./jt a.jpg b.jpg ...     the JPEG reader and the squeezer: see pico-modem/jpeg.h, squeeze.h.
   Each picture in pieces of 1 to 600 bytes must give the same rows; spoiled ones must not do harm; everything squeezed is unpacked by zlib */
#include <stdio.h>
#include <string>
#include <vector>
#include <zlib.h>
#include "../pico/pico-modem/jpeg.h"
#include "../pico/pico-modem/squeeze.h"
static std::string got; static int W, fails; static int last; static void row(int y, const uint8_t *p) { if (y != last++) { printf("FAIL row %d\n", y); fails++; } got.append((const char *)p, W * 3); }
static int run(const std::string &f, int w, int h, int piece) { static Jpeg j; W = w; last = 0; got.clear(); jp_open(&j, row, w, h); size_t at = 0; int r = 0, idle = 0; bool end = false; while (r == 0 || r == 2) { int k = 0; if (!r) { k = 1 + rand() % piece; int m = jp_room(&j); if (k > m) k = m; if (k > (int)(f.size() - at)) k = f.size() - at; if (!k) { if (end || ++idle > 2) break; end = at == f.size(); } } std::string part = f.substr(at, k); at += k; r = jp_feed(&j, (const uint8_t *)part.data(), k, end); } jp_close(&j); return r; }
static Squeeze sq; static bool there(const std::string &d, size_t &n) { std::vector<uint8_t> o(d.size() + 400), b(d.size() + 1); n = squeeze(&sq, (const uint8_t *)d.data(), d.size(), o.data(), o.size()); if (!n) return false; z_stream z = {}; inflateInit2(&z, -15); z.next_in = o.data(); z.avail_in = n; z.next_out = b.data(); z.avail_out = b.size(); int r = inflate(&z, Z_FINISH); inflateEnd(&z); return r == Z_STREAM_END && z.total_out == d.size() && !memcmp(b.data(), d.data(), d.size()) && z.total_in == n; }
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }
int main(int c, char **v)
{
    srand(5); printf("memory: %zu + %zu bytes\n", sizeof(Jpeg), sizeof(Squeeze)); size_t raw = 0, small = 0, n;
    for (int i = 1; i < c; i++) { std::string f; char b[4096]; FILE *p = fopen(v[i], "rb"); while ((n = fread(b, 1, sizeof b, p)) > 0) f.append(b, n); fclose(p); std::string a;
        chk(run(f, 240, 135, 600) == JP_DONE && last == 135, v[i]); a = got; bool same = true; for (int k : { 1, 7, 90, 600 }) if (f.size() < 60000 || k > 7) same &= run(f, 240, 135, k) == JP_DONE && got == a; chk(same, "the same in any pieces");
        bool sizes = true; for (int w : { 1, 33, 100, 320, 599 }) { sizes &= run(f, w, w * 2 / 3 + 1, 600) == JP_DONE && last == w * 2 / 3 + 1; } chk(sizes, "any size");
        std::string x; for (size_t k = 0; k < a.size(); k += 3) { int t = "\0\10\2\12\14\4\16\6\3\13\1\11\17\7\15\5"[(k / 720 & 3) * 4 + (k / 3 & 3)], q = 0; for (int e = 0; e < 3; e++) q = q * 6 + ((uint8_t)a[k + e] * 5 + t * 16) / 256; x += (char)(32 + q); } bool ok = true; for (size_t k = 0; k < x.size(); k += 1920) { std::string s = x.substr(k, 1920); ok &= there(s, n); raw += s.size(); small += n; } chk(ok, "squeezed and unpacked"); }
    printf("     %zu -> %zu\n", raw, small);
    bool ok = true; for (int i = 0; i < 4000; i++) { std::string s; int k = 1 + rand() % SQ_IN, kinds = 1 + rand() % (i & 1 ? 256 : 4); while ((int)s.size() < k) if (rand() % 3 || s.empty()) s += (char)(rand() % kinds); else { size_t p = rand() % s.size(); for (int l = rand() % 300; l-- && (int)s.size() < k; p++) s += s[p]; } ok &= there(s, n); } chk(ok, "4,000 random pieces squeezed and unpacked");
    { std::string s; int a = 1, b = 1; for (int i = 0; i < 17; i++) { s += std::string(a, (char)(i * 3)); int t = a + b; a = b; b = t; if (s.size() > 1500) break; } for (int i = (int)s.size() - 1; i > 0; i--) std::swap(s[i], s[rand() % (i + 1)]); chk(there(s, n), "very uneven letters"); }
    if (c > 1) { std::string f; char b[4096]; FILE *p = fopen(v[1], "rb"); while ((n = fread(b, 1, sizeof b, p)) > 0) f.append(b, n); fclose(p); for (int i = 0; i < 1500; i++) { std::string s = f; for (int k = 1 + rand() % 6; k--;) s[rand() % (i & 1 ? 700 : s.size())] = rand(); if (i % 5 == 0) s.resize(rand() % s.size()); run(s, 1 + rand() % 400, 1 + rand() % 300, 600); } chk(true, "1,500 spoiled pictures do no harm"); }
    printf("%d failure(s)\n", fails); return fails > 0;
}
