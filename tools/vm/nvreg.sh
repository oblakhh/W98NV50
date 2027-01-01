#!/bin/sh
# SPDX-License-Identifier: MIT
# nvreg.sh NAME VALUE|del ... - set or delete DWORD values under the guest's
# HKLM\Software\W98NV50\nv50 (the driver's switches that are not settings:
# MiniVDD, DosSecond, DosFlip, DosRetrace, DosFlipTest, LfbWC, ShadowLfb,
# ShadowLfbKB, ShadowLfbTest, DosTrace, RescanTest, DispTest, DispFallback, GammaDeathReset, RefuseCardTest, LogTo, BlendDither)
# through rcagent: a .reg file put on C: and merged by regedit /s.
#
#   tools/vm/nvreg.sh RescanTest 1
#   tools/vm/nvreg.sh MiniVDD 0 DosFlip del
#
# Most are read when the VxD loads (a restart applies them); RescanTest,
# DispTest, DispFallback and GammaDeathReset at the request or event that
# uses them (docs/testing.md).
. "$(dirname "$0")/vm.conf"
cd "$REPO" || exit 1
[ $# -ge 2 ] && [ $(($# % 2)) = 0 ] || { echo "usage: nvreg.sh NAME VALUE|del ..." >&2; exit 2; }
R="python3 tools/remote/rcremote.py --host ${NVREG_HOST:-127.0.0.1} --port $AGENT_PORT --timeout 20"
mkdir -p "$OUT"
F=$OUT/nvreg.reg
{
  printf 'REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\Software\\W98NV50\\nv50]\r\n'
  while [ $# -ge 2 ]; do
    if [ "$2" = del ]; then printf '"%s"=-\r\n' "$1"; else printf '"%s"=dword:%08x\r\n' "$1" "$2"; fi
    shift 2
  done
  printf '\r\n'
} > "$F"
$R put "$F" 'C:\NVREG.REG' >/dev/null || exit 1
$R run --wait --timeout 20 regedit /s 'C:\NVREG.REG' || exit 1
tr -d '\r' < "$F" | sed -n '4,$p' | grep .
