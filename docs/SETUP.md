# Environment setup

A runbook for the Z77 rig: Ubuntu host, GTS 250 passed through to a Windows 98 VM, and the toolchain from the design tab. Steps marked **you** need hands, a licence or eyes on a monitor; everything else can be handed to Claude Code once the host boots and the agent has sudo.

## 1. Hardware (you)

- GTS 250 in the x16 slot, nothing else on that root port. 8 to 16 GB RAM, an SSD.
- Host monitor on the board's iGPU output; second monitor (or a KVM switch) on the GTS 250's DVI.
- Optional but valuable: a cheap USB HDMI capture dongle on the GTS 250's output, plugged into the host. Then the agent can grab frames with `ffmpeg` and check the guest screen without you.
- BIOS (update it first if VT-d is missing): Intel Virtualization Technology on, VT-d on, Init Display First = PEG (since 2026-11-06; with IGFX the card's output was garbled, docs/hw/STATUS.md), Internal Graphics = Enabled, iGPU multi-monitor on. Boot the host in UEFI; the guest BIOS is QEMU's own.
- For the i3 bare-metal checks later: a COM header bracket on the i3, a USB-to-serial adapter and a null-modem cable to the Z77 host.

## 2. Host OS: Ubuntu 26.04 LTS (you)

Ubuntu 26.04 LTS with the default GNOME desktop (decided 2026-11-01; the plan said Fedora before). It fits: a current nouveau, QEMU in the repos, the `gcc-mingw-w64-i686-win32` cross compiler, which is the one `docs/toolchain.md` measured (the build container was Ubuntu 24.04), `driverctl` in the repos, and an LTS base that stays put for the life of the project. Install with your user in the `sudo` group and leave 60 GB or more free for VM images.

**Secure Boot off** in the BIOS. With it on, Ubuntu locks the kernel down, and lockdown refuses both mmiotrace and the register reads envytools' `nva` tools do; both are needed for the phase-0 reference dumps. Check: `mokutil --sb-state` says disabled and `cat /sys/kernel/security/lockdown` shows `[none]`.

**Kernel and VFIO**

```
sudo sed -i 's/^GRUB_CMDLINE_LINUX_DEFAULT="\(.*\)"/GRUB_CMDLINE_LINUX_DEFAULT="\1 intel_iommu=on iommu=pt vfio-pci.disable_idle_d3=1"/' /etc/default/grub
sudo update-grub                  # or add the three arguments to that line by hand
sudo reboot
cat /proc/cmdline                 # the three arguments are there
sudo dmesg | grep -i dmar         # DMAR: IOMMU enabled
lspci -nn | grep -i nvidia        # expect 01:00.0 ... [10de:0615]
find /sys/kernel/iommu_groups/ -type l | grep 01:00   # card alone in its group
```

`vfio-pci.disable_idle_d3=1` keeps vfio-pci from powering the idle card down to D3hot, a precaution for the POST state (HANDOVER.md §4.4).

**The card boots cold on vfio-pci** (changed 2026-11-01; this section said "do not blacklist nouveau" before). nouveau is not auto-loaded and nothing on the host touches the card at boot; it switches to nouveau (reference dumps) on demand. This was chosen while the option ROM kept failing in the VM, before the cause turned out to be the iGPU's VGA I/O decode (below, §4); a warm card is fine for the VM, but a host that leaves the card alone unless asked stays the default:

```
sudo apt install driverctl
tools/vm/switch-gpu.sh vfio      # once: saves the override (driverctl set-override 0000:01:00.0 vfio-pci)
sudo tools/vm/host-setup.sh      # blacklist nouveau autoload, fix driverctl's boot hook, vfio group, sudoers; reboot
tools/vm/switch-gpu.sh nouveau   # on demand: modprobe nouveau, driverctl unset-override
tools/vm/switch-gpu.sh vfio      # back
```

Ubuntu 26.04's driverctl (0.115-2build1) installs its udev rule and systemd unit at `/` instead of under `/usr/lib`, so saved overrides are not applied at boot; `host-setup.sh` copies them to `/etc`. Once nouveau has had the card it stays POSTed until the host reboots (vfio's bus reset does not reset the G92 core); the VM does not mind.

