#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""poststate.py - what of the card's state survives the VM's POST, and does Windows boot from it.

    tools/vm/poststate.py OUTDIR [--stay] [--wait SECS]

For the reproduction of a hang at the first native mode set after Linux
sessions (docs/history/plans/display-recovery-plan.md section 12.4). The card is in
some state a Linux tool left (the caller saved `nv50tool disp-state` and
`nv50tool dump` of it). This script:

1. starts the VM through run-win98.sh, held before the guest's first
   instruction (VM_HOLD): the bus reset of the QEMU start has happened, the
   option ROM has not run. The card's BAR0 is not assigned yet, so the
   script gives the guest's copy of it an address and memory decode through
   the configuration ports (monitor `o`), reads the registers with
   `pmemsave`, and puts both back.  -> OUTDIR/1-before-rom.dump
2. lets the guest run until SeaBIOS has locked the ROM shadow (0xC0000
   read-only in `info mtree -f`: the option ROMs are done, the boot comes
   next), stops it, reads the registers at the address SeaBIOS assigned,
   continues.  -> OUTDIR/2-after-post.dump. There and on the desktop it also
   compares what the guest reads at BAR3 + 16 MiB (every VBE mode's
   PhysBasePtr) with BAR1 at the same offsets (docs/hw/display.md
   "Framebuffer address").
3. steers the startup menu to "1. Normal" as cycle.sh does and waits (--wait,
   default 200 s) for nv50.drv's "PhysicalEnable: continue" in the debugcon
   log, sampling the card's line of /proc/interrupts every second
   (OUTDIR/irq.txt), then for the agent's ping, and reads the registers
   again.  -> OUTDIR/3-desktop.dump
4. copies COM1 and debugcon (OUTDIR/serial.log, debugcon.log), prints the
   VxD's error, warning, storm-guard and attempt lines, and shuts Windows
   down (Start > Shut Down) unless --stay.

The dumps have `nv50tool dump`'s format (PMC, PBUS, PFIFO 0x2000-0x21ff,
PFB 0x100c00-0x100cff, PDISPLAY), so
`diff` compares them with a Linux-side dump. Exit code: 0 the desktop came
and the agent answered, 1 the driver did not come up in time (the VM is left
running for a look through the monitor), 2 usage or start failure.
"""
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import vmctl  # noqa: E402

RANGES = (("PMC", 0x000000, 0x1000), ("PBUS", 0x001000, 0x1000), ("PFIFO", 0x002000, 0x200), ("PFB", 0x100c00, 0x100),
          ("PDISPLAY", 0x610000, 0x10000))
KEY = (0x100, 0x140, 0x200, 0x2100, 0x2140, 0x100c90, 0x1700, 0x1704, 0x1708, 0x170c, 0x610010, 0x610020, 0x610024, 0x610028, 0x61002c, 0x610030,
       0x610200, 0x610204, 0x610270, 0x6194e8, 0x610ad0, 0x610af8, 0x610b70, 0x610b74, 0x61c004, 0x61c804)
TEMP_BAR0 = 0xfc000000


def conf():
    """vm.conf's variables, as the shell scripts see them."""
    out = subprocess.run(["sh", "-c", '. "%s/vm.conf"; echo "$MON|$SERIAL|$DEBUGCON|$AGENT_PORT|$REPO|$VM_DIR|$GPU_BDF|$DISK"' % HERE],
                         capture_output=True, text=True, cwd=HERE).stdout.strip().split("|")
    return dict(zip(("mon", "serial", "debugcon", "port", "repo", "vmdir", "bdf", "disk"), out))


