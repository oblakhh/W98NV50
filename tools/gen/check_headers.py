#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
check_headers.py - cross-check the generated core/hw headers against
independent references. Run as `make gen-check`; needs ref/ (Mesa, nouveau,
envytools with its build), unlike `make test`.

Checks, each printing its own coverage line:

  1. snapshot   core/hw/gen/rnndb is byte-identical to ref/envytools at the
                commit SNAPSHOT names (nvchipsets.xml: to envytools' build
                output), and ref/envytools is at that commit.
  2. mesa       every macro of Mesa's rnndb-generated nv50 headers that has a
                counterpart in ours (after the name mapping below) has the
                same value. Mesa's headers come from a 2014 rnndb processed
                by envytools' headergen, which prefixes each name with the
                first variant it exists on (NV50_3D_, NV84_3D_, NVA0_3D_...);
                prefixes of later variants do not apply to the G84 3D class
                and must be absent from ours. Methods rnndb has renamed
                since are paired by offset and their fields compared under
                the new name. Every Mesa macro that stays unpaired must be
                listed in RESIDUALS with the reason.
  3. nouveau    hand-picked constants against the nouveau source line that
                uses them (the file must contain the pattern).
  4. oracle     full-set equality: tools/gen/rnnwalk.c, linked against
                envytools' own librnn (rnn.c + rnndec_varmatch), walks the
                snapshot for the same variants and selection and prints
                every macro that should exist; names and values must equal
                the union of the five generated headers exactly.
  5. lookup     every register in nv50_regs.h and every method in the class
                headers is decoded with envytools' own C implementation
                (build/rnn/lookup -a G92 [-v obj-class ...]): the name it
                prints for the offset must be the macro's rnndb path, and
                writing all-ones into each top-level bitfield must decode as
                that bitfield with no unknown bits.
  6. extra      nv50_regs_extra.h's rnndb-derived constants against lookup.
  7. compile    the headers build with Open Watcom wcc/wcc386 and MinGW
                (rule 2), for whichever of them is installed.

Exit status is non-zero if any check fails.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HW = ROOT / "core" / "hw"
SNAP = HW / "gen" / "rnndb"
REF = ROOT / "ref"
ENVY = REF / "envytools"
MESA_NV = REF / "mesa" / "src" / "gallium" / "drivers" / "nouveau"
NOUVEAU = REF / "linux" / "drivers" / "gpu" / "drm" / "nouveau"

sys.path.insert(0, str(HW / "gen"))
import gen_regs  # noqa: E402

failures = []


def fail(check, msg):
    failures.append(f"{check}: {msg}")
    print(f"  FAIL {msg}")


# ---------------------------------------------------------------- header parsing

DEF_RE = re.compile(r"^#define\s+([A-Za-z_][A-Za-z0-9_]*)(\(([^)]*)\))?\s+(.*?)\s*(/\*.*\*/)?\s*$")
ARR_RE = re.compile(r"^\(\s*(0x[0-9a-fA-F]+)(?:UL)?((?:\s*\+\s*0x[0-9a-fA-F]+(?:UL)?\s*\*\s*\(i\d\))*)\s*\)$")


def parse_value(text):
    """Return a comparable value: int, ('arr', base, (strides...)), or None."""
    t = text.strip()
    m = ARR_RE.match(t)
    if m:
        strides = tuple(int(x, 16) for x in re.findall(r"(0x[0-9a-fA-F]+)(?:UL)?\s*\*", m.group(2)))
        return ("arr", int(m.group(1), 16), strides)
    t = re.sub(r"(?i)u?l?l?$", "", t) if re.match(r"^(0x[0-9a-fA-F]+|\d+)[uUlL]*$", t) else t
    try:
        return int(t, 0)
    except ValueError:
        return None


def parse_header(path):
    """Ordered list of blocks; a block is a list of (name, value) separated
    by blank lines in the source, as headergen and gen_regs.py both emit."""
    blocks, cur = [], []
    for ln in Path(path).read_text(errors="replace").splitlines():
        if not ln.strip():
            if cur:
                blocks.append(cur)
                cur = []
            continue
        m = DEF_RE.match(ln)
        if m:
            v = parse_value(m.group(4))
            if v is not None:
                cur.append((m.group(1), v))
    if cur:
        blocks.append(cur)
    return blocks


def macros(path):
    out = {}
    for b in parse_header(path):
        for n, v in b:
            out[n] = v
    return out


def fmt(v):
    if isinstance(v, tuple):
        return f"({v[1]:#x}" + "".join(f" + {s:#x}*i{k}" for k, s in enumerate(v[2])) + ")"
    return f"{v:#x}"


# ---------------------------------------------------------------- 1. snapshot


def check_snapshot():
    print("== snapshot: core/hw/gen/rnndb against ref/envytools")
    commit, files = gen_regs.read_snapshot(SNAP)
    head = subprocess.run(["git", "-C", str(ENVY), "rev-parse", "HEAD"], capture_output=True, text=True)
    if head.returncode != 0 or head.stdout.strip() != commit:
        fail("snapshot", f"ref/envytools HEAD {head.stdout.strip()!r} != SNAPSHOT commit {commit}")
    n = 0
    for f in sorted(files):
        if f == "nvchipsets.xml":
            src = ENVY / "build" / "rnndb-generated" / f
        elif f == "COPYING":
            src = ENVY / "COPYING"
        else:
            src = ENVY / "rnndb" / f
        if not src.is_file() or src.read_bytes() != (SNAP / f).read_bytes():
            fail("snapshot", f"{f} differs from {src}")
        n += 1
    print(f"  {n} snapshot files identical to upstream {commit[:12]}")


# ---------------------------------------------------------------- 2. Mesa

