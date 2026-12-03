#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""romguard.py - keep the guest's video ROM shadow (0xC0000-0xCFFFF) as the POST left it.

    romguard.py [--sock MON] [--gdb HOST:PORT] [--once] [-v]

Why: Windows 98's VDD blank-fills the pages 0xB8-0xC7 through its linear
mapping of the VGA window when the System VM gets the display back from a
full-screen DOS box (16 pages from 0xB8000: the text buffer and the first
32 KiB of the video ROM). On a PC the ROM shadow is write-protected and
the second half of that fill goes nowhere. QEMU's i440FX PAM marks the
range read-only for KVM, but the write then comes back to QEMU as an MMIO
exit and QEMU stores it in the RAM behind the alias (QEMU 10.2.1,
2026-11-14; issues/qemu-pam-readonly-kvm.md). The VBIOS image is then
0x0720 words up to 0xC7FFF: the next INT 10h dies ("fatal exception 0D
at C000:FFFF" on the second Alt+Enter, a shutdown that never powers off,
a VBE 4F02 answering 014F). docs/environment.md 5.7.

What it does: it polls the 64 KiB through the monitor (pmemsave, the VM
keeps running), takes the first image that starts with 55 AA while the
range is read-only (the POST is over) as the reference, and when the
range later differs and has stopped changing it writes the reference
back through QEMU's gdb stub (physical-memory mode; the stub's debug
writes do reach ROM). The VM is stopped for the write (a few ms). While
the range is writable (a reset: SeaBIOS copies and runs the ROM again)
nothing is written and the reference is taken anew.

run-win98.sh starts it with the passed-through card (VM_ROMGUARD=0: not).
Needs the monitor socket and -gdb tcp:127.0.0.1:1234 (run-win98.sh has both).
"""
import os
import socket
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vmctl  # noqa: E402

BASE, SIZE = 0xC0000, 0x10000
POLL = 0.25             # seconds between polls
SETTLE = 2              # polls without a change before a restore


def log(msg):
    t = time.time()
    sys.stderr.write("romguard: %s.%03d %s\n" % (time.strftime("%H:%M:%S", time.localtime(t)), int(t * 1000) % 1000, msg))
    sys.stderr.flush()


def hmp(sock, line):
    m = vmctl.Monitor(sock)
    try:
        return m.cmd(line)
    finally:
        m.s.close()


def read_shadow(sock, tmp):
    hmp(sock, 'pmemsave 0x%x %d "%s"' % (BASE, SIZE, tmp))
    with open(tmp, "rb") as f:
        d = f.read()
    return d if len(d) == SIZE else None


def readonly(sock):
    """True when the flat view shows 0xC0000 as rom (the PAM locked: POST over)."""
    for l in hmp(sock, "info mtree -f").split("\n"):
        l = l.strip()
        if l.startswith("00000000000c0000-"):
            return "(prio 0, rom)" in l or ", rom)" in l
    return False


class Gdb:
    """The few packets of the remote protocol a memory write needs."""

    def __init__(self, host, port):
        self.s = socket.create_connection((host, port), timeout=10)

    def packet(self, data):
        body = data.encode()
        self.s.sendall(b"$" + body + b"#" + ("%02x" % (sum(body) & 0xFF)).encode())
        buf = b""
        while True:
            c = self.s.recv(4096)
            if not c:
                raise ConnectionError("gdb stub closed")
            buf += c
            i = buf.find(b"$")
            j = buf.find(b"#", i + 1) if i >= 0 else -1
            if i >= 0 and j >= 0 and len(buf) >= j + 3:
                self.s.sendall(b"+")
                return buf[i + 1:j].decode(errors="replace")

    def close(self):
        """Detach: the VM runs on. QEMU's stub talks multiprocess ("D;1"; a bare "D" answers E22)."""
        try:
            if self.packet("D;1") != "OK":
                self.packet("D")
        except (OSError, ConnectionError):
            pass
        self.s.close()


def restore(gdb_addr, ref, cur):
    """Write the reference's bytes over every 4 KiB page that differs. Returns the pages written."""
    host, port = gdb_addr
    g = Gdb(host, port)                 # connecting stops the VM
    pages = 0
    try:
        if g.packet("Qqemu.PhyMemMode:1") != "OK":
            raise RuntimeError("the gdb stub has no physical-memory mode")
        for off in range(0, SIZE, 0x1000):
            if ref[off:off + 0x1000] == cur[off:off + 0x1000]:
                continue
            for o in range(off, off + 0x1000, 0x400):
                r = g.packet("M%x,%x:%s" % (BASE + o, 0x400, ref[o:o + 0x400].hex()))
                if r != "OK":
                    raise RuntimeError("write at %x: %s" % (BASE + o, r))
            pages += 1
        g.packet("Qqemu.PhyMemMode:0")
    finally:
        g.close()
    return pages


def main(argv):
    sock = vmctl.DEFAULT_SOCK
    gdb_addr = ("127.0.0.1", 1234)
    once = verbose = False
    a = argv[1:]
    while a:
        o = a.pop(0)
        if o == "--sock":
            sock = a.pop(0)
        elif o == "--gdb":
            h, p = a.pop(0).rsplit(":", 1)
            gdb_addr = (h or "127.0.0.1", int(p))
        elif o == "--once":
            once = True
        elif o == "-v":
            verbose = True
        else:
            sys.stderr.write(__doc__)
            return 2
    fd, tmp = tempfile.mkstemp(prefix="romguard-", suffix=".bin")
    os.close(fd)
    ref = last = None
    same = restores = 0
    try:
        while True:
            if not os.path.exists(sock):
                break
            try:
                cur = read_shadow(sock, tmp)
            except (OSError, ConnectionError):
                break                   # QEMU has gone
            if cur is None:
                time.sleep(POLL)
                continue
            same = same + 1 if cur == last else 0
            last = cur
            if ref is None:
                if cur[:2] == b"\x55\xaa" and same >= 8 and readonly(sock):
                    ref = cur
                    log("reference taken: %d blocks of 512 bytes, sum %08x" % (cur[2], sum(cur) & 0xFFFFFFFF))
                    if once:
                        break
            elif cur != ref and same >= SETTLE:
                if "paused" in hmp(sock, "info status"):
                    pass                # somebody stopped the VM: not ours to resume
                elif not readonly(sock):
                    log("the ROM range is writable (a reset): reference dropped")
                    ref = None
                else:
                    n = sum(1 for i in range(0, SIZE, 0x1000) if cur[i:i + 0x1000] != ref[i:i + 0x1000])
                    first = next(i for i in range(SIZE) if cur[i] != ref[i])
                    try:
                        w = restore(gdb_addr, ref, cur)
                        restores += 1
                        if "paused" in hmp(sock, "info status"):    # the detach did not resume it: it ran before
                            hmp(sock, "cont")
                            log("the VM stayed stopped after the detach: continued through the monitor")
                        log("restore %d: %d page(s) differed from 0x%x on (%s there), %d written back"
                            % (restores, n, BASE + first, cur[first:first + 4].hex(), w))
                    except (OSError, ConnectionError, RuntimeError) as e:
                        log("restore FAILED: %s" % e)
                        time.sleep(2)
                    last = None
            elif verbose and cur != ref:
                log("changing")
            time.sleep(POLL)
    finally:
        try:
            os.unlink(tmp)
        except OSError:
            pass
    log("done (%d restore(s))" % restores)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