**Keep GNOME off the card.** Mutter (GNOME's compositor) opens every DRM device it finds, including the GTS 250 while nouveau has it, and then `driverctl set-override` blocks until it lets go. Tell it to ignore the card with a udev rule ([mutter honours a `mutter-device-ignore` tag](https://lists.gnome.org/archives/commits-list/2021-June/msg02190.html); its own `61-mutter.rules` uses it for vkms):

```
echo 'SUBSYSTEM=="drm", KERNELS=="0000:01:00.0", TAG+="mutter-device-ignore"' | sudo tee /etc/udev/rules.d/61-nvlegacy-gpu.rules
sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=drm
udevadm info /dev/dri/by-path/pci-0000:01:00.0-card | grep TAGS   # shows mutter-device-ignore
```

Log out and in once. The host display then stays on the iGPU whatever the card is bound to; `DRI_PRIME=1 glxgears` still renders on nouveau (Mesa opens the render node itself) for the phase-0 trace.

## 3. Packages (agent)

```
# build tools and Linux-side work
sudo apt install build-essential clang cmake ninja-build git gdb \
  python3 python3-pil python3-pytest pciutils libpciaccess-dev \
  libxml2-dev flex bison zlib1g-dev pkg-config

# virtualisation (plain QEMU, no libvirt: the VM is a script in tools/vm/)
sudo apt install qemu-system-x86 qemu-utils seabios socat picocom
sudo usermod -aG kvm $USER

# Windows 32-bit cross compiler (HAL DLL): the win32 thread model, as measured in docs/toolchain.md
sudo apt install gcc-mingw-w64-i686-win32
i686-w64-mingw32-gcc --version | head -1      # must end in "-win32"; if it says -posix, update-alternatives --config i686-w64-mingw32-gcc

# moving files into the Win98 disk
sudo apt install mtools dosfstools libguestfs-tools

# GRUB rescue ISO for the VBE mode list (HANDOVER.md §4.5)
sudo apt install xorriso grub-pc-bin grub-common

# screen capture, if the dongle is there
sudo apt install ffmpeg v4l-utils
```

**From source or upstream**

| Tool | Where | Notes |
| --- | --- | --- |
| Open Watcom 2 | GitHub releases of open-watcom/open-watcom-v2, the `ow-snapshot.tar.xz` of the Current-build release | Unpack into `/opt/watcom`, export `WATCOM=/opt/watcom`, `PATH=$WATCOM/binl64:$PATH`, `INCLUDE=$WATCOM/h`. Builds vmdisp9x unchanged, which is the first smoke test. |
| envytools | `tools/gen/fetch-refs.sh` clones it (pinned); `cmake -S ref/envytools -B ref/envytools/build -DCMAKE_BUILD_TYPE=Release && make -C ref/envytools/build -j$(nproc)` | Provides `nva` (register peek/poke), `nvbios`, `envydis`, `demmio`. `nva` needs lockdown off (above). |
| Reference sources | `tools/gen/fetch-refs.sh`: linux (drivers/gpu/drm/nouveau), mesa, wine, reactos, envytools, the JHRobotics repos, windows-rs | Shallow clones into `ref/` at the pinned commits the checks were run against. |
| VBEMP 9x | Bearwindows site | Fallback display driver inside the VM. |
| Win98 DDK, DirectX 8 DDK | Microsoft archives | Reading material for the agent; do not commit them. |

## 4. Windows 98 VM (you install, agent scripts)

Use a plain QEMU script in the repo rather than libvirt: `x-vga=on` needs raw QEMU options anyway, and a script is easier for the agent to change.

**Disk images**

```
tools/vm/make-transfer.sh     # ~/win98/win98.qcow2 (8 GB) and transfer.img (2 GB, MBR + FAT32 at 1 MiB)
```

`transfer.img` is a second IDE disk with one FAT32 partition (Windows 98 does not use an unpartitioned fixed disk; with the partition it shows up as drive D: "TRANSFER", verified 2026-11-01). The host writes to it with `mcopy -i ~/win98/transfer.img@@1M file ::/` (`$TRANSFER_MT` in vm.conf) while the VM is off. Files only move that way, so guest tools such as a framebuffer dump utility write their output there too.

**Install, as done on 2026-11-01 (agent, headless).** Windows 9x QuickInstall v1.1.0 (oerg866, `~/Downloads/win98qi_v1.1.0_ALL.iso`), variant "Windows 98SE (Patched, Stock Installation, DirectX 6.1a)", extras folder copied (3DMark 99/2000/2001 and other tools land on C:). Its El Torito loader hangs under SeaBIOS (a divide by zero in its progress bar, the size it divides by reads 0), so QEMU boots the installer kernel directly:

```
xorriso -osirrox on -indev ~/Downloads/win98qi_v1.1.0_ALL.iso -extract /bzImage.cd ~/win98/qi/bzImage.cd
tools/vm/run-win98.sh install ~/Downloads/win98qi_v1.1.0_ALL.iso ~/win98/qi/bzImage.cd
```

The VM runs without a window (`VM_DISPLAY=gtk` for one); `tools/vm/vmctl.py` takes screenshots of the emulated VGA (`shot x.png`) and sends keys (`keys ...`, `type ...`) over the monitor socket. In the installer: [DISK] → sda → wipe → cfdisk (one primary FAT32 LBA partition, bootable, write), [INSTALL] → sda1. After "installation was successful", stop QEMU (the `-kernel` boot would repeat) and boot from disk with `run-win98.sh std`; first boot detects hardware, reboots once, asks about the daylight-saving clock. Offline snapshots: `qi-installed` (after the copy), `win98-base` (after first boot). DirectX 9.0c (4.09.0000.0904) installed from the ISO's `extras/MsUpdate/DirectX9C.zip` (unpacked on the host, run from D:), snapshot `dx9c`. VBEMP is in QuickInstall's integrated driver library (`driver.ex/vbemp.inf`, matches `PCI\CC_0300`, i.e. any VGA-class card), so Windows should pick it for the passed-through GTS 250 by itself. First passthrough boot done 2026-11-01 (watched through a webcam aimed at the monitor, `tools/vm/camshot.sh`, until the HDMI dongle arrives): Windows found the GTS 250 as "Standard PCI Graphics Adapter (VGA)" (MSDISP.INF, 640x480x4; VBEMP is *not* in the Windows driver database although QuickInstall ships it); VBEMP installed from `D:\VBEMP` (vbemp.inf + vbemp.cab extracted from the ISO's `driver.ex`) via Display > Settings > Advanced > Adapter > Change > Have Disk; then True Color (32 bit) at 1024x768. Offered depths: 2, 16, 256, 16-bit, 32-bit (no 24-bit, as in the card's VBE list). Guest restarts re-run the card's option ROM without trouble. patcher9x was not needed with QuickInstall's patched build so far. Snapshot `clean-install` (2026-11-01 20:10). Keyboard notes for driving it blind: Alt+letter shortcuts work in some dialogs and not in others (Display > Advanced needs Tab), Ctrl+Tab switches property-sheet tabs, a mode change is confirmed with "y" within 15 s.

The original instructions for a manual install from a Win98 SE CD follow.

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

The GTS 250 is now the VM's only VGA; SeaBIOS runs the card's VBIOS, so Win98 boots with VBEMP on the real card. The known weak spot is legacy VGA routing on an Intel-graphics host, and it is real on this one (verified 2026-11-01, docs/hw/STATUS.md): i915 leaves the iGPU's PCI I/O decode on and tells the VGA arbiter it decodes nothing legacy, so the iGPU answers the guest's VGA I/O and the card's option ROM never finishes (it loops or crashes, the guest stays black). **Fix in use:** `tools/vm/igpu-vga.sh off` clears only the iGPU's I/O-decode bit for the duration of a VM run (`run-win98.sh` and `vbe-modes.sh` do it and restore it on exit; host desktop unaffected); with that the ROM finishes in seconds. Earlier escalation ideas, kept in case it comes back:

1. Pass the ROM explicitly: `-device vfio-pci,host=01:00.0,x-vga=on,romfile=gts250.rom`, with the ROM dumped beforehand from `/sys/bus/pci/devices/0000:01:00.0/rom` (echo 1 into the sibling `rom` enable first).
2. Boot the host with `video=efifb:off` so nothing claims the VGA console early.
3. If arbitration still fails, put a cheap old PCIe graphics card (any AMD model with open drivers) in the board's second x16 slot for the host desktop, disable the iGPU, and leave VGA to the GTS 250. This sidesteps the Intel arbiter issue completely and costs little.

**Networking and hot deploy.** Add `-device pcnet,netdev=n0 -netdev user,id=n0,smb=/home/you/nvlegacy/deploy`. Win98 has a built-in AMD PCnet driver, and QEMU's user-mode networking exports that folder as `\\10.0.2.4\qemu` over SMB1. Samba on the host must allow it (`server min protocol = NT1`, `lanman auth = yes`, `ntlm auth = yes` in a QEMU-specific smb.conf). With that, a new build is copied from the share and installed without powering the VM off, which turns the deploy loop from minutes into seconds. The transfer disk stays as the fallback.

**SMB share status** (2026-11-02): Samba is installed on the host now, and run-win98.sh adds `smb=` by itself. The share is offered at `\\10.0.2.4\qemu`, but the guest side (network client, PCnet driver) has not been set up or tried yet; the transfer disk and the CD image are still the paths in use.

**Deploying a driver build.** Over the SMB share: run `install.bat` from the share, reboot. Without networking: VM off, `mcopy` the files onto the transfer disk, VM on, run the batch file. Later a small Win98 agent can watch the share and install automatically, which removes the manual step.

**Serial port.** The VxD writes COM1's ports directly for logging. Disable COM1 in the guest's Device Manager so Win98's own serial driver does not fight over it; QEMU's `-serial file:serial.log` captures everything. Done in the VM 2026-11-01 (Device Manager > Ports > COM1 > "Disable in this hardware profile", snapshot `p2-base`); a debug VxD's messages land in `~/win98/serial.log` with COM1 enabled and disabled.

**Debug port 0xE9 for 16-bit code.** `run-win98.sh` also passes `-debugcon file:$DEBUGCON` (`~/win98/debugcon.log`): bytes a guest writes to port 0xE9 land there, from DOS boxes and from ring-3 Win16 code alike (`tools/win98/e9test`, docs/toolchain.md "16-bit driver logging"). nv50.drv's debug build logs there; the VxD keeps COM1. QEMU truncates the file when it starts. Since 2026-11-10 the VxD also keeps every line in its log ring (api.h "log"), which `tools/win98/nvlog` writes to `C:\NVLOG.TXT`; that is the log on a real PC (install/BAREMETAL.md). In the VM the ring has the VxD's lines only, unless `HKLM\Software\nvlegacy\nv50` `LogTo` = 3 (DWORD) sends nv50.drv's and nv50hal.dll's lines to the ring as well as to port 0xE9 (the VxD keeps COM1); `LogTo` = 2 is the PC's behaviour exactly (no port 0xE9, no COM1: serial.log and debugcon.log stay empty).

**Boot log every boot.** MSDOS.SYS in the VM has `BootMenu=1`, `BootMenuDefault=2`, `BootMenuDelay=2` (added 2026-11-01 with `attrib -r -s -h` and `echo ...>>c:\msdos.sys` from the Run box), so every boot takes "Logged (\BOOTLOG.TXT)" after two seconds. BOOTLOG.TXT names every VxD and 16-bit driver load and the failure code of a refused one (`LoadFail = vesamini.drv Failure code is 0000`): the first place to look when a display driver silently falls back to VGA. `win /b` does not work from "Restart in MS-DOS mode" (Windows treats `/b` as a program to run).

**Looking inside the guest.** `tools/vm/vmget.sh BOOTLOG.TXT WINDOWS/SYSTEM.DAT WINDOWS/SYSTEM.INI` copies files off C: (a raw copy of the qcow2 via `qemu-img convert -U` plus mtools; works while the VM runs, but shut the guest down first for files written in this boot, the guest's write cache is not on disk). `tools/vm/w9xreg.py SYSTEM.DAT 'class\display'` prints registry keys. For display drivers: `Enum\PCI\VEN_10DE&DEV_0615...\Driver` names the `Class\Display\NNNN` key, whose `DEFAULT\drv`/`minivdd` are the 16-bit driver and mini-VDD, and `Config\0001\Display\Settings` holds the current `BitsPerPixel`/`Resolution`. In 16 colours Windows uses `vga.drv` (the `MODES\4\640,480` entry), not the installed driver, and Display Properties then offers only the depths vga.drv allows. Writing a file onto the transfer disk while the guest runs is safe only in place (same size, `dd conv=notrunc` at the file's data offset from `mshowfat`), or when the guest restarts before it reads D: again and never writes to D: (the dev loop below); otherwise stop the VM first. A running Windows keeps D:'s directory cached and does not see files added from the host.

**Using the VM yourself** (2026-11-02): with the GTS 250 passed through, `VM_INPUT=evdev tools/vm/run-win98.sh` hands the host's keyboard and mouse to the guest directly (QEMU input-linux); both Shift keys switch them between host and guest (`VM_GRAB_TOGGLE` in vm.conf; QEMU's default, both Ctrl keys, does not work on the owner's keyboard, which has no right Ctrl, 2026-11-07). It needs rw on the two event devices in vm.conf (`VM_KBD`, `VM_MOUSE`), once per host boot: `sudo setfacl -m u:$USER:rw <kbd> <mouse>`. A running VM can take them without a restart: `vmctl.py hmp "object_add input-linux,id=hostkbd,evdev=<kbd>,grab_all=on,repeat=on,grab-toggle=shift-shift"` and the same for the mouse, then `vmctl.py hmp "mouse_set 2"`: otherwise QEMU moves the pointer with the PS/2 mouse but sends the clicks to the active tablet, which reports its own position with them, so every click jumps the pointer to the top left and lands there (UT2003 menus, 3DMark2000 resolution list, 2026-11-07). A QEMU window (`VM_DISPLAY=gtk VM_INPUT=window`) only works with an emulated display (`std`): with `-vga none` QEMU has no graphical console, so its window shows the parallel port's text console and takes the keys itself (tried 2026-11-02). The default `VM_INPUT=tablet` adds QEMU's USB tablet, which Win98 has no driver for. vmctl.py's keys go to the PS/2 keyboard, but `hmp mouse_move`/`mouse_button` go to QEMU's active mouse, which is the tablet: run `vmctl.py hmp "mouse_set 2"` once per VM start (the index is in `hmp "info mice"`) so they reach the PS/2 mouse. Dink Smallwood's menu ignored clicks until then (2026-11-02). Windows' power management blanks the screen after a while without input (`SwitchToBgnd` in debugcon.log); a key or mouse move brings it back (`SwitchToFgnd`, mode set, self-test).

**The capture card as the display** (2026-11-08): the MS2130 answers DDC (its EDID, 256 bytes) and shows up as connected only while its USB stream is open; closed, nouveau sees both DVI-I connectors disconnected and the VBIOS drives the DAC only. So start `tools/vm/capview.sh` (a window; `--no-window` for tools only) before the VM: then the VBIOS sees the EDID at POST and at the mode set, takes the digital output (28 VBE modes in 5120 KB instead of 27 in 7552 KB), treats the card as an HDMI display, and the colours arrive right (no plane swap; capshot.py detects which case it has). The earlier "unreliable DDC" (STATUS.md 2026-11-06) was whether a stream happened to be open. After a VM session the card is usable on Linux again once nouveau has had it: `switch-gpu.sh nouveau` then `switch-gpu.sh vfio`, no host reboot (`make hw-test` passed that way).

**Switching the card between vfio-pci and nouveau** (2026-11-08): `tools/vm/switch-gpu.sh nouveau|vfio` goes through `/usr/local/sbin/nvlegacy-gpu-bind`, a root-owned helper that `sudo tools/vm/host-setup.sh` installs and allows in sudoers with exactly those two arguments (driver_override, unbind, drivers_probe for the fixed 0000:01:00.0; it refuses while a QEMU runs). driverctl's `unset-override` does nothing on kernel 7.0 ("No overridable devices found. Kernel too old?"), so the old driverctl switch left the card on vfio-pci; its saved boot override stays, so the card always boots on vfio-pci.

**Linux-side card tests between VM sessions** (2026-11-07, explained 2026-11-08): a VM session's VxD leaves BAR1 and BAR3 in VM mode (0x1708 = 0x80000422, 0x170c = 0x80000420; QEMU's bus reset and the VBIOS's POST do not clear PBUS), so Linux tools then read VRAM through the dead VM's page tables: `vram-test` failed (49152, 262143, 243712 mismatches). Since 2026-11-08 `nv50_core_open` puts both back to linear when it finds them set, as nouveau's bar fini does (which is why binding nouveau once had "fixed" the card), and `make hw-test` passes right after a VM session. The other symptoms of 2026-11-07 (Windows froze after the VxD's init on every boot, the card asserting IRQ 16 that the host's mouse controller shares, `irq 16: nobody cared`) came after quitting QEMU 9 s into a boot and starting the VM over a card in that state; a host reboot cleared them. Do not kill QEMU during the first seconds of its boot.

**Games disk, CD images, sound** (2026-11-07): `tools/vm/make-games.sh` builds `~/win98/games.img`, a 16 GiB FAT32 disk with a copy of `~/Games` (CD images left out); `run-win98.sh` attaches it as the third IDE disk, E: in the guest, read-write. The guest writes only to the copy; rebuilding it discards what the guest wrote. `VM_CD=<iso> run-win98.sh` puts a CD image in a drive on the secondary slave. `VM_SOUND=sb16` (vm.conf default) adds QEMU's Sound Blaster 16 (220, IRQ 5, DMA 1/5, DSP 4.05) and AdLib OPL2 (388), played through PulseAudio/PipeWire; they are ISA and not Plug and Play, so Windows finds them only through Add New Hardware's search. The setup CABs for drivers are on C: in `C:\WINCD` (QuickInstall copies them). Do not edit `run-win98.sh` while a VM it started is running: sh reads the script as it goes, and the rest of the run (the iGPU restore after QEMU exits) then reads the edited file.

**Dev loop for nv50.drv and nv50core.vxd** (2026-11-02): `C:\AUTOEXEC.BAT` in the guest has `if exist D:\DEVCOPY.BAT call D:\DEVCOPY.BAT`, and `D:\DEVCOPY.BAT` copies `D:\NV50\NV50.DRV`, `NV50CORE.VXD`, (since Phase 3) `NV50HAL.DLL` and (since the driver tab, docs/drivertab-plan.md T5) `NV50CPL.DLL` into `C:\WINDOWS\SYSTEM` before Windows loads them. An iteration is: `mcopy -o` the new build into `::/NV50/` on the transfer disk, then restart the guest (Start, Shut Down, Restart: `vmctl keys ctrl-esc`, `u`, `r`, `ret`). About 100 s to the desktop, instead of a shutdown, a revert to `p2-base` and a reinstall. Remove the line (or DEVCOPY.BAT) to test what the INF installed. Not in snapshot `p2-base`. Test tools need no restart (2026-11-02): put them in an ISO (`xorriso -as mkisofs -J -o tools.iso dir/`) and insert it into the guest's empty CD drive with `vmctl.py hmp "change ide1-cd1 tools.iso"` (`hmp "eject ide1-cd1"` first to swap); Windows notices the media change and the tools are on F: at once (2026-11-07: the drive is the secondary slave since the games disk took the secondary master, E:; run-win98.sh adds it empty unless VM_CD names an image), whereas the transfer disk's directory is cached until the next boot. Exact pixels instead of a webcam photo (2026-11-03): `tools/vm/fbdump.py ADDR W H PITCH BPP out.png` reads a surface through the guest's page tables with QEMU's `memsave`; nv50core's BAR1 window is at 0x80038000 (VRAM 0), so a flip-chain buffer or render target at its logged `fpVidMem` comes out as it is in VRAM. The screen itself (2026-11-06): the capture dongle (MacroSilicon MS2130, /dev/video0) sits on a DVI-I port through a DVI-to-HDMI cable, and `tools/vm/capshot.py out.png` grabs a frame. It puts the colour planes back (the dongle decodes DVI's RGB as YCbCr) and skips the dongle's own "no signal" picture of up to a second after opening (exit 3 if it is still there; more `--skip`). For a run, stream instead: `ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i /dev/video0 -vf fps=1 f%03d.jpg` (the frames still need the plane swap). Every QEMU start and `system_reset` resets the card (secondary bus reset), so the VBIOS POSTs it afresh each time.

