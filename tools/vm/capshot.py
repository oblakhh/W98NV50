#!/usr/bin/env python3
"""capshot.py - one frame of the GTS 250's output from the USB capture card, as a PNG.

    capshot.py OUT.png [--dev /dev/videoN] [--skip N] [--raw]

The capture card (MacroSilicon MS2130, "C1-1 USB3 Video") sits on the
card's DVI-I port 1 through a DVI-to-HDMI cable. DVI sends RGB without an
AVI InfoFrame, and the capture card takes it for YCbCr: black arrives as
RGB (0, 133, 0) (docs/hw/STATUS.md 2026-11-06). Its JPEG planes are the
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
    d = os.environ.get("CAP_DIR") or os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "nvlegacy-cap")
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


def main(argv):
    args = argv[1:]
    dev, skip, raw, out = "/dev/video0", 60, False, None
    while args:
        a = args.pop(0)
        if a == "--dev":
            dev = args.pop(0)
        elif a == "--skip":
            skip = int(args.pop(0))
        elif a == "--raw":
            raw = True
        elif out is None:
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
