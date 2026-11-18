#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""abi_layout.py - prove that every compiler lays out api.h's structures the same.

core/include/nv50core/api.h is shared by four compilers: Open Watcom wcc
(16-bit nv50.drv), Open Watcom wcc386 (nv50core.vxd), MinGW i686 GCC
(nv50hal.dll, tools/win98) and host GCC (nv50tool, tests). None of the
Windows targets can be executed in the build container, so instead of
running a program that prints sizeof/offsetof, this script

  gen      parses api.h and writes a C file holding one constant array:
           a marker, then for every struct its sizeof and the offsetof and
           sizeof of every member, each word tagged with its index;
  extract  finds that array in an object file (ELF, PE/COFF or Watcom's
           OMF) and prints one line per value;
  compare  extracts several objects and diffs them against the first.

The parser is deliberately strict: a member whose type is not one of the
fixed-width types (u8/u16/u32/u64/s8/s16/s32/s64/gpu_addr) or a struct
already seen is an error, because anything else (enum, int, long, a
pointer) has a compiler-dependent size. See docs/toolchain.md.

Usage:
  abi_layout.py gen api.h out.c
  abi_layout.py extract obj [names.txt]
  abi_layout.py compare [--api api.h] names.txt label=obj [label=obj ...]
  (with --api, also checks the u64 alignment rule on the first object)
"""
import re
import struct
import sys
from pathlib import Path

MARKER = (0x4E563530, 0x4C424941)   # "05VN" "AIBL" as little-endian words
FIXED = {"u8", "u16", "u32", "u64", "s8", "s16", "s32", "s64", "gpu_addr"}


WIDE = {"u64", "s64", "gpu_addr"}


def parse_structs(text):
    """Return [(struct_name, [(member, type), ...])] in declaration order.

    Rejected instead of skipped: unions, anonymous or nested struct
    definitions, and anything between a struct's closing brace and its ';'
    (attributes, typedef names, declarators), since the layout check would
    otherwise silently not cover them."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    if re.search(r"\bunion\b", text):
        raise SystemExit("abi_layout: 'union' in api.h: not supported (the layout check covers struct members only)")
    out, known = [], set()
    for m in re.finditer(r"\bstruct\s*(\w*)\s*\{", text):
        name = m.group(1)
        if not name:
            raise SystemExit("abi_layout: anonymous struct in api.h: give it a tag")
        close = text.find("}", m.end())
        body = text[m.end():close]
        if close < 0 or "{" in body:
            raise SystemExit(f"abi_layout: struct {name}: nested definition or no closing brace")
        if not re.match(r"\s*;", text[close + 1:]):
            tail = text[close + 1:].split(";", 1)[0].strip()
            raise SystemExit(f"abi_layout: struct {name}: '{tail}' after the closing brace is not supported")
        members = []
        for decl in body.split(";"):
            decl = " ".join(decl.split())
            if not decl:
                continue
            dm = re.match(r"(struct\s+\w+|\w+)\s+(.+)$", decl)
            if not dm:
                raise SystemExit(f"abi_layout: cannot parse member '{decl}' in struct {name}")
            typ, names = dm.group(1), dm.group(2)
            if typ.startswith("struct "):
                if typ.split()[1] not in known:
                    raise SystemExit(f"abi_layout: struct {name}: member type '{typ}' not defined earlier in api.h")
            elif typ not in FIXED:
                raise SystemExit(f"abi_layout: struct {name}: member type '{typ}' is not fixed-width "
                                 f"(allowed: {', '.join(sorted(FIXED))} or an api.h struct)")
            for n in names.split(","):
                n = n.strip()
                nm = re.match(r"(\w+)\s*(\[[^\]]+\])?$", n)
                if not nm or "*" in n:
                    raise SystemExit(f"abi_layout: struct {name}: unsupported declarator '{n}'")
                members.append((nm.group(1), typ))
        out.append((name, members))
        known.add(name)
    if not out:
        raise SystemExit("abi_layout: no structs found")
    return out


