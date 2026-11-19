#!/bin/sh
# SPDX-License-Identifier: MIT
# vbe-modes.sh OUT - VBE mode list of the GTS 250 (docs/hw/display.md
# "Mode list").
#
# Boots a GRUB (i386-pc) rescue ISO in a throwaway VM with the card passed
# through as primary VGA (x-vga=on): SeaBIOS runs the card's option ROM,
# GRUB's `videoinfo` lists the VBE modes on COM1, then GRUB halts. Needs the
# card on vfio-pci (switch-gpu.sh vfio) and RLIMIT_MEMLOCK above the guest
# RAM (VFIO pins all of it). No disk image is touched.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 OUT" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/vm.conf"
OUT=$1
ISO=$REPO/build/vm/vbe.iso
GUEST_MB=128

DRV=$(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/driver 2>/dev/null)")
[ "$DRV" = vfio-pci ] || [ "${VBE_STD:-}" = 1 ] || { echo "GPU not bound to vfio-pci (run switch-gpu.sh vfio)" >&2; exit 1; }
need_kb=$(( (GUEST_MB + 64) * 1024 ))
lim=$(ulimit -l)
if [ "${VBE_STD:-}" != 1 ] && [ "$lim" != unlimited ] && [ "$lim" -lt "$need_kb" ]; then
    echo "RLIMIT_MEMLOCK is ${lim} KiB, need about ${need_kb} KiB (ulimit -l)" >&2; exit 1
fi

mkdir -p "$(dirname "$ISO")"
grub-mkrescue -d /usr/lib/grub/i386-pc -o "$ISO" "$HERE/vbe-iso" 2> "$ISO.log" || { cat "$ISO.log" >&2; exit 1; }

ROMOPT=""; [ -f "$ROM" ] && [ "${VBE_ROMFILE:-}" != none ] && ROMOPT=",romfile=$ROM"   # VBE_ROMFILE=none: QEMU reads the ROM BAR itself
# VBE_DEV_OPTS / VBE_QEMU_OPTS: debugging hooks, e.g.
#   VBE_DEV_OPTS=,x-no-mmap=on VBE_QEMU_OPTS="-trace vfio_region_* -trace vfio_quirk_nvidia* -D t.log"
VIDEO="-vga none -device vfio-pci,host=${GPU_BDF#0000:},x-vga=on$ROMOPT${VBE_DEV_OPTS:-}"
[ "${VBE_STD:-}" = 1 ] && VIDEO="-vga std"     # self-test on QEMU's own VGA, card untouched
rm -f "$OUT" "$OUT.raw" "$OUT.seabios"
if [ "${VBE_STD:-}" != 1 ]; then
    "$HERE/igpu-vga.sh" off             # else the iGPU answers the VM's VGA I/O (igpu-vga.sh)
    trap '"$HERE/igpu-vga.sh" on' EXIT
fi
# SeaBIOS writes its debug log (option-ROM init, boot progress) to I/O port 0x402.
timeout ${VBE_TIMEOUT:-120} qemu-system-x86_64 -machine pc,accel=kvm -m $GUEST_MB -nodefaults $VIDEO \
    -chardev file,id=seabios,path="$OUT.seabios" -device isa-debugcon,iobase=0x402,chardev=seabios \
    -cdrom "$ISO" -boot d -serial file:"$OUT.raw" -display none -monitor none -no-reboot ${VBE_QEMU_OPTS:-} \
    || echo "qemu exit $? (124 = timeout)" >&2
# GRUB's serial terminal adds CRs and cursor escapes; keep the raw log, clean a copy.
sed -e 's/\x1b\[[0-9;]*[A-Za-z]//g' -e 's/\r//g' "$OUT.raw" > "$OUT"
if grep -q 'nvlegacy: videoinfo end' "$OUT"; then
    echo "wrote $OUT: $(grep -cE '^ *0x[0-9a-f]+ ' "$OUT") mode lines (raw serial log: $OUT.raw)"
else
    echo "no complete mode list in $OUT; SeaBIOS log: $OUT.seabios" >&2; exit 1
fi
