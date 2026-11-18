#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""drv16_layout_check.py - compare drv16/ddi16's headers with vmdisp9x's DDK headers.

Run from the repository root (make drv16-check does). nv50.drv's 16-bit DDI
headers (drv16/ddi16/*.h) were written fresh; this check proves that every
number they declare is the number the reference declares:

  - every structure: sizeof, and offsetof and sizeof of every member;
  - every typedef: sizeof (catches a near pointer where a far one belongs);
  - every #define with a numeric value;
  - every prototype: return size, argument count, size of each argument
    (WINAPI is __far __pascal: the callee pops, so a wrong size is a crash);
  - dibeng.lbc against ddk/dibeng.def, and the "/* @N */" ordinal noted at
    each prototype against dibeng.lbc.

How: our headers are parsed, and one C table of expressions (one per line)
is generated twice, once on top of our headers and once on top of the
reference headers (ref/vmdisp9x/ddk: gdidefs.h, dibeng.h, valmode.h,
minivdd.h, after vmdisp9x's own winhack.h prelude). Both are compiled with
Open Watcom wcc 16-bit; the values are read back from the OMF object, so
nothing runs on Windows. Lines the reference cannot compile are items the
reference does not have; they are dropped and the file recompiled.

Packing: the reference headers set none and vmdisp9x builds at wcc's
default -zp2. GDI's structures are byte-packed (FONTINFO is the .FNT header,
dfWeight at offset 17) and ours carry #pragma pack(1), so the comparison
that must be exact uses the reference at -zp1. The reference is also
compiled at its own -zp2; items that differ there must belong to a structure
listed as "packed" in the allowlist.

drv16/ddi16/layout_allow.txt:
  alias     OURS REF     the reference spells the name differently
  ours-only NAME reason  item (structure, member S.m, typedef, constant or
                         function) the reference does not have
  packed    STRUCT reason  may differ at the reference's -zp2
  differs   FUNC.argN reason  prototype argument whose size we deliberately
                         do not take from the reference
Every entry must be used, so the list cannot rot.

Output: counts on stdout, per-item table in build/drv16-check/items.txt.
SKIP (exit 0) when ref/vmdisp9x or Open Watcom is missing.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))   # python -I drops the script dir
import abi_layout  # noqa: E402  (OMF reader)

ROOT = Path.cwd()
OURS = ROOT / "drv16/ddi16"
HEADERS = ["gdi16.h", "dibeng16.h", "valmode16.h", "minivdd16.h"]
ALLOW = OURS / "layout_allow.txt"
LBC = OURS / "dibeng.lbc"
REF = ROOT / "ref/vmdisp9x"
REF_HEADERS = ["gdidefs.h", "dibeng.h", "valmode.h", "minivdd.h"]
OUT = ROOT / os.environ.get("BUILD", "build") / "drv16-check"

# vmdisp9x's 16-bit CFLAGS (-q -wx -s -zu -zls -6 -fp6, small model), plus
# -zW (as watcom_check's drv16 step), -bt=windows, no error limit, no .err.
WCC_FLAGS = ["-q", "-wx", "-s", "-zu", "-zls", "-6", "-fp6", "-zW", "-bt=windows", "-ms", "-e=5000", "-fr"]
MARKER = (0x3631564E, 0x4C494444)   # "NV16" "DDIL" little-endian

CAST_WORDS = {"DWORD", "WORD", "UINT", "BYTE", "LONG", "long", "unsigned", "int", "short", "signed"}


def strip_comments(text, cpp=False):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    if cpp:
        text = re.sub(r"//[^\n]*", "", text)
    return text


# ------------------------------------------------------------------ parsing

def parse_params(plist):
    """'WORD a, LPVOID b' -> ['WORD', 'LPVOID']; 'void' or '' -> []."""
    plist = " ".join(plist.split())
    if plist in ("", "void", "VOID"):
        return []
    out = []
    for p in plist.split(","):
        toks = re.findall(r"\w+|\*", p)
        if len(toks) >= 2 and re.match(r"\w+$", toks[-1]) and toks[-1] not in CAST_WORDS:
            toks = toks[:-1]                   # drop the parameter name
        t = " ".join(toks).replace(" *", "*")
        out.append(t.replace("*", " *"))
    return out


