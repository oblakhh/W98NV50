#!/bin/sh
# run-win98.sh [install <iso>] [std] - start the Windows 98 VM.
#   install <iso>  boot the installer on QEMU's standard VGA
#   std            standard VGA (no passthrough), e.g. for VBEMP setup
#   (default)      GTS 250 passed through as primary VGA; run switch-gpu.sh vfio first
. "$(dirname "$0")/vm.conf"
mkdir -p "$DEPLOY"

COMMON="-machine pc,accel=kvm -cpu pentium3 -m $MEM -rtc base=localtime
  -drive file=$DISK,if=ide,index=0
  -drive file=$TRANSFER,format=raw,if=ide,index=1
  -device pcnet,netdev=n0 -netdev user,id=n0,smb=$DEPLOY
  -serial file:$SERIAL -monitor unix:$MON,server,nowait
  -gdb tcp::1234
  -usb -device usb-tablet"

case "$1" in
  install) exec qemu-system-x86_64 $COMMON -vga std -cdrom "$2" -boot d ;;
  std)     exec qemu-system-x86_64 $COMMON -vga std ;;
  *)
    DRV=$(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/driver 2>/dev/null)")
    [ "$DRV" = vfio-pci ] || { echo "GPU not bound to vfio-pci (run switch-gpu.sh vfio)" >&2; exit 1; }
    ROMOPT=""; [ -f "$ROM" ] && ROMOPT=",romfile=$ROM"
    # the iGPU must not answer the guest's VGA I/O (igpu-vga.sh); restored on exit
    "$(dirname "$0")/igpu-vga.sh" off
    trap '"$(dirname "$0")/igpu-vga.sh" on' EXIT
    qemu-system-x86_64 $COMMON -vga none \
      -device vfio-pci,host=${GPU_BDF#0000:},x-vga=on$ROMOPT ;;
esac
