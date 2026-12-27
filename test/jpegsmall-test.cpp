/* g++ -std=c++17 -O1 -fsanitize=address,undefined -o js jpegsmall-test.cpp
   ./js IN.jpg OUT.jpg      makes one smaller        ./js fuzz IN.jpg      damaged ones must not crash it */
#include <stdio.h>
#include <malloc.h>
#include <vector>
#include "../pico/pico-modem/jpegsmall.h"
static std::string read(const char *f) { std::string s; FILE *h = fopen(f, "rb"); if (!h) { printf("no %s\n", f); exit(1); } char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, h)) > 0) s.append(b, n); fclose(h); return s; }
static size_t most;
static std::string run(const std::string &s, int piece, int &way, int *end = nullptr, bool tell = true, size_t (*mem)() = nullptr) {
  JpegSmall j; if (getenv("FLAT")) { j.flat = true; j.wide = j.high = 320; } if (tell) j.length = s.size(); j.memory = mem; j.spare = 7000; std::string out; size_t at = 0; int idle = 0; const size_t base = mallinfo2().uordblks;
  for (;;) { std::string o; auto r = j.run(o, at >= s.size()); out += o; o = std::string(); size_t now = mallinfo2().uordblks - base - out.capacity(); if (now < 1u << 30 && now > most) most = now;
    if (r == JpegSmall::DONE || r == JpegSmall::BAD) { way = j.way; if (end) *end = r; return out; }
    if (r == JpegSmall::HUNGRY) { size_t k = s.size() - at < (size_t)piece ? s.size() - at : piece; j.feed(s.data() + at, k); at += k; idle = 0; } else if (++idle > 100000) { printf("FAIL it hangs\n"); exit(1); } }
}
int main(int n, char **v) {
  int way; if (n < 3) return 1;
  if (!strcmp(v[1], "fuzz")) {
    std::string s = read(v[2]); srand(5); int made = 0, bad = 0;
    for (int i = 0; i < 400; i++) { std::string d = s; for (int k = rand() % 6; k >= 0; k--) d[i % 2 ? rand() % (d.size() < 900 ? d.size() : 900) : rand() % d.size()] = rand(); if (i % 5 == 0) d.resize(rand() % d.size()); std::string o = run(d, 1 + rand() % 1500, way); made += way > 0; if (way > 0 && (o.size() < 600 || o.compare(o.size() - 2, 2, "\xff\xd9"))) bad++; }
    std::string same = run(s, 700, way, nullptr, true, [] { return (size_t)6000; }); bool ok = way < 0 && same.compare(0, 2, "\xff\xd8") == 0 && same.size() <= s.size() && same.size() + 70000 > s.size();
    printf("%s 400 damaged ones, %d were made smaller, %d without an end\n%s too little memory: it comes as it was\n", bad ? "FAIL" : "PASS", made, bad, ok ? "PASS" : "FAIL"); return bad || !ok; }
  std::string s = read(v[1]), o = run(s, 1024, way); size_t m = most; bool same = true; for (int p : { 1, 77, 5000 }) { int w2; same &= run(s, p, w2) == o && w2 == way; }
  FILE *h = fopen(v[2], "wb"); fwrite(o.data(), 1, o.size(), h); fclose(h);
  printf("%s %-22s %7zu -> %6zu  %s, %zu KB of memory at most\n", same ? "PASS" : "FAIL", strrchr(v[1], '/') ? strrchr(v[1], '/') + 1 : v[1], s.size(), o.size(), way > 0 ? "smaller" : "as it was", m / 1024); return !same;
}
