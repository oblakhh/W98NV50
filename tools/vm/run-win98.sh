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
# VM_INPUT: how keyboard and mouse reach the guest.
#   tablet (default)  QEMU's USB tablet plus PS/2, for the agent's runs
#                     (vmctl.py keys use the PS/2 keyboard; for hmp mouse_move
#                     and mouse_button run `hmp "mouse_set 2"` first, or they
#                     go to the tablet, which Win98 has no driver for)
#   window            PS/2 only, to use with VM_DISPLAY=gtk and `std`: click
#                     into the window and QEMU grabs keyboard and mouse for the
#                     guest, Ctrl+Alt+G gives them back (Win98 has no driver
#                     for the USB tablet, so the mouse must be the PS/2 one).
#                     Not with the GTS 250 passed through: with -vga none QEMU
#                     has no graphical console, its window shows the parallel
#                     port's text console and keys go there (2026-11-02)
#   evdev             the host's keyboard and mouse go to the guest directly
#                     (QEMU input-linux, VM_KBD/VM_MOUSE in vm.conf); the
#                     keys of VM_GRAB_TOGGLE (vm.conf, default both Shift
#                     keys) switch them between host and guest.
#                     Needs read/write on the two event devices, e.g. once per
#                     host boot: sudo setfacl -m u:$USER:rw "$VM_KBD" "$VM_MOUSE"
# VM_SOUND: sb16 (vm.conf default) adds a Sound Blaster 16 (port 220, IRQ 5,
#   DMA 1/5) and an AdLib OPL2 (388) played through the host's PulseAudio/
#   PipeWire; Win98 finds them with Add New Hardware (not PnP). none: no sound.
# The games disk ($GAMES, make-games.sh) is attached as E: when it exists.
# VM_CD=<iso> puts a CD image in the CD drive (secondary slave, ide1-cd1);
# without it the drive is empty, for `vmctl.py hmp "change ide1-cd1 x.iso"`
# (test tools without a reboot, docs/environment.md).
# The SMB share (-netdev user,smb=) is added only when Samba's smbd is
# installed; QEMU refuses to start with smb= otherwise.
# VM_NETHID (default 1): the owner's nethid board (a microcontroller board that
#   is a USB boot keyboard and mouse driven over WiFi, USB 1209:0001) goes
#   to the guest's UHCI whenever it is plugged into the host: QEMU usb-host
#   by vendor and product, so it comes back after the board re-enumerates
#   (OTA update, reboot). Needs the udev rule of host-setup.sh step 5
#   (group nvlegacy). 0: leave it on the host.
# VM_AGENT_PORT=<host port> forwards 127.0.0.1:<port> on the host to the
# guest's nvagent (TCP 9898, tools/remote/README.md):
#   tools/remote/nvremote.py --host 127.0.0.1 --port <port> ping
# The guest sees the connection come from 10.0.2.2 (QEMU's user network).
. "$(dirname "$0")/vm.conf"
# One VM at a time: a second QEMU fails on the passed-through card, but
# only after it has replaced the monitor socket $MON, which cuts the
# running VM off from vmctl.py (2026-11-02).
if pid=$(pgrep -f "qemu-system.*file=$DISK" | head -1) && [ -n "$pid" ]; then
  echo "run-win98.sh: a VM is already running on $DISK (pid $pid); stop it first" >&2
  exit 1
fi
mkdir -p "$DEPLOY"
SMB=""
if command -v smbd > /dev/null || [ -x /usr/sbin/smbd ]; then SMB=",smb=$DEPLOY"
else echo "run-win98.sh: no smbd, starting without the SMB share (transfer disk only)" >&2; fi
AGENTFWD=""
if [ -n "${VM_AGENT_PORT:-}" ]; then
  case "$VM_AGENT_PORT" in *[!0-9]*) echo "run-win98.sh: VM_AGENT_PORT must be a port number" >&2; exit 1 ;; esac
  AGENTFWD=",hostfwd=tcp:127.0.0.1:$VM_AGENT_PORT-:9898"
fi

