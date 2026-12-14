#!/bin/sh
# SPDX-License-Identifier: MIT
# igpu-vga.sh off|on|status - the host iGPU's I/O decode around passthrough VM runs.
#
# The VM's VGA I/O (0x3c0-0x3df) must reach the GTS 250. The Intel iGPU takes
# every VGA I/O access while its PCI I/O decode is on, whatever the bridge VGA
# routing says (i915 display/intel_vga.c), and i915 tells the VGA arbiter it
# decodes nothing legacy, so the arbiter never switches it off. Then the
# card's option ROM reads Intel registers and never finishes (docs/history/hardware-2026-12-13.md
# 2026-11-01). `off` clears only bit 0 of the iGPU's PCI COMMAND register;
# i915 drives the host display through MMIO and does not need it. `on` sets
# it again (i915 comments that some machines hang at reboot without it).
# Needs the two exact setpci lines in sudoers (tools/vm/host-setup.sh).
#
# igpu-vga.sh vgamem-off|vgamem-on - the iGPU's VGA memory decode.
#
# The guest's legacy VGA memory (0xA0000-0xBFFFF) must reach the GTS 250
# too. With the host firmware on "Init Display First: IGP" the iGPU is the
# boot VGA and keeps its VGA memory decode on: Miscellaneous Output bit 1
# (RAM enable) set, read 0x23 at 0x3CC, and GR06 = 0x05 (memory map 01:
# 0xA0000-0xAFFFF). It then claims that range whatever the bridge's VGA
# routing says, and i915 tells the VGA arbiter it decodes nothing. The
# guest's font loads (plane 2 through 0xA000), mode 13h and whatever the
# card's VBIOS keeps at 0xA000 during its POST end in the iGPU; 0xB8000
# still reaches the card. Seen as text modes made of sparse dots, no
# Windows 98 boot logo, and a VBIOS that crashes (2026-11-14,
# docs/environment.md 5.7). vgamem-off clears that bit, vgamem-on sets it.
# Nothing on the host uses the iGPU's VGA memory (i915 drives it through
# MMIO); the bit stays as written until the host reboots.
#
# The write is a port write the user cannot do. With the root helper
# w98nv50-igpu-vgamem installed (host-setup.sh step 4) it goes through that;
# otherwise through a QEMU
# that holds the GTS 250 (x-vga): with the iGPU's I/O decode on for a
# moment the monitor's port commands (i, o) land in the iGPU. So these two
# verbs need a VM whose guest is stopped (QEMU -S, or `hmp stop`):
# run-win98.sh calls vgamem-off before the guest's first instruction.
. "$(dirname "$0")/vm.conf"
DEV=${IGPU_BDF#0000:}
hmp() { python3 "$(dirname "$0")/vmctl.py" --sock "$MON" hmp "$1"; }
vgamem() {      # $1: 0 = off, 1 = on
  # The root helper (host-setup.sh step 4) writes the register directly,
  # with or without a VM; the route through QEMU below is the fallback.
  H=/usr/local/sbin/w98nv50-igpu-vgamem
  if [ -x "$H" ] && sudo -n "$H" "$( [ "$1" = 0 ] && echo off || echo on)"; then return 0; fi
  [ -S "$MON" ] || { echo "igpu-vga.sh: no QEMU monitor at $MON (the verb needs a VM stopped at its start)" >&2; exit 1; }
  hmp "info status" | grep -q paused || { echo "igpu-vga.sh: the guest runs; stop it first (hmp stop)" >&2; exit 1; }
  # QEMU maps the card's VGA ports only while the guest's copy of its PCI
  # COMMAND has I/O space on, and before the guest's BIOS has run it is
  # off (the monitor then reads 0xff): set it through the guest's
  # configuration ports for the moment, and put it back.
  cfg=$(hmp "info pci" | awk '/Bus +[0-9]+, device +[0-9]+, function +[0-9]+:/ { b = $2 + 0; d = $4 + 0; f = $6 + 0 }
                              /VGA controller/ { printf "0x%08x", 2147483648 + b * 65536 + d * 2048 + f * 256 + 4; exit }')
  cmd=""
  if [ -n "$cfg" ]; then
    hmp "o /w 0xcf8 $cfg"
    cmd=$(hmp "i /h 0xcfc" | sed -n 's/.*= *\(0x[0-9a-fA-F]*\).*/\1/p')
    if [ -n "$cmd" ] && [ $(( cmd & 1 )) -eq 0 ]; then hmp "o /h 0xcfc $(printf '0x%04x' $(( cmd | 1 )))"; else cmd=""; fi
  fi
  sudo setpci -s "$DEV" COMMAND=1:1
  msr=$(hmp "i /b 0x3cc" | sed -n 's/.*= *\(0x[0-9a-fA-F]*\).*/\1/p')
  case "$msr" in
    ""|0xff|0xFF) echo "igpu-vga.sh: the iGPU's Miscellaneous Output register reads '$msr': nothing written" >&2 ;;
    *)
      if [ "$1" = 0 ]; then new=$(( msr & ~2 )); else new=$(( msr | 2 )); fi
      [ $new -eq $(( msr )) ] || hmp "o /b 0x3c2 $(printf '0x%02x' $new)"
      echo "iGPU $DEV VGA Miscellaneous Output $msr -> $(hmp "i /b 0x3cc" | sed -n 's/.*= *\(0x[0-9a-fA-F]*\).*/\1/p'): VGA memory decode $( [ "$1" = 0 ] && echo off || echo on)" ;;
  esac
  sudo setpci -s "$DEV" COMMAND=0:1
  if [ -n "$cmd" ]; then hmp "o /w 0xcf8 $cfg"; hmp "o /h 0xcfc $cmd"; fi
}
case "$1" in
  off)    sudo setpci -s "$DEV" COMMAND=0:1 ;;
  on)     sudo setpci -s "$DEV" COMMAND=1:1 ;;
  vgamem-off) vgamem 0 ;;
  vgamem-on)  vgamem 1 ;;
  status) ;;
  *) echo "usage: $0 off|on|vgamem-off|vgamem-on|status" >&2; exit 2 ;;
esac
cmd=$(setpci -s "$DEV" COMMAND)
echo "iGPU $DEV PCI COMMAND $cmd: I/O decode $( [ $((0x$cmd & 1)) -eq 1 ] && echo on || echo off)"
