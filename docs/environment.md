# Development environment

Here is how you set up the machines the driver is developed and tested
on: a Linux host with the GeForce GTS 250 moving between nouveau and
vfio-pci, the Windows 98 SE virtual machine the card is passed through
to, the ways of seeing and driving that guest, and optionally a
bare-metal test PC. Each part says what you need, how you set it up on
your own machines and how you check it. The project's own machines,
their settings and quirks are in
[reference-setup.md](reference-setup.md). How you build is in
[build.md](build.md), the test procedures in [testing.md](testing.md),
and the scripts and programs in [tools.md](tools.md).

Paths, addresses and devices come from `tools/vm/vm.conf`, which every VM
script sources. Edit it for your machine. The VM's files live in
`$VM_DIR` (default `~/win98`), and the sections below name them by their
vm.conf variables. A date in parentheses is evidence: the day a fact was
measured, with the card or machine it was measured on where that matters.

## Checklist for a new setup

Work through it in order. Each line names the section with the
procedure.

| Step | Check | Section |
| --- | --- | --- |
| VT-d on, Secure Boot off, the host display on its own graphics | `mokutil --sb-state` disabled, `cat /sys/kernel/security/lockdown` shows `[none]` | 2, 3.1 |
| IOMMU on | `dmesg \| grep -i dmar` reports DMAR enabled. Passthrough runs without DMAR faults | 3.2 |
| The card alone in its IOMMU group | only the card (and its root port) under `/sys/kernel/iommu_groups/<n>/devices` | 3.2 |
| Packages, Open Watcom, MinGW (win32 thread model) | `make`, `make test` and `make win98` pass ([build.md](build.md)) | 3.3, 3.4 |
| vfio-pci at boot, the `w98nv50` group, sudoers | `build/nv50tool info` runs as the user and exits 0 | 4.1 |
| The card switches between nouveau and vfio-pci without a reboot | `tools/vm/switch-gpu.sh nouveau`, then `vfio` | 4.3 |
| Register reads under nouveau | `sudo /usr/local/sbin/nvapeek 0` prints BOOT0 (`092a80a2` on a GTS 250) | 3.5, 4.6 |
| Card tests | `make hw-test` ends with "hw tests passed" ([testing.md](testing.md) 2) | 4.5 |
| The guest installed, the card passed through | Windows 98 boots to the desktop on the card, and `$SERIAL` receives the VxD's lines with COM1 disabled in the guest | 5.3, 5.6, 5.9 |
| The option ROM file | `$ROM` is the installed card's dump | 5.8 |
| Offline snapshots | `qemu-img snapshot -l "$DISK"` lists them, and one restores a clean install | 5.5 |
| The dev loop | `make win98 && tools/vm/cycle.sh` brings the guest up on the new build | 5.10 |
| Optional: a capture device | `tools/vm/capshot.py out.png` grabs a frame of the card's output | 5.14 |
| Optional: rcagent in the guest | `tools/remote/rcremote.py --host 127.0.0.1 --port 9898 ping` answers | 5.17 |
| Optional: a bare-metal PC | the kit installs and `NVLOG` writes a log there | 6 |
| Optional: reference dumps under nouveau | `tools/linux/nouveau-dump.sh` writes a dump that diffs against `nv50tool dump` | 4.6 |

## 1. What a setup needs

| Part | Requirement | Why |
| --- | --- | --- |
| Linux host | an x86-64 PC with VT-d on CPU and chipset, a free PCIe x16 slot, its own display on integrated graphics or a second graphics card, 8 GB of RAM or more, 60 GB or more free for VM images | `nv50tool` runs against the card over VFIO, and the Windows 98 VM gets the card passed through |
| The card | a GeForce GTS 250 (G92b, PCI `10de:0615`). The INF names only that id | the driver's only target. Two MSI boards are documented in `docs/hw/card.md` "Board variants" |
| IOMMU grouping | the card alone in its IOMMU group (with its root port only) | vfio-pci takes the whole group |
| A screen on the card | a monitor on one of the card's ports, or a capture device that answers DDC | the VBIOS chooses its outputs and modes from the EDID at POST |
| Optional: a capture device | a USB HDMI capture device that presents an EDID, on a DVI-I port through a DVI-to-HDMI cable | frames of the card's digital output on the host (5.14) |
| Optional: an analog monitor | through a DVI-I-to-VGA adapter | the DAC path, and with a webcam aimed at it, photos and timing videos |
| Optional: an external USB keyboard and mouse the host drives | USB id 1209:0001 (pid.codes' test id), a device outside this repository | input that enters the guest where hardware input does (5.13) |
| Optional: a bare-metal test PC | PCIe x16, a CPU with SSE2, Windows 98 SE on its own disk | the driver on real hardware (section 6) |
| Optional: RCAGENT | a clone of the RCAGENT repository, built | remote control of the guest or the PC (5.17) |

**Ports.** The GTS 250 has two DVI-I connectors. Port 1 is connector 0
(DCB entries 0/1, I2C 0), port 2 connector 1 (DCB entries 2/3, I2C 1)
(`docs/hw/display.md`). Each carries a TMDS and a DAC output. Note which
screen sits on which port: the logs name ports, and the primary screen
is port 1's when both have one.

The host display stays on the host's own graphics. The GTS 250 belongs
to vfio-pci (or, for reference work, to nouveau), not to the host's
desktop: a desktop session that holds the card blocks its switch back
to vfio-pci (4.2).

## 2. Host firmware

This guide and the scripts are written for, and tried on, an Intel host
(VT-d, `intel_iommu=on`) whose own display runs on the CPU's integrated
graphics. An AMD host (AMD-Vi, `amd_iommu=on`) or a host whose display is
a second discrete card should work the same way in principle, but has not
been tried: the iGPU-specific steps (`IGPU_BDF`, its VGA decode switch)
then do not apply, but the host's display card still has to leave the
legacy VGA range alone when the VM starts (5.7 shows what happens when
it does not).

- Intel Virtualization Technology on, VT-d on (update the BIOS if VT-d
  is missing). Boot the host in UEFI mode. The guest's BIOS is QEMU's
  SeaBIOS.
- Secure Boot **off** (section 3.1).
- **Internal graphics enabled** (with iGPU multi-monitor where the board
  has the option), so the host display stays on the integrated graphics
  whatever the firmware initialises first. With the iGPU first the
  host's boot VGA is the iGPU: `boot_vga` reads 1 on the iGPU and 0 on
  the card.
- **Init Display First** decides whether the host firmware POSTs the
  GTS 250:
  - **IGP (the iGPU) first**, the recommended setting: the UEFI firmware
    does not POST the card (its ROM has only a legacy x86 image), and the
    card stays cold until the VM's option ROM POSTs it. After a host boot
    in which nothing loaded a driver for the card, VRAM size reads 0
    (0x10020c = 0), PTIMER reads 0 and stands still, PMC_ENABLE reads
    `40030000`, PFB 0x100200-0x10020c read 0, and `nv50tool info` still
    exits 0 (card A 2026-11-01, card B 2026-11-14). The VM then boots to
    a clean picture. The pitfall: the iGPU, as the boot VGA, keeps its
    VGA memory decode on and takes the guest's accesses to
    0xA0000-0xAFFFF, and `run-win98.sh` switches that decode off at every
    start (5.7). Before that, after a cold boot (power off), card A's
    output was a garbled dither pattern from the VM's POST on, on the
    capture device and on a monitor (DVI and VGA), and PEG first gave a
    picture again (2026-11-06). The iGPU's memory decode is the likely
    cause (found with card B after a warm boot, 2026-11-14). IGP first
    with the decode switched off is not retested after a power-off
    (docs/open-points.md). A VBE mode list taken in that garbled state
    (18 modes, 2026-11-04) is not the card's normal answer.
  - **PEG first**: the firmware's CSM runs the card's legacy ROM at every
    host boot, a full POST: PMC_ENABLE `c0110111`, VRAM and PTIMER live
    (card B, 2026-11-14). The host's POST and BIOS screens then appear on
    the card. The iGPU is not the boot VGA, so its VGA memory decode does
    not interfere.

## 3. Host operating system

The project uses Ubuntu 26.04 LTS with the default GNOME desktop: a
current nouveau, QEMU in the repositories, the
`gcc-mingw-w64-i686-win32` cross compiler that toolchain.md measured,
`driverctl`, and an LTS base. Other distributions work with the same
packages under their names. The scripts assume `update-initramfs`,
dracut's configuration directory and GNOME's mutter (4.1, 4.2). The user
needs `sudo` for the one-off setup steps (3.5). The versions measured on
the reference host are in [reference-setup.md](reference-setup.md).

### 3.1 Secure Boot off

With Secure Boot on, Ubuntu locks the kernel down, and lockdown refuses
both mmiotrace and the register reads of envytools' `nva` tools (they
mmap `/sys/bus/pci/.../resource0`). Both are needed for the reference
dumps and traces (rule 5). Check:

    mokutil --sb-state                     # SecureBoot disabled
    cat /sys/kernel/security/lockdown      # [none]

### 3.2 Kernel arguments and the IOMMU

    sudo sed -i 's/^GRUB_CMDLINE_LINUX_DEFAULT="\(.*\)"/GRUB_CMDLINE_LINUX_DEFAULT="\1 intel_iommu=on iommu=pt vfio-pci.disable_idle_d3=1"/' /etc/default/grub
    sudo update-grub                       # or add the three arguments to that line by hand
    sudo reboot
    cat /proc/cmdline                      # the three arguments are there
    sudo dmesg | grep -i dmar              # DMAR: IOMMU enabled
    lspci -nn | grep -i nvidia             # the card's address, e.g. 01:00.0 ... [10de:0615]
    ls /sys/bus/pci/devices/$GPU_BDF/iommu_group/devices   # the card (and its root port) only

Put the card's address into `GPU_BDF` in vm.conf (with the `0000:`
domain), and the iGPU's into `IGPU_BDF`.

`vfio-pci.disable_idle_d3=1` keeps vfio-pci from putting the idle card
into D3hot: a precaution against losing the POST state, not a measured
need.

### 3.3 Packages

    # build tools and Linux-side work
    sudo apt install build-essential clang cmake ninja-build git gdb \
      python3 python3-pil python3-pytest pciutils libpciaccess-dev \
      libxml2-dev flex bison zlib1g-dev pkg-config

    # virtualisation (plain QEMU, no libvirt: the VM is a script in tools/vm/)
    sudo apt install qemu-system-x86 qemu-utils seabios socat picocom
    sudo usermod -aG kvm $USER

    # Windows 32-bit cross compiler: the win32 thread model (build.md)
    sudo apt install gcc-mingw-w64-i686-win32
    i686-w64-mingw32-gcc --version | head -1    # ends in "-win32"

    # moving files into the Windows 98 disks
    sudo apt install mtools dosfstools libguestfs-tools

    # GRUB rescue ISO for the VBE mode list (tools/vm/vbe-modes.sh), ISOs for the guest
    sudo apt install xorriso grub-pc-bin grub-common

    # a capture device and a webcam
    sudo apt install ffmpeg v4l-utils

    # card switching
    sudo apt install driverctl

libguestfs cannot read Ubuntu's root-only `/boot/vmlinuz`, so the VM
scripts use `qemu-img convert` plus mtools instead (toolchain.md). Samba
(`smbd`) matters only for the SMB share (5.17).

### 3.4 Open Watcom, envytools, reference sources

Open Watcom 2, the current snapshot of the open-watcom-v2 GitHub
release (the snapshots toolchain.md measured are listed there):

    sudo mkdir -p /opt/watcom
    curl -L https://github.com/open-watcom/open-watcom-v2/releases/download/Current-build/ow-snapshot.tar.xz \
      | sudo tar xJ -C /opt/watcom

The makefiles and `watcom_check.py` find it at `/opt/watcom` (or
`$WATCOM`) and set the environment themselves. For running `wcc` by hand,
export `WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH
INCLUDE=/opt/watcom/h` (build.md).

