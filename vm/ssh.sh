#!/bin/bash
# vm/ssh.sh command...   Runs a command in the virtual machine.
D=$(cd "$(dirname "$0")" && pwd)
exec ssh -q -i "$D/key" -p 22023 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=4 bridge@127.0.0.1 "$@"
