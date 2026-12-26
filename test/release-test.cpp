/* g++ -O1 -fsanitize=address,undefined -o rt release-test.cpp && ./rt latest.txt FILE.pup     an update from GitHub: see pico-modem/release.h */
#include <stdio.h>
#include "../pico/pico-modem/release.h"
static std::string kept; static int fails = 0;
static bool clr() { kept.clear(); return true; }
static bool add(const uint8_t *d, size_t n) { kept.append((const char *)d, n); return true; }
static size_t rd(uint32_t at, uint8_t *d, size_t n) { if (at + n > kept.size()) return 0; memcpy(d, kept.data() + at, n); return n; }
static NewProgram u({ clr, add, rd });
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }
static std::string slurp(const char *n) { std::string s; char b[4096]; size_t g; FILE *f = fopen(n, "rb"); if (!f) exit(2); while ((g = fread(b, 1, sizeof b, f)) > 0) s.append(b, g); fclose(f); return s; }
static std::string give(const std::string &f, uint32_t size, int most) {
  Intake in(u, size); for (size_t at = 0; at < f.size();) { size_t n = 1 + rand() % most; if (n > f.size() - at) n = f.size() - at; if (!in.add((const uint8_t *)f.data() + at, n)) break; at += n; }
  return in.end();
}
int main(int, char **v) {
  std::string t = slurp(v[1]), p = slurp(v[2]); Release r;
  chk(r.read(t) && r.version > 0 && r.size == p.size() && r.sig.size() == 256 && r.sha.size() == 32 && t.compare(0, r.line.size(), r.line) == 0, "reads latest.txt");
  for (int most : { 1, 7, 1024, 9000 }) { std::string e = give(p, p.size(), most); chk(e.empty() && kept == p.substr(16), ("pieces of up to " + std::to_string(most)).c_str()); }
  std::string b = p; b[9999] ^= 1; chk(!give(b, p.size(), 1024).empty(), "damaged"); chk(!give(p.substr(0, 5000), p.size(), 1024).empty(), "cut short");
  chk(!give(p + "x", p.size(), 1024).empty(), "too long"); chk(!give(std::string(5000, 'x'), 5000, 1024).empty(), "not a program"); chk(!give("", p.size(), 9).empty(), "nothing");
  const char *no[] = { "", "\n", "ZZRELEASE\n", "ZZRELEASE 6 300000\n", "<html>\n<body>\n" }; bool all = true; for (auto x : no) all &= !r.read(x); chk(all, "refuses other text");
  srand(1); int odd = 0; for (int i = 0; i < 200000; i++) { std::string x = t; for (int k = 1 + rand() % 3; k--;) switch (rand() % 3) { case 0: x[rand() % x.size()] = rand(); break; case 1: x.erase(rand() % x.size(), 1 + rand() % 9); break; default: x.insert(rand() % x.size(), 1, (char)rand()); } odd += r.read(x); }
  printf("     200000 spoiled files, %d still well formed (the signature is for those)\n", odd);
  printf("%d failed\n", fails); return fails != 0;
}