# Mesa headers and how their prefixes map onto ours. "n/a" = a variant that
# is not G84_3D / G80_2D / G80_M2MF / G92, so the macro must not exist in
# ours under the mapped name.
MESA_HEADERS = [
    ("nv50/nv50_3d.xml.h", [("NV50_3D_", "NV50_3D_"), ("NV84_3D_", "NV50_3D_"),
                            ("NVA0_3D_", None), ("NVA3_3D_", None)]),
    ("nv50/nv50_2d.xml.h", [("NV50_2D_", "NV50_2D_"), ("NVC0_2D_", None)]),
    ("nv_m2mf.xml.h", [("NV03_M2MF_", "NV50_M2MF_"), ("NV50_M2MF_", "NV50_M2MF_")]),
    ("nv50/g80_defs.xml.h", [("G80_", "NV_G80_"), ("GK104_", None)]),
    ("nv50/nv50_3ddefs.xml.h", [("NV50_BLEND_FACTOR_", "NV_G80_BLEND_FACTOR_")]),
    # nv_object.xml.h: methods common to every subchannel / graph object,
    # expanded into each class header; class ids handled separately.
    ("nv_object.xml.h", [("NV01_SUBCHAN_", "*_SUBCHAN_"), ("NV84_SUBCHAN_", "*_SUBCHAN_"),
                         ("NV04_GRAPH_", "*_GRAPH_"), ("NV40_GRAPH_", "*_GRAPH_"),
                         ("NV50_GRAPH_", "*_GRAPH_"), ("NVA3_GRAPH_", None), ("NVC0_GRAPH_", None),
                         ("NVC0_SUBCHAN_", None)]),
]
CLASS_PREFIXES = ["NV50_2D_", "NV50_3D_", "NV50_M2MF_"]
MESA_CLASS_IDS = {"NV50_2D_CLASS": "NV50_2D_CLASS", "NV84_3D_CLASS": "NV50_3D_CLASS",
                  "NV50_M2MF_CLASS": "NV50_M2MF_CLASS"}

# Explicit Mesa -> ours name pairs for renames the automatic pairing cannot
# find (values are still compared). Source: the rnndb element at the same
# offset in core/hw/gen/rnndb.
ALIASES = {
    # fifo/nv_object.xml: the trigger values moved into an ACTION field
    # (bits 3:0); Mesa's WRITE_LONG is today's RELEASE.
    "NV84_SUBCHAN_SEMAPHORE_TRIGGER_ACQUIRE_EQUAL": "*_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_ACQUIRE_EQUAL",
    "NV84_SUBCHAN_SEMAPHORE_TRIGGER_WRITE_LONG": "*_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_RELEASE",
    "NV84_SUBCHAN_SEMAPHORE_TRIGGER_ACQUIRE_GEQUAL": "*_SUBCHAN_SEMAPHORE_TRIGGER_ACTION_ACQUIRE_GEQUAL",
    # graph/g80_3d.xml: UNK1690 is now ISA_FLAGS; ALWAYS_DERIV (bit 0) is the
    # NONFP_DERIV field's INF value, UNK16 is MUL_ZERO_WINS.
    "NV50_3D_UNK1690_ALWAYS_DERIV": "NV50_3D_ISA_FLAGS_NONFP_DERIV_INF",
    "NV50_3D_UNK1690_UNK16": "NV50_3D_ISA_FLAGS_MUL_ZERO_WINS",
}

# Mesa macros that have no counterpart in ours, with the reason. Keys are
# Mesa names or fnmatch patterns. gen-check fails on an unpaired Mesa macro
# not listed here, and on an entry that no longer matches anything.
RESIDUALS = {
    "NV50_3D_UNK0DCC":
        "graph/g80_3d.xml: variants=\"G80_3D\" (class 0x5097 only), not on G84_3D",
    "NV50_3D_MULTISAMPLE_MODE_MS8_ALT":
        "g80_defs.xml g80_msaa_mode: value 4 is 4X2_D3D, GT215- only",
    "NV50_3D_MULTISAMPLE_MODE_MS2_ALT":
        "g80_defs.xml g80_msaa_mode: value 5 is 2X1_D3D, GT215- only",
    "NV50_3D_MULTISAMPLE_MODE_UNK6":
        "g80_defs.xml g80_msaa_mode: value 6 is 4X4, GF100- only",
    "NV50_3D_MULTISAMPLE_MODE_MS8_CS24":
        "g80_defs.xml g80_msaa_mode: value 0xb is 4X2_VC_24, GF100- only",
    "NV50_2D_UNK258":
        "graph/g80_2d.xml: varset=chipset variants=\"G94-\", not on G92",
    "G80_VSTATUS_UNK2":
        "g80_defs.xml G80_VSTATUS: variants=\"GF100-\"",
    "G80_VSTATUS_FAULTED":
        "g80_defs.xml G80_VSTATUS: variants=\"GF100-\"",
    "G80_ZETA_FORMAT_Z16_UNORM":
        "g80_defs.xml G80_ZETA_FORMAT: variants=\"G200-\"; Mesa agrees, nv50_screen.c "
        "nv50_screen_is_format_supported() rejects Z16_UNORM below NVA0_3D_CLASS",
    "NV01_SUBCHAN__SIZE":
        "domain size of the bare SUBCHAN domain; gen_regs.py emits __SIZE only for named domains",
}