case "${VM_INPUT:-tablet}" in
  tablet) INPUT="-usb -device usb-tablet" ;;
  window) INPUT="" ;;
  evdev)
    for d in "$VM_KBD" "$VM_MOUSE"; do
      [ -r "$d" ] && [ -w "$d" ] || { echo "run-win98.sh: no access to $d (sudo setfacl -m u:$USER:rw \"$VM_KBD\" \"$VM_MOUSE\")" >&2; exit 1; }
    done
    INPUT="-object input-linux,id=hostkbd,evdev=$VM_KBD,grab_all=on,repeat=on,grab-toggle=${VM_GRAB_TOGGLE:-shift-shift}
      -object input-linux,id=hostmouse,evdev=$VM_MOUSE" ;;
  *) echo "run-win98.sh: VM_INPUT must be tablet, window or evdev" >&2; exit 1 ;;
esac

case "${VM_NETHID:-1}" in
  1) case "$INPUT" in *-usb*) ;; *) INPUT="-usb $INPUT" ;; esac
     INPUT="$INPUT -device usb-host,vendorid=0x1209,productid=0x0001,id=nethid" ;;
  0) ;;
  *) echo "run-win98.sh: VM_NETHID must be 0 or 1" >&2; exit 1 ;;
esac

case "${VM_SOUND:-none}" in
  sb16) SOUND="-audiodev pa,id=snd0 -device sb16,audiodev=snd0 -device adlib,audiodev=snd0" ;;
  none) SOUND="" ;;
  *) echo "run-win98.sh: VM_SOUND must be sb16 or none" >&2; exit 1 ;;
esac

DISKS=""
[ -f "$GAMES" ] && DISKS="-drive file=$GAMES,format=raw,if=ide,index=2"
if [ -n "${VM_CD:-}" ]; then
  [ -f "$VM_CD" ] || { echo "run-win98.sh: no CD image $VM_CD" >&2; exit 1; }
  # through a link: QEMU's -drive takes no spaces or commas in the name
  ln -sf "$(realpath "$VM_CD")" "$VM_DIR/cd.iso"
  DISKS="$DISKS -drive file=$VM_DIR/cd.iso,format=raw,if=ide,index=3,media=cdrom,readonly=on"
else
  DISKS="$DISKS -drive if=ide,index=3,media=cdrom"
fi

COMMON="-machine pc,accel=kvm -cpu ${VM_CPU:-pentium3} -m $MEM -rtc base=localtime
  -drive file=$DISK,if=ide,index=0
  -drive file=$TRANSFER,format=raw,if=ide,index=1 $DISKS
  -device pcnet,netdev=n0 -netdev user,id=n0$SMB$AGENTFWD
  -serial file:$SERIAL -debugcon file:$DEBUGCON -monitor unix:$MON,server,nowait
  -display ${VM_DISPLAY:-none}
  -gdb tcp::1234
  $INPUT $SOUND"

case "$1" in
  install)
    if [ -n "${3:-}" ]; then
      exec qemu-system-x86_64 $COMMON -vga std -cdrom "$2" \
        -kernel "$3" -append "${INSTALL_APPEND:-tsc=unstable libata.dma=7 noapic acpi=off}"
    fi
    exec qemu-system-x86_64 $COMMON -vga std -cdrom "$2" -boot d ;;
  std)     exec qemu-system-x86_64 $COMMON -vga std ;;
  *)
    [ "${VM_INPUT:-tablet}" = window ] && { echo "run-win98.sh: VM_INPUT=window needs an emulated display (std); with the GTS 250 use VM_INPUT=evdev" >&2; exit 1; }
    DRV=$(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/driver 2>/dev/null)")
    [ "$DRV" = vfio-pci ] || { echo "GPU not bound to vfio-pci (run switch-gpu.sh vfio)" >&2; exit 1; }
    ROMOPT=""; [ -f "$ROM" ] && ROMOPT=",romfile=$ROM"
    # the iGPU must not answer the guest's VGA I/O (igpu-vga.sh); restored on exit
    "$(dirname "$0")/igpu-vga.sh" off
    trap '"$(dirname "$0")/igpu-vga.sh" on' EXIT
    qemu-system-x86_64 $COMMON -vga none \
      -device vfio-pci,host=${GPU_BDF#0000:},x-vga=on$ROMOPT ;;
esac
