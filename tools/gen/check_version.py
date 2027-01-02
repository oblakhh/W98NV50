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
- hal32/nv50hal.rc adds 10 to the major number of the HAL's
  FILEVERSION, the driver version games see;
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
core/board.c's table marks exactly those IDs confirmed, and the INF's
model names are the table's ("NVIDIA <name> (W98NV50)"). The kit's
second INF, TRY\\NV50TRY.INF (tools/gen/tryinf.py makes it from the main
INF and the table), offers the cards the table marks not confirmed: its
IDs are not in the main INF, each has its name in the table, INSTALL.md
section 10 lists each ID, and the two INFs differ only in the comment at
the top, [Models], the model strings and [SourceDisksFiles]'s folder.

Usage: python3 -I tools/gen/check_version.py [repository root]
Prints the version; exits non-zero on a mismatch.
"""
import importlib.util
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

    if not re.search(r"^#define\s+VER_FILEMAJOR\s+\(10 \+ W98NV50_VERSION_MAJOR\)",
                     (root / "hal32/nv50hal.rc").read_text(), re.M):
        errors.append("hal32/nv50hal.rc: VER_FILEMAJOR is not (10 + W98NV50_VERSION_MAJOR)")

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

    errors += check_boards(root, inf, models)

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
    print(f"== {name} {ver}: version.h, the INF, the version resources, the release notes, the README's cards, "
          "core/board.c and the second INF agree")
    return 0


def check_boards(root, inf, models):
    """core/board.c, the main INF and the second INF agree (the docstring)."""
    errors = []
    spec = importlib.util.spec_from_file_location("tryinf", Path(__file__).resolve().parent / "tryinf.py")
    tryinf = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tryinf)
    table = tryinf.boards(root)
    if not table:
        return ["core/board.c: no { 0xNNNNu, \"name\", 0|1 }, line in the table"]
    by_id = {dev: (name, conf) for dev, name, conf in table}
    if len(by_id) != len(table):
        errors.append("core/board.c: a device ID twice in the table")
    strings = dict(re.findall(r'^([\w.]+)\s*=\s*"([^"]*)"', inf, re.M))
    main_ids = set()
    for key, pci in models:
        dev = pci[-4:].upper()
        main_ids.add(dev)
        if dev not in by_id:
            errors.append(f"core/board.c: the INF installs on 10DE:{dev}, the table does not name it")
            continue
        name, conf = by_id[dev]
        if not conf:
            errors.append(f"core/board.c: the INF installs on 10DE:{dev}, the table marks it not confirmed")
        want = f"NVIDIA {name} (W98NV50)"
        if key in strings and strings[key] != want:
            errors.append(f"drv16/nv50.inf: {key} is \"{strings[key]}\", core/board.c's name makes \"{want}\"")
    for dev, (name, conf) in by_id.items():
        if conf and dev not in main_ids:
            errors.append(f"drv16/nv50.inf: core/board.c marks 10DE:{dev} ({name}) confirmed, the INF does not list it")

    try:
        text = tryinf.generate(root)
    except SystemExit as e:
        return errors + [str(e)]
    secs = tryinf.sections(text)
    try_ids = [dev for name, lines in secs if name == "Models" for _k, dev in tryinf.models(lines)]
    if not try_ids:
        errors.append(f"{tryinf.NAME}: no card in [Models]")
    install_md = root / "INSTALL.md"
    install = install_md.read_text(errors="replace")
    m = re.search(r"^## 10\. .*?(?=^## |\Z)", install, re.M | re.S)
    sec10 = m.group(0).upper() if m else ""
    if not m:
        errors.append("INSTALL.md: no section 10, which lists the second INF's cards")
    for dev in try_ids:
        if dev in main_ids:
            errors.append(f"{tryinf.NAME}: 10DE:{dev} is in drv16/nv50.inf too")
        if dev not in by_id or by_id[dev][1]:
            errors.append(f"{tryinf.NAME}: 10DE:{dev} is not a card core/board.c marks not confirmed")
        if m and "10DE:" + dev not in sec10:
            errors.append(f"INSTALL.md: section 10 does not list 10DE:{dev}, which {tryinf.NAME} offers")

    # the second INF is the main one but for its top comment, [Models], the
    # model strings and [SourceDisksFiles]'s folder
    def strip(sections, keys):
        out = []
        for name, lines in sections:
            if name is None or name == "Models":
                continue
            body = []
            for l in lines:
                if name == "Strings" and l.split("=", 1)[0].strip() in keys:
                    continue
                if name == "SourceDisksFiles":
                    l = re.sub(r",\s*" + re.escape(tryinf.SUBDIR) + r"\s*$", "", l)
                body.append(l.rstrip())
            while body and not body[-1]:
                body.pop()
            out.append((name, body))
        return out
    main_secs = tryinf.sections(inf)
    try_keys = {k for name, lines in secs if name == "Models" for k, _d in tryinf.models(lines)}
    main_keys = {k for k, _p in models}
    if strip(main_secs, main_keys) != strip(secs, try_keys):
        errors.append(f"{tryinf.NAME}: it differs from drv16/nv50.inf in more than the top comment, [Models], "
                      "the model strings and [SourceDisksFiles]'s folder (tools/gen/tryinf.py)")
    return errors


if __name__ == "__main__":
    sys.exit(main())
