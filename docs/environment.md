# Development environment

Here you set up a Linux PC that runs the driver's core on the card and
passes the card through to a Windows 98 SE virtual machine, and
optionally a real test PC. "The short path" takes you from a bare host
to a guest running the driver in five steps. The numbered sections
after it hold the details and the pitfalls. What hardware you need and
which firmware settings matter is in [hardware.md](hardware.md), the
build targets in [build.md](build.md), the tests in
[testing.md](testing.md) and the scripts in [tools.md](tools.md).

Paths, addresses and devices come from `tools/vm/vm.conf`, which every
VM script sources. Edit it for your machine. The VM's files live in
`$VM_DIR` (default `~/win98`), and the sections below name them by their
vm.conf variables (`$GPU_BDF`, `$DISK`, `$SERIAL` ...).

## The short path

You need a host as [hardware.md](hardware.md) section 2 describes, with
a supported card and a screen on it, Ubuntu 26.04 or a distribution
with the same packages, and a Windows 9x QuickInstall ISO (5.3).

1. **Firmware, kernel, packages.** In the firmware: VT-d on, Secure
   Boot off, internal graphics on. Add the kernel arguments of 3.2 and
   reboot. Then:

       sudo apt install build-essential python3 pciutils driverctl \
         qemu-system-x86 qemu-utils mtools dosfstools xorriso \
         gcc-mingw-w64-i686-win32
       sudo usermod -aG kvm $USER
       sudo mkdir -p /opt/watcom
       curl -L https://github.com/open-watcom/open-watcom-v2/releases/download/Current-build/ow-snapshot.tar.xz \
         | sudo tar xJ -C /opt/watcom
       make && make test && make win98

   Check: `mokutil --sb-state` says disabled, `sudo dmesg | grep -i
   dmar` shows the IOMMU enabled, `make test` ends with "all tests
   passed". Details: 3.1 to 3.4.

2. **The card to vfio-pci.** Write the card's and the integrated
   graphics' addresses (`lspci -nn`) into `GPU_BDF` and `IGPU_BDF` in
   `tools/vm/vm.conf`. If they differ from the defaults
   (`0000:01:00.0`, `0000:00:02.0`), edit the places 3.5 names
   first. Then, with your card's address:

       sudo driverctl set-override 0000:01:00.0 vfio-pci
       sudo tools/vm/host-setup.sh
       sudo reboot

   Check: `ls /sys/bus/pci/devices/0000:01:00.0/iommu_group/devices`
   shows the card alone (with its root port), `build/nv50tool info`
   runs as your user and exits 0, and `make hw-test` ends with "hw tests
   passed". A card the firmware left cold reads "VRAM 0 MB": run
   `build/nv50tool post` once first. Details: 3.2, 4.1, 4.5,
   [testing.md](testing.md) 2.

