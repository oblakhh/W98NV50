#!/bin/sh
# switch-gpu.sh vfio|nouveau - move the GTS 250 between the host driver and VFIO.
. "$(dirname "$0")/vm.conf"
case "$1" in
  vfio)    sudo driverctl set-override   "$GPU_BDF" vfio-pci ;;
  nouveau) # nouveau is not auto-loaded (host-setup.sh); load it first, it
           # leaves the card alone while the vfio-pci override is in place
           sudo modprobe nouveau
           sudo driverctl unset-override "$GPU_BDF" ;;
  *) echo "usage: $0 vfio|nouveau" >&2; exit 2 ;;
esac
sleep 1
echo "$GPU_BDF now bound to: $(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/driver 2>/dev/null)" 2>/dev/null || echo nothing)"
