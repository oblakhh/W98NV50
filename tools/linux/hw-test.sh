#!/bin/sh
# hw-test.sh - tests that need the GTS 250 bound to vfio-pci.
# Usage: tools/linux/hw-test.sh build/nv50tool [build/shader-gpu]
set -e
T=${1:-build/nv50tool}
echo "== info (phase 0 gate)"; $T info
echo "== vram-test";           $T vram-test
if [ -n "${2:-}" ]; then
  echo "== shader-gpu smoke (phase 4 S0)"; $2 smoke
  echo "== shader-gpu fixtures (phase 4 S1..)"; $2 fixtures
  echo "== shader-gpu ff (phase 4 S4)"; $2 ff
  echo "== shader-gpu nv50 (phase 4 S4)"; $2 nv50
  echo "== shader-gpu msaa (T10 F1: multisampling, docs/fsaa-plan.md)"; $2 msaa
fi
echo "hw tests passed"