3. **The VM.** Make the disks, install Windows 98 SE in a window, then
   start it with the card passed through and your own keyboard and
   mouse (set `VM_KBD` and `VM_MOUSE` in vm.conf first, 5.13):

       tools/vm/make-transfer.sh
       xorriso -osirrox on -indev QI.iso -extract /bzImage.cd ~/win98/bzImage.cd
       VM_DISPLAY=gtk VM_INPUT=window tools/vm/run-win98.sh install QI.iso ~/win98/bzImage.cd
       VM_DISPLAY=gtk VM_INPUT=window tools/vm/run-win98.sh std
       sudo setfacl -m u:$USER:rw <keyboard> <mouse>
       VM_INPUT=evdev tools/vm/run-win98.sh

   Both Shift keys switch keyboard and mouse between host and guest.
   Follow 5.3 through its fifth step: DirectX 9.0c, VBEMP on the card,
   COM1 disabled, the boot menu, DMA for the disks. Check: Windows 98
   boots to its desktop on the card's screen, and `qemu-img snapshot -l
   ~/win98/win98.qcow2` lists `p2-base`. Details: 5.2 to 5.7.

4. **The driver, once through its INF.** With the guest shut down:

       make win98 && make deploy

   Start the VM, and in the guest install `D:\NV50\NV50.INF` through
   Display Properties > Settings > Advanced > Adapter > Change > Have
   Disk. Add the dev loop's line to `C:\AUTOEXEC.BAT`:

       if exist D:\DEVCOPY.BAT call D:\DEVCOPY.BAT

   Check: after the restart `~/win98/serial.log` holds nv50core.vxd's
   lines and `~/win98/debugcon.log` a line `PhysicalEnable: continue
   with ...`. Take a snapshot with the VM off. Details: 5.3, 5.9, 5.10.

5. **The dev loop.** From now on one command builds, copies and
   restarts the guest:

       make win98 && tools/vm/cycle.sh

   Check: it ends with "cycle.sh: driver up: rc=0". Without
   `$VM_DIR/dx81samples.iso` set `VM_CD` to an ISO you have, or QEMU
   does not start. Details: 5.10.

Next, as you need them: a capture device to see the card's screen from
the host (5.14), RCAGENT to drive the guest from scripts (5.17),
reference dumps under nouveau (4.6), a test PC (section 6).

## 1. What a setup needs

[hardware.md](hardware.md) lists the parts and why. Optional: an
external USB keyboard and mouse the host drives (USB id 1209:0001, a
device outside this repository, 5.13), and RCAGENT (5.17).

## 2. Host firmware

The firmware settings, "Init Display First: IGP" among them, are in
[hardware.md](hardware.md) section 2. The scripts are tested on an
Intel host whose display runs on the CPU's integrated graphics, which
is then the boot VGA (`boot_vga` in sysfs reads 1). On an AMD host use
`amd_iommu=on` (3.2). On a host whose display is a second discrete card
the iGPU steps (`IGPU_BDF`, its VGA decode, 5.7) do not apply, but that
card still has to leave the legacy VGA range alone while the VM runs.

## 3. Host operating system

The scripts are tested on Ubuntu 26.04 LTS with GNOME. Other
distributions work with the same packages under their names. The
scripts assume `update-initramfs`, dracut's configuration directory and
GNOME's mutter (4.1, 4.2).

### 3.1 Secure Boot off

With Secure Boot on, Ubuntu locks the kernel down, and lockdown refuses
mmiotrace and the register reads of envytools' `nva` tools (they mmap
`/sys/bus/pci/.../resource0`). The reference dumps and traces need both
(4.6). Check:

    mokutil --sb-state                     # SecureBoot disabled
    cat /sys/kernel/security/lockdown      # [none]

### 3.2 Kernel arguments and the IOMMU

    sudo sed -i 's/^GRUB_CMDLINE_LINUX_DEFAULT="\(.*\)"/GRUB_CMDLINE_LINUX_DEFAULT="\1 intel_iommu=on iommu=pt vfio-pci.disable_idle_d3=1"/' /etc/default/grub
    sudo update-grub && sudo reboot
    cat /proc/cmdline                      # the three arguments are there
    sudo dmesg | grep -i dmar              # DMAR: IOMMU enabled
    lspci -nn | grep -i nvidia             # the card's address, e.g. 01:00.0 ... [10de:0615]
    ls /sys/bus/pci/devices/$GPU_BDF/iommu_group/devices   # the card (and its root port) only

On an AMD host write `amd_iommu=on`. Put the card's address into
`GPU_BDF` in vm.conf (with the `0000:` domain), and the iGPU's into
`IGPU_BDF`. vfio-pci takes the whole IOMMU group, so a card that shares
its group with other devices needs another slot. `vfio-pci.disable_idle_d3=1`
keeps the idle card out of D3hot: a precaution for the POST state, not a
measured need.

### 3.3 Packages

The short path's step 1 installs what every setup needs. The rest, by
purpose:

    # debugging, the capture comparisons, envytools' build
    sudo apt install clang cmake ninja-build git gdb python3-pil python3-pytest \
      libpciaccess-dev libxml2-dev flex bison zlib1g-dev pkg-config
    # the monitor socket by hand, a serial cable, the GRUB ISO of vbe-modes.sh
    sudo apt install seabios socat picocom libguestfs-tools grub-pc-bin grub-common
    # a capture device and a webcam
    sudo apt install ffmpeg v4l-utils

`i686-w64-mingw32-gcc --version | head -1` must end in `-win32`
(build.md "Requirements" says why). libguestfs cannot read Ubuntu's
root-only `/boot/vmlinuz`, so the VM scripts use `qemu-img convert` plus
mtools instead. Samba matters only for the SMB share (5.17).

### 3.4 Open Watcom, envytools, reference sources

Open Watcom 2 is the `ow-snapshot.tar.xz` of an open-watcom-v2 GitHub
release, unpacked into `/opt/watcom` (the short path's step 1). The
makefiles find it there or at `$WATCOM`. By hand it needs the
environment of build.md "The Windows 98 side". The snapshots the
toolchain facts were measured with are in [toolchain.md](toolchain.md)
"Versions".

The reference clones and the envytools build (`nvapeek`, `nvbios`,
`envydis`, `demmio`) are in build.md "Reference sources and pins". Not
in the repository: the Windows 98 and DirectX 8 DDKs, the card's VBIOS
image (5.8), traces and captures (5.20).

### 3.5 Root access

You run the one-off `sudo` commands (kernel arguments, packages,
`host-setup.sh`) by hand. Everything recurring goes through exact-match
sudoers rules that `sudo tools/vm/host-setup.sh` installs in
`/etc/sudoers.d/w98nv50` (checked with `visudo -cf` first; the list is
step 4 of the script's header): the two driverctl switches, `modprobe
nouveau`, `igpu-vga.sh`'s two `setpci` lines, the root helpers
`w98nv50-gpu-bind` and `w98nv50-igpu-vgamem` (4.3, 5.7), which it
installs in `/usr/local/sbin`, and `/usr/local/sbin/nvapeek`, a
root-owned copy of envytools' `nvapeek` you install by hand: `sudo
install -m 755 ref/envytools/build/nva/nvapeek /usr/local/sbin/`.

**On a host whose addresses differ from the defaults**, edit three
places before you run host-setup.sh: `BDF=` in
`tools/vm/w98nv50-gpu-bind`, `DEV=` in `tools/vm/w98nv50-igpu-vgamem`,
and the card's address in host-setup.sh's two driverctl sudoers lines.
The root helpers fix their address in the file on purpose, so no caller
can point them at another device. Everything else takes vm.conf, with
one exception: `tools/vm/cycle.sh` waits for `/dev/vfio/2` to be free
before it restarts the VM, the card's IOMMU group on the tested host.
If `readlink /sys/bus/pci/devices/$GPU_BDF/iommu_group` ends in
another number, change it there too. Otherwise the wait does nothing
and the restart may need one of cycle.sh's retries.

## 4. The card on the host: vfio-pci and nouveau

The host's display stays on its own graphics. The card is on vfio-pci
(`nv50tool`, `shader-gpu`, `gl-gpu`, the VM) or on nouveau (reference
dumps and traces), and it boots on vfio-pci.

### 4.1 Setup, once

    sudo driverctl set-override $GPU_BDF vfio-pci   # saves /etc/driverctl.d/pci-<card> and binds the card
    sudo tools/vm/host-setup.sh                     # then reboot, or at least log in again

`host-setup.sh` is idempotent and needs `sudo` from your own account (it
refuses without `SUDO_USER`). It does six things:

1. **nouveau is not auto-loaded** (a modprobe blacklist, left out of
   the initramfs). `modprobe nouveau` still works.
2. **driverctl's boot hook runs.** Ubuntu 26.04's driverctl 0.115-2build1
   installs its udev rule and unit at `/` (`/rules.d/05-driverctl.rules`,
   `/driverctl@.service`), where neither udev nor systemd looks, so the
   saved override is not applied at boot. host-setup.sh copies both to
   `/etc`. Even a working hook runs after module autoload: hence step 1.
3. **`/dev/vfio/<group>` belongs to group `w98nv50`**, and you join it,
   so `nv50tool` runs as your user. The tools also need a
   `RLIMIT_MEMLOCK` (`ulimit -l`) large enough for their pinned pages:
   too small, and the core logs `pinned: MAP_DMA: ... (RLIMIT_MEMLOCK?)`.
4. **sudoers and the two root helpers** (3.5).
5. **The external USB keyboard and mouse** (USB 1209:0001) belongs to
   group `w98nv50`, so QEMU can pass it to the guest (5.13).
6. **GNOME's mutter leaves the card's DRM device alone** (4.2).

### 4.2 Keeping GNOME off the card

GNOME's mutter opens every DRM device it finds, the card too while
nouveau has it, and a switch back to vfio-pci then blocks until the
session lets go. host-setup.sh step 6 tags the card
`mutter-device-ignore` in `/etc/udev/rules.d/61-w98nv50-gpu.rules`. Log
out and in once, then check with `udevadm info
/dev/dri/by-path/pci-$GPU_BDF-card | grep TAGS`. `DRI_PRIME=1 glxgears` still renders on nouveau,
which the reference traces use. If the rule does not take, do the
nouveau steps from a text console (`sudo systemctl isolate
multi-user.target`, back with `graphical.target`).

### 4.3 Switching drivers

    tools/vm/switch-gpu.sh nouveau     # modprobe nouveau, bind it
    tools/vm/switch-gpu.sh vfio        # back to vfio-pci

`switch-gpu.sh` runs the root helper `w98nv50-gpu-bind`, which writes
`driver_override`, unbinds and probes, because driverctl's
`unset-override` does nothing on kernel 7.0. It refuses while any QEMU
runs. After a reboot the card is on vfio-pci again. nouveau's unbind
logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4`: its own kernel
channel on its way out.

While you work on the card, watch the host's kernel log in a second
terminal (`journalctl -kf`): AER lines mean bad MMIO, and `DMAR: [DMA
Read/Write] ... fault addr` means the GPU used an IOVA nobody mapped, a
core bug: stop there.

### 4.4 What the card keeps, and what resets it

The register values behind this list are in
[hw/basics.md](hw/basics.md) "POST and reset behaviour" and
[hw/display.md](hw/display.md) "What survives the VM's POST".

- **vfio-pci's bus reset does not reset the G92 core**, and the POST
  state survives it. `reset_method` reads `bus`: leave it. A card that
  lost its POST shows VRAM 0 or nonsense in `nv50tool info`.
- **Every QEMU start and `system_reset` POSTs the card again** over what
  the last driver left in the core. After nouveau the card stays POSTed
  until the host reboots.
- **After a killed VM session BAR1 and BAR3 can be in VM mode**
  (0x1708/0x170c set). `nv50_core_open` puts both back to linear, so
  `make hw-test` passes right after a VM session. So does one nouveau
  bind. Until then the guest's BAR1 or BAR3 window read from outside
  (the monitor's `xp`/`pmemsave`, a DOS program's VBE framebuffer)
  returns zeros and latches a fault nothing acks. BAR0 is safe, and
  `tools/vm/poststate.py` checks the two registers before it reads.
