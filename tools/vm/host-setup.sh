#!/bin/sh
# SPDX-License-Identifier: MIT
# host-setup.sh - root-side host setup for the GTS 250 work (idempotent).
#
#   sudo tools/vm/host-setup.sh      then reboot (or at least log in again)
#
# 1. The card boots cold on vfio-pci: nouveau is not auto-loaded (modprobe.d
#    blacklist; also left out of the initramfs). `modprobe nouveau` still
#    works and tools/vm/switch-gpu.sh nouveau does that before handing the
#    card over. (Chosen 2026-11-01 while chasing the option-ROM failure in the
#    VM; that turned out to be the iGPU's VGA I/O decode, not a warm card, but
#    a host that never touches the card unless asked is still the default.)
# 2. driverctl's boot hook actually runs: Ubuntu 26.04's driverctl
#    0.115-2build1 installs its udev rule and unit at / (/rules.d,
#    /driverctl@.service), where neither udev nor systemd looks. Copies go to
#    /etc, which the package does not own. The saved override
#    (/etc/driverctl.d/pci-0000:01:00.0 = vfio-pci) then binds the card.
# 3. /dev/vfio/<group> belongs to group nvlegacy (systemd-udevd deprecates
#    OWNER= for non-system users); the user is added to it.
# 4. sudoers: the two driverctl switches, `modprobe nouveau`, nvapeek, the
#    two setpci lines of tools/vm/igpu-vga.sh (iGPU I/O decode off/on
#    around VM runs), nvlegacy-gpu-bind nouveau|vfio (installed here
#    root-owned to /usr/local/sbin: the sysfs switch switch-gpu.sh uses,
#    since driverctl unset-override does nothing on kernel 7.0), and
#    nvlegacy-igpu-vgamem off|on|status (likewise: the iGPU's VGA memory
#    decode, cleared at every VM start, docs/environment.md 5.7).
# 5. The external USB keyboard and mouse (USB 1209:0001, pid.codes' test id) belongs to group
#    nvlegacy, so QEMU (run-win98.sh VM_NETHID) can pass it to the guest.
# 6. GNOME's mutter ignores the card's DRM device (udev tag
#    mutter-device-ignore), so a switch back from nouveau to vfio-pci does
#    not wait for the session to let go (docs/environment.md 4.2).
set -eu
[ "$(id -u)" = 0 ] || { echo "$0: run as root" >&2; exit 1; }
REPO=$(cd "$(dirname "$0")/../.." && pwd)
. "$REPO/tools/vm/vm.conf"
[ -n "${SUDO_USER:-}" ] || { echo "$0: run through sudo from the user's account (it is added to group nvlegacy)" >&2; exit 1; }
U=$SUDO_USER
GROUP_NR=$(basename "$(readlink /sys/bus/pci/devices/$GPU_BDF/iommu_group)")

echo "== 1. nouveau: no autoload, not in the initramfs"
printf '# nvlegacy: the host leaves the GTS 250 alone at boot (tools/vm/host-setup.sh).\n# Load on demand with `modprobe nouveau` (tools/vm/switch-gpu.sh nouveau).\nblacklist nouveau\n' \
    > /etc/modprobe.d/nvlegacy-nouveau.conf
printf '# nvlegacy: keep nouveau out of the initramfs (tools/vm/host-setup.sh)\nomit_drivers+=" nouveau "\n' \
    > /etc/dracut.conf.d/nvlegacy-nouveau.conf
update-initramfs -u
if lsinitrd "/boot/initrd.img-$(uname -r)" | grep -q 'nouveau\.ko'; then
    echo "WARNING: nouveau.ko is still in the initramfs" >&2
else
    echo "initramfs: no nouveau.ko"
fi

