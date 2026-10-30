#!/usr/bin/env python3
"""ddi_layout.py - compare the hal32/ddi headers with reference DDI headers.

Part of nvlegacy (MIT licence).

Nothing is executed on Windows: every number (sizeof, offsetof, constant,
GUID part) is turned into an absolute assembler symbol at compile time
(`.set nvk_N, value` via an "i" asm operand) and read back with nm.

The list of what to compare is taken from our own headers (every struct
member and every constant they declare) plus the extra public names in
ddi_extra.txt; each reference translation unit tries all of them, and the
items a reference does not have are dropped iteratively (compile errors are
mapped back to generated lines). Alternative names per reference come from
ddi_extra.txt as well.

Usage:
  ddi_layout.py check  --ref REFROOT --out OUTDIR   compare, write report
  ddi_layout.py layout --out FILE                   regenerate tests/layout.c

Exit status of `check` is non-zero if a difference is found that is not
listed in ddi_known_diffs.txt, or a reference fails to compile at all.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent          # hal32/ddi/tests
DDI = HERE.parent                               # hal32/ddi
CC = os.environ.get("MINGW_CC", "i686-w64-mingw32-gcc")
NM = os.environ.get("MINGW_NM", "i686-w64-mingw32-nm")
OBJDUMP = os.environ.get("MINGW_OBJDUMP", "i686-w64-mingw32-objdump")
RS2C = DDI.parent.parent / "tools" / "gen" / "rs2c.py"
OUR_HEADERS = ["ddhandoff9x.h", "ddrawi9x.h", "d3dlegacy9x.h", "d3dhal9x.h"]

# --------------------------------------------------------------------------
# Reference translation units. 'shim' maps an include name to a file under
# the reference root; the checker writes one-line wrapper headers for them
# into OUTDIR, so nothing from the references is copied into the tree.
# --------------------------------------------------------------------------
REFS = {
    "wine": dict(
        desc="Wine include/ddrawi.h, d3dhal.h, ddraw.h (DX7 DDI, LGPL)",
        shim={"ddraw.h": "wine/include/ddraw.h",
              "ddrawi.h": "wine/include/ddrawi.h",
              "d3dhal.h": "wine/include/d3dhal.h"},
        prelude=["#define DECL_WINELIB_TYPE_AW(t) typedef t##A t;"],
        inc=["windows.h", "ddraw.h", "@GUID", "ddrawi.h", "d3dhal.h"]),
    "mingw": dict(
        desc="MinGW-w64 <ddrawi.h>, <d3dhal.h> (Wine-derived, what vmhal9x builds with)",
        inc=["windows.h", "ddraw.h", "@GUID", "ddrawi.h", "d3dhal.h", "dciddi.h"]),
    "ros7": dict(
        desc="ReactOS psdk/ddrawi.h (+dvp, ddkernel, dmemmgr) and ddk/d3dhal.h, WIN95, DX7 part",
        shim={"ddrawi.h": "reactos/sdk/include/psdk/ddrawi.h",
              "dvp.h": "reactos/sdk/include/psdk/dvp.h",
              "ddkernel.h": "reactos/sdk/include/psdk/ddkernel.h",
              "dmemmgr.h": "reactos/sdk/include/psdk/dmemmgr.h",
              "ros_d3dhal.h": "reactos/sdk/include/ddk/d3dhal.h"},
        defs=["WIN95"],
        inc=["windows.h", "ddraw.h", "@GUID", "ddrawi.h", "ros_d3dhal.h"]),
    "ros9": dict(
        desc="ReactOS ddk/d3dhal.h, DIRECT3D_VERSION 0x900 part (DX7 types borrowed from d3dlegacy9x.h)",
        shim={"ros_d3dhal.h": "reactos/sdk/include/ddk/d3dhal.h"},
        own_shim=["d3dtypes.h", "d3dcaps.h", "d3d.h"],
        defs=["NV_DDI_REFCHECK", "DIRECT3D_VERSION=0x0900", "__WINE_D3D8CAPS_H"],
        # the DX7 types come from our own d3dlegacy9x.h here; comparing them
        # would compare the header with itself
        skip_origin=["d3dlegacy9x.h"],
        inc=["windows.h", "ddraw.h", "ros_d3dhal.h"]),
    "vmh": dict(
        desc="vmhal9x ddrawi_ddk.h + d3dhal_ddk.h on MinGW <ddrawi.h> (MS DDK derived, works on real 9x)",
        shim={"vmh_ddrawi_ddk.h": "vmhal9x/ddrawi_ddk.h",
              "vmh_d3dhal_ddk.h": "vmhal9x/d3dhal_ddk.h"},
        defs=["DIRECT3D_VERSION=0x0900"],   # enables its DX9 D3DDP2OP_* block
        inc=["windows.h", "ddraw.h", "@GUID", "ddrawi.h", "vmh_ddrawi_ddk.h",
             "vmh_d3dhal_ddk.h", "d3d8caps.h"]),
    "vmd": dict(
        desc="vmdisp9x ddk/ddrawi.h (16-bit driver's DDK copy, compiled 32-bit with a prelude)",
        shim={"vmd_ddrawi.h": "vmdisp9x/ddk/ddrawi.h"},
        nowindows=True,
        prelude=[
            "typedef unsigned long DWORD; typedef unsigned short WORD; typedef unsigned char BYTE;",
            "typedef long LONG; typedef LONG *LPLONG; typedef int BOOL; typedef DWORD *LPDWORD;",
            "typedef WORD *LPWORD; typedef void *LPVOID; typedef void VOID; typedef unsigned int UINT;",
            "typedef WORD HINSTANCE; typedef BYTE *LPBYTE;",
            "typedef struct { LONG left, top, right, bottom; } RECT;",
            "typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY, *LPPALETTEENTRY;",
            "#define __far", "#define __loadds", "#define __export", "#define FAR",
            "#define WINAPI __attribute__((stdcall))", "#define PASCAL WINAPI",
            "#define CALLBACK WINAPI"],
        cflags=["-w"],
        type_suffix="_t",
        inc=["vmd_ddrawi.h"]),
    "rosdd": dict(
        desc="ReactOS psdk/ddraw.h (cross-check of MinGW's public ddraw.h)",
        shim={"ddraw.h": "reactos/sdk/include/psdk/ddraw.h"},
        inc=["windows.h", "ddraw.h"]),
    "winrs": dict(
        desc="windows-rs 0.58.0 bindings (WDK/SDK d3dhal.h, ddrawi.h, ddraw.h, d3d9 via win32metadata), "
             "translated to C by tools/gen/rs2c.py",
        gen=("windows-rs/crates/libs/windows/src/Windows",
             ["Wdk/Graphics/Direct3D/mod.rs", "Win32/Graphics/DirectDraw/mod.rs",
              "Win32/Graphics/Direct3D/mod.rs", "Win32/Graphics/Direct3D9/mod.rs"],
             "winrs_from_rs.h"),
        # windows-rs folds bit-fields into one '_bitfield' member, so the
        # positional bit-field test of DD_MULTISAMPLEQUALITYLEVELSDATA does
        # not apply (its size and QualityLevels offset are still compared).
        no_msq=True,
        inc=["windows.h", "@GUID", "winrs_from_rs.h"]),
    "dx7": dict(
        desc="MinGW <d3dtypes.h>, <d3dcaps.h> (public DX7 values)",
        inc=["windows.h", "ddraw.h", "d3dtypes.h", "d3dcaps.h"]),
    "dx8": dict(
        desc="MinGW <d3d8types.h>, <d3d8caps.h> (public DX8 values)",
        inc=["windows.h", "d3d8types.h", "d3d8caps.h"]),
    "wine9": dict(
        desc="Wine include/d3d9types.h, d3d9caps.h, d3d8caps.h (cross-check of MinGW's)",
        shim={"w_d3d9types.h": "wine/include/d3d9types.h",
              "w_d3d9caps.h": "wine/include/d3d9caps.h",
              "w_d3d8caps.h": "wine/include/d3d8caps.h"},
        inc=["windows.h", "w_d3d9types.h", "w_d3d9caps.h", "w_d3d8caps.h"]),
    "ros9t": dict(
        desc="ReactOS psdk/d3d9types.h, d3d9caps.h (cross-check of MinGW's)",
        shim={"r_d3d9types.h": "reactos/sdk/include/psdk/d3d9types.h",
              "r_d3d9caps.h": "reactos/sdk/include/psdk/d3d9caps.h"},
        inc=["windows.h", "r_d3d9types.h", "r_d3d9caps.h"]),
}


# --------------------------------------------------------------------------
# Item extraction from our headers
# --------------------------------------------------------------------------
def strip_comments(text):
    return re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)


def parse_structs(text):
    """Return [(typename, [field, ...])] for every typedef struct in text."""
    out = []
    lines = strip_comments(text).split("\n")
    i = 0
    while i < len(lines):
        m = re.match(r"\s*typedef\s+(struct|union)\s+(\w+)\s*\{", lines[i])
        if not m:
            i += 1
            continue
        fields, stack = [], ["top"]
        i += 1
        while i < len(lines) and stack:
            ln = lines[i].strip()
            i += 1
            if not ln:
                continue
            if ln.endswith("{"):
                stack.append("anon" if "DDI_ANON" in ln else "named")
                continue
            if ln.startswith("}"):
                kind = stack.pop()
                if not stack:
                    tm = re.match(r"\}\s*(\w+)", ln)
                    if tm:
                        out.append((tm.group(1), fields))
                    break
                nm = re.match(r"\}\s*(\w+)", ln)
                if kind == "named" and nm and all(s != "named" for s in stack):
                    fields.append(nm.group(1))
                continue
            if any(s == "named" for s in stack[1:]):
                continue
            # one-line anonymous unions: DDI_ANON union { A a; B b; };
            if "{" in ln and "}" in ln:
                inner = ln[ln.index("{") + 1:ln.rindex("}")]
                for decl in inner.split(";"):
                    dm = re.match(r"\s*.+?\s+\**(\w+)\s*(\[.*\])?\s*$", decl)
                    if dm:
                        fields.append(dm.group(1))
                continue
            if ":" in ln:       # bit-field: no offsetof
                continue
            dm = re.match(r"(.+?)\s+([\w\s,\*\[\]]+);", ln)
            if not dm:
                continue
            for d in dm.group(2).split(","):
                nm = re.search(r"(\w+)\s*(\[[^\]]*\])?\s*$", d)
                if nm:
                    fields.append(nm.group(1))
    return out


def parse_constants(text):
    names = []
    t = strip_comments(text)
    for m in re.finditer(r"(?m)^\s*#\s*define\s+(\w+)\s+(\S.*)$", t):
        name = m.group(1)
        if name.startswith("NV_") or name.startswith("DDI_") or name.startswith("__"):
            continue
        if name.startswith("_D3DHAL"):
            continue
        names.append(name)
    for body in re.finditer(r"typedef\s+enum\s+\w+\s*\{(.*?)\}", t, flags=re.S):
        for em in re.finditer(r"(\w+)\s*=", body.group(1)):
            names.append(em.group(1))
    seen, out = set(), []
    for n in names:
        if n not in seen:
            seen.add(n)
            out.append(n)
    return out


def parse_guids(text):
    return re.findall(r"DEFINE_GUID\(\s*(\w+)", text)


def load_extra():
    """ddi_extra.txt: extra public items and per-reference alternative names.

    struct NAME [field ...]     extra struct (sizeof + listed fields)
    structfrom HEADER TYPE      extra struct, fields parsed from a MinGW header
    const NAME ...              extra constants
    constglob FILE PREFIX       all enumerators/macros PREFIX* in MinGW FILE
    alt KEY CAND1|CAND2|...     alternative spellings tried in references
    """
    structs, consts, alts = [], [], {}
    p = HERE / "ddi_extra.txt"
    for raw in p.read_text().splitlines():
        ln = raw.split("#", 1)[0].strip()
        if not ln:
            continue
        w = ln.split()
        if w[0] == "struct":
            structs.append((w[1], w[2:]))
        elif w[0] == "structfrom":
            for t, fields in parse_structs(mingw_header(w[1]).read_text()):
                if t == w[2]:
                    structs.append((t, fields))
                    break
            else:
                raise SystemExit("structfrom: %s not found in %s" % (w[2], w[1]))
        elif w[0] == "const":
            consts.extend(w[1:])
        elif w[0] == "constglob":
            text = strip_comments(mingw_header(w[1]).read_text())
            for m in re.finditer(r"\b(%s\w*)\s*=" % re.escape(w[2]), text):
                consts.append(m.group(1))
            for m in re.finditer(r"(?m)^\s*#\s*define\s+(%s\w*)\s+\S" % re.escape(w[2]), text):
                consts.append(m.group(1))
        elif w[0] == "alt":
            alts[w[1]] = w[2].split("|")
    return structs, consts, alts


def mingw_header(name):
    """Path of a MinGW system header, as the cross compiler resolves it."""
    r = subprocess.run([CC, "-M", "-x", "c", "-"], input="#include <%s>\n" % name,
                       capture_output=True, text=True, check=True)
    for tok in r.stdout.replace("\\\n", " ").split():
        if tok.endswith("/" + name):
            return Path(tok)
    raise SystemExit("cannot locate <%s>" % name)


ORIGIN = {}     # name declared in our headers -> header file


def collect_items():
    structs, consts, guids = [], [], []
    for h in OUR_HEADERS:
        text = (DDI / h).read_text()
        st, co = parse_structs(text), parse_constants(text)
        for t, _ in st:
            ORIGIN.setdefault(t, h)
        for c in co:
            ORIGIN.setdefault(c, h)
        structs += st
        consts += co
        guids += parse_guids(text)
    xs, xc, alts = load_extra()
    structs += xs
    seen, c2 = set(), []
    for c in consts + xc:
        if c not in seen and not c.endswith("_FORCE_DWORD"):
            seen.add(c)
            c2.append(c)
    items = []
    for t, fields in structs:
        items.append(("size", t, None))
        for f in fields:
            items.append(("off", t, f))
    for c in c2:
        items.append(("val", c, None))
    return items, guids, alts


def key_of(item):
    kind, a, b = item
    return {"size": "sizeof %s" % a, "off": "offsetof %s.%s" % (a, b),
            "val": "value %s" % a}[kind]


# --------------------------------------------------------------------------
# Generation and compilation
# --------------------------------------------------------------------------
GUID_OVERRIDE = r"""
#undef DEFINE_GUID
#define DEFINE_GUID(n,l,w1,w2,b1,b2,b3,b4,b5,b6,b7,b8) \
  __attribute__((used)) static void nvg_##n(void) { __asm__ volatile( \
  ".globl nvg_" #n "_0\n.set nvg_" #n "_0, %c0\n" \
  ".globl nvg_" #n "_1\n.set nvg_" #n "_1, %c1\n" \
  ".globl nvg_" #n "_2\n.set nvg_" #n "_2, %c2\n" \
  ".globl nvg_" #n "_3\n.set nvg_" #n "_3, %c3\n" \
  ".globl nvg_" #n "_4\n.set nvg_" #n "_4, %c4\n" \
  :: "i"((unsigned long)(l)), "i"((unsigned)(w1)), "i"((unsigned)(w2)), \
     "i"((unsigned long)(((unsigned long)(b1)<<24)|((unsigned long)(b2)<<16)|((unsigned long)(b3)<<8)|(b4))), \
     "i"((unsigned long)(((unsigned long)(b5)<<24)|((unsigned long)(b6)<<16)|((unsigned long)(b7)<<8)|(b8)))); }
