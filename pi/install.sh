#!/bin/sh
# Run on the Pi as root, from the folder holding these files.
set -eu
[ "$(id -u)" = 0 ] || { echo "Run with sudo" >&2; exit 1; }
cd "$(dirname "$0")"
[ "${BRIDGE_TEST_VM:-}" = 1 ] || grep -q 'Zero 2' /proc/device-tree/model || { echo "This is not a Pi Zero 2 W" >&2; exit 1; }

apt-get update
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    dnsmasq inetutils-telnetd dosfstools mtools iperf3 python3 tmux

install -m 755 bridge-gadget /usr/local/sbin/bridge-gadget
install -m 755 bridge_modem.py /usr/local/sbin/bridge-modem

# The read-only stick: a small FAT image with a note on it.
install -d /var/lib/amiga-bridge
if [ ! -f /var/lib/amiga-bridge/stick.img ]; then
    truncate -s 32M /var/lib/amiga-bridge/stick.img
    mkfs.vfat -n BRIDGE /var/lib/amiga-bridge/stick.img
    echo "ZorroZero: the driver installer will go here." > /tmp/bridge-readme.txt
    mcopy -i /var/lib/amiga-bridge/stick.img /tmp/bridge-readme.txt ::README.TXT
    rm /tmp/bridge-readme.txt
fi

# bridge-gadget gives usb0 its address, so NetworkManager must leave it alone.
install -d /etc/NetworkManager/conf.d
printf '[keyfile]\nunmanaged-devices=interface-name:usb0\n' > /etc/NetworkManager/conf.d/bridge.conf

# DHCP on the USB link only. Empty options 3 and 6: no router, no DNS, so the
# computer at the other end keeps its own internet connection.
cat > /etc/dnsmasq.d/bridge.conf <<'EOF'
port=0
interface=usb0
except-interface=lo
bind-dynamic
dhcp-range=10.55.0.10,10.55.0.20,255.255.255.0,1h
dhcp-option=3
dhcp-option=6
EOF

cat > /etc/systemd/system/bridge-gadget.service <<'EOF'
[Unit]
Description=ZorroZero USB devices
After=local-fs.target

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/usr/local/sbin/bridge-gadget up
ExecStop=/usr/local/sbin/bridge-gadget down
Restart=on-failure
RestartSec=3

[Install]
WantedBy=multi-user.target
EOF

cat > /etc/systemd/system/bridge-modem.service <<'EOF'
[Unit]
Description=ZorroZero modem on the USB serial port
Requires=bridge-gadget.service
After=bridge-gadget.service network.target
# Each unplug ends the modem program: never give up restarting it.
StartLimitIntervalSec=0

[Service]
ExecStart=/usr/local/sbin/bridge-modem /dev/ttyGS0
Restart=always
RestartSec=1

[Install]
WantedBy=multi-user.target
EOF

# The second modem: the Pi's serial pins, for an Amiga 500 and other machines without USB.
if [ ! -f /etc/default/bridge-serial ]; then
    cat > /etc/default/bridge-serial <<'EOF'
# Serial port for an Amiga without USB. The speed must match the Amiga's Serial preferences.
# FLOW is empty, or rtscts when the cable has those two wires as well.
DEVICE=/dev/ttyAMA0
SPEED=9600
FLOW=
EOF
fi
cat > /etc/systemd/system/bridge-modem-serial.service <<'EOF'
[Unit]
Description=ZorroZero modem on the serial pins
After=network.target
StartLimitIntervalSec=0

[Service]
EnvironmentFile=/etc/default/bridge-serial
ExecCondition=/usr/bin/test -c ${DEVICE}
ExecStart=/usr/local/sbin/bridge-modem $DEVICE $SPEED $FLOW
Restart=always
RestartSec=1

[Install]
WantedBy=multi-user.target
EOF

# Telnet has no encryption: BindToDevice keeps it off Wi-Fi. The second
# listener is for the modem's "linux" number, which is dialled on the Pi itself.
telnet_unit() {  # name address device started-by
    cat > "/etc/systemd/system/$1.socket" <<EOF
[Unit]
Description=ZorroZero telnet on $3
$5

[Socket]
ListenStream=$2:23
FreeBind=yes
BindToDevice=$3
Accept=yes

[Install]
WantedBy=$4
EOF
    cat > "/etc/systemd/system/$1@.service" <<'EOF'
[Unit]
Description=ZorroZero telnet session

[Service]
ExecStart=-/usr/sbin/telnetd
StandardInput=socket
StandardOutput=socket
StandardError=journal
EOF
}
# BindToDevice makes systemd wait for usb0, so this one must start after the USB devices are made:
# in sockets.target it held up the whole boot for 90 s and then failed.
# DefaultDependencies=no: the usual rule (sockets start before services) would make a circle.
telnet_unit bridge-telnet 10.55.0.1 usb0 bridge-gadget.service "DefaultDependencies=no
After=bridge-gadget.service
Conflicts=shutdown.target
Before=shutdown.target"
telnet_unit bridge-telnet-local 127.0.0.1 lo sockets.target ""

systemctl daemon-reload
systemctl disable bridge-telnet.socket 2>/dev/null || true
systemctl enable bridge-gadget bridge-modem bridge-modem-serial bridge-telnet.socket bridge-telnet-local.socket dnsmasq
echo "Installed. Restart the Pi to start the USB devices."
