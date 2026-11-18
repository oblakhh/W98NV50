#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests for nvremote.py's protocol encoding against a fake nvagent (no Win98 needed).

The numbers nvremote.py sends (commands, statuses, flags, mouse ops) are
compared with the #defines in tools/win98/nvagent/nvagent.c, so the two
cannot drift apart. The fake agent below frames requests and replies the
way nvagent.c does and records what it got; the tests check the bytes of
the requests the verbs make, the chunked file transfer, the PNG writer and
the exit codes of the command line.
"""
import contextlib
import importlib.util
import io
import os
import re
import socket
import struct
import sys
import tempfile
import threading
import zlib
from pathlib import Path

sys.dont_write_bytecode = True   # no __pycache__ in the source tree
HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
spec = importlib.util.spec_from_file_location("nvremote", HERE / "nvremote.py")
nvr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nvr)

KEY = b"test-token-1234"
failed = 0


def expect(cond, what):
    global failed
    if not cond:
        failed += 1
        print(f"FAIL {what}")


# ---------------------------------------------------------------- C side constants
src = (REPO / "tools/win98/nvagent/nvagent.c").read_text()
defs = {}
for m in re.finditer(r"^#define (\w+)\s+(0x[0-9A-Fa-f]+|\d+)u?\b", src, re.M):
    defs[m.group(1)] = int(m.group(2), 0)
c_cmds = {k[len("NVA_CMD_"):]: v for k, v in defs.items() if k.startswith("NVA_CMD_")}
expect(c_cmds == nvr.CMD, f"command numbers: nvagent.c {c_cmds} vs nvremote.py {nvr.CMD}")
for name, val in (("NVA_OK", nvr.OK), ("NVA_EAUTH", nvr.EAUTH), ("NVA_EPROTO", nvr.EPROTO),
                  ("NVA_ECMD", nvr.ECMD), ("NVA_EFAIL", nvr.EFAIL), ("NVA_ETIMEOUT", nvr.ETIMEOUT),
                  ("NVA_EARG", nvr.EARG), ("RUN_WAIT", nvr.RUN_WAIT), ("RUN_HIDDEN", nvr.RUN_HIDDEN),
                  ("RUN_SHELL", nvr.RUN_SHELL), ("PUT_CREATE", nvr.PUT_CREATE),
                  ("RM_RECURSIVE", nvr.RM_RECURSIVE), ("RM_FORCE", nvr.RM_FORCE),
                  ("MOVE_REPLACE", nvr.MOVE_REPLACE), ("MOUSE_ABS", nvr.MOUSE_ABS),
                  ("MOUSE_REL", nvr.MOUSE_REL), ("MOUSE_DOWN", nvr.MOUSE_DOWN), ("MOUSE_UP", nvr.MOUSE_UP),
                  ("MOUSE_CLICK", nvr.MOUSE_CLICK), ("MOUSE_WHEEL", nvr.MOUSE_WHEEL),
                  ("MOUSE_VXDRAW", nvr.MOUSE_VXDRAW), ("RUN_NOFOCUS", nvr.RUN_NOFOCUS),
                  ("KILL_HARD", nvr.KILL_HARD), ("KILL_KEEPMODE", nvr.KILL_KEEPMODE),
                  ("PATH_USER", nvr.PATH_USER), ("PATH_VXD", nvr.PATH_VXD), ("KEYF_EXT", nvr.KEYF_EXT),
                  ("KEYF_VXD", nvr.KEYF_VXD), ("KEYF_USER", nvr.KEYF_USER), ("TYPEF_VXD", nvr.TYPEF_VXD),
                  ("TYPEF_USER", nvr.TYPEF_USER), ("TYPEF_REPORT", nvr.TYPEF_REPORT),
                  ("MOUSE_VXD", nvr.MOUSE_VXD), ("MOUSE_USER", nvr.MOUSE_USER), ("MOUSE_REPORT", nvr.MOUSE_REPORT),
                  ("INPUT_STATUS", nvr.INPUT_STATUS), ("INPUT_LOAD", nvr.INPUT_LOAD),
                  ("INPUT_UNLOAD", nvr.INPUT_UNLOAD),
                  ("NVA_PORT", nvr.PORT), ("NVA_MAX_REQ", nvr.MAX_REQ)):
    expect(defs.get(name) == val, f"{name}: nvagent.c {defs.get(name)} vs nvremote.py {val}")
expect(struct.pack("<I", defs["NVA_MAGIC_REQ"]) == nvr.MAGIC_REQ, "request magic")
expect(struct.pack("<I", defs["NVA_MAGIC_RSP"]) == nvr.MAGIC_RSP, "reply magic")


# ---------------------------------------------------------------- fake agent
class Fake:
    """frames like nvagent.c; serves an in-memory file system and records requests"""

    def __init__(self):
        self.ls = socket.socket()
        self.ls.bind(("127.0.0.1", 0))
        self.ls.listen(4)
        self.port = self.ls.getsockname()[1]
        self.files = {}
        self.dirs = set()
        self.log = []                 # (cmd name, payload)
        self.puts = []                # (offset, flags, path, len)
        self.names = {v: k for k, v in nvr.CMD.items()}
        threading.Thread(target=self.loop, daemon=True).start()

    def loop(self):
        while True:
            try:
                c, _ = self.ls.accept()
            except OSError:
                return
            with c:
                try:
                    self.serve(c)
                except (ConnectionError, OSError):
                    pass

    @staticmethod
    def recv(c, n):
        b = b""
        while len(b) < n:
            d = c.recv(n - len(b))
            if not d:
                raise ConnectionError
            b += d
        return b

    @staticmethod
    def reply(c, status, data=b""):
        c.sendall(nvr.MAGIC_RSP + struct.pack("<II", status, len(data)) + data)

    def serve(self, c):
        while True:
            h = self.recv(c, 12)
            assert h[:4] == nvr.MAGIC_REQ
            cmd, klen, n = struct.unpack("<HHI", h[4:])
            key = self.recv(c, klen)
            if key != KEY:
                self.reply(c, nvr.EAUTH, b"wrong key")
                return
            p = self.recv(c, n)
            name = self.names.get(cmd, f"0x{cmd:02x}")
            self.log.append((name, p))
            getattr(self, "do_" + name.lower(), self.do_unknown)(c, p)

    def do_unknown(self, c, p):
        self.reply(c, nvr.ECMD, b"unknown command")

    def do_ping(self, c, p):
        self.reply(c, nvr.OK, b"nvagent fake")

    def do_put(self, c, p):
        off, flags, plen = struct.unpack_from("<IIH", p)
        path = p[10:10 + plen].decode()
        data = p[10 + plen:]
        self.puts.append((off, flags, path, len(data)))
        f = bytearray() if flags & nvr.PUT_CREATE else bytearray(self.files.get(path, b""))
        f[off:off + len(data)] = data
        self.files[path] = bytes(f)
        self.reply(c, nvr.OK, struct.pack("<I", len(f)))

    def do_get(self, c, p):
        off, mx = struct.unpack_from("<II", p)
        path = p[8:].split(b"\0")[0].decode()
        if path not in self.files:
            self.reply(c, nvr.EFAIL, b"get: The system cannot find the file specified (2)")
            return
        f = self.files[path]
        self.reply(c, nvr.OK, struct.pack("<I", len(f)) + f[off:off + mx])

    def do_run(self, c, p):
        flags, ms = struct.unpack_from("<II", p)
        cmd = p[8:].split(b"\0")[0]
        if b"forever" in cmd:
            self.reply(c, nvr.ETIMEOUT, struct.pack("<III", 0xFFF2A3B5, 0, 0))
        else:
            self.reply(c, nvr.OK, struct.pack("<III", 0xFFF2A3B5, 1 if flags & nvr.RUN_WAIT else 0, 3))

    # the input path the fake reports: what was asked for, PATH_USER when the
    # "VxD" is missing (self.no_vxd), PATH_USER without a flag
    no_vxd = False

    def path(self, vxd):
        return nvr.PATH_VXD if vxd and not self.no_vxd else nvr.PATH_USER

    def do_key(self, c, p):
        flags = [p[i + 3] for i in range(0, len(p), 8)]
        self.reply(c, nvr.OK, struct.pack("<I", self.path(any(f & nvr.KEYF_VXD for f in flags))))

    def do_type(self, c, p):
        _, flags = struct.unpack_from("<HH", p)
        text = p[4:]
        r = struct.pack("<II", len(text), text.count(b"\x80"))
        if flags & nvr.TYPEF_REPORT:
            r += struct.pack("<I", self.path(flags & nvr.TYPEF_VXD))
        self.reply(c, nvr.OK, r)

    def do_mouse(self, c, p):
        op, x, y, arg = struct.unpack("<IiiI", p)
        r = struct.pack("<ii", x, y) if op & 0xFF == nvr.MOUSE_ABS else struct.pack("<ii", 5, 6)
        if op & nvr.MOUSE_REPORT:
            r += struct.pack("<I", self.path(op & nvr.MOUSE_VXD))
        self.reply(c, nvr.OK, r)

    def do_kill(self, c, p):
        self.reply(c, nvr.OK, b"closed: WM_CLOSE to 1 window(s), exited with 0\n" if len(p) == 16 else b"")

    def do_input(self, c, p):
        op, = struct.unpack("<I", p)
        self.reply(c, nvr.OK, b"nvinput.vxd: op %d\n" % op)

    def do_shot(self, c, p):
        # 3x2, 24 bpp, bottom-up: row 0 (top) red green blue, row 1 white black grey
        w, h, stride = 3, 2, 12
        top = bytes([0, 0, 255, 0, 255, 0, 255, 0, 0]) + b"\0\0\0"
        bot = bytes([255, 255, 255, 0, 0, 0, 128, 128, 128]) + b"\0\0\0"
        img = bot + top
        hdr = b"BM" + struct.pack("<IHHI", 54 + len(img), 0, 0, 54)
        hdr += struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(img), 2835, 2835, 0, 0)
        assert stride * h == len(img)
        self.reply(c, nvr.OK, hdr + img)

    def do_mkdir(self, c, p):
        path = p.split(b"\0")[0].decode()
        if path in self.dirs:
            self.reply(c, nvr.EFAIL, b"mkdir: Cannot create a file when that file already exists (183)")
            return
        self.dirs.add(path)
        self.reply(c, nvr.OK)

    def do_ls(self, c, p):
        d = p.split(b"\0")[0].decode().rstrip("\\")
        out = ""
        for path, data in sorted(self.files.items()):
            head, _, name = path.rpartition("\\")
            if head == d:
                out += f"f\t{len(data)}\t2026-11-15 20:00:00\t---a\t{name}\r\n"
        self.reply(c, nvr.OK, out.encode())

    def do_screen(self, c, p):
        self.reply(c, nvr.OK, struct.pack("<11i", 1024, 768, 32, 60, 0, 0, 1024, 768, 1, 10, 20))


fake = Fake()


def cli(*args, key=KEY):
    """nvremote.py's main() against the fake; (exit code, stdout, stderr)"""
    os.environ["NVAGENT_KEY"] = key.decode()
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        rc = nvr.main(["nvremote.py", "--host", "127.0.0.1", "--port", str(fake.port), *args])
    return rc, out.getvalue(), err.getvalue()