- **PMC_INTR_EN (0x140) survives the bus reset and the POST.** Armed,
  the card asserts its line as soon as any source is pending (4.5). The
  VxD disarms it at a shutdown and `nv50tool` at its open and end: only
  a killed owner (QEMU, a tool in a hold) leaves it armed.
- **A display mode outlives `nv50tool`**: vfio's release does not reset
  PDISPLAY.
- **No FLR.** A wedged card needs a rebind, failing that a host reboot.

### 4.5 Recovering the card

The rows keep their order: other documents cite them by number.

| Symptom | Cause | Recovery |
| --- | --- | --- |
| Linux tools read wrong VRAM after a VM session | BAR1/BAR3 left in VM mode (4.4) | none: `nv50_core_open` resets them. Else one nouveau bind |
| Windows froze after the VxD's init on every boot, `irq 16: nobody cared` on the host | a card interrupt pending with PMC_INTR_EN on across the POST, after QEMU was killed early in a boot. A current driver disarms at its open, so this shows as the next row | as the next row. Do not kill QEMU during the first seconds of its boot |
| Windows stops about 11 s into its boot, nv50.drv does not start. `grep vfio /proc/interrupts` counts some 53000 interrupts a second, and after `hmp quit` the kernel logs `Disabling IRQ #16` | a PMC source pending with PMC_INTR_EN left at 1 by a killed owner (`nv50tool peek 100` shows it). Neither the bus reset nor the POST clears it | wait: the VxD's open ends the storm (desktop after about 278 s). Faster: `vmctl.py hmp quit`, any `nv50tool` command (`disp-init` also acks the source), start the VM. `nv50tool storm-state` makes the state for a test |
| The display engine busy for good after Linux-side `disp-*` experiments, nouveau's probe fails too ("core827d allocation failed: -16") | a dropped supervisor stage left the core channel busy (`0x610200` = `0x8f0d0008`) | `nv50tool disp-reset`, then `nv50tool post --part unknown,dcb`. Or `nv50tool --force post` |
| The first `native-set` of a session finds the engine wedged (0x6194e8 = 0x803, head 0 at 800x525) | the state a FULL release leaves on Linux | one `nv50tool disp-init`, not `post --force`. Linux only: in the VM the VBIOS answers the handover |
| The VM stops in the card's option ROM at boot: no signal, the CPU in real mode at 0000:0003 | seen once, most likely the iGPU's VGA memory decode (two rows down) | `vmctl.py hmp quit`, then a fresh start |
| A full-screen DOS box or a text mode shows sparse dots instead of letters, no boot logo | the host iGPU claims 0xA0000-0xAFFFF (5.7) | `run-win98.sh` clears it at every start. By hand: `hmp stop`, `igpu-vga.sh vgamem-off`, `hmp cont`, restart the guest |
| The second Alt+Enter of a session ends in an invisible blue screen ("fatal exception 0D at C000:FFFF", readable with `nvapeek -t rawmem -b 1 b8000 fa0`). A shutdown after a DOS box does not power off | the VBIOS image at 0xC0000 overwritten by the VDD's blank fill (5.7) | `romguard.py` running (`$VM_DIR/romguard.log`). Without it `hmp quit` and a fresh start |
| Anything else | | rebind (switch-gpu.sh both ways), or a host reboot |

What `make hw-test` needs of the card: testing.md 2.1.

### 4.6 Reference dumps and traces under nouveau

Rule 5 of [CONTRIBUTING.md](../CONTRIBUTING.md) "What the code relies
on" wants nouveau's register state and sequences before the driver's
code runs on a part of the card. With the card on nouveau (`switch-gpu.sh
nouveau`):

- **Register dumps**: `tools/linux/nouveau-dump.sh OUT` reads
  `nv50tool dump`'s ranges with `nvapeek` (3.5, lockdown off) and
  converts them to its format, so the two diff line by line. Name the
  files `<date>-<state>.txt` in `ref/dumps/` (`ref/README.md`). nouveau
  then logs `bus: MMIO read of ... FAULT` for PFB 0x100000-0x100fff:
  benign. Worth recording for every new card: `nvapeek 0` (BOOT0),
  `nvapeek 1540` (the unit mask), `nvapeek 10020c` (VRAM size).
- **A monitor without EDID** gets no mode from nouveau: `echo on >
  /sys/class/drm/card1-DVI-I-1/status` forces the analog encoder.
- **mmiotrace**: `sudo tools/linux/mmiotrace-nouveau.sh OUT`, with the
  card on vfio-pci first (mmiotrace sees only mappings made after it is
  on). The kernel needs `CONFIG_MMIOTRACE=y`. The script runs `kmscube`
  for 5 s and checks that no event was dropped
  ([tools/linux/README.md](../tools/linux/README.md)). All but one CPU
  go offline while it runs. **Do not stream `trace_pipe`**: a reader
  there lost chunks of a trace without a mark. nouveau uploads the
  context program when a GL program first uses PGRAPH, not at bind.
- **Keep raw traces out of git.** Commit `mmt2trace.py convert` output,
  or a compressed copy under `ref/dumps/`. Decode a VBIOS with
  `ref/envytools/build/nvbios/nvbios <rom>` (5.8).

## 5. The Windows 98 SE virtual machine

The VM is plain QEMU started by `tools/vm/run-win98.sh`, not libvirt:
`x-vga=on` needs raw QEMU options anyway, and a script is easier to
change. One vCPU, 512 MB.

### 5.1 Configuration: vm.conf

| Variable | Default | What |
| --- | --- | --- |
| `GPU_BDF` | `0000:01:00.0` | the card (`lspci -nn \| grep -i nvidia`) |
| `IGPU_BDF` | `0000:00:02.0` | the host's integrated graphics, whose VGA decode is off during a VM run |
| `VM_DIR` | `~/win98` (environment overrides) | where the VM's files live |
| `DISK` | `$VM_DIR/win98.qcow2` | C: |
| `TRANSFER`, `TRANSFER_MT` | `$VM_DIR/transfer.img`, `$TRANSFER@@1M` | D:, and its mtools address (FAT32 at 1 MiB) |
| `GAMES`, `GAMES_MT` | `$VM_DIR/games.img`, `$GAMES@@1M` | E: |
| `GAMES_SRC`, `GAMES_SIZE` | `~/Games` (environment overrides), 16 (GiB, sparse) | what `make-games.sh` copies |
| `ROM` | `$VM_DIR/gts250.rom` | the card's option ROM for QEMU (5.8). `VM_ROM=<file>` in the environment names another card's |
| `SERIAL` | `$VM_DIR/serial.log` | COM1 |
| `DEBUGCON` | `$VM_DIR/debugcon.log` | port 0xE9 |
| `MON` | `$VM_DIR/mon.sock` | QEMU's HMP monitor socket |
| `MEM` | 512 | MB. Windows 98 is happiest at or below 512 MB |
| `DEPLOY` | `tools/vm/deploy/` in the repository | exported as `\\10.0.2.4\qemu` |
| `OUT` | `tmp/vm` in the repository (`VM_OUT` overrides) | logs and captures of the test scripts |
| `AGENT_PORT` | 9898 (`VM_AGENT_PORT` overrides) | the host port forwarded to the guest's rcagent |
| `VM_KBD`, `VM_MOUSE` | `/dev/input/by-path` or `by-id` paths. The keyboard defaults to the PS/2 one, else the first USB keyboard. Set the mouse for your host | for `VM_INPUT=evdev` |
| `VM_GRAB_TOGGLE` | `shift-shift` (or `ctrl-ctrl`, `alt-alt`, `meta-meta`, `scrolllock`, `ctrl-scrolllock`) | keys that switch evdev input between host and guest |
| `VM_SOUND` | `sb16` (or `none`) | a Sound Blaster 16 and AdLib (5.12) |
| `VM_CPU` | `pentium3,+sse2` | QEMU's `-cpu`. Plain `pentium3` tests the HAL refusing to load without SSE2 |

