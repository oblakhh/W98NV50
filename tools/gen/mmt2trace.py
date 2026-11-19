#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mmt2trace.py - MMIO traces in one comparable format.

Turns a kernel mmiotrace of nouveau (raw, or decoded by envytools' demmio)
into the trace format the core's golden fixtures use, normalises the raw
traces the core's recorder writes (core/tests/test_trace.c), and compares.
Procedure: docs/hw/bringup.md "Taking and comparing a nouveau trace".

Trace format (one access or run per line, '#' comments):

    <op><space> <offset> <value> [xN | pN] [# source]

    op      W or R, followed by the space: 0 = BAR0 register, 1 = BAR1,
            3 = BAR3 (nouveau's "BAR2"), M = VRAM through the PRAMIN window
            (offset is then the VRAM address: 0x700000 + x after
            0x1700 = v becomes VRAM (v << 16) + x)
    offset  hex, BAR offset or VRAM address
    value   hex; "a/b" for a pair run
    xN      N consecutive 32-bit writes of value, offset + 4 each
    pN      N repetitions of the pair (a at offset, b at offset + 4),
            offset + 8 each (PTE/PDE fills: low word, high word)
    source  the core's NV_SRC tag: the nouveau file:line it ports

Consecutive identical reads (polls) with the same source collapse into one line.

Commands:
    normalize RAW                 recorder output -> trace (stdout)
    convert MMIOTRACE|DEMMIO      nouveau capture -> trace (stdout)
    compare A B [--writes-only] [--no-mem] [--tags]
    check FIXTURES_DIR RAW_DIR    make test: fixtures equal normalized raw
    update FIXTURES_DIR RAW_DIR   make gen-traces
    srccheck NVKM_DIR TRACE...    every source tag names nouveau lines that do
                                  this access (make test, when ref/ exists)
    selftest
"""
import difflib
import re
import sys
from pathlib import Path

HEADER = "# nvlegacy MMIO trace v1 (tools/gen/mmt2trace.py; format in its docstring)\n"


class Ev:
    __slots__ = ("op", "sp", "off", "val", "val2", "n", "kind", "tag")

    def __init__(self, op, sp, off, val, n=1, tag=None, kind="x", val2=None):
        self.op, self.sp, self.off, self.val, self.n = op, sp, off, val, n
        self.kind, self.val2, self.tag = kind, val2, tag

    def line(self, tags=True):
        if self.kind == "p":
            s = f"{self.op}{self.sp} {self.off:08x} {self.val:08x}/{self.val2:08x} p{self.n}"
        else:
            s = f"{self.op}{self.sp} {self.off:08x} {self.val:08x}"
            if self.n > 1:
                s += f" x{self.n}"
        if tags and self.tag:
            s += f" # {self.tag}"
        return s


LINE_RE = re.compile(r"^([WR])([013M]) ([0-9a-fA-F]+) ([0-9a-fA-F]+)(?:/([0-9a-fA-F]+))?(?: ([xp])(\d+))?(?:\s+#\s*(.*))?$")


def parse_trace(text):
    """Trace or raw recorder output -> list of Ev and comment strings."""
    out = []
    for raw in text.splitlines():
        line = raw.rstrip()
        if not line:
            continue
        if line.startswith("#"):
            out.append(line)
            continue
        m = LINE_RE.match(line)
        if not m:
            raise ValueError(f"bad trace line: {line!r}")
        op, sp, off, val, val2, kind, n, tag = m.groups()
        ev = Ev(op, sp, int(off, 16), int(val, 16), int(n) if n else 1, tag, kind or "x",
                int(val2, 16) if val2 else None)
        out.append(ev)
    return out


def expand_pramin(items):
    """BAR0 accesses inside the PRAMIN window become M accesses at VRAM addresses."""
    base = None
    out = []
    for it in items:
        if isinstance(it, Ev) and it.sp == "0":
            if it.op == "W" and it.off == 0x1700:
                base = it.val << 16 if it.kind == "x" else None
            elif 0x700000 <= it.off < 0x800000 and base is not None:
                it = Ev(it.op, "M", base + it.off - 0x700000, it.val, it.n, it.tag, it.kind, it.val2)
        out.append(it)
    return out


def merge(items):
    """Run-merge writes, pair-compress alternating writes, collapse repeated reads."""
    # 1. runs of equal writes at consecutive addresses (same tag)
    runs = []
    for it in items:
        p = runs[-1] if runs else None
        if (isinstance(it, Ev) and isinstance(p, Ev) and it.op == "W" and p.op == "W" and it.kind == "x"
                and p.kind == "x" and it.sp == p.sp and it.val == p.val and it.tag == p.tag
                and it.off == p.off + 4 * p.n):
            p.n += it.n
            continue
        if isinstance(it, Ev) and it.op == "R" and isinstance(p, Ev) and p.op == "R" and \
                (it.sp, it.off, it.val, it.tag) == (p.sp, p.off, p.val, p.tag):
            continue
        runs.append(Ev(it.op, it.sp, it.off, it.val, it.n, it.tag, it.kind, it.val2) if isinstance(it, Ev) else it)
    # 2. pairs: W a @o, W b @o+4, W a @o+8, W b @o+12, ... (single writes, same tag)
    out = []
    i = 0
    single = lambda e: isinstance(e, Ev) and e.op == "W" and e.kind == "x" and e.n == 1
    while i < len(runs):
        e = runs[i]
        if single(e) and i + 3 < len(runs) and single(runs[i + 1]):
            f = runs[i + 1]
            if f.sp == e.sp and f.tag == e.tag and f.off == e.off + 4:
                k = 1
                while i + 2 * k + 1 < len(runs):
                    g, h = runs[i + 2 * k], runs[i + 2 * k + 1]
                    if not (single(g) and single(h) and g.sp == e.sp and h.sp == e.sp and g.tag == e.tag
                            and h.tag == e.tag and g.val == e.val and h.val == f.val
                            and g.off == e.off + 8 * k and h.off == e.off + 8 * k + 4):
                        break
                    k += 1
                if k >= 2:
                    out.append(Ev("W", e.sp, e.off, e.val, k, e.tag, "p", f.val))
                    i += 2 * k
                    continue
        if isinstance(e, Ev) and e.kind == "p" and out and isinstance(out[-1], Ev) and out[-1].kind == "p":
            q = out[-1]
            if (q.sp, q.val, q.val2, q.tag) == (e.sp, e.val, e.val2, e.tag) and e.off == q.off + 8 * q.n:
                q.n += e.n
                i += 1
                continue
        out.append(e)
        i += 1
    return out


def render(items, tags=True):
    lines = [HEADER.rstrip("\n")]
    for it in items:
        lines.append(it.line(tags) if isinstance(it, Ev) else it)
    return "\n".join(lines) + "\n"


def normalize_text(text):
    items = [it for it in parse_trace(text) if not (isinstance(it, str) and it.startswith("# nvlegacy MMIO trace"))]
    return render(merge(expand_pramin(items)))


# ---------------------------------------------------------------- captures

DEMMIO_MMIO = re.compile(r"^\[\d+\]\s+(?:[\d.]+\s+)?MMIO32 ([WR]) 0x([0-9a-f]+) 0x([0-9a-f]+)")
DEMMIO_MEM = re.compile(r"^\[\d+\]\s+[\d.]+,\s+MEM32 ([0-9a-f]+) (<=|=>) ([0-9a-f]+)")
DEMMIO_FB = re.compile(r"^\[\d+\]\s+[\d.]+,\s+FB32 ([0-9a-f]+) (<=|=>) ([0-9a-f]+)")
DEMMIO_RAMIN = re.compile(r"^\[\d+\]\s+[\d.]+\s+RAMIN32 ([0-9a-f]+)(?: [0-9a-f]+)? (<=|=>) ([0-9a-f]+)")
RAW_ACCESS = re.compile(r"^([RW]) (\d+) ([\d.]+) (\d+) (0x[0-9a-f]+|[0-9a-f]+) (0x[0-9a-f]+|[0-9a-f]+)")


def convert_text(text, bars=None):
    """Kernel mmiotrace text (raw) or demmio output -> trace items.

    Raw lines: 'W 4 <ts> <map> <phys> <value> ...'; BAR bases from the
    first NVIDIA 'PCIDEV' line (as demmio parses it) or from `bars`.
    trace_marker lines ('MARK <ts> <text>', e.g. the phase markers of
    tools/linux/mmiotrace-nouveau.sh) become '# mark: <text>' comments, so a
    converted trace can still be cut at them."""
    items = []
    for line in text.splitlines():
        if line.startswith("MARK "):
            t = line.split(None, 2)
            items.append("# mark: " + (t[2].strip() if len(t) > 2 else ""))
            continue
        if line.startswith("PCIDEV ") and bars is None:
            t = line.split()
            if len(t) >= 15 and int(t[2], 16) >> 16 == 0x10de:
                b = [int(x, 16) & ~0xf for x in t[4:8]]
                ln = [int(x, 16) for x in t[11:15]]
                bars = {"0": (b[0], ln[0]), "1": (b[1], ln[1]),
                        "3": (b[2], ln[2]) if b[2] else (b[3], ln[3])}
            continue
        m = RAW_ACCESS.match(line)
        if m:
            op, width, _, _, addr, val = m.groups()
            if width != "4" or not bars:
                continue
            addr, val = int(addr, 16), int(val, 16)
            for sp, (base, size) in bars.items():
                if base <= addr < base + size:
                    items.append(Ev(op, sp, addr - base, val))
                    break
            continue
        m = DEMMIO_MMIO.match(line)
        if m:
            items.append(Ev(m.group(1), "0", int(m.group(2), 16), int(m.group(3), 16)))
            continue
        for rx, sp in ((DEMMIO_MEM, "M"), (DEMMIO_FB, "1"), (DEMMIO_RAMIN, "3")):
            m = rx.match(line)
            if m:
                items.append(Ev("W" if m.group(2) == "<=" else "R", sp, int(m.group(1), 16), int(m.group(3), 16)))
                break
    return render(merge(expand_pramin(items)))


# ---------------------------------------------------------------- compare

def comparable(text, writes_only, no_mem, no_tags):
    out = []
    for it in parse_trace(text):
        if isinstance(it, str):
            continue
        if writes_only and it.op == "R":
            continue
        if no_mem and it.sp in "M3":
            continue
        out.append(it.line(tags=not no_tags))
    return out


def compare(a, b, writes_only=False, no_mem=False, no_tags=True):
    la = comparable(Path(a).read_text(), writes_only, no_mem, no_tags)
    lb = comparable(Path(b).read_text(), writes_only, no_mem, no_tags)
    return list(difflib.unified_diff(la, lb, a, b, lineterm="", n=2))


def check(fixtures, rawdir, update=False):
    fixtures, rawdir = Path(fixtures), Path(rawdir)
    raws = sorted(rawdir.glob("*.raw"))
    if not raws:
        print(f"mmt2trace: no raw traces in {rawdir}")
        return 1
    bad = 0
    for r in raws:
        want = fixtures / (r.stem + ".trace")
        got = normalize_text(r.read_text())
        if update:
            fixtures.mkdir(parents=True, exist_ok=True)
            want.write_text(got)
            print(f"mmt2trace: wrote {want} ({got.count(chr(10))} lines)")
            continue
        if not want.exists():
            print(f"mmt2trace: {want} missing (run make gen-traces and review)")
            bad += 1
            continue
        if want.read_text() != got:
            diff = list(difflib.unified_diff(want.read_text().splitlines(), got.splitlines(),
                                             str(want), str(r) + " (normalized)", lineterm="", n=2))
            print("\n".join(diff[:60]))
            print(f"mmt2trace: {want.name}: register sequence changed ({len(diff)} diff lines); "
                  f"if intended, make gen-traces and review the diff")
            bad += 1
    if not update:
        extra = sorted(set(p.stem for p in fixtures.glob("*.trace")) - set(r.stem for r in raws))
        for e in extra:
            print(f"mmt2trace: fixture {e}.trace has no raw trace")
            bad += 1
        if not bad:
            print(f"mmt2trace: {len(raws)} golden traces match")
    return 1 if bad else 0


# ---------------------------------------------------------------- source tags

TAG_RE = re.compile(r"^([\w./]+\.[ch]):(\d+)(?:-(\d+))?\b")
ACCESS_RE = re.compile(r"nvkm_(?:wr32|rd32|mask|wo32|wo64|msec)\b|VMM_WO064|VMM_FO064|nvkm_wo64")
REG_RE = re.compile(r"nvkm_(?:wr32|rd32|mask)\(\s*[^,()]+(?:\([^()]*\))?[^,]*,\s*(0x[0-9a-fA-F]+)\b([^,]*),")


def srccheck(nvkm, traces):
    """What this checks, and no more: every tagged access cites nouveau
    lines that exist and contain a register/instance access macro; for a
    BAR0 access cited on a single line holding a literal register, the
    offset must equal it (or lie in the window above it when the line adds
    an index). Values, order and instance-memory offsets are never compared.
    Tags starting with "ours:" name core code with no nouveau counterpart
    and are only counted."""
    nvkm = Path(nvkm)
    bad = checked = offsets = ours = 0
    cache = {}
    for t in traces:
        for it in parse_trace(Path(t).read_text()):
            if not isinstance(it, Ev) or not it.tag:
                continue
            if it.tag.startswith("ours:"):
                ours += 1
                continue
            m = TAG_RE.match(it.tag)
            if not m:
                print(f"srccheck: {t}: tag without file:line: {it.tag}")
                bad += 1
                continue
            f, a, b = m.group(1), int(m.group(2)), int(m.group(3) or m.group(2))
            if f not in cache:
                path = nvkm / f
                cache[f] = path.read_text(errors="replace").splitlines() if path.exists() else None
            src = cache[f]
            if src is None or b > len(src) or a > b:
                print(f"srccheck: {t}: {it.tag}: no such nouveau lines")
                bad += 1
                continue
            text = "\n".join(src[a - 1:b])
            checked += 1
            if not ACCESS_RE.search(text):
                print(f"srccheck: {t}: {it.tag}: cited lines do no register/instance access: {text.strip()[:80]!r}")
                bad += 1
                continue
            if it.sp == "0" and a == b:
                r = REG_RE.search(text)
                if r:
                    offsets += 1
                    lit = int(r.group(1), 16)
                    indexed = "+" in r.group(2)
                    if not (it.off == lit or (indexed and lit <= it.off < lit + 0x20000)):
                        print(f"srccheck: {t}: {it.line()}: nouveau line has register {lit:#x}: {text.strip()[:80]!r}")
                        bad += 1
    print(f"srccheck: {checked} tagged lines: cited nouveau lines exist and contain an access macro "
          f"(under {nvkm}); register offset compared for {offsets} of them (single-line BAR0 literal); "
          f"values, order and instance-memory offsets not checked; {ours} 'ours:' lines skipped; {bad} problems")
    return 1 if bad else 0


# ---------------------------------------------------------------- selftest

def selftest():
    raw = """# step: x
W0 00001700 00000030 # a
W0 00700000 00000000 x4 # b
W0 00700010 00000000 # b
R0 00070000 00000000 # c
R0 00070000 00000000 # c
W3 00001000 00000001 # d
W3 00001004 00000002 # d
W3 00001008 00000001 # d
W3 0000100c 00000002 # d
W3 00001010 00000001 # d
W3 00001014 00000002 # d
"""
    got = normalize_text(raw).splitlines()
    exp = [HEADER.rstrip("\n"), "# step: x", "W0 00001700 00000030 # a", "WM 00300000 00000000 x5 # b",
           "R0 00070000 00000000 # c", "W3 00001000 00000001/00000002 p3 # d"]
    assert got == exp, got
    assert normalize_text("\n".join(got)) == "\n".join(got) + "\n", "normalize is not idempotent"
    # kernel mmiotrace raw, NVIDIA device with BAR0 at 0xf2000000 (lengths 16M/256M/32M)
    mmt = ("PCIDEV 0100 10de0615 10 f2000000 e000000c 0 f000000c 0 0 0 1000000 10000000 0 2000000 0 0 0 nvidia\n"
           "W 4 1.000 1 0xf2400804 0xc0000000 0x0 0\n"
           "MARK 1.0005 nvlegacy: bind\n"
           "W 4 1.001 1 0xf2001700 0x30 0x0 0\n"
           "W 4 1.002 1 0xf2700008 0x5 0x0 0\n"
           "R 4 1.003 1 0xf0000010 0x7 0x0 0\n")
    got = convert_text(mmt).splitlines()[1:]
    assert got == ["W0 00400804 c0000000", "# mark: nvlegacy: bind", "W0 00001700 00000030", "WM 00300008 00000005",
                   "R3 00000010 00000007"], got
    # demmio output
    dm = ("[0] 18.000001 MMIO32 W 0x400804 0xc0000000 PGRAPH.DISPATCH_TRAP <= 0xc0000000\n"
          "[0] MMIO32 W 0x400328 0x00600000 PGRAPH.CTXCTL_DATA <= ret\n"
          "[0] 18.000002, MEM32 300008 <= 5\n"
          "[0] 18.000003 RAMIN32 10 3f000010 <= 7\n"
          "SLEEP 1.0ms\n")
    got = convert_text(dm).splitlines()[1:]
    assert got == ["W0 00400804 c0000000", "W0 00400328 00600000", "WM 00300008 00000005", "W3 00000010 00000007"], got
    print("mmt2trace: selftest ok")
    return 0


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    cmd = argv[0]
    if cmd == "normalize" and len(argv) == 2:
        sys.stdout.write(normalize_text(Path(argv[1]).read_text()))
        return 0
    if cmd == "convert" and len(argv) == 2:
        sys.stdout.write(convert_text(Path(argv[1]).read_text(errors="replace")))
        return 0
    if cmd == "compare" and len(argv) >= 3:
        d = compare(argv[1], argv[2], "--writes-only" in argv, "--no-mem" in argv, "--tags" not in argv)
        print("\n".join(d) if d else "mmt2trace: equal")
        return 1 if d else 0
    if cmd in ("check", "update") and len(argv) == 3:
        return check(argv[1], argv[2], update=(cmd == "update"))
    if cmd == "srccheck" and len(argv) >= 3:
        return srccheck(argv[1], argv[2:])
    if cmd == "selftest":
        return selftest()
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
