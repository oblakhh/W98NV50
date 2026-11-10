#!/usr/bin/env python3
"""nvremote.py - drive a Win98 PC running nvagent.exe over the LAN (tools/remote/README.md).

    nvremote.py [--host H] [--port N] [--key FILE] [--timeout S] VERB ARGS...

Connection: --host (or $NVAGENT_HOST), --port (or $NVAGENT_PORT, default 9898),
--key: a file holding the token, the same as the guest's C:\\NVAGENT.KEY
(or $NVAGENT_KEY_FILE, default ~/.config/nvlegacy/nvagent.key; $NVAGENT_KEY
holds the token itself).

Verbs (the keys / type / click ones take tools/vm/vmctl.py's syntax):
  ping                          agent version, Windows version, host name
  run [--wait] [--timeout S] [--hidden] [--shell] [--capture] [--cwd DIR] CMD...
                                start CMD; --wait: wait for it, exit with its code
                                (124 when the timeout hits; it keeps running);
                                --shell: through %COMSPEC% /C; --capture: --shell
                                with stdout redirected to a file, printed after
                                (with --shell/--capture the exit code is COMMAND.COM's,
                                which on Win9x is 0 whatever the program returned)
  wait PID [--timeout S]        wait for a process started earlier
  kill PID [CODE]               TerminateProcess
  ps                            processes: pid, parent, threads, exe
  windows                       visible top-level windows (* = foreground)
  focus TITLE|0xHWND            bring a window to the foreground
  put LOCAL REMOTE              copy a file to the guest (REMOTE ending in \\ = a directory)
  get REMOTE [LOCAL]            copy a file from the guest
  ls [REMOTE]                   list a directory or a pattern
  rm [-r] [-f] REMOTE...        delete files (-r: directory trees, -f: read-only files)
  mkdir REMOTE                  with its parents
  mv [-f] SRC DST               rename/move on the guest (-f: replace DST)
  keys KEY...                   press each KEY combo, QEMU sendkey names as in vmctl.py:
                                ret, esc, ctrl-esc, alt-f4, ctrl-alt-delete, shift-a, f8,
                                kp_5, ...; also vk=0x41, sc=0x1e, 0x9d (QEMU hex numbers)
  keydown KEY / keyup KEY       hold / release one key
  type TEXT                     type TEXT ('\\n' = Enter) through the guest's layout
  click X Y [left|right|middle|double|move]
                                click at desktop pixel X, Y ("move": only move there)
  move X Y / rmove DX DY        absolute (desktop pixels) / relative (mickeys) move
  down [BUTTON] / up [BUTTON]   hold / release a mouse button (default left)
  wheel N                       N notches (positive: away from the user)
  shot FILE.bmp|FILE.png        GDI screenshot of the desktop
  screensize                    desktop size, depth, refresh, cursor
  logoff|reboot|shutdown|poweroff [--force]
  log [N]                       the last N (default 40) lines of C:\\NVAGENT.LOG
  quit                          stop the agent
  update NEWAGENT.EXE           replace the running agent and restart it

Exit code: 0 on success, 1 on a failure the agent reported, 2 on a usage
error, 3 when the agent cannot be reached, 4 on a wrong token; run --wait
and wait exit with the program's code (mod 256), 124 on a timeout.
"""
import os
import socket
import struct
import sys
import time
import zlib

PORT = 9898
MAGIC_REQ = b"NVA1"
MAGIC_RSP = b"NVR1"
MAX_REQ = 65536
CHUNK = 1 << 20

