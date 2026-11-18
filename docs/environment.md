# Development environment

How the machines are set up and handled: the Linux host, the GeForce GTS
250 moving between nouveau and vfio-pci, the Windows 98 SE virtual
machine the card is passed through to, the ways of seeing and driving that
guest, and the bare-metal PC. Building is in [build.md](build.md), the
test procedures in [testing.md](testing.md), every script and program in
[tools.md](tools.md).

Paths and names come from `tools/vm/vm.conf`, which every VM script
sources; edit it for another machine. The VM's files live in `$VM_DIR`
(default `~/win98`); this document names them by their vm.conf variables.
Dates in parentheses are evidence: the day a fact was measured or a setting
made. "STATUS.md <date>" names the entry of that date in the dated hardware
log (see [README.md](README.md)).

## 1. Machines

| Machine | Role | Details |
| --- | --- | --- |
| Main rig: Gigabyte Z77M-D3H, Intel Core i5-3470 (four cores, 3.4 GHz all-core turbo seen 2026-11-10), HD 2500 integrated graphics, an SSD | Linux host; runs `nv50tool` against the card over VFIO and the Windows 98 VM with the card passed through | VT-d on CPU and chipset; the host's own display is always on the integrated graphics; the setup asks for 8 to 16 GB RAM (the installed amount is not recorded) |
| GeForce GTS 250 (MSI, subsystem 1462:1543) | the card under test, in the x16 slot, alone behind root port 00:01.0 | PCI 10de:0615 rev a2 at 0000:01:00.0 (`GPU_BDF`), 1 GiB GDDR3, VBIOS 62.92.89.00.07, two DVI-I connectors, no HDMI audio function; IOMMU group 2 = {00:01.0, 01:00.0}; `reset_method` is `bus` only (no FLR) (2026-11-01). Hardware facts: `docs/hw/` |
| MacroSilicon MS2130 USB capture card ("C1-1 USB3 Video", 345f:2130, `/dev/video0`) | the card's digital output as frames on the host | on a DVI-I port through a DVI-to-HDMI cable; section 5.14 |
| The owner's EIZO EV2436W (an LCD with VGA input) | the analog output, watched by the owner | through a DVI-I-to-VGA adapter |
| Webcam (Logitech C920) aimed at the monitor | photos and videos of the analog monitor | `tools/vm/camshot.sh` |
| Bare-metal PC: Core i3 540 on a Gigabyte GA-H55M-UD2H, 4 GB, Windows 98 SE on its own SSD | the driver on real hardware; no VT-d, so no passthrough | card A installed 2026-11-14, nothing run yet (section 6) |

Wiring since 2026-11-08: the capture card on port 1 (DVI-I connector 0,
DCB entries 0/1, I2C 0), the EIZO on port 2 (connector 1, DCB entries
2/3, I2C 1). Earlier sessions had the two swapped (STATUS.md 2026-11-06,
2026-11-07); entries of that time name the port they used. From 2026-11-07
the capture card is the card's only display the agents can see; the EIZO
is for the owner's eyes.

Reference frames for comparison come from another machine with a
Radeon X800 Pro (native ps 1.4 path), which is not part of this setup
(STATUS.md 2026-11-09).

## 2. Host firmware

- Intel Virtualization Technology on, VT-d on (update the BIOS if VT-d is
  missing). Boot the host in UEFI mode; the guest's BIOS is QEMU's
  SeaBIOS.
- **Init Display First: IGP** (the iGPU; back since 2026-11-14, owner).
  This setting decides whether the host firmware POSTs the GTS 250:
  - With IGP the card stays cold until the VM's option ROM POSTs it:
    after the host reboot of 2026-11-14 `nv50tool info` read PMC_ENABLE
    `40030000`, VRAM 0 MB, PTIMER 0 (card B); the VM then booted to the
    desktop with a clean picture on the capture card.
  - With PEG (set 2026-11-06 to 2026-11-14) the CSM runs the card's
    legacy ROM at every host boot, a full POST: PMC_ENABLE `c0110111`,
    VRAM and PTIMER live (card B, host boot of 2026-11-14). The host's
    POST and BIOS screens then appear on the card.
  - Why PEG was tried: with IGP first, after a **cold** boot (power off),
    card A's output was a garbled dither pattern from the VM's POST on,
    on the capture card and on the monitor (DVI-to-VGA and DVI), while
    the capture card worked with a MacBook; with PEG it was a picture
    again (owner, 2026-11-06). The likely cause, found with card B on
    2026-11-14: with IGP first the iGPU keeps its VGA memory decode on
    and takes the guest's accesses to 0xA0000-0xAFFFF (section 5.7,
    "VGA memory"): fonts, mode 13h and what the VBIOS keeps there during
    its POST never reach the card. `run-win98.sh` switches that decode
    off since 2026-11-14, so IGP can stay. Not retested after a
    power-off (card A's dither was seen after cold boots; card B's dots
    after a warm one). The VBE list with 18 modes of 2026-11-04 was
    taken in the garbled setup.
- Internal Graphics: Enabled, iGPU multi-monitor on, so the host display
  stays on the integrated graphics whatever the BIOS initialises first.
  With IGP first the host's boot VGA is the iGPU (`boot_vga` 1 on
  00:02.0, 0 on 01:00.0; 2026-11-01 and 2026-11-14).
- Secure Boot **off** (section 3.1).
- With IGP first the UEFI firmware does not POST the GTS 250 (its ROM
  has only a legacy x86 image): after a host boot in which nothing loaded
  a driver for the card, VRAM size reads 0 (0x10020c = 0), PTIMER 0 and
  stopped, PMC_ENABLE `40030000`, PFB 0x100200-0x10020c all 0, and
  `nv50tool info` still exits 0 (card A 2026-11-01, card B 2026-11-14).

## 3. Host operating system

Ubuntu 26.04 LTS with the default GNOME desktop (decided 2026-11-01; the
first plan said Fedora): a current nouveau, QEMU in the repositories, the
`gcc-mingw-w64-i686-win32` cross compiler toolchain.md measured,
`driverctl`, and an LTS base that stays put for the life of the project.
The user is in the `sudo` group; leave 60 GB or more free for VM images.
Measured on the host: Ubuntu 26.04.1, kernel 7.0.0-42-generic, QEMU
10.2.1, SeaBIOS 1.17.0, Mesa 26.0.8 (2026-11-01 to 2026-11-13).

### 3.1 Secure Boot off

With Secure Boot on, Ubuntu locks the kernel down, and lockdown refuses
both mmiotrace and the register reads of envytools' `nva` tools (they mmap
`/sys/bus/pci/.../resource0`). Both are needed for the reference dumps and
traces (rule 5). Check:

    mokutil --sb-state                     # SecureBoot disabled
    cat /sys/kernel/security/lockdown      # [none]

### 3.2 Kernel arguments and the IOMMU

    sudo sed -i 's/^GRUB_CMDLINE_LINUX_DEFAULT="\(.*\)"/GRUB_CMDLINE_LINUX_DEFAULT="\1 intel_iommu=on iommu=pt vfio-pci.disable_idle_d3=1"/' /etc/default/grub
    sudo update-grub                       # or add the three arguments to that line by hand
    sudo reboot
    cat /proc/cmdline                      # the three arguments are there
    sudo dmesg | grep -i dmar              # DMAR: IOMMU enabled
    lspci -nn | grep -i nvidia             # 01:00.0 ... [10de:0615]
    find /sys/kernel/iommu_groups/ -type l | grep 01:00     # the card alone in its group

`vfio-pci.disable_idle_d3=1` keeps vfio-pci from putting the idle card
into D3hot: a precaution against losing the POST state, not a verified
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
    i686-w64-mingw32-gcc --version | head -1    # must end in "-win32"

    # moving files into the Windows 98 disks
    sudo apt install mtools dosfstools libguestfs-tools

    # GRUB rescue ISO for the VBE mode list (tools/vm/vbe-modes.sh), ISOs for the guest
    sudo apt install xorriso grub-pc-bin grub-common

    # the capture card and the webcam
    sudo apt install ffmpeg v4l-utils

    # card switching
    sudo apt install driverctl

libguestfs cannot read Ubuntu's root-only `/boot/vmlinuz`, so the VM
scripts use `qemu-img convert` plus mtools instead (toolchain.md). Samba
(`smbd`) is installed on the host; it only matters for the SMB share
(section 5.17).

### 3.4 Open Watcom, envytools, reference sources

Open Watcom 2 (the build toolchain.md measured was the snapshot dated
"Oct 24 2026"; the host has the "Oct 31 2026" one):

    sudo mkdir -p /opt/watcom
    curl -L https://github.com/open-watcom/open-watcom-v2/releases/download/Current-build/ow-snapshot.tar.xz \
      | sudo tar xJ -C /opt/watcom

The makefiles and `watcom_check.py` find it at `/opt/watcom` (or
`$WATCOM`) and set the environment themselves; for running `wcc` by hand,
export `WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH
INCLUDE=/opt/watcom/h` (build.md).

The reference clones and the envytools build: build.md "Reference sources
and pins". envytools provides `nva` (`nvapeek`, register reads; needs
lockdown off), `nvbios`, `envydis`/`envyas` and `demmio`.

Not in the repository and never committed: the Windows 98 DDK and the
DirectX 8 DDK (reading material), the card's VBIOS image (section 5.8),
traces and captures (section 5.20).

### 3.5 Root access

The owner runs one-off `sudo` commands by hand. Everything recurring goes
through exact-match sudoers rules that `sudo tools/vm/host-setup.sh`
installs in `/etc/sudoers.d/nvlegacy` (checked with `visudo -cf` first):

- `driverctl set-override 0000:01:00.0 vfio-pci` and `driverctl
  unset-override 0000:01:00.0`;
- `modprobe nouveau`;
- `/usr/local/sbin/nvapeek` (a root-owned copy of envytools' `nvapeek`,
  installed by hand, e.g. `sudo install -m 755
  ref/envytools/build/nva/nvapeek /usr/local/sbin/`; host-setup.sh only
  allows it);
- `/usr/local/sbin/nvlegacy-gpu-bind nouveau` and `... vfio` (the bind
  helper, installed root-owned by host-setup.sh);
- the two `setpci -s <iGPU> COMMAND=0:1` / `COMMAND=1:1` lines of
  `tools/vm/igpu-vga.sh`.

`nv50tool` itself needs no root once the user is in the `nvlegacy` group
(section 4.1). The evdev input devices need `setfacl` once per host boot
(section 5.13).

## 4. The card on the host: vfio-pci and nouveau

The host display is always on the integrated graphics. The GTS 250 is
either on vfio-pci (`nv50tool`, `shader-gpu`, the VM) or on nouveau
(reference dumps and traces). It boots on vfio-pci.