"""


def expr_of(kind, t, f):
    if kind == "size":
        return "sizeof(%s)" % t
    if kind == "off":
        return "offsetof(%s, %s)" % (t, f)
    return "(long)(%s)" % t


def gen_tu(cfg, items, cand, outdir, ours):
    lines = ["/* generated by hal32/ddi/tests/ddi_layout.py */"]
    for p in cfg.get("prelude", []):
        lines.append(p)
    lines.append("#include <stddef.h>")
    if ours:
        lines += ["#include <windows.h>", "#include <ddraw.h>"] + GUID_OVERRIDE.split("\n") + \
            ['#include "dx9ddi.h"']
    else:
        for h in cfg["inc"]:
            if h == "@GUID":
                lines += GUID_OVERRIDE.split("\n")
            else:
                lines.append("#include <%s>" % h)
    lines.append("void nv_dump(void) {")
    linemap = {}
    for idx, it in enumerate(items):
        kind, t, f = it
        tn = cand.get(("T", t), t)
        fn = cand.get(("F", t, f), f) if f else None
        if kind == "val":
            tn = cand.get(("V", t), t)
        e = expr_of(kind, tn, fn)
        linemap[len(lines) + 1] = idx
        lines.append('  __asm__ volatile(".globl nvk_%d\\n.set nvk_%d, %%c0" :: "i"(%s));' % (idx, idx, e))
    lines.append("}")
    # bit-field check for DD_MULTISAMPLEQUALITYLEVELSDATA (bFlip=1, MSType=5)
    linemap[len(lines) + 1] = -1
    lines.append('__attribute__((used, section(".nvmsq"))) static const DD_MULTISAMPLEQUALITYLEVELSDATA '
                 'nv_msq = { {0,0,0,0}, (D3DFORMAT)0, 1, (D3DMULTISAMPLE_TYPE)5, 0 };')
    return "\n".join(lines) + "\n", linemap


def compile_tu(src, name, cfg, outdir, ours):
    c = outdir / ("%s.c" % name)
    o = outdir / ("%s.o" % name)
    c.write_text(src)
    cmd = [CC, "-c", "-std=" + cfg.get("std", "gnu99"), "-fmax-errors=0", "-O0", "-w",
           "-I", str(outdir / ("shim_" + name)), "-I", str(DDI)]
    for d in cfg.get("defs", []):
        cmd.append("-D" + d)
    cmd += cfg.get("cflags", [])
    cmd += [str(c), "-o", str(o)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r, o


def read_symbols(o):
    r = subprocess.run([NM, str(o)], capture_output=True, text=True, check=True)
    vals = {}
    for ln in r.stdout.splitlines():
        p = ln.split()
        if len(p) == 3 and p[1] in ("A", "a"):
            vals[p[2]] = int(p[0], 16)
    msq = None
    r2 = subprocess.run([OBJDUMP, "-s", "-j", ".nvmsq", str(o)], capture_output=True, text=True)
    hexbytes = ""
    for ln in r2.stdout.splitlines():
        m = re.match(r"\s*[0-9a-f]{4,}\s+((?:[0-9a-f]{2,8}\s){1,4})", ln)
        if m:
            hexbytes += m.group(1).replace(" ", "")
    if len(hexbytes) >= 48:
        msq = hexbytes[40:48]
    return vals, msq


def run_ref(name, cfg, items, alts, refroot, outdir, ours=False):
    shimdir = outdir / ("shim_" + name)
    shimdir.mkdir(parents=True, exist_ok=True)
    for inc, rel in cfg.get("shim", {}).items():
        target = refroot / rel
        if not target.exists():
            return None, "missing reference file %s" % target
        (shimdir / inc).write_text('#include "%s"\n' % target)
    for inc in cfg.get("own_shim", []):
        (shimdir / inc).write_text('#include "d3dlegacy9x.h"\n')
    if "gen" in cfg:
        base, rels, outname = cfg["gen"]
        srcs = [refroot / base / r for r in rels]
        missing = [str(x) for x in srcs if not x.exists()]
        if missing:
            return None, "missing reference file(s) %s (run tools/gen/fetch-refs.sh)" % ", ".join(missing)
        r = subprocess.run([sys.executable, "-I", str(RS2C)] + [str(x) for x in srcs] +
                           [str(shimdir / outname)], capture_output=True, text=True)
        if r.returncode:
            return None, "rs2c.py failed:\n" + r.stderr[-2000:]
    skip = set(cfg.get("skip_origin", []))
    active = [i for i in range(len(items)) if ORIGIN.get(items[i][1]) not in skip]
    cand = {}
    candidx = {}
    dropped = {}
    has_msq = not cfg.get("no_msq", False)
    for _round in range(12):
        sub = [items[i] for i in active]
        src, linemap = gen_tu(cfg, sub, cand, outdir, ours)
        if not has_msq:
            src = src.rsplit("__attribute__((used, section(\".nvmsq\")))", 1)[0]
        r, o = compile_tu(src, name, cfg, outdir, ours)
        if r.returncode == 0:
            vals, msq = read_symbols(o)
            res = {}
            for j, gi in enumerate(active):
                k = "nvk_%d" % j
                if k in vals:
                    res[gi] = vals[k]
            guids = {}
            for s, v in vals.items():
                gm = re.match(r"nvg_(\w+)_(\d)$", s)
                if gm:
                    guids.setdefault(gm.group(1), [0, 0, 0, 0, 0])[int(gm.group(2))] = v
            return dict(values=res, guids=guids, msq=msq if has_msq else None,
                        dropped=dropped, cand=cand), None
        bad = set()
        for m in re.finditer(r"%s\.c:(\d+):\d+: (?:error|note: in expansion of macro)"
                             % re.escape(name), r.stderr):
            bad.add(int(m.group(1)))
        if not bad:
            return None, "does not compile:\n" + r.stderr[-3000:]
        failed_types = set()
        drop_now = set()
        for b in bad:
            j = linemap.get(b)
            if j is None:
                continue
            if j == -1:
                has_msq = False
                continue
            gi = active[j]
            kind, t, f = items[gi]
            if kind == "size":
                failed_types.add(t)
        for b in bad:
            j = linemap.get(b)
            if j is None or j == -1:
                continue
            gi = active[j]
            kind, t, f = items[gi]
            if kind == "size":
                key = ("T", t)
                altl = alts.get(t, []) + ([t + cfg["type_suffix"]] if "type_suffix" in cfg else [])
            elif kind == "off":
                if t in failed_types:
                    continue        # retry fields once the type name is sorted
                key = ("F", t, f)
                altl = alts.get("%s.%s" % (t, f), [])
            else:
                key = ("V", t)
                altl = alts.get(t, [])
            n = candidx.get(key, -1) + 1
            if n < len(altl):
                candidx[key] = n
                cand[key] = altl[n]
            else:
                drop_now.add(gi)
                dropped[gi] = "not found"
        # a struct whose type cannot be found at all: drop its fields too
        for gi in list(drop_now):
            kind, t, f = items[gi]
            if kind == "size":
                for gj in active:
                    if items[gj][0] == "off" and items[gj][1] == t:
                        drop_now.add(gj)
                        dropped[gj] = "type not found"
        active = [i for i in active if i not in drop_now]
    return None, "did not converge"


def load_known():
    known = {}
    p = HERE / "ddi_known_diffs.txt"
    for raw in p.read_text().splitlines():
        ln = raw.strip()
        if not ln or ln.startswith("#"):
            continue
        # format: REF | KEY | REASON   (KEY as printed in the report)
        parts = [x.strip() for x in ln.split("|")]
        if len(parts) >= 3:
            known[(parts[0], parts[1])] = parts[2]
    return known


def cmd_check(args):
    refroot = Path(args.ref).resolve()
    outdir = Path(args.out).resolve()
    outdir.mkdir(parents=True, exist_ok=True)
    items, guid_names, alts = collect_items()
    ours, err = run_ref("ours", dict(std="c99"), items, {}, refroot, outdir, ours=True)
    if err:
        print("ddi-check: our headers fail:", err)
        return 2
    ov = ours["values"]
    if ours["dropped"]:
        print("ddi-check: note: %d extracted names are not constants in our headers (skipped)"
              % len(ours["dropped"]))
    known = load_known()
    report = []
    unexplained = 0
    summary = []
    present_in = {i: [] for i in range(len(items))}
    guid_present = {g: [] for g in guid_names}
    only = [x for x in (args.only or "").split(",") if x]
    for name, cfg in REFS.items():
        if only and name not in only:
            continue
        res, err = run_ref(name, cfg, items, alts, refroot, outdir)
        if err:
            report.append("== %s: ERROR %s" % (name, err))
            summary.append((name, "ERROR", 0, 0, 0))
            unexplained += 1
            continue
        same = diff = 0
        lines = []
        for gi, v in res["values"].items():
            if gi not in ov:
                continue
            present_in[gi].append(name)
            if v == ov[gi]:
                same += 1
            else:
                diff += 1
                k = key_of(items[gi])
                why = known.get((name, k))
                if not why:
                    for (kr, kk), kw in known.items():
                        if kr == name and kk.endswith("*") and k.startswith(kk[:-1]):
                            why = kw
                            break
                tag = "known" if why else "UNEXPLAINED"
                if not why:
                    unexplained += 1
                altinfo = ""
                ck = ("F", items[gi][1], items[gi][2]) if items[gi][0] == "off" else ("T", items[gi][1])
                if ck in res["cand"]:
                    altinfo = " (as %s)" % res["cand"][ck]
                lines.append("  %-11s %-60s ours=%-10d ref=%-10d %s%s" %
                             (tag, k, ov[gi], v, altinfo, (" - " + why) if why else ""))
        gs = gd = 0
        for g in guid_names:
            if g in res["guids"]:
                guid_present[g].append(name)
                if res["guids"][g] == ours["guids"].get(g):
                    gs += 1
                else:
                    gd += 1
                    unexplained += 1
                    lines.append("  UNEXPLAINED guid %s ours=%s ref=%s" %
                                 (g, ours["guids"].get(g), res["guids"][g]))
        if res["msq"] is not None:
            if res["msq"] == ours["msq"]:
                lines.append("  same        DD_MULTISAMPLEQUALITYLEVELSDATA bit-fields (bFlip=1,MSType=5 -> %s)" % res["msq"])
            else:
                unexplained += 1
                lines.append("  UNEXPLAINED DD_MULTISAMPLEQUALITYLEVELSDATA bit-fields ours=%s ref=%s" %
                             (ours["msq"], res["msq"]))
        report.append("== %s: %s\n   %d equal, %d different, %d GUIDs equal, %d GUIDs different"
                      % (name, cfg["desc"], same, diff, gs, gd))
        report += lines
        summary.append((name, "ok", same, diff, gs))
    # items found in no reference
    nowhere = [key_of(items[i]) for i in range(len(items)) if i in ov and not present_in[i]]
    report.append("== items of our headers found in NO reference (%d):" % len(nowhere))
    report += ["  " + k for k in nowhere]
    expected_noref = set()
    np_ = HERE / "ddi_noref_expected.txt"
    if np_.exists():
        expected_noref = {ln.strip() for ln in np_.read_text().splitlines()
                          if ln.strip() and not ln.startswith("#")}
    grown = [] if only else [k for k in nowhere if k not in expected_noref]
    shrunk = sorted(expected_noref - set(nowhere))
    if grown:
        unexplained += len(grown)
        report.append("== coverage REGRESSION: %d items newly found in no reference "
                      "(not in ddi_noref_expected.txt):" % len(grown))
        report += ["  " + k for k in grown]
    if shrunk and not only:
        report.append("== note: %d items of ddi_noref_expected.txt are now covered; "
                      "remove them from the list:" % len(shrunk))
        report += ["  " + k for k in shrunk]
    gnow = [g for g in guid_names if not guid_present[g]]
    if gnow and not only:
        unexplained += len(gnow)
    report.append("== GUIDs found in no reference (%d): %s" % (len(gnow), " ".join(gnow)))
    # per-item presence table (for SOURCES.md maintenance)
    pres = ["%-70s %s" % (key_of(items[i]), ",".join(present_in[i]) or "-")
            for i in range(len(items)) if i in ov]
    (outdir / "presence.txt").write_text("\n".join(pres) + "\n")
    (outdir / "ours.txt").write_text("\n".join("%-70s %d" % (key_of(items[i]), ov[i])
                                               for i in sorted(ov)) + "\n")
    (outdir / "report.txt").write_text("\n".join(report) + "\n")
    print("\n".join(report))
    print("\nddi-check summary:")
    for name, st, s, d, g in summary:
        print("  %-6s %-5s equal=%-5d different=%-4d guids=%d" % (name, st, s, d, g))
    print("  checked items: %d, found in no reference: %d" % (len(ov), len(nowhere)))
    print("  unexplained differences: %d (details: %s)" % (unexplained, outdir / "report.txt"))
    return 1 if unexplained else 0


def cmd_layout(args):
    """Regenerate tests/layout.c from the current headers' layout."""
    outdir = Path(args.tmp).resolve()
    outdir.mkdir(parents=True, exist_ok=True)
    items, guid_names, _ = collect_items()
    xs, _, _ = load_extra()
    public = {t for t, _ in xs}
    res, err = run_ref("ours", dict(std="c99"), items, {}, Path("."), outdir, ours=True)
    if err:
        print(err)
        return 2
    v = res["values"]
    out = [LAYOUT_HEAD]
    cur = None
    for i, (kind, t, f) in enumerate(items):
        if kind == "val" or i not in v:
            continue
        if t != cur:
            cur = t
            out.append("\n/* %s%s */" % (t, " (public, MinGW)" if t in public else ""))
        if kind == "size":
            out.append("NV_SIZE(%s, %d);" % (t, v[i]))
        else:
            out.append("NV_OFF(%s, %s, %d);" % (t, f, v[i]))
    out.append(LAYOUT_TAIL)
    Path(args.out).write_text("\n".join(out) + "\n")

    # values.c: every constant and every GUID byte, frozen the same way.
    vals = [VALUES_HEAD]
    g = res["guids"]
    for name in guid_names:
        if name not in g:
            continue
        l, w1, w2, b14, b58 = g[name]
        bs = [(b14 >> 24) & 255, (b14 >> 16) & 255, (b14 >> 8) & 255, b14 & 255,
              (b58 >> 24) & 255, (b58 >> 16) & 255, (b58 >> 8) & 255, b58 & 255]
        vals.append("#define NV_GUID_%s(l,w1,w2,b1,b2,b3,b4,b5,b6,b7,b8) \\\n"
                    "    ((l) == 0x%08xUL && (w1) == 0x%04x && (w2) == 0x%04x && \\\n"
                    "     (b1) == 0x%02x && (b2) == 0x%02x && (b3) == 0x%02x && (b4) == 0x%02x && \\\n"
                    "     (b5) == 0x%02x && (b6) == 0x%02x && (b7) == 0x%02x && (b8) == 0x%02x)"
                    % ((name, l, w1, w2) + tuple(bs)))
    vals.append(VALUES_MID)
    for i, (kind, t, f) in enumerate(items):
        if kind == "val" and i in v:
            vals.append("NV_VAL(%s, 0x%08xUL);" % (t, v[i] & 0xFFFFFFFF))
    vals.append(LAYOUT_TAIL.replace("layout", "values"))
    Path(args.values).write_text("\n".join(vals) + "\n")
    return 0


