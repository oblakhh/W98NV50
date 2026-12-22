#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_check.py - the card-information package's ZIP and tools/cardinfo/check
(make test).

The package is the synthetic one test_cardinfo writes (CI_OUT): a G92
board with a VBIOS image made by the test, no real one. Checked:

- Python's zipfile reads NV50INFO.ZIP back: every CRC, the stored method,
  the names, the SHA-256 lines of REPORT.TXT, no image in it, the images
  and their README.TXT in NV50INFO/FIRMWARE/;
- the reference a package is diffed against: the same device's, else a
  G92 with the same unit mask (the GTS 250's f30f00ff), else the 8800 GT's;
- check's verdicts: the package as it is ("supported as is", no request
  for the firmware), as a folder, with another PCI ID ("needs its PCI
  ID"), as the XFX GTS 250 1682:2605 (nouveau's DCB fixup, which the
  driver applies: "supported as is"), with another unit mask as well ("needs its PCI ID", the core's
  program for it, the mask not confirmed), with a mask without a TPC
  ("needs porting", the core refuses its program), with chipset 0x94
  ("needs porting"), an integrated chipset and a chip outside the family
  ("out of scope");
- BIOS.TXT judged: an unported opcode, a stopped walk, a needed table the
  core does not parse ("needs porting" and "ask for the firmware"), an
  unexpected thermal input and hex the host decodes differently (the
  verdict stands, "ask for the firmware");
- the runtime copy (test_cardinfo's run under a driver, its thermal
  table overwritten in the copy): the DCB, I2C and GPIO judged, the init
  scripts, the thermal table, the fan and the performance table not, the
  verdict asking for a run in plain DOS;
- the screen lines NV50INFO shows for each local package's REPORT.TXT
  (NV50_TEST_PACKAGES, else tmp/): at most 79 characters;
- --rom: the package's own image (the same analysis, no request) and
  another one (not the report's, a request);
- a format 1 package, the image in it, judged from the image;
- hostile packages, each refused with nothing written outside the work
  folder: "..", an absolute path, an entry above 1 MiB, too many entries,
  a link, a missing REPORT.TXT or BIOS.TXT, a file changed after the
  report; a hostile BIOS.TXT: refused (not ASCII, a long line, too many
  lines, a section twice, another format) or its bad lines counted and
  left out (an offset past the image, an absurd size, the x86 entry in
  its hex), never evaluated;
- with the owner's images (NV50_TEST_ROM, else $VM_DIR or ~/win98, the
  three of core/tests/test_bios.c), the analysis NV50INFO runs on the PC
  (nv50tool bios-info, the same code) against the host's tools: every
  script's opcode count against bios-trace --part, the opcodes met and
  refused against bios-trace's census, [tables] against dcb --rom, the
  chip script and the fan against fanctl --rom.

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


def mutate(src, dest, regs=None, device=None, report=(), bios=(), files=None, subsys=None):
    """A variant of the package in the folder src (NV50INFO/): REGS.TXT
    values by offset, the PCI device ID, the subsystem (vendor, device),
    REPORT.TXT and BIOS.TXT text (old, new), the SHA-256 lines made to
    match again. files: the package's files to start from instead of
    src's. Writes dest/NV50INFO/ and dest/NV50INFO.ZIP and returns the
    ZIP's path."""
    files = dict(files) if files is not None else read_pkg(src)
    if bios:
        t = files["BIOS.TXT"].decode()
        for old, new in bios:
            assert old in t, old
            t = t.replace(old, new)
        files["BIOS.TXT"] = t.encode()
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
    if subsys is not None:
        t = files["PCI.TXT"].decode()
        t, n = re.subn(r"(?m)^(# card .*\n(?:.*\n){2}20:(?: [0-9a-f]{2}){12}) [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2}",
                       r"\g<1> %02x %02x %02x %02x" % (subsys[0] & 0xff, subsys[0] >> 8, subsys[1] & 0xff,
                                                         subsys[1] >> 8), t)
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