# command numbers: tools/win98/nvagent/nvagent.c NVA_CMD_* (test_nvremote.py checks)
CMD = {
    "PING": 0x01, "RUN": 0x02, "KILL": 0x03, "WAIT": 0x04, "PS": 0x05,
    "PUT": 0x10, "GET": 0x11, "LS": 0x12, "RM": 0x13, "MKDIR": 0x14, "MOVE": 0x15,
    "KEY": 0x20, "TYPE": 0x21,
    "MOUSE": 0x30, "SCREEN": 0x31, "SHOT": 0x32, "WINLIST": 0x33, "FOCUS": 0x34,
    "POWER": 0x40, "QUIT": 0x41, "UPDATE": 0x42,
}
OK, EAUTH, EPROTO, ECMD, EFAIL, ETIMEOUT, EARG = range(7)
STATUS = {EAUTH: "wrong key", EPROTO: "protocol error", ECMD: "unknown command",
          EFAIL: "failed", ETIMEOUT: "timed out", EARG: "bad argument"}

RUN_WAIT, RUN_HIDDEN, RUN_SHELL = 1, 2, 4
PUT_CREATE = 1
RM_RECURSIVE, RM_FORCE = 1, 2
MOVE_REPLACE = 1
MOUSE_ABS, MOUSE_REL, MOUSE_DOWN, MOUSE_UP, MOUSE_CLICK, MOUSE_WHEEL = range(1, 7)
BUTTONS = {"left": 1, "right": 2, "middle": 3}
KEY_DOWN, KEY_UP, KEY_TAP = 1, 2, 3
POWER = {"logoff": 0, "shutdown": 1, "reboot": 2, "poweroff": 3}

# QEMU sendkey names (qapi QKeyCode, as vmctl.py uses them) -> (VK, set-1 scan
# code, extended). Windows wants both: USER and most programs read the VK,
# games that look at WM_KEYDOWN's lParam or GetAsyncKeyState's scan read the
# scan code.
KEYS = {
    "shift": (0x10, 0x2A, 0), "shift_r": (0x10, 0x36, 0),
    "ctrl": (0x11, 0x1D, 0), "ctrl_r": (0x11, 0x1D, 1),
    "alt": (0x12, 0x38, 0), "alt_r": (0x12, 0x38, 1), "altgr": (0x12, 0x38, 1),
    "meta_l": (0x5B, 0x5B, 1), "meta_r": (0x5C, 0x5C, 1), "menu": (0x5D, 0x5D, 1),
    "esc": (0x1B, 0x01, 0), "backspace": (0x08, 0x0E, 0), "tab": (0x09, 0x0F, 0),
    "ret": (0x0D, 0x1C, 0), "spc": (0x20, 0x39, 0), "caps_lock": (0x14, 0x3A, 0),
    "minus": (0xBD, 0x0C, 0), "equal": (0xBB, 0x0D, 0),
    "bracket_left": (0xDB, 0x1A, 0), "bracket_right": (0xDD, 0x1B, 0),
    "semicolon": (0xBA, 0x27, 0), "apostrophe": (0xDE, 0x28, 0), "grave_accent": (0xC0, 0x29, 0),
    "backslash": (0xDC, 0x2B, 0), "comma": (0xBC, 0x33, 0), "dot": (0xBE, 0x34, 0),
    "slash": (0xBF, 0x35, 0), "less": (0xE2, 0x56, 0),
    "num_lock": (0x90, 0x45, 1), "scroll_lock": (0x91, 0x46, 0),
    "kp_divide": (0x6F, 0x35, 1), "kp_multiply": (0x6A, 0x37, 0), "asterisk": (0x6A, 0x37, 0),
    "kp_subtract": (0x6D, 0x4A, 0), "kp_add": (0x6B, 0x4E, 0), "kp_enter": (0x0D, 0x1C, 1),
    "kp_decimal": (0x6E, 0x53, 0),
    "kp_0": (0x60, 0x52, 0), "kp_1": (0x61, 0x4F, 0), "kp_2": (0x62, 0x50, 0), "kp_3": (0x63, 0x51, 0),
    "kp_4": (0x64, 0x4B, 0), "kp_5": (0x65, 0x4C, 0), "kp_6": (0x66, 0x4D, 0), "kp_7": (0x67, 0x47, 0),
    "kp_8": (0x68, 0x48, 0), "kp_9": (0x69, 0x49, 0),
    "print": (0x2C, 0x37, 1), "sysrq": (0x2C, 0x37, 1), "pause": (0x13, 0x45, 0),
    "insert": (0x2D, 0x52, 1), "delete": (0x2E, 0x53, 1), "home": (0x24, 0x47, 1),
    "end": (0x23, 0x4F, 1), "pgup": (0x21, 0x49, 1), "pgdn": (0x22, 0x51, 1),
    "up": (0x26, 0x48, 1), "down": (0x28, 0x50, 1), "left": (0x25, 0x4B, 1), "right": (0x27, 0x4D, 1),
}
for _i, _c in enumerate("1234567890"):
    KEYS[_c] = (ord(_c), 0x02 + _i, 0)