def parse_prototypes(text, cpp=False):
    """{name: (return type, [param types])} of WINAPI functions outside structs."""
    text = strip_comments(text, cpp)
    text = re.sub(r"\{[^{}]*\}", ";", text)    # drop struct bodies (callback members)
    protos = {}
    for m in re.finditer(r"(?:^|;|\n)\s*(?:extern\s+)?(\w+)\s+WINAPI\s+(\w+)\s*\(([^()]*)\)\s*;", text):
        protos[m.group(2)] = (m.group(1), parse_params(m.group(3)))
    return protos


def parse_ours():
    structs, typedefs, macros, skipped = [], [], [], []
    protos, ordinals = {}, {}
    numeric = set()
    for h in HEADERS:
        raw = (OURS / h).read_text()
        for m in re.finditer(r"WINAPI\s+(\w+)\s*\([^;]*\);\s*/\*\s*@(\d+)\s*\*/", raw):
            ordinals[m.group(1)] = int(m.group(2))
        text = strip_comments(raw)
        for m in re.finditer(r"^[ \t]*#[ \t]*define[ \t]+(\w+)(?!\()[ \t]*(.*)$", text, re.M):
            name, body = m.group(1), m.group(2).strip()
            if not body:
                continue                       # include guards
            toks = re.findall(r"0[xX][0-9a-fA-F]+[uUlL]*|\d+[uUlL]*|<<|>>|\w+|\S", body)
            ok = all(re.match(r"\d", t) or t in "()|&+-*/~^" or t in ("<<", ">>")
                     or t in CAST_WORDS or t in numeric for t in toks)
            if ok:
                numeric.add(name)
                macros.append(name)
            else:
                skipped.append(name)
        for m in re.finditer(r"typedef\s+struct\s*\w*\s*\{([^{}]*)\}\s*([^;]*);", text):
            body, decls = m.group(1), [d.strip() for d in m.group(2).split(",")]
            name = decls[0]
            if not re.match(r"\w+$", name):
                raise SystemExit(f"drv16-check: {h}: cannot parse typedef name '{decls[0]}'")
            members = []
            for d in body.split(";"):
                d = " ".join(d.split())
                if not d:
                    continue
                fm = re.search(r"\(\s*(?:WINAPI|FAR|__far|__pascal|\s)*\*\s*(\w+)\s*\)", d)
                mm = fm or re.search(r"(\w+)\s*(?:\[[^\]]*\])?$", d)
                if not mm or (not fm and "," in d):
                    raise SystemExit(f"drv16-check: {h}: struct {name}: cannot parse member '{d}'")
                members.append(mm.group(1))
            structs.append((name, members))
            for d in decls[1:]:
                pm = re.match(r"(?:FAR\s+|NEAR\s+)?\*\s*(\w+)$", d)
                if not pm:
                    raise SystemExit(f"drv16-check: {h}: cannot parse declarator '{d}' of {name}")
                typedefs.append(pm.group(1))
        for m in re.finditer(r"typedef\s+(?!struct)[^;{}()]*?(\w+)\s*;", text):
            typedefs.append(m.group(1))
        protos.update(parse_prototypes(raw))
    return structs, typedefs, macros, skipped, protos, ordinals


def read_allow():
    allow = {"alias": {}, "ours-only": {}, "packed": {}, "differs": {}}
    for n, line in enumerate(ALLOW.read_text().splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 3 if line.startswith("alias") else 2)
        if parts[0] not in allow or len(parts) < (4 if parts[0] == "alias" else 3):
            raise SystemExit(f"drv16-check: {ALLOW}:{n}: expected 'alias OURS REF reason' or "
                             f"'<ours-only|packed|differs> NAME reason'")
        if parts[0] == "alias":
            allow["alias"][parts[1]] = parts[2]
        else:
            allow[parts[0]][parts[1]] = parts[2]
    return allow


# ------------------------------------------------------------------ items

class Item:
    def __init__(self, label, owner, ours, ref, fixed=None):
        self.label, self.owner = label, owner   # owner: what an allowlist entry names
        self.ours, self.ref = ours, ref          # C expressions
        self.fixed = fixed                       # (ours, ref) known without compiling


