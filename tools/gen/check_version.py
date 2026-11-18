#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_version.py - the release version agrees with itself (`make test`).

core/include/nv50core/version.h is the one place the version is kept; the
binaries take it from there at build time. The places that cannot include a
header and keep a copy, checked here:

- version.h itself: NVLEGACY_VERSION_STR and NVLEGACY_VERSION_RC spell the
  four numbers NVLEGACY_VERSION_MAJOR/MINOR/PATCH/BUILD (the string leaves
  out the build number);
- drv16/nv50.inf: DriverVer's version is the four numbers, its date a
  valid mm/dd/yyyy;
- the user documents name the version near their top (the first 12
  lines): README.md, RELEASE-NOTES.md, install/README.md (the kit's
  README.TXT) and install/BAREMETAL.md (its GUIDE.TXT).

Usage: python3 -I tools/gen/check_version.py [repository root]
Prints the version; exits non-zero on a mismatch.
"""
import re
import sys
from pathlib import Path

DOCS = ("README.md", "RELEASE-NOTES.md", "install/README.md", "install/BAREMETAL.md")


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
    hdr = (root / "core/include/nv50core/version.h").read_text()
    defs = dict(re.findall(r"^#define\s+(NVLEGACY_VERSION_\w+)\s+(.+?)\s*(?:/\*.*)?$", hdr, re.M))
    errors = []
    try:
        nums = [int(defs["NVLEGACY_VERSION_" + k]) for k in ("MAJOR", "MINOR", "PATCH", "BUILD")]
    except (KeyError, ValueError) as e:
        print(f"check_version: version.h: a number is missing or not decimal ({e})")
        return 1
    want_str = '"%d.%d.%d"' % tuple(nums[:3])
    want_rc = "%d,%d,%d,%d" % tuple(nums)
    if defs.get("NVLEGACY_VERSION_STR") != want_str:
        errors.append(f"version.h: NVLEGACY_VERSION_STR is {defs.get('NVLEGACY_VERSION_STR')}, the numbers say {want_str}")
    if defs.get("NVLEGACY_VERSION_RC", "").replace(" ", "") != want_rc:
        errors.append(f"version.h: NVLEGACY_VERSION_RC is {defs.get('NVLEGACY_VERSION_RC')}, the numbers say {want_rc}")

    inf = (root / "drv16/nv50.inf").read_text(errors="replace")
    m = re.search(r"^DriverVer\s*=\s*(\d\d)/(\d\d)/(\d{4})\s*,\s*([\d.]+)\s*$", inf, re.M)
    if not m:
        errors.append("drv16/nv50.inf: no DriverVer=mm/dd/yyyy,a.b.c.d line")
    else:
        month, day = int(m.group(1)), int(m.group(2))
        if not (1 <= month <= 12 and 1 <= day <= 31):
            errors.append(f"drv16/nv50.inf: DriverVer's date {m.group(1)}/{m.group(2)}/{m.group(3)} is not mm/dd/yyyy")
        want_inf = "%d.%d.%d.%d" % tuple(nums)
        if m.group(4) != want_inf:
            errors.append(f"drv16/nv50.inf: DriverVer's version is {m.group(4)}, version.h says {want_inf}")

    ver = "%d.%d.%d" % tuple(nums[:3])
    for doc in DOCS:
        head = (root / doc).read_text(errors="replace").splitlines()[:12]
        if not any(re.search(r"(?<![\d.])" + re.escape(ver) + r"(?![\d])", line) for line in head):
            errors.append(f"{doc}: the version {ver} is not in its first 12 lines")

    for e in errors:
        print("check_version: " + e)
    if errors:
        return 1
    print(f"== version {ver}: version.h, the INF's DriverVer and the user documents agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
