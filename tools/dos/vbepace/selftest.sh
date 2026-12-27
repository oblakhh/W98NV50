#!/bin/sh
# SPDX-License-Identifier: MIT
# selftest.sh - VBEPACE.EXE under FreeDOS in a throwaway QEMU with QEMU's own
# VGA (-vga std: Bochs VBE), as tools/dos/lfbtest/selftest.sh runs LFBTEST. No
# card, no Windows VM: it checks the program (the loop, the 120 Hz timer and
# its way back, the mode search, the pages, the flips, the log), not the
# driver and not the numbers.
#
# AUTOEXEC.BAT runs `VBEPACE 2` (the default phases, 2 s each), `VBEPACE 2 r`
# and `VBEPACE 2 f 1FF` (no such mode: exit 4). Output in build/dos/vbepace/selftest/: e9.log (the
# steps), VBEPACE.LOG (the report), shotNN.ppm (a screendump a second).
# Needs what lfbtest's selftest needs (FreeDOS's kernel and FreeCOM are
# fetched once into build/dos/freedos/). Runs under nice 19 for about 30 s.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
FD=$REPO/build/dos/freedos
OUT=$REPO/build/dos/vbepace/selftest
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
cat > "$OUT/iso/boot/grub/grub.cfg" <<'EOF'
set timeout=0
insmod part_msdos
insmod fat
insmod freedos
set root=(hd0,msdos1)
freedos /KERNEL.SYS
boot
EOF
grub-mkrescue -d /usr/lib/grub/i386-pc -o "$OUT/grub.iso" "$OUT/iso" > "$OUT/grub.log" 2>&1
cp "$FD/x/BIN/KERNL386.SYS" "$OUT/files/KERNEL.SYS"
cp "$FD/x/BIN/COMMAND.COM" "$OUT/files/COMMAND.COM"
printf 'SHELL=C:\\COMMAND.COM C:\\ /E:1024 /P=C:\\AUTOEXEC.BAT\r\n' > "$OUT/files/FDCONFIG.SYS"
printf '@ECHO OFF\r\nC:\r\nCD \\\r\nVBEPACE 2\r\nVBEPACE 2 r\r\nVBEPACE 2 f 1FF\r\n' > "$OUT/files/AUTOEXEC.BAT"
truncate -s 64M "$OUT/disk.img"
echo 'start=2048, type=6, bootable' | sfdisk -q "$OUT/disk.img"
mkfs.fat -F 16 --offset 2048 -h 2048 -g 16/63 -n VBEPACE "$OUT/disk.img" $((64 * 1024 - 1024)) >/dev/null
mcopy -i "$OUT/disk.img@@1M" "$OUT"/files/* "$REPO/build/dos/vbepace/VBEPACE.EXE" ::

ACCEL=tcg; [ -w /dev/kvm ] && ACCEL=kvm
nice -n 19 timeout 60 qemu-system-i386 -machine pc,accel=$ACCEL -smp 1 -m 32 -nodefaults -vga std -display none \
  -drive file="$OUT/disk.img",format=raw,if=ide,index=0 -drive file="$OUT/grub.iso",format=raw,if=ide,index=2,media=cdrom \
  -boot d -debugcon file:"$OUT/e9.log" -monitor unix:"$OUT/mon.sock",server,nowait > "$OUT/qemu.log" 2>&1 &
# a screendump a second for 25 s, then quit
python3 -I - "$OUT" <<'EOF'
import os, socket, sys, time
out = sys.argv[1]
sock = os.path.join(out, "mon.sock")
for _ in range(100):
    if os.path.exists(sock): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(2)
def cmd(c):
    s.sendall((c + "\n").encode()); time.sleep(0.2)
    try: s.recv(65536)
    except OSError: pass
for i in range(25):
    time.sleep(1.0)
    cmd("screendump %s/shot%02d.ppm" % (out, i))
cmd("quit")
EOF
wait
mcopy -o -i "$OUT/disk.img@@1M" ::VBEPACE.LOG "$OUT/VBEPACE.LOG"
cat "$OUT/VBEPACE.LOG"
n=$(grep -c "^flips: [0-9]* in " "$OUT/VBEPACE.LOG" || true)
t=$(grep -c "^timer: [0-9]* ticks of 120 Hz arrived" "$OUT/VBEPACE.LOG" || true)
e=$(grep -c "vbepace: exit 4" "$OUT/VBEPACE.LOG" || true)
w=$(grep -c "^read: written in .* 0 of .*: ok" "$OUT/VBEPACE.LOG" || true)
echo "selftest: $n flip phases and $t timer reports, $e of 1 refused mode, $w of 2 patterns read back right; screendumps in $OUT"
[ "$n" -ge 3 ] && [ "$t" -ge 4 ] && [ "$e" = 1 ] && [ "$w" = 2 ]