def entries(structs):
    """The value list as (label, C expression) pairs, in table order."""
    e = []
    for s, members in structs:
        e.append((f"{s} sizeof", f"sizeof(struct {s})"))
        for mbr, _ in members:
            e.append((f"{s}.{mbr} offset", f"ABI_OFF(struct {s}, {mbr})"))
            e.append((f"{s}.{mbr} size", f"sizeof(((struct {s} *)0)->{mbr})"))
    return e


def alignment_problems(structs, labels, values):
    """The api.h layout rule, checked on one compiler's values: every u64 member
    (and every member struct that contains one) at an offset that is a multiple
    of 8, and every struct that contains a u64 with sizeof a multiple of 8.
    Together with the cross-compiler diff this makes the layout independent of
    packing; checked on its own it holds even when a compiler column is missing."""
    val = dict(zip(labels, values))
    wide, problems = set(), []
    for s, members in structs:
        has = False
        for mbr, typ in members:
            if typ in WIDE or (typ.startswith("struct ") and typ.split()[1] in wide):
                has = True
                off = val[f"{s}.{mbr} offset"]
                if off % 8:
                    problems.append(f"{s}.{mbr} ({typ}) at offset {off}, not a multiple of 8")
        if has:
            wide.add(s)
            size = val[f"{s} sizeof"]
            if size % 8:
                problems.append(f"struct {s} contains a u64 but sizeof is {size}, not a multiple of 8")
    return problems


def gen(api_h, out_c):
    structs = parse_structs(Path(api_h).read_text())
    ent = entries(structs)
    if len(ent) >= 4096:
        raise SystemExit("abi_layout: too many entries for the 12-bit tag")
    lines = [
        "/* Generated by tools/gen/abi_layout.py from api.h; do not edit, do not commit. */",
        '#include "nv50core/api.h"',
        "/* offsetof without <stddef.h>: the VxD and 16-bit builds run with -zl. The",
        "   (char *)0 arithmetic is a constant expression in GCC and Open Watcom. */",
        "#define ABI_OFF(T, m) ((u32)((char *)&((T *)0)->m - (char *)0))",
        "#define ABI_E(i, v)   (((u32)(i) << 20) | (u32)(v))",
        "extern const u32 nv50_abi_layout[];",
        "const u32 nv50_abi_layout[] = {",
        f"    0x{MARKER[0]:08X}ul, 0x{MARKER[1]:08X}ul, {len(ent)}ul,",
    ]
    for i, (label, expr) in enumerate(ent):
        lines.append(f"    ABI_E({i}, {expr}),   /* {label} */")
    lines.append("};")
    Path(out_c).write_text("\n".join(lines) + "\n")
    return ent


# ------------------------------------------------------------------ objects

def omf_segments(data):
    """Concatenate LEDATA payloads per segment index (OMF, Watcom .obj)."""
    segs, pos = {}, 0
    while pos + 3 <= len(data):
        rtype = data[pos]
        rlen = struct.unpack_from("<H", data, pos + 1)[0]
        body = data[pos + 3:pos + 3 + rlen - 1]   # last byte is the checksum
        pos += 3 + rlen
        if rtype in (0xA0, 0xA1):
            idx, p = body[0], 1
            if idx & 0x80:
                idx, p = ((idx & 0x7F) << 8) | body[1], 2
            if rtype == 0xA0:
                off, p = struct.unpack_from("<H", body, p)[0], p + 2
            else:
                off, p = struct.unpack_from("<I", body, p)[0], p + 4
            buf = segs.setdefault(idx, bytearray())
            if len(buf) < off:
                buf.extend(b"\0" * (off - len(buf)))
            buf[off:off + len(body) - p] = body[p:]
        elif rtype in (0xA2, 0xA3):
            raise SystemExit("abi_layout: OMF LIDATA record found; extractor does not expand it")
        if rtype in (0x8A, 0x8B):   # MODEND
            break
    return list(segs.values())


def _index(body, i):
    """OMF index field: one byte, or two when the high bit is set."""
    return i + (2 if body[i] & 0x80 else 1)


