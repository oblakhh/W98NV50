#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""w9xfix.py - post-link fixes Open Watcom's wlink output needs for Windows 9x.

Our replacement for the two fixlink modes vmdisp9x uses (JHRobotics/fixlink,
docs/toolchain.md "nv50core.vxd: build recipe that loads"); the file formats
are public (LE: the IBM/Microsoft linear executable format, NE: the Windows
3.x new executable).

  vxd FILE.vxd      LE: every object gets the EXECUTABLE flag (0x0004) and
                    relocation base address 0. wlink's `system win_vxd`
                    output has neither, and VMM refuses to load it; a VxD is
                    flat, so every object starts at linear base 0.
  expver FILE M.N   NE: set the expected Windows version (header +0x3E),
                    what RC's -40 does; wrc has no such option. Display
                    drivers want 4.0 (vmdisp9x: fixlink -40).
  check-vxd FILE    exit 1 unless every LE object is executable with base 0
  shared FILE.dll   PE: mark every section shared (IMAGE_SCN_MEM_SHARED),
                    fixlink -shared, emulating MS link /SECTION:...,S. With
                    an image base in the shared arena (above 0x80000000)
                    Windows 9x then maps one copy of the DLL at the same
                    address in every process, which a DirectDraw HAL needs:
                    DirectDraw keeps its callback addresses in one driver
                    object for all processes (docs/toolchain.md).
  check-shared FILE exit 1 unless every PE section is shared

All of them print what they found. Self-test: tools/gen/tests/test_gen_tools.py.
"""
import struct
import sys

LE_OBJ_EXECUTABLE = 0x0004


def le_header(d):
    if d[:2] != b"MZ":
        raise SystemExit("not an MZ executable")
    off, = struct.unpack_from("<I", d, 0x3C)
    if d[off:off + 2] != b"LE":
        raise SystemExit("no LE header")
    objtab, nobj = struct.unpack_from("<II", d, off + 0x40)
    return off, objtab, nobj


def le_objects(d):
    off, objtab, nobj = le_header(d)
    out = []
    for i in range(nobj):
        p = off + objtab + 24 * i
        vsize, base, flags, pgidx, npages, _res = struct.unpack_from("<IIIIII", d, p)
        out.append({"index": i + 1, "pos": p, "vsize": vsize, "base": base, "flags": flags, "pages": npages})
    return out


def fix_vxd(path):
    d = bytearray(open(path, "rb").read())
    changed = 0
    for o in le_objects(d):
        nf = o["flags"] | LE_OBJ_EXECUTABLE
        if o["base"] != 0 or nf != o["flags"]:
            struct.pack_into("<II", d, o["pos"] + 4, 0, nf)
            changed += 1
        print(f"{path}: object {o['index']}: size {o['vsize']:#x} base {o['base']:#x} -> 0, "
              f"flags {o['flags']:#06x} -> {nf:#06x}")
    open(path, "wb").write(d)
    return 0


def check_vxd(path):
    bad = [o for o in le_objects(open(path, "rb").read())
           if o["base"] != 0 or not o["flags"] & LE_OBJ_EXECUTABLE]
    for o in bad:
        print(f"{path}: object {o['index']} base {o['base']:#x} flags {o['flags']:#06x}: run w9xfix.py vxd")
    if not bad:
        print(f"{path}: ok")
    return 1 if bad else 0


def set_expver(path, ver):
    major, _, minor = ver.partition(".")
    v = (int(major) << 8) | int(minor or 0)
    d = bytearray(open(path, "rb").read())
    if d[:2] != b"MZ":
        raise SystemExit("not an MZ executable")
    off, = struct.unpack_from("<I", d, 0x3C)
    if d[off:off + 2] != b"NE":
        raise SystemExit("no NE header")
    old, = struct.unpack_from("<H", d, off + 0x3E)
    struct.pack_into("<H", d, off + 0x3E, v)
    open(path, "wb").write(d)
    print(f"{path}: expected Windows version {old >> 8}.{old & 0xFF:02d} -> {v >> 8}.{v & 0xFF:02d}")
    return 0


IMAGE_SCN_MEM_SHARED = 0x10000000


def pe_sections(d):
    """(table offset, [(name, characteristics)]) of a PE image."""
    if d[:2] != b"MZ":
        raise SystemExit("not an MZ executable")
    off, = struct.unpack_from("<I", d, 0x3C)
    if d[off:off + 4] != b"PE\0\0":
        raise SystemExit("no PE header")
    nsec, = struct.unpack_from("<H", d, off + 6)
    optsize, = struct.unpack_from("<H", d, off + 20)
    table = off + 24 + optsize
    secs = []
    for i in range(nsec):
        e = table + 40 * i
        name = d[e:e + 8].rstrip(b"\0").decode("ascii", "replace")
        ch, = struct.unpack_from("<I", d, e + 36)
        secs.append((name, ch))
    return table, secs


def fix_shared(path):
    d = bytearray(open(path, "rb").read())
    table, secs = pe_sections(d)
    for i, (name, ch) in enumerate(secs):
        struct.pack_into("<I", d, table + 40 * i + 36, ch | IMAGE_SCN_MEM_SHARED)
        print(f"{path}: section {name}: {ch:08x} -> {ch | IMAGE_SCN_MEM_SHARED:08x}")
    open(path, "wb").write(d)
    return 0


def check_shared(path):
    _, secs = pe_sections(open(path, "rb").read())
    bad = [n for n, ch in secs if not ch & IMAGE_SCN_MEM_SHARED]
    for n in bad:
        print(f"{path}: section {n} is not shared")
    return 1 if bad else 0


def main(argv):
    if len(argv) == 2 and argv[0] == "vxd":
        return fix_vxd(argv[1])
    if len(argv) == 2 and argv[0] == "check-vxd":
        return check_vxd(argv[1])
    if len(argv) == 2 and argv[0] == "shared":
        return fix_shared(argv[1])
    if len(argv) == 2 and argv[0] == "check-shared":
        return check_shared(argv[1])
    if len(argv) == 3 and argv[0] == "expver":
        return set_expver(argv[1], argv[2])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