The reference clones and the envytools build: build.md "Reference sources
and pins". envytools provides `nva` (`nvapeek`, register reads, which needs
lockdown off), `nvbios`, `envydis`/`envyas` and `demmio`.

Not in the repository and not committed: the Windows 98 DDK and the
DirectX 8 DDK (reading material), the card's VBIOS image (5.8), traces
and captures (5.20).

### 3.5 Root access

One-off `sudo` commands (the kernel arguments, packages, `host-setup.sh`)
run by hand. Everything recurring goes through exact-match sudoers rules
that `sudo tools/vm/host-setup.sh` installs in `/etc/sudoers.d/w98nv50`
(checked with `visudo -cf` first):

- `driverctl set-override <card> vfio-pci` and `driverctl
  unset-override <card>`,
- `modprobe nouveau`,
- `/usr/local/sbin/nvapeek` (a root-owned copy of envytools' `nvapeek`,
  installed by hand, e.g. `sudo install -m 755
  ref/envytools/build/nva/nvapeek /usr/local/sbin/`, since host-setup.sh only
  allows it),
- `/usr/local/sbin/w98nv50-gpu-bind nouveau` and `... vfio` (the bind
  helper, installed root-owned by host-setup.sh),
- `/usr/local/sbin/w98nv50-igpu-vgamem off|on|status` (the iGPU's VGA
  memory decode, 5.7, installed the same way),
- the two `setpci -s $IGPU_BDF COMMAND=0:1` / `COMMAND=1:1` lines of
  `tools/vm/igpu-vga.sh`.

**On a host whose addresses differ from the reference host's:** the two
root helpers fix their address in the file (`BDF=` in
`tools/vm/w98nv50-gpu-bind`, `DEV=` in `tools/vm/w98nv50-igpu-vgamem`.
By design, the address is not taken from the caller), and
`host-setup.sh` writes the card's address into the two driverctl
sudoers lines literally. Edit these three places to `$GPU_BDF` and
`$IGPU_BDF` before running host-setup.sh. Everything else takes vm.conf.

`nv50tool` itself needs no root once the user is in the `w98nv50` group
(4.1). The evdev input devices need `setfacl` once per host boot (5.13).

## 4. The card on the host: vfio-pci and nouveau

The host display stays on the host's own graphics. The GTS 250 is
either on vfio-pci (`nv50tool`, `shader-gpu`, `gl-gpu`, the VM) or on
nouveau (reference dumps and traces). It boots on vfio-pci.

### 4.1 Setup, once

    sudo driverctl set-override $GPU_BDF vfio-pci   # saves /etc/driverctl.d/pci-<card> and binds the card
    sudo tools/vm/host-setup.sh                     # then reboot, or at least log in again

`host-setup.sh` is idempotent, needs `sudo` from the user's account (it
refuses without `SUDO_USER`) and does six things:

1. **nouveau is not auto-loaded**: a modprobe blacklist
   (`/etc/modprobe.d/w98nv50-nouveau.conf`) and `omit_drivers+=" nouveau
   "` for the initramfs (`/etc/dracut.conf.d/w98nv50-nouveau.conf`), then
   `update-initramfs -u` and a check that `nouveau.ko` is gone from it.
   `modprobe nouveau` still works on demand. A warm card is fine for the
   VM. A host that leaves the card alone unless asked is the default.
2. **driverctl's boot hook runs.** Ubuntu 26.04's driverctl 0.115-2build1
   installs its udev rule and systemd unit at `/` (`/rules.d/05-driverctl.rules`,
   `/driverctl@.service`, `/vfio_name`, listed by `dpkg -L driverctl`) instead of
   under `/usr/lib`, where neither udev nor systemd looks, so a saved
   override is not applied at boot and nouveau binds the card again
   (2026-11-01). host-setup.sh copies both to `/etc`. Even a working hook
   runs from the udev event after module autoload, so it cannot keep
   nouveau from touching the card first: hence step 1. (The upstream
   report is written up in `issues/`.)
3. **`/dev/vfio/<group>` belongs to group `w98nv50`** (mode 0660,
   `/etc/udev/rules.d/62-w98nv50-vfio.rules`), and the user is added to
   the group. systemd-udevd warns that device ownership by a non-system
   user (`OWNER=`) is deprecated, hence a group. `nv50tool info` then runs
   as the user (2026-11-01). The Linux tools also need a `RLIMIT_MEMLOCK`
   large enough for their pinned pages (`ulimit -l`): when it is too
   small, `VFIO_IOMMU_MAP_DMA` fails with ENOMEM and the core logs
   `pinned: MAP_DMA: ... (RLIMIT_MEMLOCK?)` (`core/os/linux_vfio.c`).
4. **sudoers and the two root helpers** (3.5).
5. **The external USB keyboard and mouse** (USB 1209:0001) belongs to
   group `w98nv50` (`63-w98nv50-nethid.rules`), so QEMU can pass it to
   the guest (5.13).
6. **GNOME's mutter leaves the card's DRM device alone** (4.2).

### 4.2 Keeping GNOME off the card

GNOME's compositor (mutter) opens every DRM device it finds, including
the GTS 250 while nouveau has it, and then a switch back to vfio-pci
blocks until the session lets go. Mutter honours a
`mutter-device-ignore` udev tag (its own `61-mutter.rules` uses it for
vkms). host-setup.sh step 6 installs the rule. By hand:

    echo "SUBSYSTEM==\"drm\", KERNELS==\"$GPU_BDF\", TAG+=\"mutter-device-ignore\"" | sudo tee /etc/udev/rules.d/61-w98nv50-gpu.rules
    sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=drm
    udevadm info /dev/dri/by-path/pci-$GPU_BDF-card | grep TAGS   # shows mutter-device-ignore

Log out and in once. The host display then stays on its own graphics
whatever the card is bound to, and `DRI_PRIME=1 glxgears` still renders
on nouveau (Mesa opens the render node itself), which the reference
traces use. If the rule does not take, do the nouveau steps from a text
console with GDM stopped (`sudo systemctl isolate multi-user.target`,
back with `graphical.target`).

### 4.3 Switching drivers

    tools/vm/switch-gpu.sh nouveau     # modprobe nouveau, bind it
    tools/vm/switch-gpu.sh vfio        # back to vfio-pci

`switch-gpu.sh` runs `sudo /usr/local/sbin/w98nv50-gpu-bind
nouveau|vfio`, which writes `driver_override`, unbinds the current driver
and probes, for the address fixed in the helper. It refuses while any
QEMU runs (unbinding vfio-pci would wait for QEMU). driverctl cannot do
this on kernel 7.0: `unset-override` does nothing ("No overridable
devices found. Kernel too old?", 2026-11-07). The saved boot override
stays: after a reboot the card is on vfio-pci again.

nouveau's unbind logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4`
for methods 0x0000, 0x0180, 0x0184, 0x0188: nouveau's own kernel channel
on its way out, not ours. The card then sits on vfio-pci in D0
(2026-11-01).

While working on the card, watch the host's kernel log in a second
terminal (`journalctl -kf`): AER lines mean bad MMIO, and `DMAR: [DMA
Read/Write] ... fault addr` means the GPU read or wrote an IOVA nobody
mapped, a core bug: stop there.

### 4.4 What the card keeps, and what resets it

- **vfio-pci's bus reset does not reset the G92 core.** Every open and
  release of the device logs `vfio-pci <card>: resetting` and
  `pcieport <root port>: unlocked secondary bus reset` (1.1 s). Across
  such resets PTIMER kept counting (21.4 s, the wall-clock interval),
  PMC_ENABLE stayed nouveau's `dff3d113`, PFB 0x100200/0x100204/0x10020c
  stayed `01001000`/`01559000`/`40000000` (2026-11-01). The POST state
  (trained memory controller) survives VFIO, and `reset_method` need not
  be cleared (`cat /sys/bus/pci/devices/$GPU_BDF/reset_method` shows
  `bus`. As root, writing an empty string there would disable the reset
  and `default` restore it). Signs of a card that lost its POST: VRAM
  size 0 or nonsense in `nv50tool info`, mismatches in `vram-test`.
- **Once nouveau has had the card it stays POSTed until the host
  reboots.** The VM does not mind.
- **Every QEMU start and every `system_reset` issues the secondary bus
  reset** (kernel log), and SeaBIOS runs the card's option ROM, which
  POSTs the card again (2026-11-06). The reset does not clear what the
  last driver left in the core (PBUS BAR registers, PTIMER and the GPU's
  engines, `docs/hw/history.md` 2026-11-01, 2026-11-08): the POST runs
  over it.
- **After a killed VM session BAR1 and BAR3 can be in VM mode**: the
  VxD's BAR1 DMA object and BAR3 VM (0x1704 = `4003fee0`, 0x1708 =
  `80000422`, 0x170c = `80000420`). Neither QEMU's bus reset nor the
  VBIOS's POST clears PBUS. Linux tools would then read VRAM through the
  dead VM's page tables (`vram-test`: 49152, 262143 and 243712
  mismatches, 2026-11-07). `nv50_core_open` puts both back to linear when
  it finds them set, as nouveau's bar fini does, and `make hw-test`
  passes right after a VM session (2026-11-08, 2026-11-10). Binding
  nouveau once (`switch-gpu.sh nouveau`, then `vfio`) has the same
  effect, without a host reboot (2026-11-08).
- **PMC_INTR_EN (0x140) comes through the bus reset and the POST** as
  the last owner left it, and with it at 1 the card asserts its line as
  soon as any PMC source is pending, whoever owns it or nobody (4.5).
  The VxD leaves 0x140 = 0 and both BARs linear at a shutdown and a
  restart, and every `nv50tool` command unarms at its open and its end
  (2026-11-15). Only an owner that is killed (QEMU, a tool in a hold)
  leaves it armed.
