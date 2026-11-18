#!/bin/sh
# SPDX-License-Identifier: MIT
# package.sh - gather the Win98 build into install/out/ for deploy.sh:
#   out/        nv50.inf (drv16/), nv50.drv, nv50core.vxd, nv50hal.dll,
#               nv50cpl.dll and its nv50cpl.reg / nv50cpl-remove.reg
#               (tab32/, the driver tab), nv50gl.dll and its nv50gl.reg /
#               nv50gl-remove.reg (gl32/, the OpenGL ICD's registration
#               for a system installed before the INF had it), install.bat
#   out/bench/  the guest test tools (tools/win98, build/win98/<tool>/),
#               with nvagent's .reg files and
#               nvagent's input VxD nvinput.vxd (not the driver's: BENCH only)
#   out/devcopy.bat  the dev-loop copy script (docs/environment.md "Dev loop")
set -e
cd "$(dirname "$0")/../.."
B=build/win98
OUT=install/out; rm -rf "$OUT"; mkdir -p "$OUT/bench"
cp drv16/nv50.inf install/install.bat install/devcopy.bat tab32/nv50cpl.reg tab32/nv50cpl-remove.reg \
   gl32/nv50gl.reg gl32/nv50gl-remove.reg "$OUT/"
for f in $B/vxd/nv50core.vxd $B/drv16/nv50.drv $B/hal32/nv50hal.dll $B/tab32/nv50cpl.dll $B/gl32/nv50gl.dll; do
  if [ -f "$f" ]; then cp "$f" "$OUT/"; else echo "missing: $f (not built yet)"; exit 1; fi
done
for f in $B/*/*.exe $B/nvagent/*.reg $B/nvinput/*.vxd; do
  [ -f "$f" ] && cp "$f" "$OUT/bench/"
done
echo "packaged into $OUT: $(ls "$OUT" | tr '\n' ' ')"
