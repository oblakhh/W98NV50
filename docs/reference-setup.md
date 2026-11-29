# Reference setup

The machines this project is developed and tested on, with their
firmware settings, wiring and the quirks that matter to the driver. It
also defines the neutral names the other documents use for them ("the
reference host", "the test PC", "card A", ...). How to build a setup of
your own is in [environment.md](environment.md), which names no machine;
this file is where the specifics of ours live. Hardware facts about the
cards are in `docs/hw/` ([hw/card.md](hw/card.md) "Board variants").

Contents: 1. Names; 2. The reference host; 3. The reference VM; 4. The
test PC; 5. Screens, capture and cameras; 6. The comparison PC.

## 1. Names

| Name | What |
| --- | --- |
| the reference host | the Linux PC with the card passed through to the VM (section 2); holds card B |
| the reference VM | the Windows 98 SE QEMU/KVM guest on the reference host (section 3) |
| the test PC | the bare-metal Windows 98 SE PC (section 4); holds card A |
| card A, card B | the two MSI GeForce GTS 250 1 GB boards ([hw/card.md](hw/card.md) "Board variants") |
| the capture device | the MacroSilicon MS2130 USB capture dongle (section 5) |
| the analog monitor | the EIZO EV2436W on a DVI-I-to-VGA adapter (section 5) |
| a digital monitor | any DVI or HDMI screen; the capture device presents itself as one |
| the comparison PC | the PC with a Radeon X800 Pro used for reference frames (section 6) |

## 2. The reference host

| Part | What |
| --- | --- |
| Board | Gigabyte Z77M-D3H |
| CPU | Intel Core i5-3470, four cores without SMT; 3.4 GHz all-core turbo seen (2026-11-10) |
| Graphics for the host | the CPU's HD 2500, PCI 0000:00:02.0 (`IGPU_BDF`) |
| RAM | 8 GB installed (e820 up to 0x22f5fffff, MemTotal 7.08 GiB) |
| Disk | an SSD |
| Power supply | 850 W |
| The card | card B since 2026-11-14 (card A before), in the PCIEX16 slot on CPU lanes: root port 00:01.0 (PCIe 3.0 x16; the card trains at most 5 GT/s, 2.5 GT/s x16 at idle), PCI 0000:01:00.0 (`GPU_BDF`), IOMMU group 2 = {00:01.0, 01:00.0}, `reset_method` `bus` only (2026-11-01) |
| Second slot | PCIEX4 on PCH lanes: root port 00:1c.0 (Z77 root port 1, 8086:1e10), empty, bus 02, 5 GT/s x4 (PCIe 2.0); `docs/plans/8800gt.md` section 1 |

**Firmware.** VT and VT-d on, UEFI boot, Secure Boot off, Internal
Graphics enabled with iGPU multi-monitor. **Init Display First: IGP**
(PEG from 2026-11-06 to 2026-11-14, set back to IGP on 2026-11-14): the
card stays cold until the VM's option ROM POSTs it (environment.md
section 2), and the iGPU is the boot VGA (`boot_vga` 1 on 00:02.0, 0 on
01:00.0; 2026-11-01, 2026-11-14), so `run-win98.sh` switches the iGPU's
VGA memory decode off at every VM start (environment.md 5.7). Card A
was last measured cold here on 2026-11-01, before the PEG setting; back
on IGP, card B is cold after a host reboot (PMC_ENABLE `40030000`,
`docs/hw/card.md` "POST and reset behaviour") and the VM's option ROM
POSTs it (2026-11-14). The host's mouse controller shares IRQ 16 with
the card's line (environment.md 4.5).

