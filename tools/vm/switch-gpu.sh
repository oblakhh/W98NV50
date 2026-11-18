#!/bin/sh
# SPDX-License-Identifier: MIT
# switch-gpu.sh vfio|nouveau - move the GTS 250 between the host driver and VFIO.
#
# Through /usr/local/sbin/nvlegacy-gpu-bind (installed by host-setup.sh):
# driverctl's unset-override does nothing on the host's kernel 7.0
# (2026-11-07), so the card never reached nouveau that way. The saved boot
# override stays vfio-pci: after a reboot the card is on vfio-pci again.
. "$(dirname "$0")/vm.conf"
case "$1" in
  vfio|nouveau)
    if [ ! -x /usr/local/sbin/nvlegacy-gpu-bind ]; then
      echo "$0: /usr/local/sbin/nvlegacy-gpu-bind missing: run sudo tools/vm/host-setup.sh once" >&2
      exit 1
    fi
    sudo /usr/local/sbin/nvlegacy-gpu-bind "$1" ;;
  *) echo "usage: $0 vfio|nouveau" >&2; exit 2 ;;
esac
sleep 1
echo "$GPU_BDF now bound to: $(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/driver 2>/dev/null)" 2>/dev/null || echo nothing)"
