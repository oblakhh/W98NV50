#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_setversion.py - tools/setversion.py on a copy of the files it needs,
in a git repository of its own (`make test`)."""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
FILES = ("core/include/nv50core/version.h", "core/board.c", "drv16/nv50.inf", "drv16/res/display.rcv",
         "hal32/version.rc", "hal32/nv50hal.rc", "README.md", "INSTALL.md", "RELEASE-NOTES.md")
fails = 0


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL " + what)


def git(root, *args):
    subprocess.run(["git", "-C", root, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false",
                    "-c", "tag.gpgsign=false", *args], check=True, capture_output=True)


def run(root, *args):
    r = subprocess.run([sys.executable, "-I", str(ROOT / "tools/setversion.py"), "--root", root, *args],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def text(root, f):
    return (Path(root) / f).read_text(encoding="utf-8")


def start(d, name):
    root = str(Path(d) / name)
    for f in FILES:
        (Path(root) / f).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(ROOT / f, Path(root) / f)
    git(d, "init", "-q", root)
    git(root, "add", ".")
    git(root, "commit", "-q", "-m", "start")
    return root


def heads(root):
    return re.findall(r"^## W98NV50 .*$", text(root, "RELEASE-NOTES.md"), re.M)


with tempfile.TemporaryDirectory() as d:
    now = re.search(r'VERSION_STR\s+"(\d+)\.(\d+)\.(\d+)"', text(ROOT, FILES[0]))
    a, b, c = (int(x) for x in now.groups())
    old = f"{a}.{b}.{c}"

    for args, want in ((["-b"], f"{a}.{b}.{c + 1}"), (["--minor"], f"{a}.{b + 1}.0"), (["-a"], f"{a + 1}.0.0"),
                       ([f"{a + 2}.3.4"], f"{a + 2}.3.4")):
        root = start(d, "released" + want)
        n, body = len(heads(root)), text(root, "RELEASE-NOTES.md").split("\n## ", 1)[1].split("\n", 1)[1]
        git(root, "tag", "v" + old)
        rc, out = run(root, *args)
        check(rc == 0, f"{args}: {out}")
        h = heads(root)
        check(h[0] == "## W98NV50 " + want and len(h) == n + 1, f"{args}: a new section on top ({h[:2]})")
        check(re.fullmatch(rf"## W98NV50 {re.escape(old)} \(\d{{4}}-\d\d-\d\d\)", h[1]), f"{args}: the old one dated ({h[1]})")
        check(text(root, "RELEASE-NOTES.md").endswith(body), f"{args}: the old text is untouched")
        check(f'"{want}"' in text(root, FILES[0]) and want.replace(".", ",") + ",0" in text(root, FILES[0]), f"{args}: version.h")
        check(re.search(rf"^DriverVer=\d\d/\d\d/\d{{4}},{re.escape(want)}\.0$", text(root, "drv16/nv50.inf"), re.M),
              f"{args}: the INF")

    def undated(root):                          # the first heading without its date
        p = Path(root) / "RELEASE-NOTES.md"
        p.write_text(re.sub(r"(?m)^(## W98NV50 [\d.]+) \(.*\)$", r"\1", p.read_text(encoding="utf-8"), count=1), encoding="utf-8")
        git(root, "commit", "-q", "--allow-empty", "-a", "-m", "undated")

    root = start(d, "open")                     # no tag, no date: the version is not released
    undated(root)
    n = len(heads(root))
    rc, out = run(root)
    check(rc == 0 and out.strip() == f"{old} (not released)", f"shown: {out}")
    before = [text(root, f) for f in FILES]
    rc, out = run(root, "-i", "-n")
    check(rc == 0 and "dry run" in out and before == [text(root, f) for f in FILES], "a dry run changes nothing")
    rc, out = run(root, "-i")
    check(rc == 0 and heads(root)[0] == f"## W98NV50 {a}.{b + 1}.0" and len(heads(root)) == n, f"renamed: {heads(root)[:2]}")
    rc, out = run(root, "-b")
    check(rc == 1 and "uncommitted" in out, f"uncommitted changes are refused: {out}")

    root = start(d, "undated")                  # released, the heading still without its date
    undated(root)
    git(root, "tag", "v" + old)
    rc, out = run(root, "-i")
    check(rc == 0 and re.fullmatch(rf"## W98NV50 {re.escape(old)} \(\d{{4}}-\d\d-\d\d\)", heads(root)[1]), f"dated: {heads(root)[:2]}")

    root = start(d, "notag")                    # a date, but no tag in this clone
    p = Path(root) / "RELEASE-NOTES.md"
    undated(root)
    p.write_text(p.read_text(encoding="utf-8").replace(f"## W98NV50 {old}\n", f"## W98NV50 {old} (2026-01-01)\n", 1), encoding="utf-8")
    git(root, "commit", "-q", "-a", "-m", "dated")
    rc, out = run(root, "-i")
    check(rc == 1 and "git fetch --tags" in out, f"a missing tag is noticed: {out}")

    root = start(d, "refused")
    git(root, "tag", f"v{a}.{b + 1}.0")
    before = [text(root, f) for f in FILES]
    for args, word in (([old], "not higher"), (["0.0.1"], "not higher"), (["1.2"], "X.Y.Z"), (["1.2.3-rc1"], "X.Y.Z"),
                       (["-i"], "released already")):
        rc, out = run(root, *args)
        check(rc == 1 and word in out, f"{args} is refused: {out}")
    check(run(root, "-b", "-i")[0] == 2 and run(root, "-b", "9.9.9")[0] == 2, "two answers are refused")
    check(before == [text(root, f) for f in FILES], "a refusal changes nothing")

    inf = Path(root) / "drv16/nv50.inf"
    inf.write_text(re.sub(r"(?m)^(DriverVer=[\d/]+,).*$", r"\g<1>9.9.9.0", inf.read_text()))
    git(root, "commit", "-q", "-a", "-m", "wrong")
    rc, out = run(root, "-b")
    check(rc == 1 and "do not agree" in out, f"files that do not agree are refused: {out}")

print("test_setversion: " + (f"{fails} failure(s)" if fails else "ok"))
sys.exit(fails != 0)
