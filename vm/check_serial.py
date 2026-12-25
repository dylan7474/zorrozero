"""Run on the laptop while the VM is up: be the Amiga 500 at the other end of the serial cable."""
import os, select, socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(os.path.join(os.path.dirname(os.path.abspath(__file__)), "serial.sock"))
fails = 0
def until(want, t=15):
    got, end = b"", time.monotonic() + t
    while want not in got and time.monotonic() < end:
        if select.select([s], [], [], .1)[0]: got += s.recv(4096)
    return want in got, got
def chk(ok, name, got=b""):
    global fails; fails += not ok; print("PASS " if ok else "FAIL ", name, "" if ok else repr(got[-200:]), flush=True)
until(b"\0never", .5)
s.sendall(b"\rATE0\r"); chk(*(lambda r: (r[0], "serial modem answers", r[1]))(until(b"OK\r\n", 5)))
s.sendall(b"ATI\r"); chk(*(lambda r: (r[0], "it is ZorroZero", r[1]))(until(b"ZorroZero modem", 5)))
s.sendall(b"ATDT linux\r"); chk(*(lambda r: (r[0], "CONNECT 9600", r[1]))(until(b"CONNECT 9600", 5)))
chk(*(lambda r: (r[0], "reaches a Linux login", r[1]))(until(b"login:")))
time.sleep(1.2); s.sendall(b"+++"); a = until(b"OK\r\n", 5); s.sendall(b"ATH\r"); b = until(b"OK\r\n", 5); chk(a[0] and b[0], "hangs up", a[1] + b[1])
s.sendall(b"ATDT example.com:80\r"); ok, g = until(b"CONNECT", 20); chk(ok, "dials out to the internet", g)
s.sendall(b"HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n"); ok, g = until(b"NO CARRIER", 20); chk(ok and b"HTTP/1" in g, "gets an answer, then NO CARRIER", g)
print(fails, "failure(s)"); sys.exit(fails > 0)
