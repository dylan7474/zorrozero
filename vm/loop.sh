#!/bin/bash
# In the VM only: make and remove the USB devices many times. $1 = tries, $2 = reload to also reload the pretend port.
systemctl stop bridge-modem bridge-telnet.socket dnsmasq bridge-gadget; ip netns del laptop 2>/dev/null; sleep 1
ok=0; bad=0; end=$((SECONDS+40))
for i in $(seq $1); do [ $SECONDS -lt $end ] || break
  [ "$2" = reload ] && { modprobe -r dummy_hcd; modprobe dummy_hcd; }
  if o=$(timeout 15 /usr/local/sbin/bridge-gadget up 2>&1); then ok=$((ok+1)); else bad=$((bad+1)); [ $bad -le 2 ] && echo "try $i: $o"; fi
  sleep 0.$((RANDOM%4)); /usr/local/sbin/bridge-gadget down
done
echo "mode ${2:-keep}: $ok ok, $bad failed"; dmesg | grep -iE 'failed to start|BUG|oops|error -' | tail -4
