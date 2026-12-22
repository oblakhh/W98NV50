#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""capshot.py - one frame of the GTS 250's output from the USB capture card, as a PNG.

    capshot.py OUT.png [--dev /dev/videoN] [--skip N] [--frame auto|ycbcr|gbr] [--raw]

The capture card (MacroSilicon MS2130, "C1-1 USB3 Video") sits on the
card's DVI-I port 1 through a DVI-to-HDMI cable. DVI sends RGB without an
AVI InfoFrame, and the capture card takes it for YCbCr: black arrives as
RGB (0, 133, 0) (docs/history/hardware-2026-12-13.md 2026-11-06). Its JPEG planes are the
original channels, Y = G, Cb = B, Cr = R, so this script decodes the
frame to its raw planes with ffmpeg and puts them back together as RGB
(R and B at half horizontal resolution: the JPEG is 4:2:2). --raw keeps
ffmpeg's own (wrong) conversion, for comparison.

--skip drops the first frames (default 60, 2 s): for about a second after
the device is opened the card sends its own "no signal" picture (flat
grey 7, purple after the plane swap) even when the GTS 250 is sending;
25 frames were too few, 35 enough (2026-11-06). A frame that is still the
no-signal picture is reported and exits 3. The frame is 1920x1080, the card's scaled picture of whatever mode
the GTS 250 sends. Needs ffmpeg; no Python dependencies.

The plane swap is applied only when the frame is not real YCbCr (over a
tenth of its samples out of the RGB gamut, looks_ycbcr): with the
dongle's EDID seen at POST (stream open while the VM starts) the colours
arrive right (2026-11-08). The guess fails on a picture of saturated colours,
which fits no reading well: disp-set's test bars over HDMI are real YCbCr and
came out with their colours swapped. --frame says what the frame is: ycbcr
(real, no swap), gbr (the channels as planes, swapped back), auto (the guess,
the default).

While tools/vm/capview.sh holds the device (a person watching), the frame
comes from its latest.jpg instead: the first one written after the call
(the file is fresh: under 2 s old). --skip does not apply then.
"""
import os
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fbdump import png  # noqa: E402

W, H = 1920, 1080


def viewer_frame():
    """A copy of the first frame capview.sh writes after now, or None when
    no viewer runs (its latest.jpg missing or older than 2 s)."""
    d = os.environ.get("CAP_DIR") or os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "w98nv50-cap")
    f = os.path.join(d, "latest.jpg")
    try:
        t0 = os.stat(f).st_mtime
    except OSError:
        return None
    if time.time() - t0 > 2.0:
        return None
    for _ in range(100):                # a newer frame: 30 a second
        time.sleep(0.02)
        try:
            if os.stat(f).st_mtime > t0:
                break
        except OSError:
            pass
    fd, copy = tempfile.mkstemp(suffix=".jpg")
    os.close(fd)
    with open(f, "rb") as a, open(copy, "wb") as b:   # the viewer renames a new one in; this one stays whole
        b.write(a.read())
    return copy


def looks_ycbcr(y, cb, cr):
    """Are these samples real (full-range, JFIF) YCbCr, or the planes G, B, R?

    Real YCbCr from the device converts to RGB inside 0..255 (give or take
    the JPEG's ringing at edges); the swapped planes mostly do not: black
    as (Y, Cb, Cr) = (0, 0, 0) gives R = -179, Windows' teal and white fall
    out as well. Chroma alone fooled the earlier tests: saturated colour
    bars have real chroma near 0 (2026-11-08), and a dark-blue picture's
    near-black samples have a real Cb far from 128 (Jedi Knight II's menu,
    2026-11-29). Mid greys fit both readings and give the same colours
    either way."""
    out = 0
    for yy, b, r in zip(y, cb, cr):
        b -= 128
        r -= 128
        rr = yy + 1.402 * r
        gg = yy - 0.344136 * b - 0.714136 * r
        bb = yy + 1.772 * b
        if min(rr, gg, bb) < -40 or max(rr, gg, bb) > 295:
            out += 1
    return out * 10 < len(y)    # under a tenth out of gamut: real YCbCr


def main(argv):
    args = argv[1:]
    dev, skip, raw, frame, out = "/dev/video0", 60, False, "auto", None
    while args:
        a = args.pop(0)
        if a == "--dev":
            dev = args.pop(0)
        elif a == "--skip":
            skip = int(args.pop(0))
        elif a == "--raw":
            raw = True
        elif a == "--frame" and args and args[0] in ("auto", "ycbcr", "gbr"):
            frame = args.pop(0)
        elif out is None and not a.startswith("--"):
            out = a
        else:
            print(__doc__.strip(), file=sys.stderr)
            return 2
    if out is None:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    fd, tmp = tempfile.mkstemp(suffix=".yuv")
    os.close(fd)
    shared = viewer_frame()
    try:
        fmt = "rgb24" if raw else "yuvj444p"
        if shared:
            src = ["-i", shared]
            sel = ["-frames:v", "1"]
        else:
            src = ["-f", "v4l2", "-input_format", "mjpeg", "-video_size", f"{W}x{H}", "-framerate", "30", "-i", dev]
            sel = ["-vf", f"select=eq(n\\,{skip})", "-frames:v", "1"]
        r = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error"] + src + sel +
                           ["-pix_fmt", fmt, "-f", "rawvideo", "-y", tmp], capture_output=True, text=True, timeout=60)
        d = open(tmp, "rb").read()
    finally:
        os.unlink(tmp)
        if shared:
            os.unlink(shared)
    n = W * H
    if len(d) != 3 * n:
        print(f"capshot: got {len(d)} bytes, not {3 * n}: {r.stderr.strip()}", file=sys.stderr)
        return 1
    y, cb, cr = d[0:n:997], d[n:2 * n:997], d[2 * n:3 * n:997]
    nosignal = not raw and max(y) <= 8 and all(abs(v - 128) <= 4 for v in cb + cr)
    # Is the picture really YCbCr? When the VBIOS saw the dongle's EDID at
    # POST (the stream was open) it sends the picture as to an HDMI display
    # and the colours arrive right; otherwise the planes are G, B, R. Real
    # chroma near 0 is rare (saturated blue-free or red-free colours only);
    # swapped planes have it wherever blue or red is low: black, green,
    # Windows' teal (2026-11-08).
    if not raw and not nosignal:
        if frame == "ycbcr" or (frame == "auto" and looks_ycbcr(y, cb, cr)):
            raw = True
            r = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "yuvj444p",
                                "-s", f"{W}x{H}", "-i", "-", "-pix_fmt", "rgb24", "-f", "rawvideo", "-"],
                               input=d, capture_output=True, timeout=60)
            d = r.stdout
            if len(d) != 3 * n:
                print("capshot: YCbCr to RGB failed", file=sys.stderr)
                return 1
    if raw:
        rgb = d
    else:
        rgb = bytearray(3 * n)
        rgb[0::3] = d[2 * n:3 * n]      # R from Cr
        rgb[1::3] = d[0:n]              # G from Y
        rgb[2::3] = d[n:2 * n]          # B from Cb
    png(out, W, H, [bytes(rgb[r * W * 3:(r + 1) * W * 3]) for r in range(H)])
    if nosignal:
        print("capshot: the capture card shows its no-signal picture (more --skip?)", file=sys.stderr)
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
