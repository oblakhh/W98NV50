#!/bin/sh
# SPDX-License-Identifier: MIT
# cycle.sh - restart the Win98 VM with the current build: graceful shutdown,
# deploy, boot, wait for the display driver.
#
#   tools/vm/cycle.sh
#
# 1. If a VM runs: Start > Shut Down through the HMP monitor (the desktop
#    must have focus: no full-screen program, no open dialog), then wait up to
#    120 s for QEMU to exit. A guest that does not shut down is left running
#    and the script stops (vmctl.py hmp system_reset / quit is the hard way,
#    docs/environment.md).
# 2. tools/vm/deploy.sh (install/out -> the transfer disk; refuses while a VM
#    runs).
# 3. run-win98.sh in the background with the rcagent port forwarded
#    (AGENT_PORT, vm.conf) and VM_CD (default $VM_DIR/dx81samples.iso); a
#    "vfio busy" start (the device not yet released) is retried.
# 4. Steers the startup menu to "1. Normal" and waits up to 200 s for
#    nv50.drv's "PhysicalEnable: continue" in the debugcon log.
# Afterwards check the installed files (docs/testing.md):
#   tools/remote/rcremote.py --host 127.0.0.1 --port 9898 ls 'C:\WINDOWS\SYSTEM'
# QEMU's output goes to $OUT/vm.out.
. "$(dirname "$0")/vm.conf"
cd "$REPO" || exit 1
V="python3 tools/vm/vmctl.py"
mkdir -p "$OUT"
if pgrep -f "qemu-system.*file=$DISK" >/dev/null; then
  $V keys ctrl-esc u alt-s ret; $V wait-quit 120; sleep 8
fi
pgrep -f "qemu-system.*file=$DISK" >/dev/null && { echo "cycle.sh: the VM is still running"; exit 1; }
timeout 30 sh -c "while fuser /dev/vfio/2 >/dev/null 2>&1; do sleep 1; done"
tools/vm/deploy.sh 2>&1 | tail -1
for try in 1 2 3 4 5; do
  VM_AGENT_PORT=$AGENT_PORT VM_CD=${VM_CD:-$VM_DIR/dx81samples.iso} \
    setsid tools/vm/run-win98.sh > "$OUT/vm.out" 2>&1 < /dev/null &
  sleep 4
  pgrep -f "qemu-system.*file=$DISK" >/dev/null && break
  grep -q 'Device or resource busy' "$OUT/vm.out" && { echo "cycle.sh: vfio busy, retry $try"; sleep 3; continue; }
  echo "cycle.sh: QEMU did not start:"; tail -3 "$OUT/vm.out"; exit 1
done
for i in $(seq 1 16); do $V keys 1 >/dev/null 2>&1; sleep 0.3; $V keys ret >/dev/null 2>&1; sleep 1.2; done
timeout 200 sh -c "until grep -a -q 'PhysicalEnable: continue' '$DEBUGCON' 2>/dev/null; do sleep 2; done"
rc=$?
echo "cycle.sh: driver up: rc=$rc"
exit $rc
