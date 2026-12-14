#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_imports.py - audit a Win32 PE's imports against Windows 98 SE (docs/architecture.md direction 17).

Subcommands:

  imports PE                 print the PE's imports, one "DLL NAME" per line
                             (by-ordinal imports as "DLL #N")
  exports DLL                print a DLL's exports, one per line: every name,
                             then "#N" for every ordinal; this is how the
                             per-DLL lists are made from the real system
  check PE [--exports DIR] [--deny FILE] [--only-dlls A,B,..] [--max-subsystem M.N] [--allow-tls]
                             fail on any import that is
                               - not exported by DIR/<dll>.txt (when --exports
                                 is given; a missing list is a failure too)
                               - listed in a deny file ("DLL NAME  # reason")
                               - from a DLL not named by --only-dlls (when
                                 given). nv50hal.dll needs this: it lives in
                                 the shared arena with ONE import table, patched
                                 by whichever process loaded it first, so it may
                                 import only from DLLs that sit at one address
                                 in every process (kernel32, user32). An import
                                 from msvcrt.dll (per process, private arena)
                                 jumps into nothing in a second DirectDraw
                                 process: docs/history/hardware-2026-12-13.md 2026-11-03.
                             and on a PE header Win98 should not see:
                               - a TLS directory (DESIGN 17: no TLS callbacks;
                                 also static TLS in a LoadLibrary'd DLL does not
                                 work before Vista)
                               - a subsystem version above --max-subsystem
                                 (default 4.0, what Windows 95/98 binaries carry)

Making the export lists from the Win98 SE VM (once, then commit them under
tools/win98/exports/win98se/): copy C:\\WINDOWS\\SYSTEM\\KERNEL32.DLL, USER32.DLL,
GDI32.DLL, ADVAPI32.DLL, MSVCRT.DLL and DDRAW.DLL out of the guest (the
transfer disk or the SMB share, docs/environment.md), then

  for d in kernel32 user32 gdi32 advapi32 msvcrt ddraw; do
      python3 -I tools/gen/check_imports.py exports $d.dll > tools/win98/exports/win98se/$d.txt
  done

(`i686-w64-mingw32-objdump -p KERNEL32.DLL` shows the same table under
"[Ordinal/Name Pointer] Table"; this script reads the PE directly so the
lists are exact and need no cleanup.) Names are compared case-sensitively,
DLL names case-insensitively.