LAYOUT_HEAD = r"""/*
 * layout.c - compile-time layout assertions for hal32/ddi (i686, 32-bit).
 *
 * GENERATED by `python3 hal32/ddi/tests/ddi_layout.py layout` from the
 * headers, then reviewed: every value below was compared against the
 * reference headers by `make ddi-check` (see hal32/ddi/SOURCES.md and
 * docs/ddi/headers.md). This file freezes the layout: an edit that moves a
 * field breaks the build. Regenerate only together with a ddi-check run.
 *
 * Builds with i686-w64-mingw32-gcc -std=c99 / -std=gnu99, -Wall -Wextra
 * -pedantic; it contains no code that runs.
 */
#include "dx9ddi.h"

#define NV_CAT_(a, b) a##b
#define NV_CAT(a, b) NV_CAT_(a, b)
#define NV_SASSERT(c) \
    typedef char NV_CAT(nv_layout_assert_, __LINE__)[(c) ? 1 : -1]
#define NV_SIZE(t, n) NV_SASSERT(sizeof(t) == (n))
#define NV_OFF(t, f, n) NV_SASSERT(offsetof(t, f) == (n))

/* The platform the numbers assume. */
NV_SASSERT(sizeof(void *) == 4);
NV_SASSERT(sizeof(DWORD) == 4);
NV_SASSERT(sizeof(BOOL) == 4);
NV_SASSERT(sizeof(D3DRENDERSTATETYPE) == 4);
NV_SASSERT(sizeof(D3DHAL_DP2COMMAND) == 4);
/* The bit-field pair shares one DWORD (MS layout). */
NV_SASSERT(sizeof(DD_MULTISAMPLEQUALITYLEVELSDATA) == 28);
NV_OFF(DD_MULTISAMPLEQUALITYLEVELSDATA, QualityLevels, 24);
/* Hand-computed sizes the runtime compares against (dwSize / dwExpectedSize). */
NV_SASSERT(D3DHAL_D3DEXTENDEDCAPS_SIZE5 == 36);     /* = vmhal9x ..._EXTENDEDCAPS5 */
NV_SASSERT(D3DHAL_D3DEXTENDEDCAPS_SIZE6 == 84);     /* = vmhal9x ..._EXTENDEDCAPS6 */
NV_SIZE(D3DHAL_D3DEXTENDEDCAPS, 116);               /* = vmhal9x ..._EXTENDEDCAPS7 */
NV_SIZE(D3DDEVICEDESC_V1, 172);
NV_SIZE(D3DHAL_GLOBALDRIVERDATA, 192);
NV_SIZE(DDHAL_GETDRIVERINFODATA, 44);
NV_SIZE(DD_GETDRIVERINFO2DATA, 16);
NV_SIZE(DD32BITDRIVERDATA, 328);
NV_SIZE(DCICMD, 20);
"""

