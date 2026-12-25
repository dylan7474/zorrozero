#!/usr/bin/env python3
"""Make local/zorrozero.img: Pi OS Lite with our Wi-Fi, SSH key and USB device mode.

Holds private settings, so it stays in local/. Does not touch any SD card.
"""
import pathlib
import re
import secrets
import shutil
import struct
import subprocess

HERE = pathlib.Path(__file__).resolve().parent
SRC = sorted((HERE / "image").glob("*-lite.img"))[-1]
OUT = HERE / "local" / "zorrozero.img"
WPA = pathlib.Path.home() / "src/dylan7474/SleepRadioPi-OS/local/wpa_supplicant.conf"
KEY = (pathlib.Path.home() / ".ssh/id_ed25519.pub").read_text().strip()
PWFILE = HERE / "local" / "pi-password.txt"


def private(path, text):
    path.touch(mode=0o600)
    path.chmod(0o600)
    path.write_text(text)


wpa = WPA.read_text()
nets = re.findall(r"network=\{(.*?)\}", wpa, re.S)
aps = []
for n in nets:
    ssid = re.search(r'^\s*ssid="(.*)"', n, re.M)
    psk = re.search(r'^\s*psk="?([^"\n]+)"?', n, re.M)
    if ssid and psk:
        aps.append((ssid[1], psk[1].strip()))
assert aps, "No Wi-Fi network found"
q = lambda s: '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

if not PWFILE.exists():
    private(PWFILE, "-".join(secrets.token_hex(2) for _ in range(3)) + "\n")
hashed = subprocess.run(["openssl", "passwd", "-6", "-stdin"], input=PWFILE.read_text(),
                        capture_output=True, text=True, check=True).stdout.strip()

user = f"""#cloud-config
hostname: zorrozero
manage_etc_hosts: true
timezone: Europe/London
ssh_pwauth: false
users:
- name: bridge
  groups: [sudo, dialout]
  shell: /bin/bash
  sudo: "ALL=(ALL) NOPASSWD:ALL"
  lock_passwd: false
  passwd: {q(hashed)}
  ssh_authorized_keys:
  - {q(KEY)}
runcmd:
- [systemctl, enable, --now, ssh]
"""
net = "network:\n  version: 2\n  wifis:\n    wlan0:\n      dhcp4: true\n      optional: true\n" \
      "      regulatory-domain: GB\n      access-points:\n"
for ssid, psk in aps:
    net += f"        {q(ssid)}:\n          password: {q(psk)}\n"

private(OUT, "")
subprocess.run(["cp", "--reflink=auto", str(SRC), str(OUT)], check=True)
OUT.chmod(0o600)
with OUT.open("rb") as f:
    f.seek(446 + 8)
    start = struct.unpack("<I", f.read(4))[0]
boot = f"{OUT}@@{start * 512}"


def get(name):
    return subprocess.run(["mtype", "-i", boot, f"::/{name}"], capture_output=True, text=True, check=True).stdout


def put(name, text):
    subprocess.run(["mcopy", "-o", "-i", boot, "-", f"::/{name}"], input=text.encode(), check=True)
    assert get(name).replace("\r", "") == text, name


put("config.txt", get("config.txt").replace("\r", "").rstrip("\n")
    + "\n# ZorroZero: the data port is a USB device, not a host.\ndtoverlay=dwc2,dr_mode=peripheral\n"
    + "# The good serial port goes to the header pins (8 and 10) in place of Bluetooth.\n"
    + "enable_uart=1\ndtoverlay=disable-bt\n"
    + "# Pins 36 and 11 are CTS and RTS, for cables that have them.\ngpio=16,17=a3\n")
# Linux must not talk or offer a login on those pins: the modem uses them.
cmdline = get("cmdline.txt")
put("cmdline.txt", re.sub(r"console=serial0,\d+ ", "", cmdline))
assert "serial0" not in get("cmdline.txt")
put("user-data", user)
put("network-config", net)
print("Built", OUT, "with", len(aps), "Wi-Fi network(s)")