def last(name):
    for n, p in reversed(fake.log):
        if n == name:
            return p
    return None


# ---------------------------------------------------------------- tests
rc, out, _ = cli("ping")
expect(rc == 0 and out.strip() == "nvagent fake", f"ping: {rc} {out!r}")

rc, _, err = cli("ping", key=b"wrong-token-0000")
expect(rc == 4 and "wrong key" in err, f"wrong key: exit {rc} {err!r}")

with contextlib.redirect_stderr(io.StringIO()) as err:
    rc = nvr.main(["nvremote.py", "--host", "127.0.0.1", "--port", "1", "ping"])
expect(rc == 3, f"unreachable agent: exit {rc}")

rc, _, err = cli("frobnicate")
expect(rc == 2, f"unknown verb: exit {rc}")

# keys: QEMU combo semantics, VK + scan + extended per key
fake.log.clear()
rc, _, _ = cli("keys", "ctrl-alt-delete", "ret")
ev = last("KEY")
expect(rc == 0 and ev is not None and len(ev) == 8 * 8, f"keys: {rc} {ev!r}")
if ev:
    got = [struct.unpack_from("<BBBBHH", ev, i * 8)[:4] for i in range(8)]
    want = [(1, 0x11, 0x1D, 0), (1, 0x12, 0x38, 0), (1, 0x2E, 0x53, 1),
            (2, 0x2E, 0x53, 1), (2, 0x12, 0x38, 0), (2, 0x11, 0x1D, 0),
            (1, 0x0D, 0x1C, 0), (2, 0x0D, 0x1C, 0)]
    expect(got == want, f"keys events {got}")
