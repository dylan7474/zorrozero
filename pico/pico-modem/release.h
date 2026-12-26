/* The newest release on GitHub. latest.txt says what it is, in two lines:
     ZZRELEASE <version> <bytes of the .pup> <SHA-256 of the .pup, hex>
     <RSA signature of the first line with its line end, hex>
   Made by make-release.py with a key that is not on GitHub: whoever could change the files there still cannot give the
   Pico a program. Plain C++ with no Arduino calls, so test/release-test.cpp can check it on a PC. */
#pragma once
#include "update.h"

struct Release {
  int version = 0; uint32_t size = 0; std::string sha, line, sig;
  static bool unhex(const std::string &h, std::string &out) {
    if (h.size() % 2) return false;
    out.clear();
    for (size_t i = 0; i < h.size(); i++) {
      int c = h[i], v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (v < 0) return false;
      if (i % 2) out.back() = (char)((uint8_t)out.back() | v); else out += (char)(v << 4);
    }
    return true;
  }
  static bool number(const std::string &s, uint32_t &v) {
    if (s.empty() || s.size() > 7 || s.find_first_not_of("0123456789") != std::string::npos) return false;
    v = strtoul(s.c_str(), nullptr, 10); return true;
  }
  /* true = well formed. The signature is checked by the caller */
  bool read(const std::string &t) {
    *this = Release();
    size_t e = t.find('\n'); if (e == std::string::npos) return false;
    std::string one = t.substr(0, e), two = t.substr(e + 1), w[4]; int n = 0;
    while (!two.empty() && (two.back() == '\n' || two.back() == '\r')) two.pop_back();
    for (size_t at = 0; n < 4;) { size_t s = one.find(' ', at); w[n++] = one.substr(at, s == std::string::npos ? s : s - at); if (s == std::string::npos) break; at = s + 1; if (n == 4) return false; }
    uint32_t v;
    if (n != 4 || w[0] != "ZZRELEASE" || !number(w[1], v) || !v || !number(w[2], size) || size < 1016 || size > NewProgram::MOST + 16) return false;
    if (w[3].size() != 64 || !unhex(w[3], sha) || two.size() != 512 || !unhex(two, sig)) return false;
    version = v; line = one + "\n"; return true;
  }
};

/* Puts what arrives from the network, in pieces of any size, into the same place as an update over the cable */
struct Intake {
  NewProgram &u; std::string wait; uint32_t at = 0, got = 0, size; bool begun = false; std::string bad;
  Intake(NewProgram &p, uint32_t s) : u(p), size(s) {}
  bool say(const std::string &r) { if (r.compare(0, 2, "OK")) bad = r; return bad.empty(); }
  bool flush(size_t n) { bool ok = say(u.data(std::to_string(at), wait.substr(0, n))); at += n; wait.erase(0, n); return ok; }
  bool add(const uint8_t *d, size_t n) {
    if (!bad.empty()) return false;
    got += n; if (got > size) { bad = "NO it is longer than it should be\n"; return false; }
    wait.append((const char *)d, n);
    if (!begun && wait.size() >= 16) { begun = true; if (!say(u.begin(wait.substr(0, 16)))) return false; wait.erase(0, 16); }
    while (begun && wait.size() >= NewProgram::PIECE) if (!flush(NewProgram::PIECE)) return false;
    return true;
  }
  std::string end() {                     // "" = complete and whole
    if (!bad.empty()) return bad;
    if (got != size) return "NO only " + std::to_string(got) + " of " + std::to_string(size) + " arrived\n";
    if (!wait.empty() && !flush(wait.size())) return bad;
    return u.check();
  }
};
