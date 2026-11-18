#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""eipsample.py - where the guest's CPU is: a sampling profile through the QEMU monitor.

    eipsample.py [--sock MON] [--seconds S] [--hz N] [--out FILE]
                 [--module NAME=BASE[:SIZE][,NMFILE]]... [--top N]

Samples the guest's EIP and CS with HMP `info registers` (the VM keeps
running; each sample is its own short monitor connection, as vmctl.py's
commands are, so romguard.py's polls go on between them), N times a second
(default 25) for S seconds (default 10), and prints where the samples
fell: ring 0 (CS's low two bits 0) against ring 3, then each --module's
share and, with an NMFILE (`i686-w64-mingw32-nm -n` of the module's
unstripped image: "address type name" lines, absolute addresses), its
functions. Addresses in no module are grouped by their upper 12 bits
(1 MiB blocks). --out keeps the raw samples ("eip cs" in hex, one a
line) for another look.

For nv50gl.dll (image base 0x6A000000, stripped): link an unstripped copy
with the same recipe (`make -C gl32 OUT=../tmp/x LDFLAGS="<the Makefile's
without -s>"`), its text is at the same addresses.

A profile of a guest that the host's perf cannot give (kernel.perf_event_paranoid
4 on the dev host). The sample rate is the monitor's: about 25 to 40 a
second; a few hundred samples tell shares above a few per cent apart.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vmctl  # noqa: E402


def load_nm(path):
    syms = []
    with open(path, errors="replace") as f:
        for line in f:
            p = line.split()
            if len(p) == 3 and p[1] in "tT":
                syms.append((int(p[0], 16), p[2]))
    syms.sort()
    return syms


def sym_of(syms, addr):
    lo, hi = 0, len(syms)
    while lo < hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= addr:
            lo = mid + 1
        else:
            hi = mid
    return syms[lo - 1][1] if lo else "?"


def main(argv):
    sock = vmctl.DEFAULT_SOCK
    seconds, hz, out, top = 10.0, 25.0, None, 25
    modules = []
    a = argv[1:]
    while a:
        o = a.pop(0)
        if o == "--sock":
            sock = a.pop(0)
        elif o == "--seconds":
            seconds = float(a.pop(0))
        elif o == "--hz":
            hz = float(a.pop(0))
        elif o == "--out":
            out = a.pop(0)
        elif o == "--top":
            top = int(a.pop(0))
        elif o == "--module":
            spec = a.pop(0)
            nm = None
            if "," in spec:
                spec, nm = spec.split(",", 1)
            name, rng = spec.split("=", 1)
            base, _, size = rng.partition(":")
            modules.append((name, int(base, 0), int(size, 0) if size else 0x1000000, load_nm(nm) if nm else None))
        else:
            sys.stderr.write(__doc__)
            return 2
    samples = []
    t0 = time.time()
    k = 0
    while time.time() - t0 < seconds:
        try:
            m = vmctl.Monitor(sock)
            r = m.cmd("info registers")
            m.s.close()
        except OSError as e:
            sys.stderr.write(f"eipsample: monitor: {e}\n")
            break
        e = re.search(r"EIP=([0-9a-f]+)", r)
        c = re.search(r"CS =([0-9a-f]+)", r)
        if e and c:
            samples.append((int(e.group(1), 16), int(c.group(1), 16)))
        k += 1
        wait = t0 + k / hz - time.time()
        if wait > 0:
            time.sleep(wait)
    n = len(samples)
    if out:
        with open(out, "w") as f:
            for eip, cs in samples:
                f.write(f"{eip:08x} {cs:04x}\n")
    if not n:
        print("eipsample: no samples")
        return 1
    ring0 = sum(1 for _, cs in samples if (cs & 3) == 0)
    print(f"eipsample: {n} samples in {time.time() - t0:.1f} s; ring 0: {ring0} ({100.0 * ring0 / n:.1f} %), "
          f"ring 3: {n - ring0} ({100.0 * (n - ring0) / n:.1f} %)")
    by_mod, by_fn, other = {}, {}, {}
    for eip, cs in samples:
        for name, base, size, syms in modules:
            if base <= eip < base + size and (cs & 3) == 3:
                by_mod[name] = by_mod.get(name, 0) + 1
                if syms:
                    fn = name + ":" + sym_of(syms, eip)
                    by_fn[fn] = by_fn.get(fn, 0) + 1
                break
        else:
            key = f"{'ring0' if (cs & 3) == 0 else 'ring3'} {eip >> 20:03x}xxxxx"
            other[key] = other.get(key, 0) + 1
    for title, d in (("modules", by_mod), ("functions", by_fn), ("elsewhere (1 MiB blocks)", other)):
        if not d:
            continue
        print(f"-- {title}")
        for key, v in sorted(d.items(), key=lambda kv: -kv[1])[:top]:
            print(f"{v:6d} {100.0 * v / n:5.1f} %  {key}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
