#!/bin/sh
# SPDX-License-Identifier: MIT
# build.sh - PCIDUMP.EXE and PCISET.EXE (16-bit DOS, Open Watcom) into build/dos/pcidump/.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
WATCOM=${WATCOM:-/opt/watcom}
OUT=$REPO/build/dos/pcidump
mkdir -p "$OUT"
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h \
  wcl -q -bt=dos -ml -3 -ox -wx -fo="$OUT/" -fe="$OUT/PCIDUMP.EXE" pcidump.c
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h \
  wcl -q -bt=dos -ml -3 -ox -wx -fo="$OUT/" -fe="$OUT/PCISET.EXE" pciset.c
ls -l "$OUT/PCIDUMP.EXE" "$OUT/PCISET.EXE"
