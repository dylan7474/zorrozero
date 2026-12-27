/* g++ -O1 -fsanitize=address,undefined -o gt gunzip-test.cpp -lz && ./gt page.html...     pico-modem/gunzip.h against what zlib packs: any level, any pieces, spoiled ones */
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <zlib.h>
#include "../pico/pico-modem/gunzip.h"
static Gunzip g; static std::string got; static int most, fails; static void sink(const uint8_t *d, int n) { got.append((const char *)d, n); if (n > most) most = n; }
static std::string pack(const std::string &s, int level, int strategy, int flush) { z_stream z = {}; deflateInit2(&z, level, 8, 31, 9, strategy); gz_header h = {}; h.name = (Bytef *)"a name"; if (flush) deflateSetHeader(&z, &h); std::string o(s.size() * 11 / 10 + 5000 + (flush ? s.size() / 50 : 0), 0); z.next_out = (Bytef *)&o[0]; z.avail_out = o.size(); size_t at = 0; int r; do { size_t k = flush ? 5000 : s.size(); if (k > s.size() - at) k = s.size() - at; z.next_in = (Bytef *)s.data() + at; z.avail_in = k; at += k; r = deflate(&z, at == s.size() ? Z_FINISH : Z_SYNC_FLUSH); } while (r == Z_OK); o.resize(z.total_out); deflateEnd(&z); if (r != Z_STREAM_END) { printf("FAIL pack\n"); fails++; } return o; }
static int run(const std::string &p, int piece) { size_t at = 0; got.clear(); most = 0; g.open(); for (;;) { int r = g.run(sink, 250, at == p.size()); if (r == Gunzip::AGAIN) continue; if (r) return r; if (at == p.size()) return -2; int k = 1 + rand() % piece, m = g.room(); if (k > m) k = m; if (!k) return -3; if (k > (int)(p.size() - at)) k = p.size() - at; std::string q = p.substr(at, k); g.put((const uint8_t *)q.data(), k); at += k; } }
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }
int main(int c, char **v)
{
  srand(3); printf("memory: %zu bytes\n", sizeof(Gunzip)); std::string s;
  for (int i = 1; i < c; i++) { s.clear(); char b[4096]; size_t n; FILE *f = fopen(v[i], "rb"); while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); if (s.size() > 400000) s.resize(400000); bool ok = true; for (int l : { 0, 1, 6, 9 }) for (int fl = 0; fl < 2; fl++) ok &= run(pack(s, l, Z_DEFAULT_STRATEGY, fl), l == 6 ? 1400 : 250) == 1 && got == s && most < 509; ok &= run(pack(s, 6, Z_FIXED, 0), 250) == 1 && got == s && run(pack(s, 6, Z_HUFFMAN_ONLY, 0), 250) == 1 && got == s; ok &= run(pack(s.substr(0, 60000), 9, 0, 0), 1) == 1 && got == s.substr(0, 60000); chk(ok, v[i]); }
  bool ok = true; for (int i = 0; i < 1500; i++) { std::string t; int k = rand() % 3000, kinds = 1 + rand() % (i & 1 ? 256 : 5); while ((int)t.size() < k) t += (char)(rand() % kinds); ok &= run(pack(t, i % 10, i % 5, i & 1), 1 + rand() % 400) == 1 && got == t; } chk(ok, "1,500 random ones");
  std::string p = pack(s.substr(0, 90000), 6, 0, 0); ok = true; for (int i = 0; i < 60; i++) ok &= run(p.substr(0, rand() % (p.size() - 20)), 250) != 1; chk(ok, "cut ones are noticed");
  for (int i = 0; i < 1500; i++) { std::string q = p.substr(0, 6000); for (int k = 1 + rand() % 5; k--;) q[rand() % (i & 1 ? 150 : q.size())] = rand(); run(q, 250); } chk(true, "1,500 spoiled ones do no harm"); printf("%d failure(s)\n", fails); return fails > 0;
}
