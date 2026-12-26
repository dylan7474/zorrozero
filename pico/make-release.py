#!/usr/bin/env python3
"""make-release.py VERSION pico-modem.ino.bin OUTDIR [KEY]    makes pico-modem.pup and latest.txt for a GitHub release: see pico-modem/release.h
The key is local/release-key.pem. It must never be in the repository; pico/release-key.pub is the half the Pico knows."""
import hashlib, os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__)); ver, binary, out = int(sys.argv[1]), sys.argv[2], sys.argv[3]
key = sys.argv[4] if len(sys.argv) > 4 else here + '/../local/release-key.pem'
assert b'%d, built ' % ver in open(binary, 'rb').read(), 'that program does not say it is version %d' % ver
os.makedirs(out, exist_ok=True); pup = out + '/pico-modem.pup'
subprocess.run([sys.executable, here + '/make-update.py', binary, pup], check=True)
d = open(pup, 'rb').read(); line = b'ZZRELEASE %d %d %s\n' % (ver, len(d), hashlib.sha256(d).hexdigest().encode())
sig = subprocess.run(['openssl', 'dgst', '-sha256', '-sign', key], input=line, capture_output=True, check=True).stdout
open(out + '/s', 'wb').write(sig); r = subprocess.run(['openssl', 'dgst', '-sha256', '-verify', here + '/release-key.pub', '-signature', out + '/s'], input=line, capture_output=True); os.remove(out + '/s')
assert r.returncode == 0, 'the key does not belong to release-key.pub'
open(out + '/latest.txt', 'wb').write(line + sig.hex().encode() + b'\n'); print(line.decode().strip())
