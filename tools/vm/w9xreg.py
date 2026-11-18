#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""w9xreg.py - read a Windows 9x registry file (SYSTEM.DAT / USER.DAT) on the host.

    w9xreg.py FILE [SUBSTRING]

prints every key whose path contains SUBSTRING (case-insensitive; all keys
when omitted) with its values, regedit-style. Get the file out of the VM
with tools/vm/vmget.sh WINDOWS/SYSTEM.DAT (docs/environment.md "Looking inside
the guest"). Keys a display driver install touches:

    System\\CurrentControlSet\\Services\\Class\\Display\\NNNN   (drv, minivdd, MODES)
    Enum\\PCI\\VEN_10DE&DEV_0615...                               (Driver = Display\\NNNN)
    Config\\0001\\Display\\Settings                               (BitsPerPixel, Resolution)

Format ("CREG", Windows 95/98/ME): a 32-byte header, an RGKN block of
28-byte key nodes linked by parent/child/sibling offsets, then RGDB blocks
holding each key's name and values, matched to the nodes by (block, id).
Verified against the Win98 SE VM's SYSTEM.DAT (2026-11-01).
"""
import struct
import sys

REG_SZ, REG_BINARY, REG_DWORD = 1, 3, 4


def load(path):
    d = open(path, "rb").read()
    if d[:4] != b"CREG":
        raise SystemExit(f"{path}: not a Windows 9x registry file (no CREG magic)")
    rgdb_off, = struct.unpack_from("<I", d, 8)
    nblocks, = struct.unpack_from("<H", d, 0x10)
    kn = 0x20
    if d[kn:kn + 4] != b"RGKN":
        raise SystemExit(f"{path}: no RGKN block at 0x20")
    root, = struct.unpack_from("<I", d, kn + 8)
    recs, off = {}, rgdb_off
    for _ in range(nblocks):
        if d[off:off + 4] != b"RGDB":
            raise SystemExit(f"{path}: expected RGDB at {off:#x}")
        size, = struct.unpack_from("<I", d, off + 4)
        p, end = off + 0x20, off + size
        while p + 20 <= end:
            rsize, kid, blk, used, nlen, nval, _ = struct.unpack_from("<IHHIHHI", d, p)
            if rsize == 0:
                break
            if kid != 0xFFFF and used >= 20:
                name = d[p + 20:p + 20 + nlen].decode("latin-1")
                q, vals = p + 20 + nlen, []
                for _ in range(nval):
                    vt, _u, vnl, vdl = struct.unpack_from("<IIHH", d, q)
                    vals.append((vt, d[q + 12:q + 12 + vnl].decode("latin-1"), d[q + 12 + vnl:q + 12 + vnl + vdl]))
                    q += 12 + vnl + vdl
                recs[(blk, kid)] = (name, vals)
            p += rsize
        off += size
    return d, kn, root, recs


def fmt(vt, data):
    if vt == REG_SZ:
        return '"' + data.rstrip(b"\0").decode("latin-1") + '"'
    if vt == REG_DWORD and len(data) == 4:
        return "dword:%08x" % struct.unpack("<I", data)
    return "hex(%d):%s" % (vt, data.hex(","))


def walk(d, kn, root, recs, want):
    none = 0xFFFFFFFF
    seen, stack = set(), [(root, "")]          # pre-order: a key, its subtree, then its siblings
    while stack:
        o, path = stack.pop()
        if o == none or o in seen:
            continue
        seen.add(o)
        _inuse, _hash, _free, _parent, child, sib, kid, blk = struct.unpack_from("<IIIIIIHH", d, kn + o)
        name, vals = recs.get((blk, kid), ("", []))
        p = f"{path}\\{name}" if path else name
        if want is None or want in p.lower():
            print(f"[{p}]")
            for vt, vn, vd in vals:
                print(f"  {'@' if not vn else chr(34) + vn + chr(34)}={fmt(vt, vd)}")
        stack.append((sib, path))
        stack.append((child, p))


def main(argv):
    if not 1 <= len(argv) <= 2:
        print(__doc__, file=sys.stderr)
        return 2
    walk(*load(argv[0]), argv[1].lower() if len(argv) == 2 else None)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
