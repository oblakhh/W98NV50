# Environment setup

A runbook for the Z77 rig: Fedora host, GTS 250 passed through to a Windows 98 VM, and the toolchain from the design tab. Steps marked **you** need hands, a licence or eyes on a monitor; everything else can be handed to Claude Code once the host boots and the agent has sudo.

## 1. Hardware (you)

- GTS 250 in the x16 slot, nothing else on that root port. 8 to 16 GB RAM, an SSD.
- Host monitor on the board's iGPU output; second monitor (or a KVM switch) on the GTS 250's DVI.
- Optional but valuable: a cheap USB HDMI capture dongle on the GTS 250's output, plugged into the host. Then the agent can grab frames with `ffmpeg` and check the guest screen without you.
- BIOS (update it first if VT-d is missing): Intel Virtualization Technology on, VT-d on, Init Display First = IGFX, Internal Graphics = Enabled, iGPU multi-monitor on. Boot the host in UEFI; the guest BIOS is QEMU's own.
- For the i3 bare-metal checks later: a COM header bracket on the i3, a USB-to-serial adapter and a null-modem cable to the Z77 host.

## 2. Host OS: Fedora Workstation (you)

Fedora fits: a recent kernel with current nouveau, QEMU and libvirt in the repos, `mingw32-*` cross packages in the repos, `driverctl` for flipping the card between nouveau and VFIO. Install the current release with the default GNOME desktop, your user in the `wheel` group, and leave 60 GB or more free for VM images.

**Kernel and VFIO**

```
sudo grubby --update-kernel=ALL --args="intel_iommu=on iommu=pt"
sudo reboot
lspci -nn | grep -i nvidia        # expect 01:00.0 ... [10de:0615]
find /sys/kernel/iommu_groups/ -type l | grep 01:00   # card alone in its group
```

Do not blacklist nouveau. The card switches between nouveau (reference dumps) and VFIO (VM and user-space bring-up) on demand:

```
sudo dnf install driverctl
sudo driverctl set-override 0000:01:00.0 vfio-pci   # VM / user-space work
sudo driverctl unset-override 0000:01:00.0         # back to nouveau
```

If nouveau refuses to release the card because it holds the console, the override is applied at the next boot.

## 3. Packages (agent)

```
# build tools and Linux-side work
sudo dnf install gcc gcc-c++ clang make cmake ninja-build git gdb \
  python3 python3-pillow python3-pytest pciutils libpciaccess-devel \
  libxml2-devel flex bison zlib-devel

# virtualisation
sudo dnf group install virtualization
sudo dnf install qemu-system-x86 seabios-bin socat picocom
sudo usermod -aG libvirt,kvm $USER

# Windows 32-bit cross compiler (HAL DLL)
sudo dnf install mingw32-gcc mingw32-binutils mingw32-headers mingw32-crt

# moving files into the Win98 disk
sudo dnf install mtools dosfstools libguestfs-tools

# screen capture, if the dongle is there
sudo dnf install ffmpeg-free v4l-utils
```

If `dnf group install virtualization` complains about the group name, `dnf group list` shows the exact spelling for that release.

**From source or upstream**

| Tool | Where | Notes |
| --- | --- | --- |
| Open Watcom 2 | GitHub releases of open-watcom/open-watcom-v2, the Linux x64 installer | Install to `/opt/watcom`, export `WATCOM=/opt/watcom`, `PATH=$WATCOM/binl64:$PATH`, `INCLUDE=$WATCOM/h:$WATCOM/h/win`. Builds vmdisp9x unchanged, which is the first smoke test. |
| envytools | git clone of envytools/envytools, `cmake -G Ninja` | Provides `nva` (register peek/poke), `nvbios`, `envydis`, `demmt`. `nva` needs the card unbound from nouveau. |
| Reference sources | linux (drivers/gpu/drm/nouveau), mesa (src/gallium/drivers/nouveau), wine (include/ddrawi.h, d3dhal.h, dlls/ddraw/tests, dlls/d3d8/tests), reactos (sdk/include/ddk) | Shallow clones into a `ref/` directory the agent can grep. |
| vmdisp9x, vmhal9x, mesa9x, softgpu, patcher9x | JHRobotics on GitHub | vmdisp9x is the fork base; patcher9x fixes Win98 on fast CPUs. |
| VBEMP 9x | Bearwindows site | Fallback display driver inside the VM. |
| Win98 DDK, DirectX 8 DDK | Microsoft archives | Reading material for the agent; do not commit them. |

## 4. Windows 98 VM (you install, agent scripts)

Use a plain QEMU script in the repo rather than libvirt: `x-vga=on` needs raw QEMU options anyway, and a script is easier for the agent to change.

**Disk images**

```
mkdir -p ~/win98 && cd ~/win98
qemu-img create -f qcow2 win98.qcow2 8G
qemu-img create -f raw transfer.img 2G && mkfs.vfat -F 32 transfer.img
```

`transfer.img` is a second IDE disk. The host writes to it with `mcopy -i transfer.img file ::/` while the VM is off; Windows sees it as drive D. Files only move that way, so guest tools such as a framebuffer dump utility write their output there too.

**Install (you).** Boot from the Win98 SE ISO with QEMU's standard VGA, since Setup is far happier there:

```
qemu-system-x86_64 -machine pc,accel=kvm -cpu pentium3 -m 512 \
  -drive file=win98.qcow2,if=ide,index=0 -drive file=transfer.img,format=raw,if=ide,index=1 \
  -cdrom win98se.iso -boot d -vga std -rtc base=localtime \
  -serial file:serial.log -monitor unix:mon.sock,server,nowait
```