### 5.2 Disks

    tools/vm/make-transfer.sh      # $DISK (8 GB qcow2) and $TRANSFER (2 GiB raw), once
    tools/vm/make-games.sh [src]   # $GAMES from $GAMES_SRC (VM off)

| IDE slot | Drive | Image | Notes |
| --- | --- | --- | --- |
| primary master | C: | `$DISK` | qcow2, offline snapshots (5.5) |
| primary slave | D: | `$TRANSFER` | raw, one FAT32 LBA partition at sector 2048, label TRANSFER: Windows 98 ignores an unpartitioned fixed disk. Host side: `mcopy -i "$TRANSFER_MT" file ::/` |
| secondary master | E: | `$GAMES` | 16 GiB sparse FAT32, a copy of `$GAMES_SRC` without CD images, attached when the file exists |
| secondary slave (`ide1-cd1`) | F: | `$VM_DIR/cd.iso` or empty | CD drive (5.11) |

**Transfer disk rules.** Move files only while the VM is off: a running
Windows keeps D:'s directory cached and does not see files added from
the host. Two exceptions: an in-place overwrite of a file of the same
size (`dd conv=notrunc` at the offset `mshowfat` gives), and the dev
loop (5.10), where the guest restarts before it reads D: again. Guest
tools that hand files back (the hello loader, nvinfo) write them to D:.

**Games disk.** The guest writes only to the copy. Rebuilding the image
discards what the guest wrote, and `make-games.sh` refuses while a VM
has it attached. **Add large files from the host, with the VM off**
(`mcopy -i "$GAMES_MT" -s -o -Q DIR ::/`): inside the guest, writing
hundreds of MB to E: stalls Windows for minutes (2026-11-16, the disks
then in PIO mode, 5.18), and on Windows 9x killing a process in the
middle of file I/O can freeze the whole system.

### 5.3 Installing Windows 98 SE (Windows 9x QuickInstall)

Use Windows 9x QuickInstall v1.1.0 (oerg866), variant "Windows 98SE
(Patched, Stock Installation, DirectX 6.1a)", with its extras folder
copied (3DMark 99/2000/2001 and other tools land on C:). The patched
build needs no patcher9x under KVM, and the setup CABs land in
`C:\WINCD`, so Windows finds its drivers without a CD.

**Its El Torito loader hangs under SeaBIOS** (a division by zero in its
progress bar), so QEMU boots the installer kernel directly, with the
ISO as CD:

    xorriso -osirrox on -indev <quickinstall.iso> -extract /bzImage.cd "$VM_DIR/bzImage.cd"
    VM_DISPLAY=gtk VM_INPUT=window tools/vm/run-win98.sh install <quickinstall.iso> "$VM_DIR/bzImage.cd"

The kernel gets `-append "${INSTALL_APPEND:-tsc=unstable libata.dma=7
noapic acpi=off}"`, what the ISO's boot prompt passes. In the
installer: [DISK] > sda > wipe > cfdisk (one primary FAT32 LBA
partition, bootable, write), [INSTALL] > sda1. After "installation was
successful", stop QEMU (the `-kernel` boot would repeat) and boot from
disk with `run-win98.sh std`. The first boot detects hardware, reboots
once and asks about the daylight-saving clock. Snapshots `qi-installed`
(after the copy) and `win98-base` (after the first boot). Then, in
order:

1. **DirectX 9.0c** (4.09.0000.0904) from the ISO's
   `extras/MsUpdate/DirectX9C.zip`, unpacked on the host and run from
   D:. Snapshot `dx9c`.
2. **The card passed through** (`run-win98.sh`, 5.6). Windows finds it
   as "Standard PCI Graphics Adapter (VGA)" at 640x480x4. Install VBEMP
   from `D:\VBEMP` (`vbemp.inf` and `vbemp.cab` from the ISO's
   `driver.ex`) through Display > Settings > Advanced > Adapter > Change
   > Have Disk, then True Color (32 bit) at 1024x768. Snapshot
   `clean-install`.
3. **COM1 disabled** in Device Manager (Ports > COM1 > "Disable in this
   hardware profile"), so Windows' serial driver leaves it to the VxD.
4. **The boot menu** in MSDOS.SYS (5.9). Snapshot `p2-base`.
5. **DMA for the IDE disks** (5.18).
6. nv50 from `D:\NV50\NV50.INF` (Have Disk, or
   `tools/vm/install-display.sh 'd:\nv50'`), and the dev loop's
   `AUTOEXEC.BAT` line (5.10).

3DMark2000 v1.1 is the extras' `Tools/3DMARK00.exe` ("Purchase Later"
at the registration step), and 3DMark2001 SE is there too. **From a
Windows 98 SE CD instead** (untried): `run-win98.sh install
win98se.iso`, then JHRobotics' patcher9x, DirectX and VBEMP.

### 5.4 Driving the installer and the desktop blind

Without a window (`VM_DISPLAY=none`, the default), `tools/vm/vmctl.py`
takes screenshots of the emulated VGA (`shot x.png`, only with `-vga
std`) and sends keys over the monitor socket. Restart: `vmctl.py keys
ctrl-esc`, `u`, `r`, `ret`. Display Properties opens with `control
desk.cpl` from the Run dialog. What trips you up:

- Alt+letter shortcuts work in some dialogs only (Display > Advanced
  needs Tab). Ctrl+Tab switches property-sheet tabs.
- "Keep this setting?" answered with Y through QEMU's sendkey reverts
  the mode. "Restart with the new settings" keeps it.
- The Run dialog completes a typed command from its history: send
  Delete before Enter.

### 5.5 Snapshots

Offline snapshots of `$DISK` are the undo button. Take and restore them
only with the VM off (`qemu-img snapshot -l|-c NAME|-a NAME "$DISK"`):
live `savevm` does not work with a passed-through device. The chain of
5.3 (testing.md 3.4 starts from `clean-install`):

| Snapshot | State |
| --- | --- |
| `qi-installed` | QuickInstall's copy done |
| `win98-base` | after the first boot |
| `dx9c` | DirectX 9.0c installed |
| `clean-install` | VBEMP at 1024x768x32 on the passed-through card |
| `p2-base` | `clean-install` plus COM1 disabled and the boot menu, after a clean power-off. The base for installing nv50, without the dev loop's AUTOEXEC.BAT line |

Take a named snapshot after a clean Start > Shut Down whenever the guest
has gained something worth keeping.

### 5.6 Starting the VM: run-win98.sh

    tools/vm/run-win98.sh                          # the card passed through as the primary VGA
    tools/vm/run-win98.sh std                      # QEMU's standard VGA, card untouched
    tools/vm/run-win98.sh install <iso> [kernel]   # installer on standard VGA (5.3)