for name, want in (("alt-f4", [(0x12, 0x38, 0), (0x73, 0x3E, 0)]), ("ctrl-esc", [(0x11, 0x1D, 0), (0x1B, 0x01, 0)]),
                   ("shift-a", [(0x10, 0x2A, 0), (0x41, 0x1E, 0)]), ("kp_enter", [(0x0D, 0x1C, 1)]),
                   ("vk=0x5b", [(0x5B, 0, 0)]), ("sc=0xe01d", [(0, 0x1D, 1)]), ("0x9d", [(0, 0x1D, 1)]),
                   ("enter", [(0x0D, 0x1C, 0)]), ("f12", [(0x7B, 0x58, 0)]), ("m", [(0x4D, 0x32, 0)])):
    e = nvr.combo_events(name)
    downs = [struct.unpack_from("<BBBBHH", e, i * 8)[1:4] for i in range(len(e) // 16)]
    expect(downs == want, f"key {name}: {downs}")
try:
    nvr.key_spec("nosuchkey")
    expect(False, "unknown key name accepted")
except ValueError:
    pass
rc, _, _ = cli("keys", "nosuchkey")
expect(rc == 2, f"keys with an unknown name: exit {rc}")

rc, _, _ = cli("keydown", "shift")
expect(last("KEY")[:4] == bytes([1, 0x10, 0x2A, 0]), "keydown shift")

# type: vmctl's escapes, the guest's code page
rc, _, _ = cli("type", "dir\\n")
expect(rc == 0 and last("TYPE")[4:] == b"dir\n", f"type: {last('TYPE')!r}")
rc, _, err = cli("type", "\u20ac")       # the euro sign is 0x80 in cp1252: the fake says skipped
expect(rc == 1 and last("TYPE")[4:] == b"\x80", f"type skipped: {rc} {err!r}")
rc, _, _ = cli("type", "\u4e2d")
expect(rc == 2, f"type outside cp1252: exit {rc}")

# click: absolute move (with the SetCursorPos correction bit), then a click;
# without a path asked for, no new bits (a protocol-1 agent refuses them)
R = nvr.MOUSE_REPORT
fake.log.clear()
rc, _, _ = cli("click", "100", "200", "right")
ms = [struct.unpack("<IiiI", p) for n, p in fake.log if n == "MOUSE"]
expect(rc == 0 and ms == [(nvr.MOUSE_ABS, 100, 200, 1), (nvr.MOUSE_CLICK, 0, 0, 2)], f"click: {ms}")
fake.log.clear()
rc, _, _ = cli("click", "7", "8", "move")
ms = [struct.unpack("<IiiI", p) for n, p in fake.log if n == "MOUSE"]
expect(ms == [(nvr.MOUSE_ABS, 7, 8, 1)], f"click move: {ms}")
rc, _, _ = cli("wheel", "-2")
expect(struct.unpack("<IiiI", last("MOUSE")) == (nvr.MOUSE_WHEEL, 0, 0, (-240) & 0xFFFFFFFF), "wheel -2")
rc, _, _ = cli("wheel", "--vxd", "1")
expect(rc == 0 and struct.unpack("<IiiI", last("MOUSE"))[3] == 120, "wheel --vxd: accepted")

# the input path: --vxd / --user per verb, --input and $NVAGENT_INPUT as the default
V, U = nvr.MOUSE_VXD, nvr.MOUSE_USER
fake.log.clear()
rc, _, err = cli("click", "--vxd", "10", "20")
ms = [struct.unpack("<IiiI", p) for n, p in fake.log if n == "MOUSE"]
expect(rc == 0 and ms == [(nvr.MOUSE_ABS | R | V, 10, 20, 1), (nvr.MOUSE_CLICK | R | V, 0, 0, 1)] and "nvinput" not in err,
       f"click --vxd: {ms} {err!r}")
rc, out, _ = cli("rmove", "-5", "7", "--user")
expect(rc == 0 and struct.unpack("<IiiI", last("MOUSE")) == (nvr.MOUSE_REL | R | U, -5, 7, 0), "rmove --user")
rc, _, _ = cli("--input", "vxd", "move", "1", "2")
expect(struct.unpack("<IiiI", last("MOUSE")) == (nvr.MOUSE_ABS | R | V, 1, 2, 1), "--input vxd move")
rc, _, _ = cli("--input", "vxd", "down", "--user", "right")
expect(struct.unpack("<IiiI", last("MOUSE")) == (nvr.MOUSE_DOWN | R | U, 0, 0, 2), "--user wins over --input vxd")
rc, _, _ = cli("--input", "bogus", "move", "1", "2")
expect(rc == 2, f"--input bogus: exit {rc}")
os.environ["NVAGENT_INPUT"] = "vxd"
rc, _, _ = cli("keys", "a")
del os.environ["NVAGENT_INPUT"]
expect(all(last("KEY")[i + 3] == nvr.KEYF_VXD for i in (0, 8)), f"$NVAGENT_INPUT vxd keys: {last('KEY')!r}")
rc, _, err = cli("keys", "--vxd", "ctrl-alt-delete")
ev = last("KEY")
expect(rc == 0 and [ev[i + 3] for i in range(0, 48, 8)] == [2, 2, 3, 3, 2, 2] and not err, f"keys --vxd: {ev!r} {err!r}")
rc, _, _ = cli("keydown", "--user", "kp_enter")
expect(last("KEY")[:4] == bytes([1, 0x0D, 0x1C, nvr.KEYF_EXT | nvr.KEYF_USER]), f"keydown --user: {last('KEY')!r}")
rc, _, _ = cli("type", "--vxd", "hi")
expect(last("TYPE") == struct.pack("<HH", 20, nvr.TYPEF_VXD | nvr.TYPEF_REPORT) + b"hi", f"type --vxd: {last('TYPE')!r}")
rc, _, _ = cli("type", "hi")
expect(last("TYPE")[2:4] == struct.pack("<H", 0), "type without a path: the agent's default, no new bits")
fake.no_vxd = True
rc, _, err = cli("keys", "--vxd", "a")
expect(rc == 0 and "not nvinput.vxd" in err, f"--vxd fell back: {rc} {err!r}")
rc, _, err = cli("type", "--vxd", "a")
expect(rc == 0 and "not nvinput.vxd" in err, f"type --vxd fell back: {rc} {err!r}")
rc, _, err = cli("move", "--vxd", "3", "4")
expect(rc == 0 and "not nvinput.vxd" in err, f"move --vxd fell back: {rc} {err!r}")
fake.no_vxd = False
rc, out, _ = cli("vxdraw", "abs", "32768", "100", "0x20")
expect(rc == 0 and struct.unpack("<IiiI", last("MOUSE")) == (nvr.MOUSE_VXDRAW | R | V, 32768, 100, 0x120), "vxdraw abs")
rc, _, _ = cli("vxdraw", "sideways", "1", "2", "3")
expect(rc == 2, "vxdraw with a bad kind")
rc, out, _ = cli("input", "load")
expect(rc == 0 and last("INPUT") == struct.pack("<I", nvr.INPUT_LOAD) and "op 1" in out, f"input load: {out!r}")
rc, _, _ = cli("input")
expect(last("INPUT") == struct.pack("<I", nvr.INPUT_STATUS), "input status")
rc, _, _ = cli("input", "explode")
expect(rc == 2, "input with a bad op")

# kill: pid, code, flags, grace in ms; the agent's account printed
rc, out, _ = cli("kill", "0xFFF2A3B5")
expect(rc == 0 and last("KILL") == struct.pack("<IIII", 0xFFF2A3B5, 1, 0, 5000) and "closed" in out, f"kill: {out!r}")
rc, _, _ = cli("kill", "--hard", "--keep-mode", "--grace", "1.5", "0xFFF2A3B5", "7")
expect(last("KILL") == struct.pack("<IIII", 0xFFF2A3B5, 7, nvr.KILL_HARD | nvr.KILL_KEEPMODE, 1500), "kill --hard")

# files: chunked put, get back, offsets and the create flag
nvr.CHUNK = 1000
with tempfile.TemporaryDirectory() as td:
    data = bytes(range(256)) * 17 + b"tail"          # 4356 bytes: 5 chunks
    local = os.path.join(td, "blob.bin")
    with open(local, "wb") as f:
        f.write(data)
    fake.puts.clear()
    rc, _, _ = cli("put", local, "C:\\BENCH\\")
    expect(rc == 0 and fake.files.get("C:\\BENCH\\blob.bin") == data, f"put: {rc}")
    expect([(o, fl) for o, fl, _, _ in fake.puts] == [(0, 1), (1000, 0), (2000, 0), (3000, 0), (4000, 0)],
           f"put chunks {fake.puts}")
    back = os.path.join(td, "back.bin")
    rc, _, _ = cli("get", "C:\\BENCH\\blob.bin", back)
    expect(rc == 0 and open(back, "rb").read() == data, f"get: {rc}")
    empty = os.path.join(td, "empty")
    open(empty, "wb").close()
    rc, _, _ = cli("put", empty, "C:\\E.TXT")
    expect(rc == 0 and fake.files.get("C:\\E.TXT") == b"", "put of an empty file")
    rc, _, err = cli("get", "C:\\NOPE.TXT", os.path.join(td, "x"))
    expect(rc == 1 and "cannot find" in err, f"get of a missing file: {rc} {err!r}")

    # screenshot: BMP -> PNG, decoded back here
    png = os.path.join(td, "s.png")
    rc, _, _ = cli("shot", png)
    raw = open(png, "rb").read()
    expect(rc == 0 and raw[:8] == b"\x89PNG\r\n\x1a\n", "shot png signature")
    pos, idat, ihdr = 8, b"", None
    while pos < len(raw):
        n, = struct.unpack_from(">I", raw, pos)
        t, d = raw[pos + 4:pos + 8], raw[pos + 8:pos + 8 + n]
        crc, = struct.unpack_from(">I", raw, pos + 8 + n)
        expect(crc == zlib.crc32(t + d) & 0xFFFFFFFF, f"png {t} crc")
        if t == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", d)
        if t == b"IDAT":
            idat += d
        pos += 12 + n
    expect(ihdr == (3, 2, 8, 2, 0, 0, 0), f"png IHDR {ihdr}")
    pix = zlib.decompress(idat)
    expect(pix == b"\0" + bytes([255, 0, 0, 0, 255, 0, 0, 0, 255]) + b"\0" + bytes([255, 255, 255, 0, 0, 0, 128, 128, 128]),
           f"png pixels {pix!r}")

# run: flags, the timeout in ms, cmdline and cwd as NUL-terminated strings
rc, out, _ = cli("run", "notepad.exe", "C:\\X.TXT")
p = last("RUN")
expect(rc == 0 and p == struct.pack("<II", 0, 0) + b"notepad.exe C:\\X.TXT\0\0" and "0xFFF2A3B5" in out,
       f"run: {rc} {p!r} {out!r}")
rc, _, _ = cli("run", "--wait", "--timeout", "5", "--hidden", "--cwd", "C:\\BENCH", "ddtest.exe")
expect(rc == 3 and last("RUN") == struct.pack("<II", 3, 5000) + b"ddtest.exe\0C:\\BENCH\0", f"run --wait: {rc}")
rc, _, _ = cli("run", "--nofocus", "regedit.exe")
expect(rc == 0 and last("RUN")[:8] == struct.pack("<II", nvr.RUN_NOFOCUS, 0), f"run --nofocus: {last('RUN')!r}")
rc, _, err = cli("run", "--wait", "forever.exe")
expect(rc == 124 and "still running" in err, f"run timeout: {rc} {err!r}")

rc, out, _ = cli("screensize")
expect(rc == 0 and out.startswith("1024x768 32 bpp"), f"screensize: {out!r}")

# put -r: the tree under the remote directory, then a resumed copy sends
# only what is missing or has another size
with tempfile.TemporaryDirectory() as td:
    game = os.path.join(td, "Some Game")
    os.makedirs(os.path.join(game, "Main"))
    for rel, data in (("Game.exe", b"MZ" * 50), ("Main/pak0.pk3", b"P" * 70000), ("Main/cfg.txt", b"x")):
        with open(os.path.join(game, rel), "wb") as fh:
            fh.write(data)
    rc, _, err = cli("put", "-r", game, "C:\\GAMES\\")
    want = {"C:\\GAMES\\Some Game\\Game.exe": 100, "C:\\GAMES\\Some Game\\Main\\pak0.pk3": 70000,
            "C:\\GAMES\\Some Game\\Main\\cfg.txt": 1}
    got = {k: len(v) for k, v in fake.files.items() if k.startswith("C:\\GAMES")}
    expect(rc == 0 and got == want and {"C:\\GAMES\\Some Game", "C:\\GAMES\\Some Game\\Main"} <= fake.dirs,
           f"put -r: {rc} {got} {fake.dirs} {err!r}")
    del fake.files["C:\\GAMES\\Some Game\\Main\\pak0.pk3"]
    fake.files["C:\\GAMES\\Some Game\\Main\\cfg.txt"] = b"xy"
    n0 = len(fake.puts)
    rc, _, err = cli("put", "-r", game, "C:\\GAMES\\")
    sent = {p for _, fl, p, _ in fake.puts[n0:] if fl & nvr.PUT_CREATE}
    expect(rc == 0 and sent == {"C:\\GAMES\\Some Game\\Main\\pak0.pk3", "C:\\GAMES\\Some Game\\Main\\cfg.txt"}
           and "1 already there" in err, f"put -r resumed: {sent} {err!r}")

if failed:
    print(f"test_nvremote: {failed} failure(s)")
    sys.exit(1)
print("test_nvremote: ok")
