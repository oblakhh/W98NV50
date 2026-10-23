#!/bin/sh
# package.sh - gather the Win98 binaries into install/out/ for deploy.
set -e
cd "$(dirname "$0")/../.."
OUT=install/out; rm -rf "$OUT"; mkdir -p "$OUT"
cp install/nv50.inf "$OUT/"
for f in vxd/nv50core.vxd drv16/nv50.drv hal32/nv50hal.dll tools/win98/*.exe; do
  [ -f "$f" ] && cp "$f" "$OUT/" || echo "missing: $f (not built yet)"
done
cp install/install.bat "$OUT/"
echo "packaged into $OUT"