| Variable | Values | Effect |
| --- | --- | --- |
| `VM_DISPLAY` | `none` (default), `gtk`, ... | QEMU's `-display`. Without a window you drive the VM through the monitor socket |
| `VM_INPUT` | `tablet` (default), `window`, `evdev` | how keyboard and mouse reach the guest (5.13) |
| `VM_NETHID` | `1` (default), `0` | an external USB keyboard and mouse (USB 1209:0001) on the guest's bus when plugged in (5.13) |
| `VM_CD` | an ISO path | the CD drive holds that image (through the link `$VM_DIR/cd.iso`: QEMU's `-drive` takes no spaces or commas). Without it the drive is empty |
| `VM_AGENT_PORT` | a host port | forwards `127.0.0.1:<port>` to the guest's rcagent (TCP 9898) |
| `VM_IGPU_VGAMEM` | `1` (default), `0` | the iGPU's VGA memory decode switched off before the guest starts (5.7) |
| `VM_ROMGUARD` | `1` (default), `0` | `romguard.py` with the passed-through card (5.7) |
| `VM_HOLD` | a file name | the guest stays stopped before its first instruction while the file exists (`poststate.py`) |
| `VM_TRACE` | a file name | QEMU's trace log goes there, no event on until `vbetrace.py on` (5.22) |
| `VM_TRACE_NOMMAP` | `0` (default), `1` | the card with `x-no-mmap`: every BAR access traps and is traced (5.22) |
| `INSTALL_APPEND` | kernel arguments | for `install <iso> <kernel>` |

`VM_SOUND`, `VM_GRAB_TOGGLE`, `VM_CPU`, `VM_KBD` and `VM_MOUSE` override
vm.conf's values the same way (5.1).

The passthrough mode passes `-vga none -device
vfio-pci,host=$GPU_BDF,x-vga=on[,romfile=$ROM]`, refuses unless the card
is on vfio-pci, and switches the iGPU's VGA decode off for the run
(5.7). Every mode adds the SMB share only when `smbd` is installed,
since QEMU refuses `smb=` otherwise.

- **One VM at a time.** A second QEMU fails on the card, but only after
  it has replaced the monitor socket, which cuts the running VM off from
  vmctl.py. So every mode refuses while a QEMU runs on `$DISK`.
- **Do not edit run-win98.sh while a VM it started runs.** sh reads the
  script as it goes, and the exit trap (the iGPU's I/O decode back on)
  would come from the edited file, even under a running guest.
- **Do not kill QEMU during the first seconds of its boot**: that leaves
  a card interrupt pending across the next POST (4.5).

### 5.7 Passthrough and the iGPU's VGA decode

With `x-vga=on` the card is the VM's only VGA. SeaBIOS runs its VBIOS
from the option ROM, and Windows 98 boots on the real card. On a host
with Intel graphics the iGPU keeps decoding parts of the legacy VGA
ranges, and `run-win98.sh` takes three steps against it.

**The I/O decode.** i915 leaves the iGPU's PCI I/O decode on and tells
the VGA arbiter it decodes nothing legacy, so the iGPU takes every VGA
I/O access. The card's option ROM then reads Intel values and never
returns: the guest stays black ([hw/basics.md](hw/basics.md) "POST and
reset behaviour"). `tools/vm/igpu-vga.sh off` clears bit 0 of the
iGPU's PCI COMMAND (`setpci -s $IGPU_BDF COMMAND=0:1`) for the run, and
`on` sets it again, since some machines hang at reboot without it. i915
drives the host's display through MMIO and does not need it.

**VGA memory, 0xA0000-0xAFFFF.** With "Init Display First: IGP" the
iGPU is the boot VGA, and its VGA registers keep claiming that range
(Miscellaneous Output at 0x3CC reads `0x23`, bit 1 RAM enable). Every
text mode is then sparse dots, mode 13h shows nothing (no boot logo),
and the VBIOS, which keeps data at 0xA000 during its POST, can be
damaged. The card's own copy is in VRAM: the first 256 KiB of BAR1 hold
the four VGA planes byte-interleaved (`VRAM[4 * address + plane]`). `igpu-vga.sh vgamem-off` clears the bit (`0x21`) through the
root helper `w98nv50-igpu-vgamem` (3.5), `vgamem-on` sets it.
`run-win98.sh` starts QEMU stopped (`-S`), calls `vgamem-off` and
continues. The bit stays until the host reboots, and the host does not
need it.

**The video ROM shadow: `tools/vm/romguard.py`.** Windows 98's VDD
blank-fills the pages 0xB8-0xC7 when the System VM gets the display back
from a full-screen DOS box ([ddi/runtime.md](ddi/runtime.md)). Under
KVM, QEMU 10.2.1 stores the fill in the RAM behind the read-only shadow,
and the VBIOS at 0xC0000 is dead from then on: the second Alt+Enter
ends in "fatal exception 0D at C000:0000FFFF", the shutdown's INT 10h
does not return, VBE 4F02 answers 014F. `romguard.py` polls the 64 KiB
through the monitor and writes the POST's image back through QEMU's gdb
stub. `run-win98.sh` starts it (`VM_ROMGUARD=0`: not), and
`$VM_DIR/romguard.log` gets one "restore" per return from a DOS box.
That return takes about 9 s in the VM, because the fill's byte writes
trap one by one. Two ways to end the guard by mistake: a client that
holds the monitor socket for more than 30 s (open a connection per
command), and a debugger on `127.0.0.1:1234` (the gdb stub takes one
client). A program that calls INT 10h before the guard has restored the
image can die inside it ("fatal exception 0D" at C000). `system_reset` brings
the guest back. The test PC does not show it.

If the option ROM still fails: pass the ROM explicitly (5.8), boot the
host with `video=efifb:off`, or give the host a second graphics card
for its display with the iGPU disabled.

### 5.8 The card's option ROM file

`run-win98.sh` passes `$ROM` as `romfile=` when the file exists and its
PCIR device ID is the card's. Otherwise QEMU reads the card's own ROM
BAR. Dump it with `build/nv50tool rom "$ROM"`. If the file does not
start with `55 aa`, read it through sysfs as root:

    echo 1 > /sys/bus/pci/devices/$GPU_BDF/rom
    cat /sys/bus/pci/devices/$GPU_BDF/rom > "$ROM"
    echo 0 > /sys/bus/pci/devices/$GPU_BDF/rom

**Use the installed card's own file** ([hw/basics.md](hw/basics.md)
"Image" says why). After changing the card, dump the new one before the
first VM start. The documented images, with their sizes and SHA-256
sums, are in [hw/gts250.md](hw/gts250.md) (cards A and B) and
[hw/8800gt.md](hw/8800gt.md). Keep each in `$VM_DIR` as
`vbios-<version>.rom` (`vbios-62.92.89.00.07.rom`,
`vbios-62.92.af.00.0b.rom`, `vbios-62.92.12.00.04.rom`), where
`test_clk` and `test_bios` look for them. They are NVIDIA's firmware and stay out of git. `vbe-modes.sh`
takes `VBE_ROMFILE=none` to let QEMU read the ROM BAR itself.

### 5.9 Logs: COM1, port 0xE9, the log ring, the boot log

| Channel | Who writes | On the host |
| --- | --- | --- |
| COM1 (`-serial file:$SERIAL`) | nv50core.vxd (`[E]`/`[W]`/`[I]`/`[D]` lines), straight to the UART's ports | `$SERIAL` |
| Port 0xE9 (`-debugcon file:$DEBUGCON`) | nv50.drv's debug build (`nv50drv:`), nv50hal.dll (`nv50hal:`), the test tools, rcinput.vxd, DOS boxes too (`DEBUG.EXE`'s `o e9 41`) | `$DEBUGCON` |
| The VxD's log ring (4 MiB) | the VxD's lines always, the others' when `LogTo` says so | `nvlog` writes `C:\NVLOG.TXT`, then `vmget.sh` or rcremote |

QEMU truncates both files when it starts. Keep COM1 disabled in the
guest's Device Manager, so Windows' serial driver does not fight the
VxD over it.

**LogTo**, the DWORD `HKLM\Software\W98NV50\nv50` `LogTo`, picks the
targets (`vxd/design.md` "Logging" has the values). Automatic (0 or
absent) gives the table above in the VM and the ring alone on a PC.
`LogTo` 2 makes the VM behave like a PC, and 3 adds the clients' lines
to the ring as well. The 4 MiB ring holds a whole `d3dtest` run, and a
1 MiB ring lost the start of one.

**A console program holds up Windows' shutdown.** At the end of a
session WINOLDAP asks whether to terminate each console program. For a
console started hidden (rcagent's `run --hidden`) the question is
invisible and the restart never comes. `nvlog /follow` lets go of its
console in time, other console programs do not: end them first.

**Boot log every boot.** Add `BootMenu=1`, `BootMenuDefault=2` and
`BootMenuDelay=2` to MSDOS.SYS (`attrib -r -s -h c:\msdos.sys`, then
`echo ...>>c:\msdos.sys` from the Run box), so every boot takes "Logged
(\BOOTLOG.TXT)" after two seconds. BOOTLOG.TXT names every VxD and
16-bit driver load and the failure code of a refused one (`LoadFail =
vesamini.drv Failure code is 0000`): the first place to look when a
display driver silently falls back to VGA. `win /b` does not work from
"Restart in MS-DOS mode" (Windows takes `/b` for a program).

**Power management.** When Windows blanks the screen, nv50.drv logs
`SwitchToBgnd`, and a key brings the desktop back (`SwitchToFgnd`).

### 5.10 The dev loop

`C:\AUTOEXEC.BAT` has `if exist D:\DEVCOPY.BAT call D:\DEVCOPY.BAT`, and
`D:\DEVCOPY.BAT` (`install/devcopy.bat`) copies `D:\NV50\NV50.DRV`,
`NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL` and `NV50GL.DLL` into
`C:\WINDOWS\SYSTEM` before Windows loads them. One iteration: `make
deploy` with the VM off (or `mcopy -o -i "$TRANSFER_MT" <file>
::/NV50/` per file), then restart the guest or start the VM.

`tools/vm/cycle.sh` does it all: a graceful shutdown (the desktop must
have focus: no full-screen program, no open dialog), the deploy, the
start with the agent's port forwarded, the startup menu, and the wait
for nv50.drv's `PhysicalEnable: continue`. About 100 s to the desktop.
It puts `$VM_CD` (default `$VM_DIR/dx81samples.iso`) into the CD drive
and stops with "QEMU did not start" when that file is missing.

- **The batch files need CRLF line ends.** With bare LF, COMMAND.COM
  runs nothing of DEVCOPY.BAT, silently, and the guest runs the old
  driver. `deploy.sh` refuses `install/*.bat` without CRLF.
- **Check that the copy happened**: the size and date of the files in
  `C:\WINDOWS\SYSTEM` (`rcremote ls 'C:\WINDOWS\SYSTEM\NV50HAL.DLL'`).
- **To test what the INF installed**, remove the line (or DEVCOPY.BAT).
  Snapshot `p2-base` does not have it.
- **A guest installed with an INF older than the OpenGL driver** needs
  the `OpenGLDrivers` value once: `regedit /s` of `gl32/nv50gl.reg`.

Builds you compare are built in separate git worktrees and deployed with
`DEPLOY_OUT` (tools.md).

### 5.11 Test tools without a reboot: CD images

The transfer disk's directory is cached until the next boot, so tools
reach a running guest on a CD image:

    xorriso -as mkisofs -J -o tools.iso dir/
    tools/vm/vmctl.py hmp "change ide1-cd1 $PWD/tools.iso"     # "eject ide1-cd1" first to swap

Windows notices the media change, and the files are on F: at once.
`make deploy` also puts the test tools into `D:\BENCH` for the next
boot.

### 5.12 Games disk, CD images and sound

- **CD images**: `VM_CD=<iso>` or `hmp change` (5.11). Only data tracks
  reach QEMU's IDE CD drive: a game's audio tracks are lost. Leave the
  autorun window a game CD opens.
- **Sound**: `VM_SOUND=sb16` adds a Sound Blaster 16 (port 220, IRQ 5,
  DMA 1/5, DSP 4.05) and an AdLib OPL2 (388), played through PulseAudio
  or PipeWire. They are ISA devices without Plug and Play: Windows finds
  them only through Add New Hardware's search, with the CABs in
  `C:\WINCD`.

### 5.13 Keyboard and mouse

| `VM_INPUT` | Devices | For |
| --- | --- | --- |
| `tablet` (default) | QEMU's USB tablet plus PS/2 | headless runs. vmctl.py's keys go to the PS/2 keyboard. Windows 98 has no tablet driver, so run `vmctl.py hmp "mouse_set 2"` once per VM start (the index is in `hmp "info mice"`) before `mouse_move` / `mouse_button` |
| `window` | PS/2 only | `VM_DISPLAY=gtk` with `std` or `install`: click into the window, Ctrl+Alt+G lets go. The script refuses it with the card passed through, where the window shows no guest |
| `evdev` | the host's own keyboard and mouse (`VM_KBD`, `VM_MOUSE`) | a person at the host. Both Shift keys switch them between host and guest (`VM_GRAB_TOGGLE`). QEMU's default, both Ctrl keys, needs a right Ctrl |

evdev needs read and write access to the two event devices, once per
host boot and after a re-plug: `sudo setfacl -m u:$USER:rw "$VM_KBD"
"$VM_MOUSE"`. `tools/vm/vm-input.sh attach` (and `detach`) adds them to
a running VM and runs `mouse_set 2`. **Without `mouse_set 2`** QEMU
moves the pointer with the PS/2 mouse but sends the clicks to the
tablet, so every click lands in the top left corner. Each new QEMU needs
a fresh attach.

**An external USB keyboard and mouse** (`VM_NETHID`, default 1, USB
1209:0001) goes to the guest's UHCI by vendor and product, so it comes
back after it re-enumerates. Its input enters where hardware input does:
DirectInput, exact positioning with Windows' mouse acceleration off,
the startup menu (tested in the VM, 2026-11-14). `VM_NETHID=0` leaves
it on the host.

**Headless input**: `vmctl.py click X Y` pushes the pointer into the
corner, then moves in steps below Windows' acceleration threshold:
exact on the desktop, not in games with their own scaling. QEMU's
`sendkey` reaches DirectInput, and `vmctl.py hmp "sendkey down 200"`
holds a key for 200 ms. Game menus swallow keys during animations.

**Ctrl+Alt+Del** opens Windows' Close Program dialog, which freezes ring
3, rcagent included: only QEMU's keyboard can close it.

### 5.14 Seeing the screen

With the card passed through, the picture is on the card's outputs, and
`vmctl.py shot` sees only QEMU's emulated VGA. The ways to see it: a
capture device on the card's digital output, `fbdump.py` (exact pixels
from VRAM), rcagent's screenshot (what GDI sees), and a monitor (with a
webcam for photos).

