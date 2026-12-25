#!/usr/bin/env python3
"""A small Hayes modem on a serial port: ATDT host[:port] opens a TCP connection.

Usage: bridge_modem.py DEVICE [SPEED [rtscts]]
A USB serial port has no real speed, so leave it out there. An Amiga 500 needs it (9600).

Phone book: "linux" = the Pi's own login, "test" = a built-in echo service.
"""
import os
import select
import socket
import sys
import termios
import time
import tty

PHONEBOOK = {"linux": ("127.0.0.1", 23), "test": None}
GUARD = 1.0  # seconds of silence around +++
IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240
ECHO, SGA = 1, 3


class Telnet:
    """Strip telnet negotiation from the incoming stream and build the replies."""

    def __init__(self):
        self.state = "data"
        self.cmd = 0
        self.active = False
        self.sent = set()

    def feed(self, data):
        out, reply = bytearray(), bytearray()
        for b in data:
            if self.state == "data":
                if b == IAC:
                    self.state = "iac"
                else:
                    out.append(b)
            elif self.state == "iac":
                if b == IAC:
                    out.append(b)
                    self.state = "data"
                elif b in (DO, DONT, WILL, WONT):
                    self.cmd, self.state = b, "opt"
                elif b == SB:
                    self.state = "sb"
                else:
                    self.state = "data"
            elif self.state == "opt":
                self.active = True
                answer = None
                if self.cmd == WILL:
                    answer = DO if b in (ECHO, SGA) else DONT
                elif self.cmd == DO:
                    answer = WILL if b == SGA else WONT
                # Answer each request once, so two ends can never loop.
                if answer is not None and (answer, b) not in self.sent:
                    self.sent.add((answer, b))
                    reply += bytes((IAC, answer, b))
                self.state = "data"
            elif self.state == "sb":
                if b == IAC:
                    self.state = "sbiac"
            elif self.state == "sbiac":
                self.state = "data" if b == SE else "sb"
        return bytes(out), bytes(reply)

    def escape(self, data):
        return data.replace(b"\xff", b"\xff\xff") if self.active else data


class Modem:
    def __init__(self, fd, speed=0):
        self.fd = fd
        self.speed = speed or 115200
        # Take little at a time on a slow line, so hanging up does not wait for a long queue.
        self.chunk = 128 if speed else 4096
        self.echo = True
        self.line = bytearray()
        self.sock = None
        self.online = False
        self.loop = False
        self.telnet = Telnet()
        self.last_rx = 0.0
        self.plus = 0

    def write(self, data):
        while data:
            data = data[os.write(self.fd, data):]

    def say(self, text):
        self.write(b"\r\n" + text.encode("latin-1", "replace") + b"\r\n")

    def hangup(self):
        if self.sock:
            self.sock.close()
        self.sock, self.online, self.loop = None, False, False

    def dial(self, number):
        self.hangup()
        number = number.strip()
        name = number.lower()
        if name == "test":
            self.loop = self.online = True
            self.connected()
            return
        try:
            if name in PHONEBOOK:
                host, port = PHONEBOOK[name]
            else:
                host, _, port = number.partition(":")
                port = int(port or 23)
            if not host:
                raise ValueError("no number")
            self.sock = socket.create_connection((host, port), timeout=15)
        except (OSError, ValueError, OverflowError):
            self.sock = None
            self.say("NO CARRIER")
            return
        self.telnet = Telnet()
        self.online = True
        self.connected()

    def connected(self):
        self.plus, self.last_rx = 0, time.monotonic()
        self.say(f"CONNECT {self.speed}")

    def command(self, line):
        text = line.decode("latin-1").strip()
        if not text:
            return
        up = text.upper()
        if not up.startswith("AT"):
            self.say("ERROR")
            return
        body, ub = text[2:].strip(), up[2:].strip()
        if ub.startswith("D"):
            body = body[1:]
            if body[:1].upper() in ("T", "P"):
                body = body[1:]
            self.dial(body)
            return
        if ub.startswith("O"):
            if self.sock or self.loop:
                self.online = True
                self.connected()
            else:
                self.say("NO CARRIER")
            return
        if ub.startswith("H"):
            self.hangup()
        elif ub.startswith("Z"):
            self.hangup()
            self.echo = True
        elif ub.startswith("I"):
            self.say("ZorroZero modem")
        if "E0" in ub:
            self.echo = False
        elif "E1" in ub:
            self.echo = True
        self.say("OK")  # Unknown settings are accepted, as terminals send long init strings.

    def from_serial(self, data):
        for i in range(len(data)):
            if self.online:
                self.online_data(data[i:])
                return
            b = data[i]
            if self.echo:
                self.write(bytes((b,)))
            if b in (8, 127):
                del self.line[-1:]
            elif b == 13:
                line, self.line = bytes(self.line), bytearray()
                self.command(line)
            elif b != 10 and len(self.line) < 256:
                self.line.append(b)

    def online_data(self, data):
        now = time.monotonic()
        quiet = now - self.last_rx >= GUARD
        self.last_rx = now
        if set(data) == {43} and (quiet or self.plus) and self.plus + len(data) <= 3:
            self.plus += len(data)
        else:
            self.plus = 0
        if self.loop:
            self.write(data)
        elif self.sock:
            try:
                self.sock.sendall(self.telnet.escape(data))
            except OSError:
                self.dropped()

    def dropped(self):
        self.hangup()
        self.say("NO CARRIER")

    def from_net(self):
        try:
            data = self.sock.recv(self.chunk)
        except OSError:
            data = b""
        if not data:
            self.dropped()
            return
        out, reply = self.telnet.feed(data)
        try:
            if reply:
                self.sock.sendall(reply)
        except OSError:
            self.dropped()
            return
        self.write(out)

    def run(self):
        while True:
            socks = [self.sock] if self.sock and self.online else []
            ready, _, _ = select.select([self.fd] + socks, [], [], 0.2)
            if self.fd in ready:
                data = os.read(self.fd, 4096)
                if not data:
                    return
                self.from_serial(data)
            if self.sock and self.sock in ready:
                self.from_net()
            if self.online and self.plus == 3 and time.monotonic() - self.last_rx >= GUARD:
                self.online, self.plus = False, 0
                self.say("OK")


def set_line(fd, speed, rtscts):
    """8 data bits, no parity, 1 stop bit, like the Amiga's own settings."""
    a = termios.tcgetattr(fd)
    a[2] &= ~(termios.PARENB | termios.CSTOPB | termios.CSIZE | termios.CRTSCTS)
    a[2] |= termios.CS8 | termios.CLOCAL | termios.CREAD | (termios.CRTSCTS if rtscts else 0)
    a[4] = a[5] = getattr(termios, f"B{speed}")
    termios.tcsetattr(fd, termios.TCSANOW, a)


def main():
    fd = os.open(sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyGS0", os.O_RDWR | os.O_NOCTTY)
    tty.setraw(fd, termios.TCSANOW)
    speed = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    if speed:
        set_line(fd, speed, "rtscts" in sys.argv[3:])
    Modem(fd, speed).run()


if __name__ == "__main__":
    main()