for _row, _base in (("qwertyuiop", 0x10), ("asdfghjkl", 0x1E), ("zxcvbnm", 0x2C)):
    for _i, _c in enumerate(_row):
        KEYS[_c] = (ord(_c.upper()), _base + _i, 0)
for _i in range(10):
    KEYS[f"f{_i + 1}"] = (0x70 + _i, 0x3B + _i, 0)
KEYS["f11"] = (0x7A, 0x57, 0)
KEYS["f12"] = (0x7B, 0x58, 0)
ALIASES = {"enter": "ret", "return": "ret", "space": "spc", "escape": "esc", "del": "delete",
           "ins": "insert", "control": "ctrl", "control_r": "ctrl_r", "win": "meta_l",
           "lwin": "meta_l", "rwin": "meta_r", "pageup": "pgup", "pagedown": "pgdn",
           "bksp": "backspace", "capslock": "caps_lock", "apps": "menu"}


class AgentError(Exception):
    def __init__(self, status, msg, payload=b""):
        super().__init__(f"{STATUS.get(status, f'status {status}')}: {msg}" if msg else STATUS.get(status, str(status)))
        self.status = status
        self.payload = payload


def key_spec(name):
    """one key name -> (vk, scan, extended)"""
    n = name.lower()
    n = ALIASES.get(n, n)
    if n in KEYS:
        return KEYS[n]
    try:
        if n.startswith("vk="):
            vk = int(n[3:], 0)
            if not 0 < vk < 256:
                raise ValueError
            return (vk, 0, 0)
        if n.startswith("sc="):
            sc = int(n[3:], 0)
            if 0xE000 <= sc <= 0xE0FF:
                return (0, sc & 0xFF, 1)
            if not 0 < sc < 256:
                raise ValueError
            return (0, sc, 0)
        if n.startswith("0x"):          # QEMU's hex keycodes: 0x80 marks the extended (E0) keys
            v = int(n, 16)
            if not 0 < v < 256:
                raise ValueError
            return (0, v & 0x7F, 1) if v & 0x80 else (0, v, 0)
    except ValueError:
        pass
    raise ValueError(f"unknown key {name!r}")


def key_event(action, spec, delay_ms=0):
    vk, sc, ext = spec
    return struct.pack("<BBBBHH", action, vk, sc, ext & 1, delay_ms, 0)


def combo_events(combo, hold_ms=60, gap_ms=10, after_ms=100):
    """'ctrl-alt-delete' -> events: press in order, release in reverse (QEMU sendkey)"""
    parts = combo.split("-")
    # "minus" is spelled out in QEMU's names, but allow a trailing bare '-' too
    if combo.endswith("--"):
        parts = combo[:-2].split("-") + ["minus"]
    specs = [key_spec(p) for p in parts if p]
    if not specs:
        raise ValueError(f"empty key {combo!r}")
    ev = b""
    for i, s in enumerate(specs):
        ev += key_event(KEY_DOWN, s, hold_ms if i == len(specs) - 1 else gap_ms)
    for i, s in enumerate(reversed(specs)):
        ev += key_event(KEY_UP, s, after_ms if i == len(specs) - 1 else gap_ms)
    return ev


