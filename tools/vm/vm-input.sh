#!/bin/sh
# SPDX-License-Identifier: MIT
# vm-input.sh attach|detach - hand the host's keyboard and mouse to the
# running Win98 VM (QEMU input-linux, the devices VM_KBD/VM_MOUSE in
# vm.conf), or take them back. While attached, both Shift keys together
# switch the keyboard and mouse between the VM and the host
# (VM_GRAB_TOGGLE). Each new QEMU instance needs a fresh attach.
#
# The evdev devices must be readable by you: if attach reports
# "Permission denied", run once (per host boot or after the device was
# re-plugged)  sudo setfacl -m u:$USER:rw <device>  for the device it names.
set -eu
cd "$(dirname "$0")/../.."
. tools/vm/vm.conf
V="python3 tools/vm/vmctl.py"

pgrep -f "qemu-system.*file=$DISK" >/dev/null || { echo "vm-input: the VM is not running" >&2; exit 1; }

case "${1:-attach}" in
attach)
    for d in "$VM_KBD" "$VM_MOUSE"; do
        r=$(readlink -f "$d" 2>/dev/null || true)
        if [ -z "$r" ] || [ ! -e "$r" ]; then
            echo "vm-input: $d not found (unplugged?)" >&2; exit 1
        fi
        if [ ! -r "$r" ] || [ ! -w "$r" ]; then
            echo "vm-input: no access to $r ($d); run:  sudo setfacl -m u:$(id -un):rw $r" >&2; exit 1
        fi
    done
    $V hmp "object_del hostkbd" >/dev/null 2>&1 || true
    $V hmp "object_del hostmouse" >/dev/null 2>&1 || true
    $V hmp "object_add input-linux,id=hostkbd,evdev=$VM_KBD,grab_all=on,repeat=on,grab-toggle=${VM_GRAB_TOGGLE:-shift-shift}"
    $V hmp "object_add input-linux,id=hostmouse,evdev=$VM_MOUSE"
    $V hmp "mouse_set 2" >/dev/null
    echo "vm-input: keyboard and mouse go to the VM; both Shift keys switch back and forth"
    ;;
detach)
    $V hmp "object_del hostkbd" >/dev/null 2>&1 || true
    $V hmp "object_del hostmouse" >/dev/null 2>&1 || true
    echo "vm-input: keyboard and mouse are the host's again"
    ;;
*)
    echo "usage: $0 attach|detach" >&2; exit 2 ;;
esac
