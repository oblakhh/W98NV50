#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_version.py - the release version agrees with itself (`make test`).

core/include/nv50core/version.h is the one place the version is kept; the
binaries take it from there at build time. The places that cannot include a
header and keep a copy, checked here:

- version.h itself: W98NV50_VERSION_STR and W98NV50_VERSION_RC spell the
  four numbers W98NV50_VERSION_MAJOR/MINOR/PATCH/BUILD (the string leaves
  out the build number);
- drv16/nv50.inf: DriverVer's version is the four numbers, its date a
  valid mm/dd/yyyy;
- RELEASE-NOTES.md (the kit's RELNOTES.TXT) names the version near
  its top (the first 12 lines): the newest release's section. The other
  documents name no release, so they need no update when it changes.

The name (W98NV50_NAME_STR, "W98NV50") is checked the same way: the
INF's Provider string, the version resources that cannot include the
header's string in their text (drv16/res/display.rcv, hal32/version.rc),
and the first 12 lines of README.md, INSTALL.md and RELEASE-NOTES.md. The registry key and the kit's
folder carry the name too and are not checked.

The cards: every PCI ID in the INF's [Models] has its model name in
[Strings], and README.md's "Supported cards" table names each ID
(10DE:xxxx), so the README lists the cards the INF installs on.

Usage: python3 -I tools/gen/check_version.py [repository root]
Prints the version; exits non-zero on a mismatch.
"""
import re
import sys
from pathlib import Path

DOCS = ("README.md", "RELEASE-NOTES.md", "INSTALL.md")


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
    hdr = (root / "core/include/nv50core/version.h").read_text()
    defs = dict(re.findall(r"^#define\s+(W98NV50_(?:VERSION|NAME)_\w+)\s+(.+?)\s*(?:/\*.*)?$", hdr, re.M))
    errors = []
    try:
        nums = [int(defs["W98NV50_VERSION_" + k]) for k in ("MAJOR", "MINOR", "PATCH", "BUILD")]
    except (KeyError, ValueError) as e:
        print(f"check_version: version.h: a number is missing or not decimal ({e})")
        return 1
    want_str = '"%d.%d.%d"' % tuple(nums[:3])
    want_rc = "%d,%d,%d,%d" % tuple(nums)
    if defs.get("W98NV50_VERSION_STR") != want_str:
        errors.append(f"version.h: W98NV50_VERSION_STR is {defs.get('W98NV50_VERSION_STR')}, the numbers say {want_str}")
    if defs.get("W98NV50_VERSION_RC", "").replace(" ", "") != want_rc:
        errors.append(f"version.h: W98NV50_VERSION_RC is {defs.get('W98NV50_VERSION_RC')}, the numbers say {want_rc}")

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

    name = defs.get("W98NV50_NAME_STR", "").strip('"')
    if not name:
        errors.append("version.h: no W98NV50_NAME_STR")
    else:
        m = re.search(r'^Provider\s*=\s*"([^"]*)"', inf, re.M)
        if not m or m.group(1) != name:
            errors.append(f"drv16/nv50.inf: the Provider string is {m.group(1) if m else None}, version.h says {name}")
        for rc in ("drv16/res/display.rcv", "hal32/version.rc"):
            text = (root / rc).read_text(errors="replace")
            if not re.search(r'ProductName.*"' + re.escape(name) + " ", text) and \
               not re.search(r'VER_PRODUCTNAME_STR\s+"' + re.escape(name) + " ", text):
                errors.append(f"{rc}: the product name does not start with {name}")

    models = re.findall(r"^%([\w.]+)%\s*=\s*NV50\s*,\s*PCI\\(VEN_10DE&DEV_[0-9A-F]{4})\s*$", inf, re.M)
    if not models:
        errors.append("drv16/nv50.inf: no %Model%=NV50, PCI\\VEN_10DE&DEV_xxxx line in [Models]")
    readme_path = root / "README.md"
    readme = readme_path.read_text(errors="replace").upper()
    for key, pci in models:
        if not re.search(r"^" + re.escape(key) + r'\s*=\s*"([^"]*)"', inf, re.M):
            errors.append(f"drv16/nv50.inf: {pci}'s model {key} has no string in [Strings]")
        dev = "10DE:" + pci[-4:]
        if dev not in readme:
            errors.append(f"README.md: the INF installs on {dev}, the Supported cards table does not name it")

    ver = "%d.%d.%d" % tuple(nums[:3])
    for doc in DOCS:
        head = (root / doc).read_text(errors="replace").splitlines()[:12]
        if doc == "RELEASE-NOTES.md" and \
           not any(re.search(r"(?<![\d.])" + re.escape(ver) + r"(?![\d])", line) for line in head):
            errors.append(f"{doc}: the version {ver} is not in its first 12 lines")
        if name and not any(name in line for line in head):
            errors.append(f"{doc}: the name {name} is not in its first 12 lines")

    for e in errors:
        print("check_version: " + e)
    if errors:
        return 1
    print(f"== {name} {ver}: version.h, the INF, the version resources, the release notes and the README's cards agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