def bmp_to_png(bmp):
    """24 bpp BI_RGB BMP (the agent's screenshots) -> PNG bytes, stdlib only"""
    if bmp[:2] != b"BM":
        raise ValueError("not a BMP")
    off, = struct.unpack_from("<I", bmp, 10)
    w, h, planes, bpp, comp = struct.unpack_from("<iiHHI", bmp, 18)
    if bpp != 24 or comp != 0:
        raise ValueError(f"BMP of {bpp} bpp, compression {comp}: only 24 bpp BI_RGB")
    stride = (w * 3 + 3) & ~3
    rows = []
    for y in range(abs(h)):
        src = (abs(h) - 1 - y) if h > 0 else y
        row = bmp[off + src * stride: off + src * stride + w * 3]
        rgb = bytearray(row)
        rgb[0::3], rgb[2::3] = row[2::3], row[0::3]        # BGR -> RGB
        rows.append(b"\0" + bytes(rgb))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, abs(h), 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + chunk(b"IEND", b""))


def enc_str(s):
    """a string for a payload: the guest's ANSI code page (Western: cp1252) plus NUL"""
    return s.encode("cp1252") + b"\0"


class Agent:
    def __init__(self, host, port=PORT, key=b"", timeout=30.0):
        if not 1 <= len(key) <= 64:
            raise ValueError("the key must be 1..64 bytes (the agent wants 8..64)")
        self.key = key
        self.timeout = timeout
        try:
            self.s = socket.create_connection((host, port), timeout=timeout)
        except OSError as e:
            raise ConnectionError(f"cannot reach nvagent at {host}:{port}: {e}") from None
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def close(self):
        self.s.close()

    def _recv(self, n):
        buf = bytearray()
        while len(buf) < n:
            try:
                b = self.s.recv(min(n - len(buf), 1 << 20))
            except socket.timeout:
                raise ConnectionError("nvagent did not answer in time") from None
            if not b:
                raise ConnectionError("nvagent closed the connection")
            buf += b
        return bytes(buf)

    def send_request(self, cmd, payload=b"", length=None):
        n = len(payload) if length is None else length
        self.s.sendall(MAGIC_REQ + struct.pack("<HHI", CMD[cmd], len(self.key), n) + self.key + payload)

    def read_reply(self, timeout=None):
        self.s.settimeout(timeout or self.timeout)
        h = self._recv(12)
        if h[:4] != MAGIC_RSP:
            raise ConnectionError(f"not an nvagent reply: {h[:4]!r}")
        status, n = struct.unpack("<II", h[4:])
        data = self._recv(n)
        self.s.settimeout(self.timeout)
        if status == ETIMEOUT:
            raise AgentError(status, "", data)
        if status != OK:
            raise AgentError(status, data.decode("cp1252", "replace"))
        return data

    def call(self, cmd, payload=b"", timeout=None):
        if len(payload) > MAX_REQ:
            raise ValueError(f"request of {len(payload)} bytes (at most {MAX_REQ})")
        self.send_request(cmd, payload)
        return self.read_reply(timeout)

    # ---- verbs
    def ping(self):
        return self.call("PING").decode("cp1252", "replace")

    def run(self, cmdline, wait=False, timeout_s=0, hidden=False, shell=False, cwd=""):
        flags = (RUN_WAIT if wait else 0) | (RUN_HIDDEN if hidden else 0) | (RUN_SHELL if shell else 0)
        ms = max(1, int(timeout_s * 1000)) if timeout_s else 0      # 0 = no limit
        p = struct.pack("<II", flags, ms) + enc_str(cmdline) + enc_str(cwd)
        rt = (timeout_s + self.timeout) if wait and timeout_s else (None if not wait else 10 ** 6)
        try:
            pid, state, code = struct.unpack("<III", self.call("RUN", p, rt))
        except AgentError as e:
            if e.status == ETIMEOUT and len(e.payload) == 12:
                pid, state, code = struct.unpack("<III", e.payload)
                return pid, None
            raise
        return pid, (code if state == 1 else None)

    def wait(self, pid, timeout_s=0):
        ms = max(1, int(timeout_s * 1000)) if timeout_s else 0xFFFFFFFF
        try:
            state, code = struct.unpack("<II", self.call("WAIT", struct.pack("<II", pid, ms),
                                                         (timeout_s + self.timeout) if timeout_s else 10 ** 6))
        except AgentError as e:
            if e.status == ETIMEOUT:
                return None
            raise
        return code

    def kill(self, pid, code=1):
        self.call("KILL", struct.pack("<II", pid, code & 0xFFFFFFFF))

    def ps(self):
        return self.call("PS").decode("cp1252", "replace")

    def windows(self):
        return self.call("WINLIST").decode("cp1252", "replace")

    def focus(self, title="", hwnd=0):
        h, fg = struct.unpack("<II", self.call("FOCUS", struct.pack("<I", hwnd) + enc_str(title)))
        return h, bool(fg)

    def put(self, data, remote, progress=None):
        """data: bytes; sent in CHUNK pieces at increasing offsets (the first creates the file)"""
        path = remote.encode("cp1252")
        if not path or len(path) >= 240:
            raise ValueError(f"bad remote path {remote!r}")
        off = 0
        size = 0
        while True:
            piece = data[off:off + CHUNK]
            hdr = struct.pack("<IIH", off, PUT_CREATE if off == 0 else 0, len(path)) + path
            self.send_request("PUT", hdr, len(hdr) + len(piece))
            self.s.sendall(piece)
            size, = struct.unpack("<I", self.read_reply())
            off += len(piece)
            if progress:
                progress(off, len(data))
            if off >= len(data):
                break
        if size != len(data):
            raise AgentError(EFAIL, f"{remote} is {size} bytes after the copy, expected {len(data)}")
        return size

    def get(self, remote, progress=None):
        out = bytearray()
        total = None
        while total is None or len(out) < total:
            d = self.call("GET", struct.pack("<II", len(out), CHUNK) + enc_str(remote))
            total, = struct.unpack_from("<I", d)
            if len(d) == 4 and len(out) < total:
                raise AgentError(EFAIL, f"{remote} shrank while reading")
            out += d[4:]
            if progress:
                progress(len(out), total)
        return bytes(out)

    def ls(self, remote=""):
        return self.call("LS", enc_str(remote)).decode("cp1252", "replace")

    def rm(self, remote, recursive=False, force=False):
        flags = (RM_RECURSIVE if recursive else 0) | (RM_FORCE if force else 0)
        return self.call("RM", struct.pack("<I", flags) + enc_str(remote), 600).decode("cp1252", "replace")

    def mkdir(self, remote):
        self.call("MKDIR", enc_str(remote))

    def move(self, src, dst, replace=False):
        self.call("MOVE", struct.pack("<I", MOVE_REPLACE if replace else 0) + enc_str(src) + enc_str(dst))

    def key_events(self, events):
        if events:
            self.call("KEY", events, 120)

    def keys(self, combos):
        self.key_events(b"".join(combo_events(c) for c in combos))

    def type(self, text, delay_ms=20):
        try:
            raw = text.encode("cp1252")
        except UnicodeEncodeError as e:
            raise ValueError(f"cannot type {text[e.start:e.end]!r}: not in the guest's code page") from None
        typed, skipped = struct.unpack("<II", self.call("TYPE", struct.pack("<HH", delay_ms, 0) + raw, 600))
        return typed, skipped

    def mouse(self, op, x=0, y=0, arg=0):
        return struct.unpack("<ii", self.call("MOUSE", struct.pack("<IiiI", op, x, y, arg & 0xFFFFFFFF)))

    def move_to(self, x, y):
        return self.mouse(MOUSE_ABS, x, y, 1)

    def click(self, x, y, button="left", double=False):
        self.move_to(x, y)
        time.sleep(0.05)
        pos = self.mouse(MOUSE_CLICK, 0, 0, BUTTONS[button])
        if double:
            time.sleep(0.08)
            pos = self.mouse(MOUSE_CLICK, 0, 0, BUTTONS[button])
        return pos

    def screen(self):
        v = struct.unpack("<11i", self.call("SCREEN"))
        names = ("width", "height", "bpp", "refresh", "vx", "vy", "vwidth", "vheight", "monitors", "cursor_x", "cursor_y")
        return dict(zip(names, v))

    def shot(self):
        return self.call("SHOT", b"", 120)

    def power(self, mode, force=False):
        self.call("POWER", struct.pack("<II", POWER[mode], 1 if force else 0))

    def quit(self):
        self.call("QUIT")

    def update(self, remote_exe):
        self.call("UPDATE", enc_str(remote_exe))


