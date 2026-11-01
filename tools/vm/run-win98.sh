#!/bin/sh
# run-win98.sh [install <iso> [kernel]] [std] - start the Windows 98 VM.
#   install <iso>  boot the installer on QEMU's standard VGA
#   install <iso> <kernel>
#                  boot <kernel> directly (QEMU -kernel) with the ISO as CD: for
#                  Win9x QuickInstall, whose El Torito loader divides by zero
#                  under SeaBIOS (STATUS.md 2026-11-01); kernel = /bzImage.cd from
#                  the ISO, arguments as its boot prompt passes them (INSTALL_APPEND)
#   std            standard VGA (no passthrough), e.g. for VBEMP setup
#   (default)      GTS 250 passed through as primary VGA; run switch-gpu.sh vfio first
#
# VM_DISPLAY: QEMU -display backend, default none (the agent drives the VM
# through the monitor socket with tools/vm/vmctl.py: screenshots of the
# emulated VGA, key presses). VM_DISPLAY=gtk opens a window on the desktop.
# The SMB share (-netdev user,smb=) is added only when Samba's smbd is
# installed; QEMU refuses to start with smb= otherwise.
. "$(dirname "$0")/vm.conf"
mkdir -p "$DEPLOY"
SMB=""
if command -v smbd > /dev/null || [ -x /usr/sbin/smbd ]; then SMB=",smb=$DEPLOY"
else echo "run-win98.sh: no smbd, starting without the SMB share (transfer disk only)" >&2; fi

COMMON="-machine pc,accel=kvm -cpu pentium3 -m $MEM -rtc base=localtime
  -drive file=$DISK,if=ide,index=0
  -drive file=$TRANSFER,format=raw,if=ide,index=1
  -device pcnet,netdev=n0 -netdev user,id=n0$SMB
  -serial file:$SERIAL -debugcon file:$DEBUGCON -monitor unix:$MON,server,nowait
  -display ${VM_DISPLAY:-none}
  -gdb tcp::1234
  -usb -device usb-tablet"

case "$1" in
  install)
    if [ -n "${3:-}" ]; then
      exec qemu-system-x86_64 $COMMON -vga std -cdrom "$2" \
        -kernel "$3" -append "${INSTALL_APPEND:-tsc=unstable libata.dma=7 noapic acpi=off}"
    fi
    exec qemu-system-x86_64 $COMMON -vga std -cdrom "$2" -boot d ;;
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
