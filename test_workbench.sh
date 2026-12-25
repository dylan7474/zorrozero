#!/bin/bash
# Workbench 3.1 in Amiberry -> bsdsocket -> SSH login on this computer (127.0.0.1 only).
# Ordinary programs only: no sudo, no kernel modules, no network changes. Under a minute.
set -u
cd "$(dirname "$0")"; L=$PWD/local; T=$(mktemp -d); FAILS=0; PORT=22022; S=; A=
trap '[ -n "$A" ] && kill $A 2>/dev/null; [ -n "$S" ] && kill $S 2>/dev/null; rm -rf "$T"' EXIT
chk() { if [ "$1" = 0 ]; then echo "PASS  $2"; else echo "FAIL  $2"; FAILS=$((FAILS+1)); fi; }
cp -r "$L/workbench" "$T/hd"; HD=$T/hd; K=$HD/Prefs/Env-Archive/.ssh; mkdir -p "$K" "$T/home"
ssh-keygen -q -t ed25519 -N '' -C amiga -f "$T/id"; cp "$T/id" "$K/id_ed25519"
ssh-keygen -q -t ed25519 -N '' -f "$T/host"
/usr/bin/sshd -D -e -f /dev/null -o ListenAddress=127.0.0.1:$PORT -o HostKey="$T/host" -o AuthorizedKeysFile="$T/id.pub" \
    -o PidFile=none -o UsePAM=no -o PasswordAuthentication=no -o KbdInteractiveAuthentication=no -o StrictModes=no \
    -o Subsystem="sftp internal-sftp" -o AllowUsers="$USER" -o LogLevel=VERBOSE 2>"$T/sshd" & S=$!
sleep 0.5
H=$(cut -d' ' -f1,2 "$T/host.pub")
printf '%s\n' "127.0.0.1 $H" "127.0.0.1:$PORT $H" "[127.0.0.1]:$PORT $H" > "$K/known_hosts"
head -c 1000000 /dev/urandom > "$HD/Big"; printf 'yes\nyes\n' > "$HD/yes.txt"
cat > "$HD/S/User-Startup" <<EOF
FailAt 30
Date >SYS:t0.txt
bebbossh -T -p $PORT $USER@127.0.0.1 "uname -sm; echo from-linux" >SYS:ssh.txt <SYS:yes.txt
Date >SYS:t1.txt
bebboscp -p $PORT SYS:Big $USER@127.0.0.1:$T/up.bin >SYS:up.txt <SYS:yes.txt
Date >SYS:t2.txt
bebboscp -p $PORT $USER@127.0.0.1:$T/up.bin SYS:Down >SYS:down.txt <SYS:yes.txt
Date >SYS:t3.txt
Echo done >SYS:done.txt
EOF
HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_DATA_HOME=$T/home/.local/share \
SDL_VIDEO_DRIVER=dummy SDL_VIDEODRIVER=dummy SDL_AUDIO_DRIVER=dummy timeout 45 nice amiberry --log -G -s use_gui=no \
    -s kickstart_rom_file="$L/amiga/kick31-a1200.rom" -s chipset=aga -s chipset_compatible=A1200 -s cpu_model=68020 -s cpu_speed=max \
    -s chipmem_size=4 -s fastmem_size=8 -s bsdsocket_emu=true -s nr_floppies=0 \
    -s filesystem2=rw,DH0:System:"$HD",0 > "$T/log" 2>&1 & A=$!
for _ in $(seq 43); do [ -s "$HD/done.txt" ] && break; sleep 1; done
[ -s "$HD/done.txt" ]; chk $? "Workbench ran the whole script"
grep -q from-linux "$HD/ssh.txt" 2>/dev/null; chk $? "Workbench ran a Linux command over SSH: $(tr '\r\n' '  ' < "$HD/ssh.txt" 2>/dev/null | tail -c 90)"
cmp -s "$HD/Big" "$T/up.bin"; chk $? "1 MB copied Amiga -> Linux, identical"
cmp -s "$HD/Big" "$HD/Down"; chk $? "1 MB copied Linux -> Amiga, identical"
for f in t0 t1 t2 t3; do echo "      $f $(tr -d '\n' < "$HD/$f.txt" 2>/dev/null)"; done
if [ $FAILS != 0 ]; then for f in ssh up down; do echo "-- $f"; tail -c 500 "$HD/$f.txt" 2>/dev/null; done; echo "-- sshd"; tail -12 "$T/sshd"; echo "-- amiberry"; tail -4 "$T/log" | cut -c1-150; fi
echo "$FAILS failure(s)"; exit $((FAILS > 0))