# ---------------------------------------------------------------- command line
def read_key(path):
    if os.environ.get("NVAGENT_KEY"):
        return os.environ["NVAGENT_KEY"].strip(" \t\r\n").encode()
    path = path or os.environ.get("NVAGENT_KEY_FILE") or os.path.expanduser("~/.config/nvlegacy/nvagent.key")
    try:
        with open(path, "rb") as f:
            return f.read().strip(b" \t\r\n")       # as nvagent.c trims it
    except OSError as e:
        raise SystemExit(f"nvremote: no key: {e} (--key FILE, $NVAGENT_KEY_FILE or $NVAGENT_KEY)")


def parse_pid(s):
    try:
        return int(s, 0)
    except ValueError:
        return int(s, 16)          # ps prints 0x...; Win9x pids are large


def take_opts(args, flags, valued):
    """leading --options of a verb -> dict, rest"""
    opts = {}
    while args and args[0].startswith("-") and args[0] != "-":
        a = args.pop(0)
        if a == "--":
            break
        if a in valued:
            if not args:
                raise ValueError(f"{a} needs a value")
            opts[a] = args.pop(0)
        elif a in flags:
            opts[a] = True
        else:
            raise ValueError(f"unknown option {a}")
    return opts, args


def remote_target(local, remote):
    if remote.endswith("\\") or remote.endswith("/"):
        return remote.rstrip("\\/") + "\\" + os.path.basename(local)
    return remote


