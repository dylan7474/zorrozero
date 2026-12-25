#!/bin/bash
# Puts the "Workbench + Modem" menu entry on THEA1200's USB stick, and the same port in its normal settings.
# The old settings file is kept in ~/amiga-dev/backups. Uses the stick called A1200.
set -euo pipefail
cd "$(dirname "$0")"; N="Workbench + Modem"
D=$(lsblk -rpno NAME,LABEL | awk '$2=="A1200"{print $1; exit}'); [ -n "$D" ] || { echo "no stick called A1200"; exit 1; }
[ "$(lsblk -dno RM "$D")" = 1 ] || { echo "$D is not a removable stick"; exit 1; }
trap 'sync; udisksctl unmount -b "$D" >/dev/null 2>&1 || true' EXIT
M=$(findmnt -no TARGET "$D" || true); [ -n "$M" ] || { udisksctl mount -b "$D" >/dev/null; M=$(findmnt -no TARGET "$D"); }
B=~/amiga-dev/backups/$(date +%Y-%m-%d-%H%M%S)-settings; mkdir -p "$B" "$M/Programs"; cp "$M/thea1200_system.uae" "$B/"
T=$(mktemp -d); python3 - "$B/thea1200_system.uae" "$T/new.uae" <<'P'
import re, sys
s = open(sys.argv[1]).read()
cut = s.find(';\n; Wi-Fi modem (ESP8266)')                 # lines from the tests on 2026-12-25
if cut >= 0: s = s[:cut].replace('\nfastmem_size=4\n', '\nfastmem_size=2\n')
s = re.sub(r'(?m)^(;\n; USB modem.*\n;\n)?(serial_(port|hardware_ctsrts|translate|direct)=.*\n)+', '', s)
s += ';\n; USB modem. Delete from here to the end to undo.\n;\nserial_port=/dev/ttyACM0\nserial_hardware_ctsrts=false\nserial_translate=false\nserial_direct=true\n'
open(sys.argv[2], 'w').write(s)
P
truncate -s 901120 "$T/empty.adf"                          # the empty disk that makes it a menu entry
cp "$T/new.uae" "$M/thea1200_system.uae"; cp "Programs/$N.cfg" "$M/Programs/"; cp "$T/empty.adf" "$M/Programs/$N.adf"
sync; udisksctl unmount -b "$D" >/dev/null; udisksctl mount -b "$D" -o ro >/dev/null; M=$(findmnt -no TARGET "$D")
cmp "$T/new.uae" "$M/thea1200_system.uae"; cmp "Programs/$N.cfg" "$M/Programs/$N.cfg"; cmp "$T/empty.adf" "$M/Programs/$N.adf"
rm -r "$T"; echo "Done and checked. Old settings: $B"