### 4.1 Setup, once

    sudo driverctl set-override 0000:01:00.0 vfio-pci   # saves /etc/driverctl.d/pci-0000:01:00.0 and binds the card
    sudo tools/vm/host-setup.sh                         # then reboot, or at least log in again

`host-setup.sh` is idempotent and does four things:

1. **nouveau is not auto-loaded**: a modprobe blacklist
   (`/etc/modprobe.d/nvlegacy-nouveau.conf`) and `omit_drivers+=" nouveau
   "` for the initramfs (`/etc/dracut.conf.d/nvlegacy-nouveau.conf`), then
   `update-initramfs -u` and a check that `nouveau.ko` is gone from it.
   `modprobe nouveau` still works on demand. This was chosen
   (2026-11-01) while the option ROM kept failing in the VM, before the
   cause turned out to be the iGPU's VGA I/O decode (section 5.7); a warm
   card is fine for the VM, but a host that leaves the card alone unless
   asked stays the default.
2. **driverctl's boot hook runs.** Ubuntu 26.04's driverctl 0.115-2build1
   installs its udev rule and systemd unit at `/` (`/rules.d/05-driverctl.rules`,
   `/driverctl@.service`, `/vfio_name`; `dpkg -L driverctl`) instead of
   under `/usr/lib`, where neither udev nor systemd looks, so a saved
   override was not applied at boot and nouveau bound the card again
   (2026-11-01). host-setup.sh copies both to `/etc`. Even a working hook
   runs from the udev event after module autoload, so it cannot keep
   nouveau from touching the card first: hence step 1.
3. **`/dev/vfio/<group>` belongs to group `nvlegacy`** (mode 0660,
   `/etc/udev/rules.d/62-nvlegacy-vfio.rules`), and the user is added to
   the group. systemd-udevd warns that device ownership by a non-system
   user (`OWNER=`) is deprecated, hence a group. `nv50tool info` then runs
   as the user (2026-11-01).
4. **sudoers and the bind helper** (section 3.5).

The upstream bug report for the driverctl paths is written up in
`issues/` for the owner to file (CLAUDE.md conventions).

### 4.2 Keeping GNOME off the card

GNOME's compositor (mutter) opens every DRM device it finds, including
the GTS 250 while nouveau has it, and then a switch back to vfio-pci
blocks until the session lets go. Mutter honours a
`mutter-device-ignore` udev tag (its own `61-mutter.rules` uses it for
vkms). This rule is a manual step (host-setup.sh does not install it):

    echo 'SUBSYSTEM=="drm", KERNELS=="0000:01:00.0", TAG+="mutter-device-ignore"' | sudo tee /etc/udev/rules.d/61-nvlegacy-gpu.rules
    sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=drm
    udevadm info /dev/dri/by-path/pci-0000:01:00.0-card | grep TAGS   # shows mutter-device-ignore

Log out and in once. The host display then stays on the integrated
graphics whatever the card is bound to, and `DRI_PRIME=1 glxgears` still
renders on nouveau (Mesa opens the render node itself), which the
reference traces use. If the rule does not take, do the nouveau steps
from a text console with GDM stopped (`sudo systemctl isolate
multi-user.target`, back with `graphical.target`).

### 4.3 Switching drivers

    tools/vm/switch-gpu.sh nouveau     # modprobe nouveau, bind it
    tools/vm/switch-gpu.sh vfio        # back to vfio-pci

`switch-gpu.sh` runs `sudo /usr/local/sbin/nvlegacy-gpu-bind
nouveau|vfio`, which writes `driver_override`, unbinds the current driver
and probes, for the fixed address 0000:01:00.0 (the address is not taken
from the caller). It refuses while any QEMU runs (unbinding vfio-pci would
wait for QEMU). driverctl cannot do this on the host's kernel 7.0:
`unset-override` does nothing ("No overridable devices found. Kernel too
old?", 2026-11-07), so the old driverctl switch left the card on
vfio-pci. The saved boot override stays: after a reboot the card is on
vfio-pci again.

nouveau's unbind logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4`
for methods 0x0000, 0x0180, 0x0184, 0x0188: nouveau's own kernel channel
on its way out, not ours; the card then sits on vfio-pci in D0
(2026-11-01).

While working on the card, watch the host's kernel log in a second
terminal (`journalctl -kf`): AER lines mean bad MMIO; `DMAR: [DMA
Read/Write] ... fault addr` means the GPU read or wrote an IOVA nobody
mapped, a core bug: stop there.

### 4.4 What the card keeps, and what resets it

- **vfio-pci's bus reset does not reset the G92 core.** Every open and
  release of the device logs `vfio-pci 0000:01:00.0: resetting` and
  `pcieport 0000:00:01.0: unlocked secondary bus reset` (1.1 s). Across
  such resets PTIMER kept counting (21.4 s, the wall-clock interval),
  PMC_ENABLE stayed nouveau's `dff3d113`, PFB 0x100200/0x100204/0x10020c
  stayed `01001000`/`01559000`/`40000000` (2026-11-01). The POST state
  (trained memory controller) survives VFIO, and `reset_method` need not
  be cleared (`cat /sys/bus/pci/devices/0000:01:00.0/reset_method` shows
  `bus`; as root, writing an empty string there would disable the reset
  and `default` restore it). Signs of a card that lost its POST: VRAM
  size 0 or nonsense in `nv50tool info`, mismatches in `vram-test`.
- **Once nouveau has had the card it stays POSTed until the host
  reboots.** The VM does not mind.
- **Every QEMU start and every `system_reset` issues the secondary bus
  reset** (kernel log), and SeaBIOS runs the card's option ROM, which
  POSTs the card again (2026-11-06). The reset does not clear what the
  last driver left in the core (PBUS BAR registers, PTIMER, the GPU's
  engines; STATUS.md 2026-11-01, 2026-11-08): the POST runs over it.
- **After a VM session BAR1 and BAR3 are in VM mode**: the VxD's BAR1
  DMA object and BAR3 VM (0x1704 = `4003fee0`, 0x1708 = `80000422`,
  0x170c = `80000420`); neither QEMU's bus reset nor the VBIOS's POST
  clears PBUS. Linux tools then read VRAM through the dead VM's page
  tables: `vram-test` failed with 49152, 262143 and 243712 mismatches
  (2026-11-07). `nv50_core_open` puts both back to linear when it finds
  them set, as nouveau's bar fini does, and `make hw-test` passes right
  after a VM session (2026-11-08, 2026-11-10). Binding nouveau once
  (`switch-gpu.sh nouveau`, then `vfio`) had the same effect, without a
  host reboot (2026-11-08).
- **PMC_INTR_EN (0x140) comes through the bus reset and the POST** as
  the last owner left it, and with it at 1 the card asserts its line as
  soon as any PMC source is pending, whoever owns it or nobody (section
  4.5). Until 2026-11-15 a VM session left it at 1 and the BARs in VM
  mode; since then the VxD leaves 0x140 = 0 and both BARs linear at a
  shut down and a restart, every `nv50tool` command unarms at its open
  and its end, and only an owner that is killed (QEMU, a tool in a hold)
  leaves it armed.
- **Do not read or write BAR1 or BAR3 from outside after a killed
  session** (the monitor's `xp`/`pmemsave` on the guest's 0xE0000000 or
  0xFA000000, a DOS program's VBE linear framebuffer) while 0x1708/0x170c
  still show the last session's VM mode: after the POST such an access
  returns zeros and latches a fault that nothing acks (0x100c90 bit 31,
  PFIFO INTR bit 4, PMC_INTR bit 8; 2026-11-15). BAR0 is safe.
  `tools/vm/poststate.py` checks the two registers before it reads.
- **A display mode outlives `nv50tool`.** vfio's release does not reset
  PDISPLAY: a mode set by `nv50tool disp-set` stays up after the tool
  exits (2026-11-08).
- **No FLR.** A wedged card may need a bus reset (rebinding), and failing
  that a host reboot. Save work first.

### 4.5 Recovering the card

| Symptom | Cause | Recovery |
| --- | --- | --- |
| Linux tools read wrong VRAM after a VM session | BAR1/BAR3 left in VM mode (4.4) | none needed since 2026-11-08 (`nv50_core_open`); else one nouveau bind |
| Windows froze after the VxD's init on every boot; the card asserted IRQ 16, which the host's mouse controller shares (`irq 16: nobody cared`) | QEMU was killed 9 s into a boot and the VM started again over the card in that state (2026-11-07) | host reboot. Do not kill QEMU during the first seconds of its boot. Probably the next row's cause, which was not known then |
| Windows stops about 11 s into its boot with no log line after the VxD's load (or before it), nv50.drv never starts; the host counts some 53000 interrupts a second on the card's line (`grep vfio /proc/interrupts`), and after `hmp quit` its kernel logs `irq 16: nobody cared`, `Disabling IRQ #16` | a PMC interrupt source pending with PMC_INTR_EN left at 1 by the last session and no owner of the line: `nv50tool peek 100` shows it (`00000100` with `peek 2100` = `00000010` after a fault through a BAR in VM mode, 4.4). Neither the bus reset nor the POST clears it, so every start repeats it (2026-11-15, `docs/hw/display.md` "What survives the VM's POST") | With the driver of 2026-11-15 or later: wait, the VxD's open ends the storm (its warning "PMC_INTR_EN ... left armed by a previous owner"; desktop after 278 s in the VM) and a normal session no longer leaves the state. Otherwise, or to save the four minutes: `vmctl.py hmp quit`, any `nv50tool` command (one `nv50tool disp-init` also acks the source: 0x100, 0x140, 0x2100 then read 0), start the VM. No host reboot. The host's line is enabled again by the next VM start. `nv50tool storm-state` makes the state for a test |
| The display engine busy for good after Linux-side `disp-*` experiments; nouveau's probe fails too ("core827d allocation failed: -16") | a supervisor stage dropped (a test hook) left the core channel busy (`0x610200` = `0x8f0d0008`) | `nv50tool --force post` brings the engine back to the VBIOS's idle state; the picture then needs the VBIOS's own x86 display init, i.e. a VM start (2026-11-08) |
| The first `native-set` of a session finds the engine wedged (0x6194e8 = 0x803, INTR_1 bit 8, head 0 at 800x525) | the state a FULL release leaves on Linux | one `nv50tool disp-init`, not `post --force` (2026-11-08). A Linux-side hazard only: in the VM the VBIOS answers the handover |
| The VM stops in the card's option ROM at boot: no signal, the CPU in real mode at 0000:0003 with ES=C000; after `hmp system_reset` Windows loads its VxDs (the VxD's serial lines come) but the System VM loops in the BIOS (V86, segment F000) with the output off and nv50.drv never starts | seen once, 2026-11-14 16:53, at the restart after a graceful shutdown (cycle.sh, the fifth VM start of that host boot); the cause is not known | `vmctl.py hmp quit`, then a fresh start (run-win98.sh or cycle.sh): it booted normally |
| A full-screen DOS box or a text mode shows sparse dots instead of letters; no Windows 98 boot logo | the host iGPU claims 0xA0000-0xAFFFF (5.7 "VGA memory") | `run-win98.sh` clears it at every start since 2026-11-14; by hand: `hmp stop`, `igpu-vga.sh vgamem-off`, `hmp cont`, then restart the guest |
| The second Alt+Enter of a session ends in an invisible blue screen ("fatal exception 0D at C000:FFFF", readable with `nvapeek -t rawmem -b 1 b8000 fa0`); a shutdown after a full-screen DOS box never powers off | the VBIOS image at 0xC0000 overwritten by the VDD's blank fill (5.7, romguard.py) | `romguard.py` running (see `$VM_DIR/romguard.log`); without it `hmp quit` and a fresh start |
| Anything else | | rebind (switch-gpu.sh both ways); host reboot |

`make hw-test` runs on the card bound to vfio-pci with the VM off, on a
card nothing has used since the host booted, or after a VM session (which
`nv50_core_open` handles), or after a nouveau bind. Before the
2026-11-08 fix the rule was "a card nothing has used since the host
booted"; confirmation runs of new card tests are still done that way
when possible (testing.md).

### 4.6 Reference dumps and traces under nouveau

Rule 5 wants nouveau's register state and sequences before our code runs
on a part of the card. With the card on nouveau (`switch-gpu.sh nouveau`;
nouveau POSTs the card if needed and sets a mode):

- **Register dumps**: `nv50tool dump` works only over VFIO, so under
  nouveau `tools/linux/nouveau-dump.sh OUT` reads the same ranges with
  envytools' `nvapeek` (PMC 0x0+0x1000, PBUS 0x1000+0x1000, PFIFO
  0x2000+0x2000, PTIMER 0x9000+0x1000, PFB 0x100000+0x1000, PGRAPH
  0x400000+0x10000, PDISPLAY 0x610000+0x10000), keeps `OUT.raw` and
  converts it to `nv50tool dump`'s format (`nvapeek2dump.py`) so the two
  diff line by line. It runs as the user; only `nvapeek` goes through sudo
  (the root-owned copy, section 3.5); lockdown must be off. Name the files
  `<date>-<state>.txt` in `ref/dumps/` (`ref/README.md`). Reading these
  ranges under nouveau raises PBUS MMIO read faults in PFB
  0x100000-0x100fff (nouveau logs `bus: MMIO read of ... FAULT`,
  rate-limited to 10 lines; the faulting reads return 0; benign: nouveau
  acknowledges them and keeps working) (2026-11-01). Single registers worth
  recording with every new card: `nvapeek 0` (BOOT0), `nvapeek 1540` (the
  unit mask), `nvapeek 10020c` (VRAM size).
