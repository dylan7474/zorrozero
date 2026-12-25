#!/usr/bin/env python3
"""make-update.py pico-modem.ino.bin OUT.pup      the file that PicoUpdate on the Amiga sends to the Pico: see pico-modem/update.h"""
import gzip, struct, sys, zlib
b = open(sys.argv[1], 'rb').read()
assert 100000 < len(b) <= 1044480, 'size'
z = gzip.compress(b, 9, mtime=0)
assert z[:3] == b'\x1f\x8b\x08' and z[3] == 0 and len(z) <= 420000, 'too big: two must fit in the Pico'
open(sys.argv[2], 'wb').write(b'ZZPICO1\n' + struct.pack('>II', len(z), zlib.crc32(z)) + z)
print(sys.argv[2], len(b), '->', len(z) + 16)
