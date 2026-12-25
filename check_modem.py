#!/usr/bin/env python3
"""Checks an ESP8266 (Zimodem) or Pico W modem on a USB port, as an Amiga would use it. About a minute.
Usage: check_modem.py [DEVICE [SPEED]]     (defaults /dev/ttyUSB0 9600; the Pico is /dev/ttyACM0)"""
import os, random, select, socket, sys, termios, threading, time, tty
dev = os.path.realpath(sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"); speed = sys.argv[2] if len(sys.argv) > 2 else "9600"
fd = os.open(dev, os.O_RDWR | os.O_NOCTTY); tty.setraw(fd)
a = termios.tcgetattr(fd); a[2] = (a[2] & ~termios.CRTSCTS) | termios.CLOCAL | termios.CREAD
a[4] = a[5] = getattr(termios, "B" + speed); termios.tcsetattr(fd, termios.TCSANOW, a)
fails = 0
def chk(ok, name, extra=""):
    global fails; fails += not ok; print("PASS " if ok else "FAIL ", name, extra, flush=True)
def until(want, t):
    g, e = b"", time.monotonic() + t
    while want not in g and time.monotonic() < e:
        if select.select([fd], [], [], .1)[0]: g += os.read(fd, 4096)
    return want in g, g
def hangup():
    time.sleep(1.3); os.write(fd, b"+++"); time.sleep(1.5); os.write(fd, b"ATH0\r"); until(b"OK", 4)
if "ACM" not in dev:      # the Pico cannot be restarted this way
    # DTR/RTS restart a D1 mini: the same as switching it on.
    import fcntl, struct
    def line(bit, on): fcntl.ioctl(fd, termios.TIOCMBIS if on else termios.TIOCMBIC, struct.pack("I", bit))
    line(termios.TIOCM_DTR, False); line(termios.TIOCM_RTS, True); time.sleep(.2); line(termios.TIOCM_RTS, False)
    t = time.monotonic(); ok, g = until(b"READY", 30); chk(ok, "ready after a restart, settings kept", f"{time.monotonic()-t:.1f} s")
os.write(fd, b"AT\r"); chk(until(b"OK", 5)[0], "answers AT")
os.write(fd, b'ATDT"example.com:80"\r'); ok, g = until(b"CONNECT", 20); chk(ok, "dials a web server", repr(g[-60:]) if not ok else ""); until(b"\0never", .5)  # typing at once after CONNECT loses characters
os.write(fd, b"HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n"); ok, g = until(b"NO CARRIER", 15); chk(b"HTTP/1." in g, "gets the answer"); chk(ok, "says NO CARRIER at the end")
# Every byte value both ways, through this computer. ATD = raw; ATDT follows telnet rules and would change byte 255.
probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); probe.connect(("192.0.2.1", 9)); me = probe.getsockname()[0]
srv = socket.create_server((me, 0)); srv.settimeout(12); random.seed(1); blob = bytes(range(256)) * 4 + random.randbytes(7000)
os.write(fd, f'ATD"{me}:{srv.getsockname()[1]}"\r'.encode())
try:
    c, _ = srv.accept(); until(b"CONNECT", 5); until(b"\n", .5); c.settimeout(20)
    threading.Thread(target=c.sendall, args=(blob,), daemon=True).start()
    t = time.monotonic(); g = b""
    while len(g) < len(blob) and time.monotonic() < t + 15:
        if select.select([fd], [], [], .2)[0]: g += os.read(fd, 4096)
    chk(g == blob, "8 KB to the Amiga, identical", f"{len(g)} of {len(blob)} bytes, {len(g)/(time.monotonic()-t):.0f} a second")
    got = bytearray()
    def rx():
        try:
            while len(got) < len(blob): got.extend(c.recv(4096))
        except OSError: pass
    th = threading.Thread(target=rx, daemon=True); th.start(); d = blob
    while d: d = d[os.write(fd, d[:256]):]
    th.join(20); chk(bytes(got) == blob, "8 KB from the Amiga, identical", f"{len(got)} of {len(blob)} bytes"); hangup(); c.close()
except OSError as e: chk(False, "test through this computer", f"{e} (a firewall here?)")
os.write(fd, b'ATDT"telehack.com:23"\r'); ok, g = until(b"CONNECT", 20); ok2, g = until(b"\0never", 5); ok2 = b"telehack" in g.lower(); chk(ok and ok2, "dials a real telnet service (telehack.com)", "" if ok2 else repr(g[-80:])); hangup()
print(fails, "failure(s)"); sys.exit(fails > 0)
