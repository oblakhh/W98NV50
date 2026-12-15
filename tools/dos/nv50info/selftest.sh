#!/bin/sh
# SPDX-License-Identifier: MIT
# selftest.sh - NV50INFO.EXE under FreeDOS in a throwaway QEMU with QEMU's own
# VGA (-vga std, 1234:1111 at 00:02.0) and no NVIDIA card, as
# tools/dos/lfbtest/selftest.sh boots it (FreeDOS 1.3's kernel and FreeCOM
# from ibiblio, kept in build/dos/freedos/; GRUB's freedos loader). It checks
# the program, not a card: AUTOEXEC.BAT runs
#   NV50INFO /?                      the usage, exit 0
#   NV50INFO /Q                      no NVIDIA card: exit 4
#   NV50INFO /Q /BOGUS               a wrong argument: exit 2
#   NV50INFO /Q /DEV 00:02.0 /ANY    QEMU's VGA read as a card: DPMI, the PCI
#                                    BIOS, VBE, the C0000h copy, the free
#                                    space, the files and the ZIP; BOOT0
#                                    stops the walk after one read: exit 0
#   NV50INFO /Q /DEV 00:09.0         no card there: exit 4
# then reads NV50INFO.ZIP back with Python's zipfile (no image in it, the
# copy at C0000h and README.TXT in NV50INFO\FIRMWARE) and runs
# tools/cardinfo/check on it: "out of scope: not an NVIDIA card (vendor
# 1234)". No screen line may be longer than 79 characters. Output in
# build/dos/nv50info/selftest/: e9.log (every line and step), NV50INFO.ZIP and NV50INFO/, check/CHECK.TXT, end.ppm (the last
# screen). Needs what lfbtest's self-test needs. Runs under nice 19 for
# about 20 s.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
FD=$REPO/build/dos/freedos
OUT=$REPO/build/dos/nv50info/selftest
URL=https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base

./build.sh >/dev/null
mkdir -p "$FD"
for p in kernel freecom; do
  [ -f "$FD/$p.zip" ] || curl -sSfL -o "$FD/$p.zip" "$URL/$p.zip"
done
rm -rf "$FD/x" && mkdir -p "$FD/x"
unzip -q -o "$FD/kernel.zip" BIN/KERNL386.SYS -d "$FD/x"
unzip -q -o "$FD/freecom.zip" BIN/COMMAND.COM -d "$FD/x"

rm -rf "$OUT" && mkdir -p "$OUT/iso/boot/grub" "$OUT/files"
cat > "$OUT/iso/boot/grub/grub.cfg" <<'CFG'
set timeout=0
insmod part_msdos
insmod fat
insmod freedos
set root=(hd0,msdos1)
freedos /KERNEL.SYS
boot
CFG
grub-mkrescue -d /usr/lib/grub/i386-pc -o "$OUT/grub.iso" "$OUT/iso" > "$OUT/grub.log" 2>&1
cp "$FD/x/BIN/KERNL386.SYS" "$OUT/files/KERNEL.SYS"
cp "$FD/x/BIN/COMMAND.COM" "$OUT/files/COMMAND.COM"
printf 'SHELL=C:\\COMMAND.COM C:\\ /E:1024 /P=C:\\AUTOEXEC.BAT\r\n' > "$OUT/files/FDCONFIG.SYS"
printf '@ECHO OFF\r\nC:\r\nCD \\\r\nNV50INFO /?\r\nNV50INFO /Q\r\nNV50INFO /Q /BOGUS\r\nNV50INFO /Q /DEV 00:02.0 /ANY\r\nNV50INFO /Q /DEV 00:09.0\r\n' \
  > "$OUT/files/AUTOEXEC.BAT"
