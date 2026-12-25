/* A new program for the Pico, sent by the Amiga over the USB cable (PicoUpdate, in amiga-apps/internet).
   The file is a gzip with 16 bytes in front: "ZZPICO1\n", its length and its CRC32, high byte first (made by make-update.py).
   It comes in pieces to the settings page, is kept in the file system, and is checked as a whole after being read back.
   Plain C++ with no Arduino calls, so test/update-test.cpp can check it on a PC. */
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>

inline uint32_t crc32(const uint8_t *d, size_t n, uint32_t c = 0) {
  for (c = ~c; n--;) { c ^= *d++; for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0); }
  return ~c;
}

struct NewProgram {
  enum { MOST = 420000, PIECE = 3072, ROOM = 1044480 };      // two of them must fit in the file system
  /* The file of the new program. `add` puts bytes at its end, `read` gives how many it could read. */
  struct Store { bool (*clear)(); bool (*add)(const uint8_t *, size_t); size_t (*read)(uint32_t at, uint8_t *, size_t); } st;
  uint32_t size = 0, crc = 0, have = 0; bool open = false, done = false;
  NewProgram(Store s) : st(s) {}
  static uint32_t num(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

  std::string begin(const std::string &h) {
    const uint8_t *p = (const uint8_t *)h.data();
    open = done = false; have = 0;
    if (h.size() != 16 || memcmp(p, "ZZPICO1\n", 8)) return "NO this is not a program for this Pico\n";
    size = num(p + 8); crc = num(p + 12);
    if (size < 1000 || size > MOST) return "NO the size cannot be right\n";
    if (!st.clear()) return "NO there is no room to save it\n";
    open = true; return "OK 0\n";
  }
  std::string data(const std::string &where, const std::string &d) {
    char *e; uint32_t at = strtoul(where.c_str(), &e, 10);
    if (!open) return "NO start again\n";
    if (where.empty() || *e || d.empty() || d.size() > PIECE) return "NO bad piece\n";
    if (at + d.size() == have && have) return "OK " + std::to_string(have) + "\n";       // sent twice: the answer got lost
    if (at != have || have + d.size() > size) return "NO expected " + std::to_string(have) + "\n";
    if (!st.add((const uint8_t *)d.data(), d.size())) { open = false; return "NO it could not be saved\n"; }
    have += d.size(); return "OK " + std::to_string(have) + "\n";
  }
  /* "" = all is well, and the new program may be installed */
  std::string check() {
    if (!open) return "NO start again\n";
    if (have != size) return "NO only " + std::to_string(have) + " of " + std::to_string(size) + " arrived\n";
    uint32_t c = 0; static uint8_t b[2048]; uint8_t tail[4] = {}, head[3] = {};
    for (uint32_t at = 0; at < size;) {
      size_t n = size - at < sizeof b ? size - at : sizeof b;
      if (st.read(at, b, n) != n) { open = false; return "NO it could not be read back\n"; }
      if (!at) memcpy(head, b, 3);
      for (size_t i = 0; i < n; i++) if (at + i >= size - 4) tail[at + i - (size - 4)] = b[i];
      c = crc32(b, n, c); at += n;
    }
    open = false;
    uint32_t full = tail[0] | tail[1] << 8 | tail[2] << 16 | (uint32_t)tail[3] << 24;       // gzip keeps the real length last
    if (c != crc) return "NO it was damaged on the way\n";
    if (head[0] != 0x1f || head[1] != 0x8b || head[2] != 8 || full < 100000 || full > ROOM) return "NO this is not a program for this Pico\n";
    done = true; return "";
  }
};
