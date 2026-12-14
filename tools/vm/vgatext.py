#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""vgatext.py - the guest's VGA text screen (80x25 at 0xB8000) through the
QEMU monitor. With the card passed through (x-vga=on) QEMU forwards the
legacy VGA memory to the card, so `xp` reads what the card shows: the
startup menu, "Command prompt only", a DOS program's screen, which no
other channel of the VM sees.

    vgatext.py                            the screen's lines that are not empty
    vgatext.py --wait TEXT [--keys K,K]   until TEXT shows (every 0.4 s), then
                                          the keys (QEMU sendkey names)
    vgatext.py --prompt                   until the last line that is not empty
                                          is a DOS prompt such as C:\\>
    --timeout S                           for --wait and --prompt (default 120)
    --sock PATH                           another VM's monitor

Exit 0, or 1 after the timeout, with the screen printed either way. Each
read is one short monitor connection, so romguard.py keeps polling. In a
graphics mode the bytes are no text.

Into "Command prompt only" (MSDOS.SYS BootMenu=1 shows the menu for
BootMenuDelay seconds):

    vgatext.py --wait "Startup Menu" --timeout 150 --keys 5,ret
    vgatext.py --prompt
    vmctl.py type 'D:\\\\NVINFO\\\\NV50INFO /Q\\n'
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vmctl import DEFAULT_SOCK, Monitor  # noqa: E402

PROMPT = re.compile(r"^[A-Z]:\\[^>]*>$")


def screen(sock):
    m = Monitor(sock)
    try:
        out = m.cmd("xp /1000xw 0xb8000")
    finally:
        m.s.close()
    data = bytearray()
    for ln in out.split("\n"):
        if ":" in ln:
            for w in re.findall(r"0x([0-9a-f]{8})", ln.split(":", 1)[1]):
                data += int(w, 16).to_bytes(4, "little")
    chars = bytes(data[0::2])
    return [chars[i:i + 80].decode("cp437", "replace").rstrip() for i in range(0, len(chars), 80)]


def main():
    ap = argparse.ArgumentParser(description="the VM's VGA text screen through the QEMU monitor")
    ap.add_argument("--sock", default=DEFAULT_SOCK)
    ap.add_argument("--wait", help="poll until this text shows")
    ap.add_argument("--prompt", action="store_true", help="poll until a DOS prompt is the last line")
    ap.add_argument("--timeout", type=float, default=120.0)
    ap.add_argument("--keys", help="keys to send once the text shows, comma-separated")
    a = ap.parse_args()

    t0 = time.time()
    while True:
        lines = screen(a.sock)
        shown = [ln for ln in lines if ln.strip()]
        if a.wait and a.wait in "\n".join(lines):
            break
        if a.prompt and shown and PROMPT.match(shown[-1]):
            break
        if not a.wait and not a.prompt:
            break
        if time.time() - t0 > a.timeout:
            print("\n".join(shown))
            print("vgatext: no %s after %.0f s" % (repr(a.wait) if a.wait else "DOS prompt", a.timeout))
            return 1
        time.sleep(0.4)
    if a.keys:
        m = Monitor(a.sock)
        try:
            for k in a.keys.split(","):
                m.cmd("sendkey " + k)
                time.sleep(0.3)
        finally:
            m.s.close()
    print("\n".join(shown))
    return 0


if __name__ == "__main__":
    sys.exit(main())
