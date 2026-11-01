#!/bin/sh
# deploy.sh - copy install/out/ to the share the VM sees, or onto the transfer disk if the VM is off.
set -e
. "$(dirname "$0")/vm.conf"
cd "$REPO"
mkdir -p "$DEPLOY"; rm -rf "$DEPLOY"/nv50; mkdir -p "$DEPLOY/nv50"
cp install/out/* "$DEPLOY/nv50/"
echo "deployed to $DEPLOY/nv50 (guest: \\\\10.0.2.4\\qemu\\nv50)"
if ! pgrep -f "file=$DISK" >/dev/null 2>&1; then
  echo "VM is off: also writing to the transfer disk"
  mcopy -o -i "$TRANSFER_MT" -s "$DEPLOY/nv50" ::/
fi