def build_items(structs, typedefs, macros, protos, ref_protos, alias):
    def a(expr):
        return re.sub(r"\b\w+\b", lambda m: alias.get(m.group(0), m.group(0)), expr)

    items = []
    for s, members in structs:
        items.append(Item(f"sizeof({s})", s, f"sizeof({s})", a(f"sizeof({s})")))
        for mbr in members:
            items.append(Item(f"offsetof({s}, {mbr})", f"{s}.{mbr}", f"offsetof({s}, {mbr})",
                              a(f"offsetof({s}, {mbr})")))
            items.append(Item(f"sizeof({s}.{mbr})", f"{s}.{mbr}", f"sizeof((({s} *)0)->{mbr})",
                              a(f"sizeof((({s} *)0)->{mbr})")))
    for t in typedefs:
        items.append(Item(f"sizeof({t})", t, f"sizeof({t})", a(f"sizeof({t})")))
    for m in macros:
        items.append(Item(m, m, f"(unsigned long)({m})", a(f"(unsigned long)({m})")))

    def size(t):
        return "0" if t in ("void", "VOID") else f"sizeof({t})"
    for f, (ret, params) in protos.items():
        rf = alias.get(f, f)
        if rf not in ref_protos:
            items.append(Item(f"{f}()", f, size(ret), "nv_no_such_prototype"))
            continue
        rret, rparams = ref_protos[rf]
        items.append(Item(f"{f}() return size", f, size(ret), size(rret)))
        items.append(Item(f"{f}() argument count", f, None, None, fixed=(len(params), len(rparams))))
        for i, t in enumerate(params):
            r = size(rparams[i]) if i < len(rparams) else "nv_no_such_argument"
            items.append(Item(f"{f}() arg{i + 1} size ({t} / {rparams[i] if i < len(rparams) else '-'})",
                              f"{f}.arg{i + 1}", size(t), r))
    return items


# ------------------------------------------------------------------ compile

def find_watcom():
    for cand in (os.environ.get("WATCOM"), "/opt/watcom"):
        if cand and (Path(cand) / "binl64" / "wcc").is_file():
            return Path(cand)
    return None


def write_tu(path, prelude, exprs):
    """One expression per line; returns {line number: index into exprs}."""
    lines = ["/* Generated by tools/gen/drv16_layout_check.py; do not edit. */"] + prelude + [
        "#include <stddef.h>",
        "unsigned long nv_drv16_layout[] = {",
        f"    0x{MARKER[0]:08X}UL, 0x{MARKER[1]:08X}UL, {len(exprs)}UL,",
    ]
    where = {}
    for i, e in enumerate(exprs):
        lines.append(f"    (unsigned long)({e}),")
        where[len(lines)] = i
    lines += ["    0UL", "};"]
    path.write_text("\n".join(lines) + "\n")
    return where


