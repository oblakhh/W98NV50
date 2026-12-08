#!/bin/sh
# SPDX-License-Identifier: MIT
# build.sh - VBEPACE.EXE (32-bit DOS, Open Watcom) into build/dos/vbepace/, with
# the DOS/32 Advanced DOS Extender bound into the program (wlink's dos32a
# system: the extender is the stub, no second file to ship), and its license
# next to it as DOS32A.TXT.
#
# Not DOS/4GW: it would need DOS4GW.EXE next to the program, and in a
# Windows 98 DOS box on a PC with a lot of RAM a fixed DPMI memory size in
# the PIF (with "Auto" DOS/4GW 1.97 stops with "DOS/16M error: [6] not enough
# memory to load program"); DOS/32A runs with the defaults. Its license (/opt/watcom/binw/license.d32,
# BSD-like) allows binaries with the copyright notice and the disclaimer in
# the documentation and the acknowledgment "This product uses DOS/32
# Advanced DOS Extender technology." (the Licenses part of the root README carries it).
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
WATCOM=${WATCOM:-/opt/watcom}
OUT=$REPO/build/dos/vbepace
mkdir -p "$OUT"
rm -f "$OUT/DOS4GW.EXE"
WATCOM=$WATCOM PATH=$WATCOM/binl64:$WATCOM/binw:$PATH INCLUDE=$WATCOM/h \
  wcl386 -q -bt=dos -l=dos32a -3r -ox -wx -fo="$OUT/" -fe="$OUT/VBEPACE.EXE" vbepace.c
cp "$WATCOM/binw/license.d32" "$OUT/DOS32A.TXT"
ls -l "$OUT/VBEPACE.EXE" "$OUT/DOS32A.TXT"
