#!/bin/sh
# SPDX-License-Identifier: MIT
# fetch-refs.sh - shallow clones of the reference sources into ref/ (gitignored).
#
#   fetch-refs.sh           clone what is missing, each at the commit pinned below
#   fetch-refs.sh --latest  clone what is missing at the default branch tip
#   fetch-refs.sh --status  compare each existing clone with its pin
#
# The pins are the commits every check in the repo was last run against.
# Some checks need them exactly: `make test`'s srccheck cites nouveau by
# file:line (ref/linux), `make gen-check` requires ref/envytools at the
# rnndb SNAPSHOT commit. Existing clones are never touched; to re-pin one,
# delete it and run this again. Moving a pin is a deliberate step: rerun
# make test, gen-check, shader-hw-check and ddi-check against the new
# commit and record it in docs/build.md "Reference sources and pins".
#
# MESA_URL and WINE_URL override the upstream GitLab URLs (the pinned
# commits also exist in the GitHub mirrors chaotic-cx/mesa-mirror and
# wine-mirror/wine, which the build container used).
set -e
cd "$(dirname "$0")/../.."
mkdir -p ref && cd ref
mode=${1:-pin}
case $mode in pin|--latest|--status) ;; *) echo "usage: $0 [--latest|--status]" >&2; exit 2 ;; esac

MESA_URL=${MESA_URL:-https://gitlab.freedesktop.org/mesa/mesa.git}
WINE_URL=${WINE_URL:-https://gitlab.winehq.org/wine/wine.git}

status() {  # dir pin
    if [ ! -d "$1/.git" ]; then echo "missing  $1"; return 0; fi
    h=$(git -C "$1" rev-parse HEAD)
    if [ "$h" = "$2" ]; then echo "pinned   $1 $h"; else echo "MOVED    $1 $h (pin $2)"; fi
}

c() {  # url dir pin
    if [ "$mode" = --status ]; then status "$2" "$3"; return 0; fi
    [ -d "$2" ] && return 0
    if [ "$mode" = pin ]; then
        git init -q "$2"
        git -C "$2" remote add origin "$1"
        if git -C "$2" fetch -q --depth 1 origin "$3" && git -C "$2" checkout -q FETCH_HEAD; then
            echo "fetch-refs: $2 at $3"
            return 0
        fi
        echo "fetch-refs: $1 did not serve $3; cloning the tip instead (fetch-refs.sh --status shows it as MOVED)" >&2
        rm -rf "$2"
    fi
    git clone --depth 1 "$1" "$2"
}

c https://github.com/torvalds/linux.git      linux      5b0764a53235d3c77e1ed674e836e1b3fe1a4b1f  # drivers/gpu/drm/nouveau
c "$MESA_URL"                                mesa       b3dc6dcab56274df868bb1e00ae29cbdda5ca8d2  # src/gallium/drivers/nouveau
c "$WINE_URL"                                wine       840a939ee526137639665ff5f587224d6a36403f  # include/ddrawi.h d3dhal.h, dlls/*/tests
c https://github.com/reactos/reactos.git     reactos    b44f5ceb7e4c4e50f2557a1afe1a2e9d1ccf3a2d  # sdk/include/ddk/d3dhal.h
c https://github.com/envytools/envytools.git envytools  f102b82381f3f11cee113d16374c87091db039d9  # rnndb, nva, nvbios, envydis
c https://github.com/JHRobotics/vmdisp9x.git  vmdisp9x   767761d0a49e4c9d4c66e906f38e6118b8b44f89
c https://github.com/JHRobotics/vmhal9x.git   vmhal9x    8bc480e4d7a93bbf208526aa3b9c64079092487b
c https://github.com/JHRobotics/softgpu.git   softgpu    be7a6421068a1d1f475b8939a24237921490c2b8
c https://github.com/JHRobotics/patcher9x.git patcher9x  b6e30d4b5a396dcd453b6c8e6733fd5b5cbce59e

# Ralf Brown's Interrupt List r61 (freely redistributable): INTERRUP.F holds
# the VMM VxD service table (INT 20h, table 01265) vxd/SOURCES.md checks
# vxd/vmm9x.h against. One zip, pinned by its SHA-256.
if [ "$mode" != --status ] && [ ! -f rbil/INTERRUP.F ]; then
    mkdir -p rbil
    curl -fsSL -o rbil/inter61b.zip https://www.cs.cmu.edu/~ralf/interrupt-list/inter61b.zip
    echo "713e9e218eda694ed2bac8d5f02378f935f3e3132b79c92c44c14101e76b88a7  rbil/inter61b.zip" | sha256sum -c -
    (cd rbil && unzip -qo inter61b.zip)
fi

# windows-rs: Microsoft's bindings generated from the SDK/WDK headers
# (win32metadata), MIT/Apache-2.0. A machine-readable copy of d3dhal.h,
# ddrawi.h, ddraw.h and d3d9types.h for `make ddi-check`; only the four
# binding files that check needs are checked out. Pinned by its tag.
if [ "$mode" = --status ]; then
    status windows-rs db06b51c2ebb743efb544d40e3064efa49f28d38
elif [ ! -d windows-rs ]; then
    git clone --depth 1 --branch 0.58.0 --filter=blob:none --sparse \
        https://github.com/microsoft/windows-rs.git windows-rs
    (cd windows-rs && git sparse-checkout set --no-cone \
        /license-mit /license-apache-2.0 \
        /crates/libs/windows/src/Windows/Wdk/Graphics/Direct3D/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/DirectDraw/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/Direct3D/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/Direct3D9/mod.rs)
fi
[ "$mode" = --status ] && exit 0
# The rnndb snapshot in core/hw/gen/rnndb is committed and holds only the
# files the generator needs; refreshing it is a deliberate step described in
# core/hw/gen/rnndb/SNAPSHOT and docs/hw/registers.md, not part of fetching.
echo "refs fetched; rnndb snapshot is $(grep envytools-commit ../core/hw/gen/rnndb/SNAPSHOT)"
echo "envytools tools (demmio, envydis, envyas, lookup) need a build: see docs/build.md, 'Reference sources and pins'"
