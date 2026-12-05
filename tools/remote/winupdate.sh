#!/bin/sh
# SPDX-License-Identifier: MIT
# winupdate.sh HOST KEYFILE - put the current build's driver files on a PC that runs
# rcagent (the rcagent repository, through the shim tools/remote/rcremote.py)
# and restart it into them. BUILD=DIR takes the
# files from another build directory (default build/win98), e.g. an older commit's
# worktree for an A/B comparison.
#
# The five files in C:\WINDOWS\SYSTEM (the OpenGL ICD NV50GL.DLL among them) may be in use while Windows runs, so each one
# that differs from build/win98 goes to C:\NVUPD\ and into C:\WINDOWS\WININIT.INI's
# [rename] section, which Windows' WININIT.EXE carries out at the next boot before
# anything loads them. The same files go into C:\W98NV50\ (the kit's folder, not in
# use). Then `rcremote reboot`, a wait for the agent (up to 5 minutes), and a check
# that the PC now has the build's files.
#
# Refuses while an NVLOG.EXE runs: a console program holds up Windows' shutdown for
# good when its console is hidden (docs/environment.md; nvlog's own /follow lets go
# since 2026-11-15, older copies do not). Exit 0 when the PC came back with the files.
cd "$(dirname "$0")/../.." || exit 1
[ $# -eq 2 ] || { echo "usage: $0 HOST KEYFILE" >&2; exit 2; }
R="python3 tools/remote/rcremote.py --host $1 --key $2 --timeout 30"
B=${BUILD:-build/win98}
T=tmp/winupdate
mkdir -p $T
FILES="drv16/nv50.drv:NV50.DRV vxd/nv50core.vxd:NV50CORE.VXD hal32/nv50hal.dll:NV50HAL.DLL tab32/nv50cpl.dll:NV50CPL.DLL gl32/nv50gl.dll:NV50GL.DLL"

$R ping >/dev/null || { echo "winupdate: the agent does not answer"; exit 1; }
if $R ps | grep -q -i 'NVLOG'; then
  echo "winupdate: NVLOG.EXE runs on the PC: stop it first (rcremote kill PID)"; exit 1
fi
ini=$T/WININIT.INI
# Another update may already be staged for the next boot (e.g. a sound driver's
# [rename] line): keep its lines and add ours, never overwrite (2026-11-19).
rm -f $T/WININIT.CUR
$R get 'C:\WINDOWS\WININIT.INI' $T/WININIT.CUR >/dev/null 2>&1 || true
if [ -s $T/WININIT.CUR ]; then
  tr -d '\r' < $T/WININIT.CUR | grep -v -i -E '^C:\\WINDOWS\\SYSTEM\\NV50(\.DRV|CORE\.VXD|HAL\.DLL|CPL\.DLL|GL\.DLL)=' |
    sed 's/$/\r/' > $ini
  grep -q -i '^\[rename\]' $ini || printf '[rename]\r\n' >> $ini
  echo "winupdate: WININIT.INI already holds staged lines; ours are added"
else
  printf '[rename]\r\n' > $ini
fi
n=0
for f in $FILES; do
  src=$B/${f%%:*}; name=${f##*:}
  [ -f "$src" ] || { echo "winupdate: missing $src (make win98)"; exit 1; }
  $R get "C:\\WINDOWS\\SYSTEM\\$name" $T/cur-$name >/dev/null 2>&1
  if cmp -s $T/cur-$name "$src"; then echo "$name: unchanged"; continue; fi
  $R mkdir 'C:\NVUPD' >/dev/null 2>&1
  $R mkdir 'C:\W98NV50' >/dev/null 2>&1
  $R put "$src" "C:\\NVUPD\\$name" >/dev/null || { echo "winupdate: put $name failed"; exit 1; }
  $R put "$src" "C:\\W98NV50\\$name" >/dev/null
  printf 'C:\\WINDOWS\\SYSTEM\\%s=C:\\NVUPD\\%s\r\n' "$name" "$name" >> $ini
  echo "$name: staged"
  n=$((n+1))
done
[ $n -gt 0 ] || { echo "winupdate: nothing to do"; exit 0; }
$R put $ini 'C:\WINDOWS\WININIT.INI' >/dev/null || { echo "winupdate: put WININIT.INI failed"; exit 1; }
$R reboot >/dev/null
echo "winupdate: restarting ($(date +%T))"
sleep 40
i=0
until $R ping 2>/dev/null | grep -q " up [0-9]* s"; do
  i=$((i+1)); [ $i -gt 52 ] && { echo "winupdate: the PC did not come back within 5 minutes"; exit 1; }
  sleep 5
done
sleep 10
rc=0
for f in $FILES; do
  name=${f##*:}
  $R get "C:\\WINDOWS\\SYSTEM\\$name" $T/now-$name >/dev/null 2>&1
  cmp -s $T/now-$name $B/${f%%:*} && echo "$name: the build's" || { echo "$name: NOT the build's"; rc=1; }
done
exit $rc