def check_mesa():
    import fnmatch
    print("== mesa: generated class/defs headers against Mesa's nv50 headers")
    ours = {}
    for h in ["nv50_defs.h", "nv50_regs.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h"]:
        ours.update(macros(HW / h))
    _, outs = gen_regs.generate(SNAP, None, write=False)
    by_off = {}
    for h in ["nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h"]:
        for e in outs[h].manifest:
            sig = (outs[h].prefix + "_", e["offset"], tuple(e["strides"]))
            by_off.setdefault(sig, []).append(e["macro"])

    def expand(target):
        return [p + target[2:] for p in CLASS_PREFIXES] if target.startswith("*_") else [target]

    stats = {"name": 0, "alias": 0, "mismatch": 0, "renamed_elem": 0, "renamed_field": 0,
             "na": 0, "other": 0, "class": 0}
    residual, pairs = [], []

    def compare(rel, mname, val, tnames, how):
        ok = False
        for t in tnames:
            if t in ours:
                ok = True
                stats[how] += 1
                if ours[t] != val:
                    stats["mismatch"] += 1
                    fail("mesa", f"{rel}: {mname} = {fmt(val)}, ours {t} = {fmt(ours[t])}")
        return ok

    for rel, rules in MESA_HEADERS:
        blocks = parse_header(MESA_NV / rel)
        mesa_names = {n for b in blocks for n, _ in b}
        covered = set()
        for mp, op in rules:
            if op is None:
                continue
            for n in mesa_names:
                if n.startswith(mp):
                    covered.update(t + n[len(mp):] for t in expand(op))
        for block in blocks:
            elem = None          # (mesa element name, our element name) for the block
            fmap = {}            # mesa field base -> our field base
            used = set()
            for idx, (name, val) in enumerate(block):
                if name in MESA_CLASS_IDS:
                    stats["class"] += 1
                    if ours.get(MESA_CLASS_IDS[name]) != val:
                        stats["mismatch"] += 1
                        fail("mesa", f"{rel}: {name} = {fmt(val)}, ours {MESA_CLASS_IDS[name]} = "
                                     f"{fmt(ours.get(MESA_CLASS_IDS[name], -1))}")
                    continue
                if name in ALIASES:
                    if not compare(rel, name, val, expand(ALIASES[name]), "alias"):
                        fail("mesa", f"ALIASES target {ALIASES[name]} for {name} not in ours")
                    continue
                rule = next(((mp, op) for mp, op in rules if name.startswith(mp)), None)
                if rule is None:
                    stats["other"] += 1
                    continue
                mp, op = rule
                suffix = name[len(mp):]
                if op is None:
                    hits = [t + suffix for mp2, op2 in rules if op2 for t in expand(op2)
                            if t + suffix in ours and t + suffix not in covered]
                    if hits:
                        fail("mesa", f"{rel}: {name} is for a later variant but ours defines {sorted(set(hits))}")
                    else:
                        stats["na"] += 1
                    continue
                if compare(rel, name, val, [t + suffix for t in expand(op)], "name"):
                    if idx == 0 and not op.startswith("*_"):
                        elem = (name, op + suffix)
                    continue
                # rename pairing, class headers only
                if op.startswith("*_") or not op.startswith("NV50_"):
                    residual.append((rel, name, val))
                    continue
                if idx == 0:
                    sig = (op,) + ((val[1], val[2]) if isinstance(val, tuple) else (val, ()))
                    cands = by_off.get(sig, [])
                    if len(cands) == 1:
                        elem = (name, cands[0])
                        pairs.append((name, cands[0]))
                        stats["renamed_elem"] += 1
                        continue
                    residual.append((rel, name, val))
                    continue
                if elem is None or not name.startswith(elem[0] + "_"):
                    residual.append((rel, name, val))
                    continue
                rest = name[len(elem[0]):]
                direct = elem[1] + rest
                if direct in ours:
                    compare(rel, name, val, [direct], "name")
                    continue
                base, sep, kind = rest.partition("__")
                if sep:
                    if kind == "MASK":
                        cands = [n for n in ours if n.startswith(elem[1] + "_") and n.endswith("__MASK")
                                 and ours[n] == val and n not in used]
                        if len(cands) == 1:
                            used.add(cands[0])
                            fmap[elem[0] + base] = cands[0][:-len("__MASK")]
                            pairs.append((name, cands[0]))
                            stats["renamed_field"] += 1
                            continue
                    elif elem[0] + base in fmap:
                        compare(rel, name, val, [fmap[elem[0] + base] + "__" + kind], "name")
                        continue
                    residual.append((rel, name, val))
                    continue
                fb = max((b for b in fmap if name.startswith(b + "_")), key=len, default=None)
                if fb is not None and fmap[fb] + name[len(fb):] in ours:
                    compare(rel, name, val, [fmap[fb] + name[len(fb):]], "name")
                    continue
                cands = [n for n in ours if n.startswith(elem[1] + "_") and "__" not in n
                         and ours[n] == val and n not in used and n not in covered]
                if len(cands) == 1:
                    used.add(cands[0])
                    pairs.append((name, cands[0]))
                    stats["renamed_field"] += 1
                    continue
                residual.append((rel, name, val))

    used_pats, unexplained = set(), []
    for rel, name, val in residual:
        pat = next((p for p in RESIDUALS if fnmatch.fnmatchcase(name, p)), None)
        if pat is None:
            unexplained.append((rel, name, val))
        else:
            used_pats.add(pat)
    print(f"  {stats['name'] + stats['alias'] + stats['class']} Mesa macros compared by value "
          f"({stats['name']} by mapped name, {stats['alias']} via ALIASES, {stats['class']} class ids): "
          f"{stats['mismatch']} mismatches")
    print(f"  {stats['renamed_elem']} methods and {stats['renamed_field']} fields/values renamed in rnndb since "
          f"Mesa's copy, paired by offset/mask/value (existence only)")
    print(f"  {stats['na']} Mesa macros for later variants (NVA0/NVA3/NVC0/GK104), correctly absent")
    print(f"  {len(residual) - len(unexplained)} Mesa macros without counterpart, all explained in RESIDUALS")
    print(f"  {stats['other']} other Mesa macros (other classes/chipsets in nv_object.xml.h), not applicable")
    for pat in RESIDUALS:
        if pat not in used_pats:
            fail("mesa", f"RESIDUALS entry {pat!r} no longer matches anything; remove it")
    if os.environ.get("CHECK_VERBOSE"):
        for a, b in pairs:
            print(f"    renamed: {a} -> {b}")
    for rel, name, val in unexplained:
        fail("mesa", f"{rel}: {name} = {fmt(val)} has no counterpart and no RESIDUALS entry")


# ---------------------------------------------------------------- 3. nouveau