class Vm:
    def __init__(self, sock):
        self.sock = sock
        self.bars = {}

    def hmp(self, line):
        m = vmctl.Monitor(self.sock)
        try:
            return m.cmd(line)
        finally:
            m.s.close()

    def vga(self):
        """(config address base, BAR0 address or None) of the guest's VGA controller."""
        b = d = f = None
        cfg = bar0 = None
        for l in self.hmp("info pci").split("\n"):
            m = re.search(r"Bus +(\d+), device +(\d+), function +(\d+):", l)
            if m:
                if cfg is not None:
                    break
                b, d, f = (int(x) for x in m.groups())
            elif "VGA controller" in l:
                cfg = 0x80000000 | b << 16 | d << 11 | f << 8
            elif cfg is not None:
                m = re.search(r"BAR([013]): \d+ bit (?:prefetchable )?memory at 0x([0-9a-f]+)", l)
                if m:
                    self.bars[int(m.group(1))] = int(m.group(2), 16)
        return cfg, self.bars.get(0)

    def words(self, addr, n):
        tmp = os.path.join(os.path.dirname(self.sock), "poststate-words.bin")
        self.hmp('pmemsave 0x%x %d "%s"' % (addr, n * 4, tmp))
        with open(tmp, "rb") as b:
            d = b.read()
        os.unlink(tmp)
        return [int.from_bytes(d[i:i + 4], "little") for i in range(0, len(d) - 3, 4)]

    def vbe_fb(self, safe):
        """Where the VBE modes' PhysBasePtr (BAR3 + 16 MiB) points now: 1024 words at +1 MiB and +8 MiB
        against the same offsets of BAR1 (VRAM, while BAR1 is linear or its identity window stands)."""
        if 1 not in self.bars or 3 not in self.bars:
            return "no BAR1/BAR3 address"
        if not safe:
            # measured 2026-11-15: after the POST a read through BAR1 or BAR3 still in the last session's VM mode
            # returns 0 and latches a PFB trap (0x100c90 bit 31, PFIFO INTR bit 4); with PMC_INTR_EN left on,
            # Windows then stops in an interrupt storm before the VxD hooks the line
            return "NOT READ: the BARs are in VM mode and nobody owns their page tables"
        r = []
        for off in (0x100000, 0x800000):
            a = self.words(self.bars[3] + 0x1000000 + off, 1024)
            b = self.words(self.bars[1] + off, 1024)
            r.append("+%06x: %d of 1024 words equal BAR1's, %d neither 0 nor ~0 (first %08x / %08x)"
                     % (off, sum(x == y for x, y in zip(a, b)), sum(x not in (0, 0xffffffff) for x in a), a[0], b[0]))
        return "; ".join(r)

    def cfg_rd(self, cfg, reg, size):
        self.hmp("o /w 0xcf8 0x%08x" % (cfg | (reg & 0xfc)))
        r = self.hmp("i /%s 0x%x" % (size, 0xcfc + (reg & 3)))
        m = re.search(r"= *(0x[0-9a-fA-F]+)", r)
        return int(m.group(1), 16) if m else None

    def cfg_wr(self, cfg, reg, size, val):
        self.hmp("o /w 0xcf8 0x%08x" % (cfg | (reg & 0xfc)))
        self.hmp("o /%s 0x%x 0x%x" % (size, 0xcfc + (reg & 3), val))

    def dump(self, bar0, path):
        tmp = path + ".bin"
        with open(path, "w") as f:
            f.write("# poststate.py dump through the QEMU monitor, BAR0 at %08x\n" % bar0)
            vals = {}
            for name, start, length in RANGES:
                self.hmp('pmemsave 0x%x %d "%s"' % (bar0 + start, length, tmp))
                with open(tmp, "rb") as b:
                    d = b.read()
                f.write("# %s\n" % name)
                for i in range(0, len(d) - 3, 4):
                    v = int.from_bytes(d[i:i + 4], "little")
                    vals[start + i] = v
                    f.write("%06x %08x\n" % (start + i, v))
        os.unlink(tmp)
        return vals


def show(label, vals):
    print("%s:" % label)
    line = ""
    for k in KEY:
        line += "  %06x %08x" % (k, vals.get(k, 0xdeadbeef))
        if len(line) > 100:
            print(line)
            line = ""
    if line:
        print(line)
    sys.stdout.flush()


def irq_line(bdf):
    with open("/proc/interrupts") as f:
        for l in f:
            if bdf in l:
                return " ".join(l.split())
    return "(no line)"


