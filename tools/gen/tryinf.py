#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tryinf.py - the kit's second INF, TRY\\NV50TRY.INF: W98NV50 for the
graphics cards it is not confirmed on (INSTALL.md section 10).

    python3 -I tools/gen/tryinf.py [--root DIR] OUT

install/baremetal.sh makes it when it builds the kit, from drv16/nv50.inf
and the boards of core/board.c, so the two INFs cannot drift apart:
NV50TRY.INF is the main INF with these changes and no others.

- The comment at its top says what it is and where it comes from.
- [Models] lists the boards core/board.c marks not confirmed, in the
  table's order, in place of the main INF's.
- [Strings] names them "NVIDIA <model> (W98NV50, not confirmed)" in place
  of the main INF's model names.
- [SourceDisksFiles] finds the driver's files one folder up: the INF sits
  in the kit's TRY\\ folder and the files in the kit's own (SUBDIR).

Every section that installs something, [NV50] and the sections it names,
stays byte for byte, and so do [Version], [Manufacturer] and the other
strings. tools/gen/check_version.py (make test) checks that, that the two
INFs share no PCI ID and that INSTALL.md section 10 lists each of the
second INF's cards. The second INF sits in its own folder because Windows
98's driver wizard reads every INF of the folder it is shown: next to
NV50.INF it would offer the cards not confirmed to anyone who installs the
driver.

Functions for check_version.py: boards(root), sections(text), generate(root).
"""
import argparse
import re
import sys
from pathlib import Path

BOARD_RE = re.compile(r'^\s*\{\s*0x([0-9a-fA-F]{4})u?\s*,\s*"([^"]+)"\s*,\s*([01])\s*\},', re.M)
MODEL_RE = re.compile(r"^%([\w.]+)%\s*=\s*NV50\s*,\s*PCI\\VEN_10DE&DEV_([0-9A-Fa-f]{4})\s*$")
# the driver's files, as [SourceDisksFiles] finds them from TRY\ (one folder up)
SUBDIR = ".."
NAME = "NV50TRY.INF"

HEADER = """\
; NV50TRY.INF - W98NV50 for the graphics cards it is not confirmed on yet
; (INSTALL.TXT section 10). Trying one is your choice: the driver has not
; run on these cards, and it may not start on yours. NV50.INF one folder
; up holds the cards it is confirmed on.
;
; Made by tools/gen/tryinf.py from drv16/nv50.inf and the cards of
; core/board.c when the kit is built: it installs the same files from the
; folder above this one, and the same registry entries.
"""


def boards(root):
    """[(device ID as 4 hex digits in capitals, name, confirmed)] from core/board.c, in its order."""
    text = (Path(root) / "core/board.c").read_text(errors="replace")
    return [(dev.upper(), name, conf == "1") for dev, name, conf in BOARD_RE.findall(text)]


def sections(text):
    """[(name or None for the lines before the first section, [lines])], line ends dropped."""
    out = [(None, [])]
    for line in text.splitlines():
        m = re.match(r"^\[([^\]]+)\]\s*$", line)
        if m:
            out.append((m.group(1), []))
        else:
            out[-1][1].append(line)
    return out


def models(lines):
    """[(string key, device ID)] of a [Models] section's lines."""
    return [(m.group(1), m.group(2).upper()) for m in (MODEL_RE.match(l) for l in lines) if m]


def generate(root):
    """The second INF's text (LF line ends; the kit gets CR LF)."""
    root = Path(root)
    main = (root / "drv16/nv50.inf").read_text(errors="replace")
    secs = sections(main)
    main_keys = set()
    for name, lines in secs:
        if name == "Models":
            main_keys = {k for k, _ in models(lines)}
    if not main_keys:
        raise SystemExit("tryinf.py: drv16/nv50.inf has no %Model%=NV50, PCI\\VEN_10DE&DEV_xxxx line in [Models]")
    tries = [(dev, name) for dev, name, conf in boards(root) if not conf]
    if not tries:
        raise SystemExit("tryinf.py: core/board.c has no card that is not confirmed")
    out = []
    for name, lines in secs:
        if name is None:
            # the main INF's comment goes, a blank line before the first section stays
            out += HEADER.splitlines()
            out += [""]
            continue
        out.append("[%s]" % name)
        if name == "Models":
            out += ["%%NV%s.DeviceDesc%%=NV50, PCI\\VEN_10DE&DEV_%s" % (dev, dev) for dev, _ in tries]
            out += [l for l in lines if not MODEL_RE.match(l) and not l.strip()]
        elif name == "SourceDisksFiles":
            for l in lines:
                m = re.match(r"^([\w.]+)\s*=\s*(\d+)\s*$", l)
                out.append("%s=%s,%s" % (m.group(1), m.group(2), SUBDIR) if m else l)
        elif name == "Strings":
            body = [l for l in lines if l.split("=", 1)[0].strip() not in main_keys]
            while body and not body[-1].strip():
                body.pop()
            out += body
            out += ['NV%s.DeviceDesc="NVIDIA %s (W98NV50, not confirmed)"' % (dev, nm) for dev, nm in tries]
        else:
            out += lines
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument("out")
    a = ap.parse_args()
    Path(a.out).write_text(generate(a.root))
    return 0


if __name__ == "__main__":
    sys.exit(main())
