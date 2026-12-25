/* g++ -O1 -fsanitize=address,undefined -o ut update-test.cpp && ./ut FILE.pup     the receiving of a new program: see pico-modem/update.h
   ./ut serve FILE.pup PORT    a pretend Pico for PicoUpdate: it loses every 7th answer, and after the end it stays away a while.
   With LOSE=1 the answer to the end is lost too */
#include <stdio.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "../pico/pico-modem/update.h"
static std::string kept; static bool full = false, rot = false; static int fails = 0;
static bool clr() { kept.clear(); return !full; }
static bool add(const uint8_t *d, size_t n) { if (full) return false; kept.append((const char *)d, n); return true; }
static size_t rd(uint32_t at, uint8_t *d, size_t n) { if (at + n > kept.size()) return 0; memcpy(d, kept.data() + at, n); if (rot && at <= 5000 && at + n > 5000) d[5000 - at] ^= 1; return n; }
static NewProgram u({ clr, add, rd });
static void chk(bool ok, const char *n) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fails += !ok; }
static std::string send(const std::string &f) {
  std::string r = u.begin(f.substr(0, 16)); if (r != "OK 0\n") return r;
  for (size_t at = 16; at < f.size(); at += 3072) { r = u.data(std::to_string(at - 16), f.substr(at, 3072)); if (r[0] != 'O') return r; }
  return u.check();
}
static std::string slurp(const char *n) { std::string s; char b[4096]; size_t g; FILE *f = fopen(n, "rb"); if (!f) exit(2); while ((g = fread(b, 1, sizeof b, f)) > 0) s.append(b, g); fclose(f); return s; }
static int serve(const std::string &good, int port) {
  int l = socket(AF_INET, SOCK_STREAM, 0), one = 1, n = 0; bool ended = false; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(l, (sockaddr *)&a, sizeof a) || listen(l, 4)) return perror("listen"), 1;
  for (;;) {
    int s = accept(l, 0, 0); std::string in, r; char b[4096]; size_t e, want = 0; ssize_t g;
    while ((g = read(s, b, sizeof b)) > 0) {
      in.append(b, g); if ((e = in.find("\r\n\r\n")) == std::string::npos) continue;
      size_t c = in.find("Content-Length: "); want = c < e ? atoi(in.c_str() + c + 16) : 0;
      if (in.size() >= e + 4 + want) break;
    }
    std::string path = in.substr(in.find(' ') + 1), body = e == std::string::npos ? "" : in.substr(e + 4); path = path.substr(0, path.find(' '));
    if (in.size() > 4096 || in.find("X-Update: 1\r\n") == std::string::npos) r = "NO refused by the test\n";
    else if (path == "/update/version") r = ended ? "OK 3, the new one\n" : "OK 2, the old one\n";
    else if (path == "/update/begin") r = u.begin(body);
    else if (path.compare(0, 13, "/update/data/") == 0) r = u.data(path.substr(13), body);
    else if (path == "/update/end") { r = u.check(); if (r.empty()) { r = "OK restarting\n"; ended = true; printf("%s\n", kept == good.substr(16) ? "PASS the whole program arrived" : "FAIL it differs"); } else printf("FAIL %s", r.c_str()); fflush(stdout); }
    bool lose = path == "/update/end" && ended ? getenv("LOSE") != nullptr : ++n % 7 == 0;
    if (!lose) { r = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n" + r; if (write(s, r.data(), r.size()) < 0) {} }
    close(s); if (ended && path == "/update/end") sleep(6);
  }
}
int main(int c, char **v) {
  if (c == 4) return serve(slurp(v[2]), atoi(v[3]));
  if (c != 2) return 2;
  std::string f = slurp(v[1]), g = f;
  chk(crc32((const uint8_t *)"123456789", 9) == 0xcbf43926, "CRC32 is the usual one");
  chk(send(f) == "" && u.done && kept == f.substr(16), "a good program is accepted");
  chk(u.check()[0] == 'N', "not twice");
  g = f; g[g.size() / 2] ^= 4; chk(send(g).find("damaged") != std::string::npos && !u.done, "one wrong bit is noticed");
  rot = true; chk(send(f).find("damaged") != std::string::npos, "a fault in the flash is noticed"); rot = false;
  g = f; g[0] = 'X'; chk(send(g)[0] == 'N', "another kind of file is refused");
  chk(send("") [0] == 'N' && send(std::string(16, 0))[0] == 'N', "an empty file is refused");
  chk(send(f.substr(0, f.size() - 100)).find("arrived") != std::string::npos, "a file cut short is refused");
  g = std::string("ZZPICO1\n") + std::string("\0\1\0\0", 4) + std::string(4, 0) + std::string(65536, 'a');
  { uint32_t k = crc32((const uint8_t *)g.data() + 16, 65536); for (int i = 0; i < 4; i++) g[12 + i] = k >> (24 - 8 * i); }
  chk(send(g).find("not a program") != std::string::npos, "good sum but not a gzip: refused");
  u.begin(f.substr(0, 16));
  chk(u.data("0", f.substr(16, 3072)) == "OK 3072\n" && u.data("0", f.substr(16, 3072)) == "OK 3072\n" && kept.size() == 3072, "a piece sent twice counts once");
  chk(u.data("9000", "abc")[0] == 'N' && u.data("-1", "abc")[0] == 'N' && u.data("x", "abc")[0] == 'N' && u.data("", "abc")[0] == 'N' && u.data("3072", "")[0] == 'N' && u.data("3072", std::string(3073, 'a'))[0] == 'N' && kept.size() == 3072, "wrong pieces are refused");
  chk(u.data("3072", f.substr(16 + 3072, 10)) == "OK 3082\n", "and it goes on after them");
  full = true; chk(u.data("3082", "abc")[0] == 'N' && u.data("3082", "abc")[0] == 'N' && send(f)[0] == 'N', "no room: says so");
  printf("%d failed\n", fails); return fails != 0;
}
