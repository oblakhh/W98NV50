#!/bin/sh
# SPDX-License-Identifier: MIT
# make-transfer.sh - create the VM disks (once).
#
# The transfer disk gets an MBR with one FAT32 (LBA, type 0x0c) partition at
# 1 MiB: Windows 98 expects partitioned fixed disks (docs/history/handover.md §6.1). The
# host reaches the filesystem with mtools at that offset: mcopy -i "$TRANSFER_MT".
set -e
. "$(dirname "$0")/vm.conf"
mkdir -p "$VM_DIR" "$DEPLOY"
[ -f "$DISK" ] || qemu-img create -f qcow2 "$DISK" 8G
if [ ! -f "$TRANSFER" ]; then
    qemu-img create -f raw "$TRANSFER" 2G
    echo 'start=2048, type=c' | sfdisk -q "$TRANSFER"
    # 2 GiB image, partition from sector 2048 to the end: 2047 MiB in 1 KiB blocks
    mkfs.fat -F 32 -n TRANSFER --offset 2048 -h 2048 "$TRANSFER" $((2047 * 1024)) > /dev/null
fi
mdir -i "$TRANSFER_MT" ::/ > /dev/null && echo "disks ready in $VM_DIR (transfer filesystem at $TRANSFER_MT)"
