# ZorroZero

A Raspberry Pi Zero 2 W as an expansion card for an Amiga: Wi-Fi, a modem and a Linux
computer. Named after Zorro, the Amiga's expansion bus, and the Zero.

**State (2026-12-25): a Raspberry Pi Pico W on a USB cable puts a real THEA1200 on the internet, with its original software.**
The Amiga has its own IP stack, a web browser, SSH, downloads and a network drive, and can connect by itself at every start.
The Pi Zero version, which this project is named after, is parked and has not yet run on a real Pi.

## Start here

You need a THEA1200, a **Raspberry Pi Pico W**, a USB data cable, and your own Workbench 3.1 stick for it. A Linux PC builds the programs.

1. Build the Pico's program and load it: see "The one to use" below.
2. Tell the Pico your Wi-Fi name and password, once, from a terminal: `ATW"network,password"`.
3. Make the `Internet` drawer from [amiga-apps](https://github.com/dylan7474/amiga-apps), plug the Pico into the THEA1200, and double-click `Go online`.

This is a hobby project, tested on one THEA1200. The settings page suggests our own server for the network drive (`192.168.50.2`):
type your own there.

| Amiga | How it connects | What it gets |
|---|---|---|
| Amiga 500, 1200 and others with a serial port | Serial port, through a MAX3232 level converter | A modem that dials over Wi-Fi |
| THEA1200, or a PC | USB cable to the Pi's data port | Modem, network link and a read-only USB stick |

One SD card does both, at the same time.

## The one to use: a Raspberry Pi Pico W

THEA1200's own Linux has drivers for USB devices of the "CDC-ACM" kind and for FTDI chips, but **not for CH340
(most D1 minis) or CP2102 (many ESP32 boards)**. A Pico W is CDC-ACM and has Wi-Fi: one board, one cable.

- Program: `pico/pico-modem`. Built with arduino-pico 6.5.0:
  `arduino-cli compile -b rp2040:rp2040:rpipicow:flash=2097152_1048576 --output-dir out pico/pico-modem`
- Load it: hold BOOTSEL while plugging it in, then copy the `.uf2` file to the drive that appears.
- Set the Wi-Fi once from a terminal: `ATW"network,password"`. It is saved on the board, so clear it before giving it away.
- `AT+PING"host"` sends four real pings. `AT+TEST=960,16` sends 8192 letters at that many characters a second in USB packets of that size, and
  `AT+SPEED=960` sets the everyday speed (saved). Dial's menu uses all three. The speed is set here because the
  A1200's emulator opens the port at 115200 whatever the Amiga program asked for.
- **Internet mode**, for an Amiga with its own IP stack: it starts by itself when SLIP packets arrive, and ends when a
  terminal program sends `AT`. The Pico is then a small router (`router.h`: SLIP and NAT). The Amiga is 10.77.0.2, the
  Pico is 10.77.0.1 and also answers for the name server. The AmiTCP drawer is made in amiga-apps, folder `internet`.
  Tests: `test/router-test.cpp` (no network) and `python3 check_internet.py /dev/ttyACM0` (the real Pico).
- **Pages for Skywave** (version 10 and later): Skywave, a web browser for the Amiga, opens a line to `10.77.0.1`, port 7800, and gets text, links and search
  fields; the Pico fetches the page over https and reads it as it streams past, in 42 KB of memory (`pico/pico-modem/pocket.h`, `reader.h`). From version 13 the
  photos that can be seen come after the text: plain JPEG only, made smaller, dithered and squeezed on the Pico (`jpeg.h`, `squeeze.h`, `test/jpeg-test.cpp`). From version 14
  websites send their pages packed (gzip: `gunzip.h`, `test/gunzip-test.cpp`), and the text is packed again for the cable. From version 15 PNG pictures too (`pngif.h`),
  and secure connections take 4 KB instead of 16 KB with the websites that agree to it. No scripts
  or cookies, and certificates are not checked. Tests: `test/pocket-test.cpp`; `./pt serve 7802` plays the Pico for a real Skywave.
- **Settings page:** in internet mode the Amiga finds `http://10.77.0.1`: status, black box (how long it has run, why it last started),
  network drive details for the Drive program, Wi-Fi and speed. It lives on the SLIP side only (`pico/pico-modem/web.h`), so nothing on the Wi-Fi can
  open it. The drive's password is kept as an NT hash and never shown, but a hash is enough to log in to a share: use a separate user on the server that
  can only open one folder. Tests: `test/web-test.cpp` and `check_internet.py` (`BADWIFI=1` also tries a network that is not there).
- `ATI` shows the same status in a terminal program: Wi-Fi, packets, how long it has run and why it last started.
- Load a new version without touching the button: `pico/load.sh FILE.uf2`.
- **Load a new version from the Amiga** (needs version 2 or later in the Pico; the first one goes in by USB from a PC, and takes over the
  settings of version 1): `python3 pico/make-update.py out/pico-modem.ino.bin pico-modem.pup`, then `PicoUpdate pico-modem.pup` on the
  Amiga (amiga-apps, folder `internet`). The Pico saves the file, checks it, and only then copies it over itself; if the power fails
  meanwhile it starts the copy again. If the new program then fails to start three times, the last good one that came this way is put back. A
  program that breaks before that check needs BOOTSEL and a PC. Only the Amiga's side can do this, never the Wi-Fi.
  Tests: `test/update-test.cpp`, which can also play the Pico for PicoUpdate. `check_update.py` does a real update from a PC
  (add `damage` or `short` to see it refused).
- **Updates from GitHub** (version 6 and later): the settings page has a button "Check for updates". It fetches `latest.txt` from the newest release, which
  is signed; the Pico takes a program only if the signature fits `pico/release-key.pub` and the file fits the signature (`pico/pico-modem/release.h`), and
  then installs it in the same way as one from the cable. Nothing is fetched unless you press the button. To make a release: raise `VERSION`, build, then
  `python3 pico/make-release.py 6 out/pico-modem.ino.bin release`, and put `pico-modem.pup`, `latest.txt` and the `.uf2` in a GitHub release. For your
  own version make your own key and change the address and the key in `pico-modem.ino`. Tests: `test/release-test.cpp`.
- **Secure websites for an old browser** (version 7 and later): give the browser `10.77.0.1`, port 80, as its HTTP proxy and type addresses with `http://`. The Pico
  fetches the page over https, leaves out scripts and styles, and turns the links into http ones (`pico/pico-modem/relay.h`, `slim.h`). For AWeb it also turns
  PNG pictures into GIF, because AWeb's own PNG part needs a maths chip (`pngif.h`). **The certificates are not checked, and the cable side is not secret: for
  reading, not for banking or passwords.** Some sites refuse old browsers. Tests: `test/relay-test.cpp`, `test/pngif-test.cpp`, `test/web-test.cpp`.
- Light: short blink every 2 seconds = ready, on = in a call, off = no Wi-Fi.
- Test: `python3 check_modem.py /dev/ttyACM0`. On THEA1200's stick: `stick/install.sh`, then choose
  Media Access > Programs > **Workbench + Modem** and open Dial.
- Opening the port at exactly 1200 baud makes a Pico wait for a new program. Unplug it and plug it in again.
- An ESP32-S3 can do the same, and full internet too: [OMEGA Modem](https://github.com/dimitrihilverda/omega-modem).

## An ESP8266 (D1 mini) as a USB modem: for PCs and the A500, NOT THEA1200

It runs [Zimodem](https://github.com/bozimmerman/Zimodem), not our own program. Built with version a534e51 (4.0.3)
and ESP8266 Arduino core 3.1.2:

    arduino-cli compile -b esp8266:esp8266:d1_mini:eesz=4M2M,xtal=160 --output-dir out Zimodem/zimodem
    esptool --port /dev/ttyUSB0 write-flash --erase-all 0 out/zimodem.ino.bin

First time, at **1200 baud** in a terminal such as `picocom -b 1200 /dev/ttyUSB0`:

    ATW"network,password"     join the Wi-Fi
    ATB9600                   change speed, then set the terminal to 9600 as well
    AT&W                      save. Without this it forgets when switched off

`ATDT"host:port"` calls a bulletin board, `ATD"host:port"` sends raw data with nothing changed. The quotes are needed.
`check_modem.py` tests it in under a minute. The Amiga program is `dial` in amiga-apps.

- Opening the serial port restarts the board: wait about 8 seconds for READY.
- **The Wi-Fi password is stored on the board**, so wipe it before giving it away (`esptool erase-flash`).
- For an A500 it needs a MAX3232, the same as the Pi (below).
- It does not work on THEA1200: no driver for its CH340 chip (tried 2026-12-25).
- Zimodem also has SLIP and PPP (`AT+SLIP`, `AT+PPP`), for real internet programs on the Amiga. Not tried yet.

## The Pi's modem

Use any terminal program, 9600 baud, 8N1.

    ATDT host:port    connect, for example to a bulletin board (port 23 if left out)
    ATDT linux        log in to the Pi itself
    ATDT test         echo test
    +++ (wait) ATH    hang up

To change the serial speed, edit `/etc/default/bridge-serial` on the Pi and set the same
speed in the Amiga's Serial preferences.

## Power and electrical safety: read before connecting

**Amiga serial port (A500)**

- **Never connect it straight to the Pi.** It uses about +/-12 V signals and the Pi's pins take
  3.3 V at most. Use a **MAX3232** board (not a MAX232, which is a 5 V part).
- **Leave pins 9 and 10 of the Amiga's serial port empty.** On an A500 they carry +12 V and -12 V power.
- Power the Pi from its own 5 V supply (2 A or more, a good make) into **PWR IN**.
- Connect and disconnect with both machines switched off.

| Amiga 25-pin serial | MAX3232 board | Pi header |
|---|---|---|
| 2 (sends) | RS232 in -> TTL out | pin 10 (GPIO15, receives) |
| 3 (receives) | RS232 out <- TTL in | pin 8 (GPIO14, sends) |
| 7 (ground) | GND | pin 6 (ground) |
| - | VCC | pin 1 (**3.3 V, not 5 V**) |

Some terminal programs wait for handshake signals. If nothing happens, join 4 to 5, and 6 to 8 to 20,
at the Amiga end. Check with a meter that the TTL side never goes above 3.3 V before connecting the Pi.

**USB (THEA1200)**

- The Pi's two USB sockets are believed to share one 5 V line with nothing between them. Check:
  measure from the 5 V contact of one to the other with the power off.
- So **never use PWR IN and a normal USB cable together**. The Pi's supply would push current back
  into the THEA1200's port.
- Pick one: power it from the THEA1200 alone with a normal cable, **or** use its own supply and a
  USB cable whose 5 V wire (red) is cut and insulated. Keep the ground wire.
- We do not know how much current a THEA1200 port can give. The Pi asks for up to 500 mA, the most
  a USB 2 port has to supply. Measure with a USB power meter, and look for `throttled=0x0` from
  `vcgencmd get_throttled` on the Pi. Anything else means the voltage dropped.

## Making the SD card

You need `mtools` and `openssl`, a Raspberry Pi OS Lite image in `image/`, an SSH key in
`~/.ssh/id_ed25519.pub`, and a `wpa_supplicant.conf` with your Wi-Fi (set its path in `make-image.py`).

1. `python3 make-image.py` makes `local/zorrozero.img`. **It holds the Wi-Fi password: never share it.**
2. Write it to the SD card. Check the block device first: this wipes the card.
3. Start the Pi on a normal supply (PWR IN) and wait a few minutes.
4. `scp -r pi bridge@zorrozero.local:` then `ssh bridge@zorrozero.local sudo sh pi/install.sh`, and restart it.

For USB, a PC should then see an address in 10.55.0.x, `/dev/ttyACM0` and a read-only stick called BRIDGE.
On Linux, install `laptop/78-mm-amiga-bridge.rules` so ModemManager leaves it alone.

## Still to do

Pico W:

- On 2026-12-25 it restarted by itself twice on a laptop, 26 seconds apart. Cause not known, not seen since. If it happens again,
  look at "Last start" on the settings page before switching anything off.
- The link is full at about 11 KB a second each way. At 230400 the emulated Amiga gains only 10 to 20 %, so it stays at 115200.

Pi Zero (parked):

- Run it on a real Pi, then on an A500 and THEA1200.
- **The USB network link reaches the Pi only.** It does not pass internet traffic on yet: that needs
  forwarding on the Pi, and a THEA1200 that accepts a USB network adapter.
- Real internet programs on an A500 would need SLIP or PPP over the serial line.
- A read-only system, so it can just be switched off. Until then, shut it down first.

## Folders

- `pi/` what goes on the Pi, `vm/` tests in a virtual machine, `laptop/` settings for a Linux PC
- `local/` and `image/` are private or large and are not in the repo

Amiga programs live in [amiga-apps](https://github.com/dylan7474/amiga-apps).

## Results (laptop, Amiberry 8.6)

- 2026-12-24 step 3 PASS: Kickstart 3.1 (A1200, Amiga Forever) + Workbench 3.1 disk, `bsdsocket_emu=true`:
  `version bsdsocket.library` = 4.1. With it off: "object not found".
- ROM and disks are in `local/amiga/` (PRIVATE, from Amiga Forever); use `kick31-a1200.rom`.
- 2026-12-24 USB scripts (pretend port, dummy_hcd): network, DHCP, ping, serial modem, read-only stick all PASS, 10 checks.
- ModemManager grabbed the bridge as a 4G modem and took its network link: fixed by `laptop/78-mm-amiga-bridge.rules` (installed).
- Creating the devices sometimes failed with -2, cause not known (maybe only the pretend port). RETRYING on the same gadget
  hit a kernel BUG in register_netdevice and jammed all networking on the laptop. Retry removed. Run test_gadget.sh ONLY
  in a virtual machine.
- `test_workbench.sh` PASS 2026-12-24: Workbench 3.1 -> bebbossh 1.53 -> SSH on this computer; login ~2 s, 1 MB copied both ways at ~65 KB/s. No USB involved, safe to run.
- `local/workbench` = Workbench 3.1 hard-drive folder with bebbossh, telnet and DCTelnet added.
- `local/thea1200-stick/` = files to copy to a FAT32 USB stick for the real machine; start with Bridge/CHECKS.TXT.

## Virtual machine tests (2026-12-24, Debian 13 VM, real installer and services): all PASS

`vm/start.sh` starts it, `vm/ssh.sh <command>` runs things in it, `vm/check.py` is the full check, `vm/loop.sh` the create/remove test.
Set `BRIDGE_TEST_VM=1` for `pi/install.sh` there. dummy_hcd must be loaded at boot in the VM.

- 13 checks pass: services, DHCP without router/DNS, ping, telnet on USB only, modem, `ATDT linux`, hang up, read-only stick.
- 5 starts out of 5 good; still good after 20 quick drops of the USB device and 3 restarts of the bridge.
- The -2 failure comes from RELOADING the pretend port (55 of 60 failed; 60 of 60 fine when it stays loaded). A Pi's port is never reloaded.
- Fixed on the way: telnet socket held up boot for 90 s; ordering circle dropped services at random; modem gave up after 5 quick unplugs.
- Not tested: real Pi hardware, the card image starting, a Workbench terminal on the modem, Amiberry Lite, THEA1200 itself.
- 2026-12-25: serial modem for the A500 added. Installer run again in a fresh VM: 7 serial checks (`vm/check_serial.py`,
  includes a real connection to the internet) and all 13 USB checks PASS.
- 2026-12-25: D1 mini with Zimodem: 8 checks PASS (restart, dialling out, 8 KB each way identical). Workbench 3.1 in Amiberry
  called telehack.com through it with `dial`: typing, hang up, quit PASS.
- 2026-12-25: Pico W modem: 7 checks PASS, and Workbench in Amiberry with the new menu entry called telehack.com through it.
- 2026-12-25 14:46: **real THEA1200**: Workbench + Modem, Dial, telehack.com all work through the Pico W.
  A few characters were lost once ("on Friday," arrived as "o,"), so fix that before file transfers.
- 2026-12-25: ping, line test and speed setting added. Nothing lost up to 115200 on the laptop and in Amiberry.
  The cause of the loss on the real machine is NOT proven: run Dial > Test the line there.
- Then: a real IP stack on the Amiga, with AmiTCP 3.0b2 (GNU, Aminet comm/net) with its own rhslip.device,
  and SLIP + address translation (NAT) on the Pico.
- 2026-12-25: the real THEA1200 lost 129 of 8192 characters at 9600 baud, so speed is not the cause. The line test now
  shows the size of each gap. First command after power-up no longer fails.
- 2026-12-25: **real THEA1200, line test: nothing lost** in all five ways, 9600 to 115200. The likely cure is that the Pico
  now waits for room before writing (without DTR, TinyUSB overwrites waiting characters). One run so far.
- 2026-12-25: AmiTCP 3.0b2 in Amiberry pinged 1.1.1.1 and telehack.com by name through the Pico.
- 2026-12-25: **real THEA1200 with its own IP stack**: AmiTCP online through the Pico, telnet to telehack.com, and Aminet's
  web server answered Fetch. A 211562 byte download finished with the right size.
- 2026-12-25: **every new connection now gets a fresh port**. An Amiga that was switched off mid-call and came back used the
  same port numbers, and could stall on the far end's old call. Tested by cutting the Amiga off twice in the middle of a copy.
- 2026-12-25: **real THEA1200, network drive**: a folder on a Samba server, read, run from and written to.
- 2026-12-25: settings page and black box. Tests: 15 for the web server (also with 15% of packets lost), 26 for the router, 21 on the real Pico.
- 2026-12-25 18:15: **real THEA1200, by itself at power-on**: online, clock set, network drive on the Workbench, no windows left open.
- 2026-12-25: **writing is 5 times faster** (2.0 to 11.3 KB a second). The emulator sends each character in its own USB packet, and the main loop
  was slow: it set the light, which on a Pico W goes through the Wi-Fi chip, every time round. A drawer of 54 files, 976 KB, went to the network
  drive in 138 seconds, all identical. `check_speed.py` watches this.

## Licence

MIT, see [LICENSE](LICENSE). `stick/Programs/Workbench + Modem.cfg` comes from OMEGA Modem, also MIT: see `stick/Programs/LICENSE-omega-modem`.
