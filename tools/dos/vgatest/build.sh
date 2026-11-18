#!/bin/sh
# SPDX-License-Identifier: MIT
# build.sh - VGATEST.EXE (16-bit DOS, Open Watcom) into build/dos/vgatest/.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
WATCOM=${WATCOM:-/opt/watcom}
OUT=$REPO/build/dos/vgatest
mkdir -p "$OUT"
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h \
  wcl -q -bt=dos -ml -3 -ox -wx -fo="$OUT/" -fe="$OUT/VGATEST.EXE" vgatest.c
ls -l "$OUT/VGATEST.EXE"
