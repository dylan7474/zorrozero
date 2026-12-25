#!/usr/bin/env python3
"""Sends a new program to the real Pico the way PicoUpdate does: python3 check_update.py /dev/serial/by-id/... FILE.pup [damage|short]
Then waits until the Pico answers again and shows its version. Uses the small network code of check_internet.py."""
import os, sys, time
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "check_internet.py")).read()
exec(src.split('os.write(fd, b"\\r"); time.sleep(.3)')[0])
def ask(path, data=None, limit=15, header="X-Update: 1\r\n"):
    port = random.randrange(2000, 60000); seq = random.randrange(1 << 31); body = b""; ack = None; end = time.monotonic() + limit
    q = (f"{'GET' if data is None else 'POST'} {path} HTTP/1.0\r\n{header}Content-Length: {len(data or b'')}\r\n\r\n").encode() + (data or b"")
    def tcp(flags, s, d=b"", opt=b""):
        ip(6, GW, struct.pack("!HHIIBBHHH", port, 80, s & 0xffffffff, ack or 0, (20 + len(opt)) << 2, flags, 8192, 0, 0) + opt + d)
    syn = lambda: tcp(2, seq, opt=struct.pack("!BBH", 2, 4, 960)); syn(); una = 0
    while time.monotonic() < end:
        r = get(1)
        if not r:
            if ack is None: syn()
            else:
                for o in range(una, len(q), 960): tcp(24, seq + 1 + o, q[o:o + 960])
            continue
        if r[0] != 6 or r[1] != GW or struct.unpack("!H", r[2][2:4])[0] != port: continue
        s, a, off, fl = struct.unpack("!IIBB", r[2][4:14]); d = r[2][(off >> 4) * 4:]
        if fl & 4: return None
        if fl & 2:
            if ack is None:
                ack = s + 1 & 0xffffffff
                for o in range(0, len(q), 960): tcp(24, seq + 1 + o, q[o:o + 960])
            continue
        una = max(una, min(len(q), a - seq - 1 & 0xffffffff))
        if s == ack:
            body += d; ack = ack + len(d) & 0xffffffff
            if fl & 1: ack += 1; tcp(17, seq + 1 + len(q)); return body.split(b"\r\n\r\n")[-1].decode() if b" 200 " in body[:20] else body[:20].decode()
        if d or fl & 1: tcp(16, seq + 1 + len(q))
def often(*a, **k):
    for _ in range(5):
        r = ask(*a, **k)
        if r: return r.strip()
        time.sleep(1)
f = bytearray(open(sys.argv[2], "rb").read()); how = sys.argv[3] if len(sys.argv) > 3 else ""
if how == "damage": f[len(f) // 2] ^= 1
if how == "short": f = f[:-5000]
old = often("/update/version"); print("in it now:", old)
if len(sys.argv) > 3 or os.environ.get("CHECKS"): ok("403" in (often("/update/version", header="") or ""), "refused without the special heading line")
print("begin:", often("/update/begin", bytes(f[:16]))); t = time.monotonic()
for at in range(16, len(f), 3072):
    r = often(f"/update/data/{at - 16}", bytes(f[at:at + 3072]))
    if not r or r[:2] != "OK": print("stopped:", at, r); sys.exit(1)
print("sent in %.0f s" % (time.monotonic() - t)); r = often("/update/end", b"", limit=30); print("end:", r)
if how: ok(r and r[:2] == "NO", "refused"); ok(often("/update/version") == old, "still the same program"); sys.exit(fails > 0)
if not r or r[:2] != "OK": sys.exit(1)
os.close(fd); t = time.monotonic(); time.sleep(3.5); new = None
while time.monotonic() - t < 70 and not new:
    try:
        fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK); os.set_blocking(fd, True); tty.setraw(fd); rx = b""
        new = ask("/update/version", limit=4)
    except OSError: pass
    if not new:
        try: os.close(fd)
        except OSError: pass
        time.sleep(.5)
print("after %.0f s:" % (time.monotonic() - t), new and new.strip()); ok(new and new.strip() != old, "a different version is running")
sys.exit(fails > 0)