truncate -s 64M "$OUT/disk.img"
echo 'start=2048, type=6, bootable' | sfdisk -q "$OUT/disk.img"
mkfs.fat -F 16 --offset 2048 -h 2048 -g 16/63 -n NV50INFO "$OUT/disk.img" $((64 * 1024 - 1024)) >/dev/null
mcopy -i "$OUT/disk.img@@1M" "$OUT"/files/* "$REPO/build/dos/nv50info/NV50INFO.EXE" ::

ACCEL=tcg; [ -w /dev/kvm ] && ACCEL=kvm
nice -n 19 timeout 90 qemu-system-i386 -machine pc,accel=$ACCEL -smp 1 -m 32 -nodefaults -vga std -display none \
  -drive file="$OUT/disk.img",format=raw,if=ide,index=0 -drive file="$OUT/grub.iso",format=raw,if=ide,index=2,media=cdrom \
  -boot d -debugcon file:"$OUT/e9.log" -monitor unix:"$OUT/mon.sock",server,nowait > "$OUT/qemu.log" 2>&1 &
# until the fifth program's end is on port 0xE9 (60 s at most), a screendump, quit
python3 -I - "$OUT" <<'PY'
import os, socket, sys, time
out = sys.argv[1]
sock, log = os.path.join(out, "mon.sock"), os.path.join(out, "e9.log")
for _ in range(100):
    if os.path.exists(sock): break
    time.sleep(0.1)
t0 = time.time()
while time.time() - t0 < 60:
    try:
        if open(log, "rb").read().count(b"nv50info: step: exit ") >= 5: break
    except OSError:
        pass
    time.sleep(0.5)
time.sleep(2)
s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(2)
def cmd(c):
    s.sendall((c + "\n").encode()); time.sleep(0.5)
    try: s.recv(65536)
    except OSError: pass
cmd("screendump %s/end.ppm" % out)
cmd("quit")
PY
wait || true
mcopy -o -i "$OUT/disk.img@@1M" ::NV50INFO.ZIP "$OUT/NV50INFO.ZIP" 2>/dev/null || true
mcopy -o -s -i "$OUT/disk.img@@1M" ::NV50INFO "$OUT/" 2>/dev/null || true
grep -a 'step: exit\|graphics\|No \|unknown\|wrote\|bytes' "$OUT/e9.log" | sed 's/^/  /' | head -40
exits=$(grep -a 'step: exit' "$OUT/e9.log" | sed 's/.*exit //' | tr -d '\r' | tr '\n' ' ')
echo "selftest: exit codes: $exits(want 0 4 2 0 4)"
ok=1
[ "$exits" = "0 4 2 0 4 " ] || ok=0
python3 -I -m zipfile -t "$OUT/NV50INFO.ZIP" >/dev/null 2>&1 || { echo "selftest: NV50INFO.ZIP does not read back"; ok=0; }
if python3 -I -m zipfile -l "$OUT/NV50INFO.ZIP" | grep -q '\.ROM'; then echo "selftest: an image in NV50INFO.ZIP"; ok=0; fi
[ -s "$OUT/NV50INFO/FIRMWARE/C0000.ROM" ] && [ -s "$OUT/NV50INFO/FIRMWARE/README.TXT" ] ||
  { echo "selftest: no NV50INFO\\FIRMWARE\\C0000.ROM and README.TXT"; ok=0; }
# every screen line at most 79 characters (port 0xE9 gets what the screen gets, after "nv50info: ")
long=$(grep -av 'step: ' "$OUT/e9.log" | tr -d '\r' | sed 's/^nv50info: //' | awk 'length > 79' | wc -l)
[ "$long" = 0 ] || { echo "selftest: $long screen lines longer than 79 characters"; ok=0; }
rm -rf "$OUT/check"
python3 -I "$REPO/tools/cardinfo/check" --tools "$REPO/build" --work "$OUT/check" "$OUT/NV50INFO.ZIP" > "$OUT/check.log" 2>&1 || true
v=$(grep '^verdict:' "$OUT/check.log" || echo "verdict: none")
echo "selftest: check: $v"
[ "$v" = "verdict: out of scope: not an NVIDIA card (vendor 1234)" ] || ok=0
echo "selftest: $([ $ok = 1 ] && echo passed || echo FAILED); output in $OUT"
[ $ok = 1 ]
