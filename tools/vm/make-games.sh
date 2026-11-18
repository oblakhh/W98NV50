#!/bin/sh
# SPDX-License-Identifier: MIT
# make-games.sh [src] - build the games disk: a FAT32 image with a copy of
# src (default $GAMES_SRC, vm.conf), attached to the VM as the third IDE disk (E:).
# The guest writes to the copy (installs, saves); src is never touched.
# CD images (*.iso) are left out: start the VM with VM_CD=<iso> instead.
# Rebuilding replaces the image, and with it everything the guest wrote.
set -e
. "$(dirname "$0")/vm.conf"
SRC=${1:-$GAMES_SRC}
[ -d "$SRC" ] || { echo "make-games.sh: no directory $SRC" >&2; exit 1; }
if pgrep -f "qemu-system.*file=$GAMES" > /dev/null; then
  echo "make-games.sh: the VM is running with $GAMES attached; stop it first" >&2; exit 1
fi
rm -f "$GAMES"
qemu-img create -q -f raw "$GAMES" ${GAMES_SIZE}G
echo 'start=2048, type=c' | sfdisk -q "$GAMES"
mkfs.fat -F 32 -n GAMES --offset 2048 -h 2048 "$GAMES" $(( (GAMES_SIZE * 1024 - 1) * 1024 )) > /dev/null
# a tree without CD images goes in with one mcopy -s; one with them file
# by file, leaving the images out. mtools makes the long names.
copy_tree() {  # copy_tree <host path> <image path>
  if [ -z "$(find "$1" -iname '*.iso' | head -1)" ]; then
    mcopy -s -Q -i "$GAMES_MT" "$1" "$2"
  elif [ -d "$1" ]; then
    mmd -i "$GAMES_MT" "$2/$(basename "$1")"
    for e in "$1"/*; do copy_tree "$e" "$2/$(basename "$1")"; done
  fi
}
for e in "$SRC"/*; do copy_tree "$e" ::; done
minfo -i "$GAMES_MT" :: | grep -i "free\|cluster size" || true
mdir -i "$GAMES_MT" ::/
