#!/bin/sh
# igpu-vga.sh off|on|status - the host iGPU's I/O decode around passthrough VM runs.
#
# The VM's VGA I/O (0x3c0-0x3df) must reach the GTS 250. The Intel iGPU takes
# every VGA I/O access while its PCI I/O decode is on, whatever the bridge VGA
# routing says (i915 display/intel_vga.c), and i915 tells the VGA arbiter it
# decodes nothing legacy, so the arbiter never switches it off. Then the
# card's option ROM reads Intel registers and never finishes (docs/hw/STATUS.md
# 2026-11-01). `off` clears only bit 0 of the iGPU's PCI COMMAND register;
# i915 drives the host display through MMIO and does not need it. `on` sets
# it again (i915 comments that some machines hang at reboot without it).
# Needs the two exact setpci lines in sudoers (tools/vm/host-setup.sh).
. "$(dirname "$0")/vm.conf"
DEV=${IGPU_BDF#0000:}
case "$1" in
  off)    sudo setpci -s "$DEV" COMMAND=0:1 ;;
  on)     sudo setpci -s "$DEV" COMMAND=1:1 ;;
  status) ;;
  *) echo "usage: $0 off|on|status" >&2; exit 2 ;;
esac
cmd=$(setpci -s "$DEV" COMMAND)
echo "iGPU $DEV PCI COMMAND $cmd: I/O decode $( [ $((0x$cmd & 1)) -eq 1 ] && echo on || echo off)"