- **After a killed session, BAR1 and BAR3 are unsafe from outside**
  (the monitor's `xp`/`pmemsave` on the guest's BAR1 or BAR3
  window, a DOS program's VBE linear framebuffer) while 0x1708/0x170c
  still show the last session's VM mode: after the POST such an access
  returns zeros and latches a fault that nothing acks (0x100c90 bit 31,
  PFIFO INTR bit 4, PMC_INTR bit 8, 2026-11-15). BAR0 is safe.
  `tools/vm/poststate.py` checks the two registers before it reads.
- **A display mode outlives `nv50tool`.** vfio's release does not reset
  PDISPLAY: a mode set by `nv50tool disp-set` stays up after the tool
  exits (2026-11-08).
- **No FLR.** The card's `reset_method` is `bus` only. A wedged card may
  need a bus reset (rebinding), and failing that a host reboot. Save
  work first.

### 4.5 Recovering the card

The rows keep their order: other documents cite them by number.

| Symptom | Cause | Recovery |
| --- | --- | --- |
| Linux tools read wrong VRAM after a VM session | BAR1/BAR3 left in VM mode (4.4) | none needed (`nv50_core_open` resets them, 2026-11-08), else one nouveau bind |
| Windows froze after the VxD's init on every boot. The card asserted its interrupt line, which a host device shared (`irq 16: nobody cared`) | QEMU was killed 9 s into a boot and the VM started again over the card in that state (2026-11-07): a pending card interrupt with PMC_INTR_EN left on across the POST, the next row's cause (`docs/hw/display.md` "What survives the VM's POST"). The driver unarms at every open and quiesces the card at shutdown since 2026-11-15. A killed owner can still leave the next row's four-minute storm | as the next row. A host reboot is not needed with a current driver. Do not kill QEMU during the first seconds of its boot |
| Windows stops about 11 s into its boot with no log line after the VxD's load (or before it), nv50.drv does not start. The host counts some 53000 interrupts a second on the card's line (`grep vfio /proc/interrupts`), and after `hmp quit` its kernel logs `irq 16: nobody cared`, `Disabling IRQ #16` | a PMC interrupt source pending with PMC_INTR_EN left at 1 by the last session and no owner of the line: `nv50tool peek 100` shows it (`00000100` with `peek 2100` = `00000010` after a fault through a BAR in VM mode, 4.4). Neither the bus reset nor the POST clears it, so every start repeats it (2026-11-15, `docs/hw/display.md` "What survives the VM's POST") | With a current driver: wait, the VxD's open ends the storm (its warning "PMC_INTR_EN ... left armed by a previous owner", desktop after 278 s in the VM), and a normal session does not leave the state. To save the four minutes: `vmctl.py hmp quit`, any `nv50tool` command (one `nv50tool disp-init` also acks the source: 0x100, 0x140, 0x2100 then read 0), start the VM. No host reboot. The host's line is enabled again by the next VM start. `nv50tool storm-state` makes the state for a test |
| The display engine busy for good after Linux-side `disp-*` experiments, and nouveau's probe fails too ("core827d allocation failed: -16") | a supervisor stage dropped (a test hook) left the core channel busy (`0x610200` = `0x8f0d0008`) | `nv50tool disp-reset`, then `nv50tool post --part unknown,dcb` (the VBIOS's display scripts alone): the next set has its picture (2026-12-05). Or `nv50tool --force post`, the whole POST (2026-11-18) |
| The first `native-set` of a session finds the engine wedged (0x6194e8 = 0x803, INTR_1 bit 8, head 0 at 800x525) | the state a FULL release leaves on Linux | one `nv50tool disp-init`, not `post --force` (2026-11-08). A Linux-side hazard only: in the VM the VBIOS answers the handover |
| The VM stops in the card's option ROM at boot: no signal, the CPU in real mode at 0000:0003 with ES=C000. After `hmp system_reset` Windows loads its VxDs (the VxD's serial lines come) but the System VM loops in the BIOS (V86, segment F000) with the output off and nv50.drv does not start | seen once (2026-11-14, a restart after a graceful shutdown, the fifth VM start of that host boot). Most likely the iGPU's VGA memory decode of the next-but-one row (the VBIOS keeps data at 0xA000 during its POST). Not seen since the decode is switched off | `vmctl.py hmp quit`, then a fresh start (`run-win98.sh` or `cycle.sh`) |
| A full-screen DOS box or a text mode shows sparse dots instead of letters, no Windows 98 boot logo | the host iGPU claims 0xA0000-0xAFFFF (5.7 "VGA memory") | `run-win98.sh` clears it at every start. By hand: `hmp stop`, `igpu-vga.sh vgamem-off`, `hmp cont`, then restart the guest |
| The second Alt+Enter of a session ends in an invisible blue screen ("fatal exception 0D at C000:FFFF", readable with `nvapeek -t rawmem -b 1 b8000 fa0`). A shutdown after a full-screen DOS box does not power off | the VBIOS image at 0xC0000 overwritten by the VDD's blank fill (5.7, romguard.py) | `romguard.py` running (see `$VM_DIR/romguard.log`). Without it `hmp quit` and a fresh start |
| Anything else | | rebind (switch-gpu.sh both ways), or a host reboot |

`make hw-test` runs on the card bound to vfio-pci with the VM off, on a
card nothing has used since the host booted, or after a VM session
(which `nv50_core_open` handles), or after a nouveau bind. Confirmation
runs of new card tests are done on a card nothing has used since the
host booted when possible (testing.md 2.1).

### 4.6 Reference dumps and traces under nouveau

Rule 5 wants nouveau's register state and sequences before our code runs
on a part of the card. With the card on nouveau (`switch-gpu.sh nouveau`,
and nouveau POSTs the card if needed and sets a mode):

- **Register dumps**: `nv50tool dump` works only over VFIO, so under
  nouveau `tools/linux/nouveau-dump.sh OUT` reads the same ranges with
  envytools' `nvapeek` (PMC 0x0+0x1000, PBUS 0x1000+0x1000, PFIFO
  0x2000+0x2000, PTIMER 0x9000+0x1000, PFB 0x100000+0x1000, PGRAPH
  0x400000+0x10000, PDISPLAY 0x610000+0x10000), keeps `OUT.raw` and
  converts it to `nv50tool dump`'s format (`nvapeek2dump.py`) so the two
  diff line by line. It runs as the user. Only `nvapeek` goes through sudo
  (the root-owned copy, 3.5), and it needs lockdown off (3.1). Name the files
  `<date>-<state>.txt` in `ref/dumps/` (`ref/README.md`). Reading these
  ranges under nouveau raises PBUS MMIO read faults in PFB
  0x100000-0x100fff (nouveau logs `bus: MMIO read of ... FAULT`,
  rate-limited to 10 lines, and the faulting reads return 0. Benign: nouveau
  acknowledges them and keeps working) (2026-11-01). Single registers worth
  recording with every new card: `nvapeek 0` (BOOT0), `nvapeek 1540` (the
  unit mask), `nvapeek 10020c` (VRAM size).
- **A monitor without EDID** gets no mode from nouveau. Force the
  connector: `echo on > /sys/class/drm/card1-DVI-I-1/status` (nouveau
  then picks the analog encoder of a forced DVI-I) (2026-11-01).
- **mmiotrace** of nouveau binding the card and running one GL program:
  `sudo tools/linux/mmiotrace-nouveau.sh OUT`, with the card on vfio-pci
  first (mmiotrace traces only mappings made after it is enabled, hence
  the bind from vfio-pci). The kernel needs `CONFIG_MMIOTRACE=y` (`grep
  CONFIG_MMIOTRACE= /boot/config-$(uname -r)`). The script loads the
  nouveau module before tracing (its init stays out of the trace),
  enlarges the ring buffer (262144 KB per possible CPU, overwrite off, so
  a full buffer drops and counts new events instead of eating old ones),
  binds nouveau through `w98nv50-gpu-bind`, forces DVI-I-1 on, runs
  `kmscube` for 5 s as the user, marks the phases through `trace_marker`
  ("w98nv50: bind", "force DVI-I-1", "kmscube start", "kmscube end",
  "done"), reads the non-consuming `trace` file once at the end, writes
  the VERSION and PCIDEV header lines `trace` lacks, and checks that
  every CPU's overrun and dropped-event counts and the malformed-line
  count are 0. mmiotrace takes all but one CPU offline while it runs: the
  desktop gets slow. **Do not stream `trace_pipe`**: on 7.0.0-42-generic
  a `cat trace_pipe` reader silently lost 3701 chunks of a 1.42M-line
  trace (records cut mid-line, no "Lost events" mark, seen as a
  context-program upload of 142 of 259 words) (2026-11-01). nouveau
  uploads the context program when the GL program first uses PGRAPH, not
  at bind. `DRI_PRIME=1 glxgears` in the GNOME session also drives a
  channel on nouveau (4.2).
- **Keep raw traces out of git** (large). Commit `mmt2trace.py convert`
  output when reasonably small, else a compressed copy under `ref/dumps/`
  (`2026-11-01-nouveau-bind-warm.trace.xz`, 2066279 events, 0 overrun, 0
  dropped).
- **Decode the VBIOS** with `ref/envytools/build/nvbios/nvbios <rom>`
  (the ROM file of 5.8).

## 5. The Windows 98 SE virtual machine

The VM is plain QEMU started by a script in the repository
(`tools/vm/run-win98.sh`), not libvirt: `x-vga=on` needs raw QEMU options anyway, and a script is
easier to change. One vCPU, 512 MB.

### 5.1 Configuration: vm.conf

| Variable | Default | What |
| --- | --- | --- |
| `GPU_BDF` | `0000:01:00.0` | the card (`lspci -nn \| grep -i nvidia`) |
| `IGPU_BDF` | `0000:00:02.0` | the host's integrated graphics, whose VGA I/O decode is switched off during a VM run |
| `VM_DIR` | `~/win98` (environment overrides) | where the VM's files live |
| `DISK` | `$VM_DIR/win98.qcow2` | C: |
| `TRANSFER`, `TRANSFER_MT` | `$VM_DIR/transfer.img`, `$TRANSFER@@1M` | D:, and its mtools address (FAT32 at 1 MiB) |
| `GAMES`, `GAMES_MT` | `$VM_DIR/games.img`, `$GAMES@@1M` | E: |
| `GAMES_SRC`, `GAMES_SIZE` | `~/Games` (environment overrides), 16 (GiB, sparse) | what `make-games.sh` copies |
| `ROM` | `$VM_DIR/gts250.rom` | the card's option ROM for QEMU, used when it exists |
| `SERIAL` | `$VM_DIR/serial.log` | COM1 |
| `DEBUGCON` | `$VM_DIR/debugcon.log` | port 0xE9 |
| `MON` | `$VM_DIR/mon.sock` | QEMU's HMP monitor socket |
| `MEM` | 512 | MB. Windows 98 is happiest at or below 512 MB |
| `DEPLOY` | `tools/vm/deploy/` in the repository | exported as `\\10.0.2.4\qemu` |
| `OUT` | `tmp/vm` in the repository (`VM_OUT` overrides) | logs and captures of the test scripts (gitignored) |
| `AGENT_PORT` | 9898 (`VM_AGENT_PORT` overrides) | the host port forwarded to the guest's rcagent |
| `VM_KBD`, `VM_MOUSE` | stable `/dev/input/by-path` / `by-id` paths of the host's keyboard and mouse (the keyboard: the PS/2 one if there is one, else the first USB keyboard. The mouse: set it for your host) | for `VM_INPUT=evdev` |
| `VM_GRAB_TOGGLE` | `shift-shift` | keys that switch evdev input between host and guest |
| `VM_SOUND` | `sb16` | `sb16` or `none` |
| `VM_CPU` | `pentium3,+sse2` | the guest CPU model. Plain `pentium3` tests the HAL refusing to load on a CPU without SSE2 |

### 5.2 Disks

    tools/vm/make-transfer.sh      # $DISK (8 GB qcow2) and $TRANSFER (2 GiB raw), once
    tools/vm/make-games.sh [src]   # $GAMES from $GAMES_SRC (VM off)

| IDE slot | Drive | Image | Notes |
| --- | --- | --- | --- |
| primary master (index 0) | C: | `$DISK` | qcow2, offline snapshots (5.5) |
| primary slave (index 1) | D: | `$TRANSFER` | raw, MBR with one FAT32 LBA partition (type 0x0c) at sector 2048, label TRANSFER. Windows 98 does not use an unpartitioned fixed disk. With the partition it shows as D: "TRANSFER" (2026-11-01). Host side: `mcopy -i "$TRANSFER_MT" file ::/` |
| secondary master (index 2) | E: | `$GAMES` | 16 GiB sparse FAT32, a copy of `$GAMES_SRC` without CD images, attached when the file exists, read-write |
| secondary slave (index 3, `ide1-cd1`) | F: | `$VM_DIR/cd.iso` or empty | CD drive (5.11) |

