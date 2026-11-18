#!/bin/sh
# SPDX-License-Identifier: MIT
# vmget.sh GUESTPATH... - copy files off the Win98 VM's C: drive into $OUT
# (default: the current directory), e.g.
#
#     tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT WINDOWS/SYSTEM.INI
#
# Reads a raw copy of the qcow2 made with `qemu-img convert -U`, so it works
# while the VM runs, but a running guest's write cache is not on disk: a
# BOOTLOG.TXT read from a running guest is garbage after its first few KB.
# Shut the guest down first when the file was written in this boot.
set -eu
. "$(dirname "$0")/vm.conf"
[ $# -ge 1 ] || { sed -n '3,12s/^# \{0,1\}//p' "$0"; exit 2; }
OUT=${OUT:-.}
RAW=$VM_DIR/vmget.raw
trap 'rm -f "$RAW"' EXIT INT TERM
qemu-img convert -U -O raw "$DISK" "$RAW"
for f in "$@"; do
    g=$(printf '%s' "$f" | tr '\\' '/' | sed 's|^[Cc]:||; s|^/||')
    MTOOLS_SKIP_CHECK=1 mcopy -n -o -i "$RAW@@1M" "::/$g" "$OUT/"
    echo "vmget: C:/$g -> $OUT/$(basename "$g")"
done