**A capture device** (a USB HDMI dongle on a DVI-I port through a
DVI-to-HDMI cable, [hardware.md](hardware.md) section 5):

- **`tools/vm/capd.py` holds the stream open**, because the card sees
  the dongle's EDID only while it is open (hardware.md section 5). It
  is the user service `w98nv50-capd` (`tools/vm/capd-install.sh`,
  `journalctl --user -u w98nv50-capd`), writes `latest.jpg` and fans
  the frames out on `$CAP_DIR/stream.sock` (default
  `$XDG_RUNTIME_DIR/w98nv50-cap`). It restarts a reader whose frames
  stay at another size for 2 s (the dongle once sent 640x480 for a
  whole session). **Leave the device to capd**: it takes one reader.
  `systemctl --user stop w98nv50-capd` frees it.
- **`tools/vm/capview.sh`** is a window on the stream. Without capd it
  reads the device itself (start it before the VM then). `--no-window`
  keeps only `latest.jpg` (5.19), `--swap` puts swapped colour planes
  back.
- **After a re-plug** check that a reader runs (`fuser /dev/video0`, a
  fresh `latest.jpg`), then restart the card's machine, which reads the
  EDID at POST. A reader other than capd ends at a re-plug.
- **`tools/vm/capshot.py out.png`** grabs one frame: `latest.jpg` when
  it is under 2 s old, else the device. The dongle shows its own "no
  signal" picture for up to a second after opening, so capshot skips 60
  frames (`--skip N`) and exits 3 when it still sees that picture.
