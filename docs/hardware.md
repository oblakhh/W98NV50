# Hardware for development and testing

Here you find what hardware a setup needs, which firmware settings to
make and which to avoid, and what is known to work. The steps that turn
this hardware into a working setup are in
[environment.md](environment.md). What a player's PC needs is in the
root `README.md`, and its BIOS settings are in `INSTALL.md` section 2.

## 1. Names

The documents use the same few names for the machines of a setup:

| Name | What |
| --- | --- |
| the host | the Linux PC that holds the graphics card and passes it through to the VM (section 2). Some documents say "the reference host" |
| the VM | the Windows 98 SE guest under QEMU/KVM on the host (section 3), also "the reference VM" |
| the card | the graphics card to be supported (e.g. a GeForce GTS 250) |
| the test PC | a real PC that runs Windows 98 SE on the card (section 4) |
| the capture device | a USB HDMI capture device on one of the card's ports (section 5) |

## 2. The host

| Part | What you need | Why |
| --- | --- | --- |
| CPU and board | x86-64 with VT-d (Intel) or AMD-Vi, switched on in the firmware | the card is passed through to the VM, and `nv50tool` drives it over VFIO |
| The host's own display | integrated graphics, or a second graphics card | the card under test belongs to vfio-pci or nouveau, not to the desktop |
| A PCIe x16 slot | the card alone in its IOMMU group (with its root port only) | vfio-pci takes the whole group. Slots on the CPU's lanes usually are alone, slots on the chipset often are not |
| RAM and disk | 8 GB, 60 GB free | the VM images and the reference sources |
| A screen on the card | a monitor or a capture device that answers DDC | the card's BIOS chooses its outputs from the EDID when it starts |

**Firmware settings.**

- **VT-d on, UEFI boot, Secure Boot off.** With Secure Boot the kernel's
  lockdown refuses the raw register access the tools use.
- **Internal graphics enabled** (with iGPU multi-monitor where the
  board offers it), so the host's display stays on it.
- **Init Display First: IGP** (the integrated graphics). The firmware
  then leaves the card alone, and the VM's BIOS starts it. Until then
  the card is cold: it reports no video memory and the Linux-side
  tests fail until `nv50tool post` or a VM start has started it
  ([testing.md](testing.md) 2.1). With **PEG first** the firmware
  starts the card at every boot and shows its own screens on it. Both
  work.
- With IGP first the integrated graphics keeps answering the legacy
  VGA memory range. `tools/vm/run-win98.sh` switches that off at every
  VM start. Without it the guest's picture is garbled from its first
  screen on ([environment.md](environment.md) 5.7).

**Avoid.**

- A desktop session that opens the card. It blocks the card's switch
  back to vfio-pci ([environment.md](environment.md) 4.2).
- An option ROM file of another board. The VM's BIOS runs the file's
  init scripts and memory setup on the card, so the file given to QEMU
  is the installed card's own dump ([environment.md](environment.md)
  5.8).
- Running `make hw-test` while the VM runs. After Linux-side display
  experiments or a crash, recover the card first
  ([testing.md](testing.md) 2.1, [environment.md](environment.md) 4.5).

On the tested host the card shares IRQ 16 with the mouse controller
([environment.md](environment.md) 4.5).

Tested: an Intel Z77 board (Gigabyte Z77M-D3H) with a Core i5-3470 on
its HD 2500 graphics and 8 GB, the card in the PCIEX16 slot on the CPU's
lanes (in an IOMMU group with its root port only), Ubuntu 26.04 with
kernel 7.0 and QEMU 10.2. The board's second slot, PCIEX4, runs on the
chipset's lanes at 5 GT/s x4 and gets an IOMMU group of its own through
the kernel's ACS quirk for Intel's 7-series root ports. A second card
there is untried
([history/plans/8800gt.md](history/plans/8800gt.md) sections 1 and 2),
and so are an AMD host and a host with a second discrete card for
its display. The toolchain versions are
in [toolchain.md](toolchain.md) "Versions".

## 3. The VM

Windows 98 SE with DirectX 9.0c under QEMU/KVM, with the defaults of
`tools/vm/vm.conf`: one virtual CPU with SSE2, 512 MB of memory, a
Sound Blaster 16, a transfer disk and a games disk.
[environment.md](environment.md) section 5 builds it.

- **One CPU, and slow clocks under load.** Game tests are CPU-bound in
  the guest, and benchmark scores move with the host's load
  ([environment.md](environment.md) 5.18, 5.19).
- **COM1 disabled in the guest's Device Manager**, so that the driver's
  serial log reaches the host ([environment.md](environment.md) 5.9).
- **Keep snapshots of the disk** taken with the VM off: a clean
  Windows 98 with DirectX, and one with the driver installed
  ([environment.md](environment.md) 5.5).
- A guest whose display class key is not `Class\Display\0002` needs the
  key's name changed in `tab32/nv50cpl.reg` before that file registers
  the GeForce tab by hand. An install through the INF needs nothing.

## 4. The test PC

