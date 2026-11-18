#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""compare.py golden.png actual.png [threshold] - image diff for the Direct3D tests.
Prints the mean absolute per-channel difference and the fraction of pixels
over 8/255; exits 1 if the mean exceeds threshold (default 2.0).
Requires Pillow (apt install python3-pil). Resizes actual to golden's size
to tolerate capture-dongle scaling; a real pass compares at native size."""
import sys
from PIL import Image, ImageChops, ImageStat

g = Image.open(sys.argv[1]).convert("RGB")
a = Image.open(sys.argv[2]).convert("RGB").resize(g.size)
thr = float(sys.argv[3]) if len(sys.argv) > 3 else 2.0
d = ImageChops.difference(g, a)
mean = sum(ImageStat.Stat(d).mean) / 3
bad = sum(1 for px in d.getdata() if max(px) > 8) / (g.size[0] * g.size[1])
print(f"mean diff {mean:.2f}, {bad*100:.2f}% pixels > 8")
sys.exit(0 if mean <= thr else 1)