After Setup: run patcher9x from the transfer disk, install the DirectX runtime, set VBEMP as the display driver. Then `qemu-img snapshot -c clean-install win98.qcow2`. Offline snapshots like this are the undo button; live `savevm` does not work with a passed-through device.

**Passthrough (agent).** `switch-gpu.sh` runs the driverctl override, then `run-win98.sh` swaps the video options:

```
  -vga none -device vfio-pci,host=01:00.0,x-vga=on \
  -gdb tcp::1234
```

The GTS 250 is now the VM's only VGA; SeaBIOS runs the card's VBIOS, so Win98 boots with VBEMP on the real card. The known weak spot is legacy VGA routing on an Intel-graphics host: the i915 driver may not release the legacy VGA ranges, and then the guest stays black. Escalation order:

1. Pass the ROM explicitly: `-device vfio-pci,host=01:00.0,x-vga=on,romfile=gts250.rom`, with the ROM dumped beforehand from `/sys/bus/pci/devices/0000:01:00.0/rom` (echo 1 into the sibling `rom` enable first).
2. Boot the host with `video=efifb:off` so nothing claims the VGA console early.
3. If arbitration still fails, put a cheap old PCIe graphics card (any AMD model with open drivers) in the board's second x16 slot for the host desktop, disable the iGPU, and leave VGA to the GTS 250. This sidesteps the Intel arbiter issue completely and costs little.

**Networking and hot deploy.** Add `-device pcnet,netdev=n0 -netdev user,id=n0,smb=/home/you/nvlegacy/deploy`. Win98 has a built-in AMD PCnet driver, and QEMU's user-mode networking exports that folder as `\\10.0.2.4\qemu` over SMB1. Samba on the host must allow it (`server min protocol = NT1`, `lanman auth = yes`, `ntlm auth = yes` in a QEMU-specific smb.conf). With that, a new build is copied from the share and installed without powering the VM off, which turns the deploy loop from minutes into seconds. The transfer disk stays as the fallback.

**Deploying a driver build.** Over the SMB share: run `install.bat` from the share, reboot. Without networking: VM off, `mcopy` the files onto the transfer disk, VM on, run the batch file. Later a small Win98 agent can watch the share and install automatically, which removes the manual step.

**Serial port.** The VxD writes COM1's ports directly for logging. Disable COM1 in the guest's Device Manager so Win98's own serial driver does not fight over it; QEMU's `-serial file:serial.log` captures everything.

**Running the Wine test suites on Win98.** Wine's ddraw and d3d8 tests cross-compile with MinGW, but several call APIs Win98 lacks, mostly Unicode variants. Build them with `-DUNICODE` off, stub what remains, and if that is not enough run them under KernelEx inside a second, clearly labelled VM image, never in the clean driver-test image, since KernelEx patches system DLLs.

## 5. Repository layout (agent)

One git repo, with both tabs exported as Markdown. The full tree with per-directory responsibilities, toolchains and conventions is in the Repository layout section of [DESIGN.md](DESIGN.md); the top level:

```
nvlegacy/
  CLAUDE.md          # points at docs/DESIGN.md and docs/SETUP.md, build and test commands
  docs/DESIGN.md     # export of the design tab
  docs/SETUP.md      # this tab
  core/              # portable C: Linux user-space tool and VxD share it
  drv16/             # nv50.drv, Open Watcom
  vxd/               # nv50core.vxd, Open Watcom
  hal32/             # nv50hal.dll, MinGW
  shader/            # compiler and CPU interpreter, builds on Linux
  tools/             # qemu scripts, deploy, capture, serial watcher
  ref/               # shallow clones, gitignored
```

## 6. User-space bring-up through VFIO (agent)

The Linux-side core tool should use the VFIO device interface rather than sysfs resource files. With the card bound to vfio-pci, `/dev/vfio/<group>` hands user space the BAR mappings, interrupts as eventfds, and IOMMU-backed DMA mappings. That means the system-memory pushbuffer and streaming paths can be tested on Linux too, and the OS layer of the core maps almost one to one onto the VxD. The design tab's phase 1 should read this way.

## 7. Verification checklist

- [ ] `dmesg | grep -i dmar` reports DMAR enabled
- [ ] Card alone in its IOMMU group
- [ ] `driverctl` switches the card both ways without a reboot
- [ ] `nva` reads the chipset id from the card (`nvapeek 0`)
- [ ] vmdisp9x builds with Open Watcom; a hello DLL builds with `i686-w64-mingw32-gcc` and runs in the VM
- [ ] Win98 boots with VBEMP on the passed-through GTS 250, serial.log receives output
- [ ] Offline snapshot restores a clean install
- [ ] Capture dongle frame grabbed with `ffmpeg`
- [ ] Null-modem link from the i3 reaches the host (`picocom`)
- [ ] Guest reaches the SMB share (`\\10.0.2.4\qemu`) and a file copied there appears in the VM
- [ ] Reference MMIO dumps taken under nouveau (after modeset, after a 3D test) are committed to `ref/dumps`
- [ ] COM1 disabled in the guest's Device Manager; a VxD test message lands in `serial.log`

## 8. Who does what

| Step | You | Agent |
| --- | --- | --- |
| Hardware, BIOS, Fedora install | all |  |
| Kernel args, packages, Open Watcom, envytools, repo | sudo once | all |
| Win98 install, patcher9x, DirectX, VBEMP | all, interactive | prepares the ISO scripts and transfer disk |
| Passthrough script and first boot | watch the monitor | writes and runs it |
| Phase 0 recon (VBE modes, nouveau dumps, DX9 check) | reads the screen if no dongle | everything else |