def omf_symbols(path):
    """(imported names, exported names) of an OMF object: EXTDEF 0x8C and
    PUBDEF 0x90/0x91. Local LEXTDEF/LPUBDEF records (static) are skipped."""
    data, pos, ext, pub = Path(path).read_bytes(), 0, [], []
    while pos + 3 <= len(data):
        rtype = data[pos]
        rlen = struct.unpack_from("<H", data, pos + 1)[0]
        body = data[pos + 3:pos + 3 + rlen - 1]
        pos += 3 + rlen
        if rtype == 0x8C:
            i = 0
            while i < len(body):
                n = body[i]
                ext.append(body[i + 1:i + 1 + n].decode("latin-1"))
                i = _index(body, i + 1 + n)            # type index
        elif rtype in (0x90, 0x91):
            grp_zero = body[0] == 0
            i = _index(body, 0)                        # group index
            seg_zero = body[i] == 0
            i = _index(body, i)                        # segment index
            if grp_zero and seg_zero:
                i += 2                                 # absolute frame
            while i < len(body):
                n = body[i]
                pub.append(body[i + 1:i + 1 + n].decode("latin-1"))
                i += 1 + n + (4 if rtype == 0x91 else 2)
                i = _index(body, i)                    # type index
        if rtype in (0x8A, 0x8B):
            break
    return ext, pub


def find_table(blobs):
    mark = struct.pack("<II", *MARKER)
    for b in blobs:
        i = bytes(b).find(mark)
        if i < 0:
            continue
        n = struct.unpack_from("<I", b, i + 8)[0]
        words = struct.unpack_from(f"<{n}I", b, i + 12)
        vals = []
        for k, w in enumerate(words):
            if w >> 20 != k:
                raise SystemExit(f"abi_layout: entry {k} has tag {w >> 20}: table corrupt or split")
            vals.append(w & 0xFFFFF)
        return vals
    return None


def extract(obj):
    data = Path(obj).read_bytes()
    if data[:1] in (b"\x80", b"\x88"):   # THEADR / COMENT: OMF
        vals = find_table(omf_segments(data))
    else:                                 # ELF and COFF keep section data contiguous
        vals = find_table([data])
    if vals is None:
        raise SystemExit(f"abi_layout: no layout table in {obj}")
    return vals


def compare(names_file, pairs, api_h=None):
    labels = Path(names_file).read_text().splitlines()
    cols = []
    for p in pairs:
        tag, obj = p.split("=", 1)
        v = extract(obj)
        if len(v) != len(labels):
            raise SystemExit(f"abi_layout: {tag}: {len(v)} values, expected {len(labels)}")
        cols.append((tag, v))
    bad = 0
    ref_tag, ref = cols[0]
    if api_h is not None:
        for prob in alignment_problems(parse_structs(Path(api_h).read_text()), labels, ref):
            print(f"abi_layout: ALIGN {prob} ({ref_tag})")
            bad += 1
    for tag, v in cols[1:]:
        for i, label in enumerate(labels):
            if v[i] != ref[i]:
                print(f"abi_layout: MISMATCH {label}: {ref_tag}={ref[i]} {tag}={v[i]}")
                bad += 1
    nstructs = sum(1 for l in labels if l.endswith(" sizeof"))
    tags = ", ".join(t for t, _ in cols)
    if bad:
        print(f"abi_layout: {bad} problems (MISMATCH/ALIGN) across {tags}")
        return 1
    rule = f"; u64 alignment rule holds ({ref_tag})" if api_h is not None else ""
    print(f"abi_layout: {nstructs} structs, {len(labels)} values identical across {tags}{rule}")
    return 0


def main(argv):
    if len(argv) == 4 and argv[1] == "gen":
        ent = gen(argv[2], argv[3])
        Path(argv[3]).with_suffix(".names").write_text("\n".join(l for l, _ in ent) + "\n")
        return 0
    if len(argv) in (3, 4) and argv[1] == "extract":
        vals = extract(argv[2])
        labels = Path(argv[3]).read_text().splitlines() if len(argv) == 4 else [str(i) for i in range(len(vals))]
        for l, v in zip(labels, vals):
            print(f"{l} {v}")
        return 0
    if len(argv) >= 5 and argv[1] == "compare" and argv[2] == "--api":
        return compare(argv[4], argv[5:], api_h=argv[3])
    if len(argv) >= 4 and argv[1] == "compare":
        return compare(argv[2], argv[3:])
    print(__doc__.split("Usage:")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
