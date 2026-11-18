#!/bin/sh
# SPDX-License-Identifier: MIT
# nouveau-dump.sh OUT - MMIO dump of the GTS 250 while nouveau drives it
# (docs/history/handover.md §4.2), in `nv50tool dump` format so the two can be diffed.
#
# nvapeek needs root (it maps BAR0 through sysfs; kernel lockdown must be
# off). Run this as yourself: only nvapeek goes through sudo, so a sudoers
# rule for the root-owned copy /usr/local/sbin/nvapeek is enough. Reads only:
# the same ranges nv50tool's cmd_dump reads.
# Writes OUT.raw (nvapeek's own output, kept as the primary record) and OUT
# (converted by tools/gen/nvapeek2dump.py).
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUT" >&2; exit 2; }
REPO=$(cd "$(dirname "$0")/../.." && pwd)
if [ -z "${NVAPEEK:-}" ]; then
    NVAPEEK=/usr/local/sbin/nvapeek
    [ -x "$NVAPEEK" ] || NVAPEEK=$REPO/ref/envytools/build/nva/nvapeek
fi
SUDO=; [ "$(id -u)" = 0 ] || SUDO=sudo
OUT=$1
[ -x "$NVAPEEK" ] || { echo "$NVAPEEK missing: build envytools (docs/history/handover.md §2.2)" >&2; exit 1; }

{
    echo "# PMC 000000 1000"
    $SUDO "$NVAPEEK" 000000 1000
    echo "# PBUS 001000 1000"
    $SUDO "$NVAPEEK" 001000 1000
    echo "# PFIFO 002000 2000"
    $SUDO "$NVAPEEK" 002000 2000
    echo "# PTIMER 009000 1000"
    $SUDO "$NVAPEEK" 009000 1000
    echo "# PFB 100000 1000"
    $SUDO "$NVAPEEK" 100000 1000
    echo "# PGRAPH 400000 10000"
    $SUDO "$NVAPEEK" 400000 10000
    echo "# PDISPLAY 610000 10000"
    $SUDO "$NVAPEEK" 610000 10000
} > "$OUT.raw"
python3 -I "$REPO/tools/gen/nvapeek2dump.py" convert "$OUT.raw" > "$OUT"
if [ -n "${SUDO_UID:-}" ]; then chown "$SUDO_UID:$SUDO_GID" "$OUT" "$OUT.raw"; fi
echo "wrote $OUT ($(grep -c '^[0-9a-f]' "$OUT") registers) and $OUT.raw"