A VM hides what a real PC shows: the board's own BIOS starting the
card, real interrupts shared with other devices, more memory, and a
CPU's power saving. A release is tested on a real PC too.

| Part | What you need |
| --- | --- |
| Board and CPU | a PCIe x16 slot, a CPU with SSE2 |
| Disk | Windows 98 SE on its own disk, or a disk image you can restore |
| Network | a network card with a Windows 98 driver, for RCAGENT (optional) |
| Input | a keyboard that works before Windows starts. RCAGENT cannot reach the BIOS, the F8 menu or plain DOS |
| A serial port | optional: with a null-modem cable it carries the log of a hang (`TROUBLESHOOTING.md` "The log on a serial cable") |

**BIOS settings** are the user's: `INSTALL.md` section 2. What was
found on the tested boards beyond them:

- **Serial ports that are off in the BIOS but still listed in
  Windows** keep IRQ 4 and IRQ 3 reserved. The BIOS gives exactly those
  to USB controllers and PCI cards, which then fail with Code 12, and a
  PCI card placed at I/O 0000-003F hangs the boot. Remove the entries
  (`ROOT\*PNP0500`) in Device Manager. `tools/dos/pcidump` shows what
  the BIOS assigned.
- **HPET**: with HPET disabled a fresh Windows 98 install hung at
  "Setting up Hardware" on an H55 board, and not after it was enabled.
  The phantom serial ports were removed in the same session, so which
  of the two mattered is not known.
- **A faulty `$PIR` table** makes Windows switch IRQ steering off and
  use the BIOS's assignments. The driver runs that way and shares its
  IRQ.
- **Write-combining through MTRR.VXD is refused** for the VBE modes'
  framebuffer where the firmware's MTRRs set f0000000-ffffffff
  uncached, while it is accepted for BAR1. The VxD falls back to the
  page attribute table (`vxd/design.md` section 12). Seen on every
  tested board and in the VM.
- **More than 512 MB of memory**: the driver's runs on the Q77 board
  have Windows see 2 GB of its 4 (`MaxPhysPage=80000`, set there for a
  Creative Audigy 2 ZS, which plays noise from buffers above 2 GB).
  Nothing in the driver depends on that limit: its system-memory
  buffers lie below 4 GB, and the GPU addresses 40 bits. If mappings
  fail, `MaxPhysPage=20000` limits Windows to 512 MB.
- **CPU power saving** (EIST, C1E) cost 2 % of a 3DMark2001 SE score on
  an H55 board. Keep it the same between runs you compare.
- **DOS/4GW programs** need a fixed DPMI memory size in their PIF on a
  PC with 4 GB ([software.md](software.md) "Duke Nukem 3D in a
  full-screen DOS box").
- **A mouse driver other than VMOUSE** (a third-party USB stack's VMD)
  refuses RCAGENT's low-level mouse input, so DirectInput games do not
  see its mouse there. Its keys work.

Tested: an Intel Q77 board (ASUS P8Q77) with a Core i5-3470 and 4 GB,
whose BIOS settings are not recorded (Windows lists no integrated
graphics there), and an Intel H55 board (Gigabyte GA-H55M-UD2H) with a
Core i3 540 and 4 GB, set to "Init Display First: PEG", the integrated
graphics off and HPET on. Both ran Windows 98 SE with DirectX 9.0a.

## 5. Screens and capture

- **The card's ports.** Port 1 is the DCB's connector 0, port 2
  connector 1, port 3 connector 2. On the GTS 250 and the 8800 GT both are DVI-I sockets,
  and each carries a digital (TMDS) and an analog (DAC) output
  ([hw/display.md](hw/display.md) "Outputs and connectors"). The tested
  9800 GT has a DVI-I socket on port 1, a VGA socket, analog only, on
  port 2 and an HDMI socket on port 3
  ([hw/9800gt.md](hw/9800gt.md) "Outputs"). Note which screen is on
  which port: the logs name ports, and the primary screen is the lowest
  port's when more than one has a screen and the setting names no other.
- **A digital monitor** on DVI or HDMI, and **an analog monitor**
  through a DVI-I-to-VGA adapter for the DAC path. Tested with an EIZO
  EV2436W (1920x1200) on both.
- **A USB capture device** on a DVI-I port through a DVI-to-HDMI cable
  shows the card's digital output on the host. Tested with a
  MacroSilicon MS2130 (USB 345f:2130), which the card sees as a
  1920x1080 screen named "HJW HD TO USB". It
  presents its EDID only while its USB stream is open, so one service
  (`tools/vm/capd.py`) keeps the stream open and every other program
  reads through it. A second reader on the device takes the EDID away
  from the card. Its other quirks are in
  [environment.md](environment.md) 5.14.
- **A webcam** aimed at the analog monitor gives photos and timing
  videos of what the DAC shows (`tools/vm/camshot.sh`).
- **Watching costs the host CPU time**: a capture viewer window and a
  remote desktop server move benchmark scores
  ([environment.md](environment.md) 5.19).
