"""Drive the real modem program through a pseudo-terminal and a local TCP server."""
import os, pty, select, socket, subprocess, sys, threading, time, tty

HERE = os.path.dirname(os.path.abspath(__file__))


def read_until(fd, want, timeout=4):
    got, end = b"", time.monotonic() + timeout
    while want not in got and time.monotonic() < end:
        if select.select([fd], [], [], 0.1)[0]:
            got += os.read(fd, 4096)
    assert want in got, f"wanted {want!r}, got {got!r}"
    return got


m, s = pty.openpty()
tty.setraw(s)
srv = socket.create_server(("127.0.0.1", 0))
srv.settimeout(5)
port = srv.getsockname()[1]
EXTRA = sys.argv[1:]          # for example: 9600
CONNECT = f"CONNECT {EXTRA[0] if EXTRA else 115200}\r\n".encode()
p = subprocess.Popen([sys.executable, os.path.join(HERE, "bridge_modem.py"), os.ttyname(s)] + EXTRA)
try:
    time.sleep(0.5)
    os.write(m, b"AT\r"); read_until(m, b"OK\r\n")
    os.write(m, b"ATE0V1&C1\r"); read_until(m, b"OK\r\n")
    os.write(m, b"ATDT test\r"); read_until(m, CONNECT)
    os.write(m, b"hello"); read_until(m, b"hello")
    time.sleep(1.2); os.write(m, b"+++"); read_until(m, b"\r\nOK\r\n")
    os.write(m, b"ATO\r"); read_until(m, CONNECT)
    time.sleep(1.2); os.write(m, b"+++"); read_until(m, b"\r\nOK\r\n")
    os.write(m, b"ATH\r"); read_until(m, b"OK\r\n")
    os.write(m, f"ATDT127.0.0.1:{port}\r".encode())
    c, _ = srv.accept(); c.settimeout(4)
    read_until(m, CONNECT)
    c.sendall(bytes([255, 251, 1, 255, 253, 24]) + b"login: " + bytes([255, 255]))
    assert read_until(m, b"\xff") == b"login: \xff"
    r = b""
    while len(r) < 6:
        r += c.recv(100)
    assert r == bytes([255, 253, 1, 255, 252, 24]), r
    os.write(m, b"a\xffb")
    assert c.recv(100) == b"a\xff\xffb"
    blob = bytes(i % 251 for i in range(200000))
    c.settimeout(20)
    threading.Thread(target=c.sendall, args=(blob,), daemon=True).start()
    got, end = b"", time.monotonic() + 15
    while len(got) < len(blob) and time.monotonic() < end:
        if select.select([m], [], [], 0.2)[0]:
            got += os.read(m, 65536)
    assert got == blob, (len(got), len(blob))
    c.close(); read_until(m, b"NO CARRIER\r\n")
    for bad in (b"127.0.0.1:1", b"127.0.0.1:99999", b"127.0.0.1:x"):
        os.write(m, b"ATDT" + bad + b"\r"); read_until(m, b"NO CARRIER\r\n")
    os.write(m, b"hello\r"); read_until(m, b"ERROR\r\n")
    assert p.poll() is None
    print("modem: all checks passed")
finally:
    p.kill()