**Transfer disk rules.** Files move only while the VM is off, with two
exceptions: an in-place overwrite of a file of the same size (`dd
conv=notrunc` at the file's data offset from `mshowfat`), and the dev loop
(5.10), where the guest restarts before it reads D: again and does not
write to it. A running Windows keeps D:'s directory cached and does not
see files added from the host. Guest tools that need to hand files back
(the hello loader, nvinfo) write them to D:.

**Games disk.** The guest writes only to the copy (installs, saved
games): `$GAMES_SRC` stays as it is, and rebuilding the image discards
everything the guest wrote. `make-games.sh` refuses while a VM has the
image attached.

**Adding a large file to the games disk: from the host, with the VM
off.** Inside the guest, writes to E: crawl and stall Windows: rcagent's
PUT of Quake III's 479 MB `pak0.pk3` stopped answering at 44 and at
69 MB (the agent unreachable for minutes), and a Win32 `CopyFile` from
the CD (`tools/win98/wcopy`) had written nothing after 15 minutes
(2026-11-16, IDE disks then in PIO mode, 5.18). Killing that copy
(`rcremote kill --hard`) froze the whole guest (clock stopped, no disk
writes after, QEMU at 100 %): on Windows 9x, terminating a process in
the middle of file I/O can freeze the system. The way that works: shut the VM down, `mcopy -i
"$GAMES_MT" -s -o -Q DIR ::/`, boot. The 479 MB take seconds and the guest's
own files on E: stay. Inserting a game CD (`hmp change ide1-cd1`)
starts its autorun menu in the guest.

### 5.3 Installing Windows 98 SE (Windows 9x QuickInstall)

Headless, with Windows 9x QuickInstall v1.1.0 (oerg866), variant
"Windows 98SE (Patched, Stock Installation, DirectX 6.1a)", with its
extras folder copied (3DMark 99/2000/2001 and other tools land on C:).
The patched build needs no patcher9x under KVM. The setup CABs land in
`C:\WINCD`, so Windows finds its drivers without a CD.

**Its El Torito loader hangs under SeaBIOS**: a division by zero in its
progress bar, the size it divides by reads 0. QEMU therefore boots the
installer kernel directly, with the ISO as CD:

    xorriso -osirrox on -indev <quickinstall.iso> -extract /bzImage.cd "$VM_DIR/qi/bzImage.cd"
    tools/vm/run-win98.sh install <quickinstall.iso> "$VM_DIR/qi/bzImage.cd"

`run-win98.sh install <iso> <kernel>` passes the kernel with `-append
"${INSTALL_APPEND:-tsc=unstable libata.dma=7 noapic acpi=off}"`, the
arguments the ISO's boot prompt passes. (The upstream report is written
up in `issues/`.)

In the installer: [DISK] > sda > wipe > cfdisk (one primary FAT32 LBA
partition, bootable, write), [INSTALL] > sda1. After "installation was
successful", stop QEMU (the `-kernel` boot would repeat) and boot from
disk with `run-win98.sh std`. The first boot detects hardware, reboots
once and asks about the daylight-saving clock. Snapshots `qi-installed`
(after the copy) and `win98-base` (after the first boot).

Then, in order:

1. **DirectX 9.0c** (4.09.0000.0904) from the ISO's
   `extras/MsUpdate/DirectX9C.zip`, unpacked on the host and run from D:.
   Snapshot `dx9c`.