The PE parsing follows the Microsoft PE/COFF specification (optional
header, data directories 0 export, 1 import, 9 TLS, 13 delay import).
"""
import re
import struct
import sys
from pathlib import Path


class PE:
    def __init__(self, path):
        self.path = Path(path)
        d = self.data = self.path.read_bytes()
        if d[:2] != b"MZ":
            raise SystemExit(f"check_imports: {path}: not an MZ/PE file")
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if d[pe:pe + 4] != b"PE\0\0":
            raise SystemExit(f"check_imports: {path}: no PE signature (NE/LE files are not Win32 PEs)")
        nsec, = struct.unpack_from("<H", d, pe + 6)
        optsz, = struct.unpack_from("<H", d, pe + 20)
        opt = pe + 24
        magic, = struct.unpack_from("<H", d, opt)
        if magic == 0x10B:
            self.image_base, = struct.unpack_from("<I", d, opt + 28)
            dd = opt + 96
        elif magic == 0x20B:
            self.image_base, = struct.unpack_from("<Q", d, opt + 24)
            dd = opt + 112
        else:
            raise SystemExit(f"check_imports: {path}: unknown optional header magic {magic:#x}")
        self.os_version = struct.unpack_from("<HH", d, opt + 40)
        self.subsys_version = struct.unpack_from("<HH", d, opt + 48)
        self.subsystem, self.dll_chars = struct.unpack_from("<HH", d, opt + 68)
        ndirs, = struct.unpack_from("<I", d, dd - 4)
        self.dirs = [struct.unpack_from("<II", d, dd + 8 * i) for i in range(min(ndirs, 16))]
        self.sections = []
        for i in range(nsec):
            s = opt + optsz + 40 * i
            name = d[s:s + 8].rstrip(b"\0").decode("latin-1")
            vsize, va, rawsz, rawptr = struct.unpack_from("<IIII", d, s + 8)
            self.sections.append((name, va, max(vsize, rawsz), rawptr, rawsz))

    def dir(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def off(self, rva):
        for _, va, size, ptr, rawsz in self.sections:
            if va <= rva < va + size:
                if rva - va >= rawsz:
                    raise SystemExit(f"check_imports: {self.path}: RVA {rva:#x} in uninitialised data")
                return ptr + rva - va
        raise SystemExit(f"check_imports: {self.path}: RVA {rva:#x} outside every section")

    def cstr(self, rva):
        o = self.off(rva)
        return self.data[o:self.data.index(b"\0", o)].decode("latin-1")

    def _thunks(self, rva):
        out = []
        while True:
            t, = struct.unpack_from("<I", self.data, self.off(rva))
            if t == 0:
                return out
            out.append(f"#{t & 0xFFFF}" if t & 0x80000000 else self.cstr(t + 2))
            rva += 4

    def imports(self):
        """[(dll, name)]; by-ordinal imports have name '#N'. Includes delay imports."""
        res = []
        rva, size = self.dir(1)
        if rva:
            o = self.off(rva)
            while True:
                oft, _, _, name, ft = struct.unpack_from("<IIIII", self.data, o)
                if name == 0 and ft == 0:
                    break
                dll = self.cstr(name)
                res += [(dll, n) for n in self._thunks(oft or ft)]
                o += 20
        rva, size = self.dir(13)
        if rva:
            o = self.off(rva)
            while True:
                attrs, name, _, _, intab = struct.unpack_from("<IIIII", self.data, o)
                if name == 0:
                    break
                fix = 0 if attrs & 1 else self.image_base   # old-style delay descriptors hold VAs
                dll = self.cstr(name - fix)
                res += [(dll, n) for n in self._thunks(intab - fix)]
                o += 32
        return res

    def exports(self):
        rva, size = self.dir(0)
        if not rva:
            return []
        o = self.off(rva)
        (_, _, _, _, _, base, nfunc, nnames, afunc, anames, aords) = struct.unpack_from("<IIHHIIIIIII", self.data, o)
        names = []
        for i in range(nnames):
            nrva, = struct.unpack_from("<I", self.data, self.off(anames + 4 * i))
            names.append(self.cstr(nrva))
        ords = []
        for i in range(nfunc):
            frva, = struct.unpack_from("<I", self.data, self.off(afunc + 4 * i))
            if frva:
                ords.append(f"#{base + i}")
        return names + ords

    def tls(self):
        rva, size = self.dir(9)
        if not rva:
            return None
        o = self.off(rva)
        callbacks_va, = struct.unpack_from("<I", self.data, o + 12)
        cbs = 0
        if callbacks_va:
            p = callbacks_va - self.image_base
            while struct.unpack_from("<I", self.data, self.off(p))[0]:
                cbs += 1
                p += 4
        return cbs


def load_deny(path):
    deny = {}
    for ln in Path(path).read_text().splitlines():
        body, _, why = ln.partition("#")
        f = body.split()
        if not f:
            continue
        if len(f) != 2:
            raise SystemExit(f"check_imports: {path}: bad line '{ln}' (want 'DLL NAME  # reason')")
        deny[(f[0].lower(), f[1])] = why.strip()
    return deny


def check(argv):
    pe_path, exports_dir, deny_file, max_sub, allow_tls, only = None, None, None, (4, 0), False, None
    it = iter(argv)
    for a in it:
        if a == "--exports":
            exports_dir = Path(next(it))
        elif a == "--deny":
            deny_file = next(it)
        elif a == "--max-subsystem":
            m = re.match(r"(\d+)\.(\d+)$", next(it))
            max_sub = (int(m.group(1)), int(m.group(2)))
        elif a == "--allow-tls":
            allow_tls = True
        elif a == "--only-dlls":
            only = {d.strip().lower() for d in next(it).split(",") if d.strip()}
        elif pe_path is None:
            pe_path = a
        else:
            raise SystemExit(f"check_imports: unexpected argument {a}")
    pe = PE(pe_path)
    problems = []
    imps = pe.imports()
    if exports_dir:
        lists = {}
        for dll in sorted({d.lower() for d, _ in imps}):
            f = exports_dir / (Path(dll).stem + ".txt")
            if not f.is_file():
                problems.append(f"imports from {dll}, but there is no export list {f}")
                continue
            lists[dll] = set(f.read_text().split())
        for dll, name in imps:
            ex = lists.get(dll.lower())
            if ex is not None and name not in ex:
                problems.append(f"{dll} {name}: not exported by {exports_dir}/{Path(dll).stem.lower()}.txt")
    if only is not None:
        for dll in sorted({d.lower() for d, _ in imps} - only):
            names = sorted(n for d, n in imps if d.lower() == dll)
            problems.append(f"imports from {dll} ({', '.join(names)}), but only {', '.join(sorted(only))} may be imported")
    if deny_file:
        deny = load_deny(deny_file)
        for dll, name in imps:
            why = deny.get((dll.lower(), name))
            if why is not None:
                problems.append(f"{dll} {name}: denylisted ({why})")
    tls = pe.tls()
    if tls is not None and not allow_tls:
        problems.append(f"TLS directory present ({tls} callbacks); DESIGN 17 forbids TLS callbacks "
                        "(the MinGW default DLL startup adds one: link with -nostartfiles)")
    if tuple(pe.subsys_version) > max_sub:
        problems.append(f"subsystem version {pe.subsys_version[0]}.{pe.subsys_version[1]} "
                        f"> {max_sub[0]}.{max_sub[1]}")
    for p in problems:
        print(f"check_imports: {pe.path.name}: {p}")
    ndll = len({d.lower() for d, _ in imps})
    if problems:
        print(f"check_imports: {pe.path.name}: {len(problems)} problem(s)")
        return 1
    print(f"check_imports: {pe.path.name}: {len(imps)} imports from {ndll} DLLs ok"
          f"{'' if exports_dir else ' (no export lists given: denylist and header checks only)'}")
    return 0


def main(argv):
    if len(argv) == 3 and argv[1] == "imports":
        for dll, name in PE(argv[2]).imports():
            print(dll, name)
        return 0
    if len(argv) == 3 and argv[1] == "exports":
        for n in PE(argv[2]).exports():
            print(n)
        return 0
    if len(argv) >= 3 and argv[1] == "check":
        return check(argv[2:])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
