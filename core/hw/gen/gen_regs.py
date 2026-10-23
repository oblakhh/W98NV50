#!/usr/bin/env python3
"""
gen_regs.py - generate C headers from an envytools rnndb snapshot.

Usage:
    python3 -I core/hw/gen/gen_regs.py core/hw/gen/rnndb core/hw

Input:  a copy of envytools/rnndb (the XML register database). Snapshot it
        with tools/gen/fetch-refs.sh, which also records the upstream commit
        in core/hw/gen/rnndb/SNAPSHOT.
Output: core/hw/nv50_regs.h      MMIO registers from nv_mmio.xml and friends
        core/hw/nv50_2d.h        methods of the NV50_2D class (graph/nv50_2d.xml)
        core/hw/nv50_3d.h        methods of the NV50_3D / NV84 variants (graph/nv50_3d.xml)
        core/hw/nv50_m2mf.h      methods of NV50_M2MF (graph/nv_m2mf.xml)

The generated headers are committed. Until the snapshot exists, the
hand-written nv50_regs.h is used and this script refuses to overwrite it
unless --force is given.

Filtering: only registers and methods whose variants include the NV50
family (variants="NV50-" / "NV84-" / "G92" etc.) are emitted. The rnndb
schema is documented at https://envytools.readthedocs.io/en/latest/rnn.html
and parsing it correctly, including <stripe>, <array> and <use-group>, is
the bulk of this script. It is deliberately not written yet: write it
against the real snapshot, with a test that the emitted NV_PMC_BOOT_0 and
NV50_3D_VERTEX_BEGIN values match envytools' own lookup tool output.
"""
import sys
from pathlib import Path


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    rnndb = Path(argv[1])
    out = Path(argv[2])
    force = "--force" in argv
    if not (rnndb / "nv_mmio.xml").exists():
        print(f"error: {rnndb}/nv_mmio.xml not found; run tools/gen/fetch-refs.sh first", file=sys.stderr)
        return 1
    if (out / "nv50_regs.h").exists() and not force:
        print("refusing to overwrite hand-written core/hw/nv50_regs.h without --force", file=sys.stderr)
        return 1
    print("gen_regs.py: rnndb parser not implemented yet (see docstring)", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
