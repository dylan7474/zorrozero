#!/bin/bash
# Throwaway Debian virtual machine for the USB tests. No sudo; login only from this computer, port 22023.
set -eu
cd "$(dirname "$0")"
[ -f key ] || ssh-keygen -q -t ed25519 -N '' -C bridge-vm -f key
mkdir -p seed; echo "instance-id: bridge-$(date +%s)" > seed/meta-data
cat > seed/user-data <<EOF
#cloud-config
hostname: bridge-vm
ssh_pwauth: false
users:
- name: bridge
  shell: /bin/bash
  sudo: "ALL=(ALL) NOPASSWD:ALL"
  ssh_authorized_keys: ["$(cat key.pub)"]
EOF
xorriso -as mkisofs -quiet -V cidata -J -r -o seed.iso seed 2>/dev/null
rm -f disk.qcow2; qemu-img create -q -f qcow2 -b debian-13-generic-amd64.qcow2 -F qcow2 disk.qcow2 8G
exec nice qemu-system-x86_64 -enable-kvm -cpu host -m 1024 -smp 2 -display none -serial file:console.log -serial unix:serial.sock,server=on,wait=off -monitor none \
    -drive file=disk.qcow2,if=virtio -drive file=seed.iso,if=virtio,format=raw,readonly=on \
    -nic user,model=virtio-net-pci,hostfwd=tcp:127.0.0.1:22023-:22