def run_verb(ag, op, args):
    """runs one verb; returns the exit code"""
    if op == "ping":
        print(ag.ping())
        return 0
    if op == "run":
        o, rest = take_opts(args, {"--wait", "--hidden", "--shell", "--capture"}, {"--timeout", "--cwd"})
        if not rest:
            raise ValueError("run: no command line")
        cmd = " ".join(rest)
        timeout = float(o.get("--timeout", 60 if (o.get("--wait") or o.get("--capture")) else 0))
        if o.get("--capture"):
            out = "C:\\NVAGENT.OUT"
            pid, code = ag.run(f"{cmd} > {out}", True, timeout, o.get("--hidden", False), True, o.get("--cwd", ""))
            try:
                sys.stdout.write(ag.get(out).decode("cp437", "replace").replace("\r\n", "\n"))
                ag.rm(out)
            except AgentError as e:
                print(f"nvremote: no output: {e}", file=sys.stderr)
        else:
            pid, code = ag.run(cmd, bool(o.get("--wait")), timeout, o.get("--hidden", False),
                               o.get("--shell", False), o.get("--cwd", ""))
            if not o.get("--wait"):
                print(f"pid 0x{pid:08X}")
                return 0
        if code is None:
            print(f"pid 0x{pid:08X} still running after {timeout:g} s", file=sys.stderr)
            return 124
        print(f"pid 0x{pid:08X} exit {code}", file=sys.stderr)
        return code & 0xFF
    if op == "wait":
        o, rest = take_opts(args, set(), {"--timeout"})
        code = ag.wait(parse_pid(rest[0]), float(o.get("--timeout", 0)))
        if code is None:
            print("still running", file=sys.stderr)
            return 124
        print(f"exit {code}", file=sys.stderr)
        return code & 0xFF
    if op == "kill":
        ag.kill(parse_pid(args[0]), int(args[1], 0) if len(args) > 1 else 1)
        return 0
    if op in ("ps", "windows", "ls"):
        text = ag.ps() if op == "ps" else ag.windows() if op == "windows" else ag.ls(args[0] if args else "")
        sys.stdout.write(text)
        return 0
    if op == "focus":
        t = " ".join(args)
        h, fg = ag.focus(hwnd=int(t, 16)) if t.lower().startswith("0x") else ag.focus(t)
        print(f"0x{h:08X} {'foreground' if fg else 'NOT foreground (Win98 refused; click it)'}")
        return 0 if fg else 1
    if op == "put":
        local, remote = args[0], remote_target(args[0], args[1])
        with open(local, "rb") as f:
            data = f.read()
        t0 = time.time()
        ag.put(data, remote)
        dt = max(time.time() - t0, 1e-3)
        print(f"{remote}: {len(data)} bytes, {len(data) / dt / 1024:.0f} KiB/s", file=sys.stderr)
        return 0
    if op == "get":
        remote = args[0]
        local = args[1] if len(args) > 1 else remote.replace("/", "\\").rsplit("\\", 1)[-1]
        if os.path.isdir(local):
            local = os.path.join(local, remote.replace("/", "\\").rsplit("\\", 1)[-1])
        data = ag.get(remote)
        with open(local, "wb") as f:
            f.write(data)
        print(f"{local}: {len(data)} bytes", file=sys.stderr)
        return 0
    if op == "rm":
        o, rest = take_opts(args, {"-r", "-f", "-rf", "-fr"}, set())
        rec = any(k in o for k in ("-r", "-rf", "-fr"))
        force = any(k in o for k in ("-f", "-rf", "-fr"))
        for p in rest:
            sys.stdout.write(f"{p}: {ag.rm(p, rec, force)}")
        return 0
    if op == "mkdir":
        ag.mkdir(args[0])
        return 0
    if op == "mv":
        o, rest = take_opts(args, {"-f"}, set())
        ag.move(rest[0], rest[1], "-f" in o)
        return 0
    if op == "keys":
        ag.keys(args)
        return 0
    if op in ("keydown", "keyup"):
        ag.key_events(b"".join(key_event(KEY_DOWN if op == "keydown" else KEY_UP, key_spec(k)) for k in args))
        return 0
    if op == "type":
        # vmctl.py's escapes (\n, \t); non-ASCII characters pass through unchanged
        text = " ".join(args).encode("latin-1", "backslashreplace").decode("unicode_escape")
        typed, skipped = ag.type(text)
        if skipped:
            print(f"nvremote: {skipped} character(s) have no key in the guest's layout", file=sys.stderr)
            return 1
        return 0
    if op == "click":
        x, y = int(args[0]), int(args[1])
        how = args[2] if len(args) > 2 else "left"
        if how == "move":
            pos = ag.move_to(x, y)
        elif how == "double":
            pos = ag.click(x, y, "left", True)
        elif how in BUTTONS:
            pos = ag.click(x, y, how)
        else:
            raise ValueError(f"click: {how!r} is not left, right, middle, double or move")
        if pos != (x, y):
            print(f"nvremote: cursor at {pos[0]},{pos[1]}", file=sys.stderr)
        return 0
    if op == "move":
        pos = ag.move_to(int(args[0]), int(args[1]))
        print(f"{pos[0]} {pos[1]}")
        return 0
    if op == "rmove":
        pos = ag.mouse(MOUSE_REL, int(args[0]), int(args[1]))
        print(f"{pos[0]} {pos[1]}")
        return 0
    if op in ("down", "up"):
        b = args[0] if args else "left"
        if b not in BUTTONS:
            raise ValueError(f"{op}: button {b!r}")
        ag.mouse(MOUSE_DOWN if op == "down" else MOUSE_UP, 0, 0, BUTTONS[b])
        return 0
    if op == "wheel":
        ag.mouse(MOUSE_WHEEL, 0, 0, int(args[0]) * 120)
        return 0
    if op == "shot":
        out = args[0]
        bmp = ag.shot()
        data = bmp_to_png(bmp) if out.lower().endswith(".png") else bmp
        with open(out, "wb") as f:
            f.write(data)
        return 0
    if op == "screensize":
        v = ag.screen()
        print(f"{v['width']}x{v['height']} {v['bpp']} bpp, refresh {v['refresh']}, "
              f"virtual {v['vx']},{v['vy']} {v['vwidth']}x{v['vheight']}, monitors {v['monitors']}, "
              f"cursor {v['cursor_x']},{v['cursor_y']}")
        return 0
    if op in POWER:
        o, _ = take_opts(args, {"--force"}, set())
        ag.power(op, bool(o.get("--force")))
        return 0
    if op == "log":
        n = int(args[0]) if args else 40
        lines = ag.get("C:\\NVAGENT.LOG").decode("cp1252", "replace").splitlines()
        print("\n".join(lines[-n:]))
        return 0
    if op == "quit":
        ag.quit()
        return 0
    if op == "update":
        with open(args[0], "rb") as f:
            data = f.read()
        if data[:2] != b"MZ":
            raise ValueError(f"{args[0]} is not an .exe")
        remote = "C:\\NVAGENT\\NVAGENT-NEW.EXE"
        ag.put(data, remote)
        ag.update(remote)
        print(f"handed over to {remote}; it replaces the agent and restarts it (nvremote ping in a few s)",
              file=sys.stderr)
        return 0
    raise ValueError(f"unknown verb {op!r}")


