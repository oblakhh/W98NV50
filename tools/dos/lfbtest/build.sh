#!/bin/sh
# build.sh - LFBTEST.EXE (32-bit DOS, Open Watcom, DOS/4GW) into build/dos/lfbtest/,
# with DOS4GW.EXE next to it: the program's stub looks for it in the current
# directory, then in DOS4GPATH and PATH.
#
# DOS4GW.EXE is Tenberry Software's DOS/4GW as shipped with Open Watcom
# (/opt/watcom/binw). Its terms, Open Watcom C/C++ Programmer's Guide
# (docs/cpguide.pdf), chapter "The Tenberry Software DOS/4GW DOS Extender":
# "Programs developed to use the restricted version of DOS/4GW which is
# included in the Open Watcom C/C++ package can be distributed on a
# royalty-free basis, subject to the licensing terms of the product." Its
# "DOS4G Environment Variable" section adds that suppressing the banner
# (DOS4G=QUIET) is not permitted for programs distributed to others, so the
# banner stays.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
WATCOM=${WATCOM:-/opt/watcom}
OUT=$REPO/build/dos/lfbtest
mkdir -p "$OUT"
WATCOM=$WATCOM PATH=$WATCOM/binl64:$PATH INCLUDE=$WATCOM/h \
  wcl386 -q -bt=dos -l=dos4g -3r -ox -wx -fo="$OUT/" -fe="$OUT/LFBTEST.EXE" lfbtest.c
cp "$WATCOM/binw/dos4gw.exe" "$OUT/DOS4GW.EXE"
ls -l "$OUT/LFBTEST.EXE" "$OUT/DOS4GW.EXE"