VALUES_HEAD = r"""/*
 * values.c - compile-time checks of every constant and GUID in hal32/ddi.
 *
 * GENERATED by `python3 hal32/ddi/tests/ddi_layout.py layout` together with
 * layout.c, from the same `make ddi-check`-reviewed headers. It freezes the
 * values the way layout.c freezes the layouts: changing a D3DDP2OP_*,
 * D3DFORMAT_OP_*, flag or GUID byte breaks `make test`. The public MinGW
 * values the DDI relies on (D3DRS_*, D3DTSS_*, D3DFMT_*, DDSCAPS_*, ...)
 * are frozen too.
 *
 * GUIDs: DEFINE_GUID is redefined before the DDI headers are included, so
 * every GUID the headers declare is compared byte by byte with the expected
 * NV_GUID_<name> below (a GUID without an expectation fails to compile).
 */
#include "ddi9x_base.h"     /* the MinGW headers first, with their own GUIDs */

#define NV_CAT_(a, b) a##b
#define NV_CAT(a, b) NV_CAT_(a, b)
#define NV_SASSERT(c) \
    typedef char NV_CAT(nv_values_assert_, __LINE__)[(c) ? 1 : -1]
#define NV_VAL(n, v) NV_SASSERT((unsigned long)(n) == (v))
"""

VALUES_MID = r"""
#undef DEFINE_GUID
#define DEFINE_GUID(n, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    typedef char nv_guid_ok_##n[NV_GUID_##n(l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) ? 1 : -1]

#include "dx9ddi.h"
"""

LAYOUT_TAIL = r"""
int nv_ddi_layout_dummy;
"""


def main():
    ap = argparse.ArgumentParser()
    sp = ap.add_subparsers(dest="cmd", required=True)
    c = sp.add_parser("check")
    c.add_argument("--ref", required=True)
    c.add_argument("--out", required=True)
    c.add_argument("--only", help="comma-separated reference tags (debugging; "
                   "skips the coverage regression check)")
    l = sp.add_parser("layout")
    l.add_argument("--out", required=True)
    l.add_argument("--values", default=str(HERE / "values.c"))
    l.add_argument("--tmp", default="build/ddi-layout")
    a = ap.parse_args()
    return cmd_check(a) if a.cmd == "check" else cmd_layout(a)


if __name__ == "__main__":
    sys.exit(main())
