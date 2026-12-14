#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_check.py - the card-information package's ZIP and tools/cardinfo/check
(make test).

The package is the synthetic one test_cardinfo writes (CI_OUT): a G92
board with a VBIOS image made by the test, no real one. Checked:

- Python's zipfile reads NV50INFO.ZIP back: every CRC, the stored method,
  the names, the SHA-256 lines of REPORT.TXT;
- check's verdicts: the package as it is ("supported as is"), as a folder,
  with another PCI ID ("needs its PCI ID"), with another unit mask as well
  ("needs its PCI ID", the core's program for it, the mask not
  confirmed), with a mask without a TPC ("needs porting", the core
  refuses its program), with chipset 0x94 ("needs porting"), an
  integrated chipset and a chip outside the family ("out of scope");
- hostile packages, each refused with nothing written outside the work
  folder: "..", an absolute path, an entry above 1 MiB, too many entries,
  a link, a missing REPORT.TXT, a file changed after the report.

Runs the tools of BUILD (default build/) as they are: check --tools.
mutate() is also what makes a variant of a real package by hand.
"""
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = Path(os.environ.get("BUILD", "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
CHECK = ROOT / "tools" / "cardinfo" / "check"
fails = 0
runs = 0


def expect(cond, what):
    global fails
    if not cond:
        fails += 1
        print("FAIL: %s" % what)


def read_pkg(folder):
    """The NV50INFO folder's files, by name."""
    return {p.name: p.read_bytes() for p in sorted(folder.iterdir()) if p.is_file()}


def write_zip(path, files, order=None):
    names = order or (["REPORT.TXT"] + sorted(n for n in files if n != "REPORT.TXT"))
    with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
        for n in names:
            z.writestr("NV50INFO/" + n, files[n])
    return path


def mutate(src, dest, regs=None, device=None, report=()):
    """A variant of the package in the folder src (NV50INFO/): REGS.TXT
    values by offset, the PCI device ID, REPORT.TXT text (old, new), the
    SHA-256 lines made to match again. Writes dest/NV50INFO/ and
    dest/NV50INFO.ZIP and returns the ZIP's path."""
    files = read_pkg(src)
    if regs:
        t = files["REGS.TXT"].decode()
        for off, v in regs.items():
            t, n = re.subn(r"(?m)^%06x [0-9a-f]{8}$" % off, "%06x %08x" % (off, v), t)
            assert n == 1, "no register %06x in REGS.TXT" % off
        files["REGS.TXT"] = t.encode()
    if device is not None:
        t = files["PCI.TXT"].decode()
        t, n = re.subn(r"(?m)^(# card .*\n00: de 10) [0-9a-f]{2} [0-9a-f]{2}",
                       r"\g<1> %02x %02x" % (device & 0xff, device >> 8), t)
        assert n == 1
        files["PCI.TXT"] = t.encode()
    rep = files["REPORT.TXT"].decode()
    for old, new in report:
        assert old in rep, old
        rep = rep.replace(old, new)

    def sha(m):
        name = m.group(1)
        return "sha256 %s %s %d bytes" % (hashlib.sha256(files[name]).hexdigest(), name, len(files[name]))
    rep = re.sub(r"(?m)^sha256 [0-9a-f]{64} (\S+) \d+ bytes$", sha, rep)
    files["REPORT.TXT"] = rep.encode()
    out = dest / "NV50INFO"
    out.mkdir(parents=True)
    for n, d in files.items():
        (out / n).write_bytes(d)
    return write_zip(dest / "NV50INFO.ZIP", files)


