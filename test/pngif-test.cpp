/* g++ -O1 -fsanitize=address,undefined -o pt pngif-test.cpp && ./pt FILE.png > FILE.gif      one picture
   ./pt rows W H FILE.png > FILE.ppm      the same picture as rows of a wanted size (Skywave)
   ./pt fuzz FILE.png...    the same files, damaged in 600 ways (SEED=1, 2, ...): must never crash or go on for ever */
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <new>
static size_t heap = 0, peak = 0;                // what the converter takes
void *operator new(size_t n) { void *p = malloc(n); if (!p) abort(); heap += malloc_usable_size(p); if (heap > peak) peak = heap; return p; }
void *operator new[](size_t n) { return operator new(n); }
void operator delete(void *p) noexcept { if (p) heap -= malloc_usable_size(p); free(p); }
void operator delete(void *p, size_t) noexcept { operator delete(p); }
void operator delete[](void *p) noexcept { operator delete(p); }
void operator delete[](void *p, size_t) noexcept { operator delete(p); }
#include "../pico/pico-modem/pngif.h"
static std::string load(const char *n) { std::string s; FILE *f = fopen(n, "rb"); if (!f) return s; char b[4096]; size_t k; while ((k = fread(b, 1, sizeof b, f)) > 0) s.append(b, k); fclose(f); return s; }
static size_t most = 0; static int tw = 0, th = 0, nrows = 0; static std::string ppm; static void row(int y, const uint8_t *c) { if (y != nrows++) { fprintf(stderr, "wrong row\n"); abort(); } ppm.append((const char *)c, tw * 3); }
static int convert(const std::string &p, std::string &gif, int piece) {
  gif.reserve(p.size() * 3 + 400000); size_t was = heap; peak = heap; PngGif *g = new PngGif; nrows = 0; ppm.clear(); if (tw) g->to(row, tw, th); size_t at = 0; int r = PngGif::HUNGRY; long steps = 0;
  for (;;) {
    if (r == PngGif::HUNGRY) { if (at >= p.size()) { r = PngGif::BAD; break; } size_t k = 1 + rand() % piece; if (k > p.size() - at) k = p.size() - at; g->feed((const uint8_t *)p.data() + at, k); at += k; }
    std::string o; r = g->run(o); if (o.size() > most) most = o.size(); gif += o;
    if (r == PngGif::DONE || r == PngGif::BAD) break;
    if (++steps > 50000000) { fprintf(stderr, "for ever\n"); abort(); }
  }
  delete g; peak -= was; return r;
}
int main(int n, char **v) {
  if (n > 2 && !strcmp(v[1], "fuzz")) { int ok = 0; srand(getenv("SEED") ? atoi(getenv("SEED")) : 1); for (int i = 0; i < 600; i++) { std::string p = load(v[2 + i % (n - 2)]), g; tw = i & 1 ? 1 + rand() % 330 : 0; th = 1 + rand() % 330; if (i % 3) for (int k = 1 + rand() % 6; k--;) p[(rand() % 2 ? rand() % 200 : rand()) % p.size()] = rand(); else p.resize(rand() % p.size()); ok += convert(p, g, 900) == PngGif::DONE; } printf("PASS 600 damaged pictures, %d still came through\n", ok); return 0; }
  if (n > 4 && !strcmp(v[1], "rows")) { tw = atoi(v[2]); th = atoi(v[3]); std::string g; int r = convert(load(v[4]), g, 1024); fprintf(stderr, "%s rows %d of %d, memory %zu\n", r == PngGif::DONE ? "ok" : "cannot", nrows, th, peak); printf("P6\n%d %d\n255\n", tw, th); fwrite(ppm.data(), 1, ppm.size(), stdout); return r != PngGif::DONE || nrows != th; }
  std::string g; int r = convert(load(v[1]), g, 1024); fprintf(stderr, "%s most at once %zu, memory %zu\n", r == PngGif::DONE ? "ok" : "cannot", most, peak); fwrite(g.data(), 1, g.size(), stdout); return r != PngGif::DONE;
}
