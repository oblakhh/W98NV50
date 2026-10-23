#!/usr/bin/env python3
"""check_portable.py - enforce the Open Watcom/GCC C99 subset in the portable directories.

Flags: '//' comments in .h files, 'inline' without the __inline spelling,
designated initialisers ('.field =' inside braces at statement level is
hard to detect cheaply, so only the obvious '{ .' pattern), and <stdint.h>
includes outside types.h. Exits non-zero on any finding.
Usage: python3 -I tools/gen/check_portable.py core shader pushbuf
"""
import re, sys
from pathlib import Path

SKIP = {"linux_vfio.c", "win9x_vxd.c"}   # OS layer files may use host features
findings = []

for d in sys.argv[1:]:
    for p in Path(d).rglob("*.[ch]"):
        if p.name in SKIP or "tests" in p.parts or "interp" in p.parts:
            continue
        text = p.read_text(errors="replace")
        if p.suffix == ".h" and re.search(r"(?m)^\s*//", text):
            findings.append(f"{p}: '//' comment in header")
        if re.search(r"\binline\b", text) and "__inline" not in text:
            findings.append(f"{p}: use __inline, not inline")
        if re.search(r"\{\s*\.\w+\s*=", text):
            findings.append(f"{p}: designated initialiser")
        if "<stdint.h>" in text and p.name != "types.h":
            findings.append(f"{p}: include nv50core/types.h instead of <stdint.h>")
        if re.search(r"\balloca\s*\(|__builtin_", text):
            findings.append(f"{p}: compiler builtin")

for f in findings:
    print("portable:", f)
sys.exit(1 if findings else 0)