def compile_tu(env, tu, flags, incs):
    obj = tu.with_suffix(".obj")
    if obj.exists():
        obj.unlink()
    r = subprocess.run(["wcc"] + WCC_FLAGS + flags + [f"-I{i}" for i in incs] + [f"-fo={obj}", str(tu)],
                       env=env, cwd=ROOT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace")
    return r.returncode, r.stdout, obj


def read_table(obj, n):
    for blob in abi_layout.omf_segments(obj.read_bytes()):
        b = bytes(blob)
        i = b.find(MARKER[0].to_bytes(4, "little") + MARKER[1].to_bytes(4, "little"))
        if i < 0:
            continue
        count = int.from_bytes(b[i + 8:i + 12], "little")
        if count != n:
            raise SystemExit(f"drv16-check: {obj}: table has {count} entries, expected {n}")
        return [int.from_bytes(b[i + 12 + 4 * k:i + 16 + 4 * k], "little") for k in range(n)]
    raise SystemExit(f"drv16-check: no value table in {obj}")


def evaluate(env, name, prelude, exprs, flags, incs, strict):
    """Values of exprs (None where the compiler rejects the line). strict: any
    error is fatal (our own headers)."""
    tu = OUT / f"{name}.c"
    live = list(range(len(exprs)))
    for _ in range(20):
        where = write_tu(tu, prelude, [exprs[i] for i in live])
        rc, log, obj = compile_tu(env, tu, flags, incs)
        if rc == 0 and obj.exists():
            vals = read_table(obj, len(live))
            out = [None] * len(exprs)
            for k, i in enumerate(live):
                out[i] = vals[k]
            return out
        if strict:
            raise SystemExit(f"drv16-check: our headers do not compile ({name}):\n{log.strip()}")
        bad = set()
        for m in re.finditer(r"^(\S+?)\((\d+)\): Error!", log, re.M):
            if Path(m.group(1)).name == tu.name and int(m.group(2)) in where:
                bad.add(where[int(m.group(2))])
            else:
                raise SystemExit(f"drv16-check: reference prelude does not compile ({name}):\n{log.strip()}")
        if not bad:
            raise SystemExit(f"drv16-check: {name}: compile failed without item errors:\n{log.strip()}")
        live = [i for i in live if i not in {live[k] for k in bad}]
    raise SystemExit(f"drv16-check: {name}: did not converge")


# ------------------------------------------------------------------ main

def lbc_entries(path):
    out = {}
    for line in path.read_text().splitlines():
        m = re.match(r"\+\+(\w+)\.DIBENG\.(\d+)\s*$", line.strip())
        if m:
            out[m.group(1)] = int(m.group(2))
        elif line.strip():
            raise SystemExit(f"drv16-check: {path}: unexpected line '{line}'")
    return out


def def_entries(path):
    return {m.group(1): int(m.group(2))
            for m in re.finditer(r"^\s*(\w+)\s+@(\d+)", path.read_text(), re.M)}


def main():
    if not (REF / "ddk/gdidefs.h").is_file():
        print("drv16-check: SKIP: ref/vmdisp9x not found (tools/gen/fetch-refs.sh)")
        return 0
    wat = find_watcom()
    if not wat:
        print("drv16-check: SKIP: Open Watcom not found ($WATCOM or /opt/watcom with binl64/wcc)")
        return 0
    env = dict(os.environ, WATCOM=str(wat), PATH=f"{wat / 'binl64'}{os.pathsep}{os.environ.get('PATH', '')}",
               INCLUDE=f"{wat / 'h'}{os.pathsep}{wat / 'h' / 'win'}")
    OUT.mkdir(parents=True, exist_ok=True)
    problems = []

    allow = read_allow()
    used = set()
    structs, typedefs, macros, skipped, protos, ordinals = parse_ours()
    ref_text = "\n".join((REF / "ddk" / h).read_text(errors="replace") for h in REF_HEADERS)
    ref_protos = parse_prototypes(ref_text, cpp=True)
    for k, v in allow["alias"].items():
        used.add(("alias", k))
    items = build_items(structs, typedefs, macros, protos, ref_protos, allow["alias"])

    our_prelude = ["#include <windows.h>"] + [f'#include "{h}"' for h in HEADERS]
    our_incs = [OURS, ROOT / "hal32/ddi"]
    ref_prelude = ['#include "winhack.h"'] + [f"#include <{h}>" for h in REF_HEADERS]
    ref_incs = [REF, REF / "ddk"]

    cexpr = [i for i in items if i.fixed is None]
    ours = evaluate(env, "ours", our_prelude, [i.ours for i in cexpr], [], our_incs, strict=True)
    ours4 = evaluate(env, "ours_zp4", our_prelude, [i.ours for i in cexpr], ["-zp4"], our_incs, strict=True)
    ref1 = evaluate(env, "ref_zp1", ref_prelude, [i.ref for i in cexpr], ["-zp1"], ref_incs, strict=False)
    ref2 = evaluate(env, "ref_default", ref_prelude, [i.ref for i in cexpr], [], ref_incs, strict=False)
    for i, it in enumerate(cexpr):
        it.vals = (ours[i], ref1[i], ref2[i])
        if ours[i] != ours4[i]:
            problems.append(f"{it.label}: {ours[i]} at default packing, {ours4[i]} at -zp4 (missing #pragma pack?)")
    for it in items:
        if it.fixed is not None:
            it.vals = (it.fixed[0], it.fixed[1], it.fixed[1])

    equal, differ, missing, packed_diff = [], [], [], []
    for it in items:
        o, r, r2 = it.vals
        if r is None:
            missing.append(it)
        elif o == r:
            equal.append(it)
            if r2 != o:
                packed_diff.append(it)
        else:
            differ.append(it)

    def owner_allowed(kind, owner):
        cands = [owner, owner.split(".")[0]]
        for c in cands:
            if c in allow[kind]:
                used.add((kind, c))
                return True
        return False

    unexplained = [it for it in differ if not owner_allowed("differs", it.owner)]
    for it in unexplained:
        problems.append(f"DIFFERENT {it.label}: ours {it.vals[0]}, reference {it.vals[1]}")
    for it in missing:
        if not owner_allowed("ours-only", it.owner):
            problems.append(f"NOT IN REFERENCE {it.label} (add 'ours-only {it.owner} <reason>' "
                            f"to {ALLOW.relative_to(ROOT)} if that is intended)")
    for it in packed_diff:
        if not owner_allowed("packed", it.owner.split(".")[0]):
            problems.append(f"PACKING {it.label}: {it.vals[0]} at -zp1, reference {it.vals[2]} at its own -zp2")

    # Import list and ordinals.
    lbc = lbc_entries(LBC)
    ref_def = def_entries(REF / "ddk/dibeng.def")
    if lbc != ref_def:
        problems.append(f"dibeng.lbc differs from ddk/dibeng.def: ours-only "
                        f"{sorted(set(lbc.items()) - set(ref_def.items()))}, reference-only "
                        f"{sorted(set(ref_def.items()) - set(lbc.items()))}")
    dib_protos = [f for f in protos if f.startswith("DIB_") or f == "CreateDIBPDevice"]
    for f in dib_protos:
        if f not in lbc:
            problems.append(f"{f}: prototype without an entry in dibeng.lbc")
        elif ordinals.get(f) != lbc[f]:
            problems.append(f"{f}: header says @{ordinals.get(f)}, dibeng.lbc says {lbc[f]}")

    for kind in ("alias", "ours-only", "packed", "differs"):
        for name in allow[kind]:
            if (kind, name) not in used:
                problems.append(f"allowlist entry '{kind} {name}' matches nothing; remove it")
    for kind, name in sorted(used):
        if kind == "alias" and not any(re.search(rf"\b{name}\b", it.ours or "") for it in items):
            problems.append(f"allowlist alias '{name}' is not used by our headers")

    with open(OUT / "items.txt", "w") as f:
        f.write("# item  ours  reference(-zp1)  reference(-zp2)  status\n")
        for it in items:
            o, r, r2 = it.vals
            st = "missing" if r is None else "equal" if o == r else "DIFFERENT"
            f.write(f"{it.label}\t{o}\t{r}\t{r2}\t{st}\n")

    nmem = sum(len(m) for _, m in structs)
    print(f"drv16-check: our headers: {len(structs)} structures ({nmem} members), {len(typedefs)} typedefs, "
          f"{len(macros)} numeric constants, {len(protos)} prototypes; reference ref/vmdisp9x/ddk, wcc 16-bit -zp1")
    if skipped:
        print(f"drv16-check: not compared (not numeric): {', '.join(skipped)}")
    print(f"drv16-check: {len(items)} items: {len(equal)} equal, {len(unexplained)} different, "
          f"{len(differ) - len(unexplained)} different and allowlisted, {len(missing)} not in the reference")
    for it in differ:
        if it not in unexplained:
            reason = allow["differs"].get(it.owner) or allow["differs"].get(it.owner.split(".")[0])
            print(f"drv16-check:   allowlisted difference {it.label}: ours {it.vals[0]}, reference {it.vals[1]} ({reason})")
    for it in missing:
        print(f"drv16-check:   not in the reference: {it.label}")
    groups = sorted({it.owner.split(".")[0] for it in packed_diff})
    print(f"drv16-check: at vmdisp9x's own packing (-zp2) {len(packed_diff)} items differ"
          + (f", in {', '.join(groups)} (byte-packed in GDI)" if groups else ""))
    print(f"drv16-check: dibeng.lbc: {len(lbc)} imports, ordinals as ddk/dibeng.def; "
          f"{len(dib_protos)} prototypes, each with the ordinal of dibeng.lbc")
    for p in problems:
        print(f"drv16-check: FAIL {p}")
    if problems:
        print(f"drv16-check: {len(problems)} problem(s); per-item table in {(OUT / 'items.txt').relative_to(ROOT)}")
        return 1
    print("drv16-check: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