def main(argv):
    host = os.environ.get("NVAGENT_HOST")
    port = int(os.environ.get("NVAGENT_PORT", PORT))
    keyfile = None
    timeout = 30.0
    args = argv[1:]
    while args and args[0].startswith("--"):
        a = args.pop(0)
        if a in ("--help", "-h"):
            sys.stdout.write(__doc__)
            return 0
        if not args:
            sys.stderr.write(f"nvremote: {a} needs a value\n")
            return 2
        v = args.pop(0)
        if a == "--host":
            host = v
        elif a == "--port":
            port = int(v)
        elif a == "--key":
            keyfile = v
        elif a == "--timeout":
            timeout = float(v)
        else:
            sys.stderr.write(f"nvremote: unknown option {a}\n")
            return 2
    if not args:
        sys.stderr.write(__doc__)
        return 2
    if not host:
        sys.stderr.write("nvremote: no --host (or $NVAGENT_HOST)\n")
        return 2
    op, rest = args[0], args[1:]
    key = read_key(keyfile)
    try:
        ag = Agent(host, port, key, timeout)
    except (ConnectionError, ValueError) as e:
        sys.stderr.write(f"nvremote: {e}\n")
        return 3
    try:
        return run_verb(ag, op, rest)
    except AgentError as e:
        sys.stderr.write(f"nvremote: {op}: {e}\n")
        return 4 if e.status == EAUTH else 1
    except (IndexError, ValueError) as e:
        sys.stderr.write(f"nvremote: {op}: {e or 'missing argument'}\n")
        return 2
    except (ConnectionError, OSError) as e:
        sys.stderr.write(f"nvremote: {op}: {e}\n")
        return 3
    finally:
        ag.close()


if __name__ == "__main__":
    sys.exit(main(sys.argv))