2. **The card passed through** (`run-win98.sh` without arguments, 5.6).
   Windows finds the GTS 250 as "Standard PCI Graphics Adapter (VGA)"
   (MSDISP.INF, 640x480x4). VBEMP is in QuickInstall's integrated driver
   library (`driver.ex/vbemp.inf`, matching `PCI\CC_0300`) but not in
   Windows' driver database. Install it from `D:\VBEMP` (`vbemp.inf` and
   `vbemp.cab` extracted from the ISO's `driver.ex`) through Display >
   Settings > Advanced > Adapter > Change > Have Disk, then True Color (32
   bit) at 1024x768. Offered depths: 2, 16, 256, 16-bit, 32-bit (no
   24-bit, as in the card's VBE list). Guest restarts re-run the card's
   option ROM without trouble. Snapshot `clean-install`.
3. **COM1 disabled** in Device Manager (Ports > COM1 > "Disable in this
   hardware profile"), so Windows' serial driver leaves the port to the
   VxD (5.9).
4. **The boot menu** in MSDOS.SYS (5.9). Snapshot `p2-base`.
5. **DMA for the IDE disks** (5.18).
6. nv50 from `drv16/nv50.inf` (Display Properties > Advanced > Adapter >
   Change > Have Disk, or `tools/vm/install-display.sh 'd:\nv50'`), and
   the dev loop's `AUTOEXEC.BAT` line (5.10).

3DMark2000 v1.1 (the free edition: "Purchase Later" at the registration
step) comes from the extras' `Tools/3DMARK00.exe`, 3DMark2001 SE from
the extras as well.

**From a Windows 98 SE CD instead**: boot the ISO on QEMU's standard VGA,
where Setup is far happier, e.g. with `run-win98.sh install win98se.iso`
(`-vga std -cdrom ... -boot d`). After Setup run JHRobotics' patcher9x
from the transfer disk (Windows 98 under KVM may need it), install the
DirectX runtime and VBEMP, and take an offline snapshot. Not tried.

### 5.4 Driving the installer and the desktop blind

Without a window (the default), `tools/vm/vmctl.py` takes screenshots of
the emulated VGA (`shot x.png`, only with `-vga std`) and sends keys over
the monitor socket. What works:

- Alt+letter shortcuts work in some dialogs and not in others (Display >
  Advanced needs Tab). Ctrl+Tab switches property-sheet tabs. A mode
  change is confirmed with "y" within 15 s.
- Answering "keep this setting?" with Y through QEMU's sendkey reverted
  the mode twice, and "restart with the new settings" keeps it (2026-11-06).
- The Run dialog completes a typed command from its history: send Delete
  before Enter (2026-11-09).
- Restart: `vmctl.py keys ctrl-esc`, `u`, `r`, `ret`.
- Display Properties opens with `control desk.cpl` from the Run dialog
  (hosted by RUNDLL32.EXE).

### 5.5 Snapshots

Offline snapshots of `$DISK` are the undo button. Take and restore them
only with the VM off (`qemu-img snapshot -l|-c NAME|-a NAME "$DISK"`).
Live `savevm` does not work with a passed-through device.

The chain the install of 5.3 makes (testing.md 3.4 starts from
`clean-install`):

| Snapshot | State |
| --- | --- |
| `qi-installed` | QuickInstall's copy done |
| `win98-base` | after the first boot |
| `dx9c` | DirectX 9.0c installed |
| `clean-install` | VBEMP at 1024x768x32 on the passed-through card |
| `p2-base` | `clean-install` plus COM1 disabled and the boot menu, taken after a clean power-off. The base for installing nv50, without the dev loop's AUTOEXEC.BAT line |

Take a named snapshot of the working guest after a clean Start > Shut
Down whenever it has gained something worth keeping (the driver through
the dev loop, benchmarks, games, rcagent). The reference VM's snapshots
are listed in [reference-setup.md](reference-setup.md).

### 5.6 Starting the VM: run-win98.sh

    tools/vm/run-win98.sh                          # the GTS 250 passed through as the primary VGA
    tools/vm/run-win98.sh std                      # QEMU's standard VGA, card untouched
    tools/vm/run-win98.sh install <iso> [kernel]   # installer on standard VGA (5.3)

| Variable | Values | Effect |
| --- | --- | --- |
| `VM_DISPLAY` | `none` (default), `gtk`, ... | QEMU's `-display`. Without a window the VM is driven through the monitor socket |
| `VM_INPUT` | `tablet` (default), `window`, `evdev` | how keyboard and mouse reach the guest (5.13) |
| `VM_NETHID` | `1` (default), `0` | an external USB keyboard and mouse (USB 1209:0001) on the guest's bus when it is plugged in (5.13) |
| `VM_CD` | an ISO path | the CD drive holds that image at boot (through the link `$VM_DIR/cd.iso`: QEMU's `-drive` takes no spaces or commas in a file name). Without it the drive is empty |
| `VM_SOUND` | `sb16` (vm.conf default), `none` | Sound Blaster 16 and AdLib (5.12) |
| `VM_GRAB_TOGGLE` | `shift-shift` (default), `ctrl-ctrl`, `alt-alt`, `meta-meta`, `scrolllock`, `ctrl-scrolllock` | the evdev switch keys |
| `VM_CPU` | `pentium3,+sse2` (vm.conf default) | `-cpu` |
| `VM_AGENT_PORT` | a host port | forwards `127.0.0.1:<port>` to the guest's rcagent (TCP 9898) |
| `VM_KBD`, `VM_MOUSE` | device paths | evdev devices |
| `VM_IGPU_VGAMEM` | `1` (default), `0` | the iGPU's VGA memory decode switched off before the guest starts (5.7) |
| `VM_ROMGUARD` | `1` (default), `0` | `romguard.py` started with the passed-through card (5.7) |
| `VM_HOLD` | a file name | the guest stays stopped before its first instruction while the file exists (`poststate.py`) |
| `VM_TRACE` | a file name | QEMU's trace log goes to that file with time stamps, no event on until `vbetrace.py on` (5.22) |
| `VM_TRACE_NOMMAP` | `0` (default), `1` | the card started with `x-no-mmap`: every BAR access traps and is traced (5.22) |
| `INSTALL_APPEND` | kernel arguments | for `install <iso> <kernel>` |

What every mode passes: `-machine pc,accel=kvm`, `-cpu $VM_CPU`, `-m
512`, `-rtc base=localtime`, the IDE disks of 5.2, a PCnet network card on
QEMU's user network (with `smb=$DEPLOY` when `smbd` is installed: QEMU
refuses to start with `smb=` otherwise, so the script then warns and
leaves it out. With `VM_AGENT_PORT` a `hostfwd`), `-serial
file:$SERIAL`, `-debugcon file:$DEBUGCON`, `-monitor
unix:$MON,server,nowait`, `-gdb tcp:127.0.0.1:1234` (local only), and the
input and sound options. The passthrough mode adds `-vga none -device
vfio-pci,host=$GPU_BDF,x-vga=on[,romfile=$ROM]`.

The passthrough mode refuses unless the card is bound to vfio-pci, turns
the iGPU's I/O decode off (5.7) and turns it back on when QEMU exits.
Every mode refuses while a QEMU already runs on `$DISK`: a second QEMU
fails on the passed-through card, but only after it has replaced the
monitor socket, which cuts the running VM off from vmctl.py (2026-11-02).

**Do not edit run-win98.sh while a VM it started runs.** sh reads the
script as it goes, and the rest of the run (the iGPU restore after QEMU
exits) then reads the edited file: an edited copy ran its exit trap
(iGPU I/O decode on) under a running guest (2026-11-14).

Do not kill QEMU during the first seconds of its boot: a kill there left
a card interrupt pending, with PMC_INTR_EN on, across the next POST
(4.5).

### 5.7 Passthrough and the iGPU's VGA decode

With `x-vga=on` the GTS 250 is the VM's only VGA. SeaBIOS runs the card's
VBIOS from its option ROM, and Windows 98 boots on the real card. Legacy
VGA routing on an Intel-graphics host is the known weak spot. i915
leaves the iGPU's PCI I/O decode on and tells the VGA arbiter it decodes
nothing legacy ("decodes=none"), so the arbiter does not turn it off, and
per i915's own comment (display/intel_vga.c) the iGPU takes every VGA
I/O access while its I/O decode is on, whatever the bridge's VGA routing
says. Sampled during a VM run: iGPU `I/O+` throughout, GTS 250 `I/O+
Mem+`, the card's root port BridgeCtl `VGA+`. The card's option ROM then
read Intel values from 0x3c0-0x3df and did not return to SeaBIOS: it
looped (warm card, monitor attached) or ran off into empty memory (cold
card, or warm without a monitor: KVM "emulation failure" at EIP 0xa0000
/ 0x9ffff), and the guest stayed black (2026-11-01). Warm or cold does not
matter.

**The I/O fix:** `tools/vm/igpu-vga.sh off` clears only bit 0 (I/O
space) of the iGPU's PCI COMMAND register (`setpci -s $IGPU_BDF
COMMAND=0:1`, 0407 becomes 0406) for the duration of a VM run: i915
drives the host display through MMIO and does not need it, and the host
desktop is unaffected. `on` sets it again (i915 notes that some machines
hang at reboot without it), and `status` shows it. `run-win98.sh` and
`vbe-modes.sh` do both. With it the ROM finishes and GRUB printed the VBE
mode list 12 s after the start (2026-11-01).

**VGA memory: the iGPU's decode of 0xA0000-0xAFFFF.** The I/O fix
leaves the memory half. With "Init Display First: IGP" the iGPU is the
boot VGA and its VGA registers keep the memory decode on:
Miscellaneous Output reads `0x23` at 0x3CC (bit 1, RAM enable) and GR06
`0x05` (memory map 01: 0xA0000-0xAFFFF), read through the QEMU monitor's
port commands with the iGPU's I/O decode switched on for the moment and
the guest stopped (the card's own read `0x67`). The iGPU then claims
that range, and 0xB0000-0xBFFFF goes to the card. Evidence, with Windows on
the native desktop: the host's 0xA0000 (`nvapeek -t rawmem`) held 64 KiB
of plain memory, 16-byte runs of card B's ROM (file offset 0xC290 on)
alternating with text-buffer words, 0xB0000-0xB7FFF read `ff`, 0xB8000
the card's text. The card's VRAM (BAR1, first 256 KiB: the four VGA
planes byte-interleaved, `VRAM[4 * address + plane]`) had the characters
and attributes and an almost empty plane 2. What it looks like: every
text mode from the POST on is sparse dots in glyph positions (the
Windows 98 startup menu, a full-screen DOS box. Attributes and the
cursor are right), mode 13h shows nothing (no boot logo), and the VBIOS
is damaged (it uses 0xA000 during its POST: a boot ended with the image
at 0xC0000 not the POSTed one). With bit 1 cleared (`0x21`) the host
reads `ff` at 0xA0000, and the next boot showed the startup menu in its
font and the boot logo (2026-11-14). With PEG first the iGPU is not the
boot VGA and the problem does not arise.

`tools/vm/igpu-vga.sh vgamem-off` clears the bit, `vgamem-on` sets it.
With the root helper `w98nv50-igpu-vgamem` installed (3.5) the write
goes through it (`/dev/port`, only that bit changes). Without it the
write goes through a QEMU that holds the card: with the iGPU's I/O decode
on the monitor's `i` and `o` land in the iGPU. The write needs the guest
stopped, and QEMU maps the card's VGA ports only while the guest's copy
of the card's PCI COMMAND has I/O space on (before the guest's BIOS has
run the monitor reads `0xff`), so the script sets that bit through the
guest's configuration ports 0xCF8/0xCFC and puts it back.
`run-win98.sh` starts QEMU stopped (`-S`), calls `vgamem-off` and
continues (`VM_IGPU_VGAMEM=0`: not). The bit stays as written until the
host reboots. Nothing on the host uses the iGPU's VGA memory.

**The video ROM shadow: `tools/vm/romguard.py`.** Windows 98's VDD
blank-fills the pages 0xB8-0xC7 when the System VM gets the display back
from a full-screen DOS box (`docs/ddi/runtime.md`). On a PC the second
half goes to write-protected ROM. In the VM the range 0xC0000-0xCDFFF is
read-only for KVM (`info mtree -f`: `rom`), the guest's writes come back
to QEMU as MMIO exits, and QEMU 10.2.1 stores them in the RAM behind the
i440FX PAM alias: after the first return from a full-screen DOS box
0xC0000-0xC7FFF reads `20 07` throughout (`pmemsave`, 2026-11-14). The
VBIOS is dead from then on: the second Alt+Enter ends in "A fatal
exception 0D has occurred at C000:0000FFFF" (the blue screen is
invisible on the native desktop: the text is in 0xB8000, the head still
shows the desktop), the shutdown's INT 10h does not return (the VM does
not power off), a VBE 4F02 answers 014F. `romguard.py` polls the 64 KiB
through the monitor, takes the image as the POST left it as its
reference, and writes it back through QEMU's gdb stub (physical-memory
mode, and the VM stops for a few ms) once a change has settled. Nothing is
written while the range is writable (a reset). `run-win98.sh` starts it
with the passed-through card (`VM_ROMGUARD=0`: not). Its log is
`$VM_DIR/romguard.log`: one "restore" line per return from a full-screen
DOS box (12 restores in 12 round trips, the shutdown after them powers
off, 2026-11-14). The return itself takes about 9 s in the VM: the fill's
64 KiB of byte writes are trapped one by one. **A client that holds the
monitor socket for more than 30 s ends romguard**: it opens the socket
for each command with that timeout and exits when it gets no answer
("done" in its log), and the next return from a DOS box then faults as
above (2026-11-15). A tool that polls the monitor opens a connection for
each poll, about 1 ms each. A debugger on `127.0.0.1:1234` and the guard
exclude each other (QEMU's stub takes one client). The QEMU finding is
written up in `issues/`.

Escalation steps if the option ROM fails again: pass the ROM explicitly
(5.8). Boot the host with `video=efifb:off` so nothing claims the VGA
console early. Failing all, a second PCIe graphics card (any AMD model
with open drivers) for the host, the iGPU disabled, VGA left to the
GTS 250.

### 5.8 The card's option ROM file

`run-win98.sh` passes `$ROM` as `romfile=` when the file exists. Dump it
with `build/nv50tool rom "$ROM"` over VFIO (PROM through BAR0). If the
file does not start with `55 aa`, read it through sysfs as root:

    echo 1 > /sys/bus/pci/devices/$GPU_BDF/rom
    cat /sys/bus/pci/devices/$GPU_BDF/rom > "$ROM"
    echo 0 > /sys/bus/pci/devices/$GPU_BDF/rom

**Use the installed card's own file**: SeaBIOS runs it, init scripts
and memory setup included. After changing the card, dump
the new one before the first VM start. The two documented images:

| Card | Version | Size | SHA-256 of the 64 KiB dump |
| --- | --- | --- | --- |
| card A | 62.92.89.00.07 | 119 blocks = 60928 bytes, checksum 0, PCIR 10de:0615, code type x86 | `a05ecbcc6cc0240f7d0dbb39f949e1180ab0cc540b1da166c5c6a8c743f41f3c` |
| card B | 62.92.AF.00.0B | 121 blocks = 61952 bytes, checksum 0 | `8ed1c39eaa9201000227e1b69acbca4dbcfed7043cc244d9a35ca84729fc6db2` |

(`docs/hw/card.md` "Board variants".) Keep each image in `$VM_DIR` as
`vbios-<version>.rom` (`vbios-62.92.89.00.07.rom`,
`vbios-62.92.af.00.0b.rom`), where the core tests look for them:
`test_clk` checks the performance table of every image it finds,
`test_bios` uses card A's image (its script listing is card A's) and
skips its card-specific part without it. The images are NVIDIA's
firmware and stay out of git. `vbe-modes.sh` takes `VBE_ROMFILE=none` to
let QEMU read the ROM BAR itself.

### 5.9 Logs: COM1, port 0xE9, the log ring, the boot log

| Channel | Who writes | On the host |
| --- | --- | --- |
| COM1 (`-serial file:$SERIAL`) | nv50core.vxd (its `os_log` lines, `[E]`/`[W]`/`[I]`/`[D]`), written to the UART's ports directly | `$SERIAL` |
| Port 0xE9 (`-debugcon file:$DEBUGCON`, QEMU's debugcon) | nv50.drv's debug build (`nv50drv:`), nv50hal.dll (`nv50hal:`), the test tools (`ddtest: ...`), rcinput.vxd's pre-call lines, from DOS boxes too (`DEBUG.EXE`'s `o e9 41`) | `$DEBUGCON` |
| The VxD's log ring (4 MiB of locked memory) | the VxD's own lines whatever `LogTo` says, and nv50.drv's, the HAL's and the test tools' when `LogTo` says so | `nvlog` writes it to `C:\NVLOG.TXT`, then `vmget.sh` or rcremote |

QEMU truncates both files when it starts. COM1 is disabled in the guest's
Device Manager (snapshot `p2-base`) so Windows' serial driver does not
fight the VxD over it. A debug VxD's lines land in `$SERIAL` with the
port enabled or disabled (2026-11-01). Ring-3 code in the System VM
reaches port 0xE9 (2026-11-01). Whether ring-3 writes to a COM port
reach QEMU is not established.

**LogTo.** The DWORD `HKLM\Software\W98NV50\nv50` `LogTo` (api.h "log")
picks the targets. The VxD reads it at load. 0 or absent is automatic:
under QEMU's debugcon (port 0xE9 reads back 0xE9, QEMU's `readback`
property) nv50.drv and the HAL write port 0xE9 and the VxD writes COM1,
the VM's usual targets. Elsewhere (a PC: the port does not read back 0xE9) the two send
their lines to the ring and the VxD leaves COM1 alone. Otherwise it is
the sum of 1 (port 0xE9, and the VxD's lines on COM1), 2 (the ring) and 4
(the ring, with the VxD copying the lines to COM1 at 115200 baud: slow).
In the VM, `LogTo` 3 adds nv50.drv's and the HAL's lines to the ring as
well as port 0xE9, and `LogTo` 2 is a PC's behaviour exactly (no port 0xE9,
no COM1: `$SERIAL` and `$DEBUGCON` stay almost empty). Verified in the VM
with `LogTo` 0 (`LogTo 0 (automatic, QEMU's debugcon), port 0xE9 reads
e9`, and nvlog wrote 1362 lines with time stamps) and with `LogTo` 2 (4
lines on debugcon after the reboot, the rest in the ring) (2026-11-10).
nv50.drv takes its log buffer's linear address at every line, because
its DGROUP moves in linear memory between DriverInit and Enable
(docs/ddi/runtime.md section 11): with `LogTo` 2, 73 `nv50drv:`
lines after a boot in the VM and 69 on the test PC, none garbled, the
move logged (`DGROUP moved in linear memory: was 90969640, now
909ac480`) (2026-11-15). The ring holds a whole `d3dtest` run: with
`LogTo` 2 all 296 result lines and the done line (0 failures), 1.3 MB of
log, nvlog reporting `ring 4096 KB` (VM, 2026-11-15). A smaller ring
does not: a `d3dtest` run on a PC writes about 1 MiB of the HAL's lines,
and a 1 MiB ring lost the run's first 27 result lines (the test PC,
2026-11-15).

**A console program holds up Windows' shutdown**: a Win32 console
program's console is a WINOLDAP window like a DOS box's, and at the end
of a session WINOLDAP asks "Windows cannot shut down this program
automatically ... Do you wish to terminate this program now?" (Yes/No,
No the default) before any WM_ENDSESSION reaches anything. For a console
started hidden (rcagent's `run --hidden`) the question is invisible and
the shutdown waits for good: an `NVLOG /follow` left running that way
stopped a restart of the test PC through rcremote (ping and NetBIOS
answered, the agent gone, the screen dark until someone answered it by
hand), and the VM did the same (no new boot after 150 s) (2026-11-15). A
WM_CLOSE from `rcremote kill` to such a console window brings up the
same question (it stays on the screen, and the process is terminated after
the grace time anyway). nvlog's `/follow` therefore gives its console up
at once when started hidden and, with a visible console, when Windows
first asks to end the session (its own invisible window is asked before
WINOLDAP's), and stops at WM_ENDSESSION, WM_CLOSE or a console event
with a last line saying which. In the VM a restart through rcremote with
a hidden or a visible `/follow` running reboots in 50 s, and `kill` one
second after the start stops it with exit code 0.

The ring does not survive a reboot, and `nvlog /follow` keeps a file current
for hangs.

**Boot log every boot.** MSDOS.SYS has `BootMenu=1`,
`BootMenuDefault=2`, `BootMenuDelay=2` (added with `attrib -r -s -h
c:\msdos.sys` and `echo ...>>c:\msdos.sys` from the Run box), so every
boot takes "Logged (\BOOTLOG.TXT)" after two seconds. BOOTLOG.TXT names
every VxD and 16-bit driver load and the failure code of a refused one
(`LoadFail = vesamini.drv Failure code is 0000`): the first place to
look when a display driver silently falls back to VGA. `win /b` does not
work from "Restart in MS-DOS mode" (Windows treats `/b` as a program to
run).

**Power management.** Windows blanks the screen after a while without
input. In the log nv50.drv sees it as `SwitchToBgnd`, and a key or mouse
move brings the desktop back (`SwitchToFgnd`, mode set, self-test)
(2026-11-02).

### 5.10 The dev loop

`C:\AUTOEXEC.BAT` has `if exist D:\DEVCOPY.BAT call D:\DEVCOPY.BAT`, and
`D:\DEVCOPY.BAT` (`install/devcopy.bat`) copies `D:\NV50\NV50.DRV`,
`NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL` and `NV50GL.DLL` into
`C:\WINDOWS\SYSTEM` before Windows loads them. A guest installed with an
INF older than the OpenGL driver needs the `OpenGLDrivers` value written
once with `regedit /s` of `gl32/nv50gl.reg`. The batch files need CRLF
line ends: with bare LF, COMMAND.COM runs nothing of DEVCOPY.BAT and the
boot copy stops without a message (2026-11-14: two boots in a row ran
the old driver), and `deploy.sh` refuses `install/*.bat` without them. After
every deploy, check the installed files' size and date in
`C:\WINDOWS\SYSTEM` (`rcremote ls 'C:\WINDOWS\SYSTEM\NV50HAL.DLL'`):
they show the copy happened. One
iteration:

1. Build and put the files on the transfer disk: `make deploy` with the VM
   off, or `mcopy -o -i "$TRANSFER_MT" <file> ::/NV50/` per file.
2. Restart the guest (Start, Shut Down, Restart, or `vmctl.py keys ctrl-esc`,
   `u`, `r`, `ret`), or start the VM.

`tools/vm/cycle.sh` does both steps with a graceful shutdown. About 100 s
to the desktop, instead of a shutdown, a revert to `p2-base` and a
reinstall. The line is not in snapshot `p2-base`. Remove it (or
DEVCOPY.BAT) to test what the INF installed. Writing D: while the guest
runs is safe here only because the guest restarts before it reads D:
again and does not write to it (5.2). Builds to be compared with each other
are built in separate git worktrees and deployed over the transfer disk
(`DEPLOY_OUT`, tools.md).

The first installation of nv50 goes through the INF (5.3 step 6). The
dynamic VxD loading of development (`CreateFile("\\.\D:\...\NV50CORE.VXD")`,
toolchain.md) is not used with an installed driver.

### 5.11 Test tools without a reboot: CD images

The transfer disk's directory is cached until the next boot, so tools
reach a running guest on a CD image instead:

    xorriso -as mkisofs -J -o tools.iso dir/
    tools/vm/vmctl.py hmp "change ide1-cd1 $PWD/tools.iso"     # "eject ide1-cd1" first to swap

Windows notices the media change, and the files are on F: at once. The CD
drive is the secondary slave (`ide1-cd1`), and `run-win98.sh` adds it empty
unless `VM_CD` names an image. `make deploy` also puts the test tools
into `D:\BENCH` for the next boot.

### 5.12 Games disk, CD images and sound

- **Games disk**: 5.2. E: in the guest, and games install there. Duke Nukem
  3D's DOS setup runs in a DOS box from E: (2026-11-07).
- **CD images**: `VM_CD=<iso> tools/vm/run-win98.sh`, or `hmp change`
  (5.11). Only data tracks reach QEMU's IDE CD drive: a game's audio
  tracks are lost (Motorhead's ten, 2026-11-10). A game CD's autorun
  window opens when the image is inserted. Leave it.
- **Sound**: `VM_SOUND=sb16` adds QEMU's Sound Blaster 16 (port 220, IRQ
  5, DMA 1/5, DSP 4.05) and an AdLib OPL2 (388), played through the host's
  PulseAudio/PipeWire (`-audiodev pa`). They are ISA devices without Plug
  and Play, so Windows finds them only through Add New Hardware's search,
  and the driver CABs are in `C:\WINCD`. Unreal Tournament played with sound
  (2026-11-07).

### 5.13 Keyboard and mouse

| `VM_INPUT` | Devices | For |
| --- | --- | --- |
| `tablet` (default) | QEMU's USB tablet plus PS/2 | headless runs. vmctl.py's keys go to the PS/2 keyboard, and `hmp mouse_move` / `mouse_button` go to QEMU's active mouse, which is the tablet, for which Windows 98 has no driver: run `vmctl.py hmp "mouse_set 2"` once per VM start (the index is in `hmp "info mice"`) so they reach the PS/2 mouse. Dink Smallwood's menu ignored clicks until then (2026-11-02) |
| `window` | PS/2 only | `VM_DISPLAY=gtk` with `std` only: click into the window, QEMU grabs keyboard and mouse, Ctrl+Alt+G gives them back. Not with the card passed through: with `-vga none` QEMU has no graphical console, its window shows the parallel port's text console and takes the keys itself (2026-11-02). The script refuses the combination |
| `evdev` | the host's own keyboard and mouse (QEMU input-linux, `VM_KBD`, `VM_MOUSE`), `grab_all=on,repeat=on` | a person at the host. Both Shift keys switch them between host and guest (`VM_GRAB_TOGGLE`). QEMU's default, both Ctrl keys, needs a keyboard with a right Ctrl |

**An external USB keyboard and mouse** (`VM_NETHID`, default 1. A
device outside this repository, USB id 1209:0001, that the host can
drive): `run-win98.sh` hands it to the guest's UHCI as QEMU `usb-host`
by vendor and product, so it comes back after the device re-enumerates.
The udev rule of `host-setup.sh` step 5 gives the device node to group
`w98nv50`. `VM_NETHID=0` leaves it on the host. Verified in the VM
(2026-11-14): typing, key combinations, DirectInput keys and mouse, exact
positioning (with Windows' mouse acceleration off), and the Win98
startup menu in BIOS boot protocol: its input enters where a hardware
keyboard's and mouse's does. rcinput.vxd stays as the software fallback.

evdev needs read and write access to the two event devices, once per host
boot (and after re-plugging): `sudo setfacl -m u:$USER:rw "$VM_KBD"
"$VM_MOUSE"`. A running VM takes them without a restart:
`tools/vm/vm-input.sh attach` (and `detach`), which issues

    vmctl.py hmp "object_add input-linux,id=hostkbd,evdev=<kbd>,grab_all=on,repeat=on,grab-toggle=shift-shift"
    vmctl.py hmp "object_add input-linux,id=hostmouse,evdev=<mouse>"
    vmctl.py hmp "mouse_set 2"

The `mouse_set 2` matters: without it QEMU moves the pointer with the PS/2
mouse but sends the clicks to the still active tablet, which reports its
own position with them, so every click jumps the pointer to the top left
and lands there (Unreal Tournament 2003's menus, 3DMark2000's resolution
list, 2026-11-07). Each new QEMU needs a fresh attach.

Headless pointing: QEMU's `mouse_move` is relative, so `vmctl.py click X
Y` first pushes the pointer into the top-left corner and then moves in
steps of 5 mickeys, below Windows' acceleration threshold. The click is exact at
1024x768 on the desktop (3DMark2001's dialogs, 2026-11-07). In a game the
pointer follows the game's own scaling: in Deus Ex's 640x480 menus it
moves 1.5 pixels per PS/2 mickey from the corner, and `click` overshoots
(2026-11-10).

**Keys and DirectInput.** QEMU's `sendkey` is a key at the emulated
keyboard controller, so DirectInput games see it, and `vmctl.py hmp "sendkey
down 200"` holds a key for 200 ms. Game menus swallow keys during their
transition animations. RCAGENT's input paths for such games: 5.17.

**Ctrl+Alt+Del** opens Windows' Close Program dialog. While it is up
Windows 98 freezes ring 3, rcagent included, so only input from outside
(QEMU's keyboard) can close it (2026-11-13).

### 5.14 Seeing the screen

With the card passed through, the picture is on the card's own outputs,
and `vmctl.py shot` sees only QEMU's emulated VGA (`std` mode). The ways to
see it: a capture device on the card's digital output, `fbdump.py`
(exact pixels from VRAM), rcagent's screenshot (what GDI sees), and a
monitor (with a webcam for photos).

**A capture device** (a USB capture dongle on a DVI-I port through a
DVI-to-HDMI cable, a V4L2 device such as `/dev/video0`, 1920x1080 MJPEG
at 30 fps. The facts below are measured on the reference setup's
device, `docs/reference-setup.md` 5):

- **The card sees a screen only while the stream is open.** The device
  answers DDC (a 256-byte EDID) and shows up as connected only while its
  USB stream is open. Closed, nouveau sees both DVI-I connectors
  disconnected, and the VBIOS, which chooses outputs and modes from the
  EDID at POST and at each VBE mode set, drives the DAC only
  (2026-11-08). With the stream open at POST the VBIOS takes the digital
  output (VBE reports 28 modes in 5120 KB instead of 27 in 7552 KB),
  treats the sink as an HDMI display, and the colours arrive right.
- **`tools/vm/capd.py` holds the stream open** (the user service
  `w98nv50-capd`, installed with `tools/vm/capd-install.sh`, running
  from login, and `journalctl --user -u w98nv50-capd` shows its clients and
  re-plugs). It is the one reader of the device: it writes `latest.jpg`
  and fans the MJPEG frames out on `$CAP_DIR/stream.sock` (default
  `$XDG_RUNTIME_DIR/w98nv50-cap`, a tmpfs) to any number of clients,
  each of which loses a frame rather than holding up the others (90
  frames in 3.13 s to a test client, 2026-11-15). It checks the frames'
  size: after one host boot the dongle delivered 640x480 for the whole
  session although ffmpeg asked for 1920x1080 (the same JPEG tables as
  before: capview's window showed the upscaled small frames as heavy
  compression). Killing the reader gave 1920x1080 at once (2026-11-17).
  capd restarts a reader whose frames stay at another size for 2 s, at
  most three times in a row, and logs every change of size. To free the
  device for another program: `systemctl --user stop w98nv50-capd`.
  **Leave the device to capd** while it runs. The device takes one
  reader at a time.
- **`tools/vm/capview.sh`** is a window on capd's stream, to open and
  close at will. Without capd it reads the device itself (start it before
  the VM then) and keeps `$CAP_DIR/latest.jpg` current. Its `--no-window`
  keeps only the file (for benchmarks, 5.19. With capd running it does
  nothing), and its `--swap` puts swapped colour planes back in the window.
- **Re-plugging the dongle ends the reader.** `/dev/video0` is created
  anew. A reader without capd exits, and the card's PC then boots with
  that port empty ("no screen found", 2026-11-15). capd reads again
  after a re-plug. The capview window closes when its reader ends (ffplay
  `-autoexit`), and when the reader ended with "No such device" the
  script waits for the device and starts again (that path not yet seen
  run). After any re-plug: is a
  reader running (`fuser /dev/video0`, a fresh `latest.jpg`), then
  restart the card's machine, which reads the EDID at POST.
- **Latency**: the frames go to ffplay in NUT, undecoded, with their
  capture timestamps. A raw MJPEG pipe made ffplay play at its default
  25 fps against the dongle's 30, the pipe filled and the picture lagged
  about 0.9 s behind a mouse move the guest drew within 36 ms
  (2026-11-08). `-sync ext -framedrop` lets ffplay drop late frames.
- **`tools/vm/capshot.py out.png`** grabs one frame: from `latest.jpg`
  when it is under 2 s old (the first one written after the call), else
  from the device.
- **No signal for up to a second after opening**: the dongle sends its
  own "no signal" picture (flat grey 7, purple after the plane swap) even
  with the GTS 250 sending. Skipping 25 frames was too few, 35 enough, and
  sometimes the picture is there at once (2026-11-06). capshot skips 60
  frames by default (`--skip N`) and exits 3 when the frame is still the
  no-signal picture.
- **DVI RGB taken for YCbCr**: without the EDID handshake the VBIOS's
  DVI output carries no AVI InfoFrame and the dongle decodes the RGB as
  YCbCr: black arrives as RGB (0, 133, 0). The JPEG planes are the
  original channels, Y = G, Cb = B, Cr = R (R and B at half horizontal
  resolution, 4:2:2). The dongle has no colour-space control (v4l2 offers
  brightness, contrast, saturation, hue only) (2026-11-06). capshot.py
  puts the planes back only when the frame is not real YCbCr: when more
  than a tenth of its samples convert to RGB outside 0..255 (swapped
  planes do: black as Y, Cb, Cr = 0, 0, 0 gives R = -179). Mid greys fit
  both readings and give the same colours. `--raw` keeps ffmpeg's own
  conversion. Synthetic frames (black, dark blue, teal, colour bars,
  white) read right real and swapped, and a 0x000060 border from the
  card reads the same both ways (`docs/hw/display.md` "The capture
  device").
- **Limits of the picture**: the dongle's chroma processing smears
  single-pixel columns (the I-beam's 2-pixel stem reads grey 6c instead
  of 61), so thin features cannot be checked pixel-exact with it
  (2026-11-08), and a pure black
  border region of certain widths around a scaled picture makes it show
  "no signal" (the driver's border colour is 0x010101 for that reason,
  `docs/hw/display.md`). Frames are scaled to 1080 lines and
  JPEG-compressed: pixel tests and `fbdump.py` are the evidence, captures
  the overview.
- **A stream for a run**: a client of capd's socket
  (`tools/capture/capwatch.py` compares a box of every frame against a
  reference), or, without capd, `ffmpeg -f v4l2 -input_format mjpeg
  -video_size 1920x1080 -i /dev/video0 -vf fps=1 f%03d.jpg` (the frames
  need the plane swap when the VBIOS drives the output without the EDID).
- With the capture device as the card's only display, BIOS screens, the
  Windows startup menu and safe mode are visible (2026-11-07). On the VBE
  fallback path the scan line DirectDraw reports counts the panel's 1080
  lines, because the VBIOS scales to a native timing on the digital
  output (2026-11-06).

**When the capture device sits on another machine's card** (a bare-metal
PC's), `capshot.py` and capd show that machine's picture, not the VM's:
for the VM use RCAGENT's screenshot (`rcremote.py shot out.png`: GDI's
BitBlt of the desktop, which holds what the OpenGL ICD copied into it
too, 5.17) or `fbdump.py`. `dosbox-rt.sh`'s picture
check then judges the other machine's screen (2026-11-16).

**An analog monitor** (through a DVI-I-to-VGA adapter) is for people's
eyes and a webcam. A monitor that answers DDC with an EDID is found on
its connector. One that answers without an EDID is forced on under
nouveau with `echo on > /sys/class/drm/card1-DVI-I-1/status`
(2026-11-01). The very first native DAC run after plugging one in showed
no signal and could not be reproduced (most likely the monitor's input
scan or deep standby, 2026-11-08).

**Exact pixels from VRAM**: `tools/vm/fbdump.py ADDR W H PITCH BPP
out.png` reads a surface through the guest's page tables with QEMU's
`memsave` (BPP 16 = R5G6B5, 32 = X8R8G8B8). nv50core's BAR1 window is at
guest linear 0x80038000 = VRAM 0 in the VM, so a flip-chain buffer or a
render target at its logged `fpVidMem` comes out as it is in VRAM
(2026-11-03). The native desktop starts at VRAM 1 MiB, so the screen is
at the window's base plus 0x100000. `--phys` reads guest physical memory
(`pmemsave`), e.g. a VBE desktop in the card's BAR1 before rcagent runs.
For frames of a running benchmark that belong together, pause the VM per
sample: `hmp stop`, `memsave`, `hmp cont` (2026-11-08).

**A webcam** (`tools/vm/camshot.sh OUT.jpg [skip]`, `CAM=/dev/videoN`)
photographs the monitor: it sets fixed exposure and continuous autofocus
every time (the reference setup's webcam forgets its controls
after a USB reset) and skips 60 frames (about 2 s) for the autofocus: a
sharpness measure over DOS-box text gave 121 after 3 frames, 178 after
15, about 210 after 30, 302-307 after 60 or 90, and at most 190 with any
fixed focus (2026-11-02). For timing questions the webcam can record
video (30 fps, 33 ms exposure: `ddtest latch`, 2026-11-02). Watch the
host's disk space.

### 5.15 The QEMU monitor as a debugger

The HMP socket (`$MON`, `vmctl.py hmp ...`) is the main window into a hung
or misbehaving guest:

- `info registers`: where the guest CPU is (VMM looping, HLT in the APM
  BIOS, a ring-0 page-fault loop with constant CR2).
- `xp /Nx <addr>`: physical memory, including the card's BAR0 while
  Windows runs. Polled every ~2.6 ms it traced the VBIOS's EVO takeover
  during a DOS-box switch (2026-11-08), and every 20 s the fan registers
  (2026-11-06).
- `x /Nx <addr>`: guest linear memory (e.g. an import slot of the HAL).
  Scanning guest RAM found exception contexts after faults (2026-11-03).
- `memsave`, `stop`, `cont`: `fbdump.py`'s mechanism.
- `system_reset`: the only way out of some hangs. It resets the card too
  (4.4).
- `sendkey`, `mouse_move`, `mouse_button`, `mouse_set`, `info mice`,
  `change`/`eject`, `object_add`/`object_del`: input, media, devices.

`tools/vm/eipsample.py` samples the guest's EIP through the monitor for a
profile (tools.md). QEMU also listens for gdb on `127.0.0.1:1234` (local
only: the stub can read and write all guest memory).

### 5.16 Looking inside the guest's disk

    OUT=. tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT WINDOWS/SYSTEM.INI
    tools/vm/w9xreg.py SYSTEM.DAT 'class\display'

`vmget.sh` copies files off C: from a raw copy of the qcow2 (`qemu-img
convert -U`, then mtools at the 1 MiB offset). It works while the VM runs,
but a running guest's write cache is not on disk, so a file written in
this boot (a BOOTLOG.TXT after its first few KB) is garbage: shut the
guest down first. `w9xreg.py` prints the keys of a Windows 9x registry
file (CREG format, verified against the VM's SYSTEM.DAT, 2026-11-01)
whose path contains the substring, and with `--diff OLD NEW` what changed
between two such files, key by key. `regsnap.sh take DIR` (the VM off)
copies SYSTEM.DAT, USER.DAT, SYSTEM.INI, WIN.INI and the boot logs off
C: into a directory, and `regsnap.sh diff A B` shows what changed
between two takes: what Windows writes around a boot. For display drivers:
`Enum\PCI\VEN_10DE&DEV_0615...\Driver` names the `Class\Display\NNNN` key
(`0002` in the reference VM), whose `DEFAULT\drv` and `minivdd` are the
16-bit driver and the mini-VDD, and `Config\0001\Display\Settings` holds
the current `BitsPerPixel` and `Resolution`. In 16 colours Windows uses
`vga.drv` (the INF's `MODES\4\640,480` entry), not the installed driver,
and Display Properties then offers only the depths vga.drv allows (16,
256, High Color, and True Color only under nv50.drv).

**Windows on vga.drv after a failed display start**: when Windows stays
there and how the driver puts its mode back once are in
`docs/ddi/runtime.md` section 12 and `vxd/design.md`
section 6. By hand: choose High Color in Display Properties and restart,
or merge `install/nv50mode.reg`. Mode lists newer
than the installed INF can be added to the `Class\Display\NNNN\MODES` key with
regedit (1920x1080 and 1920x1200, 2026-11-08).

**Driver settings persist** in `HKLM\Software\W98NV50\nv50` across boots
(the VxD loads them, 12 boots in a row on 2026-11-13). ddtest and
d3d8test set vsync and frame-limit cases through the VxD, which stores
them, and put the settings back only when they reach their end, so a run
cut short leaves a case's value behind: check `nvset` before a benchmark.

### 5.17 Network, SMB and remote control with RCAGENT

The guest has a PCnet card on QEMU's user network (slirp, Windows 98's
built-in AMD PCnet driver). The host is 10.0.2.2 as the guest sees it.
The host cannot reach the guest except through a `hostfwd`.

**The SMB share** (`\\10.0.2.4\qemu`, the `$DEPLOY` directory):
`run-win98.sh` adds `smb=` when Samba is installed, but the guest side
(network client, mapping the share) is not set up. The transfer disk,
CD images and RCAGENT are the paths in use. Windows 98 needs SMB1 with
LANMAN/NTLM authentication, which current Samba disables (`server min
protocol = NT1`, `lanman auth = yes`, `ntlm auth = yes`, `client min
protocol = NT1`), and QEMU's built-in `smb=` cannot enable it. The way
would be an smbd of our own with its own smb.conf through `-netdev
user,guestfwd=tcp:10.0.2.4:139-cmd:smbd ...` (docs/open-points.md).

**RCAGENT** is a remote-control tool for Windows 98 machines with its
own repository, [github.com/oblakhh/RCAGENT](https://github.com/oblakhh/RCAGENT):
an agent on the Windows 98 machine (`rcagent.exe`), an optional input
VxD (`rcinput.vxd`) and a host client (`rcremote.py`). Everything about
the tool itself is documented there: building it or getting a release,
installing the agent, the token, every verb and exit code
([docs/usage.md](https://github.com/oblakhh/RCAGENT/blob/main/docs/usage.md)),
the wire protocol, security, how the input VxD works and the limits
([docs/design.md](https://github.com/oblakhh/RCAGENT/blob/main/docs/design.md)).
It is a test tool, not part of the driver and not in the kit. A user
installs it only for a test session a developer asks for, and only on
a private LAN, since it sends everything in clear text. What follows is how this project uses
it.

**What it does here.** It drives the reference VM and the test PC from
the host with nobody at the keyboard. The VM scripts start test
programs and wait for them through it (`glrun.sh`, `nvreg.sh`,
`run3dm.sh`, `dosbox-rt.sh`, `gl-dosbox.sh`, `poststate.py`, with
`cycle.sh` forwarding its port), `tools/remote/winupdate.sh` puts a new build on a
PC and restarts the PC into it, and `put`, `get` and `shot` move test
programs in and logs (`C:\NVLOG.TXT`, a game's own log) and screenshots
out. tools.md "Remote control" lists the scripts.

**Setting it up for this repository:**

1. Clone the RCAGENT repository and build it there with its `make`
   (MinGW and Open Watcom, as here). This repository finds the clone at
   `$RCAGENT_DIR`, default `../rcagent` next to this repository (a
   relative path counts from this repository's root). Set
   `RCAGENT_DIR` to the clone when working from a git worktree.
2. Make a token file on the host as RCAGENT's docs/usage.md "Install"
   says. The client's default token file serves the VM. A test PC gets
   a token file of its own, passed with `--key`.
3. `make win98` copies the agent's build (`rcagent.exe`, its `.reg`
   files, `rcinput.vxd`) into `install/out/bench` and so onto the VM's
   `D:\BENCH` (`tools/vm/package.sh`). In the guest, once: the token as
   `C:\RCAGENT.KEY`, then `D:\BENCH\RCAGENT.EXE /install /allow
   10.0.2.2` (the guest sees the host as 10.0.2.2).
4. The VM forwards the host's `127.0.0.1:$AGENT_PORT` to the agent's TCP
   9898 when `VM_AGENT_PORT` is set (`AGENT_PORT` in vm.conf, default
   9898, and `cycle.sh` sets it). Check:
   `tools/remote/rcremote.py --host 127.0.0.1 --port 9898 ping`.
5. A test PC gets the agent from the RCAGENT build or release with
   `RCAGENT.EXE /install /allow <the host's IP>` and the token in
   `C:\RCAGENT.KEY`, on a private LAN only (the agent's traffic is clear
   text). Then `tools/remote/rcremote.py --host <PC> --key <token file>
   ping`.

Every script calls the client through the shim
`tools/remote/rcremote.py`, which runs `$RCAGENT_DIR/host/rcremote.py`
with the same arguments ([tools/remote/README.md](../tools/remote/README.md)).
The reference VM's and the test PC's installs are in
[reference-setup.md](reference-setup.md) sections 3 and 4.

**Rules for driver tests.**

- **No `COMMAND.COM` in the VM**: no `run --shell` and no `run
  --capture`. Both run the command through `COMMAND.COM`, a DOS box, and
  DOS boxes in the VM can crash inside the VBIOS image and leave the
  guest at a blue screen until a reset (docs/open-points.md "Tools,
  tests and environment", the crashes inside the VBIOS image). Start the program itself with
  `run --wait` and read its result from `$DEBUGCON`, `$SERIAL` or its
  log file. The DOS box tests (`dosbox-rt.sh`, `gl-dosbox.sh`) start
  `command.com` on purpose, as the thing under test.
- **Input for DirectInput and full-screen DOS boxes** goes through the
  input VxD (`--vxd`) or QEMU's `sendkey`, not through the agent's
  default `keybd_event` path, which reaches only window messages
  (docs/ddi/runtime.md section 14). The VxD's mouse needs VMOUSE, which
  the VM has and the test PC has not (reference-setup.md section 4).
- **"Restart in MS-DOS mode" can cut the agent off**: after `win` at
  the prompt the test PC's network driver did not come back and the
  agent did not answer (the test PC, 2026-12-05). A
  test through that mode needs someone at the keyboard.
- **Pictures of full-screen programs** come from the capture device or
  `fbdump.py` (5.14). The agent's `shot` is what GDI sees.
- **One request at a time.** While a `run --wait` or a `wait` is under
  way the agent serves nothing else, screenshots included: give keys
  through `vmctl.py` meanwhile, or start the program without `--wait`.
- **Ending a program**: through its own menu where it has one. `kill`
  posts WM_CLOSE first and puts the desktop's mode back after a
  terminate (`--keep-mode` leaves it), which hides what a terminated
  DirectDraw program leaves to the driver (docs/ddi/runtime.md
  section 2). A program terminated in the middle of file I/O can freeze
  the guest (5.2), and a console program left running hidden holds up
  Windows' shutdown (5.9).

### 5.18 What the VM costs: speed and clocks

- **Set the guest's IDE disks to DMA**: Device Manager > Disk drives >
  each disk > Settings > DMA, restart. A new guest install needs it set
  again. In PIO mode installing 3DMark2000 wrote about 1 MB a minute
  (`rep outsw` to port 0x1F0), and Deus Ex's copy of a loaded save (8 MB
  into `Save\Current`) looked like a hang (docs/compat.md). With DMA an
  8 MB `rcremote put` takes 0.67 s to C: and 0.69 s to E: (about
  13 MB/s, the agent's network path included. Windows' write-behind may
  hide part of the disk time) (2026-11-18).
- **Guest clocks run slow under load.** On an idle guest QPC,
  `timeGetTime` and `GetTickCount` agree (3001 ms by QPC, 3002 by the
  others) and the head's line counter wraps 60 times per QPC second. Under
  Donuts' load the HAL's 600-flip statistics lines arrived 10.04 s apart by
  the host's clock but measured 9.66 s inside the guest, so Donuts' own
  frame counter showed 62 at 60 Hz (2026-11-02). Rates are judged on the
  line counter or the host's clock, not on guest time alone.
- **CPU reads of VRAM through BAR1 are slow under VFIO**: about 3 MB/s,
  about 1.3 us per 32-bit read. Writes go at about 100 MB/s uncached and
  about 2.9 GB/s with write-combining (2026-11-02, docs/hw/).
- **Trapped I/O**: every VGA port access is a VM exit. The VBIOS clears
  the screen through the banked 64 KB VGA window with `rep stosw`, and a
  1600x1200x32 VBE mode set took about a minute that way (nv50.drv sets
  the keep-memory bit, 2026-11-01). A 256-entry palette through the DAC
  ports took 8.4 ms (768 trapped OUTs, and 0.45 ms through the VxD,
  2026-11-02). VBE 4F07 with BL=0x80 takes 32 ms a call, a register read
  through the VxD (REG_PEEK) 1.35 us.
- **MTRRs**: Windows 98's MTRR.VXD answers STATUS_NOT_SUPPORTED
  (c00000bb) in the VM, so the VxD sets write-combining for BAR1 through
  the PAT (2026-11-02, docs/hw/). Why it refuses is not understood
  (docs/open-points.md).
- **The card runs at the VBIOS's boot clocks** (`docs/hw/card.md`
  "Clocks") under every driver of this project: nothing reclocks
  (2026-11-09). Benchmark numbers are relative to that.
- **A clock read from ring 3 is a PIT read.** Windows 98's
  `GetTickCount` ends in VMM's timer code, which latches and reads the
  PIT (ports 0x43, 0x40), each access a VM exit: about 14 us a call
  (inferred from a profile: nv50gl.dll's one `GetTickCount` a pushbuffer
  batch was 4.9 % of Unreal Tournament 2003's fly-by, 17.8 calls a frame,
  `eipsample.py`, 2026-11-16). Quake III, Quake 2 and Unreal Tournament
  436 spend 17, 25 and 6 % of their profiles in a second PIT routine of
  VMM's (their own clocks, by all appearance). A driver that reads the
  clock per draw or per batch pays it many times a frame here. On a PC a
  PIT access is an ISA cycle of about a microsecond (not measured on the
  test PC).
- **One vCPU.** QEMU sits at 100 % of a host core under load, with about
  20 % system time on the host (half the vCPU's time in the host kernel)
  (2026-11-10). `perf kvm stat` needs root (`perf_event_paranoid` 4).

### 5.19 Host load and benchmarks

Anything else running on the host moves the guest's benchmark scores:
the game tests of 3DMark2001 SE are CPU-bound in the single-vCPU guest and
partly GPU-paced, so they move with host load. Fill rate, polygon and
shader tests do not. Measured with one build on the reference host
(2026-11-10): 21755 3DMarks with a capture window's ffplay (about 45 %
of a core) and a remote desktop running, all four cores at the all-core
turbo, and 22969 with `capview.sh --no-window`, no remote desktop, the host
58 % idle. The high-detail game tests gained most (Lobby high +12 %,
Dragothic high +7 %, Car Chase high +8 %), the low-detail ones 0-4 %,
Nature 0. So, for any comparison:

- close every capview window (ffplay alone decodes 1080p30 MJPEG on a
  second core): the stream stays open in capd, which only copies frames
  (without capd: `capview.sh --no-window`),
- log out of any remote desktop, build nothing on the host, and record
  `top` during the game tests,
- `/proc/loadavg` below 0.5, noted with the results,
- compare builds back to back in one session on one boot, not against
  old numbers: three runs each and then the old build again,
- check `nvset` first (vsync and frame limit persist, 5.16).

The gates' vsync timing checks need the same quiet host: with `make`,
`make test` and `make win98` of another tree running on the host (four
jobs), `gates.sh` failed 16 ddtest checks (WaitForVerticalBlank, flip
rates per refresh) and 3 d3d8test present rates. The same build passed
both programs with the builds done (2026-11-15).

Benchmark procedures and results: testing.md 4.3.

### 5.20 Evidence outside the repository

Traces, logs and captures of a session (mmiotraces, stress logs,
debugcon/serial logs of a run, capture PNGs, fbdump frames) are kept
outside the repository, in a traces directory and under `$VM_DIR`. The
docs summarise them and cite them by date. Raw mmiotraces are large: what
is committed goes to `ref/dumps/` converted or compressed (`ref/README.md`).

### 5.21 Running Wine's test suites

Wine's ddraw and d3d8 tests cross-compile with MinGW, but several call
APIs Windows 98 lacks, mostly Unicode variants. Build them with `UNICODE`
off and stub what remains. If that is not enough, run them under KernelEx
in a second, clearly labelled VM image, not in the driver-test image,
since KernelEx patches system DLLs. Not done (docs/open-points.md).

### 5.22 Tracing the card's trapped accesses

QEMU traces every access of the guest to the parts of the card it does
not map into the guest: the 128-byte I/O window (BAR5: +0 and +4 enable
it, the MMIO address is written at +8, the data read or written at
+0xC), the legacy VGA ports (0x3B0-0x3DF) and the VGA memory window
(0xA0000-0xBFFFF). The VBIOS's INT 10h code runs in V86 mode under
Windows and reaches the card only through the I/O window and the VGA
ranges, so all its accesses during a mode set are in the trace (VM,
2026-12-03). BAR0 and the framebuffers are mapped and not traced, unless
the card is started with `x-no-mmap`, which makes every access trap (the
framebuffer's too: Windows slows down accordingly).

- `VM_TRACE=<file>` (run-win98.sh) starts QEMU with `-trace file=<file>
  -msg timestamp=on`: the log backend writes to the file, each line with
  its time, and no event is on yet. `VM_TRACE_NOMMAP=1` adds `x-no-mmap`.
- `tools/vm/vbetrace.py on` switches the events on through the monitor:
  `vfio_region_read`/`_write` (the BARs that trap), `vfio_vga_read`/
  `_write` (the VGA ports and memory), and `memory_region_ops_write`
  (every write to an emulated device). The last one brings the guest's
  own log into the trace, character by character, in order with the
  card's accesses: port 0xE9 (`isa-debugcon`: nv50.drv, the HAL, the test
  programs) and COM1 (the VxD). `vbetrace.py off` switches them off.
  Every emulated write is traced while they are on, so they are switched
  on just before the part to trace.
- `vbetrace.py marks <file>` lists the log lines found in the trace,
  `vbetrace.py cut <file> FROM TO` decodes what lies between the first
  line matching FROM and the next matching TO: the I/O window as register
  reads and writes with their values and counts, the VGA registers by
  index (CRxx, SRxx, GRxx), and each I2C port's register (0xe138,
  0xe150, ...: SCL bit 0, SDA bit 1) as transactions (START, the bytes
  with ACK or NAK, STOP). `--all` lists every access in order.

## 6. A bare-metal test PC

Optional, and where the driver meets real hardware: a PC with a PCIe x16
slot for the card, a CPU with SSE2 and Windows 98 SE on its own disk (a
second disk, or a disk image you can restore). The project's test PC and
what it took to get PCI cards working on its board are in
[reference-setup.md](reference-setup.md) and `INSTALL.md`
section 2.

- **The kit**: `make baremetal` (build.md) makes
  `install/out/baremetal/W98NV50/` and a zip. The guide `INSTALL.md`,
  shipped as `INSTALL.TXT`, covers the backup, the BIOS settings (Init
  Display First: PEG, the onboard graphics off, SATA mode unchanged, COM1
  either way, legacy USB keyboard on, no suspend to RAM), the
  installation through the INF, the first start, the log, the way back
  to VGA, and updates through `INSTALL.BAT` from the DOS prompt.
- **The log** on a PC lives in the VxD's ring (`LogTo` automatic: port
  0xE9 does not read back 0xE9 there). The tool `NVLOG.EXE` writes it to `C:\NVLOG.TXT`, and
  `NVLOG /follow` from the StartUp folder keeps it through a hang
  (`C:\NVLOG.1` after the restart). `LOGCOM1.REG` (`LogTo` 7) adds COM1
  for a null-modem cable: 115200 baud, 8N1, no flow control, e.g.
  `picocom -b 115200 /dev/ttyUSB0 | tee nv50.log` on the host. Hardware:
  a COM port (or header bracket) on the PC, a USB-to-serial adapter on
  the host and a null-modem cable. The null-modem link is untried
  (docs/open-points.md).
- **Remote control over the LAN**: RCAGENT, not in the kit, set up and
  used as 5.17 says (step 5 for a PC). Input that RCAGENT cannot give,
  the BIOS, the F8 menu and DOS, needs hands or a USB keyboard the host
  drives (5.13). New driver files go in through
  `tools/remote/winupdate.sh` (WININIT.INI's `[rename]` and a restart,
  tools.md).
- **Seeing its screen**: the capture device on the PC's card (5.14),
  `rcremote shot` for what GDI sees. Full-screen programs need the
  capture device or a camera.
- **What differs from the VM**: INSTALL.md section 10 lists
  the places where trouble on another PC is most likely: the card
  POSTed by the board's BIOS and the VBIOS's output choice there,
  write-combining through MTRRs or PAT on that CPU, more memory than the
  VM's 512 MB (`MaxPhysPage=20000` under `[386Enh]` limits Windows to
  512 MB if mappings fail), the card's interrupt shared with real
  devices, and the memory log itself.
