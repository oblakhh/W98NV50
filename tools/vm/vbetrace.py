#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""vbetrace.py - QEMU's trace of the card's trapped accesses, cut at the guest's log lines.

    vbetrace.py on|off                     switch the trace events on or off (HMP)
    vbetrace.py marks TRACE                list the guest's log lines found in TRACE
    vbetrace.py cut TRACE FROM TO [--all]  the card's accesses between the first log
                                           line matching FROM and the next one
                                           matching TO (Python regular expressions),
                                           decoded; --all: every access, not only
                                           the summary and the I2C transactions

The VM must run with a trace file (run-win98.sh VM_TRACE=FILE, which adds
`-trace file=FILE -msg timestamp=on`). `on` enables QEMU's log-backend events

    vfio_region_read, vfio_region_write   the card's BARs that trap: BAR5, the
                                          128-byte I/O window (+0 and +4 enable
                                          it, +8 the MMIO address, +0xc the
                                          data), always; BAR0 too with
                                          VM_TRACE_NOMMAP=1 (x-no-mmap)
    vfio_vga_read, vfio_vga_write         the legacy VGA ports and 0xA0000-0xBFFFF
    memory_region_ops_write               every emulated device write, kept for two
                                          of them: the debugcon port 0xE9 (nv50.drv,
                                          nv50hal.dll and the test programs log
                                          there) and COM1 (the VxD's log)

so the guest's own log lines land in the trace in order with the card's
accesses; `cut` finds them there. Switch the events on just before the
part to trace and off after it: every emulated write is traced while they
are on. Each HMP call is one short monitor connection (vmctl.py).

The decoding: BAR5's window as register reads and writes (an address
written at +8, the data at +0xc); the VGA CRTC, sequencer and graphics
registers by index (CRxx, SRxx, GRxx); the I2C ports' registers (0xe138,
0xe150, ...: SCL bit 0, SDA bit 1, nouveau's busnv50.c) decoded into
START, the bytes with their ACK or NAK, and STOP, the line state taken
from each write and corrected by each read (a read shows what the device
drives). docs/environment.md 5.22 has the procedure.
"""
import os
import re
import subprocess
import sys
from collections import Counter, OrderedDict

EVENTS = ["vfio_region_read", "vfio_region_write", "vfio_vga_read", "vfio_vga_write", "memory_region_ops_write"]
I2C_PORTS = {0x00e138: 0, 0x00e150: 1, 0x00e168: 2, 0x00e180: 3, 0x00e254: 4, 0x00e274: 5,
             0x00e764: 6, 0x00e780: 7, 0x00e79c: 8, 0x00e7b8: 9}
IO_BAR = 5
IO_ADDR, IO_DATA = 0x8, 0xc     # BAR5: +0 and +4 enable the window, +8 the address, +0xc the data

R_RW = re.compile(r"vfio_region_write\s+\((\S*?):region(\d+)\+0x([0-9a-f]+), 0x([0-9a-f]+), (\d+)\)")
R_RR = re.compile(r"vfio_region_read\s+\((\S*?):region(\d+)\+0x([0-9a-f]+), (\d+)\) = 0x([0-9a-f]+)")
R_VW = re.compile(r"vfio_vga_write\s+\(0x([0-9a-f]+), 0x([0-9a-f]+), (\d+)\)")
R_VR = re.compile(r"vfio_vga_read\s+\(0x([0-9a-f]+), (\d+)\) = 0x([0-9a-f]+)")
R_MW = re.compile(r"memory_region_ops_write cpu \S+ mr \S+ addr 0x([0-9a-f]+) value 0x([0-9a-f]+) size (\d+) name '([^']*)'")
R_TS = re.compile(r"^(\d{4}-\d\d-\d\dT(\d\d):(\d\d):(\d\d\.\d+)Z) ")


def hmp(cmd):
    here = os.path.dirname(os.path.abspath(__file__))
    r = subprocess.run([sys.executable, os.path.join(here, "vmctl.py"), "hmp", cmd], capture_output=True, text=True,
                       timeout=25)
    return (r.stdout + r.stderr).strip()


def secs(line):
    m = R_TS.match(line)
    if not m:
        return None
    return int(m.group(2)) * 3600 + int(m.group(3)) * 60 + float(m.group(4))


def events(path):
    """(t, kind, fields) in trace order; kinds: 'log' (a whole guest log line:
    fields = (source, text)), 'rd'/'wr' (BAR5 window register: (reg, value)),
    'bar' (another trapped BAR access: (op, region, off, value)), 'vga'
    (op, port or address, value, size)."""
    lines = {"debugcon": [], "com1": []}
    io_addr = None
    with open(path, "r", errors="replace") as f:
        for line in f:
            t = secs(line)
            m = R_MW.search(line)
            if m:
                addr, val, name = int(m.group(1), 16), int(m.group(2), 16), m.group(4)
                if name == "isa-debugcon":
                    src = "debugcon"
                elif name == "serial" and addr & 7 == 0:
                    src = "com1"
                else:
                    continue
                ch = chr(val & 0xFF)
                if ch == "\n":
                    yield t, "log", (src, "".join(lines[src]).rstrip("\r"))
                    lines[src] = []
                else:
                    lines[src].append(ch)
                continue
            m = R_RW.search(line)
            if m:
                reg, off, val = int(m.group(2)), int(m.group(3), 16), int(m.group(4), 16)
                if reg == IO_BAR and off == IO_ADDR:
                    io_addr = val
                elif reg == IO_BAR and off == IO_DATA and io_addr is not None:
                    yield t, "wr", (io_addr, val)
                else:
                    yield t, "bar", ("w", reg, off, val)
                continue
            m = R_RR.search(line)
            if m:
                reg, off, val = int(m.group(2)), int(m.group(3), 16), int(m.group(5), 16)
                if reg == IO_BAR and off == IO_DATA and io_addr is not None:
                    yield t, "rd", (io_addr, val)
                else:
                    yield t, "bar", ("r", reg, off, val)
                continue
            m = R_VW.search(line)
            if m:
                yield t, "vga", ("w", int(m.group(1), 16), int(m.group(2), 16), int(m.group(3)))
                continue
            m = R_VR.search(line)
            if m:
                yield t, "vga", ("r", int(m.group(1), 16), int(m.group(3), 16), int(m.group(2)))


class Vga:
    """VGA index/data pairs to register names."""
    IDX = {0x3d4: ("CR", 0x3d5), 0x3b4: ("CR", 0x3b5), 0x3c4: ("SR", 0x3c5), 0x3ce: ("GR", 0x3cf)}

    def __init__(self):
        self.idx = {}

    def name(self, op, port, val, size):
        """A list of (name, op, value) for one access."""
        out = []
        if port in self.IDX:
            pfx = self.IDX[port][0]
            if op == "w":
                self.idx[port] = val & 0xFF
                if size == 2:       # index and data in one word
                    out.append(("%s%02X" % (pfx, val & 0xFF), "w", (val >> 8) & 0xFF))
            return out
        for ip, (pfx, dp) in self.IDX.items():
            if port == dp:
                i = self.idx.get(ip)
                out.append(("%s%s" % (pfx, "%02X" % i if i is not None else "??"), op, val))
                return out
        if 0xa0000 <= port < 0xc0000:
            out.append(("vram%05x" % (port & 0xF0000), op, val))
        else:
            out.append(("port%03x" % port, op, val))
        return out


class I2c:
    """A bit-banged bus seen through its port register (SCL bit 0, SDA bit 1)."""

    def __init__(self, port):
        self.port = port
        self.scl = self.sda = 1
        self.bits = []
        self.out = []
        self.cur = []

    def _bit_done(self):
        self.bits.append(self.sda)
        if len(self.bits) == 9:
            byte = 0
            for b in self.bits[:8]:
                byte = byte << 1 | b
            self.cur.append("%02x%s" % (byte, "" if self.bits[8] == 0 else "(NAK)"))
            self.bits = []

    def access(self, op, val):
        scl, sda = val & 1, (val >> 1) & 1
        if op == "w":
            if self.scl and scl and self.sda != sda:
                if sda == 0:            # START (or repeated START)
                    if self.cur:
                        self.out.append(" ".join(self.cur))
                    self.cur = ["S"]
                    self.bits = []
                else:                   # STOP
                    if self.bits:
                        self.cur.append("+%d bits" % len(self.bits))
                    self.cur.append("P")
                    self.out.append(" ".join(self.cur))
                    self.cur = []
                    self.bits = []
            elif self.scl and not scl:  # a clock ends: its bit is what the line held
                self._bit_done()
            self.scl, self.sda = scl, sda
        else:
            self.scl, self.sda = scl, sda   # what the lines really are

    def text(self):
        out = list(self.out)
        if self.cur:
            out.append(" ".join(self.cur) + " ...")
        return out


def cmd_marks(path):
    for t, kind, f in events(path):
        if kind == "log":
            print("%12.6f %-8s %s" % (t or 0, f[0], f[1]))


def cmd_cut(path, pfrom, pto, show_all):
    rf, rt = re.compile(pfrom), re.compile(pto)
    state = 0
    vga = Vga()
    regs = OrderedDict()
    vregs = OrderedDict()
    buses = {}
    t0 = None
    n = 0
    for t, kind, f in events(path):
        if kind == "log":
            if state == 0 and rf.search(f[1]):
                state = 1
                t0 = t
                print("FROM %s: %s" % (f[0], f[1]))
                continue
            if state == 1:
                print("%+10.3f ms  log %s: %s" % (((t or 0) - (t0 or 0)) * 1000, f[0], f[1]))
                if rt.search(f[1]):
                    break
            continue
        if state != 1:
            continue
        n += 1
        dt = ((t or 0) - (t0 or 0)) * 1000
        if kind in ("rd", "wr"):
            reg, val = f
            op = "r" if kind == "rd" else "w"
            e = regs.setdefault(reg, [Counter(), Counter()])
            e[0 if op == "r" else 1][val] += 1
            if reg in I2C_PORTS:
                buses.setdefault(reg, I2c(reg)).access(op, val)
            if show_all:
                print("%+10.3f ms  %s %06x %s %08x" % (dt, "MMIO", reg, "->" if op == "r" else "<-", val))
        elif kind == "vga":
            for name, op, val in vga.name(*f):
                if name.startswith("vram"):
                    e = vregs.setdefault(name, [Counter(), Counter()])
                    e[0 if op == "r" else 1]["*"] += 1
                    continue
                e = vregs.setdefault(name, [Counter(), Counter()])
                e[0 if op == "r" else 1][val] += 1
                if show_all:
                    print("%+10.3f ms  VGA  %-8s %s %02x" % (dt, name, "->" if op == "r" else "<-", val))
        else:
            if show_all:
                print("%+10.3f ms  BAR%d+%x %s %x" % (dt, f[1], f[2], f[0], f[3]))
    if state == 0:
        print("no log line matches %r" % pfrom)
        return 1
    print("--- %d accesses" % n)
    print("--- registers through BAR5's window (reads: value x count; writes: value x count)")
    for reg, (rd, wr) in regs.items():
        def fmt(c):
            return ", ".join("%08x x%d" % (v, k) for v, k in c.most_common(6)) + (" ..." if len(c) > 6 else "")
        print("  %06x  r %-60s  w %s" % (reg, fmt(rd), fmt(wr)))
    print("--- VGA registers")
    for name, (rd, wr) in vregs.items():
        def fmt(c):
            return ", ".join(("%02x x%d" % (v, k)) if v != "*" else "x%d" % k for v, k in c.most_common(6)) + \
                (" ..." if len(c) > 6 else "")
        print("  %-9s r %-50s  w %s" % (name, fmt(rd), fmt(wr)))
    for reg, bus in buses.items():
        print("--- I2C port %d (%06x)" % (I2C_PORTS[reg], reg))
        for tr in bus.text():
            print("  " + tr)
    return 0


def main(argv):
    if len(argv) >= 2 and argv[1] in ("on", "off"):
        for e in EVENTS:
            r = hmp("trace-event %s %s" % (e, argv[1]))
            if r:
                print(r)
        print("vbetrace: events %s" % argv[1])
        return 0
    if len(argv) == 3 and argv[1] == "marks":
        cmd_marks(argv[2])
        return 0
    if len(argv) >= 5 and argv[1] == "cut":
        return cmd_cut(argv[2], argv[3], argv[4], "--all" in argv[5:])
    sys.stderr.write(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
