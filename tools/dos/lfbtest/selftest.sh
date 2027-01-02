#!/bin/sh
# SPDX-License-Identifier: MIT
# selftest.sh - LFBTEST.EXE under FreeDOS in a throwaway QEMU with QEMU's own
# VGA (-vga std: Bochs VBE, linear framebuffer at its PCI BAR). No card, no
# Windows VM, no disk image of ours: it checks the program (DPMI, VBE mode
# search, 4F02h with bit 14, DPMI 0800h, drawing, mode 3 again, the log),
# not the driver.
#
# FreeDOS 1.3's kernel and FreeCOM come from ibiblio once and are kept in
# build/dos/freedos/; GRUB (i386-pc, its `freedos` loader) boots the kernel
# from a FAT16 disk holding LFBTEST.EXE (DOS/32A bound in) and an AUTOEXEC.BAT
# that runs `LFBTEST 4`, `LFBTEST 4 101`, `LFBTEST 4 111` and `LFBTEST 2 1FF`
# (no such mode: exit 4). Output in build/dos/lfbtest/selftest/: e9.log (the steps),
# LFBTEST.LOG (the answers), shotNN.ppm (a screendump a second).
# Needs qemu-system-i386, grub-mkrescue, xorriso, sfdisk, mkfs.fat, mtools,
# curl, unzip, python3. Runs under nice 19 for about 30 s.
set -eu
cd "$(dirname "$0")"
REPO=$(cd ../../.. && pwd)
FD=$REPO/build/dos/freedos
OUT=$REPO/build/dos/lfbtest/selftest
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
printf '@ECHO OFF\r\nC:\r\nCD \\\r\nLFBTEST 4\r\nLFBTEST 4 101\r\nLFBTEST 4 111\r\nLFBTEST 2 1FF\r\n' > "$OUT/files/AUTOEXEC.BAT"
truncate -s 64M "$OUT/disk.img"
echo 'start=2048, type=6, bootable' | sfdisk -q "$OUT/disk.img"
mkfs.fat -F 16 --offset 2048 -h 2048 -g 16/63 -n LFBTEST "$OUT/disk.img" $((64 * 1024 - 1024)) >/dev/null
mcopy -i "$OUT/disk.img@@1M" "$OUT"/files/* "$REPO/build/dos/lfbtest/LFBTEST.EXE" ::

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
mcopy -o -i "$OUT/disk.img@@1M" ::LFBTEST.LOG "$OUT/LFBTEST.LOG"
cat "$OUT/LFBTEST.LOG"
n=$(grep -c "read back: 0 of 307200 pixels differ" "$OUT/LFBTEST.LOG" || true)
e=$(grep -c "lfbtest: exit 4" "$OUT/LFBTEST.LOG" || true)
echo "selftest: $n of 3 modes drawn and read back, $e of 1 refused mode; screendumps in $OUT"
[ "$n" = 3 ] && [ "$e" = 1 ]