def check(work, pkg, *extra):
    global runs
    runs += 1
    w = work / ("run%02d" % runs)
    p = subprocess.run([sys.executable, "-I", str(CHECK), "--tools", str(BUILD), "--build", str(BUILD),
                        "--work", str(w)] + list(extra) + [str(pkg)], cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    out = p.stdout.decode(errors="replace")
    return p.returncode, out, w


def verdict(out):
    m = re.search(r"(?m)^verdict: (.*)$", out)
    return m.group(1) if m else None


def ask(out):
    m = re.search(r"(?m)^ask for the firmware: (.*)$", out)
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
    expect(sorted(files) == ["BIOS.TXT", "PCI.TXT", "REGS.TXT", "REPORT.TXT"], "the package's files: %s" % sorted(files))
    fw = pkg_dir / "FIRMWARE"
    expect(sorted(p.name for p in fw.iterdir()) == ["C0000.ROM", "PROM.ROM", "README.TXT"],
           "FIRMWARE/: %s" % sorted(p.name for p in fw.iterdir()))
    prom = (fw / "PROM.ROM").read_bytes()
    expect(len(prom) == 8192 and prom[:2] == b"\x55\xaa", "FIRMWARE/PROM.ROM")
    expect(prom not in zpath.read_bytes() and prom[:64] not in zpath.read_bytes(), "the image is not in the ZIP")
    readme = (fw / "README.TXT").read_bytes()
    expect(b"not in NV50INFO.ZIP" in readme and b"\r\n" in readme and max(readme) < 0x80, "FIRMWARE/README.TXT")
    expect(re.search(r"(?m)^sha256 [0-9a-f]{64} %s 8192 bytes$" % "PROM.ROM", rep) is None, "no image in the SHA-256 lines")


def test_verdicts(work, pkg_dir, zpath):
    rc, out, _ = check(work, zpath)
    expect(rc == 0 and verdict(out) == "supported as is", "the synthetic package: %r\n%s" % (verdict(out), out))
    expect(ask(out) is None, "no request for the firmware: %r" % ask(out))
    expect("3. the VBIOS: BIOS.TXT, analysed on the sender's PC: source PROM, 8192 bytes, version 62.92.99.00.01" in out
           and "init scripts: 7 scripts, 16 opcodes, 7 distinct, 0 unported, 0 walks stopped" in out and
           "the host decodes BIOS.TXT's hex (nv50tool dcb --rom): the same" in out and
           "the sender's selfcheck (the tables from BIOS.TXT's hex alone): same" in out and
           "thermal input: known: the 8800 GT's case" in out and "dcb: 2 outputs: ANALOG 0, TMDS 1" in out,
           "step 3 from BIOS.TXT:\n" + out)
    expect("bios-trace" not in out and "test_bios" not in out, "no image checks without an image:\n" + out)
    expect("gate accepts" in out, "the core's gate on the fake card")
    rc, out, _ = check(work, pkg_dir)
    expect(rc == 0 and verdict(out) == "supported as is", "the folder: %r" % verdict(out))
    expect("left unread: NV50INFO/FIRMWARE/" in out, "the folder's FIRMWARE left unread:\n" + out)

    # an output on a third connector (the 9800 GT's HDMI): a note, the verdict stays
    z = mutate(pkg_dir, work / "conn2", bios=(("  1: TMDS   or 1 heads 3 connector 0 i2c 0", "  1: TMDS   or 1 heads 3 connector 2 i2c 0"),))
    rc, out, _ = check(work, z)
    expect("note: DCB output 1 (TMDS) is on connector 2: the driver drives connectors 0 and 1 only" in out,
           "a third connector:\n" + out)

    # a card nothing had POSTed: REGS.TXT with PMC and PTIMER alone (report.c cold_ok)
    files = read_pkg(pkg_dir)
    head = [ln for ln in files["REGS.TXT"].decode().splitlines(True) if ln.startswith("#")][:2]
    files["REGS.TXT"] = ("".join(head) + "# range PMC 000000-000000\n000000 092a00a2\n# range PMC 000100-000200\n"
                         "000100 00000000\n000140 00000000\n000200 40030000\n# range PTIMER 009400-009410\n"
                         "009400 00000000\n009410 00000000\n# skipped everything else: the card is not POSTed\n"
                         "# end: 5 registers\n").encode()
    rep = files["REPORT.TXT"].decode()
    rep = re.sub(r"(?m)^State: .*$", "State: NOT POSTED (PTIMER stands still, PFB off or VRAM size 0): nothing has "
                 "run the VBIOS's init scripts", rep)
    files["REPORT.TXT"] = rep.encode()
    z = mutate(pkg_dir, work / "cold", files=files)
    rc, out, _ = check(work, z)
    expect(verdict(out).startswith("not known: the card was not POSTed"), "a cold card: %r\n%s" % (verdict(out), out))

    z = mutate(pkg_dir, work / "id", device=0x0605)
    rc, out, _ = check(work, z)
    expect(verdict(out) == "needs its PCI ID", "another PCI ID: %r\n%s" % (verdict(out), out))
    expect("NOT in the driver's INF, offered as not confirmed by TRY\\NV50TRY.INF" in out,
           "0605 is the second INF's (core/board.c):\n" + out)
    expect("against the reference tools/cardinfo/ref/8800gt:" in out, "a G92 with the 8800 GT's mask:\n" + out)
    # the nearest reference: the same device, else a G92 with the same unit mask
    z = mutate(pkg_dir, work / "units", regs={0x1540: 0xf30f00ff}, device=0x0605,
               report=[("Units 0x1540 f30f007f", "Units 0x1540 f30f00ff")])
    rc, out, _ = check(work, z)
    expect("against the reference tools/cardinfo/ref/gts250:" in out, "a G92 with the GTS 250's mask:\n" + out)

    # the XFX GTS 250 1682:2605: nouveau's DCB fixup, which the driver applies
    z = mutate(pkg_dir, work / "xfx", device=0x0615, subsys=(0x1682, 0x2605))
    rc, out, _ = check(work, z)
    expect(verdict(out) == "supported as is" and "subsystem 1682:2605" in out and
           "THIS BOARD'S: the DVI-I and HDMI encoders re-paired (an XFX board), which the driver applies" in out,
           "the XFX board's fixup: %r\n%s" % (verdict(out), out))
    expect("against the reference tools/cardinfo/ref/gts250:" in out, "a GTS 250 against its own reference:\n" + out)

    expect("2. units f30f007f: the core's context program for it: 240 words, context 0x66600 bytes, "
           "2232 non-zero words" in out and "the mask is confirmed on the GeForce 8800 GT" in out,
           "the 8800 GT's program from the core:\n" + out)

    z = mutate(pkg_dir, work / "mask", regs={0x1540: 0xf30f00bf}, device=0x0605,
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


def test_bios(work, pkg_dir):
    """Verdicts and requests from BIOS.TXT."""
    unported = [("scripts 7 ops 16 distinct 7 unported 0 stopped 0", "scripts 7 ops 15 distinct 8 unported 1 stopped 1"),
                ("script 03c8 post-1 ops 3 done\ncensus 03c8 71:1 7a:2\n",
                 "script 03c8 post-1 ops 1 stopped 03c8 47 ANDN_REG unported\ncensus 03c8 47:1\n"),
                ("opcode 7a ZM_REG 4 ported\n", "opcode 47 ANDN_REG 1 unported\nopcode 7a ZM_REG 2 ported\n"
                 "unported 03c8 03c8 47 ANDN_REG\n")]
    z = mutate(pkg_dir, work / "unported", bios=unported)
    rc, out, _ = check(work, z)
    expect(rc == 0 and verdict(out) == "needs porting: init opcodes: 47 ANDN_REG", "an unported opcode: %r\n%s" %
           (verdict(out), out))
    expect(ask(out) == "the core has not ported its opcodes 47 ANDN_REG", "its request: %r" % ask(out))
    expect("unported: 47 ANDN_REG at 03c8 in script 03c8" in out, "the unported opcode's place")

    z = mutate(pkg_dir, work / "budget", bios=[
        ("scripts 7 ops 16 distinct 7 unported 0 stopped 0", "scripts 7 ops 16 distinct 7 unported 0 stopped 1"),
        ("script 03b8 subdirect ops 2 done", "script 03b8 subdirect ops 840 stopped 03c0 72 RESUME budget")])
    rc, out, _ = check(work, z)
    expect((verdict(out) or "").startswith("needs porting: the init scripts: the walk of 03b8 (subdirect) stops at "
                                           "03c0 (budget)"), "a walk over the budget: %r" % verdict(out))
    expect("the walk of script 03b8 stops at 03c0 (budget)" in (ask(out) or ""), "its request: %r" % ask(out))

    z = mutate(pkg_dir, work / "dcbver", bios=[("version 40 header 23 count 3 length 8 parsed yes needed yes",
                                                "version 40 header 23 count 3 length 8 parsed no needed yes")])
    rc, out, _ = check(work, z)
    expect(verdict(out) == "needs porting: the VBIOS's dcb table version 40 is not parsed", "a DCB not parsed: %r" %
           verdict(out))
    expect(ask(out) == "its dcb table has a version the core does not parse", "its request: %r" % ask(out))

    z = mutate(pkg_dir, work / "therm", bios=[("thermal_input known: the 8800 GT's case, core/therm.c sets NEG_1 at "
                                               "init while the divider acts",
                                               "thermal_input unexpected: input 1 enabled, no THERM_EVENT_DETECT"),
                                              ("thermal ok", "thermal unexpected")])
    rc, out, _ = check(work, z)
    expect(rc == 0 and verdict(out) == "supported as is", "an odd thermal input: %r" % verdict(out))
    expect(ask(out) == "a thermal input the driver does not know", "its request: %r" % ask(out))
    expect("note: the thermal input: input 1 enabled, no THERM_EVENT_DETECT" in out, "its note:\n" + out)

    # the DCB's first output's type byte: the host decodes another type
    t = (pkg_dir / "BIOS.TXT").read_text()
    m = re.search(r"(?m)^hex 00200 40 17 03 08 ((?:[0-9a-f]{2} ){19})00 (.*)$", t)
    expect(m is not None, "the DCB's hex line")
    if m:
        z = mutate(pkg_dir, work / "hexdiff", bios=[(m.group(0), m.group(0).replace(
            "hex 00200 40 17 03 08 " + m.group(1) + "00 ", "hex 00200 40 17 03 08 " + m.group(1) + "02 ", 1))])
        rc, out, _ = check(work, z)
        expect(rc == 0 and verdict(out) == "supported as is", "hex decoded differently: %r\n%s" % (verdict(out), out))
        expect("the host decodes BIOS.TXT's hex differently" in out and
               ask(out) == "our parsers decode its tables differently from the sender's NV50INFO",
               "hex decoded differently: %r\n%s" % (ask(out), out))


    # --rom: the package's own image, then another
    fw = pkg_dir / "FIRMWARE" / "PROM.ROM"
    rc, out, _ = check(work, pkg_dir.parent / "NV50INFO.ZIP", "--rom", str(fw))
    expect(rc == 0 and verdict(out) == "supported as is" and ask(out) is None, "--rom: %r %r" % (verdict(out), ask(out)))
    expect("SHA-256 %s: the report's" % hashlib.sha256(fw.read_bytes()).hexdigest() in out and
           "bios-info on the image: the same analysis as BIOS.TXT" in out and
           "bios-trace: version 62.92.99.00.01, 7 distinct opcodes, 0 refused in all" in out and
           "test_therm with the image" in out, "--rom's checks:\n" + out)
    other = work / "OTHER.ROM"
    img = bytearray(fw.read_bytes())
    img[0x548] ^= 1
    other.write_bytes(bytes(img))
    rc, out, _ = check(work, pkg_dir.parent / "NV50INFO.ZIP", "--rom", str(other))
    expect("NOT the report's" in out and ask(out) == "the image given with --rom is not the one the report analysed" and
           "bios-info on the image: a DIFFERENT analysis" in out, "--rom with another image:\n" + out)


def test_runtime(work, rt_dir):
    """The package of a run under a driver: the copy at C0000h alone, its
    thermal table overwritten (test_cardinfo's CI_OUT_RT). The tables it
    keeps are judged, the others not."""
    rc, out, _ = check(work, rt_dir.parent / "NV50INFO.ZIP")
    expect(rc == 0 and verdict(out) == "supported as is, as far as the runtime copy shows: ask for a run in plain DOS"
           and ask(out) is None, "the runtime copy: %r %r\n%s" % (verdict(out), ask(out), out))
    for want in ("init scripts: not analysed: the copy at C0000h", "perf not judged", "therm not judged",
                 "Fan: not judged: runtime copy", "fan: not judged: runtime copy",
                 "fanctl on the tables: not judged: runtime copy", "clocks on the tables: not judged: runtime copy",
                 "hpd-state on the tables: ok", "dcb: 2 outputs: ANALOG 0, TMDS 1",
                 "the host decodes BIOS.TXT's hex (nv50tool dcb --rom): the same",
                 "no PROM image (a vendor driver runs on the card): the init scripts, the thermal table, the fan and "
                 "the performance table of the runtime copy are not judged"):
        expect(want in out, "the runtime copy: no %r\n%s" % (want, out))
    expect("therm table version" not in out and "driver leaves" not in out, "the runtime copy judged:\n" + out)


def screen_packages():
    """Local packages for the screen-line test: NV50_TEST_PACKAGES (paths
    separated by the path separator), else tmp/*/NV50INFO.ZIP and
    tmp/*/*/NV50INFO.ZIP, the real cards' packages kept there."""
    if os.environ.get("NV50_TEST_PACKAGES"):
        return [Path(p) for p in os.environ["NV50_TEST_PACKAGES"].split(os.pathsep) if p]
    return sorted(set(ROOT.glob("tmp/*/NV50INFO.ZIP")) | set(ROOT.glob("tmp/*/*/NV50INFO.ZIP")))


def test_screen(work):
    """NV50INFO's screen lines of each local package's REPORT.TXT (the
    summary, wrapped as NV50INFO wraps it): at most 79 characters."""
    t = BUILD / "tools" / "cardinfo" / "tests" / "test_cardinfo"
    n = 0
    for z in screen_packages():
        try:
            with zipfile.ZipFile(z) as zz:
                rep = zz.read("NV50INFO/REPORT.TXT")
        except (OSError, KeyError, zipfile.BadZipFile):
            continue
        f = work / "SCREEN.TXT"
        f.write_bytes(rep)
        p = subprocess.run([str(t)], env=dict(os.environ, CI_SCREEN=str(f)), stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        lines = p.stdout.decode(errors="replace").split("\n")
        expect(p.returncode == 0 and all(len(ln) <= 79 for ln in lines),
               "the screen lines of %s:\n%s" % (z, p.stdout.decode(errors="replace")))
        n += 1
    print("test_check: the screen lines of %d local packages%s" % (n, "" if n else " (none: NV50_TEST_PACKAGES, tmp/)"))


def test_format1(work, pkg_dir):
    """A package of format 1: the image in it, no BIOS.TXT."""
    files = read_pkg(pkg_dir)
    del files["BIOS.TXT"]
    files["PROM.ROM"] = (pkg_dir / "FIRMWARE" / "PROM.ROM").read_bytes()
    for n in ("REGS.TXT", "PCI.TXT"):
        files[n] = files[n].replace(b" format 2\n", b" format 1\n", 1)
    rep = files["REPORT.TXT"].decode().replace("NV50INFO report, format 2\n", "NV50INFO report, format 1\n", 1)
    rep = re.sub(r"(?m)^sha256 [0-9a-f]{64} BIOS.TXT \d+ bytes$", "sha256 %s PROM.ROM 8192 bytes" % ("0" * 64), rep)
    files["REPORT.TXT"] = rep.encode()
    z = mutate(pkg_dir, work / "format1", files=files)
    rc, out, _ = check(work, z)
    expect(rc == 0 and verdict(out) == "supported as is", "format 1: %r\n%s" % (verdict(out), out))
    expect("1. format 1;" in out and "3. images (format 1): PROM.ROM only, 8192 bytes" in out and
           "bios-trace: version 62.92.99.00.01, 7 distinct opcodes, 0 refused in all" in out and
           "test_bios with the image" in out and ask(out) is None, "format 1's image checks:\n" + out)


def test_hostile_bios(work, pkg_dir):
    """A hostile BIOS.TXT: refused, or its bad lines left out."""
    def run(name, bios=(), text=None):
        files = None
        if text is not None:
            files = read_pkg(pkg_dir)
            files["BIOS.TXT"] = text
        z = mutate(pkg_dir, work / ("bios-" + name), bios=bios, files=files)
        rc, out, w = check(work, z)
        expect(not (ROOT / "evil.txt").exists() and not (w.parent / "evil.txt").exists(), "%s wrote outside" % name)
        return rc, out

    t = (pkg_dir / "BIOS.TXT").read_bytes()
    for name, text, why in (("binary", t.replace(b"string signon ", b"string signon \xff\x00"), "ASCII"),
                            ("control", t.replace(b"string signon ", b"string signon \x1b[2J"), "printable ASCII"),
                            ("long", t.replace(b"date 12/14/26", b"date " + b"9" * 5000), "a line of"),
                            ("lines", t + b"# x\n" * 25000, "lines, above"),
                            ("twice", t + b"[hex]\n", "section [hex] twice"),
                            ("format", t.replace(b"BIOS format 2", b"BIOS format 9"), "not format 2"),
                            ("huge", t + b"#" * (600 << 10), "bytes, above")):
        rc, out = run(name, text=text)
        expect(rc == 2 and "REFUSED" in out and why in out, "BIOS.TXT %s: exit %d\n%s" % (name, rc, out))

    files = read_pkg(pkg_dir)
    del files["BIOS.TXT"]
    rep = re.sub(r"(?m)^sha256 [0-9a-f]{64} BIOS.TXT \d+ bytes\n", "", files["REPORT.TXT"].decode())
    files["REPORT.TXT"] = rep.encode()
    rc, out, _ = check(work, mutate(pkg_dir, work / "bios-none", files=files))
    expect(rc == 2 and "no BIOS.TXT in the package" in out, "format 2 without BIOS.TXT:\n" + out)

    # lines a parser must not trust: an offset past the image, an absurd
    # size, the x86 entry, shell and Python in the text
    rc, out = run("far", bios=[("\nselfcheck same\n[scripts]", "\nhex fffff 41 41\nhex 1ffff 41\nselfcheck same\n[scripts]"),
                               ("string signon Synthetic test VGA BIOS", "string signon $(touch evil.txt); __import__('os')")])
    expect(rc == 0 and verdict(out) == "supported as is" and "BIOS.TXT has 1 lines that do not parse" in out and
           "BIOS.TXT: 1 hex lines lie past the image's size" in out and ask(out) == "BIOS.TXT's hex is not consistent",
           "offsets past the image:\n" + out)
    rc, out = run("x86", bios=[("\nhex 00000 55 aa 10\n", "\nhex 00000 55 aa 10 eb 4b 90 90\n")])
    expect(rc == 0 and "its hex holds bytes 3-0x17 of the image, the x86 entry" in out, "the x86 entry:\n" + out)
    rc, out = run("size", bios=[("\nsize 8192\n", "\nsize 9999999\n")])
    expect(rc == 0 and verdict(out) == "supported as is" and "no image rebuilt from its hex" in out,
           "an absurd size:\n" + out)
    rc, out = run("census", bios=[("census 03a0 5b:1", "census 03a0 5b:99999 zz:1 " + "5b:1 " * 300)])
    expect(rc == 0 and "BIOS.TXT has 1 lines that do not parse" in out, "a census that does not parse:\n" + out)


def roms():
    """The owner's images, as core/tests/test_bios.c finds them."""
    if os.environ.get("NV50_TEST_ROM"):
        return [Path(os.environ["NV50_TEST_ROM"])]
    d = Path(os.environ.get("VM_DIR") or Path(os.environ.get("HOME", ".")) / "win98")
    return [d / n for n in ("vbios-62.92.12.00.04.rom", "vbios-62.92.89.00.07.rom", "vbios-62.92.af.00.0b.rom")
            if (d / n).is_file()]


def tool_out(*args):
    p = subprocess.run([str(BUILD / "nv50tool")] + list(args), cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL)
    return p.returncode, p.stdout.decode(errors="replace")


def test_roms(work):
    """The analysis NV50INFO runs on the PC (bios-info, the same code)
    against the host's tools, on the owner's images."""
    n = 0
    for rom in roms():
        n += 1
        rc, info = tool_out("bios-info", "--rom", str(rom))
        expect(rc == 0 and info.startswith("# NV50INFO BIOS format 2\n"), "%s: bios-info exit %d" % (rom.name, rc))
        expect("\nselfcheck same\n" in info and "\nend\n" in info, "%s: selfcheck and end" % rom.name)
        expect(not re.search(r"(?m)^hex 000(0[3-9a-f]|1[0-7]) ", info), "%s: no x86 entry in the hex" % rom.name)
        # the tables: the very text of dcb --rom
        rc, dcb = tool_out("dcb", "--rom", str(rom))
        tables = info.split("\n[tables]\n", 1)[1].split("\n[hex]\n", 1)[0] + "\n"
        expect(rc == 0 and tables == dcb, "%s: [tables] is not dcb --rom's output" % rom.name)
        # every script's opcode count: bios-trace --part, 16 at a time
        scripts = re.findall(r"(?m)^script ([0-9a-f]{4,5}) \S+ ops (\d+) done$", info)
        expect(len(scripts) == len(re.findall(r"(?m)^script ", info)), "%s: a walk stops" % rom.name)
        seen = {}
        for at, ops in scripts:
            seen.setdefault(at, ops)
        ats = list(seen)
        for k in range(0, len(ats), 16):
            rc, tr = tool_out("bios-trace", "--rom", str(rom), "--part", ",".join(ats[k:k + 16]))
            got = dict(re.findall(r"(?m)^part ([0-9a-f]{4,5}) \(0x[0-9a-f]+\): (\d+) opcodes", tr))
            for at in ats[k:k + 16]:
                expect(got.get(at) == seen[at], "%s: script %s: %s opcodes, bios-trace --part %s" %
                       (rom.name, at, seen[at], got.get(at)))
        # the opcodes met, and refused: bios-trace's census
        rc, tr = tool_out("bios-trace", "--rom", str(rom))
        m = re.search(r"(?m)^census: opcodes \(value name count\):(.*)$", tr)
        census = set(re.findall(r" ([0-9a-f]{2}) [A-Z0-9_?]+ \d+", m.group(1))) if m else set()
        mine = set(re.findall(r"(?m)^opcode ([0-9a-f]{2}) ", info))
        expect(census and census == mine, "%s: opcodes met %s, bios-trace %s" % (rom.name, sorted(mine), sorted(census)))
        refused = set(re.findall(r" ([0-9a-f]{2}) [A-Z0-9_?]+ \d+ REFUSED", m.group(1))) if m else set()
        unported = set(re.findall(r"(?m)^opcode ([0-9a-f]{2}) \S+ \d+ (?:unported|unknown)$", info))
        expect(refused == unported, "%s: unported %s, bios-trace refuses %s" % (rom.name, sorted(unported), sorted(refused)))
        # the chip script and the fan: fanctl --rom
        rc, fan = tool_out("fanctl", "--rom", str(rom))
        chip = re.search(r"(?m)^the VBIOS's script for the chip: 0x([0-9a-f]+), (\d+) registers", fan)
        dev = re.search(r"(?m)^external device \d+: type 70 \(ADT7473\) at ([0-9a-f]{2})", fan)
        pat = re.search(r"(?m)^i2c_chip (.*)$", info)
        if chip and dev:
            want = "ADT7473 %s script %s count %s" % (dev.group(1), chip.group(1), chip.group(2))
        else:
            want = "none"
        expect(pat and pat.group(1) == want, "%s: i2c_chip %r, fanctl %r" % (rom.name, pat and pat.group(1), want))
        gpio = re.search(r"(?m)^fan GPIO: (.*)$", fan)
        fpat = re.search(r"(?m)^fan (none|pwm-(?:linear|trip) line (\d+) .*|gpio-other .*)$", info)
        expect(gpio and fpat and (gpio.group(1).startswith("none") == (fpat.group(1) == "none")) and
               (not fpat.group(2) or gpio.group(1) == "line %s, PWM" % fpat.group(2)),
               "%s: fan %r, fanctl %r" % (rom.name, fpat and fpat.group(1), gpio and gpio.group(1)))
    print("test_check: %d of the owner's images against the host's tools%s" %
          (n, "" if n else " (none: NV50_TEST_ROM, $VM_DIR)"))


def test_hostile(work, pkg_dir):
    files = read_pkg(pkg_dir)
    small = {"REPORT.TXT": files["REPORT.TXT"], "REGS.TXT": files["REGS.TXT"], "PCI.TXT": files["PCI.TXT"],
             "BIOS.TXT": files["BIOS.TXT"]}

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
    out = hostile("firmware-deep", lambda zz: (with_small(zz), zz.writestr("NV50INFO/FIRMWARE/X/PROM.ROM", b"x")))
    expect("8.3" in out, "firmware-deep's reason")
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
    rt = work / "runtime"
    (pkg / "NV50INFO" / "FIRMWARE").mkdir(parents=True)
    (rt / "NV50INFO" / "FIRMWARE").mkdir(parents=True)
    t = BUILD / "tools" / "cardinfo" / "tests" / "test_cardinfo"
    p = subprocess.run([str(t)], env=dict(os.environ, CI_OUT=str(pkg), CI_OUT_RT=str(rt)), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    if p.returncode:
        print(p.stdout.decode(errors="replace"))
        print("test_check: test_cardinfo failed")
        return 1
    test_zip(pkg / "NV50INFO", pkg / "NV50INFO.ZIP")
    test_verdicts(work, pkg / "NV50INFO", pkg / "NV50INFO.ZIP")
    test_bios(work, pkg / "NV50INFO")
    test_runtime(work, rt / "NV50INFO")
    test_screen(work)
    test_format1(work, pkg / "NV50INFO")
    test_hostile(work, pkg / "NV50INFO")
    test_hostile_bios(work, pkg / "NV50INFO")
    test_roms(work)

    # a ZIP holding the FIRMWARE folder as well: read without it
    z = work / "withfw.zip"
    files = read_pkg(pkg / "NV50INFO")
    with zipfile.ZipFile(z, "w") as zz:
        for n, d in files.items():
            zz.writestr("NV50INFO/" + n, d)
        zz.writestr("NV50INFO/FIRMWARE/", b"")
        zz.writestr("NV50INFO/FIRMWARE/PROM.ROM", (pkg / "NV50INFO" / "FIRMWARE" / "PROM.ROM").read_bytes())
    rc, out, _ = check(work, z)
    expect(rc == 0 and verdict(out) == "supported as is" and "left unread: NV50INFO/FIRMWARE/PROM.ROM" in out,
           "a ZIP with FIRMWARE/:\n" + out)
    if fails:
        print("test_check: %d failures (the runs are in %s)" % (fails, work))
        return 1
    shutil.rmtree(work)
    print("test_check: ok (%d check runs)" % runs)
    return 0


if __name__ == "__main__":
    sys.exit(main())
