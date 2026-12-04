#!/bin/sh
# SPDX-License-Identifier: MIT
# hw-test.sh - tests that need the GTS 250 bound to vfio-pci.
# Usage: tools/linux/hw-test.sh build/nv50tool [build/shader-gpu [build/gl-gpu]]
set -e
T=${1:-build/nv50tool}
echo "== info (phase 0 gate)"; $T info
echo "== vram-test";           $T vram-test
echo "== hold-probe (CHAN_DESTROY of a channel stuck on a semaphore acquire: back within its bound, torn down by the reclaim, the next channel right; docs/hw/bringup.md \"Channel teardown\")"; $T hold-probe
echo "== destroy-probe (CHAN_DESTROY with PGRAPH running the channel's job: handed to the reclaim, destroyed once idle, the next channel right)"; $T destroy-probe
if [ -n "${2:-}" ]; then
  echo "== shader-gpu smoke (phase 4 S0)"; $2 smoke
  echo "== shader-gpu fixtures (phase 4 S1..)"; $2 fixtures
  echo "== shader-gpu ff (phase 4 S4)"; $2 ff
  echo "== shader-gpu nv50 (phase 4 S4)"; $2 nv50
  echo "== shader-gpu msaa (T10 F1: multisampling, docs/history/plans/fsaa-plan.md; alpha to coverage where no API reaches it, docs/history/plans/transparency-aa-plan.md TQ5, TQ6)"; $2 msaa
  echo "== shader-gpu comp (C2: compression tags, docs/history/plans/fsaa-compression-plan.md)"; $2 comp render write2d exhaust stale
  # C4: compressed Z in the mode the HAL uses (DOUBLE traps on Z32_S8_X24: not run)
  echo "== shader-gpu comp zeta single (C4: compressed Z32 / Z32_S8_X24 at 4x/8x)"; $2 comp zeta single
  echo "== shader-gpu zconv check (the Z lock's conversion on the card, hal32/d3d/zpass.c)"; $2 zconv check
  # `$2 bw` (C0/C3) and `$2 zconv time` stay out: numbers that move with host load, nothing judged
fi
if [ -n "${3:-}" ]; then
  echo "== gl-gpu (the storage probes g3d3d, gdxt, gdepth (the depth compare of docs/history/plans/gl14-plan.md H4 and H5 with deliberate ZF32 traps) and ggenmip (H8, the 2D engine's mipmap reduction, with a deliberate RG8 refusal); phase 8 G1, G5, G8, G9, G10, G11, G18, G21: the GL scenes basic, xform, raster, read, tex, arrays, cva, mtex, envadd, clip, stencil, bgra, lists, compat, fog, fogdist, aniso, combine, combine4, lodbias, texlod, edge, light, material, texgen, texmat, cube, fsaa, the copy out, aniso under a forced 16, every group under a forced FSAA of 2x, 4x and 8x, docs/history/plans/opengl-plan.md)"; $3
  echo "== gl-gpu msprobe (a pixel format's samples, docs/history/plans/msaa-plan.md A1-A6; alpha to coverage's masks against nv50_ms_a2c_mask, docs/history/plans/transparency-aa-plan.md TQ1-TQ4, TQ7-TQ9; the drawable's edges per sample)"; $3 msprobe a2c a2one mask batch smooth points taa edge
  # `$3 msprobe time` (A7) and `taatime` (TQ10) stay out: numbers that move with host load
fi
echo "hw tests passed"
