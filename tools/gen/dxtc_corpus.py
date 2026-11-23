#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dxtc_corpus.py - images for `make dxtc-check` (tools/gen/dxtc_check.c) from
a game's archives: the TGA and JPEG textures of Quake III-engine .pk3 files
(zip archives), as PAM files (P7, RGB_ALPHA, 8 bits).

    python3 -I tools/gen/dxtc_corpus.py OUTDIR COUNT ARCHIVE...
    make dxtc-check DXTC_CORPUS=OUTDIR

COUNT images are taken evenly from the sorted list of the archives'
textures under textures/, models/ and gfx/ (the same ones every run), each
whole (no scaling). Nothing is written but OUTDIR's .pam files; game data
stays out of the repository (the corpus lives under the gitignored tmp/).
Needs Pillow.
"""
import io
import os
import sys
import zipfile


def main(argv):
    if len(argv) < 4:
        sys.stderr.write(__doc__)
        return 2
    out, count = argv[1], int(argv[2])
    try:
        from PIL import Image
    except ImportError:
        sys.stderr.write("dxtc_corpus.py: needs Pillow (python3-pil)\n")
        return 1
    found = []
    for arc in argv[3:]:
        with zipfile.ZipFile(arc) as z:
            for name in z.namelist():
                low = name.lower()
                if low.endswith((".tga", ".jpg")) and low.startswith(("textures/", "models/", "gfx/")):
                    found.append((arc, name))
    found.sort()
    if not found:
        sys.stderr.write("dxtc_corpus.py: no textures in the archives\n")
        return 1
    step = max(1, len(found) // count)
    os.makedirs(out, exist_ok=True)
    written = 0
    for arc, name in found[::step][:count]:
        with zipfile.ZipFile(arc) as z:
            data = z.read(name)
        try:
            img = Image.open(io.BytesIO(data)).convert("RGBA")
        except Exception as e:  # an image Pillow cannot read: skipped, said
            sys.stderr.write("dxtc_corpus.py: %s: %s\n" % (name, e))
            continue
        w, h = img.size
        if w > 4096 or h > 4096:
            continue
        base = name.replace("/", "_").rsplit(".", 1)[0] + ".pam"
        with open(os.path.join(out, base), "wb") as f:
            f.write(b"P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n" % (w, h))
            f.write(img.tobytes())
        written += 1
    print("dxtc_corpus.py: %d of %d textures into %s" % (written, len(found), out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
