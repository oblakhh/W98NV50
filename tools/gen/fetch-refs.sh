#!/bin/sh
# fetch-refs.sh - shallow clones of the reference sources into ref/ (gitignored).
set -e
cd "$(dirname "$0")/../.."
mkdir -p ref && cd ref
c() { [ -d "$2" ] || git clone --depth 1 "$1" "$2"; }
c https://github.com/torvalds/linux.git               linux       # drivers/gpu/drm/nouveau
c https://gitlab.freedesktop.org/mesa/mesa.git         mesa        # src/gallium/drivers/nouveau
c https://gitlab.winehq.org/wine/wine.git              wine        # include/ddrawi.h d3dhal.h, dlls/*/tests
c https://github.com/reactos/reactos.git               reactos     # sdk/include/ddk/d3dhal.h
c https://github.com/envytools/envytools.git           envytools   # rnndb, nva, nvbios, envydis
c https://github.com/JHRobotics/vmdisp9x.git           vmdisp9x
c https://github.com/JHRobotics/vmhal9x.git            vmhal9x
c https://github.com/JHRobotics/softgpu.git            softgpu
c https://github.com/JHRobotics/patcher9x.git          patcher9x
# windows-rs: Microsoft's bindings generated from the SDK/WDK headers
# (win32metadata), MIT/Apache-2.0. A machine-readable copy of d3dhal.h,
# ddrawi.h, ddraw.h and d3d9types.h for `make ddi-check`; only the four
# binding files that check needs are checked out.
if [ ! -d windows-rs ]; then
    git clone --depth 1 --branch 0.58.0 --filter=blob:none --sparse \
        https://github.com/microsoft/windows-rs.git windows-rs
    (cd windows-rs && git sparse-checkout set --no-cone \
        /license-mit /license-apache-2.0 \
        /crates/libs/windows/src/Windows/Wdk/Graphics/Direct3D/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/DirectDraw/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/Direct3D/mod.rs \
        /crates/libs/windows/src/Windows/Win32/Graphics/Direct3D9/mod.rs)
fi
# The rnndb snapshot in core/hw/gen/rnndb is committed and holds only the
# files the generator needs; refreshing it is a deliberate step described in
# core/hw/gen/rnndb/SNAPSHOT and docs/hw/registers.md, not part of fetching.
echo "refs fetched; rnndb snapshot is $(grep envytools-commit ../core/hw/gen/rnndb/SNAPSHOT)"
