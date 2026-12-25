#!/bin/bash
# Opens Workbench 3.1 in a window. In an Amiga Shell, type "linux" to log in to this computer.
# The login only answers on this computer (127.0.0.1) and stops when the window closes. No sudo.
set -eu
cd "$(dirname "$0")"; L=$PWD/local; R=$L/run; W=$L/workbench; PORT=22022
mkdir -p "$R/home"; chmod 700 "$R"; K=$W/Prefs/Env-Archive/.ssh; mkdir -p "$K"
[ -f "$R/host" ] || ssh-keygen -q -t ed25519 -N '' -f "$R/host"
[ -f "$R/id" ] || ssh-keygen -q -t ed25519 -N '' -C workbench -f "$R/id"
cp "$R/id" "$K/id_ed25519"
H=$(cut -d' ' -f1,2 "$R/host.pub"); printf '%s\n' "127.0.0.1 $H" "127.0.0.1:$PORT $H" "[127.0.0.1]:$PORT $H" > "$K/known_hosts"
grep -q '^Alias linux' "$W/S/Shell-Startup" || printf '\nAlias linux "bebbossh -p %s %s@127.0.0.1 []"\n' $PORT "$USER" >> "$W/S/Shell-Startup"
tic -x -o "$R/terminfo" "$L/amiga-software/x/bebbossh/bebbossh/xterm-amiga.src" 2>/dev/null || echo "note: xterm-amiga terminal type not built"
/usr/bin/sshd -D -e -f /dev/null -o ListenAddress=127.0.0.1:$PORT -o HostKey="$R/host" -o AuthorizedKeysFile="$R/id.pub" \
    -o PidFile=none -o UsePAM=no -o PasswordAuthentication=no -o KbdInteractiveAuthentication=no -o StrictModes=no \
    -o Subsystem="sftp internal-sftp" -o AllowUsers="$USER" -o SetEnv="TERMINFO_DIRS=$R/terminfo:/usr/share/terminfo" 2>"$R/sshd.log" & S=$!
trap 'kill $S 2>/dev/null' EXIT
HOME=$R/home XDG_CONFIG_HOME=$R/home/.config XDG_DATA_HOME=$R/home/.local/share amiberry -G -s use_gui=no \
    -s kickstart_rom_file="$L/amiga/kick31-a1200.rom" -s chipset=aga -s chipset_compatible=A1200 -s cpu_model=68020 -s cpu_speed=max \
    -s chipmem_size=4 -s fastmem_size=8 -s bsdsocket_emu=true -s nr_floppies=0 \
    -s gfx_fullscreen_amiga=false -s gfx_width_windowed=1440 -s gfx_height_windowed=1136 \
    -s filesystem2=rw,DH0:Workbench:"$W",0 > "$R/amiberry.log" 2>&1