**Operating system.** Ubuntu 26.04 LTS (26.04.1) with GNOME, kernel
7.0.0-42-generic (kernel arguments `intel_iommu=on iommu=pt
vfio-pci.disable_idle_d3=1`, environment.md 3.2; on this kernel a
`trace_pipe` reader loses mmiotrace data, environment.md 4.6), QEMU 10.2.1, SeaBIOS 1.17.0, Mesa 26.0.8, GCC 15.2.0,
Python 3.14.4, Open Watcom 2 snapshot "Oct 31 2026", MinGW-w64
`13-win32` (measured 2026-11-01 to 2026-11-13; the toolchain's details
in [toolchain.md](toolchain.md) "Versions"). driverctl 0.115-2build1
with the misplaced boot hook environment.md 4.1 describes. The host has
`host-setup.sh` installed, the mutter rule, the capture service (section
5) and rcagent's repository next to this one (`../rcagent`), with the
agent's tokens in `~/.config/rcagent/`: `rcagent.key` for the reference
VM (the client's default), `rcagent-i3.key` for the test PC.

**Wiring.** Card B's ports: the analog monitor (EIZO, native 1920x1200)
is on it since the card swap (the fresh-install run of 2026-11-18 set
its native mode). Before the swap, card A in this host had the capture
device on port 1 and the analog monitor on port 2 (since 2026-11-08;
the two were swapped before that, `docs/hw/history.md` 2026-11-06,
2026-11-07). Since 2026-11-14 the capture device sits on the test PC's
card, so the reference VM's picture is read with rcagent's screenshot
and `fbdump.py` (environment.md 5.14). An external USB keyboard and
mouse that the host drives over the network (USB 1209:0001) is used for
the test PC's BIOS and DOS screens.

## 3. The reference VM

Windows 98 SE installed with Windows 9x QuickInstall v1.1.0, "Windows
98SE (Patched, Stock Installation, DirectX 6.1a)" with its extras, then
DirectX 9.0c, VBEMP and the nv50 driver, as environment.md 5.3 describes
(2026-11-01). It runs with the defaults of `tools/vm/vm.conf`: one vCPU
(`pentium3,+sse2`), 512 MB, SB16 sound, the transfer disk and the games
disk (a copy of the games directory on the host).

- **Display class key**: `Class\Display\0002` (`tab32/nv50cpl.reg`
  and the mode lists added by hand name it).
- **Driver**: installed through the INF, then kept current by the dev
  loop (`DEVCOPY.BAT`); the guest predates the INF's OpenGL entry, so its
  `OpenGLDrivers` value was written with `regedit /s gl32/nv50gl.reg`
  (2026-11-15).
- **IDE disks in DMA mode** since 2026-11-18 (PIO before).
- **rcagent 1.1.0** installed in `C:\RCAGENT` (RunServices, `/allow
  10.0.2.2`, the token in `C:\RCAGENT.KEY`), reached through
  `VM_AGENT_PORT=9898`; it replaced nvagent on 2026-11-29 (no nvagent
  files or start entries left), so the snapshots below still hold
  nvagent. The mouse VxD is VMOUSE (Get_Version 9.0, 12 services), so
  rcinput.vxd's mouse works (`rcremote input status`, 2026-11-29).
- **Benchmarks** on C: (3DMark2000 v1.1 and 3DMark2001 SE from
  QuickInstall's extras), games on C: and E:.
- **The option ROM file** `$ROM` is card B's dump since the card swap of
  2026-11-14; both cards' images are kept in `$VM_DIR` as
  `vbios-<version>.rom` (environment.md 5.8).
- **Host input** (vm.conf): the keyboard has no right Ctrl, hence the
  Shift-Shift toggle; `VM_MOUSE`'s default is the host's Logitech
  receiver.

**Snapshots** of `$DISK` (environment.md 5.5):

| Snapshot | State |
| --- | --- |
| `qi-installed`, `win98-base`, `dx9c` | the install chain of environment.md 5.3 (2026-11-01) |
| `clean-install` | VBEMP at 1024x768x32 on the passed-through card (2026-11-01) |
| `p2-base` | `clean-install` plus COM1 disabled and the boot menu, after a clean power-off (2026-11-01) |
| `nv50-d1` | nv50.drv (unaccelerated, the first driver) installed (2026-11-01) |
| `nv50-stab-2026-11-15` | nv50 through DEVCOPY, the benchmarks and games on C:, nvagent and nvinput, DirectX 9.0c, after a clean Start > Shut Down (2026-11-15): the latest named snapshot |

There is no snapshot with vmdisp9x's vesamini: with vesamini active the
guest never finishes shutting down (black screen after the DRV's
`Disable`, the VxD's System_Exit never logs, no power-off; with vga.drv,
VBEMP or nv50 it powers off), so such a snapshot would follow a forced
stop. vesamini's patched debug build (the NE fixup corrected, logging to
COM1 and port 0xE9), its INF and the logs of its runs are kept in
`$VM_DIR/vmdisp9x-dbg/`, to reinstall from D: if a VBE reference desktop
is ever needed. (The shutdown finding is written up in `issues/`.)

## 4. The test PC

The test PC got a new board and CPU in 2026-11 (the Windows 98 install,
its SSD and card A stayed); what was found on the previous board is kept
below with its dates, under its own heading. Facts marked 2026-11-28
were read through nvagent (the registry, the driver's log ring through
`NVLOG`, the UT2003 demo's log) with the driver of 2026-11-19 installed.

| Part | What |
| --- | --- |
| Board | ASUS P8Q77 (Intel Q77 chipset: PCI 8086:1e47, subsystem 1043:84ca; 2026-11-28); BIOS version and settings not recorded |
| CPU | Intel Core i5-3470 (Ivy Bridge, 4 cores, 3.2 GHz; Windows' registry "Intel(R) Core(TM) i5-3470 CPU @ 3.20GHz", the VxD's TSC 3199 MHz, 2026-11-28). Its own graphics (HD 2500) is not enumerated by Windows: off, or hidden with the card as the primary (not checked in the BIOS) |
| RAM | not recorded; programs see 2 GB (the UT2003 demo's log: `Phys=2097148K`, 2026-11-28) |
| Disk | Windows 98 SE (QuickInstall) on its own SSD, DirectX 9.0a; a resident DOS program and other device drivers added after 2026-11-15; the SATA controller in IDE mode (Windows' "Standard Bus Master PCI ATA Controller"); the device entries of the previous board are still in the registry (2026-11-28) |
| USB and network | a third-party USB stack ("WINUSB" host controllers, USB 1.1 to 3.x); keyboard and mouse are Logitech wireless receivers as USB HID devices, no PS/2 mouse in Windows; the onboard Intel 82579LM gigabit LAN (an `e1000e` port for Windows 98). The agent's `put` moves about 20 MB/s (nvagent's, 2.0 GiB in 104 s, 2026-11-28) |
| The card | card A (VBIOS 62.92.89.00.07) since 2026-11-14; on this board on IRQ 11 (2026-11-28) |
| Remote control | rcagent 1.1.0 in `C:\RCAGENT`, started at boot, `/allow` the reference host, its own token file on the reference host (`~/.config/rcagent/rcagent-i3.key`, passed as `rcremote.py --host <the test PC's address> --key ~/.config/rcagent/rcagent-i3.key`); nvagent replaced on 2026-11-29. The mouse VxD is the plain VMD 3.0 with 3 services, not VMOUSE: rcinput.vxd's mouse requests are refused and the agent falls back to `mouse_event` (which DirectInput does not see), while `--vxd` keys work through VKD 3.0 (`rcremote input status`: "keys yes, mouse relative no, absolute no", 2026-11-29; the rcagent repository's `rcinput/SOURCES.md`) |
| Input before Windows | a USB keyboard, or the reference host's external USB keyboard and mouse |
| Picture | on 2026-11-28 a digital EIZO EV2436W on port 1 at 1920x1200, the desktop at 1024x768x32 scaled to 1600x1200 (aspect kept), nothing on port 2. Before (the previous board): the capture device on port 1, the desktop centred in its 1920x1080 at 60 Hz; with two screens (2026-11-19) the monitor on port 2 over DVI-D at 1920x1200, the capture device on port 1 at 1920x1080, both digital |

**BIOS settings**: not recorded for this board (Init Display First, the
onboard graphics, HPET, CPU power saving, the serial port and USB
legacy support are unknown). The board's clock read 2009-01-01 on
2026-11-28 (file times and the logs' dates on the PC follow it).
install/BAREMETAL.md section 2 has the generic advice for users.

**Quirks that matter to the driver**, found on this board:

- **MTRR.VXD refuses write-combining** for the VBE modes' linear
  framebuffer, BAR3's upper half (status c0000001), while it accepts
  BAR1: the firmware's MTRRs set f0000000-ffffffff uncached (a
  write-back range and an uncached one over it), over that range. The
  VxD falls back to the PAT (`LfbWC`, testing.md 2.3; `docs/hw/card.md`
  "BAR1 write-combining"). The same on the previous board (2026-11-19)
  and in the VM; on this board 2026-11-28 (10 variable MTRRs).
- **nv50.drv's DGROUP moves** between DriverInit and Enable, from
  `9078f900` to `907d26e0` (2026-11-28; the previous board: `9077c640`
  to `907bf480`, 2026-11-15; docs/ddi/runtime.md section 11).
- **A hidden console program holds up a restart**: an `NVLOG /follow`
  started hidden through nvremote stopped a restart until someone
  answered WINOLDAP's question at the screen (the previous board,
  2026-11-15; Windows' behaviour, environment.md 5.9).
- **Restarts**: on the previous board restarts hung and needed a reset
  by hand (2026-11-18 and later); a restart on this board through
  nvagent or `tools/remote/winupdate.sh` has not been tried yet
  (2026-11-28).
- **The UT2003 demo stops at start-up on this board** (2026-11-28,
  before any restart into a newer driver): its `System\UT2003.log`
  ends with the Direct3D device made ("will use hardware vertex
  processing"), then `E_NOTIMPL`, "Couldn't set cooperative level",
  "Critical: UWindowsViewport::OpenWindow". The failing call is
  WinDrv.dll's DirectInput mouse (`GUID_SysMouse`)
  `SetCooperativeLevel(DISCL_NONEXCLUSIVE | DISCL_FOREGROUND)` (read
  with `objdump` in the demo's WinDrv.dll): DirectInput's mouse, not
  the display driver; the mouse is a USB HID device on the third-party
  USB stack above (docs/open-points.md, "Applications").

**The previous board** (Gigabyte GA-H55M-UD2H, Award BIOS F11, an Intel
Core i3 540 (Clarkdale, 2 cores, 3.06 GHz; its own graphics off), 4 GB;
card A in its long PCIEX16 slot from 2026-11-14). Its BIOS settings as found and used (Delete at power-on):
Advanced BIOS Features > Init Display First: PEG; the onboard graphics
off; SATA mode as Windows 98 was installed (IDE); Integrated Peripherals
> USB Legacy Function enabled (seen 2026-11-15); Onboard Serial Port 1
disabled; HPET enabled; EIST and C1E at the BIOS's defaults (on, most
likely). Found on it:

- **PCI cards hung Windows 98** until HPET was enabled in the BIOS and
  the phantom COM1/COM2 entries (`ROOT\*PNP0500`, the BIOS's serial port
  being off) were removed from Device Manager: with them, IRQ 4 and 3
  stayed reserved, the BIOS gave exactly those to the USB controllers and
  PCI cards (Code 12), and a PCI card at I/O 0000-003F (the system's
  own DMA and interrupt controller) hung the boot. With HPET disabled a
  fresh Windows 98 install hung at "Setting up Hardware" even without a
  card; after HPET was enabled the BIOS gave PCI cards proper addresses
  and, the COM entries removed, a card in the PCI slot was detected
  without a hang (2026-11-15; which of the two changes mattered was not
  established, and HPET was not taken back to check before the board
  left). `tools/dos/pcidump` found it.
- **The BIOS's `$PIR` routing table is faulty** (wrong checksum, extra
  entries): Windows switches IRQ steering off ("IRQ Table has some
  errors") and uses the BIOS's assignments, which are consistent. The
  GeForce shared IRQ 10 with other devices.
- **CPU power saving**: with the BIOS at its defaults (EIST, C1E most
  likely on) the 3DMark2001 SE score was 2 % lower than in earlier runs
  (19981 against 20395, 2026-11-18), mostly in the high-detail game
  tests; the driver's own share of that is about 0.4 % (`docs/compat.md`
  "3DMark2001 SE"). A run with the settings of 2026-11-15 was not made
  before the board left.
- **DOS/4GW programs** need a fixed DPMI memory size in their PIF on
  that 4 GB PC (`docs/compat.md` "Duke Nukem 3D in a full-screen DOS
  box").

**On the capture device** the test PC's 640x480 desktop sits at x
132-1788, y 78-1002 of the 1920x1080 frame; the driver's 1024x768
desktop, centred, maps 1:1 at offset 448,156 (2026-11-15).

**Serial log**: whether this board has a COM header is not recorded (the
previous one had); a bracket, a USB-to-serial adapter on the reference
host and a null-modem cable would carry the `LOGCOM1.REG` log. Not set
up (docs/open-points.md).

## 5. Screens, capture and cameras

- **The capture device**: MacroSilicon MS2130 ("C1-1 USB3 Video",
  USB 345f:2130, `/dev/video0` on the reference host), on a DVI-I port
  through a DVI-to-HDMI cable; the card sees it as "HJW HD TO USB
  (digital)" at 1920x1080. It presents its EDID only while its USB
  stream is open, so the reference host runs `tools/vm/capd.py` as the
  user service `nvlegacy-capd` from login (since 2026-11-15): the card's
  machine finds a screen on that port at POST only while capd holds the
  stream. Its measured quirks (no-signal second, YCbCr decode without the
  EDID handshake, smeared columns, false colours on dark blue, "no
  signal" for certain black borders) are in environment.md 5.14.
- **The analog monitor**: EIZO EV2436W, an LCD with VGA and DVI-D
  inputs, native 1920x1200, on a DVI-I-to-VGA adapter as the analog
  monitor and on DVI-D as a digital monitor (EDID range 59-61 Hz). It answers DDC with an EDID 1.3
  on its connector (2026-11-08); as the primary it ran at 75 Hz
  (2026-11-09). Under nouveau on the other connector it once answered
  DDC without an EDID and was forced on (2026-11-01).
- **What watching costs the host**: a capture viewer window
  (`capview.sh`, ffplay) takes about 45 % of a core and capd's ffmpeg
  about 9 %; a remote desktop server (gnome-remote-desktop) loads the
  host too (environment.md 5.19, 2026-11-10).
- **The webcam**: a Logitech C920 aimed at the analog monitor
  (`tools/vm/camshot.sh`); it forgets its controls after a USB reset.
  The phase 2-5 gates' evidence was its photos of the analog monitor.

## 6. The comparison PC

A separate PC with a Radeon X800 Pro (native ps 1.4 path) serves for
reference frames and scores, not part of the setup above
(`docs/hw/history.md` 2026-11-09): 3DMark2001 SE's point sprite test
gave 74.9 MSprites/s there (testing.md 4.3).