echo "== 2. driverctl boot hook into /etc (package puts it at /)"
if [ -f /rules.d/05-driverctl.rules ] && [ -f /driverctl@.service ]; then
    install -m 644 /rules.d/05-driverctl.rules /etc/udev/rules.d/05-driverctl.rules
    install -m 644 /driverctl@.service /etc/systemd/system/driverctl@.service
else
    echo "driverctl files not at / any more (package fixed?): check dpkg -L driverctl" >&2
fi
systemctl daemon-reload
if [ -f /etc/driverctl.d/pci-$GPU_BDF ]; then
    echo "saved override for $GPU_BDF: $(cat /etc/driverctl.d/pci-$GPU_BDF)"
else
    echo "WARNING: no saved override; run once: driverctl set-override $GPU_BDF vfio-pci" >&2
fi

echo "== 3. /dev/vfio/$GROUP_NR to group nvlegacy"
getent group nvlegacy > /dev/null || groupadd --system nvlegacy
usermod -aG nvlegacy "$U"
echo "SUBSYSTEM==\"vfio\", KERNEL==\"$GROUP_NR\", GROUP=\"nvlegacy\", MODE=\"0660\"" \
    > /etc/udev/rules.d/62-nvlegacy-vfio.rules
udevadm control --reload

echo "== 4. sudoers (and the bind helper)"
install -o root -g root -m 755 "$REPO/tools/vm/nvlegacy-gpu-bind" /usr/local/sbin/nvlegacy-gpu-bind
install -o root -g root -m 755 "$REPO/tools/vm/nvlegacy-igpu-vgamem" /usr/local/sbin/nvlegacy-igpu-vgamem
# sudoers wants ':' escaped inside command arguments
IGE=$(echo "${IGPU_BDF#0000:}" | sed 's/:/\\:/g')
cat > /etc/sudoers.d/nvlegacy.tmp <<EOF
# nvlegacy: move the GTS 250 between nouveau and vfio-pci; read its registers;
# switch the host iGPU's VGA I/O and memory decode off/on around VM runs (igpu-vga.sh).
$U ALL=(root) NOPASSWD: /usr/sbin/driverctl set-override 0000\\:01\\:00.0 vfio-pci, \\
                        /usr/sbin/driverctl unset-override 0000\\:01\\:00.0, \\
                        /usr/sbin/modprobe nouveau, \\
                        /usr/local/sbin/nvapeek, \\
                        /usr/local/sbin/nvlegacy-gpu-bind nouveau, \\
                        /usr/local/sbin/nvlegacy-gpu-bind vfio, \\
                        /usr/local/sbin/nvlegacy-igpu-vgamem off, \\
                        /usr/local/sbin/nvlegacy-igpu-vgamem on, \\
                        /usr/local/sbin/nvlegacy-igpu-vgamem status, \\
                        /usr/bin/setpci -s $IGE COMMAND=0\\:1, \\
                        /usr/bin/setpci -s $IGE COMMAND=1\\:1
EOF
chmod 440 /etc/sudoers.d/nvlegacy.tmp
visudo -cf /etc/sudoers.d/nvlegacy.tmp
mv /etc/sudoers.d/nvlegacy.tmp /etc/sudoers.d/nvlegacy

echo "== 5. external USB keyboard and mouse (USB 1209:0001) to group nvlegacy"
echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="1209", ATTR{idProduct}=="0001", GROUP="nvlegacy", MODE="0660"' \
    > /etc/udev/rules.d/63-nvlegacy-nethid.rules
udevadm control --reload
udevadm trigger --subsystem-match=usb --attr-match=idVendor=1209

echo "== 6. mutter leaves the card's DRM device alone"
echo "SUBSYSTEM==\"drm\", KERNELS==\"$GPU_BDF\", TAG+=\"mutter-device-ignore\"" \
    > /etc/udev/rules.d/61-nvlegacy-gpu.rules
udevadm control --reload
udevadm trigger --subsystem-match=drm

echo "== done. Log in again (or reboot) for the nvlegacy group; the card comes up on vfio-pci at boot."