# (our macro or "MACRO(i)", expected value, nouveau file under
#  drivers/gpu/drm/nouveau, regex that must occur in it)
NOUVEAU_FACTS = [
    ("NV_PMC_ID", 0x0, "nvkm/engine/device/base.c", r"boot0 = nvkm_rd32\(device, 0x000000\)"),
    ("NV_PMC_ID_CHIPSET__MASK", 0x1ff00000, "nvkm/engine/device/base.c", r"\(boot0 & 0x1ff00000\) >> 20"),
    ("NV_PMC_INTR_HOST", 0x100, "nvkm/subdev/mc/nv04.c", r"nvkm_rd32\(mc->subdev.device, 0x000100 \+ \(leaf \* 4\)\)"),
    ("NV_PMC_INTR_EN_HOST", 0x140, "nvkm/subdev/mc/nv04.c", r"0x000140 \+ \(leaf \* 4\), 0x00000001"),
    ("NV_PMC_INTR_EN_HOST_HARDWARE", 0x1, "nvkm/subdev/mc/nv04.c", r"0x000140 \+ \(leaf \* 4\), 0x00000001"),
    ("NV_PMC_ENABLE", 0x200, "nvkm/subdev/mc/nv04.c", r"nvkm_mask\(device, 0x000200, mask, mask\)"),
    ("NV_PMC_INTR_HOST_PDISPLAY", 0x04000000, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_DISP\s*, 0, 0, 0x04000000"),
    ("NV_PMC_INTR_HOST_PVP2", 0x00020000, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_VP\s*, 0, 0, 0x00020000"),
    ("NV_PMC_INTR_HOST_PBSP", 0x00008000, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_BSP\s*, 0, 0, 0x00008000"),
    ("NV_PMC_INTR_HOST_PCIPHER", 0x00004000, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_CIPHER, 0, 0, 0x00004000"),
    ("NV_PMC_INTR_HOST_PGRAPH", 0x00001000, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_GR\s*, 0, 0, 0x00001000"),
    ("NV_PMC_INTR_HOST_PFIFO", 0x00000100, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_FIFO\s*, 0, 0, 0x00000100"),
    ("NV_PMC_INTR_HOST_PVPE", 0x00000001, "nvkm/subdev/mc/g84.c", r"NVKM_ENGINE_MPEG\s*, 0, 0, 0x00000001"),
    ("NV_PMC_INTR_HOST_PBUS", 0x10000000, "nvkm/subdev/mc/g84.c", r"NVKM_SUBDEV_BUS\s*, 0, 0, 0x10000000"),
    ("NV_PMC_INTR_HOST_PNVIO", 0x00200000, "nvkm/subdev/mc/g84.c", r"NVKM_SUBDEV_GPIO\s*, 0, 0, 0x00200000"),
    ("NV_PMC_INTR_HOST_PTIMER", 0x00100000, "nvkm/subdev/mc/g84.c", r"NVKM_SUBDEV_TIMER\s*, 0, 0, 0x00100000"),
    ("NV_PMC_ENABLE_PFIFO", 0x00000100, "nvkm/subdev/mc/g84.c", r"\{ 0x00000100, NVKM_ENGINE_FIFO \}"),
    ("NV_PMC_ENABLE_PGRAPH|NV_PMC_ENABLE_PGRAPH_CHSW", 0x00201000, "nvkm/subdev/mc/g84.c", r"\{ 0x00201000, NVKM_ENGINE_GR \}"),
    ("NV_PBUS_HOST_MEM_PMEM", 0x1700, "nvkm/subdev/instmem/nv50.c", r"nvkm_wr32\(device, 0x001700, addr >> 16\)"),
    ("NV_PBUS_HOST_MEM_PMEM_OFFSET__SHR", 16, "nvkm/subdev/instmem/nv50.c", r"0x001700, addr >> 16"),
    ("NV_PBUS_HOST_MEM_CHAN", 0x1704, "nvkm/subdev/bar/nv50.c", r"nvkm_wr32\(device, 0x001704, 0x40000000 \| bar->mem->addr >> 12\)"),
    ("NV_PBUS_HOST_MEM_CHAN_WHICH_BAR", 0x40000000, "nvkm/subdev/bar/nv50.c", r"0x001704, 0x40000000"),
    ("NV_PBUS_HOST_MEM_CHAN_CHAN_ADDRESS__SHR", 12, "nvkm/subdev/bar/nv50.c", r"bar->mem->addr >> 12"),
    ("NV_PBUS_HOST_MEM_BAR1", 0x1708, "nvkm/subdev/bar/nv50.c", r"0x001708, 0x80000000 \| bar->bar1->node->offset >> 4"),
    ("NV_PBUS_HOST_MEM_BAR3", 0x170c, "nvkm/subdev/bar/nv50.c", r"0x00170c, 0x80000000 \| bar->bar2->node->offset >> 4"),
    ("NV_PBUS_HOST_MEM_BAR1_MODE_DMAOBJ", 0x80000000, "nvkm/subdev/bar/nv50.c", r"0x001708, 0x80000000"),
    ("NV_PBUS_HOST_MEM_BAR1_INST__SHR", 4, "nvkm/subdev/bar/nv50.c", r"bar1->node->offset >> 4"),
    ("NV_PBUS_HWUNITS_0", 0x1540, "nvkm/subdev/fb/ramnv50.c", r"nvkm_rd32\(device, 0x001540\) & 0x00ff0000"),
    ("NV_PBUS_HWUNITS_0_PART_MASK__MASK", 0x00ff0000, "nvkm/subdev/fb/ramnv50.c", r"0x001540\) & 0x00ff0000\) >> 16"),
    ("NV_PFIFO_FLUSH_FLUSH_CTRL", 0x70000, "nvkm/subdev/bar/g84.c", r"nvkm_wr32\(device, 0x070000, 0x00000001\)"),
    ("NV_PFIFO_FLUSH_FLUSH_CTRL_BUSY", 0x2, "nvkm/subdev/bar/g84.c", r"0x070000\) & 0x00000002"),
    ("NV_PFIFO_CHAN_TABLE(1)", 0x2604, "nvkm/engine/fifo/nv50.c", r"0x002600 \+ \(chan->id \* 4\)"),
    ("NV_PFIFO_CHAN_TABLE_ENABLE", 0x80000000, "nvkm/engine/fifo/nv50.c", r"0x002600 \+ \(chan->id \* 4\), 0x80000000, 0x80000000"),
    ("NV_PFIFO_CACHE1_PLAYLIST", 0x32f4, "nvkm/engine/fifo/nv50.c", r"nvkm_wr32\(device, 0x0032f4, addr >> 12\)"),
    ("NV_PFIFO_CACHE1_PLAYLIST_ADDRESS__SHR", 12, "nvkm/engine/fifo/nv50.c", r"0x0032f4, addr >> 12"),
    ("NV_PFIFO_CACHE1_PLAYLIST_LEN", 0x32ec, "nvkm/engine/fifo/nv50.c", r"nvkm_wr32\(device, 0x0032ec, count\)"),
    ("NV_USER_DMA(0)", 0xc00000, "nvkm/engine/fifo/nv50.c", r"\.base = 0xc00000"),
    ("NV_USER_DMA__ESIZE", 0x2000, "nvkm/engine/fifo/nv50.c", r"\.size = 0x002000"),
    ("NV_USER_DMA_IB_PUT(0)", 0xc0008c, "nvif/chan506f.c", r"nvif_wr32\(&chan->userd, 0x8c, chan->gpfifo.cur\)"),
    ("NV_USER_DMA_IB_GET(0)", 0xc00088, "nvif/chan506f.c", r"nvif_rd32\(&chan->userd, 0x88\)"),
    ("NV_IB_ENTRY_NON_MAIN", 1 << 41, "nvif/chan506f.c", r"\(main \? 0 : BIT\(9\)\)"),
    ("NV_IB_ENTRY_SIZE__SHIFT", 42, "nvif/chan506f.c", r"\(size >> 2\) << 10"),
    ("NV_PGRAPH_INTR", 0x400100, "nvkm/engine/gr/nv50.c", r"u32 stat = nvkm_rd32\(device, 0x400100\)"),
    ("NV_PGRAPH_TRAP", 0x400108, "nvkm/engine/gr/nv50.c", r"u32 status = nvkm_rd32\(device, 0x400108\)"),
    ("NV_PGRAPH_INTR_EN", 0x40013c, "nvkm/engine/gr/nv50.c", r"nvkm_wr32\(device, 0x40013c, 0xffffffff\)"),
    ("NV_PGRAPH_CTXCTL_CUR", 0x40032c, "nvkm/engine/gr/nv50.c", r"nvkm_rd32\(device, 0x40032c\) & 0x0fffffff"),
    ("NV_PGRAPH_CTXCTL_NEXT", 0x400330, "nvkm/engine/gr/nv50.c", r"nvkm_wr32\(device, 0x400330, 0x00000000\)"),
    ("NV_PGRAPH_TRAPPED_ADDR", 0x400704, "nvkm/engine/gr/nv50.c", r"u32 addr = nvkm_rd32\(device, 0x400704\)"),
    ("NV_PGRAPH_TRAPPED_DATA_LOW", 0x400708, "nvkm/engine/gr/nv50.c", r"u32 data = nvkm_rd32\(device, 0x400708\)"),
    ("NV_PGRAPH_STATUS", 0x400700, "nvkm/engine/gr/g84.c", r"tmp = nvkm_rd32\(device, 0x400700\)"),
    ("NV_PGRAPH_CTXCTL_INDEX", 0x400324, "nvkm/engine/gr/ctxnv50.c", r"nvkm_wr32\(device, 0x400324, 0\)"),
    ("NV_PGRAPH_CTXCTL_DATA", 0x400328, "nvkm/engine/gr/ctxnv50.c", r"nvkm_wr32\(device, 0x400328, ctxprog\[i\]\)"),
    ("NV_PFB_CFG0", 0x100200, "nvkm/subdev/fb/ramnv50.c", r"\(nvkm_rd32\(device, 0x100200\) & 0x4\) \? 2 : 1"),
    ("NV_PFB_CFG0_RANKS__MASK", 0x4, "nvkm/subdev/fb/ramnv50.c", r"0x100200\) & 0x4\) \? 2 : 1"),
    ("NV_PFB_MEM_AMOUNT", 0x10020c, "nvkm/subdev/fb/ramnv50.c", r"u64 size = nvkm_rd32\(device, 0x10020c\)"),
    ("NV_PFB_MMU_VM_FAULT", 0x100c90, "nvkm/subdev/fb/nv50.c", r"idx = nvkm_rd32\(device, 0x100c90\)"),
    ("NV_PFB_MMU_VM_FAULT_DATA", 0x100c94, "nvkm/subdev/fb/nv50.c", r"trap\[i\] = nvkm_rd32\(device, 0x100c94\)"),
    ("NV_PFB_MMU_VM_FAULT_INDEX__SHIFT", 24, "nvkm/subdev/fb/nv50.c", r"0x100c90, idx \| i << 24"),
    ("NV_PFB_MMU_VM_FAULT_PENDING", 0x80000000, "nvkm/subdev/fb/nv50.c", r"if \(!\(idx & 0x80000000\)\)"),
    ("NV_PTIMER_INTR", 0x9100, "nvkm/subdev/timer/regsnv04.h", r"NV04_PTIMER_INTR_0\s+0x009100"),
    ("NV_PTIMER_INTR_EN", 0x9140, "nvkm/subdev/timer/regsnv04.h", r"NV04_PTIMER_INTR_EN_0\s+0x009140"),
    ("NV_PTIMER_TIME_LOW", 0x9400, "nvkm/subdev/timer/regsnv04.h", r"NV04_PTIMER_TIME_0\s+0x009400"),
    ("NV_PTIMER_TIME_HIGH", 0x9410, "nvkm/subdev/timer/regsnv04.h", r"NV04_PTIMER_TIME_1\s+0x009410"),
    ("NV_PDISPLAY_INTR_0", 0x610020, "nvkm/engine/disp/nv50.c", r"nvkm_wr32\(device, 0x610020, 0x00000001 << index\)"),
    ("NV_PDISPLAY_INTR_EN_0", 0x610028, "nvkm/engine/disp/nv50.c", r"nvkm_mask\(device, 0x610028, 0x00000001 << index"),
    ("NV_PDISPLAY_INTR_EN_1", 0x61002c, "nvkm/engine/disp/nv50.c", r"nvkm_mask\(device, 0x61002c, \(4 << head->id\)"),
    ("NV_PDISPLAY_INTR_EN_1_VBLANK_HEAD_0", 0x4, "nvkm/engine/disp/nv50.c", r"0x61002c, \(4 << head->id\)"),
    ("NV_G80_PDE_PT_TYPE_64K", 0x1, "nvkm/subdev/mmu/vmmnv50.c", r"case 16: data = 0x00000001; break;"),
    ("NV_G80_PDE_PT_TYPE_4K", 0x3, "nvkm/subdev/mmu/vmmnv50.c", r"case 12: data = 0x00000003;"),
    ("NV_G80_PDE_PT_SIZE_128M", 0x20, "nvkm/subdev/mmu/vmmnv50.c", r"case 0x040000: data \|= 0x00000020; break;"),
    ("NV_G80_PDE_TARGET_SYSRAM", 0x8, "nvkm/subdev/mmu/vmmnv50.c", r"NVKM_MEM_TARGET_HOST: data \|= 0x00000008; break;"),
    ("NV_G80_PTE_PRESENT", 0x1, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= BIT\(0\); /\* Valid. \*/"),
    ("NV_G80_PTE_READ_ONLY", 0x8, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)ro << 3;"),
    ("NV_G80_PTE_TARGET__SHIFT", 4, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)aper << 4;"),
    ("NV_G80_PTE_SUPERVISOR_ONLY", 0x40, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)priv << 6;"),
    ("NV_G80_PTE_CONTIG_BLOCK_LOG2__SHIFT", 7, "nvkm/subdev/mmu/vmmnv50.c", r"data  = next \| \(log2blk << 7\);"),
    ("NV_G80_PTE_STORAGE_TYPE__SHIFT", 40, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)kind << 40;"),
    ("NV_G80_PTE_COMPRESSION__SHIFT", 47, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)comp << 47;"),
    ("NV_G80_PTE_TAG__SHIFT", 49, "nvkm/subdev/mmu/vmmnv50.c", r"map->type \|= \(u64\)tags << 49;"),
    ("NV50_2D_CLASS", 0x502d, "include/nvif/class.h", r"#define NV50_TWOD\s+0x0000502d"),
    ("NV50_M2MF_CLASS", 0x5039, "include/nvif/class.h", r"#define NV50_MEMORY_TO_MEMORY_FORMAT\s+0x00005039"),
    ("NV50_3D_CLASS", 0x8297, "include/nvif/class.h", r"#define G82_TESLA\s+0x00008297"),
]

# G92 uses the G84 GR engine, whose class list has G82_TESLA (0x8297).
NOUVEAU_STRUCTURE = [
    ("nvkm/engine/device/base.c", r"nv92_chipset = \{(?:(?!\n\};).)*\.gr\s*= \{ 0x00000001, g84_gr_new \}"),
    ("nvkm/engine/gr/g84.c", r"g84_gr = \{[^;]*\{ -1, -1, G82_TESLA, &nv50_gr_object \}"),
    ("nvkm/engine/gr/g84.c", r"g84_gr = \{[^;]*\{ -1, -1, NV50_TWOD, &nv50_gr_object \}"),
    ("nvkm/engine/gr/g84.c", r"g84_gr = \{[^;]*\{ -1, -1, NV50_MEMORY_TO_MEMORY_FORMAT, &nv50_gr_object \}"),
]


def eval_macro(ours, expr):
    total = 0
    for part in expr.split("|"):
        m = re.match(r"^([A-Za-z0-9_]+)(?:\((\d+)\))?$", part.strip())
        if not m or m.group(1) not in ours:
            return None
        v = ours[m.group(1)]
        if isinstance(v, tuple):
            if m.group(2) is None:
                return None
            i = int(m.group(2))
            v = v[1] + sum(s * i for s in v[2])
        total |= v
    return total


def check_nouveau():
    print("== nouveau: constants against the nouveau code that uses them")
    ours = {}
    for h in ["nv50_defs.h", "nv50_regs.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h"]:
        ours.update(macros(HW / h))
    cache = {}
    n = 0
    for expr, want, rel, pat in NOUVEAU_FACTS:
        if rel not in cache:
            cache[rel] = (NOUVEAU / rel).read_text(errors="replace")
        if not re.search(pat, cache[rel]):
            fail("nouveau", f"{rel}: pattern {pat!r} not found (citation for {expr} is stale)")
            continue
        got = eval_macro(ours, expr)
        if got != want:
            fail("nouveau", f"{expr} = {got if got is None else hex(got)}, nouveau {rel} uses {want:#x}")
            continue
        n += 1
    for rel, pat in NOUVEAU_STRUCTURE:
        if rel not in cache:
            cache[rel] = (NOUVEAU / rel).read_text(errors="replace")
        if not re.search(pat, cache[rel], re.S):
            fail("nouveau", f"{rel}: {pat!r} not found")
        else:
            n += 1
    print(f"  {n}/{len(NOUVEAU_FACTS) + len(NOUVEAU_STRUCTURE)} facts agree with nouveau")


# ---------------------------------------------------------------- 4. librnn oracle


RAW_DEF = re.compile(r"^#define\s+([A-Za-z_][A-Za-z0-9_]*)(\([^)]*\))?\s+(\S.*?)\s*(/\*.*\*/)?\s*$")


def norm_value(v):
    v = re.sub(r"\s+", "", v)
    return re.sub(r"(0x[0-9a-fA-F]+)(?:ULL|UL|U)\b", r"\1", v)


def build_rnnwalk(d):
    lib = ENVY / "build"
    try:
        xml = subprocess.run(["pkg-config", "--libs", "libxml-2.0"], capture_output=True, text=True).stdout.split()
    except OSError:
        xml = []
    exe = Path(d) / "rnnwalk"
    cmd = (["cc", "-std=gnu11", "-O1", "-Wall", "-Wno-pointer-sign", f"-I{ENVY / 'include'}",
            str(ROOT / "tools" / "gen" / "rnnwalk.c"), str(lib / "rnn" / "librnn.a")]
           + (xml or ["-lxml2"]) + [str(lib / "util" / "libenvyutil.a"), "-o", str(exe)])
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        fail("oracle", f"building tools/gen/rnnwalk.c failed: {r.stderr.strip()[:400]}")
        return None
    return exe


def check_oracle():
    """Full-set equality: every macro the librnn walk says should exist, with
    its value, against every macro in the five generated headers."""
    import tempfile
    print("== oracle: full macro set against envytools librnn (tools/gen/rnnwalk.c)")
    db = gen_regs.Database(SNAP)
    for f in gen_regs.ROOT_FILES:
        gen_regs.parse_file(db, f)
    chip = ["-v", "chipset", gen_regs.CHIPSET]
    for vs, vv in sorted(gen_regs.EXTRA_SELECT.items()):
        chip += ["-v", vs, vv]
    runs = [["-p", "NV"] + chip + ["-K", f"CHIPSET_{gen_regs.CHIPSET}", "chipset", gen_regs.CHIPSET,
                                   "-d", "NV_MMIO"] + [a for p in gen_regs.MMIO_SELECT for a in ("-s", p)]]
    for co in gen_regs.CLASS_OUTPUTS:
        runs.append(["-p", co["prefix"]] + chip + ["-v", "obj-class", co["class"],
                     "-K", "CLASS", "obj-class", co["class"], "-d", "SUBCHAN"])
    sa = ["-p", "NV"] + chip
    for name in gen_regs.DEFS_STANDALONE:
        sa += ["-d" if name in db.domains else "-b" if name in db.bitsets else "-e", name]
    runs.append(sa)
    dup_bases = [f"_{reg}_{bf}" for reg, bf in gen_regs.KNOWN_DUP_BITFIELDS]
    oracle, dups = {}, 0
    with tempfile.TemporaryDirectory() as d:
        exe = build_rnnwalk(d)
        if exe is None:
            return
        env = dict(os.environ, RNN_PATH=str(SNAP))
        for args in runs:
            r = subprocess.run([str(exe)] + args + gen_regs.ROOT_FILES, capture_output=True, text=True, env=env)
            if r.returncode != 0 or r.stderr.strip():
                fail("oracle", f"rnnwalk {' '.join(args[:6])}...: rc {r.returncode}: {r.stderr.strip()[:300]}")
                continue
            for ln in r.stdout.splitlines():
                m = re.match(r"^(\S+?)(\([^)]*\))? (.*)$", ln)
                key, val = m.group(1) + (m.group(2) or ""), norm_value(m.group(3))
                if key in oracle and oracle[key] != val:
                    if any(b + "_" in key or key.endswith(b + "__MASK") or key.endswith(b + "__SHIFT")
                           for b in dup_bases):
                        dups += 1      # rnndb names two fields alike; first definition wins
                    else:
                        fail("oracle", f"oracle defines {key} twice: {oracle[key]} and {val}")
                    continue
                oracle[key] = val
    ours = {}
    for h in ["nv50_defs.h", "nv50_regs.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h"]:
        for ln in (HW / h).read_text().splitlines():
            m = RAW_DEF.match(ln)
            if m:
                key = m.group(1) + (m.group(2) or "")
                if key in ours:
                    fail("oracle", f"{h}: {key} defined twice")
                ours[key] = norm_value(m.group(3))
    missing = sorted(k for k in oracle if k not in ours)
    extra = sorted(k for k in ours if k not in oracle)
    diff = sorted(k for k in oracle if k in ours and oracle[k] != ours[k])
    for k in missing[:20]:
        fail("oracle", f"librnn has {k} = {oracle[k]}, our headers do not")
    for k in extra[:20]:
        fail("oracle", f"our headers have {k} = {ours[k]}, librnn does not")
    for k in diff[:20]:
        fail("oracle", f"{k}: librnn {oracle[k]}, ours {ours[k]}")
    print(f"  {len(oracle)} macros from librnn, {len(ours)} in our headers: {len(missing)} missing, "
          f"{len(extra)} extra, {len(diff)} value mismatches "
          f"({dups} later duplicates of KNOWN_DUP_BITFIELDS fields not emitted, as documented)")


# ---------------------------------------------------------------- 5. lookup

LOOKUP = ENVY / "build" / "rnn" / "lookup"
MMIO_ROOT = {
    "PMC": "bus/pmc.xml", "PBUS": "bus/pbus.xml", "PPEEPHOLE": "bus/pbus.xml",
    "PTIMER": "bus/ptimer.xml", "PFIFO": "fifo/g80_pfifo.xml", "PFIFO_FLUSH": "fifo/g80_pfifo.xml",
    "USER_DMA": "fifo/g80_pfifo.xml", "PFB": "memory/g80_pfb.xml",
    "PGRAPH": "graph/g80_pgraph/pgraph.xml", "PDISPLAY": "display/g80_pdisplay.xml",
}
# nv_m2mf.xml uses types (block_dimensions, inv_memory_layout) from
# nv_defs.xml without importing it; envytools resolves them through
# root.xml, so the M2MF methods are looked up in the full database.
CLASS_ROOT = {"nv50_2d.h": ("graph/g80_2d.xml", "G80_2D"),
              "nv50_3d.h": ("graph/g80_3d.xml", "G84_3D"),
              "nv50_m2mf.h": ("root.xml", "G80_M2MF")}
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def run_lookup(args):
    env = dict(os.environ)
    env["RNN_PATH"] = f"{ENVY / 'rnndb'}:{ENVY / 'build' / 'rnndb-generated'}"
    r = subprocess.run([str(LOOKUP), "-c"] + args, capture_output=True, text=True, env=env)
    return ANSI.sub("", r.stdout).strip(), r.returncode


def split_items(s):
    """'{ A = 1 | B = { X = 2 } | C }' -> ['A = 1', 'B = { X = 2 }', 'C']"""
    s = s.strip()
    if not (s.startswith("{") and s.endswith("}")):
        return None
    s = s[1:-1]
    items, depth, cur = [], 0, ""
    for ch in s:
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        if ch == "|" and depth == 0:
            items.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        items.append(cur.strip())
    return items


def expected_name(path, idx):
    out, k = [], 0
    for name, indexed in path:
        if indexed:
            i = idx[k]
            k += 1
            out.append(f"{name}[{'0' if i == 0 else hex(i)}]")
        else:
            out.append(name)
    return ".".join(out)


def check_lookup():
    from concurrent.futures import ThreadPoolExecutor
    print("== lookup: offsets and bitfields against envytools build/rnn/lookup -a G92")
    if not LOOKUP.is_file():
        fail("lookup", f"{LOOKUP} not built")
        return
    _, outs = gen_regs.generate(SNAP, None, write=False)
    jobs = []   # (description, args, checker)
    names_at = {}   # (header, address) -> every name our header gives that address
    for hname in ["nv50_regs.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h", "nv50_defs.h"]:
        for e in outs[hname].manifest:
            if e["kind"] != "reg" or any(n is None for n, _ in e["path"]):
                continue
            combos = [[]]
            for n in e["lens"]:
                combos = [c + [i] for c in combos for i in range(n)]
            for c in combos:
                a = e["offset"] + sum(i * st for i, st in zip(c, e["strides"]))
                nm = expected_name(e["path"], c)
                names_at.setdefault((hname, a), set()).add(nm)
                for b in range(4, e["width"] // 8, 4):      # lookup names upper words "+0x4"
                    names_at.setdefault((hname, a + b), set()).add(f"{nm}+{b:#x}")
    for hname in ["nv50_regs.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h", "nv50_defs.h"]:
        hdr = macros(HW / hname)
        for e in outs[hname].manifest:
            if any(n is None for n, _ in e["path"]):
                continue
            if hname == "nv50_regs.h":
                base = ["-f", MMIO_ROOT[e["path"][0][0]], "-a", "G92"]
            elif hname == "nv50_defs.h":
                names = "_".join(n for n, _ in e["path"])
                dom = e["fullname"][: len(e["fullname"]) - len(names) - 1]
                base = ["-f", e["file"], "-a", "G92", "-d", dom]
            else:
                f, cls = CLASS_ROOT[hname]
                base = ["-f", f, "-a", "G92", "-d", "SUBCHAN"]
            extra = ["-v", "obj-class", CLASS_ROOT[hname][1]] if hname in CLASS_ROOT else []
            for vs, vv in sorted(gen_regs.EXTRA_SELECT.items()):
                extra += ["-v", vs, vv]
            extra = ["--"] + extra if extra else []
            idx = [n - 1 for n in e["lens"]]
            addr = e["offset"] + sum(i * s for i, s in zip(idx, e["strides"]))
            # the header must say what the manifest says
            hv = hdr.get(e["macro"])
            hv_addr = hv if not isinstance(hv, tuple) else hv[1] + sum(i * s for i, s in zip(idx, hv[2]))
            if hv_addr != addr:
                fail("lookup", f"{hname}: {e['macro']} in the header is {hv}, generator says {addr:#x}")
                continue
            if e["kind"] != "reg":
                continue     # containers: covered through their registers
            want = expected_name(e["path"], idx)
            others = names_at.get((hname, addr), set()) - {want}
            jobs.append((f"{e['macro']} @ {addr:#x}", base + extra + [f"{addr:x}"], ("reg", want, others)))
            ones = (1 << e["width"]) - 1
            jobs.append((f"{e['macro']} @ {addr:#x} = {ones:#x}", base + extra + [f"{addr:x}", f"{ones:x}"],
                         ("full", want, others,
                          {f["name"] for f in e["fields"]} | set(e.get("ref", ("", []))[1]))))
            for fld in e["fields"]:
                if fld["kind"] in ("bitset", "inline_bitset"):
                    continue
                mask = (1 << (fld["high"] + 1)) - (1 << fld["low"])
                jobs.append((f"{fld['macro']} @ {addr:#x} = {mask:#x}",
                             base + extra + [f"{addr:x}", f"{mask:x}"], ("field", want, others, fld["name"])))

    def run(job):
        return job, run_lookup(job[1])

    nreg = nfld = nfull = 0
    overlaps = []
    with ThreadPoolExecutor(max_workers=4) as ex:
        for (desc, args, chk), (out, rc) in ex.map(run, jobs):
            name, _, decoded = out.partition(" => ")
            name = name.strip()
            if rc == 0 and name != chk[1] and name in chk[2]:
                # rnndb itself defines two registers at this address for G92
                # and lookup reports the first; our header has both.
                if chk[0] == "reg":
                    overlaps.append(f"{chk[1]} also {name}")
                continue
            if rc != 0 or name != chk[1]:
                fail("lookup", f"{desc}: lookup says {out!r}, expected {chk[1]}")
                continue
            if chk[0] == "reg":
                nreg += 1
                continue
            items = split_items(decoded)
            if chk[0] == "full":
                # completeness: every field lookup knows is in our header
                names = {it.split(" = ")[0] for it in (items or []) if not re.match(r"^0x[0-9a-f]+$", it)}
                missing = names - chk[3]
                if missing:
                    fail("lookup", f"{desc}: lookup decodes fields {sorted(missing)} that our header lacks")
                else:
                    nfull += 1
                continue
            ok = items is not None and any(it == chk[3] or it.startswith(chk[3] + " = ") for it in items)
            stray = [it for it in (items or []) if re.match(r"^0x[0-9a-f]+$", it)]
            if not ok or stray:
                fail("lookup", f"{desc}: decodes as {decoded!r}")
                continue
            nfld += 1
    print(f"  {nreg} registers/methods and {nfld} bitfields decoded by lookup exactly as generated")
    print(f"  {nfull} registers decoded with all bits set name no field missing from our header")
    print(f"  {len(overlaps)} addresses where rnndb overlaps two registers for this variant "
          f"(lookup names the first; both are in our header, unchanged from rnndb):")
    for o in sorted(set(re.sub(r"\[0x[0-9a-f]+\]|\[0\]", "[i]", x) for x in overlaps)):
        print(f"    {o}")


# ---------------------------------------------------------------- 6. extra


def check_extra():
    print("== extra: nv50_regs_extra.h against rnndb nv_mmio.xml (via lookup)")
    ex = macros(HW / "nv50_regs_extra.h")
    n = 0
    for macro, want_name in [("NV_PROM", "PROM"), ("NV_PMEM", "PMEM")]:
        base, length = ex[macro], ex[macro + "__LEN"]
        for off in (base, base + length - 1):
            out, rc = run_lookup(["-f", "nv_mmio.xml", "-a", "G92", f"{off:x}"])
            want = f"{want_name}[{'0' if off == base else hex(off - base)}]"
            if out.split(" => ")[0] != want:
                fail("extra", f"{macro}: lookup {off:#x} says {out!r}, expected {want}")
            else:
                n += 1
        out, rc = run_lookup(["-f", "nv_mmio.xml", "-a", "G92", f"{base + length:x}"])
        if out.startswith(want_name):
            fail("extra", f"{macro}__LEN too short: lookup {base + length:#x} is {out!r}")
        else:
            n += 1
    print(f"  {n} window boundary lookups agree")


# ---------------------------------------------------------------- 7. compilers


def check_compile():
    """CLAUDE.md rule 2: the headers must build with Open Watcom (16- and
    32-bit) and MinGW as well as GCC. Skipped for a compiler not installed."""
    import shutil
    import tempfile
    print("== compile: generated headers with Open Watcom and MinGW")
    src = "".join(f'#include "hw/{h}"\n' for h in
                  ["nv50_defs.h", "nv50_regs.h", "nv50_regs_extra.h", "nv50_2d.h", "nv50_3d.h", "nv50_m2mf.h"])
    src += "#include \"nv50_classes.h\"\n"
    src += ("unsigned long f(int i) { return NV_PFIFO_CHAN_TABLE(i) + NV50_3D_RT_FORMAT(i) + NV_PMEM "
            "+ NV50_FENCE_QUERY_GET; }\n")
    watcom = os.environ.get("WATCOM", "/opt/watcom")
    wbin = Path(watcom) / "binl64"
    env = dict(os.environ, WATCOM=watcom, INCLUDE=str(Path(watcom) / "h"),
               PATH=f"{wbin}:{os.environ.get('PATH', '')}")
    inc = [str(ROOT / "core" / "include"), str(ROOT / "core"), str(ROOT / "pushbuf")]
    n = 0
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "hdrs.c"
        c.write_text(src)
        cmds = []
        if (wbin / "wcc").exists():
            cmds.append(["wcc", "-q", "-ml", "-w4", "-we", "-za99"] + [f"-i={i}" for i in inc] + [f"-fo={d}/a.obj", str(c)])
        if (wbin / "wcc386").exists():
            cmds.append(["wcc386", "-q", "-w4", "-we", "-za99"] + [f"-i={i}" for i in inc] + [f"-fo={d}/b.obj", str(c)])
        if shutil.which("i686-w64-mingw32-gcc"):
            cmds.append(["i686-w64-mingw32-gcc", "-std=c99", "-Wall", "-Wextra", "-Werror", "-c"]
                        + [f"-I{i}" for i in inc] + ["-o", f"{d}/c.o", str(c)])
        for cmd in cmds:
            r = subprocess.run(cmd, capture_output=True, text=True, env=env, cwd=d)
            if r.returncode != 0:
                fail("compile", f"{cmd[0]}: {(r.stdout + r.stderr).strip()[:400]}")
            else:
                n += 1
    print(f"  {n} of {len(cmds)} available compilers accept every generated header")


def main():
    check_snapshot()
    check_mesa()
    check_nouveau()
    check_oracle()
    check_lookup()
    check_extra()
    check_compile()
    if failures:
        print(f"gen-check: {len(failures)} failure(s)")
        return 1
    print("gen-check: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
