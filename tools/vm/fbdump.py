#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""fbdump.py - read a surface out of the running guest as a PNG, exactly.

    fbdump.py [--sock PATH] [--phys] ADDR WIDTH HEIGHT PITCH BPP OUT.png

ADDR is a guest linear address (hex), e.g. a surface's fpVidMem from the
HAL log (`flip chain surface`, `CreateSurfaceEx ... fpVidMem`). BPP is 16
(R5G6B5) or 32 (X8R8G8B8). QEMU's `memsave` reads through the guest's page
tables, so any shared-arena mapping works, including nv50core's BAR1
window (0x80038000 = VRAM 0 in our guest), which reads the card's VRAM
through the passed-through BAR. That gives the pixels of a flip-chain
buffer or a render target without the webcam (2026-11-03: EnvCube's front
buffer turned out white while its back buffer held right frames, which a
photo of the monitor could only show as a washed-out blend).

--phys: ADDR is a guest physical address, read with `pmemsave`, e.g.
the passed-through card's BAR1 (`hmp "info pci"`, the 256 MB prefetchable
BAR): VBEMP's desktop is at its base (1024x768x32: `--phys E0000000 1024
768 4096 32`), nv50's native desktop 1 MiB in. That shows a guest's
screen before rcagent runs there, e.g. while the driver is installed on a
fresh guest (docs/testing.md "Fresh install"). Windows' own VGA driver's
16-colour mode is planar and does not come out this way.

No dependencies beyond the standard library; the PNG is written by hand.
"""
import os
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vmctl import DEFAULT_SOCK, Monitor  # noqa: E402


def png(path, w, h, rows):
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b"".join(b"\0" + r for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def convert(data, w, h, pitch, bpp):
    rows = []
    for y in range(h):
        line = data[y * pitch:y * pitch + w * (bpp // 8)]
        out = bytearray(w * 3)
        if bpp == 16:
            for x, (v,) in enumerate(struct.iter_unpack("<H", line)):
                out[3 * x] = ((v >> 11) & 31) * 255 // 31
                out[3 * x + 1] = ((v >> 5) & 63) * 255 // 63
                out[3 * x + 2] = (v & 31) * 255 // 31
        else:
            for x in range(w):
                b, g, r = line[4 * x], line[4 * x + 1], line[4 * x + 2]
                out[3 * x:3 * x + 3] = bytes((r, g, b))
        rows.append(bytes(out))
    return rows


def main(argv):
    sock = DEFAULT_SOCK
    phys = False
    while len(argv) > 1 and argv[1] in ("--sock", "--phys"):
        if argv[1] == "--phys":
            phys = True
            argv = argv[:1] + argv[2:]
        elif len(argv) > 2:
            sock = argv[2]
            argv = argv[:1] + argv[3:]
        else:
            break
    if len(argv) != 7 or argv[5] not in ("16", "32"):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    addr, w, h, pitch, bpp = int(argv[1], 16), int(argv[2]), int(argv[3]), int(argv[4]), int(argv[5])
    size = pitch * (h - 1) + w * (bpp // 8)
    fd, tmp = tempfile.mkstemp(suffix=".bin")
    os.close(fd)
    try:
        verb = "pmemsave" if phys else "memsave"
        reply = Monitor(sock).cmd(f'{verb} 0x{addr:x} {size} "{tmp}"')
        data = open(tmp, "rb").read()
        if len(data) != size:
            print(f"fbdump: memsave gave {len(data)} of {size} bytes: {reply}", file=sys.stderr)
            return 1
    finally:
        os.unlink(tmp)
    png(argv[6], w, h, convert(data, w, h, pitch, bpp))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