def check(work, pkg):
    global runs
    runs += 1
    w = work / ("run%02d" % runs)
    p = subprocess.run([sys.executable, "-I", str(CHECK), "--tools", str(BUILD), "--build", str(BUILD),
                        "--work", str(w), str(pkg)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = p.stdout.decode(errors="replace")
    return p.returncode, out, w


def verdict(out):
    m = re.search(r"(?m)^verdict: (.*)$", out)
    return m.group(1) if m else None


def test_zip(pkg_dir, zpath):
    files = read_pkg(pkg_dir)
    with zipfile.ZipFile(zpath) as z:
        expect(z.testzip() is None, "a CRC in NV50INFO.ZIP")
        infos = z.infolist()
        names = [i.filename for i in infos]
        expect(names[0] == "NV50INFO/REPORT.TXT", "REPORT.TXT first: %s" % names)
        expect(sorted(names) == sorted("NV50INFO/" + n for n in files), "the ZIP's names: %s" % names)
        for i in infos:
            expect(i.compress_type == zipfile.ZIP_STORED, "%s stored" % i.filename)
            expect(z.read(i) == files[i.filename.split("/")[1]], "%s's bytes" % i.filename)
            expect(i.date_time == (2026, 12, 14, 12, 0, 0), "%s's date %s" % (i.filename, i.date_time))
    rep = files["REPORT.TXT"].decode()
    listed = re.findall(r"(?m)^sha256 ([0-9a-f]{64}) (\S+) (\d+) bytes$", rep)
    expect(len(listed) == len(files) - 1, "a SHA-256 line per file: %d" % len(listed))
    for h, n, size in listed:
        expect(hashlib.sha256(files[n]).hexdigest() == h and len(files[n]) == int(size), "%s's SHA-256" % n)


def test_verdicts(work, pkg_dir, zpath):
    rc, out, _ = check(work, zpath)
    expect(rc == 0 and verdict(out) == "supported as is", "the synthetic package: %r\n%s" % (verdict(out), out))
    expect("test_therm with the image" in out and "bios-trace: version 62.92.99.00.01" in out,
           "the image steps ran:\n" + out)
    expect("gate accepts" in out, "the core's gate on the fake card")
    rc, out, _ = check(work, pkg_dir)
    expect(rc == 0 and verdict(out) == "supported as is", "the folder: %r" % verdict(out))

    z = mutate(pkg_dir, work / "id", device=0x0614)
    rc, out, _ = check(work, z)
    expect(verdict(out) == "needs its PCI ID", "another PCI ID: %r\n%s" % (verdict(out), out))

    expect("2. units f30f007f: the core's context program for it: 240 words, context 0x66600 bytes, "
           "2232 non-zero words" in out and "the mask is confirmed on the GeForce 8800 GT" in out,
           "the 8800 GT's program from the core:\n" + out)

    z = mutate(pkg_dir, work / "mask", regs={0x1540: 0xf30f00bf}, device=0x0614,
               report=[("Units 0x1540 f30f007f", "Units 0x1540 f30f00bf")])
    rc, out, _ = check(work, z)
    expect(verdict(out) == "needs its PCI ID", "mask 030f00bf: %r\n%s" % (verdict(out), out))
    expect("2. units f30f00bf: the core's context program for it: 240 words, context 0x66600 bytes" in out and
           "the mask is NOT confirmed on a card" in out, "mask 030f00bf's program, not confirmed:\n" + out)

    z = mutate(pkg_dir, work / "notpc", regs={0x1540: 0xf30f0000},
               report=[("Units 0x1540 f30f007f", "Units 0x1540 f30f0000")])
    rc, out, _ = check(work, z)
    v = verdict(out) or ""
    expect(v.startswith("needs porting: the driver's card gate refuses the registers (no TPC"),
           "a mask without a TPC: %r\n%s" % (v, out))

    z = mutate(pkg_dir, work / "g94", regs={0: 0x094000a1})
    rc, out, _ = check(work, z)
    v = verdict(out) or ""
    expect(v.startswith("needs porting: chipset 94 (G94)"), "chipset 0x94: %r" % v)
    z = mutate(pkg_dir, work / "mcp", regs={0: 0x0ac000a2})
    rc, out, _ = check(work, z)
    expect((verdict(out) or "").startswith("out of scope: MCP79/7A is an integrated"), "an MCP: %r" % verdict(out))
    z = mutate(pkg_dir, work / "fermi", regs={0: 0x0c4000a1})
    rc, out, _ = check(work, z)
    expect((verdict(out) or "").startswith("out of scope: not a Tesla"), "chipset c4: %r" % verdict(out))


def test_hostile(work, pkg_dir):
    files = read_pkg(pkg_dir)
    small = {"REPORT.TXT": files["REPORT.TXT"], "REGS.TXT": files["REGS.TXT"], "PCI.TXT": files["PCI.TXT"]}

    def hostile(name, build):
        z = work / ("hostile-%s.zip" % name)
        with zipfile.ZipFile(z, "w") as zz:
            build(zz)
        rc, out, w = check(work, z)
        expect(rc == 2 and "REFUSED" in out, "%s: exit %d\n%s" % (name, rc, out))
        expect(not (work / "evil.txt").exists() and not (w.parent / "evil.txt").exists()
               and not (ROOT / "evil.txt").exists(), "%s wrote outside the work folder" % name)
        return out

    def with_small(zz):
        for n, d in small.items():
            zz.writestr("NV50INFO/" + n, d)

    out = hostile("dotdot", lambda zz: (with_small(zz), zz.writestr("NV50INFO/../../evil.txt", b"x")))
    expect("'..'" in out, "dotdot's reason")
    out = hostile("absolute", lambda zz: (with_small(zz), zz.writestr("/evil.txt", b"x")))
    expect("absolute" in out, "absolute's reason")
    out = hostile("big", lambda zz: (with_small(zz), zz.writestr("NV50INFO/BIG.BIN", b"\0" * ((1 << 20) + 1))))
    expect("above" in out, "big's reason")
    out = hostile("many", lambda zz: (with_small(zz), [zz.writestr("NV50INFO/F%d.TXT" % i, b"x") for i in range(70)]))
    expect("entries" in out, "many's reason")

    def link(zz):
        with_small(zz)
        i = zipfile.ZipInfo("NV50INFO/LINK.TXT")
        i.external_attr = (stat.S_IFLNK | 0o777) << 16
        zz.writestr(i, b"/etc/passwd")
    out = hostile("link", link)
    expect("a link" in out, "link's reason")
    out = hostile("noreport", lambda zz: [zz.writestr("NV50INFO/" + n, d) for n, d in small.items() if n != "REPORT.TXT"])
    expect("no REPORT.TXT" in out, "noreport's reason")
    out = hostile("lowercase", lambda zz: (with_small(zz), zz.writestr("NV50INFO/evil.txt", b"x")))
    expect("8.3" in out, "lowercase's reason")
    changed = dict(small)
    changed["REGS.TXT"] = small["REGS.TXT"].replace(b"001540 f30f007f", b"001540 f30f00ff")
    expect(changed["REGS.TXT"] != small["REGS.TXT"], "the test's REGS.TXT has 001540 f30f007f")
    out = hostile("changed", lambda zz: [zz.writestr("NV50INFO/" + n, d) for n, d in changed.items()])
    expect("checksums" in out, "changed's reason")
    z = work / "hostile-notzip.zip"
    z.write_bytes(b"PK\3\4 not a zip at all")
    rc, out, _ = check(work, z)
    expect(rc == 2 and "REFUSED" in out, "a broken ZIP: exit %d\n%s" % (rc, out))


def main():
    work = BUILD / "tools" / "cardinfo" / "test-check"
    if work.exists():
        shutil.rmtree(work)
    pkg = work / "unit"
    (pkg / "NV50INFO").mkdir(parents=True)
    t = BUILD / "tools" / "cardinfo" / "tests" / "test_cardinfo"
    p = subprocess.run([str(t)], env=dict(os.environ, CI_OUT=str(pkg)), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if p.returncode:
        print(p.stdout.decode(errors="replace"))
        print("test_check: test_cardinfo failed")
        return 1
    test_zip(pkg / "NV50INFO", pkg / "NV50INFO.ZIP")
    test_verdicts(work, pkg / "NV50INFO", pkg / "NV50INFO.ZIP")
    test_hostile(work, pkg / "NV50INFO")
    if fails:
        print("test_check: %d failures (the runs are in %s)" % (fails, work))
        return 1
    shutil.rmtree(work)
    print("test_check: ok (%d check runs)" % runs)
    return 0


if __name__ == "__main__":
    sys.exit(main())
