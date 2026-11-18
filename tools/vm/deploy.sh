#!/bin/sh
# SPDX-License-Identifier: MIT
# deploy.sh - copy install/out/ to the share the VM sees, and onto the
# transfer disk if the VM is off: D:\NV50 (driver files, what devcopy.bat
# copies at boot), D:\BENCH (test tools), D:\DEVCOPY.BAT.
set -e
. "$(dirname "$0")/vm.conf"
cd "$REPO"
# COMMAND.COM needs CRLF: a batch file with bare LF line ends does not run
# (devcopy.bat lost its CRs in a docs edit, 33a49d6, and the boot copy
# silently stopped, 2026-11-14)
for f in install/*.bat; do
  if [ "$(grep -c "$(printf '\r')\$" "$f")" -ne "$(wc -l < "$f")" ]; then
    echo "deploy.sh: $f has lines without CR (Windows 98 needs CRLF): sed -i 's/\r*\$/\r/' $f" >&2; exit 1
  fi
done
mkdir -p "$DEPLOY"; rm -rf "$DEPLOY"/nv50; mkdir -p "$DEPLOY/nv50"
cp -r install/out/* "$DEPLOY/nv50/"
echo "deployed to $DEPLOY/nv50 (guest: \\\\10.0.2.4\\qemu\\nv50)"
if ! pgrep -f "file=$DISK" >/dev/null 2>&1; then
  echo "VM is off: also writing to the transfer disk (D:\\NV50, D:\\BENCH, D:\\DEVCOPY.BAT)"
  export MTOOLS_SKIP_CHECK=1
  mmd -i "$TRANSFER_MT" ::/NV50 ::/BENCH 2>/dev/null || true
  for f in install/out/*; do
    [ -f "$f" ] && mcopy -o -i "$TRANSFER_MT" "$f" "::/NV50/$(basename "$f" | tr a-z A-Z)"
  done
  for f in install/out/bench/*; do
    mcopy -o -i "$TRANSFER_MT" "$f" "::/BENCH/$(basename "$f" | tr a-z A-Z)"
  done
  mcopy -o -i "$TRANSFER_MT" install/devcopy.bat ::/DEVCOPY.BAT
fi
