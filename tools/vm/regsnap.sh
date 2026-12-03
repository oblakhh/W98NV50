#!/bin/sh
# SPDX-License-Identifier: MIT
# regsnap.sh - the guest's registry, INI files and boot log around a boot,
# for what Windows writes when something happens (a failed display start,
# docs/ddi/runtime.md section 12).
#
#   tools/vm/regsnap.sh take DIR     the VM off: SYSTEM.DAT, USER.DAT,
#                                    SYSTEM.INI, WIN.INI, BOOTLOG.TXT and
#                                    BOOTLOG.PRV (those there) off C: into DIR
#   tools/vm/regsnap.sh diff A B     what changed from A to B: the registry
#                                    key by key (w9xreg.py --diff), then the
#                                    INI files (diff -u)
#
# take refuses while a VM runs on the disk: a running guest's registry and
# write cache are not on the disk (vmget.sh, docs/environment.md 5.16).
# One raw copy of the disk per take (qemu-img convert, as vmget.sh; it
# needs the guest's used space free on the host for a moment).
set -u
. "$(dirname "$0")/vm.conf"
case "${1:-}" in
take)
    [ $# = 2 ] || { echo "usage: regsnap.sh take DIR" >&2; exit 2; }
    if pgrep -f "qemu-system.*file=$DISK" >/dev/null; then
        echo "regsnap.sh: a VM runs on $DISK: shut it down first" >&2
        exit 1
    fi
    mkdir -p "$2" || exit 1
    RAW=$VM_DIR/regsnap.raw
    trap 'rm -f "$RAW"' EXIT INT TERM
    qemu-img convert -U -O raw "$DISK" "$RAW" || exit 1
    for f in WINDOWS/SYSTEM.DAT WINDOWS/USER.DAT WINDOWS/SYSTEM.INI WINDOWS/WIN.INI BOOTLOG.TXT BOOTLOG.PRV; do
        if MTOOLS_SKIP_CHECK=1 mcopy -n -o -i "$RAW@@1M" "::/$f" "$2/" 2>/dev/null; then
            echo "regsnap: C:/$f -> $2/$(basename "$f")"
        else
            echo "regsnap: C:/$f: not there"
        fi
    done
    ;;
diff)
    [ $# = 3 ] || { echo "usage: regsnap.sh diff A B" >&2; exit 2; }
    rc=0
    for f in SYSTEM.DAT USER.DAT; do
        [ -f "$2/$f" ] && [ -f "$3/$f" ] || continue
        echo "=== $f"
        python3 "$REPO/tools/vm/w9xreg.py" --diff "$2/$f" "$3/$f" || rc=1
    done
    for f in SYSTEM.INI WIN.INI; do
        [ -f "$2/$f" ] && [ -f "$3/$f" ] || continue
        echo "=== $f"
        if ! diff -q --strip-trailing-cr "$2/$f" "$3/$f" >/dev/null; then
            rc=1
            diff -u --strip-trailing-cr "$2/$f" "$3/$f" | tail -n +3
        fi
    done
    exit $rc
    ;;
*)
    sed -n '3,17s/^# \{0,1\}//p' "$0"
    exit 2
    ;;
esac
