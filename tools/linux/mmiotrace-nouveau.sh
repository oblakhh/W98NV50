#!/bin/sh
# SPDX-License-Identifier: MIT
# mmiotrace-nouveau.sh OUT - mmiotrace of nouveau binding the GTS 250 and
# running one GL program (docs/hw/bringup.md "Taking and comparing a nouveau
# trace").
#
#   precondition: card on vfio-pci (tools/vm/switch-gpu.sh vfio)
#   run as root:  sudo tools/linux/mmiotrace-nouveau.sh <dir>/<date>-<state>.mmiotrace
#
# mmiotrace only traces ioremaps made after it is enabled, hence the bind
# from vfio-pci. It takes all but one CPU offline while it runs; the desktop
# gets slow, that is expected. Phases are marked in the trace with
# trace_marker ("MARK ... w98nv50: bind", "force DVI-I-1", "kmscube
# start", "kmscube end", "done"). The monitor is analog without EDID, so the
# connector is forced on as in docs/history/hardware-2026-12-13.md 2026-11-01; kmscube then draws on it.
#
# Capture method. Do NOT stream trace_pipe: on 7.0.0-42-generic a
# `cat trace_pipe` reader silently lost ~3700 chunks of text of a 1.4M-line
# trace (records cut mid-line, no "Lost events" MARK; docs/history/hardware-2026-12-13.md 2026-11-01).
# Instead the whole run goes into the ring buffer (no overwrite, so a full
# buffer drops and counts new events rather than eating old ones), and the
# non-consuming `trace` file is read once at the end. The per-CPU stats
# must then show 0 overrun and 0 dropped events. `trace` has no VERSION and
# PCIDEV header (trace_pipe's mmio_pipe_open/mmio_read print those), so they
# are written here, PCIDEV in mmio_print_pcidev's format from sysfs.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUT" >&2; exit 2; }
[ "$(id -u)" = 0 ] || { echo "$0: run as root" >&2; exit 1; }
REPO=$(cd "$(dirname "$0")/../.." && pwd)
. "$REPO/tools/vm/vm.conf"
OUT=$1
T=/sys/kernel/tracing
DEV=/sys/bus/pci/devices/$GPU_BDF
[ -n "${SUDO_USER:-}" ] || { echo "$0: run through sudo (kmscube and the trace's owner are \$SUDO_USER)" >&2; exit 1; }
USER_NAME=$SUDO_USER
BUF_KB=262144                 # per possible CPU; ~1.4M events need ~90 MB on CPU 0

drv() { basename "$(readlink "$DEV/driver" 2>/dev/null)" 2>/dev/null || echo none; }
mark() { echo "w98nv50: $*" > $T/trace_marker; echo "$(date +%T) $*"; }

[ "$(drv)" = vfio-pci ] || { echo "$GPU_BDF is bound to $(drv), not vfio-pci: tools/vm/switch-gpu.sh vfio first" >&2; exit 1; }
[ "$(cat $T/current_tracer)" = nop ] || { echo "tracer busy: $(cat $T/current_tracer); echo nop > $T/current_tracer" >&2; exit 1; }
[ "$(cat /sys/devices/system/cpu/online)" != 0 ] || echo "warning: only CPU 0 online before starting" >&2

ORIG_KB=$(cat $T/buffer_size_kb | sed 's/ .*//')
restore() {
    echo 0 > $T/tracing_on || true
    if echo nop > $T/current_tracer; then
        echo "tracer off; CPUs online: $(cat /sys/devices/system/cpu/online)"
    else
        echo "WARNING: could not switch the tracer off; CPUs stay offline until: echo nop > $T/current_tracer" >&2
    fi
    echo 1 > $T/options/overwrite || true
    echo "$ORIG_KB" > $T/buffer_size_kb || true
    echo 1 > $T/tracing_on || true
}
trap restore EXIT

# nouveau may not be loaded (host-setup.sh blacklists autoload). Loading
# the module before tracing keeps its init out of the trace; it does not
# touch the card while the vfio-pci override holds it.
modprobe nouveau
echo 0 > $T/tracing_on
echo $BUF_KB > $T/buffer_size_kb
echo 0 > $T/options/overwrite
echo mmiotrace > $T/current_tracer      # also clears the buffer
echo 1 > $T/tracing_on
sleep 1

mark bind
# the sysfs switch (driverctl unset-override does nothing on kernel 7.0,
# 2026-11-07); host-setup.sh installs the helper
/usr/local/sbin/w98nv50-gpu-bind nouveau
i=0
while [ "$(drv)" != nouveau ] && [ $i -lt 120 ]; do sleep 1; i=$((i + 1)); done
echo "bound to $(drv) after ${i}s"
[ "$(drv)" = nouveau ] || exit 1
i=0
while [ ! -d "$DEV/drm" ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
sleep 5
CARD=$(ls "$DEV/drm" | grep '^card' | head -1)
echo "drm device: $CARD"

mark force DVI-I-1
echo on > /sys/class/drm/$CARD-DVI-I-1/status
sleep 5

mark kmscube start
sudo -u "$USER_NAME" timeout 5 kmscube -D /dev/dri/$CARD > /dev/null 2>&1 || true
mark kmscube end
sleep 3
mark done
echo 0 > $T/tracing_on

{
    echo "VERSION 20070824"
    bus=$(echo "$GPU_BDF" | cut -d: -f2); slot=$(echo "$GPU_BDF" | cut -d: -f3 | cut -d. -f1); fn=${GPU_BDF##*.}
    awk -v bus="$bus" -v devfn=$(( (0x$slot << 3) | fn )) \
        -v vd="$(sed 's/0x//' $DEV/vendor)$(sed 's/0x//' $DEV/device)" \
        -v irq="$(cat $DEV/irq)" -v drv="$(drv)" '
        NR <= 7 { s[NR] = strtonum($1); e[NR] = strtonum($2); f[NR] = strtonum($3) }
        END {
            printf "PCIDEV %s%02x %s %x", bus, devfn, vd, irq
            for (i = 1; i <= 7; i++) printf " %x", or(s[i], and(f[i], 0xf))
            for (i = 1; i <= 7; i++) printf " %x", (s[i] < e[i]) ? e[i] - s[i] + 1 : 0
            printf " %s\n", drv
        }' $DEV/resource
    grep -v '^#' $T/trace
} > "$OUT"
chown "$USER_NAME:" "$OUT"

echo "== ring buffer stats (overrun and dropped events must be 0):"
grep -H -E 'overrun|dropped events|^entries' $T/per_cpu/cpu*/stats | sed 's|.*/per_cpu/||'
bad=$(grep -vcE '^(R|W) [1248] [0-9]+\.[0-9]{6} [0-9]+ 0x[0-9a-f]+ 0x[0-9a-f]+ 0x[0-9a-f]+ [0-9]+$|^(MAP|UNMAP|MARK|VERSION|PCIDEV) ' "$OUT" || true)
echo "== trace: $OUT, $(wc -l < "$OUT") lines, $bad malformed (must be 0); markers:"
grep -n 'MARK' "$OUT" || echo "  (no markers found)"