- **DVI RGB taken for YCbCr**: without the EDID handshake the VBIOS's
  DVI output carries no AVI InfoFrame, and the dongle decodes the RGB as
  YCbCr (black arrives as 0, 133, 0). capshot puts the planes back when
  a frame is not real YCbCr. That is a guess, and a picture of saturated
  colours alone (`disp-set`'s test bars) fools it: `--frame ycbcr` takes
  the frame as it is, `--frame gbr` puts the planes back. The native
  path's frames are `ycbcr`. `--raw` keeps ffmpeg's conversion
  (`docs/hw/display.md` "The capture device").
- **Limits**: the dongle smears single-pixel columns, and a pure black
  border of certain widths around a scaled picture makes it show "no
  signal" (hence the driver's border colour 0x010101). Frames are scaled
  to 1080 lines and JPEG-compressed: pixel tests and `fbdump.py` are the
  evidence, captures the overview.
- **A stream for a run**: `tools/capture/capwatch.py` on capd's socket
  compares a box of every frame against a reference. Without capd:
  `ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i
  /dev/video0 -vf fps=1 f%03d.jpg`.
- On the VBE path the VBIOS scales to the dongle's 1080-line timing, so
  DirectDraw's scan line counts 1080 lines.

**When the capture device sits on a test PC's card**, `capshot.py` and
capd show that PC, not the VM. For the VM use `rcremote.py shot
out.png` (GDI's copy of the desktop, the OpenGL ICD's drawing included)
or `fbdump.py`, and know that `dosbox-rt.sh`'s picture check then judges
the PC's screen.

**Exact pixels from VRAM**: `tools/vm/fbdump.py ADDR W H PITCH BPP
out.png` reads a surface through the guest's page tables with QEMU's
`memsave` (BPP 16 = R5G6B5, 32 = X8R8G8B8). nv50core's BAR1 window is
at guest linear 0x80038000 = VRAM 0, so a surface at its logged
`fpVidMem` comes out as it is in VRAM. The native desktop starts at
VRAM 1 MiB (the window's base plus 0x100000). `--phys` reads guest
physical memory (`pmemsave`), e.g. a VBE desktop before rcagent runs.
For frames of a benchmark that belong together, pause the VM per sample
(`hmp stop`, `memsave`, `hmp cont`).

**A text screen** (the startup menu, plain DOS, a DOS program): `tools/vm/vgatext.py`
reads the VGA text memory at 0xB8000 through the monitor, which QEMU
forwards to the passed-through card, and waits for a text or a DOS
prompt (testing.md 3.2.18).

**A webcam** (`tools/vm/camshot.sh OUT.jpg [skip]`, `CAM=/dev/videoN`)
photographs the monitor. It sets its controls every time, since a
webcam can forget them at a USB reset, and skips 60 frames (about 2 s)
for the autofocus. Videos (30 fps) answer timing questions: watch the
host's disk space.

### 5.15 The QEMU monitor as a debugger

The HMP socket (`$MON`, `vmctl.py hmp ...`) is the main window into a
hung or misbehaving guest:

- `info registers`: where the guest CPU is (VMM looping, HLT in the APM
  BIOS, a ring-0 page-fault loop with constant CR2).
- `xp /Nx <addr>`: physical memory, the card's BAR0 too while Windows
  runs. Polled every few ms it traces register changes.
- `x /Nx <addr>`: guest linear memory (e.g. an import slot of the HAL).
- `memsave`, `stop`, `cont`: `fbdump.py`'s mechanism.
- `system_reset`: the only way out of some hangs. It POSTs the card too.
- `sendkey`, `mouse_move`, `mouse_button`, `mouse_set`, `info mice`,
  `change`/`eject`, `object_add`/`object_del`: input, media, devices.

`tools/vm/eipsample.py` samples the guest's EIP for a profile
(tools.md). QEMU's gdb stub on `127.0.0.1:1234` is local only, since it
can read and write all guest memory.

### 5.16 Looking inside the guest's disk

    OUT=. tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT WINDOWS/SYSTEM.INI
    tools/vm/w9xreg.py SYSTEM.DAT 'class\display'

`vmget.sh` copies files off C: from a raw copy of the qcow2 (`qemu-img
convert -U`, then mtools). It works while the VM runs, but a file
written in this boot is garbage there (the guest's write cache): shut
the guest down first. `w9xreg.py` prints the registry keys whose path
contains the substring, and `--diff OLD NEW` what changed. `regsnap.sh
take DIR` (the VM off) copies the registry, the INI files and the boot
logs off C:, and `regsnap.sh diff A B` compares two takes.

For display drivers: `Enum\PCI\VEN_10DE&DEV_0615...\Driver` names the
`Class\Display\NNNN` key (`0002` in a guest installed as 5.3 says),
whose `DEFAULT\drv` and `minivdd` are the 16-bit driver and the
mini-VDD, and `Config\0001\Display\Settings` holds `BitsPerPixel` and
`Resolution`. In 16 colours Windows uses `vga.drv`, not the installed
driver, and Display Properties then offers only vga.drv's depths.

**Windows stuck on vga.drv after a failed display start**
(`docs/ddi/runtime.md` section 12): choose High Color and restart, or
merge `install/nv50mode.reg`. Modes newer than the installed INF go
into `Class\Display\NNNN\MODES` with regedit.

**Driver settings persist** in `HKLM\Software\W98NV50\nv50`. ddtest and
d3d8test store vsync and frame-limit cases through the VxD and put them
back only at their end, so a run cut short leaves a value behind: check
`nvset` before a benchmark.

### 5.17 Network, SMB and remote control with RCAGENT

The guest has a PCnet card on QEMU's user network and sees the host as
10.0.2.2. The host reaches the guest only through a `hostfwd`. **The
SMB share** (`\\10.0.2.4\qemu`) is not usable: Windows 98 needs SMB1
with LANMAN/NTLM authentication, which current Samba disables and
QEMU's built-in `smb=` cannot enable.

**RCAGENT** ([github.com/oblakhh/RCAGENT](https://github.com/oblakhh/RCAGENT))
is an agent on the Windows 98 machine (`rcagent.exe`), an optional
input VxD (`rcinput.vxd`) and a host client (`rcremote.py`), documented
in its own repository
([docs/usage.md](https://github.com/oblakhh/RCAGENT/blob/main/docs/usage.md)
has every verb). It is a test tool, not part of the driver or the kit.
Use it only on a private LAN: it sends everything in clear text. What
the scripts do with it: tools.md "Remote control".

**Setting it up:**

1. Clone RCAGENT and build it there with its `make`. This repository
   finds the clone at `$RCAGENT_DIR`, default `../rcagent` (relative to
   this repository's root). Set it when you work from a git worktree.
2. Make a token file on the host as RCAGENT's docs/usage.md "Install"
   says. The client's default token file serves the VM. A test PC gets
   its own, passed with `--key`.
3. `make win98` copies the agent's build into `install/out/bench`, and
   so onto the VM's `D:\BENCH`. In the guest, once: the token as
   `C:\RCAGENT.KEY`, then `D:\BENCH\RCAGENT.EXE /install /allow
   10.0.2.2`.
4. With `VM_AGENT_PORT` set (`cycle.sh` sets it), the host's
   `127.0.0.1:$AGENT_PORT` reaches the agent's TCP 9898. Check:
   `tools/remote/rcremote.py --host 127.0.0.1 --port 9898 ping`.
5. A test PC: `RCAGENT.EXE /install /allow <the host's IP>`, the token
   in `C:\RCAGENT.KEY`. Check: `tools/remote/rcremote.py --host <PC>
   --key <token file> ping`.

Scripts call the client through the shim `tools/remote/rcremote.py`
([tools/remote/README.md](../tools/remote/README.md)).

**Rules for driver tests.**

- **No `COMMAND.COM` in the VM**: no `run --shell`, no `run --capture`.
  Both open a DOS box, and DOS boxes in the VM can crash inside the
  VBIOS image (5.7). Start the program itself with `run --wait` and read its
  result from `$DEBUGCON`, `$SERIAL` or its log. The DOS box tests start
  `command.com` on purpose.
- **Input for DirectInput and full-screen DOS boxes** goes through the
  input VxD (`--vxd`) or QEMU's `sendkey`. The agent's default
  `keybd_event` reaches only window messages (docs/ddi/runtime.md
  section 14). The VxD's mouse needs VMOUSE (hardware.md section 4).
- **"Restart in MS-DOS mode" can cut the agent off**: the test PC's
  network driver did not come back after `win`. Such a test needs
  someone at the keyboard.
- **One request at a time.** During `run --wait` or `wait` the agent
  serves nothing else, screenshots included: give keys through
  `vmctl.py`, or start without `--wait`.
- **End a program through its own menu where it has one.** `kill` posts
  WM_CLOSE first and puts the desktop's mode back after a terminate
  (`--keep-mode` leaves it), which hides what a terminated DirectDraw
  program leaves to the driver (docs/ddi/runtime.md section 2). Killing
  a program in the middle of file I/O can freeze the guest (5.2), and a
  hidden console program holds up the shutdown (5.9).

### 5.18 What the VM costs: speed and clocks

- **Set the guest's IDE disks to DMA**: Device Manager > Disk drives >
  each disk > Settings > DMA, restart. In PIO mode an install writes
  about 1 MB a minute and a game's 8 MB save copy looks like a hang.
  With DMA an 8 MB `rcremote put` takes about 0.7 s (2026-11-18).
- **Guest clocks run slow under load**: 10.04 s by the host's clock
  measured 9.66 s in the guest (2026-11-02). Judge rates on the head's
  line counter or the host's clock.
- **VRAM reads through BAR1 are slow** (about 3 MB/s,
  `docs/hw/basics.md` "BAR1 write-combining"), and every VGA port access
  is a VM exit: a VBE mode set that clears the screen through the banked
  window takes up to a minute.
- **A clock read from ring 3 is a PIT read.** `GetTickCount` ends in
  VMM's timer code, which reads the PIT, each access a VM exit: about
  14 us a call (from an `eipsample.py` profile, 2026-11-16). A driver
  that reads the clock per draw pays it many times a frame here. On a
  PC it is about a microsecond (not measured).
- **One vCPU.** QEMU sits at 100 % of a host core under load, about half
  of it in the host kernel. `perf kvm stat` needs root.

### 5.19 Host load and benchmarks

The game tests of 3DMark2001 SE are CPU-bound in the single-vCPU guest,
so anything running on the host moves their scores. Fill rate, polygon
and shader tests do not. A capture window and a remote desktop on the
host cost 5 % of the 3DMark2001 SE score and up to 12 % in the
high-detail game tests (21755 against 22969 3DMarks, one build,
2026-11-10). For any comparison:

- close every capview window (capd keeps the stream, itself about 9 %
  of a core, 2026-11-10) or use
  `capview.sh --no-window`, log out of any remote desktop, build
  nothing, and keep `/proc/loadavg` below 0.5,
- compare builds back to back on one boot: three runs each, then the old
  build again,
- check `nvset` first (vsync and frame limit persist, 5.16).

The gates' vsync timing checks need the same quiet host: with builds
running beside it, `gates.sh` failed 16 ddtest and 3 d3d8test timing
checks that pass on a quiet host (2026-11-15). Benchmark procedures and
results: testing.md 4.3.

### 5.20 Evidence outside the repository

Traces, logs and captures of a session (mmiotraces, stress logs,
debugcon and serial logs, capture PNGs, fbdump frames) stay outside the
repository, in a traces directory and under `$VM_DIR`. The documents
summarise them and cite them by date. What is committed goes to
`ref/dumps/`, converted or compressed (`ref/README.md`).

### 5.21 Running Wine's test suites

Wine's ddraw and d3d8 tests cross-compile with MinGW, but several call
APIs Windows 98 lacks, mostly Unicode variants. Build them with
`UNICODE` off and stub what remains. If that is not enough, run them
under KernelEx in a second, clearly labelled VM image, since KernelEx
patches system DLLs.

### 5.22 Tracing the card's trapped accesses

QEMU traces every access of the guest to the parts of the card it does
not map: the 128-byte I/O window (BAR5: +0 and +4 enable it, the MMIO
address is written at +8, the data at +0xC), the VGA ports
(0x3B0-0x3DF) and the VGA memory window (0xA0000-0xBFFFF). The VBIOS's
INT 10h code reaches the card under Windows only through these, so all
its accesses during a mode set are in the trace. BAR0 and the
framebuffers are not traced, unless the card runs with `x-no-mmap`,
which makes every access trap (and Windows slow).

Start the VM with `VM_TRACE=<file>` (`VM_TRACE_NOMMAP=1` adds
`x-no-mmap`), switch the events on with `tools/vm/vbetrace.py on` just
before the part to trace and `off` after it, then `vbetrace.py marks
<file>` lists the guest's log lines in the trace and `vbetrace.py cut
<file> FROM TO` decodes the card's accesses between two of them:
register reads and writes, the VGA registers by index and the I2C
ports as transactions. The events and the decoding are described in
the script's header.

## 6. A bare-metal test PC

What the PC needs and what to watch on its board is in
[hardware.md](hardware.md) section 4, its BIOS settings in `INSTALL.md`
section 2, and where trouble on another PC is most likely in
`TROUBLESHOOTING.md`.

- **The kit**: `make baremetal` (build.md) makes
  `install/out/baremetal/W98NV50/` and a zip. `INSTALL.md`, shipped as
  `INSTALL.TXT`, walks through the install.
- **The log** goes to the VxD's ring on a PC, and `TROUBLESHOOTING.md`
  "Getting the log" says how to get it, through a hang too. For the
  `LOGCOM1.REG` log on a null-modem cable, read it on the host with
  `picocom -b 115200 /dev/ttyUSB0 | tee nv50.log` (untried
  on a real cable).
- **Remote control**: RCAGENT as 5.17 says (step 5). The BIOS, the F8
  menu and DOS need hands or a USB keyboard the host drives (5.13). New
  driver files go in through `tools/remote/winupdate.sh` (tools.md).
- **Its screen**: the capture device on the PC's card (5.14), or
  `rcremote shot` for what GDI sees.