**Snapshot `p2-base`** (2026-11-01 21:30, the base for installing nv50): `clean-install` (VBEMP 1024x768x32) plus COM1 disabled and the boot menu above, taken after a clean power-off. No snapshot with vmdisp9x's vesamini: with vesamini active the guest does not finish shutting down (black screen after the DRV's `Disable`, the VxD's System_Exit never logs, no power-off; with vga.drv or VBEMP it powers off), so any such snapshot would follow a forced stop. The patched vesamini (`vesamini.drv` with the NE fixup fixed, debug build logging to COM1/0xE9), its INF and the logs of the run are in `~/win98/vmdisp9x-dbg/` to reinstall from `D:` if a VBE reference desktop is needed.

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
- [x] vmdisp9x builds with Open Watcom; a hello DLL builds with `i686-w64-mingw32-gcc` and runs in the VM (2026-11-01; vmdisp9x's .drv files need the NE fixup fix to load, docs/toolchain.md)
- [x] Win98 boots with VBEMP on the passed-through GTS 250, serial.log receives output (2026-11-01)
- [ ] Offline snapshot restores a clean install
- [x] Capture dongle frame grabbed with `ffmpeg` (2026-11-06, `tools/vm/capshot.py`)
- [ ] Null-modem link from the i3 reaches the host (`picocom`)
- [ ] Guest reaches the SMB share (`\\10.0.2.4\qemu`) and a file copied there appears in the VM
- [ ] Reference MMIO dumps taken under nouveau (after modeset, after a 3D test) are committed to `ref/dumps`
- [x] COM1 disabled in the guest's Device Manager; a VxD test message lands in `serial.log` (2026-11-01, vesamini's debug VxD)

## 8. Who does what

| Step | You | Agent |
| --- | --- | --- |
| Hardware, BIOS, Ubuntu install, Secure Boot off | all |  |
| Kernel args, packages, Open Watcom, envytools, repo | sudo once | all |
| Win98 install, patcher9x, DirectX, VBEMP | all, interactive | prepares the ISO scripts and transfer disk |
| Passthrough script and first boot | watch the monitor | writes and runs it |
| Phase 0 recon (VBE modes, nouveau dumps, DX9 check) | reads the screen if no dongle | everything else |
