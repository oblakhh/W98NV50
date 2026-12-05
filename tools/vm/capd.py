#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""capd.py - keep the capture card's stream open and share it.

    capd.py [--dev /dev/video0] [--dir DIR]

The MS2130 dongle answers DDC (its EDID) only while its stream is open, and
the card's PC reads the EDID at POST and at each mode set: a closed stream
means "no screen on port 1" (docs/environment.md). This daemon is the one
reader of the device, for as long as it runs:

  - one ffmpeg copies the dongle's MJPEG frames, undecoded, to this process;
  - every frame goes to DIR/latest.jpg, replaced atomically (capshot.py
    reads it while it is under 2 s old);
  - every frame goes to each client of DIR/stream.sock (a Unix socket) as
    concatenated JPEG files; a client that has not taken the previous frame
    yet loses the new one, so a slow or stopped client never holds up the
    reader or the others; a new client starts at the next frame;
  - when ffmpeg ends (the dongle unplugged, the device busy) it is started
    again every 2 s; clients stay connected and simply get no frames;
  - the frames' size is checked against the 1920x1080 asked for: after the
    host boot of 2026-11-17 the dongle delivered 640x480 for the whole
    session although ffmpeg asked for 1920x1080 (a restart of the reader
    gave 1920x1080 at once). A reader whose frames stay at another size
    for 2 s is restarted, at most 3 times in a row (each restart closes the
    stream for about 2 s: no EDID for the card's PC meanwhile); then the
    size is only logged.

DIR defaults to $CAP_DIR, else $XDG_RUNTIME_DIR/w98nv50-cap (a tmpfs).
capview.sh shows the stream in a window as a client (start and close it at
will); the systemd user service w98nv50-capd runs this daemon from login
(tools/vm/capd-install.sh writes its unit). Standard library only.
"""
import argparse
import os
import selectors
import signal
import socket
import subprocess
import sys
import time

SOI = b"\xff\xd8"
EOI = b"\xff\xd9"
MAX_BUF = 8 << 20          # a frame larger than this is not a frame: resync
WANT_W, WANT_H = 1920, 1080
WRONG_SIZE_FRAMES = 60     # 2 s at 30 fps at another size: restart the reader
WRONG_SIZE_RESTARTS = 3    # at most this many restarts in a row for the size


def jpeg_size(jpg):
    """(width, height) from the first SOF marker, or None."""
    for m in (b"\xff\xc0", b"\xff\xc1", b"\xff\xc2"):
        i = jpg.find(m, 0, 4096)
        if i >= 0 and i + 9 <= len(jpg):
            return (jpg[i + 7] << 8 | jpg[i + 8], jpg[i + 5] << 8 | jpg[i + 6])
    return None


def log(msg):
    print(f"capd: {time.strftime('%H:%M:%S')}: {msg}", file=sys.stderr, flush=True)


class Client:
    def __init__(self, sock):
        self.sock = sock
        self.out = memoryview(b"")
        self.frames = 0
        self.dropped = 0


class Capd:
    def __init__(self, dev, d):
        self.dev = dev
        self.dir = d
        self.sel = selectors.DefaultSelector()
        self.clients = {}
        self.proc = None
        self.buf = bytearray()
        self.frames = 0
        self.next_start = 0.0
        self.last_err = None
        self.stopping = False
        self.size = None           # the size of the last frame
        self.wrong = 0             # frames in a row at another size
        self.size_restarts = 0     # restarts in a row for the size
        self.ending = False        # the reader was told to end

    # -- the reader -------------------------------------------------------
    def start_reader(self):
        if not os.path.exists(self.dev):
            self.note(f"{self.dev} is not there; waiting for it")
            return
        cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "v4l2", "-input_format", "mjpeg",
               "-video_size", f"{WANT_W}x{WANT_H}", "-framerate", "30", "-i", self.dev,
               "-map", "0:v", "-c:v", "copy", "-f", "mjpeg", "-"]
        self.proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE)
        os.set_blocking(self.proc.stdout.fileno(), False)
        os.set_blocking(self.proc.stderr.fileno(), False)
        self.sel.register(self.proc.stdout, selectors.EVENT_READ, "frames")
        self.sel.register(self.proc.stderr, selectors.EVENT_READ, "stderr")
        self.buf.clear()
        self.size = None
        self.wrong = 0
        self.ending = False
        self.started = time.monotonic()
        self.frames_at_start = self.frames
        log(f"reading {self.dev} (ffmpeg pid {self.proc.pid})")

    def note(self, msg):
        if msg != self.last_err:
            log(msg)
            self.last_err = msg

    def reader_ended(self):
        for f in (self.proc.stdout, self.proc.stderr):
            try:
                self.sel.unregister(f)
            except (KeyError, ValueError):
                pass
        err = b""
        try:
            err = self.proc.stderr.read() or b""
        except OSError:
            pass
        rc = self.proc.wait()
        got = self.frames - self.frames_at_start
        self.note(f"ffmpeg ended (exit {rc}) after {got} frame(s)"
                  + (f": {err.decode(errors='replace').strip()[-300:]}" if err.strip() else "")
                  + "; starting it again every 2 s")
        self.proc = None
        self.next_start = time.monotonic() + 2.0

    def on_frames(self):
        try:
            data = self.proc.stdout.read(1 << 20)
        except BlockingIOError:
            return
        if not data:
            self.reader_ended()
            return
        self.buf += data
        while True:
            s = self.buf.find(SOI)
            if s < 0:
                if len(self.buf) > 1:
                    del self.buf[:-1]
                return
            e = self.buf.find(EOI, s + 2)
            if e < 0:
                if s:
                    del self.buf[:s]
                if len(self.buf) > MAX_BUF:
                    self.buf.clear()
                return
            frame = bytes(self.buf[s:e + 2])
            del self.buf[:e + 2]
            self.frame(frame)

    def check_size(self, jpg):
        size = jpeg_size(jpg)
        if size != self.size:
            log(f"frames of {size[0]}x{size[1]}" if size else "a frame without a size")
            self.size = size
        if size == (WANT_W, WANT_H):
            self.wrong = 0
            self.size_restarts = 0
            return
        self.wrong += 1
        if self.wrong < WRONG_SIZE_FRAMES or not self.proc or self.ending:
            return
        if self.size_restarts >= WRONG_SIZE_RESTARTS:
            if self.wrong == WRONG_SIZE_FRAMES:
                log(f"still not {WANT_W}x{WANT_H} after {WRONG_SIZE_RESTARTS} restarts: left as it is")
            return
        self.size_restarts += 1
        log(f"not the {WANT_W}x{WANT_H} asked for: restarting the reader "
            f"({self.size_restarts} of {WRONG_SIZE_RESTARTS})")
        self.ending = True
        self.proc.terminate()      # reader_ended() follows on its EOF

    def frame(self, jpg):
        self.frames += 1
        if self.last_err:
            log(f"frames again from {self.dev}")
            self.last_err = None
        self.check_size(jpg)
        tmp = os.path.join(self.dir, ".latest.jpg.tmp")
        try:
            with open(tmp, "wb") as f:
                f.write(jpg)
            os.replace(tmp, os.path.join(self.dir, "latest.jpg"))
        except OSError as e:
            self.note(f"latest.jpg: {e}")
        for c in list(self.clients.values()):
            if len(c.out):
                c.dropped += 1          # still sending the last one: this one is lost for it
                continue
            c.out = memoryview(jpg)
            c.frames += 1
            self.send(c)

    # -- the clients ------------------------------------------------------
    def listen(self):
        path = os.path.join(self.dir, "stream.sock")
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
        self.lsock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.lsock.bind(path)
        os.chmod(path, 0o600)
        self.lsock.listen(8)
        self.lsock.setblocking(False)
        self.sel.register(self.lsock, selectors.EVENT_READ, "accept")
        self.sock_path = path
        log(f"clients on {path}")

    def accept(self):
        try:
            s, _ = self.lsock.accept()
        except BlockingIOError:
            return
        s.setblocking(False)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 1 << 20)
        c = Client(s)
        self.clients[s.fileno()] = c
        self.sel.register(s, selectors.EVENT_READ, "client")
        log(f"client {s.fileno()} connected ({len(self.clients)} now)")

    def send(self, c):
        try:
            n = c.sock.send(c.out)
            c.out = c.out[n:]
        except BlockingIOError:
            pass
        except OSError:
            self.drop(c)
            return
        ev = selectors.EVENT_READ | (selectors.EVENT_WRITE if len(c.out) else 0)
        try:
            self.sel.modify(c.sock, ev, "client")
        except (KeyError, ValueError):
            pass

    def drop(self, c):
        fd = c.sock.fileno()
        try:
            self.sel.unregister(c.sock)
        except (KeyError, ValueError):
            pass
        c.sock.close()
        self.clients.pop(fd, None)
        log(f"client {fd} gone after {c.frames} frame(s), {c.dropped} skipped ({len(self.clients)} left)")

    def on_client(self, key, mask):
        c = self.clients.get(key.fd)
        if not c:
            return
        if mask & selectors.EVENT_READ:
            try:
                if not c.sock.recv(4096):      # clients send nothing; EOF: gone
                    self.drop(c)
                    return
            except BlockingIOError:
                pass
            except OSError:
                self.drop(c)
                return
        if mask & selectors.EVENT_WRITE and len(c.out):
            self.send(c)

    # -- the loop ---------------------------------------------------------
    def run(self):
        os.makedirs(self.dir, exist_ok=True)
        self.listen()
        while not self.stopping:
            if self.proc is None and time.monotonic() >= self.next_start:
                self.start_reader()
                if self.proc is None:
                    self.next_start = time.monotonic() + 2.0
            for key, mask in self.sel.select(timeout=0.5):
                if key.data == "frames":
                    if self.proc:
                        self.on_frames()
                elif key.data == "stderr":
                    try:
                        msg = self.proc.stderr.read() if self.proc else b""
                    except BlockingIOError:
                        msg = b""
                    if msg and msg.strip():
                        log("ffmpeg: " + msg.decode(errors="replace").strip()[-300:])
                elif key.data == "accept":
                    self.accept()
                elif key.data == "client":
                    self.on_client(key, mask)
        self.shutdown()

    def shutdown(self):
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        for c in list(self.clients.values()):
            c.sock.close()
        try:
            os.unlink(self.sock_path)
        except OSError:
            pass
        log(f"stopped after {self.frames} frame(s)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dev", default="/dev/video0")
    ap.add_argument("--dir", default=os.environ.get("CAP_DIR")
                    or os.path.join(os.environ.get("XDG_RUNTIME_DIR", "/tmp"), "w98nv50-cap"))
    a = ap.parse_args()
    d = Capd(a.dev, a.dir)

    def stop(*_):
        d.stopping = True
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGPIPE, signal.SIG_IGN)
    d.run()


if __name__ == "__main__":
    main()
