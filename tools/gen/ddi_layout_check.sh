#!/bin/sh
# SPDX-License-Identifier: MIT
# ddi_layout_check.sh - verify the hal32/ddi DDI headers.
#
#   tools/gen/ddi_layout_check.sh                full check against ref/ (make ddi-check)
#   tools/gen/ddi_layout_check.sh --layout-only  compile hal32/ddi/tests/layout.c only
#                                                (make test; needs no ref/)
#
# The full check compiles one small translation unit per reference header
# set (Wine, MinGW, ReactOS, vmhal9x, vmdisp9x, MinGW public DX7/DX8, Wine
# and ReactOS d3d9 headers) with the MinGW i686 cross compiler, extracts every
# sizeof/offsetof/constant/GUID as an assembler symbol and diffs it with our
# headers. See hal32/ddi/tests/ddi_layout.py. Output: build/ddi-check/.
#
# Both modes print a "skipped" line and succeed when i686-w64-mingw32-gcc is
# not installed; the full mode fails if ref/ is missing.
set -eu

top=$(cd "$(dirname "$0")/../.." && pwd)
cc=${MINGW_CC:-i686-w64-mingw32-gcc}
build=${BUILD:-build}
mode=${1:-full}

if ! command -v "$cc" >/dev/null 2>&1; then
    echo "ddi: skipped ($cc not found)"
    exit 0
fi

mkdir -p "$top/$build/ddi-check"

# 1. The no-reference checks: layout.c asserts sizeof/offsetof of every DDI
#    structure, values.c every constant and GUID byte; both must build
#    cleanly in both language modes.
for t in layout values; do
    for std in c99 gnu99; do
        "$cc" -std=$std -Wall -Wextra -pedantic -Werror -I"$top/hal32/ddi" \
            -c "$top/hal32/ddi/tests/$t.c" -o "$top/$build/ddi-check/${t}_$std.o"
    done
done
echo "ddi: layout.c, values.c ok (c99, gnu99)"

# ddhandoff9x.h is shared with the 16-bit driver: build it with Open Watcom
# (16-bit large model and 32-bit) when available.
wat=${WATCOM:-/opt/watcom}
if [ -x "$wat/binl64/wcc" ]; then
    for c in "wcc -ml -zp2" "wcc386"; do
        set -- $c
        tool=$1
        shift
        WATCOM=$wat INCLUDE=$wat/h "$wat/binl64/$tool" -q -w4 -we "$@" \
            -i="$top/hal32/ddi" -fo="$top/$build/ddi-check/handoff16_$tool.obj" \
            "$top/hal32/ddi/tests/handoff16.c" >/dev/null
    done
    echo "ddi: handoff16.c ok (wcc -ml, wcc386)"
else
    echo "ddi: handoff16.c skipped (no Open Watcom)"
fi

if [ "$mode" = "--layout-only" ]; then
    exit 0
fi

# 2. The reference diff.
ref="$top/ref"
if [ ! -d "$ref/reactos" ] || [ ! -d "$ref/wine" ] || [ ! -d "$ref/vmhal9x" ] || \
   [ ! -d "$ref/vmdisp9x" ] || [ ! -d "$ref/windows-rs" ]; then
    echo "ddi-check: ref/ is incomplete (need reactos, wine, vmhal9x, vmdisp9x, windows-rs);" \
         "run tools/gen/fetch-refs.sh" >&2
    exit 1
fi
exec python3 -I "$top/hal32/ddi/tests/ddi_layout.py" check --ref "$ref" --out "$top/$build/ddi-check"
