"""Run in the VM as root, after install.sh and a restart. The installed services are the Pi's end;
the other end of the pretend cable goes in a namespace called "laptop"."""
import os, re, select, subprocess, sys, termios, time, tty
fails = 0
def sh(c, t=20):
    try:
        r = subprocess.run(c, shell=True, capture_output=True, text=True, timeout=t); return r.returncode, (r.stdout + r.stderr).strip()
    except subprocess.TimeoutExpired: return 124, "timed out"
def chk(ok, name, extra=""):
    global fails; fails += not ok; print("PASS " if ok else "FAIL ", name, extra, flush=True)
for u in ("bridge-gadget", "bridge-modem", "dnsmasq", "bridge-telnet.socket", "bridge-telnet-local.socket"):
    r, o = sh(f"systemctl is-active {u}"); chk(r == 0, f"service {u}", o)
    if r: print(sh(f"journalctl -b -u {u} --no-pager -o cat | tail -5")[1])
ifs = re.findall(r"^(\S+?)(?:@\S+)?\s+\S+\s+02:41:4d:49:47:01", sh("ip -br link")[1], re.M)
if ifs:
    sh("ip netns add laptop"); sh(f"ip link set {ifs[0]} netns laptop"); sh("ip -n laptop link set lo up")
N = "ip netns exec laptop "
dev = (re.findall(r"^(\S+?)(?:@\S+)?\s+\S+\s+02:41:4d:49:47:01", sh("ip -n laptop -br link")[1], re.M) or [""])[0]
sh(f"ip -n laptop link set {dev} up")
open("/root/dh.sh", "w").write('#!/bin/sh\n[ "$1" = bound ] && { ip addr add $ip/24 dev $interface; echo "LEASE ip=$ip router=[$router] dns=[$dns]"; }\n'); os.chmod("/root/dh.sh", 0o755)
r, o = sh(N + f"busybox udhcpc -n -q -t 8 -T 1 -i {dev} -s /root/dh.sh")
chk("LEASE ip=10.55.0." in o and "router=[] dns=[]" in o, "DHCP address, no router, no DNS", (re.findall("LEASE.*", o) or [o[-200:]])[0])
r, o = sh(N + "ping -c 20 -i 0.05 -q 10.55.0.1"); chk(r == 0, "ping", o[-60:])
def until(fd, w, t=10):
    g, e = b"", time.monotonic() + t
    while w not in g and time.monotonic() < e:
        if select.select([fd], [], [], .1)[0]: g += os.read(fd, 4096)
    return w in g, g
p = subprocess.Popen(N + "busybox telnet 10.55.0.1 23", shell=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
ok, g = until(p.stdout.fileno(), b"login:"); p.kill(); chk(ok, "telnet over the USB link reaches a login", "" if ok else repr(g))
r, o = sh("ip -4 -o addr show scope global | grep -v usb0 | awk '{print $4}' | cut -d/ -f1 | head -1")
r2, _ = sh(f"timeout 4 python3 -c \"import socket; socket.create_connection(('{o}',23),3)\""); chk(r2 != 0, "telnet closed on the normal network", o)
try:
    fd = os.open("/dev/ttyACM0", os.O_RDWR | os.O_NOCTTY); tty.setraw(fd); time.sleep(.3); termios.tcflush(fd, termios.TCIOFLUSH)
    os.write(fd, b"\rATE0\r"); ok, g = until(fd, b"OK\r\n", 4); chk(ok, "modem answers", "" if ok else repr(g))
    os.write(fd, b"ATDT linux\r"); ok, g = until(fd, b"login:"); chk(ok, "ATDT linux reaches a login", "" if ok else repr(g[-200:]))
    time.sleep(1.2); os.write(fd, b"+++"); a, _ = until(fd, b"OK\r\n", 4); os.write(fd, b"ATH\r"); b, _ = until(fd, b"OK\r\n", 4); chk(a and b, "hang up")
except OSError as e: chk(False, "modem", str(e))
r, o = sh("lsblk -dnpo NAME,LABEL,RO | grep BRIDGE"); chk(o.split()[-1:] == ["1"], "stick present and read-only", o)
print(fails, "failure(s)"); sys.exit(fails > 0)
