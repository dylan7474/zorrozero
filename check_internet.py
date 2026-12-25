#!/usr/bin/env python3
"""Checks the Pico's internet mode from a PC: python3 check_internet.py /dev/ttyACM0
Talks SLIP and makes its own packets, so the PC's network settings are not touched."""
import hashlib, os, random, re, select, struct, sys, termios, time, tty, urllib.request
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY); tty.setraw(fd)
a = termios.tcgetattr(fd); a[4] = a[5] = termios.B115200; termios.tcsetattr(fd, termios.TCSANOW, a)
ME, GW = bytes([10, 77, 0, 2]), bytes([10, 77, 0, 1]); fails = 0; rx = b""; queue = []; damaged = 0
def ok(good, name, more=""):
    global fails; fails += not good; print("PASS " if good else "FAIL ", name, more, flush=True)
def csum(b):
    b += b"\0" * (len(b) % 2); s = sum(struct.unpack("!%dH" % (len(b) // 2), b))
    while s >> 16: s = (s & 0xffff) + (s >> 16)
    return s
def ip(proto, dst, body, ttl=64):
    if proto != 1:
        at = 16 if proto == 6 else 6
        c = ~csum(ME + dst + struct.pack("!HH", proto, len(body)) + body) & 0xffff or 0xffff
    else: at = 2; c = ~csum(body) & 0xffff
    body = body[:at] + struct.pack("!H", c) + body[at + 2:]
    h = struct.pack("!BBHHHBBH", 0x45, 0, 20 + len(body), random.randrange(65536), 0, ttl, proto, 0) + ME + dst
    h = h[:10] + struct.pack("!H", ~csum(h) & 0xffff) + h[12:]
    os.write(fd, b"\xc0" + (h + body).replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0")
def get(t):                             # next good packet as (proto, source, body)
    global rx, damaged; end = time.monotonic() + t
    while True:
        while b"\xc0" in rx:
            p, rx = rx.split(b"\xc0", 1); p = p.replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
            if len(p) < 28: continue
            b = p[20:struct.unpack("!H", p[2:4])[0]]
            pseudo = b"" if p[9] == 1 else p[12:20] + struct.pack("!HH", p[9], len(b))
            if csum(p[:20]) != 0xffff or csum(pseudo + b) != 0xffff or p[16:20] != ME: damaged += 1; continue
            return p[9], p[12:16], b
        left = end - time.monotonic()
        if left <= 0: return None
        if select.select([fd], [], [], left)[0]: rx += os.read(fd, 4096)
def ping(dst, ttl=64):
    n = random.randrange(65536); t = time.monotonic(); ip(1, dst, struct.pack("!BBHHH", 8, 0, 0, n, 1) + b"x" * 56, ttl)
    while (r := get(3)):
        if r[0] == 1 and (r[2][0] == 11 or r[2][4:6] == struct.pack("!H", n)): return r[2][0], r[1], (time.monotonic() - t) * 1000
def name(host):
    i = random.randrange(65536); port = random.randrange(2000, 60000)
    q = struct.pack("!6H", i, 256, 1, 0, 0, 0) + b"".join(bytes([len(x)]) + x.encode() for x in host.split(".")) + b"\0\0\1\0\1"
    for _ in range(3):
        ip(17, GW, struct.pack("!4H", port, 53, 8 + len(q), 0) + q)
        while (r := get(3)):
            if r[0] == 17 and r[1] == GW and r[2][8:10] == struct.pack("!H", i):
                d = r[2][8 + len(q):]
                while d:
                    typ, _, _, n = struct.unpack("!HHIH", d[2:12])
                    if typ == 1: return d[12:16]
                    d = d[12 + n:]
def fetch(dst, host, path, wnd=8192, mss=966, limit=40, post=None, extra=""):    # a very small TCP: in order only
    port = random.randrange(2000, 60000); seq = random.randrange(1 << 31); body = b""
    def tcp(flags, ack, data=b"", opt=b""):
        ip(6, dst, struct.pack("!HHIIBBHHH", port, 80, seq & 0xffffffff, ack, (20 + len(opt)) << 2, flags, wnd, 0, 0) + opt + data)
    tcp(2, 0, opt=struct.pack("!BBH", 2, 4, mss)); end = time.monotonic() + limit; ack = None; sent = time.monotonic()
    while time.monotonic() < end:
        r = get(1)
        if not r:
            if ack is None: tcp(2, 0, opt=struct.pack("!BBH", 2, 4, mss))
            continue
        if r[0] != 6 or r[1] != dst or struct.unpack("!H", r[2][2:4])[0] != port: continue
        s, _, off, fl = struct.unpack("!IIBB", r[2][4:14]); d = r[2][(off >> 4) * 4:]
        if fl & 4: return None
        if fl & 2 and ack is None:
            ack = s + 1 & 0xffffffff; seq += 1; q = (f"{'GET' if post is None else 'POST'} {path} HTTP/1.0\r\nHost: {host}\r\n{extra}" + (f"Content-Length: {len(post)}\r\n" if post is not None else "") + "\r\n" + (post or "")).encode(); tcp(24, ack, q); seq += len(q); continue
        if s == ack:
            body += d; ack = ack + len(d) & 0xffffffff
            if fl & 1: ack += 1; tcp(17, ack); return body
        if d or fl & 1: tcp(16, ack)
    return None
os.write(fd, b"\r"); time.sleep(.3); termios.tcflush(fd, termios.TCIFLUSH)
r = ping(GW); ok(r and r[0] == 0, "ping the Pico", r and "%.0f ms" % r[2])
r = [ping(bytes([1, 1, 1, 1])) for _ in range(5)]; ok(all(x and x[0] == 0 for x in r), "ping 1.1.1.1 five times", " ".join("%.0f" % x[2] if x else "-" for x in r) + " ms")
r = ping(bytes([1, 1, 1, 1]), 1); ok(r and r[:2] == (11, GW), "traceroute hop 1 is the Pico")
r = ping(bytes([1, 1, 1, 1]), 2); ok(r and r[0] == 11, "traceroute hop 2 is the home router")
h = "aminet.net"; d = name(h); ok(d, "looks up a name", d and h + " = " + ".".join(map(str, d)))
if d:
    path = "/comm/net/AmiTCP-bin-30b2.readme"; r = fetch(d, h, path); ok(r and b"200" in r[:20], "fetches a small file from Aminet", r and f"{len(r)} bytes")
page = lambda path, **k: (fetch(GW, "10.77.0.1", path, **k) or b"").decode("latin-1")
p = page("/"); ok("Pico settings" in p and p.rstrip().endswith("</html>"), "the settings page", f"{len(p)} bytes")
tok = (re.search(r"name=token value=(\d+)", p) or ["", "0"])[1]; X = "X-Drive: 1\r\n"
ok(" 404 " in page("/nothing")[:20] and " 403 " in page("/drive")[:20], "refuses an unknown page, and the drive's details to a browser")
if " 404 " in page("/drive", extra=X)[:20]:         # nothing saved yet, so it can be tried without losing anything
    f = f"token={tok}&server=192.0.2.1&share=A%2Fb&volume=Test&user=me&pass=password&write=yes"
    ok("too old" in page("/share", post=f.replace("token=" + tok, "token=1")) and " 404 " in page("/drive", extra=X)[:20], "a form without the right number changes nothing")
    ok("Not saved" in page("/share", post=f.replace("user=me", "user=m%20e")), "a name with a space is refused")
    ok("Saved." in page("/share", post=f), "saves a drive"); d = page("/drive", extra=X).split("\r\n\r\n")[-1]
    ok(d == "192.0.2.1/A/b\nTest\nme\n8846F7EAEE8FB117AD06BDD830B7586C\nwrite\n", "gives it to the Drive program")
    ok("8846F7" not in page("/"), "the page does not show the password or its hash")
    ok("Saved." in page("/share", post=f.replace("pass=password", "pass=").replace("&write=yes", "")) and page("/drive", extra=X).endswith("586C\nread\n"), "an empty password keeps the old one")
    ok("Not saved" in page("/share", post=f.replace("pass=password", "pass=").replace("user=me", "user=you")), "but not for another user")
    page("/forget", post="token=" + tok); ok(" 404 " in page("/drive", extra=X)[:20], "forgets it")
else: print("      (a drive is saved on it: the tests that change it are left out)")
if os.environ.get("BADWIFI"):           # about a minute: a network that is not there, and back
    ok("Trying" in page("/wifi", post=f"token={tok}&ssid=no-such-network&pass=12345678"), "tries another Wi-Fi network"); end = time.monotonic() + 75
    while time.monotonic() < end and "old network is back" not in (p := page("/", limit=8)): time.sleep(2)
    ok("old network is back" in p and "connected to" in p, "goes back to the old one when it does not work"); r = ping(bytes([1, 1, 1, 1])); ok(r and r[0] == 0, "and is on the internet again")
u = os.environ.get("BIG")               # http://address/file on a server in the house
if u:
    m = re.match(r"http://([\d.]+)(/.*)", u); want = urllib.request.urlopen(u).read(); t = time.monotonic()
    r = fetch(bytes(map(int, m[1].split("."))), m[1], m[2]); t = time.monotonic() - t; got = r and r.split(b"\r\n\r\n", 1)[1]
    ok(got == want, "a big file arrives identical", got and f"{len(got)} bytes, {len(got) / t:.0f} a second")
ok(damaged == 0, "no damaged packets", damaged)
rx = b""; os.write(fd, b"AT\r"); g = b""; e = time.monotonic() + 3
while time.monotonic() < e and b"OK\r" not in g:
    if select.select([fd], [], [], .1)[0]: g += os.read(fd, 999)
ok(b"OK" in g, "typing AT makes it a modem again"); os.write(fd, b"ATI\r"); time.sleep(.8); print(re.sub(r"\s*\n\s*", "\n      ", os.read(fd, 999).decode("latin-1").replace("\r", "")))
print(fails, "failure(s)"); sys.exit(fails > 0)
