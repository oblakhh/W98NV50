#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_ne.py - audit a Win16 NE module (nv50.drv) before Windows 98 sees it.

Subcommands:

  dump NE          header, segment table, module references, and the fixups
                   of every segment grouped by kind and target
  check NE...      fail on what makes KERNEL's LoadModule refuse a module
                   before its entry point runs (BOOTLOG.TXT then says
                   "LoadFail = x.drv Failure code is 0000" and nothing the
                   driver logs ever appears):
                     - a fixup into a segment that is not in the segment
                       table (Open Watcom 2.0 makes one for
                       `__based(__segname("_TEXT"))`, docs/toolchain.md
                       "16-bit NE fixups")
                     - an imported fixup whose module index is outside the
                       module reference table
                     - a fixup chain that leaves its segment or loops
                     - an entry-table entry for a segment that does not exist
                     - segment data or fixup records outside the file
                     - a version resource whose block lengths do not match
                       its data (Explorer then shows no Version tab)
                   --min-expver M.N also fails a lower expected Windows
                   version (vmdisp9x sets 4.0 with fixlink -40).

Self-tests: tools/gen/tests/test_gen_tools.py (synthetic modules) and
tools/gen/watcom_check.py step 6 (a real wcc/wlink build of the idiom).
"""
import struct
import sys
from collections import Counter

SRC_TYPES = {0: "LOBYTE", 2: "SEGMENT", 3: "FAR_ADDR", 5: "OFFSET", 11: "FAR48", 13: "OFFSET32"}
TGT_KINDS = ("internal", "ordinal", "name", "osfixup")


class NEError(Exception):
    pass


class NE:
    def __init__(self, path):
        self.path = str(path)
        with open(path, "rb") as f:
            self.d = f.read()
        d = self.d
        if len(d) < 0x40 or d[:2] != b"MZ":
            raise NEError("not an MZ executable")
        self.ne, = struct.unpack_from("<I", d, 0x3C)
        if self.ne + 0x40 > len(d) or d[self.ne:self.ne + 2] != b"NE":
            raise NEError("no NE header")
        h = struct.unpack_from("<BBHHIHHHHIIHHHHHHHHIHHHBBHHHH", d, self.ne + 2)
        (self.linkver, _rev, self.enttab, self.entlen, _crc, self.flags, self.autodata, self.heap,
         self.stack, self.csip, self.sssp, self.nseg, self.nmod, _nrnamsz, self.segtab, self.rsrctab,
         self.resntab, self.modtab, self.imptab, _nrestab, _nmovent, self.align, _nres, self.os,
         self.flags2, _gangoff, _ganglen, _swaparea, self.expver) = h
        if self.align == 0:
            self.align = 9
        self.segs = []
        for i in range(self.nseg):
            off, ln, fl, minalloc = struct.unpack_from("<HHHH", d, self.ne + self.segtab + 8 * i)
            self.segs.append({"num": i + 1, "file": off << self.align, "len": (ln or 0x10000) if off else ln,
                              "flags": fl, "minalloc": minalloc or 0x10000})
        self.mods = []
        for i in range(self.nmod):
            o, = struct.unpack_from("<H", d, self.ne + self.modtab + 2 * i)
            p = self.ne + self.imptab + o
            self.mods.append(d[p + 1:p + 1 + d[p]].decode("latin-1"))

    def fixups(self, seg):
        """(srctype, flags, offset, a, b) records of one segment, [] if none."""
        if not seg["flags"] & 0x100 or not seg["file"]:
            return []
        p = seg["file"] + seg["len"]
        if p + 2 > len(self.d):
            raise NEError(f"segment {seg['num']}: fixup count beyond end of file")
        n, = struct.unpack_from("<H", self.d, p)
        if p + 2 + 8 * n > len(self.d):
            raise NEError(f"segment {seg['num']}: {n} fixup records run past end of file")
        return [struct.unpack_from("<BBHHH", self.d, p + 2 + 8 * k) for k in range(n)]

    def entries(self):
        """(ordinal, segment) for every used entry-table entry; 0xFF means movable."""
        out, p, end, ordinal = [], self.ne + self.enttab, self.ne + self.enttab + self.entlen, 1
        while p < end:
            count, kind = self.d[p], self.d[p + 1] if p + 1 < len(self.d) else 0
            p += 2
            if count == 0:
                break
            if kind == 0:
                ordinal += count
                continue
            size = 6 if kind == 0xFF else 3
            for k in range(count):
                seg = self.d[p + size * k + 3] if kind == 0xFF else kind
                out.append((ordinal + k, seg))
            ordinal += count
            p += size * count
        return out

    def target(self, ft, a, b):
        kind = TGT_KINDS[ft & 3]
        if kind == "internal":
            seg = a & 0xFF
            return kind, ("movable-entry %d" % b) if seg == 0xFF else "seg%d:%04x" % (seg, b)
        if kind == "ordinal":
            return kind, "%s.%d" % (self.mods[a - 1] if 0 < a <= self.nmod else "?mod%d" % a, b)
        if kind == "name":
            return kind, "%s!name@%#x" % (self.mods[a - 1] if 0 < a <= self.nmod else "?mod%d" % a, b)
        return kind, "os%d" % a

    def resource(self, rtype, rid):
        """(file offset, length) of resource rtype/rid (numeric, high bit set), or None."""
        d, p = self.d, self.ne + self.rsrctab
        if self.rsrctab == self.resntab:
            return None
        shift, = struct.unpack_from("<H", d, p)
        p += 2
        while p + 8 <= len(d):
            t, n = struct.unpack_from("<HH", d, p)
            if t == 0:
                break
            p += 8
            for k in range(n):
                off, ln, _fl, i = struct.unpack_from("<HHHH", d, p + 12 * k)
                if t == rtype and i == rid:
                    return off << shift, ln << shift
            p += 12 * n
        return None

    def version_problems(self):
        """The Win16 VERSIONINFO (RT_VERSION 1): every block inside its parent,
        the children filling it, every string value ending in its NUL. Open
        Watcom's wrc writes a string value rounded down to an even byte count
        while its wValueLength counts the NUL, so a string of an even number
        of characters loses its NUL and every block after it sits where the
        lengths do not say: VERSION.DLL then finds nothing and Explorer shows
        no Version tab (drv16/res/display.rcv)."""
        r = self.resource(0x8010, 0x8001)
        if r is None:
            return []
        d, base, size = self.d, r[0], r[1]
        out = []

        def walk(o, end, path, depth):
            while o < end:
                if o + 4 > end:
                    out.append(f"version resource: {path}: {end - o} stray bytes")
                    return
                ln, vl = struct.unpack_from("<HH", d, o)
                z = d.find(b"\0", o + 4, o + ln if ln else end)
                if ln < 5 or o + ln > end or z < 0:
                    out.append(f"version resource: {path}: a block at +{o - base} of length {ln} "
                               f"does not fit in {end - o} bytes")
                    return
                key = d[o + 4:z].decode("latin-1")
                v = base + ((z + 1 - base + 3) & ~3)
                if depth == 0:
                    walk(base + ((v + vl - base + 3) & ~3), o + ln, key, 1)
                elif key in ("StringFileInfo", "VarFileInfo") or (depth == 2 and path == "StringFileInfo"):
                    walk(v, o + ln, path + "\\" + key if depth > 1 else key, depth + 1)
                elif path.startswith("StringFileInfo") and (vl == 0 or v + vl > o + ln or d[v + vl - 1] != 0):
                    out.append(f"version resource: {path}\\{key}: the value's {vl} bytes do not end in its NUL "
                               "(wrc: a string of an even length needs an explicit \"\\0\")")
                o += (ln + 3) & ~3
                if depth == 0:
                    return

        root, = struct.unpack_from("<H", d, base)
        if root > size:
            out.append(f"version resource: VS_VERSION_INFO says {root} bytes, the resource has {size}")
        walk(base, min(base + root, len(d)), "", 0)
        return out

    def problems(self, min_expver=None):
        out = self.version_problems()
        for s in self.segs:
            if s["file"] and s["file"] + s["len"] > len(self.d):
                out.append(f"segment {s['num']}: data {s['file']:#x}+{s['len']:#x} beyond end of file")
                continue
            try:
                recs = self.fixups(s)
            except NEError as e:
                out.append(str(e))
                continue
            for st, ft, off, a, b in recs:
                kind = ft & 3
                where = f"segment {s['num']} fixup at {off:#06x} ({SRC_TYPES.get(st, 'type %d' % st)})"
                if kind == 0 and (a & 0xFF) != 0xFF and not 0 < (a & 0xFF) <= self.nseg:
                    out.append(f"{where}: target segment {a & 0xFF} is not in the segment table "
                               f"({self.nseg} segments); LoadModule fails with code 0")
                elif kind in (1, 2) and not 0 < a <= self.nmod:
                    out.append(f"{where}: module index {a} outside the module table ({self.nmod} modules)")
                if not ft & 4:          # not additive: offset starts a chain through the segment
                    seen, o = set(), off
                    while o != 0xFFFF:
                        if o in seen or o + 2 > s["len"]:
                            out.append(f"{where}: fixup chain {'loops' if o in seen else 'leaves the segment'} at {o:#06x}")
                            break
                        seen.add(o)
                        o, = struct.unpack_from("<H", self.d, s["file"] + o)
        for ordinal, seg in self.entries():
            if not 0 < seg <= self.nseg:
                out.append(f"entry @{ordinal}: segment {seg} is not in the segment table")
        if min_expver is not None and self.expver < min_expver:
            out.append(f"expected Windows version {self.expver >> 8}.{self.expver & 0xFF:02d} "
                       f"below {min_expver >> 8}.{min_expver & 0xFF:02d}")
        return out

    def dump(self):
        print(f"{self.path}: NE linker {self.linkver}, flags {self.flags:04x}, autodata {self.autodata}, "
              f"heap {self.heap:#x}, stack {self.stack:#x}, entry {self.csip >> 16}:{self.csip & 0xFFFF:04x}, "
              f"expver {self.expver >> 8}.{self.expver & 0xFF:02d}, align {self.align}")
        for s in self.segs:
            fl = s["flags"]
            attrs = ["DATA" if fl & 1 else "CODE", "MOVABLE" if fl & 0x10 else "FIXED"]
            attrs += [n for bit, n in ((0x40, "PRELOAD"), (0x100, "RELOCS"), (0x1000, "DISCARDABLE")) if fl & bit]
            print(f"  seg {s['num']}: file {s['file']:#x} len {s['len']:#x} minalloc {s['minalloc']:#x} "
                  f"{' '.join(attrs)}")
        print(f"  modules: {', '.join(self.mods) or '-'}")
        for s in self.segs:
            recs = self.fixups(s)
            if not recs:
                continue
            c = Counter()
            for st, ft, off, a, b in recs:
                kind, tgt = self.target(ft, a, b)
                if kind == "internal" and tgt.startswith("movable"):
                    tgt = "movable-entry"
                c[(SRC_TYPES.get(st, "type%d" % st), kind + ("+add" if ft & 4 else ""), tgt)] += 1
            print(f"  seg {s['num']} fixups: {len(recs)}")
            for (st, kind, tgt), n in sorted(c.items()):
                print(f"    {st:<9} {kind:<13} {tgt:<24} x{n}")


def parse_ver(s):
    major, _, minor = s.partition(".")
    return (int(major) << 8) | int(minor or 0)


def check(args):
    files, min_expver, i = [], None, 0
    while i < len(args):
        if args[i] == "--min-expver":
            min_expver = parse_ver(args[i + 1])
            i += 2
        else:
            files.append(args[i])
            i += 1
    if not files:
        print("check_ne: check needs at least one NE file", file=sys.stderr)
        return 2
    bad = 0
    for f in files:
        try:
            probs = NE(f).problems(min_expver)
        except (NEError, OSError, struct.error) as e:
            probs = [f"unreadable: {e}"]
        for p in probs:
            print(f"{f}: {p}")
        bad += bool(probs)
        if not probs:
            print(f"{f}: ok")
    return 1 if bad else 0


def main(argv):
    if len(argv) >= 2 and argv[0] == "dump":
        for f in argv[1:]:
            NE(f).dump()
        return 0
    if argv and argv[0] == "check":
        return check(argv[1:])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
