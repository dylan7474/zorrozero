#!/bin/bash
# Loads a .uf2 program onto a Pico that is running our modem (or is already in loading mode).
set -eu
U=$(realpath "$1"); [ -s "$U" ]
port() { ls /dev/serial/by-id/usb-Raspberry_Pi_Pico_W_*-if00 2>/dev/null | head -1; }    # the ttyACM number can change
if [ -n "$(port)" ]; then
    python3 - "$(port)" <<'P' || true
import fcntl, os, struct, sys, termios, time
fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
a = termios.tcgetattr(fd); a[4] = a[5] = termios.B1200; termios.tcsetattr(fd, termios.TCSANOW, a)
fcntl.ioctl(fd, termios.TIOCMBIC, struct.pack("I", termios.TIOCM_DTR)); time.sleep(.2)
P
fi
for _ in $(seq 60); do D=$(lsblk -rpno NAME,LABEL | awk '$2=="RPI-RP2"{print $1; exit}'); [ -n "$D" ] && break; sleep .5; done
[ -n "$D" ] || { echo "no Pico in loading mode: hold BOOTSEL while plugging it in"; exit 1; }
M=$(findmnt -no TARGET "$D" || true); [ -n "$M" ] || { udisksctl mount -b "$D" >/dev/null; M=$(findmnt -no TARGET "$D"); }
cp "$U" "$M/"; sync || true
for _ in $(seq 40); do [ -n "$(port)" ] && { echo "loaded"; exit 0; }; sleep .5; done; echo "it did not come back"; exit 1
