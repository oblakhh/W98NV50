#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""setversion.py - sets the driver's next version in every file that has it.

    tools/setversion.py -b | --bugfix    0.14.0 -> 0.14.1
    tools/setversion.py -i | --minor     0.14.1 -> 0.15.0
    tools/setversion.py -a | --major     0.15.0 -> 1.0.0
    tools/setversion.py 1.2.0            that version
    tools/setversion.py                  shows the version, changes nothing
    ... -n | --dry-run                   says what it would do

It changes the numbers in core/include/nv50core/version.h and in
drv16/nv50.inf (DriverVer, with today's date), and RELEASE-NOTES.md:

- the version there is released (its tag vX.Y.Z exists): a new section
  for the next one goes on top, and the old heading gets its date;
- it is not released yet: its section is renamed, the text stays.

GitHub makes the tag, so run "git fetch --tags" first.

A version that is not higher, one that is tagged already, and files that
do not agree or have uncommitted changes are refused, before anything is
written. It commits nothing. docs/build.md "Releases" says when to use it.
"""
import argparse
import datetime
import re
import subprocess
import sys
from pathlib import Path

HEADER, INF, NOTES = "core/include/nv50core/version.h", "drv16/nv50.inf", "RELEASE-NOTES.md"


class Refused(Exception):
    pass


def git(root, *args):
    r = subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def read(path):
    with open(path, encoding="utf-8", newline="") as f:     # line ends as they are
        return f.read()


def sub(text, pattern, new, what):
    text, n = re.subn(pattern, lambda m: m.group(1) + new, text, flags=re.M)
    if n != 1:
        raise Refused(f"{what}: {n} matching lines, expected 1")
    return text


def show(v):
    return "%d.%d.%d" % v


def current(header):
    v = []
    for part in ("MAJOR", "MINOR", "PATCH"):
        m = re.search(rf"^#define W98NV50_VERSION_{part}\s+(\d+)\s*$", header, re.M)
        if not m:
            raise Refused(f"{HEADER}: no number W98NV50_VERSION_{part}")
        v.append(int(m.group(1)))
    return tuple(v)


def plan(root, old, new, today):
    """the new text of each file, and what happens to the notes"""
    files = {f: read(root / f) for f in (HEADER, INF, NOTES)}
    h = files[HEADER]
    for part, n in zip(("MAJOR", "MINOR", "PATCH", "BUILD"), new + (0,)):
        h = sub(h, rf"^(#define W98NV50_VERSION_{part}\s+)\d+", str(n), f"{HEADER}: {part}")
    h = sub(h, r'^(#define W98NV50_VERSION_STR\s+)"[^"]*"', f'"{show(new)}"', f"{HEADER}: STR")
    h = sub(h, r"^(#define W98NV50_VERSION_RC\s+)[\d,]+", "%d,%d,%d,0" % new, f"{HEADER}: RC")
    i = sub(files[INF], r"^(DriverVer\s*=\s*)[\d/]+\s*,\s*[\d.]+", f"{today:%m/%d/%Y},{show(new)}.0", f"{INF}: DriverVer")

    notes = files[NOTES]
    heading = re.search(rf"^## W98NV50 {re.escape(show(old))}( \([^)]*\))?$", notes, re.M)
    if not heading or notes.index("\n## ") + 1 != heading.start():
        raise Refused(f'{NOTES}: its first section is not "## W98NV50 {show(old)}"')
    tag = f"v{show(old)}"
    released = git(root, "log", "-1", "--format=%cs", tag, "--")
    if released:
        top = (f"## W98NV50 {show(new)}\n\nTo update from {show(old)}, follow `INSTALL.md` section 7.\n\n"
               "### What is new\n\n")
        dated = heading.group(0) if heading.group(1) else f"{heading.group(0)} ({released})"
        notes = notes[:heading.start()] + top + dated + notes[heading.end():]
        what = f"a new section, since {show(old)} is released (tag {tag})"
    elif heading.group(1):
        raise Refused(f"{NOTES} has a date for {show(old)}, but this clone has no tag {tag}: git fetch --tags")
    else:
        notes = notes[:heading.start()] + f"## W98NV50 {show(new)}" + notes[heading.end():]
        what = (f"the section of {show(old)} renamed, since this clone has no tag {tag}\n"
                f"  (if {show(old)} is released: undo this, git fetch --tags, and run it again)")
    return {HEADER: h, INF: i, NOTES: notes}, what


def check(root):
    tool = Path(__file__).resolve().parent / "gen/check_version.py"
    r = subprocess.run([sys.executable, "-I", str(tool), str(root)], capture_output=True, text=True)
    return None if r.returncode == 0 else (r.stdout + r.stderr).strip()


def main(argv):
    ap = argparse.ArgumentParser(description="Set the driver's next version in every file that has it.",
                                 epilog="Without a version or a step it shows the version and changes nothing.")
    step = ap.add_mutually_exclusive_group()
    step.add_argument("-b", "--bugfix", dest="step", action="store_const", const=2, help="0.14.0 -> 0.14.1")
    step.add_argument("-i", "--minor", dest="step", action="store_const", const=1, help="0.14.1 -> 0.15.0")
    step.add_argument("-a", "--major", dest="step", action="store_const", const=0, help="0.15.0 -> 1.0.0")
    ap.add_argument("version", nargs="?", help="the version itself, X.Y.Z")
    ap.add_argument("-n", "--dry-run", action="store_true", help="say what it would do, change nothing")
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1], help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    if a.version and a.step is not None:
        ap.error("a version or a step, not both")
    root = a.root
    try:
        old = current(read(root / HEADER))
        if not a.version and a.step is None:
            state = "released" if git(root, "rev-parse", "-q", "--verify", f"refs/tags/v{show(old)}") else "not released"
            print(f"{show(old)} ({state})")
            return 0
        if a.version:
            m = re.fullmatch(r"(\d{1,3})\.(\d{1,3})\.(\d{1,3})", a.version)
            if not m:
                raise Refused(f"{a.version}: a version is X.Y.Z")
            new = tuple(int(x) for x in m.groups())
        else:
            new = old[:a.step] + (old[a.step] + 1,) + (0,) * (2 - a.step)
        if new <= old:
            raise Refused(f"{show(new)} is not higher than {show(old)}")
        if git(root, "rev-parse", "-q", "--verify", f"refs/tags/v{show(new)}"):
            raise Refused(f"{show(new)} is released already (tag v{show(new)})")
        if git(root, "status", "--porcelain", "--", HEADER, INF, NOTES):
            raise Refused(f"{HEADER}, {INF} or {NOTES} has uncommitted changes: commit or undo them first")
        wrong = check(root)
        if wrong:
            raise Refused("the files do not agree as they are:\n" + wrong)
        files, what = plan(root, old, new, datetime.date.today())
    except (Refused, OSError) as e:
        print(f"setversion: {e}", file=sys.stderr)
        return 1
    print(f"{show(old)} -> {show(new)}{' (dry run, nothing changed)' if a.dry_run else ''}")
    print(f"  {HEADER}, {INF}: the numbers\n  {NOTES}: {what}")
    if a.dry_run:
        return 0
    for f, text in files.items():
        with open(root / f, "w", encoding="utf-8", newline="") as out:
            out.write(text)
    wrong = check(root)
    if wrong:
        print("setversion: the files do not agree now, which is a fault of this tool:\n" + wrong, file=sys.stderr)
        return 1
    print(f'Look at it with "git diff", then commit: "release: start {show(new)}"')
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
