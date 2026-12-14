#!/bin/sh
# SPDX-License-Identifier: MIT
# build.sh - NV50INFO.EXE (32-bit DOS, Open Watcom) into build/dos/nv50info/:
# nv50info.c, the card-information report (tools/cardinfo: report.c,
# biosinfo.c, pkg.c, core_os.c) and the core files it decodes with
# (core/clk.c, core/therm.c, core/bios/tables.c, the init-script interpreter
# core/bios/init.c with devinit.c and core/disp/i2c.c, the context program
# generator core/grctx_nv50.c and core/grctx.c, the boards by PCI ID
# core/board.c), with the DOS/32 Advanced DOS Extender bound in and its
# license next to it as DOS32A.TXT, as tools/dos/lfbtest/build.sh does (the
# reasons and the license terms are there). The flags are watcom-check's for
# the portable files (tools/gen/watcom_check.py "9. dos").
set -eu
cd "$(dirname "$0")/../../.."
REPO=$(pwd)
WATCOM=${WATCOM:-/opt/watcom}
OUT=$REPO/build/dos/nv50info
mkdir -p "$OUT"
WATCOM=$WATCOM PATH=$WATCOM/binl64:$WATCOM/binw:$PATH INCLUDE=$WATCOM/h \
  wcl386 -q -bt=dos -l=dos32a -3r -ox -wx -we -wcd=303 -fr -zastd=c99 -k131072 \
    -Icore/include -Icore -Itools/cardinfo -fo="$OUT/" -fe="$OUT/NV50INFO.EXE" \
    tools/dos/nv50info/nv50info.c tools/cardinfo/report.c tools/cardinfo/biosinfo.c tools/cardinfo/pkg.c \
    tools/cardinfo/core_os.c core/clk.c core/therm.c core/bios/tables.c core/bios/init.c core/bios/devinit.c \
    core/disp/i2c.c core/grctx_nv50.c core/grctx.c core/board.c
cp "$WATCOM/binw/license.d32" "$OUT/DOS32A.TXT"
ls -l "$OUT/NV50INFO.EXE" "$OUT/DOS32A.TXT"
