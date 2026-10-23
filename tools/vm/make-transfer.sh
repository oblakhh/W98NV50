#!/bin/sh
# make-transfer.sh - create the VM disks (once).
set -e
. "$(dirname "$0")/vm.conf"
mkdir -p "$VM_DIR" "$DEPLOY"
[ -f "$DISK" ]     || qemu-img create -f qcow2 "$DISK" 8G
[ -f "$TRANSFER" ] || { qemu-img create -f raw "$TRANSFER" 2G; mkfs.vfat -F 32 "$TRANSFER"; }
echo "disks ready in $VM_DIR"
