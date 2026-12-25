#!/bin/bash
# Run the real USB scripts on this computer with a pretend USB port (dummy_hcd).
# The Pi's end of the network lives in its own namespace, so traffic really crosses the link.
# Run with sudo. Cleans up after itself. "hold" as the first argument keeps it up until Ctrl-C.
set -u
cd "$(dirname "$0")"
NS=bridgepi; W=$(mktemp -d); PIDS=(); FAILS=0
ok()  { echo "PASS  $1"; }
bad() { echo "FAIL  $1"; FAILS=$((FAILS+1)); }
chk() { if [ "$1" = 0 ]; then ok "$2"; else bad "$2"; fi; }
cleanup() {
    for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
    sleep 0.3
    ./bridge-gadget down
    ip netns del $NS 2>/dev/null
    modprobe -r dummy_hcd usb_f_ecm usb_f_acm usb_f_mass_storage libcomposite 2>/dev/null
    rm -rf "$W"
}
[ "$(id -u)" = 0 ] || { echo "Run with sudo"; exit 1; }
systemd-detect-virt -q || { echo "Only run this in a virtual machine: it crashed the laptop kernel on 2026-12-24"; exit 1; }
[ -e /sys/kernel/config/usb_gadget/bridge ] && { echo "Already running"; exit 1; }
ls /dev/ttyGS0 >/dev/null 2>&1 && { echo "ttyGS0 exists already"; exit 1; }
trap cleanup EXIT
trap 'exit 1' INT TERM
gw_before=$(ip route show default)
acm_before=$(ls /dev/ttyACM* 2>/dev/null)

truncate -s 32M "$W/stick.img"; mkfs.vfat -n BRIDGE "$W/stick.img" >/dev/null
echo "Amiga Bridge" > "$W/r"; mcopy -i "$W/stick.img" "$W/r" ::README.TXT
modprobe dummy_hcd is_high_speed=1
ip netns add $NS
BRIDGE_STICK="$W/stick.img" ./bridge-gadget up; chk $? "USB devices created"
ip link set usb0 netns $NS
ip -n $NS addr replace 10.55.0.1/24 dev usb0; ip -n $NS link set usb0 up; ip -n $NS link set lo up
if command -v dnsmasq >/dev/null; then
    ip netns exec $NS dnsmasq --no-daemon --conf-file=/dev/null --port=0 --interface=usb0 --except-interface=lo --bind-dynamic \
        --dhcp-leasefile="$W/leases" --dhcp-range=10.55.0.10,10.55.0.20,255.255.255.0,1h --dhcp-option=3 --dhcp-option=6 >"$W/dns" 2>&1 &
    PIDS+=($!)
fi
ip netns exec $NS python3 ./bridge_modem.py /dev/ttyGS0 & PIDS+=($!)

IF=
for _ in $(seq 20); do
    IF=$(ip -br link | awk '$3=="02:41:4d:49:47:01"{print $1}')
    [ -n "$IF" ] && ip -4 -br addr show "$IF" | grep -q 10.55.0. && break
    sleep 1
done
[ -n "$IF" ]; chk $? "network adapter appears ($IF)"
if ip -4 -br addr show "$IF" | grep -q '10\.55\.0\.'; then ok "address by DHCP: $(ip -4 -br addr show "$IF" | awk '{print $3}')"
else bad "address by DHCP"; ip addr add 10.55.0.10/24 dev "$IF"; ip link set "$IF" up; fi
ping -c 20 -i 0.05 -q 10.55.0.1 > "$W/ping"; chk $? "ping: $(tail -1 "$W/ping")"
[ "$(ip route show default)" = "$gw_before" ]; chk $? "this computer's internet route unchanged"

ACM=$(comm -13 <(echo "$acm_before") <(ls /dev/ttyACM* 2>/dev/null) | tail -1)
[ -n "$ACM" ]; chk $? "serial port appears ($ACM)"
[ -n "$ACM" ] && timeout 20 python3 - "$ACM" <<'PY'
import os, select, sys, termios, time, tty
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY); tty.setraw(fd)
def until(w, t=4):
    g, e = b"", time.monotonic() + t
    while w not in g and time.monotonic() < e:
        if select.select([fd], [], [], .1)[0]: g += os.read(fd, 4096)
    assert w in g, (w, g)
time.sleep(2.5); termios.tcflush(fd, termios.TCIOFLUSH)  # ModemManager may probe first
os.write(fd, b"\rATE0\r"); until(b"OK\r\n")
os.write(fd, b"ATDT test\r"); until(b"CONNECT 115200\r\n")
t = []
for i in range(50):
    a = time.monotonic(); os.write(fd, b"x"); until(b"x"); t.append(time.monotonic() - a)
print(f"      serial round trip {sorted(t)[25]*1000:.2f} ms (this computer, not a Pi)")
PY
chk $? "modem answers over USB serial"

DISK=; for _ in $(seq 10); do DISK=$(lsblk -dnpo NAME,LABEL | awk '$2=="BRIDGE"{print $1}'); [ -n "$DISK" ] && break; sleep 0.5; done
[ -n "$DISK" ]; chk $? "stick appears ($DISK)"
if [ -n "$DISK" ]; then
    [ "$(lsblk -dno RO "$DISK" | tr -d ' ')" = 1 ]; chk $? "stick is read-only"
    [ "$(mtype -i "$DISK" ::README.TXT)" = "Amiga Bridge" ]; chk $? "stick can be read"
fi
if [ "${1:-}" = hold ]; then
    # Stand-in for the Pi's login: SSH on the pretend link only, one user, keys from $2.
    U=${SUDO_USER:?run with sudo}
    ssh-keygen -q -t ed25519 -N '' -f "$W/host"; cp "$2" "$W/keys"; chmod 711 "$W"; chown "$U" "$W/host" "$W/keys"
    ip netns exec $NS setpriv --reuid "$U" --regid "$(id -g "$U")" --init-groups /usr/bin/sshd -D -e -f /dev/null \
        -o ListenAddress=10.55.0.1:2222 -o HostKey="$W/host" -o AuthorizedKeysFile="$W/keys" -o PidFile=none \
        -o UsePAM=no -o PasswordAuthentication=no -o KbdInteractiveAuthentication=no -o StrictModes=no \
        -o Subsystem="sftp internal-sftp" -o AllowUsers="$U" 2>"$W/sshd" & PIDS+=($!)
    sleep 1
    echo "HOSTKEY $(cut -d' ' -f1,2 "$W/host.pub")"
    echo "READY $IF $ACM"
    n=0; while [ $n -lt "${3:-3600}" ]; do sleep 1; n=$((n+1)); done
    tail -15 "$W/sshd"
fi
echo "$FAILS failure(s)"; exit $((FAILS > 0))