def main(argv):
    a = argv[1:]
    stay = False
    wait = 200
    out = None
    while a:
        o = a.pop(0)
        if o == "--stay":
            stay = True
        elif o == "--wait":
            wait = int(a.pop(0))
        elif out is None and not o.startswith("-"):
            out = o
        else:
            sys.stderr.write(__doc__)
            return 2
    if out is None:
        sys.stderr.write(__doc__)
        return 2
    c = conf()
    os.makedirs(out, exist_ok=True)
    if subprocess.run(["pgrep", "-f", "qemu-system.*file=" + c["disk"]], capture_output=True).returncode == 0:
        print("poststate: a VM is running; shut it down first")
        return 2
    hold = os.path.join(out, "hold.flag")
    if os.path.exists(hold):
        os.unlink(hold)
    env = dict(os.environ, VM_HOLD=hold, VM_AGENT_PORT=c["port"])
    cd = os.environ.get("VM_CD", os.path.join(c["vmdir"], "dx81samples.iso"))
    if os.path.exists(cd):
        env["VM_CD"] = cd
    vmout = open(os.path.join(out, "vm.out"), "w")
    subprocess.Popen([os.path.join(HERE, "run-win98.sh")], env=env, stdout=vmout, stderr=subprocess.STDOUT,
                     stdin=subprocess.DEVNULL, start_new_session=True)
    t0 = time.time()
    while not os.path.exists(hold):
        if time.time() - t0 > 60:
            print("poststate: the VM did not reach its hold: %s" % open(os.path.join(out, "vm.out")).read()[-400:])
            return 2
        time.sleep(0.2)
    vm = Vm(c["mon"])
    print("poststate: held before the first instruction (%s)" % vm.hmp("info status").strip())

    # 1. before the option ROM
    cfg, bar0 = vm.vga()
    if cfg is None:
        print("poststate: no VGA controller in info pci")
        return 2
    old_bar = vm.cfg_rd(cfg, 0x10, "w")
    old_cmd = vm.cfg_rd(cfg, 0x04, "h")
    vm.cfg_wr(cfg, 0x10, "w", TEMP_BAR0)
    vm.cfg_wr(cfg, 0x04, "h", (old_cmd or 0) | 2)
    v1 = vm.dump(TEMP_BAR0, os.path.join(out, "1-before-rom.dump"))
    vm.cfg_wr(cfg, 0x04, "h", old_cmd or 0)
    vm.cfg_wr(cfg, 0x10, "w", old_bar or 0)
    print("poststate: guest BAR0 was %08x, COMMAND %04x; read at %08x and put back (now %08x, %04x)"
          % (old_bar or 0, old_cmd or 0, TEMP_BAR0, vm.cfg_rd(cfg, 0x10, "w") or 0, vm.cfg_rd(cfg, 0x04, "h") or 0))
    show("1 before the option ROM (after QEMU's bus reset)", v1)
    os.unlink(hold)                                  # run-win98.sh continues the guest

    # 2. after the POST: SeaBIOS has locked the shadow
    # (the range is read-only at reset too: first SeaBIOS must have opened it)
    t0 = time.time()
    opened = locked = False
    while time.time() - t0 < 90:
        rom = False
        for l in vm.hmp("info mtree -f").split("\n"):
            l = l.strip()
            if l.startswith("00000000000c0000-") and ", rom)" in l:
                rom = True
        if not rom:
            opened = True
        elif opened:
            locked = True
            break
        time.sleep(0.05)
    vm.hmp("stop")
    tpost = time.time() - t0
    cfg, bar0 = vm.vga()
    v2 = None
    if bar0:
        v2 = vm.dump(bar0, os.path.join(out, "2-after-post.dump"))
        show("2 after the POST (%s, %.1f s after the start, BAR0 %08x)"
             % ("ROM shadow locked" if locked else "NO LOCK SEEN in 90 s", tpost, bar0), v2)
        print("poststate: VBE framebuffer window (BAR3 + 16 MiB) after the POST, 0x1708 %08x 0x170c %08x: %s"
              % (v2.get(0x1708, 0), v2.get(0x170c, 0),
                 vm.vbe_fb(not ((v2.get(0x1708, 0) | v2.get(0x170c, 0)) & 0x80000000))))
    else:
        print("poststate: no BAR0 address after the POST")
    vm.hmp("cont")

    # 3. the boot: the startup menu, the driver, the agent
    irq = open(os.path.join(out, "irq.txt"), "w")
    t0 = time.time()
    up = False
    n = 0
    last_keys = 0.0
    while time.time() - t0 < wait:
        now = time.time() - t0
        if n < 16 and now - last_keys >= 1.5:
            try:
                vm.hmp("sendkey 1")
                time.sleep(0.3)
                vm.hmp("sendkey ret")
            except OSError:
                pass
            n += 1
            last_keys = now
        irq.write("%6.1f %s\n" % (now, irq_line(c["bdf"])))
        irq.flush()
        try:
            with open(c["debugcon"], "rb") as f:
                if b"PhysicalEnable: continue" in f.read():
                    up = True
                    break
        except OSError:
            pass
        time.sleep(1.0)
    tup = time.time() - t0
    agent = False
    if up:
        ping = ["python3", os.path.join(c["repo"], "tools/remote/rcremote.py"), "--host", "127.0.0.1", "--port", c["port"],
                "--timeout", "5", "ping"]
        while time.time() - t0 < tup + 120:
            irq.write("%6.1f %s\n" % (time.time() - t0, irq_line(c["bdf"])))
            irq.flush()
            r = subprocess.run(ping, capture_output=True, text=True)
            if r.returncode == 0:
                agent = True
                print("poststate: agent: %s" % r.stdout.strip())
                break
            time.sleep(2)
    for _ in range(5):                               # five more seconds of the interrupt line on the desktop
        time.sleep(1)
        irq.write("%6.1f %s\n" % (time.time() - t0, irq_line(c["bdf"])))
    irq.close()
    cfg, bar0 = vm.vga()
    if bar0:
        v3 = vm.dump(bar0, os.path.join(out, "3-desktop.dump"))
        show("3 %s" % ("on the desktop" if up else "NOT UP after %d s" % wait), v3)
        print("poststate: VBE framebuffer window (BAR3 + 16 MiB) now, 0x1708 %08x 0x170c %08x: %s"
              % (v3.get(0x1708, 0), v3.get(0x170c, 0), vm.vbe_fb(up or not ((v3.get(0x1708, 0) | v3.get(0x170c, 0)) & 0x80000000))))
    print("poststate: driver %s after %.0f s; agent %s" % ("up" if up else "NOT UP", tup, "answers" if agent else "does NOT answer"))

    # 4. the logs
    shutil.copy(c["serial"], os.path.join(out, "serial.log"))
    shutil.copy(c["debugcon"], os.path.join(out, "debugcon.log"))
    with open(c["serial"], errors="replace") as f:
        lines = f.read().split("\n")
    pick = [l for l in lines if re.search(r"^\[E\]|^\[W\]|storm|attempt|rung|takeover|handover|engine up|native: mode .* up", l)]
    print("poststate: COM1 %d lines; [E] %d, [W] %d; storm-guard lines %d; picked:" % (
        len(lines), sum(l.startswith("[E]") for l in lines), sum(l.startswith("[W]") for l in lines),
        sum("storm" in l for l in lines)))
    for l in pick[:40]:
        print("   " + l[:300])
    with open(os.path.join(out, "irq.txt")) as f:
        il = f.read().strip().split("\n")
    print("poststate: interrupt line first/last: %s | %s" % (il[0], il[-1]))
    if not up:
        print("poststate: the VM is left running (monitor: %s)" % c["mon"])
        return 1
    if not stay and agent:
        for k in ("ctrl-esc", "u", "alt-s", "ret"):
            vm.hmp("sendkey " + k)
            time.sleep(0.5)
        t0 = time.time()
        while os.path.exists(c["mon"]) and subprocess.run(["pgrep", "-f", "qemu-system.*file=" + c["disk"]],
                                                         capture_output=True).returncode == 0:
            if time.time() - t0 > 150:
                print("poststate: Windows did not shut down in 150 s; the VM is left running")
                return 1
            time.sleep(1)
        time.sleep(8)
        shutil.copy(c["serial"], os.path.join(out, "serial-final.log"))
        shutil.copy(c["debugcon"], os.path.join(out, "debugcon-final.log"))
        print("poststate: shut down in %.0f s" % (time.time() - t0))
    return 0 if agent else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
