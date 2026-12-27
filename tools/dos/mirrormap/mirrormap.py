#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mirrormap.py OUT.MAP ANGLE [WIDTH] - a test level for Duke Nukem 3D: a mirror
in front of the player.

One room, 8192 units square, the player 2048 in front of its east wall.
ANGLE 0 faces that wall, 1024 the other way. The mirror is WIDTH wide, in
the wall's middle, or the whole wall. Copy the file beside DUKE3D.EXE and
start it with

    DUKE3D /ns /nm -map OUT.MAP

512 is a mirror small enough that the game reads it back from the card
(docs/software.md "Duke Nukem 3D in a full-screen DOS box").

The format is the Build engine's map version 7. A mirror is a one-way wall
with the overlay tile 560, and an empty sector behind it.
"""
import struct, sys
out, ang = sys.argv[1], int(sys.argv[2])
S = 8192
M = int(sys.argv[3]) if len(sys.argv) > 3 else S     # the mirror's width, in the middle of the east wall
def sector(first, n, c, f, ct, ft):
    return struct.pack('<hhiihhhhbBBBhhbBBBBBhhh', first, n, c, f, 0, 0, ct, 0, 0, 0, 0, 0, ft, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1)
def wall(x, y, p2, nw=-1, ns=-1, cstat=0, pic=293, over=0):
    return struct.pack('<iihhhhhhbBBBBBhhh', x, y, p2, nw, ns, cstat, pic, over, 0, 0, 32, 16, 0, 0, 0, 0, -1)
lo, hi = S // 2 - M // 2, S // 2 + M // 2
pts = [(0, 0, 293), (S, 0, 297)] + ([(S, lo, -1), (S, hi, 297)] if M < S else []) + [(S, S, 298), (0, S, 357)]
k = 2 if M < S else 1                                   # the mirror's wall
n = len(pts); w = []
for i, (x, y, pic) in enumerate(pts):
    w.append(wall(x, y, (i + 1) % n, n, 1, 32 | 1, 297, 560) if i == k else wall(x, y, (i + 1) % n, pic=pic))
back = [(S, hi), (S, lo), (S, -S), (4 * S, -S), (4 * S, 2 * S), (S, 2 * S)]
for i, (x, y) in enumerate(back):
    w.append(wall(x, y, n + (i + 1) % 6, *((k, 0) if i == 0 else (-1, -1))))
secs = [sector(0, n, -49152, 0, 181, 191), sector(n, 6, -49152, 0, 181, 191)]
assert all(len(s) == 40 for s in secs) and all(len(x) == 32 for x in w)
d = struct.pack('<iiiihh', 7, S - 2048, S // 2, -(38 << 8), ang, 0)
d += struct.pack('<h', len(secs)) + b''.join(secs) + struct.pack('<h', len(w)) + b''.join(w) + struct.pack('<h', 0)
open(out, 'wb').write(d); print(out, len(d))
