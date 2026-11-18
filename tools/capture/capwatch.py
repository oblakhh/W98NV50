#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""capwatch.py - watch capd's stream for frames in which a fixed part of the
picture is not where it belongs (a one-frame glitch a single capshot never
catches), without recording the stream.

    capwatch.py --box X,Y,W,H [--ref FRAME] [--seconds N] [--thresh T]
                [--out DIR] [--max-saved K] [--dir CAPDIR]

A client of tools/vm/capd.py's stream.sock (never a second reader of the
device). Every frame is decoded at a quarter of its size (JPEG draft mode)
and the box (in full-frame pixels, e.g. a game's status bar) compared with
the same box of the reference: FRAME (a capshot picture), or without --ref
the first frame received. A frame whose mean absolute difference over the
box is above T (0-255, default 40) is counted and, up to K (default 12),
saved to DIR as glitch-NNNNNN.jpg together with the frame before it
(prev-NNNNNN.jpg); nothing else is kept. Prints one line per flagged frame
and a summary: frames seen, the stream's rate, the frames capd skipped for
this client, the flagged ones, and the histogram of the differences.

The capture card delivers about 30 frames a second of a 60 Hz picture, so
about every second displayed frame is seen: a glitch that lasts one
displayed frame is caught about half the time.

Needs Pillow. Standard library otherwise.
"""
import argparse
import io
import os
import socket
import sys
import time

from PIL import Image, ImageChops, ImageStat

SOI = b"\xff\xd8"
EOI = b"\xff\xd9"


def frames(sock, until):
    """JPEG files from the concatenated stream until the time is up."""
    buf = b""
    sock.settimeout(2.0)
    while time.time() < until:
        try:
            d = sock.recv(1 << 20)
        except socket.timeout:
            yield None
            continue
        if not d:
            return
        buf += d
        while True:
            a = buf.find(SOI)
            if a < 0:
                buf = b""
                break
            b = buf.find(EOI, a + 2)
            if b < 0:
                buf = buf[a:]
                break
            yield buf[a:b + 2]
            buf = buf[b + 2:]


def small(jpg):
    im = Image.open(io.BytesIO(jpg))
    im.draft("RGB", (im.size[0] // 4, im.size[1] // 4))
    scale = Image.open(io.BytesIO(jpg)).size[0] / im.size[0] if im.size[0] else 4
    return im.convert("RGB"), scale


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--box", required=True, help="X,Y,W,H in full-frame pixels")
    ap.add_argument("--ref")
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--thresh", type=float, default=40)
    ap.add_argument("--out", default=".")
    ap.add_argument("--max-saved", type=int, default=12)
    ap.add_argument("--dir", default=os.environ.get("CAP_DIR") or
                    os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "nvlegacy-cap"))
    a = ap.parse_args()
    x, y, w, h = (int(v) for v in a.box.split(","))
    os.makedirs(a.out, exist_ok=True)

    ref = None
    if a.ref:
        with open(a.ref, "rb") as f:
            data = f.read()
        if data[:2] == SOI:
            im, sc = small(data)
        else:                               # a PNG from capshot: scale it down the same way
            full = Image.open(io.BytesIO(data)).convert("RGB")
            im, sc = full.resize((full.size[0] // 4, full.size[1] // 4)), 4
        ref = im.crop((int(x / sc), int(y / sc), int((x + w) / sc), int((y + h) / sc)))

    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.connect(os.path.join(a.dir, "stream.sock"))
    except OSError as e:
        print(f"capwatch: no capd stream in {a.dir}: {e}", file=sys.stderr)
        return 3
    t0 = time.time()
    n = flagged = saved = gaps = 0
    hist = [0] * 8                          # difference 0-9, 10-19, 20-39, 40-59, 60-79, 80-119, 120-179, 180+
    edges = (10, 20, 40, 60, 80, 120, 180)
    prev = None
    for jpg in frames(s, t0 + a.seconds):
        if jpg is None:
            gaps += 1
            continue
        try:
            im, sc = small(jpg)
        except Exception as e:              # a cut frame
            print(f"capwatch: frame {n}: {e}")
            continue
        box = im.crop((int(x / sc), int(y / sc), int((x + w) / sc), int((y + h) / sc)))
        if ref is None:
            ref = box
        d = sum(ImageStat.Stat(ImageChops.difference(box, ref)).mean) / 3.0
        k = 0
        while k < len(edges) and d >= edges[k]:
            k += 1
        hist[k] += 1
        if d > a.thresh:
            flagged += 1
            print(f"capwatch: frame {n} at {time.time() - t0:7.2f} s: box differs by {d:.1f}")
            if saved < a.max_saved:
                with open(os.path.join(a.out, f"glitch-{n:06d}.jpg"), "wb") as f:
                    f.write(jpg)
                if prev is not None:
                    with open(os.path.join(a.out, f"prev-{n:06d}.jpg"), "wb") as f:
                        f.write(prev)
                saved += 1
        prev = jpg
        n += 1
    dt = time.time() - t0
    print(f"capwatch: {n} frames in {dt:.1f} s ({n / dt if dt else 0:.1f} a second), {gaps} gap(s) of 2 s without one, "
          f"{flagged} flagged (above {a.thresh:g}), {saved} saved to {a.out}")
    print("capwatch: differences 0-9: %d, 10-19: %d, 20-39: %d, 40-59: %d, 60-79: %d, 80-119: %d, 120-179: %d, 180+: %d"
          % tuple(hist))
    return 0


if __name__ == "__main__":
    sys.exit(main())