- **A monitor without EDID** gets no mode from nouveau; force the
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
  binds nouveau, forces DVI-I-1 on, runs `kmscube` for 5 s as the user,
  marks the phases through `trace_marker` ("nvlegacy: bind", "force
  DVI-I-1", "kmscube start", "kmscube end", "done"), reads the
  non-consuming `trace` file once at the end, writes the VERSION and
  PCIDEV header lines `trace` lacks, and checks that every CPU's overrun
  and dropped-event counts and the malformed-line count are 0. mmiotrace
  takes all but one CPU offline while it runs; the desktop gets slow.
  **Do not stream `trace_pipe`**: on 7.0.0-42-generic a `cat trace_pipe`
  reader silently lost 3701 chunks of a 1.42M-line trace (records cut
  mid-line, no "Lost events" mark; seen as a context-program upload of
  142 of 259 words) (2026-11-01). nouveau uploads the context program
  when the GL program first uses PGRAPH, not at bind. `DRI_PRIME=1
  glxgears` in the GNOME session also drives a channel on nouveau (section
  4.2). The script binds nouveau with `driverctl unset-override`, which
  did the job for the 2026-11-01 traces but does nothing since 2026-11-07
  (4.3); see tools.md.
- **Keep raw traces out of git** (large); commit `mmt2trace.py convert`
  output when reasonably small, else a compressed copy under `ref/dumps/`
  (`2026-11-01-nouveau-bind-warm.trace.xz`, 2066279 events, 0 overrun, 0
  dropped).
- **Decode the VBIOS** with `ref/envytools/build/nvbios/nvbios <rom>`
  (the ROM file of 5.8).

## 5. The Windows 98 SE virtual machine

Plain QEMU started by a script in the repository (`tools/vm/run-win98.sh`),
not libvirt: `x-vga=on` needs raw QEMU options anyway, and a script is
easier to change. One vCPU, 512 MB.

### 5.1 Configuration: vm.conf

| Variable | Default | What |
| --- | --- | --- |
| `GPU_BDF` | `0000:01:00.0` | the card (`lspci -nn \| grep -i nvidia`) |
| `IGPU_BDF` | `0000:00:02.0` | the host's integrated graphics, whose VGA I/O decode is switched off during a VM run |
| `VM_DIR` | see above (environment overrides) | where the VM's files live |
| `DISK` | `$VM_DIR/win98.qcow2` | C: |
| `TRANSFER`, `TRANSFER_MT` | `$VM_DIR/transfer.img`, `$TRANSFER@@1M` | D:, and its mtools address (FAT32 at 1 MiB) |
| `GAMES`, `GAMES_MT` | `$VM_DIR/games.img`, `$GAMES@@1M` | E: |
| `GAMES_SRC`, `GAMES_SIZE` | a `Games` directory in the home directory (environment overrides); 16 (GiB, sparse) | what `make-games.sh` copies |
| `ROM` | `$VM_DIR/gts250.rom` | the card's option ROM for QEMU, used when it exists |
| `SERIAL` | `$VM_DIR/serial.log` | COM1 |
| `DEBUGCON` | `$VM_DIR/debugcon.log` | port 0xE9 |
| `MON` | `$VM_DIR/mon.sock` | QEMU's HMP monitor socket |
| `MEM` | 512 | MB; Windows 98 is happiest at or below 512 MB |
| `DEPLOY` | `tools/vm/deploy/` in the repository | exported as `\\10.0.2.4\qemu` |
| `VM_KBD`, `VM_MOUSE` | stable `/dev/input/by-path` / `by-id` paths of the host's keyboard and mouse | for `VM_INPUT=evdev` |
| `VM_GRAB_TOGGLE` | `shift-shift` | keys that switch evdev input between host and guest |
| `VM_SOUND` | `sb16` | `sb16` or `none` |
| `VM_CPU` | `pentium3,+sse2` | the guest CPU model; plain `pentium3` tests the HAL refusing to load on a CPU without SSE2 |

### 5.2 Disks

    tools/vm/make-transfer.sh      # $DISK (8 GB qcow2) and $TRANSFER (2 GiB raw), once
    tools/vm/make-games.sh [src]   # $GAMES from $GAMES_SRC (VM off)

| IDE slot | Drive | Image | Notes |
| --- | --- | --- | --- |
| primary master (index 0) | C: | `$DISK` | qcow2, offline snapshots (5.5) |
| primary slave (index 1) | D: | `$TRANSFER` | raw, MBR with one FAT32 LBA partition (type 0x0c) at sector 2048, label TRANSFER. Windows 98 does not use an unpartitioned fixed disk; with the partition it shows as D: "TRANSFER" (verified 2026-11-01). Host side: `mcopy -i "$TRANSFER_MT" file ::/` |
| secondary master (index 2) | E: | `$GAMES` | 16 GiB sparse FAT32, a copy of `$GAMES_SRC` without CD images; attached when the file exists; read-write |
| secondary slave (index 3, `ide1-cd1`) | F: | `$VM_DIR/cd.iso` or empty | CD drive (5.12) |

**Transfer disk rules.** Files move only while the VM is off, with two
exceptions: an in-place overwrite of a file of the same size (`dd
conv=notrunc` at the file's data offset from `mshowfat`), and the dev loop
(5.10), where the guest restarts before it reads D: again and never
writes to it. A running Windows keeps D:'s directory cached and does not
see files added from the host. Guest tools that need to hand files back
(the hello loader, nvinfo) write them to D:.

**Games disk.** The guest writes only to the copy (installs, saved
games); `$GAMES_SRC` is never touched, and rebuilding the image discards
everything the guest wrote. `make-games.sh` refuses while a VM has the
image attached.

**Adding a large file to the games disk: from the host, with the VM
off.** Inside the guest, writes to E: crawl and stall Windows: on
2026-11-16 nvagent's PUT of Quake III's 479 MB `pak0.pk3` stopped
answering at 44 and at 69 MB (the agent unreachable for minutes), and a
Win32 `CopyFile` from the CD (`tools/win98/wcopy`) had written nothing
after 15 minutes. Killing that copy (`nvremote kill --hard`) froze the
whole guest (clock stopped, no disk writes after, QEMU at 100 %): on
Windows 9x never terminate a process in the middle of file I/O. The way
that works: shut the VM down, `mcopy -i "$GAMES_MT" -s -o -Q DIR ::/`
(`$GAMES_MT` = the image at its partition offset, vm.conf), boot; 479 MB
take seconds and the guest's own files on E: stay. Inserting a game CD
(`hmp change ide1-cd1`) starts its autorun menu in the guest.

### 5.3 Installing Windows 98 SE (Windows 9x QuickInstall)

As done 2026-11-01, headless: Windows 9x QuickInstall v1.1.0 (oerg866),
variant "Windows 98SE (Patched, Stock Installation, DirectX 6.1a)", with
its extras folder copied (3DMark 99/2000/2001 and other tools land on C:).

**Its El Torito loader hangs under SeaBIOS**: a division by zero in its
progress bar, the size it divides by reads 0. QEMU therefore boots the
installer kernel directly, with the ISO as CD:

    xorriso -osirrox on -indev <quickinstall.iso> -extract /bzImage.cd "$VM_DIR/qi/bzImage.cd"
    tools/vm/run-win98.sh install <quickinstall.iso> "$VM_DIR/qi/bzImage.cd"

`run-win98.sh install <iso> <kernel>` passes the kernel with `-append
"${INSTALL_APPEND:-tsc=unstable libata.dma=7 noapic acpi=off}"`, the
arguments the ISO's boot prompt passes. The upstream report is written up
in `issues/`.

In the installer: [DISK] > sda > wipe > cfdisk (one primary FAT32 LBA
partition, bootable, write), [INSTALL] > sda1. After "installation was
successful", stop QEMU (the `-kernel` boot would repeat) and boot from
disk with `run-win98.sh std`; the first boot detects hardware, reboots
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
   Windows' driver database; install it from `D:\VBEMP` (`vbemp.inf` and
   `vbemp.cab` extracted from the ISO's `driver.ex`) through Display >
   Settings > Advanced > Adapter > Change > Have Disk; then True Color (32
   bit) at 1024x768. Offered depths: 2, 16, 256, 16-bit, 32-bit (no
   24-bit, as in the card's VBE list). Guest restarts re-run the card's
   option ROM without trouble. Snapshot `clean-install`.
3. **COM1 disabled** in Device Manager (Ports > COM1 > "Disable in this
   hardware profile"), so Windows' serial driver leaves the port to the
   VxD (5.9).
4. **The boot menu** in MSDOS.SYS (5.9). Snapshot `p2-base`.
5. nv50 from `drv16/nv50.inf` (Display Properties > Advanced > Adapter >
   Change > Have Disk, or `tools/vm/install-display.sh 'd:\nv50'`), and
   the dev loop's `AUTOEXEC.BAT` line (5.10).

JHRobotics' patcher9x (Windows 98 under KVM may need it; the plan
expected it on this i5) was not needed with QuickInstall's patched build.
The setup
CABs are on C: in `C:\WINCD` (QuickInstall copies them), so Windows finds
its drivers without a CD. 3DMark2000 v1.1 (the free edition: "Purchase
Later" at the registration step) comes from the extras'
`Tools/3DMARK00.exe`, 3DMark2001 SE from the extras as well.

**From a Windows 98 SE CD instead** (the original plan, not used): boot
the ISO on QEMU's standard VGA, where Setup is far happier, e.g. with
`run-win98.sh install win98se.iso` (`-vga std -cdrom ... -boot d`); after
Setup run patcher9x from the transfer disk, install the DirectX runtime
and VBEMP, and take an offline snapshot.

### 5.4 Driving the installer and the desktop blind

Without a window (the default), `tools/vm/vmctl.py` takes screenshots of
the emulated VGA (`shot x.png`, only with `-vga std`) and sends keys over
the monitor socket. What works:

- Alt+letter shortcuts work in some dialogs and not in others (Display >
  Advanced needs Tab); Ctrl+Tab switches property-sheet tabs; a mode
  change is confirmed with "y" within 15 s.
- Answering "keep this setting?" with Y through QEMU's sendkey reverted
  the mode twice; "restart with the new settings" kept it (2026-11-06).
- The Run dialog completes a typed command from its history: send Delete
  before Enter (2026-11-09).
- Restart: `vmctl.py keys ctrl-esc`, `u`, `r`, `ret`.
- Display Properties opens with `control desk.cpl` from the Run dialog
  (hosted by RUNDLL32.EXE).

### 5.5 Snapshots

Offline snapshots of `$DISK` are the undo button; take and restore them
only with the VM off (`qemu-img snapshot -l|-c NAME|-a NAME "$DISK"`).
Live `savevm` does not work with a passed-through device.

| Snapshot | State |
| --- | --- |
| `qi-installed` | QuickInstall's copy done |
| `win98-base` | after the first boot |
| `dx9c` | DirectX 9.0c installed |
| `clean-install` | VBEMP at 1024x768x32 on the passed-through card (2026-11-01 20:10) |
| `p2-base` | `clean-install` plus COM1 disabled and the boot menu, taken after a clean power-off (2026-11-01 21:30); the base for installing nv50; without the dev loop's AUTOEXEC.BAT line |
| `nv50-d1` | nv50.drv (D1, unaccelerated) installed (2026-11-01) |
| `nv50-stab-2026-11-15` | the stabilisation track's guest (2026-11-15 13:31, after a clean Start > Shut Down): nv50 through DEVCOPY, the benchmarks and games on C:, nvagent and nvinput, DirectX 9.0c; the latest named snapshot |

There is no snapshot with vmdisp9x's vesamini: with vesamini active the
guest never finishes shutting down (black screen after the DRV's
`Disable`, the VxD's System_Exit never logs, no power-off; with vga.drv,
VBEMP or nv50 it powers off), so such a snapshot would follow a forced
stop. vesamini's patched debug build (the NE fixup corrected, logging to
COM1 and port 0xE9), its INF and the logs of its runs are kept in
`$VM_DIR/vmdisp9x-dbg/`, to reinstall from D: if a VBE reference desktop
is ever needed. Since `nv50-d1` the guest has gained the benchmarks on C:
and every later driver through the dev loop; a new snapshot is open
(open-points.md §7).

### 5.6 Starting the VM: run-win98.sh

    tools/vm/run-win98.sh                          # the GTS 250 passed through as the primary VGA
    tools/vm/run-win98.sh std                      # QEMU's standard VGA, card untouched
    tools/vm/run-win98.sh install <iso> [kernel]   # installer on standard VGA (5.3)

| Variable | Values | Effect |
| --- | --- | --- |
| `VM_DISPLAY` | `none` (default), `gtk`, ... | QEMU's `-display`; without a window the VM is driven through the monitor socket |
| `VM_INPUT` | `tablet` (default), `window`, `evdev` | how keyboard and mouse reach the guest (5.13) |
| `VM_NETHID` | `1` (default), `0` | an external USB keyboard and mouse (USB 1209:0001) on the guest's bus when it is plugged in (5.13) |
| `VM_CD` | an ISO path | the CD drive holds that image at boot (through the link `$VM_DIR/cd.iso`: QEMU's `-drive` takes no spaces or commas in a file name); without it the drive is empty |
| `VM_SOUND` | `sb16` (vm.conf default), `none` | Sound Blaster 16 and AdLib (5.12) |
| `VM_GRAB_TOGGLE` | `shift-shift` (default), `ctrl-ctrl`, `alt-alt`, `meta-meta`, `scrolllock`, `ctrl-scrolllock` | the evdev switch keys |
| `VM_CPU` | `pentium3,+sse2` (vm.conf default) | `-cpu` |
| `VM_AGENT_PORT` | a host port | forwards `127.0.0.1:<port>` to the guest's nvagent (TCP 9898) |
| `VM_KBD`, `VM_MOUSE` | device paths | evdev devices |
| `INSTALL_APPEND` | kernel arguments | for `install <iso> <kernel>` |

What every mode passes: `-machine pc,accel=kvm`, `-cpu $VM_CPU`, `-m
512`, `-rtc base=localtime`, the IDE disks of 5.2, a PCnet network card on
QEMU's user network (with `smb=$DEPLOY` when `smbd` is installed; QEMU
refuses to start with `smb=` otherwise, so the script then warns and
leaves it out; with `VM_AGENT_PORT` a `hostfwd`), `-serial
file:$SERIAL`, `-debugcon file:$DEBUGCON`, `-monitor
unix:$MON,server,nowait`, `-gdb tcp:127.0.0.1:1234` (local only), and the input and sound
options. The passthrough mode adds `-vga none -device
vfio-pci,host=01:00.0,x-vga=on[,romfile=$ROM]`.

The passthrough mode refuses unless the card is bound to vfio-pci, turns
the iGPU's I/O decode off (5.7) and turns it back on when QEMU exits.
Every mode refuses while a QEMU already runs on `$DISK`: a second QEMU
fails on the passed-through card, but only after it has replaced the
monitor socket, which cuts the running VM off from vmctl.py (2026-11-02).

**Do not edit run-win98.sh while a VM it started runs.** sh reads the
script as it goes, and the rest of the run (the iGPU restore after QEMU
exits) then reads the edited file.

**Do not kill QEMU during the first seconds of its boot** (4.5).

### 5.7 Passthrough and the iGPU's VGA decode

With `x-vga=on` the GTS 250 is the VM's only VGA; SeaBIOS runs the card's
VBIOS from its option ROM, and Windows 98 boots on the real card. Legacy
VGA routing on an Intel-graphics host is the known weak spot, and it is
real on this one: i915 leaves the iGPU's PCI I/O decode on and tells the
VGA arbiter it decodes nothing legacy ("decodes=none"), so the arbiter
never turns it off, and per i915's own comment (display/intel_vga.c) the
iGPU takes every VGA I/O access while its I/O decode is on, whatever the
bridge's VGA routing says. Sampled during a VM run: iGPU `I/O+`
throughout, GTS 250 `I/O+ Mem+`, root port 00:01.0 BridgeCtl `VGA+`. The
card's option ROM then read Intel values from 0x3c0-0x3df and never
returned to SeaBIOS: it looped (warm card, monitor attached) or ran off
into empty memory (cold card, or warm without a monitor: KVM "emulation
failure" at EIP 0xa0000 / 0x9ffff); the guest stayed black (2026-11-01).
The first theory, that a second POST of a warm card hangs, did not hold:
warm or cold does not matter.

**The fix in use:** `tools/vm/igpu-vga.sh off` clears only bit 0 (I/O
space) of the iGPU's PCI COMMAND register (`setpci -s 00:02.0
COMMAND=0:1`; 0407 becomes 0406) for the duration of a VM run; i915 drives
the host display through MMIO and does not need it, and the host desktop
is unaffected. `on` sets it again (i915 notes that some machines hang at
reboot without it); `status` shows it. `run-win98.sh` and `vbe-modes.sh`
do both. With it the ROM finished and GRUB printed the VBE mode list 12 s
after the start.

**VGA memory: the iGPU's decode of 0xA0000-0xAFFFF** (2026-11-14). The
I/O fix leaves the memory half. With "Init Display First: IGP" the iGPU
is the boot VGA and its VGA registers keep the memory decode on:
Miscellaneous Output reads `0x23` at 0x3CC (bit 1, RAM enable) and GR06
`0x05` (memory map 01: 0xA0000-0xAFFFF), read through the QEMU monitor's
port commands with the iGPU's I/O decode switched on for the moment and
the guest stopped (the card's own read `0x67`). The iGPU then claims
that range; 0xB0000-0xBFFFF goes to the card. Evidence, with Windows on
the native desktop: the host's 0xA0000 (`nvapeek -t rawmem`) held 64 KiB
of plain memory, 16-byte runs of card B's ROM (file offset 0xC290 on)
alternating with text-buffer words, 0xB0000-0xB7FFF read `ff`, 0xB8000
the card's text; the card's VRAM (BAR1, first 256 KiB: the four VGA
planes byte-interleaved, `VRAM[4 * address + plane]`) had the characters
and attributes and an almost empty plane 2. What it looks like: every
text mode from the POST on is sparse dots in glyph positions (the
Windows 98 startup menu, a full-screen DOS box; attributes and the
cursor are right), mode 13h shows nothing (no boot logo), and the VBIOS
is damaged (it uses 0xA000 during its POST: on 2026-11-14 a boot ended
with the image at 0xC0000 not the POSTed one). With bit 1 cleared
(`0x21`) the host reads `ff` at 0xA0000, and the next boot showed the
startup menu in its font and the boot logo. With PEG first the iGPU is
not the boot VGA and the problem does not arise.

`tools/vm/igpu-vga.sh vgamem-off` clears the bit, `vgamem-on` sets it.
The user cannot write host ports, so the write goes through a QEMU that
holds the card: with the iGPU's I/O decode on (the existing sudoers
line) the monitor's `i` and `o` land in the iGPU. The guest must be
stopped meanwhile, and QEMU maps the card's VGA ports only while the
guest's copy of the card's PCI COMMAND has I/O space on (before the
guest's BIOS has run the monitor reads `0xff`), so the script sets that
bit through the guest's configuration ports 0xCF8/0xCFC and puts it
back. `run-win98.sh` starts QEMU stopped (`-S`), calls `vgamem-off` and
continues (`VM_IGPU_VGAMEM=0`: not). The bit stays as written until the
host reboots; nothing on the host uses the iGPU's VGA memory. **Do not
edit `run-win98.sh` while a VM it started runs**: the shell reads the
script as it goes, and on 2026-11-14 an edited copy ran its exit trap
(iGPU I/O decode on) under a running guest.

**The video ROM shadow: `tools/vm/romguard.py`** (2026-11-14). Windows
98's VDD blank-fills the pages 0xB8-0xC7 when the System VM gets the
display back from a full-screen DOS box (`docs/ddi/runtime.md`). On a PC
the second half goes to write-protected ROM. In the VM the range
0xC0000-0xCDFFF is read-only for KVM (`info mtree -f`: `rom`), the
guest's writes come back to QEMU as MMIO exits, and QEMU 10.2.1 stores
them in the RAM behind the i440FX PAM alias: after the first return from
a full-screen DOS box 0xC0000-0xC7FFF reads `20 07` throughout
(`pmemsave`). The VBIOS is dead from then on: the second Alt+Enter ends
in "A fatal exception 0D has occurred at C000:0000FFFF" (the blue screen
is invisible on the native desktop: the text is in 0xB8000, the head
still shows the desktop), the shutdown's INT 10h never returns (the VM
does not power off), a VBE 4F02 answers 014F. `romguard.py` polls the
64 KiB through the monitor, takes the image as the POST left it as its
reference, and writes it back through QEMU's gdb stub (physical-memory
mode; the VM stops for a few ms) once a change has settled; nothing is
written while the range is writable (a reset). `run-win98.sh` starts it
with the passed-through card (`VM_ROMGUARD=0`: not; **a client that
holds the monitor socket for more than 30 s ends it**: it opens the
socket for each command with that timeout and exits when it gets no
answer, "done" in its log, and the next return from a DOS box then
faults as above, 2026-11-15; a tool that polls the monitor opens a
connection for each poll, about 1 ms each), its log is
`$VM_DIR/romguard.log`: one "restore" line per return from a full-screen
DOS box. The return itself takes about 9 s in the VM: the fill's 64 KiB
of byte writes are trapped one by one. A debugger on `127.0.0.1:1234` and the
guard exclude each other (QEMU's stub takes one client). The QEMU
finding is in `issues/qemu-pam-readonly-kvm.md`.

Escalation steps kept in case it comes back: pass the ROM explicitly
(5.8); boot the host with `video=efifb:off` so nothing claims the VGA
console early; failing all, a cheap second PCIe graphics card (any AMD
model with open drivers) in the board's second x16 slot for the host,
the iGPU disabled, VGA left to the GTS 250.

### 5.8 The card's option ROM file

`run-win98.sh` passes `$ROM` as `romfile=` when the file exists. Dump it
with `build/nv50tool rom "$ROM"` over VFIO (PROM through BAR0; if the file
does not start with `55 aa`, use sysfs: `echo 1 >
/sys/bus/pci/devices/0000:01:00.0/rom; cat .../rom > "$ROM"; echo 0 >
.../rom` as root). The dump of 2026-11-01: signature 55 aa, 119 blocks =
60928 bytes, checksum 0, PCIR 10de:0615, code type x86, version
62.92.89.00.07, SHA-256 of the 64 KiB file
`a05ecbcc6cc0240f7d0dbb39f949e1180ab0cc540b1da166c5c6a8c743f41f3c` (card
A). **The file must be the installed card's**: SeaBIOS runs it, init
scripts and memory setup included. Since the card swap of 2026-11-14 it
is card B's dump (62.92.AF.00.0B, 121 blocks = 61952 bytes, checksum 0,
SHA-256 `8ed1c39eaa9201000227e1b69acbca4dbcfed7043cc244d9a35ca84729fc6db2`);
both images are kept in `$VM_DIR` as `vbios-<version>.rom` (`vbios-62.92.89.00.07.rom`, `vbios-62.92.af.00.0b.rom`), where the core tests look for them: `test_clk` checks the performance table of every image it finds, `test_bios` uses card A's image (its script listing is card A's) and skips its card-specific part without it
(docs/hw/card.md "Board variants"). After changing the card, dump the new
one before the first VM start. The images are NVIDIA's firmware and stay
out of git. `vbe-modes.sh` takes
`VBE_ROMFILE=none` to let QEMU read the ROM BAR itself.

### 5.9 Logs: COM1, port 0xE9, the log ring, the boot log

| Channel | Who writes | On the host |
| --- | --- | --- |
| COM1 (`-serial file:$SERIAL`) | nv50core.vxd (its `os_log` lines, `[E]`/`[W]`/`[I]`/`[D]`), written to the UART's ports directly | `$SERIAL` |
| Port 0xE9 (`-debugcon file:$DEBUGCON`, QEMU's debugcon) | nv50.drv's debug build (`nv50drv:`), nv50hal.dll (`nv50hal:`), the test tools (`ddtest: ...`), nvinput.vxd's pre-call lines; from DOS boxes too (`DEBUG.EXE`'s `o e9 41`) | `$DEBUGCON` |
| The VxD's log ring (4 MiB of locked memory) | the VxD's own lines always; nv50.drv's, the HAL's and the test tools' when `LogTo` says so | `nvlog` writes it to `C:\NVLOG.TXT`; then `vmget.sh` or nvremote |

QEMU truncates both files when it starts. COM1 is disabled in the guest's
Device Manager (snapshot `p2-base`) so Windows' serial driver does not
fight the VxD over it; a debug VxD's lines land in `$SERIAL` with the
port enabled or disabled (2026-11-01). Ring-3 code in the System VM
reaches port 0xE9 (`tools/win98/e9test`, 2026-11-01); whether ring-3
writes to a COM port reach QEMU was never established.

**LogTo.** The DWORD `HKLM\Software\nvlegacy\nv50` `LogTo` (api.h "log")
picks the targets; the VxD reads it at load. 0 or absent is automatic:
under QEMU's debugcon (port 0xE9 reads back 0xE9; QEMU's `readback`
property) nv50.drv and the HAL write port 0xE9 and the VxD writes COM1,
as always in the VM; elsewhere (a PC: the port reads 0xFF) the two send
their lines to the ring and the VxD leaves COM1 alone. Otherwise it is
the sum of 1 (port 0xE9, and the VxD's lines on COM1), 2 (the ring) and 4
(the ring, with the VxD copying the lines to COM1 at 115200 baud: slow).
In the VM, `LogTo` 3 adds nv50.drv's and the HAL's lines to the ring as
well as port 0xE9; `LogTo` 2 is a PC's behaviour exactly (no port 0xE9,
no COM1: `$SERIAL` and `$DEBUGCON` stay almost empty). Verified in the VM
(2026-11-10): `log: ring of 1024 KB`, `LogTo 0 (automatic, QEMU's
debugcon), port 0xE9 reads e9`; nvlog wrote 1362 lines with time stamps;
with `LogTo` 2 only 4 lines reached debugcon after the reboot, and the
ring held the VxD's lines, 13 `nv50drv:` and, after `d3dtest fsaa`, 374
`nv50hal:` lines. The 13 were DriverInit's only: nv50.drv took its
buffer's linear address once, DGROUP moved before Enable, and every later
line was other code's bytes (on the i3 PC every `nv50drv:` line after
DriverInit, 2026-11-15; docs/toolchain.md). Since then the address is
taken at every line: in the VM with `LogTo` 2, 73 `nv50drv:` lines after
a boot, none garbled, and the move logged (`DGROUP moved in linear
memory: was 90969640, now 909ac480`, between DriverInit and Enable);
on the i3 after a boot 69 `nv50drv:` lines, none garbled, the move at the
same place (`9077c640` to `907bf480`).
The ring is 4 MiB since 2026-11-15 (1 MiB before: a PC's `d3dtest` run
writes 1 MiB of the HAL's lines and lost its first 27 result lines on the
i3): in the VM with `LogTo` 2 `d3dtest` left all 296 result lines and its
done line (0 failures) in the ring, 1.3 MB of log, nvlog reporting
`ring 4096 KB`.

**A console program holds up Windows' shutdown** (the i3 and the VM,
2026-11-15): a Win32 console program's console is a WINOLDAP window like a
DOS box's, and at the end of a session WINOLDAP asks "Windows cannot shut
down this program automatically ... Do you wish to terminate this
program now?" (Yes/No, No the default) before any WM_ENDSESSION reaches
anything. For a console started hidden (nvagent's `run --hidden`) the
question is invisible and the shutdown waits for good: an `NVLOG /follow`
left running that way stopped a restart of the i3 through nvremote (ping
and NetBIOS answered, the agent gone, the capture card dark until the
owner answered it by hand), and the VM did the same (no new boot after
150 s). A WM_CLOSE from `nvremote kill` to such a console window brings up
the same question (it stays on the screen; the process is terminated
after the grace time anyway). nvlog's `/follow` therefore gives its
console up at once when started hidden and, with a visible console, when
Windows first asks to end the session (its own invisible window is asked
before WINOLDAP's), and stops at WM_ENDSESSION, WM_CLOSE or a console
event with a last line saying which; VM: a restart through nvremote with
a hidden or a visible `/follow` running reboots in 50 s, and `kill` one
second after the start stops it with exit code 0.

The ring does not survive a reboot; `nvlog /follow`
keeps a file current for hangs.

**Boot log every boot.** MSDOS.SYS has `BootMenu=1`,
`BootMenuDefault=2`, `BootMenuDelay=2` (added 2026-11-01 with `attrib -r
-s -h c:\msdos.sys` and `echo ...>>c:\msdos.sys` from the Run box), so
every boot takes "Logged (\BOOTLOG.TXT)" after two seconds. BOOTLOG.TXT
names every VxD and 16-bit driver load and the failure code of a refused
one (`LoadFail = vesamini.drv Failure code is 0000`): the first place to
look when a display driver silently falls back to VGA. `win /b` does not
work from "Restart in MS-DOS mode" (Windows treats `/b` as a program to
run).

**Power management.** Windows blanks the screen after a while without
input; nv50.drv sees it as `SwitchToBgnd` in the log, and a key or mouse
move brings the desktop back (`SwitchToFgnd`, mode set, self-test)
(2026-11-02).

### 5.10 The dev loop

`C:\AUTOEXEC.BAT` has `if exist D:\DEVCOPY.BAT call D:\DEVCOPY.BAT`, and
`D:\DEVCOPY.BAT` (`install/devcopy.bat`) copies `D:\NV50\NV50.DRV`,
`NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL` and `NV50GL.DLL` into
`C:\WINDOWS\SYSTEM` before Windows loads them. The VM was installed
before the INF knew the OpenGL driver: its `OpenGLDrivers` value was
written once with `regedit /s` of `gl32/nv50gl.reg` (2026-11-15). The batch files need CRLF line ends: with bare
LF, COMMAND.COM runs nothing of DEVCOPY.BAT and the boot copy stops
without a message (an edit that dropped the CRs, 2026-11-14);
`deploy.sh` refuses `install/*.bat` without them. After a deploy, the
installed files' date in `C:\WINDOWS\SYSTEM` (`nvremote ls`) shows the copy
happened. One iteration:

1. Build and put the files on the transfer disk: `make deploy` with the VM
   off, or `mcopy -o -i "$TRANSFER_MT" <file> ::/NV50/` per file.
2. Restart the guest (Start, Shut Down, Restart; `vmctl.py keys ctrl-esc`,
   `u`, `r`, `ret`), or start the VM.

About 100 s to the desktop, instead of a shutdown, a revert to `p2-base`
and a reinstall. The line is not in snapshot `p2-base`. Remove it (or
DEVCOPY.BAT) to test what the INF installed. Writing D: while the guest
runs is safe here only because the guest restarts before it reads D:
again and never writes to it (5.2). Builds compared with each other are
built in separate git worktrees and deployed over the transfer disk
(2026-11-10).

The first installation of nv50 goes through the INF (5.3 step 5); the
dynamic VxD loading of the early phases (`CreateFile("\\.\D:\...\NV50CORE.VXD")`,
toolchain.md) is not used with an installed driver.

### 5.11 Test tools without a reboot: CD images

The transfer disk's directory is cached until the next boot, so tools
reach a running guest on a CD image instead:

    xorriso -as mkisofs -J -o tools.iso dir/
    tools/vm/vmctl.py hmp "change ide1-cd1 $PWD/tools.iso"     # "eject ide1-cd1" first to swap

Windows notices the media change, and the files are on F: at once. The CD
drive is the secondary slave (`ide1-cd1`) since the games disk took the
secondary master (2026-11-07); before that it was `ide1-cd0` and E:.
`run-win98.sh` adds the drive empty unless `VM_CD` names an image.
`make deploy` also puts the test tools into `D:\BENCH` for the next boot.

### 5.12 Games disk, CD images and sound

- **Games disk**: 5.2. E: in the guest; the owner's games install there.
  Duke Nukem 3D's DOS setup runs in a DOS box from E: (2026-11-07).
- **CD images**: `VM_CD=<iso> tools/vm/run-win98.sh`, or `hmp change`
  (5.11). Only data tracks reach QEMU's IDE CD drive: a game's audio
  tracks are lost (Motorhead's ten, 2026-11-10). A game CD's autorun
  window opens when the image is inserted; leave it.
- **Sound**: `VM_SOUND=sb16` adds QEMU's Sound Blaster 16 (port 220, IRQ
  5, DMA 1/5, DSP 4.05) and an AdLib OPL2 (388), played through the host's
  PulseAudio/PipeWire (`-audiodev pa`). They are ISA devices without Plug
  and Play, so Windows finds them only through Add New Hardware's search;
  the driver CABs are in `C:\WINCD`. Unreal Tournament played with sound
  (2026-11-07).

### 5.13 Keyboard and mouse

| `VM_INPUT` | Devices | For |
| --- | --- | --- |
| `tablet` (default) | QEMU's USB tablet plus PS/2 | the agent's headless runs. vmctl.py's keys go to the PS/2 keyboard; `hmp mouse_move` / `mouse_button` go to QEMU's active mouse, which is the tablet, for which Windows 98 has no driver: run `vmctl.py hmp "mouse_set 2"` once per VM start (the index is in `hmp "info mice"`) so they reach the PS/2 mouse. Dink Smallwood's menu ignored clicks until then (2026-11-02) |
| `window` | PS/2 only | `VM_DISPLAY=gtk` with `std` only: click into the window, QEMU grabs keyboard and mouse, Ctrl+Alt+G gives them back. Not with the card passed through: with `-vga none` QEMU has no graphical console, its window shows the parallel port's text console and takes the keys itself (2026-11-02); the script refuses the combination |
| `evdev` | the host's own keyboard and mouse (QEMU input-linux, `VM_KBD`, `VM_MOUSE`), `grab_all=on,repeat=on` | the owner at the machine. Both Shift keys switch them between host and guest (`VM_GRAB_TOGGLE`); QEMU's default, both Ctrl keys, does not work on the owner's keyboard, which has no right Ctrl (2026-11-07) |

**An external USB keyboard and mouse** (`VM_NETHID`, default 1; a
device outside this repository, USB id 1209:0001, that the host can
drive): `run-win98.sh` hands it to the guest's UHCI as QEMU `usb-host`
by vendor and product, so it comes back after the device re-enumerates;
the udev rule of `host-setup.sh` step 5 gives the device node to group
`nvlegacy`. `VM_NETHID=0` leaves it on the host. Verified in the VM
2026-11-14: typing, key combinations, DirectInput keys and mouse, exact
positioning (with Windows' mouse acceleration off), and the Win98
startup menu in BIOS boot protocol: its input enters where a hardware
keyboard's and mouse's does. nvinput.vxd stays as the software fallback.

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
steps of 5 mickeys, below Windows' acceleration threshold; exact at
1024x768 on the desktop (3DMark2001's dialogs, 2026-11-07). In a game the
pointer follows the game's own scaling: in Deus Ex's 640x480 menus it
moves 1.5 pixels per PS/2 mickey from the corner, and `click` overshoots
(2026-11-10).

**Keys and DirectInput.** QEMU's `sendkey` is a key at the emulated
keyboard controller, so DirectInput games see it; `vmctl.py hmp "sendkey
down 200"` holds a key for 200 ms. Game menus swallow keys during their
transition animations. nvagent's `keybd_event` keys do not reach
DirectInput (the nvagent repository's host/README.md); its VxD path does.

**Ctrl+Alt+Del** opens Windows' Close Program dialog; while it is up
Windows 98 freezes ring 3, nvagent included, so only input from outside
(QEMU's keyboard) can close it (2026-11-13).

### 5.14 Seeing the screen

With the card passed through, the picture is on the card's own outputs;
`vmctl.py shot` sees only QEMU's emulated VGA (`std` mode).

**The capture card** (MacroSilicon MS2130 on a DVI-I port through a
DVI-to-HDMI cable; `/dev/video0`, 1920x1080 MJPEG at 30 fps):

- **The stream is held open by `tools/vm/capd.py`** (the user service
  `nvlegacy-capd`, installed with `tools/vm/capd-install.sh`, running from
  login since 2026-11-15; `journalctl --user -u nvlegacy-capd` shows its
  clients and re-plugs). It is the one reader of the device: it writes
  `latest.jpg` and fans the MJPEG frames out on `$CAP_DIR/stream.sock` to
  any number of clients, each of which loses a frame rather than holding
  up the others (90 frames in 3.13 s to a test client, 2026-11-15).
  It checks the frames' size: after the host boot of 2026-11-17 the
  dongle delivered 640x480 for the whole session although ffmpeg asked
  for 1920x1080 (the same JPEG tables as before: capview's window showed
  the upscaled small frames as heavy compression); killing the reader
  gave 1920x1080 at once. capd restarts a reader whose frames stay at
  another size for 2 s, at most three times in a row, and logs every
  change of size (`journalctl --user -u nvlegacy-capd`).
  `capview.sh` is then a window on that stream, to open and close at will;
  `capshot.py` reads `latest.jpg`. To free the device for another program:
  `systemctl --user stop nvlegacy-capd`. Without capd, `capview.sh` reads
  the device itself as below.
- **Without capd, start `tools/vm/capview.sh` before the VM.** The MS2130 answers DDC
  (a 256-byte EDID) and shows up as connected only while its USB stream is
  open; closed, nouveau sees both DVI-I connectors disconnected, and the
  VBIOS, which chooses outputs and modes from the EDID at POST and at each
  VBE mode set, drives the DAC only (2026-11-08). With the stream open at
  POST the VBIOS takes the digital output (VBE reports 28 modes in 5120 KB
  instead of 27 in 7552 KB), treats the sink as an HDMI display, and the
  colours arrive right. The earlier "unreliable DDC" (2026-11-06) was
  whether a stream happened to be open. `capview.sh` shows a window
  (`ffplay`) and keeps `$CAP_DIR/latest.jpg` current (default
  `$XDG_RUNTIME_DIR/nvlegacy-cap`, a tmpfs) from one reader of the device;
  `--no-window` keeps only the file (for benchmarks, 5.19; with capd
  running it does nothing, capd is the headless reader); `--swap` puts
  swapped colour planes back in the window. The device can be opened by
  one process at a time.
- **Re-plugging the dongle ends the reader.** On 2026-11-15 the owner
  re-plugged it with capview's window open: `/dev/video0` was created
  anew, the window's ffmpeg had exited, ffplay stayed open on its last
  frame with nothing behind it, the stream was closed and the i3 booted
  with port 1 empty ("no screen found"); a new capview and a restart of
  the i3 brought port 1 back ("HJW HD TO USB (digital)", 1920x1080). Since
  then the window closes when its reader ends (ffplay `-autoexit`), and
  when the reader ended with "No such device" the script waits for the
  device and starts again (the re-plug path itself not yet seen run).
  After any re-plug: is a reader running (`fuser /dev/video0`, a fresh
  `latest.jpg`), then restart the card's PC, which reads the EDID at POST.
- **Latency**: the frames go to ffplay in NUT, undecoded, with their
  capture timestamps; a raw MJPEG pipe made ffplay play at its default 25
  fps against the dongle's 30, the pipe filled and the picture lagged
  about 0.9 s behind a mouse move the guest drew within 36 ms
  (2026-11-08). `-sync ext -framedrop` lets ffplay drop late frames.
- **`tools/vm/capshot.py out.png`** grabs one frame: from `latest.jpg`
  when capview runs and the file is under 2 s old (the first one written
  after the call), else from the device.
- **No signal for up to a second after opening**: the card sends its own
  "no signal" picture (flat grey 7, purple after the plane swap) even with
  the GTS 250 sending; 25 frames were too few, 35 enough, and sometimes
  the picture is there at once (2026-11-06). capshot skips 60 frames by
  default (`--skip N`) and exits 3 when the frame is still the no-signal
  picture.
- **DVI RGB taken for YCbCr**: without the EDID handshake the VBIOS's
  DVI output carries no AVI InfoFrame and the dongle decodes the RGB as
  YCbCr: black arrives as RGB (0, 133, 0). The JPEG planes are the
  original channels, Y = G, Cb = B, Cr = R (R and B at half horizontal
  resolution, 4:2:2); the card has no colour-space control (v4l2 offers
  brightness, contrast, saturation, hue only) (2026-11-06). capshot.py puts
  the planes back only when the frame looks swapped (chroma near 0 over
  large areas); `--raw` keeps ffmpeg's own conversion. That heuristic
  misfires on test patterns with large flat saturated areas (white comes
  out as (128, 255, 128)): use `--raw` for the native path's test
  patterns (2026-11-08).
- **Limits of the picture**: the dongle's chroma processing smears
  single-pixel columns (the I-beam's 2-pixel stem reads grey 6c instead
  of 61), so thin features cannot be checked pixel-exact with it
  (2026-11-08); white on dark blue (0x000060) made it deliver the whole
  frame in false colours, white on 0x303030 is right; and a pure black
  border region of certain widths around a scaled picture makes it show
  "no signal" (the driver's border colour is 0x010101 for that reason;
  docs/hw/). Frames are scaled to 1080 lines and JPEG-compressed: pixel
  tests and `fbdump.py` are the evidence, captures the overview.
- **A stream for a run**: `ffmpeg -f v4l2 -input_format mjpeg -video_size
  1920x1080 -i /dev/video0 -vf fps=1 f%03d.jpg` (the frames need the plane
  swap when the VBIOS drives the output without the EDID).
- With the capture card as the card's only display, BIOS screens, the
  Windows startup menu and safe mode are visible (2026-11-07). On the VBE
  fallback path the scan line DirectDraw reports counts the panel's 1080
  lines, because the VBIOS scales to a native timing on the digital output
  (2026-11-06).

**While the capture card is on the i3** (since 2026-11-14, the GPU
swap), `capshot.py` and capd show the i3's picture, not the VM's: for
the VM use nvagent's screenshot (`nvremote.py shot out.png`: GDI's
BitBlt of the desktop, which holds what the OpenGL ICD copied into it
too; served only between the agent's other commands, so not while a
`run --wait` is under way) or `fbdump.py`. `dosbox-rt.sh`'s picture
check then judges the i3's screen (2026-11-16).

**The analog monitor** (EIZO EV2436W, through a DVI-I-to-VGA adapter) is
for the owner's eyes and the webcam. It answers DDC with an EDID 1.3 on
its connector (2026-11-08); under nouveau on the other connector it had
answered DDC without an EDID and was forced on with `echo on >
/sys/class/drm/card1-DVI-I-1/status` (2026-11-01). The very first native
DAC run after plugging it in showed no signal and could not be reproduced
(most likely the monitor's input scan or deep standby).

**Exact pixels from VRAM**: `tools/vm/fbdump.py ADDR W H PITCH BPP
out.png` reads a surface through the guest's page tables with QEMU's
`memsave` (BPP 16 = R5G6B5, 32 = X8R8G8B8). nv50core's BAR1 window is at
guest linear 0x80038000 = VRAM 0 in the VM, so a flip-chain buffer or a
render target at its logged `fpVidMem` comes out as it is in VRAM
(2026-11-03). The native desktop starts at VRAM 1 MiB (since 2026-11-08),
so the screen is at the window's base plus 0x100000. For frames of a
running benchmark that belong together, pause the VM per sample: `hmp
stop`, `memsave`, `hmp cont` (2026-11-08).

**The webcam** (`tools/vm/camshot.sh OUT.jpg [skip]`, `CAM=/dev/videoN`)
photographs the monitor: it sets fixed exposure and continuous autofocus
every time (the C920 forgets its controls after a USB reset) and skips 60
frames (about 2 s) for the autofocus: a sharpness measure over DOS-box
text gave 121 after 3 frames, 178 after 15, about 210 after 30, 302-307
after 60 or 90, and at most 190 with any fixed focus (2026-11-02). For
timing questions the webcam may record video (30 fps, 33 ms exposure:
`ddtest latch`, 2026-11-02); watch the host's disk space. The phase 2-5
gate evidence was webcam photos of the analog monitor.

### 5.15 The QEMU monitor as a debugger

The HMP socket (`$MON`, `vmctl.py hmp ...`) is the main window into a hung
or misbehaving guest:

- `info registers`: where the guest CPU is (VMM looping, HLT in the APM
  BIOS, a ring-0 page-fault loop with constant CR2);
- `xp /Nx <addr>`: physical memory, including the card's BAR0 while
  Windows runs; polled every ~2.6 ms it traced the VBIOS's EVO takeover
  during a DOS-box switch (2026-11-08), and every 20 s the fan registers
  (2026-11-06);
- `x /Nx <addr>`: guest linear memory (e.g. an import slot of the HAL);
  scanning guest RAM found exception contexts after faults (2026-11-03);
- `memsave`, `stop`, `cont`: `fbdump.py`'s mechanism;
- `system_reset`: the only way out of some hangs; it resets the card too
  (4.4);
- `sendkey`, `mouse_move`, `mouse_button`, `mouse_set`, `info mice`,
  `change`/`eject`, `object_add`/`object_del`: input, media, devices.

QEMU also listens for gdb on `127.0.0.1:1234` (local only: the stub can read and write all guest memory).

### 5.16 Looking inside the guest's disk

    OUT=. tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT WINDOWS/SYSTEM.INI
    tools/vm/w9xreg.py SYSTEM.DAT 'class\display'

`vmget.sh` copies files off C: from a raw copy of the qcow2 (`qemu-img
convert -U`, then mtools at the 1 MiB offset); it works while the VM runs,
but a running guest's write cache is not on disk, so a file written in
this boot (a BOOTLOG.TXT after its first few KB) is garbage: shut the
guest down first. `w9xreg.py` prints the keys of a Windows 9x registry
file (CREG format, verified against the VM's SYSTEM.DAT, 2026-11-01)
whose path contains the substring. For display drivers:
`Enum\PCI\VEN_10DE&DEV_0615...\Driver` names the `Class\Display\NNNN` key
(`0002` in this VM), whose `DEFAULT\drv` and `minivdd` are the 16-bit
driver and the mini-VDD, and `Config\0001\Display\Settings` holds the
current `BitsPerPixel` and `Resolution`. In 16 colours Windows uses
`vga.drv` (the INF's `MODES\4\640,480` entry), not the installed driver,
and Display Properties then offers only the depths vga.drv allows (16, 256,
High Color; True Color only under nv50.drv).

**A failed display start leaves Windows on vga.drv** at every later boot,
even when the cause is gone (2026-11-06): choose High Color in Display
Properties and restart, or merge `install/nv50mode.reg`. Mode lists newer
than the installed INF were added to `Class\Display\0002\MODES` with
regedit (1920x1080 and 1920x1200, 2026-11-08).

**Driver settings persist** in `HKLM\Software\nvlegacy\nv50` across boots
(the VxD loads them; 12 boots in a row on 2026-11-13). ddtest and
d3d8test set vsync and frame-limit cases through the VxD, which stores
them, and put the settings back only when they reach their end, so a run
cut short leaves a case's value behind: check `nvset` before a benchmark.

### 5.17 Network, SMB and the remote agent

The guest has a PCnet card on QEMU's user network (slirp; Windows 98's
built-in AMD PCnet driver). The host is 10.0.2.2 as the guest sees it;
the host cannot reach the guest except through a `hostfwd`.

- **nvagent in the VM** (its own repository since 2026-11-18, found at
  `$NVAGENT_DIR`, default `../nvagent` next to this one; tools.md "Remote
  control"): `VM_AGENT_PORT=9898 tools/vm/run-win98.sh`
  forwards `127.0.0.1:9898` to the guest's TCP 9898; the snapshots in use
  have it installed in `C:\NVAGENT` (RunServices), otherwise run
  `D:\BENCH\NVAGENT.EXE /allow 10.0.2.2` in the guest (or `nvagent
  /install`; `make win98` puts the nvagent repository's build on
  `D:\BENCH` when there is one). Then `tools/remote/nvremote.py --host 127.0.0.1 --port 9898
  ping`. Verified 2026-11-10: ping, screensize, ls, put, get (141 KB), run
  with `--wait` and the exit code, typing into Notepad, clicks landing on
  the pixel, GDI screenshots, `/install` and a reboot (the agent answered
  again 20 s after it). Protocol, security and the input VxD: the nvagent
  repository's host/README.md and tools.md.
- **The SMB share** (`\\10.0.2.4\qemu`, the `$DEPLOY` directory): Samba
  is installed on the host and `run-win98.sh` adds `smb=` by itself, but
  the guest side (network client, mapping the share) has never been set
  up or tried; the transfer disk and CD images are the paths in use.
  Windows 98 needs SMB1 with LANMAN/NTLM authentication, which current
  Samba disables. The settings it needs are `server min protocol = NT1`,
  `lanman auth = yes`, `ntlm auth = yes`, `client min protocol = NT1`; an
  early idea put them into the host's `/etc/samba/smb.conf` `[global]`,
  which QEMU's generated configuration includes, but the later analysis (open-points.md §7) found that QEMU's
  built-in `smb=` cannot enable SMB1 and proposes an smbd of our own with
  its own smb.conf through `-netdev user,guestfwd=tcp:10.0.2.4:139-cmd:smbd
  ...`. Neither is tried; the gain is modest (driver changes need a guest
  reboot anyway, tools come by ISO).

### 5.18 What the VM costs: speed and clocks

- **The guest's IDE disks use DMA** since 2026-11-18 (the owner: Device
  Manager > Disk drives > each disk > Settings > DMA, restart). Before,
  they ran in PIO mode: installing 3DMark2000 wrote about 1 MB a minute
  (`rep outsw` to port 0x1F0), and Deus Ex's copy of a loaded save (8 MB
  into `Save\Current`) looked like a hang (docs/compat.md). With DMA an
  8 MB `nvremote put` takes 0.67 s to C: and 0.69 s to E: (about
  13 MB/s, the agent's network path included; Windows' write-behind may
  hide part of the disk time). A new guest install needs the checkboxes
  set again.
- **Guest clocks run slow under load.** On an idle guest QPC,
  `timeGetTime` and `GetTickCount` agree (3001 ms by QPC, 3002 by the
  others) and the head's line counter wraps 60 times per QPC second. Under
  Donuts' load the HAL's 600-flip statistics lines arrived 10.04 s apart by
  the host's clock but measured 9.66 s inside the guest, so Donuts' own
  frame counter showed 62 at 60 Hz (2026-11-02). Rates are judged on the
  line counter or the host's clock, not on guest time alone.
- **CPU reads of VRAM through BAR1 are slow under VFIO**: about 3 MB/s,
  about 1.3 us per 32-bit read; writes went at about 100 MB/s uncached and
  about 2.9 GB/s with write-combining (2026-11-02, docs/hw/).
- **Trapped I/O**: every VGA port access is a VM exit. The VBIOS clears
  the screen through the banked 64 KB VGA window with `rep stosw`, and a
  1600x1200x32 VBE mode set took about a minute that way (nv50.drv sets
  the keep-memory bit since, 2026-11-01); a 256-entry palette through the
  DAC ports took 8.4 ms (768 trapped OUTs; 0.45 ms through the VxD,
  2026-11-02); VBE 4F07 with BL=0x80 takes 32 ms a call; a register read
  through the VxD (REG_PEEK) 1.35 us.
- **MTRRs**: Windows 98's MTRR.VXD answers STATUS_NOT_SUPPORTED
  (c00000bb) in this VM, so the VxD sets write-combining for BAR1 through
  the PAT (2026-11-02, docs/hw/). The log entry of that day explains it
  with "this AMD host", which was wrong (the host is the Intel i5-3470,
  section 1); why it refuses is open (see open-points.md).
- **The card runs at the VBIOS's boot clocks** (core 399.6, shader 810,
  memory 399.6 MHz) under every driver of this project; nothing reclocks
  (2026-11-09, docs/hw/). Benchmark numbers are relative to that.
- **A clock read from ring 3 is a PIT read.** Windows 98's
  `GetTickCount` ends in VMM's timer code, which latches and reads the
  PIT (ports 0x43, 0x40), each access a VM exit: about 14 us a call
  (inferred from a profile: nv50gl.dll's one `GetTickCount` a pushbuffer
  batch was 4.9 % of Unreal Tournament 2003's fly-by, 17.8 calls a frame,
  `eipsample.py`, 2026-11-16, docs/plans/gl-perf-plan.md section 2).
  Quake III, Quake 2 and Unreal Tournament 436 spend 17, 25 and 6 % of
  their profiles in a second PIT routine of VMM's (their own clocks, by
  all appearance). A driver that reads the clock per draw or per batch
  pays it many times a frame here; on a PC a PIT access is an ISA cycle
  of about a microsecond (not measured on the i3).
- **One vCPU.** QEMU sits at 100 % of a host core under load, with about
  20 % system time on the host (half the vCPU's time in the host kernel)
  (2026-11-10). `perf kvm stat` needs root (`perf_event_paranoid` 4).

### 5.19 Host load and benchmarks

Anything else running on the host moves the guest's benchmark scores:
the game tests of 3DMark2001 SE are CPU-bound in the single-vCPU guest and
partly GPU-paced, so they move with host load; fill rate, polygon and
shader tests do not. Measured 2026-11-10 with one build: 21755 3DMarks
with capview's ffplay window (about 45 % of a core) and the GNOME remote
desktop running, all four cores at the 3.4 GHz all-core turbo; 22969 with
`capview.sh --no-window`, no remote desktop, the host 58 % idle. The
high-detail game tests gained most (Lobby high +12 %, Dragothic high +7 %,
Car Chase high +8 %), the low-detail ones 0-4 %, Nature 0. So, for any
comparison:

- close every capview window (ffplay alone decodes 1080p30 MJPEG on a
  second core); the stream stays open in capd, which only copies frames
  (without capd: `capview.sh --no-window`);
- log out of the remote desktop, build nothing on the host, and record
  `top` during the game tests;
- compare builds back to back in one session, not against old numbers;
- check `nvset` first (vsync and frame limit persist, 5.16).

The gates' vsync timing checks need the same quiet host: with `make`,
`make test` and `make win98` of another tree running on the host (four
jobs), `gates.sh` failed 16 ddtest checks (WaitForVerticalBlank, flip
rates per refresh) and 3 d3d8test present rates; the same build passed
both programs with the builds done (capview's ffplay ran both times;
2026-11-15, phase 8 G5).

Benchmark procedures and results: testing.md.

### 5.20 Evidence outside the repository

Traces, logs and captures of a session (mmiotraces, stress logs,
debugcon/serial logs of a run, capture-card PNGs, fbdump frames) are kept
outside the repository, in a traces directory and under `$VM_DIR`; the
docs summarise them and cite them by date. Raw mmiotraces are large: what
is committed goes to `ref/dumps/` converted or compressed (`ref/README.md`).

### 5.21 Running Wine's test suites (not done)

Wine's ddraw and d3d8 tests cross-compile with MinGW, but several call
APIs Windows 98 lacks, mostly Unicode variants. Build them with `UNICODE`
off and stub what remains; if that is not enough, run them under KernelEx
in a second, clearly labelled VM image, never in the driver-test image,
since KernelEx patches system DLLs.

## 6. The bare-metal PC

The Core i3 540 on a Gigabyte GA-H55M-UD2H (4 GB, Windows 98 SE on its
own SSD) is where the driver meets real hardware; the driver has run
there since 2026-11-15. Since 2026-11-14 it holds card A (VBIOS 62.92.89.00.07,
`docs/hw/card.md` "Board variants"); the dev host has card B.

Windows 98 SE (installed with QuickInstall) runs there with
nvagent installed (`C:\NVAGENT`, started at boot, `/allow` the dev host, its
own token in `~/.config/nvlegacy/nvagent-i3.key`): `nvremote.py --host <the
i3's address> --key ~/.config/nvlegacy/nvagent-i3.key ...` runs programs,
moves files and types and clicks in Windows (the BIOS, the F8 menu and DOS
need hands or a USB keyboard the host drives). The capture card shows its 640x480 desktop
at x 132-1788, y 78-1002 of the 1920x1080 frame. What it took to get PCI
cards working on that board (HPET, phantom COM ports, the faulty `$PIR`) is
in install/BAREMETAL.md section 2.

- **The kit**: `make baremetal` (build.md) makes
  `install/out/baremetal/NVLEGACY/` and a zip; `install/BAREMETAL.md`,
  shipped as `GUIDE.TXT`, covers the backup,
  the BIOS settings (Init Display First: PEG, the onboard graphics off,
  SATA mode unchanged, COM1 either way, legacy USB keyboard on, no
  suspend to RAM), the installation through the INF, the first start, the
  log, the way back to VGA, and updates through `INSTALL.BAT` from the DOS
  prompt.
- **The log** on a PC lives in the VxD's ring (`LogTo` automatic: port
  0xE9 reads 0xFF there); `NVLOG.EXE` writes it to `C:\NVLOG.TXT`, and
  `NVLOG /follow` from the StartUp folder keeps it through a hang
  (`C:\NVLOG.1` after the restart). `LOGCOM1.REG` (`LogTo` 7) adds COM1 for
  a null-modem cable: 115200 baud, 8N1, no flow control, e.g. `picocom -b
  115200 /dev/ttyUSB0 | tee nv50.log` on the host; hardware: a COM header
  bracket on the i3's board, a USB-to-serial adapter and a null-modem
  cable to the main rig. The null-modem link is untried.
- **Remote control over the LAN**: nvagent, from its own repository
  since 2026-11-18 and no longer in the kit: `NVAGENT.EXE /install /allow
  <host IP>` with the token in `C:\NVAGENT.KEY` and `NVINPUT.VXD` next to
  it for DirectInput games; `tools/remote/nvremote.py --host <PC>` (the
  shim) from the host (the nvagent repository's host/README.md). LAN only,
  clear text.
- **Not yet tried on real hardware** (BAREMETAL.md section 10): the card
  POSTed by the board's BIOS and the VBIOS's output choice there,
  write-combining through MTRRs/PAT on that CPU, 4 GB of memory
  (`MaxPhysPage=20000` under `[386Enh]` limits Windows to 512 MB if
  mappings fail), the card's interrupt shared with real devices, the
  memory log and nvlog themselves, DOS boxes (the windowed DOS box work
  moved to bare metal, 2026-11-08).

## 7. Who does what

| Step | The owner | The agent |
| --- | --- | --- |
| Hardware, cabling, BIOS settings, Ubuntu install, Secure Boot off | all | |
| Kernel arguments, packages, Open Watcom, envytools, reference clones | runs `sudo` once | everything else |
| `host-setup.sh`, the mutter rule, `setfacl` for evdev | runs them (root) | writes and maintains them |
| Windows 98 install, snapshots | interactive steps when needed | drives the headless install, prepares ISOs and disks |
| Watching the analog monitor, playing games with host input | all | |
| Card tests on Linux, VM test runs, captures, benchmarks | sign-offs at phase gates | runs them |
| Bare-metal PC | installs the kit, reports, runs `nvagent` (its own repository) | builds the kit, drives it over the LAN |

## 8. Checklist for a new setup

| Check | State on the main rig |
| --- | --- |
| `dmesg \| grep -i dmar` reports DMAR enabled; passthrough without DMAR faults | in daily use since 2026-11-01 |
| The card alone in its IOMMU group | group 2 = {00:01.0, 01:00.0} (2026-11-01) |
| The card switches between nouveau and vfio-pci without a reboot | through `nvlegacy-gpu-bind` (2026-11-08) |
| `nvapeek 0` reads the chipset under nouveau | BOOT0 `092a80a2` (2026-11-01) |
| vmdisp9x builds with Open Watcom; a hello DLL built with MinGW runs in the VM | 2026-11-01 (vmdisp9x's .drv files need the NE fixup corrected to load, toolchain.md) |
| Windows 98 boots with VBEMP on the passed-through card; `$SERIAL` receives a VxD's lines with COM1 disabled | 2026-11-01 |
| An offline snapshot restores a clean install | snapshots in use since 2026-11-01 (5.5) |
| A capture-card frame grabbed with ffmpeg | 2026-11-06 (`capshot.py`) |
| Reference MMIO dumps under nouveau in `ref/dumps/` (after a mode set, after a 3D program) | 2026-11-01 |
| The null-modem link from the bare-metal PC reaches the host (`picocom`) | untried |
| The guest reaches the SMB share and a file copied there appears in the VM | untried (5.17) |
