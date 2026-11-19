# Installing nv50-legacy on a real PC

The installation guide of nv50-legacy 0.9.0 (the version is in the kit's
`VERSION.TXT`; in the kit this file is `GUIDE.TXT`, and `README.TXT` is
the short version). For the GeForce GTS 250 in a real Windows 98 SE
machine. The driver is tested on one real PC, the project's test PC (a
Core i3 540 on a Gigabyte GA-H55M-UD2H, 4 GB, Windows 98 SE on its own
SSD), and in a virtual machine (QEMU on Linux, the same kind of card
passed through, 512 MB); other PCs have not been tried, so expect
surprises, and please send the log (section 6) with every report, good
or bad. What is in this version and its known issues: `RELNOTES.TXT` in
the kit (`RELEASE-NOTES.md` in the repository).

Marked **(not sure)**: things nobody has checked yet on the test PC's
board or on a real PC.

Contents: 1. Before you start; 2. BIOS settings; 3. What to copy; 4.
Install; 5. The first start; 6. Getting the log; 7. The log on a serial
cable; 7a. Remote test sessions; 8. When the display does not come up,
and going back to VGA; 9. Updating to a newer build; 10. Where trouble
on another PC is most likely.

## 1. Before you start

- Make a copy of the Windows 98 SSD first (for example a `dd` image from
  Linux). That is the real undo button. Windows 98's own registry backup
  (`scanreg /restore` at the DOS prompt) also works for the registry.
- Windows 98 SE with DirectX 9.0c (recommended: the VM runs 9.0c, the
  test PC 9.0a; DirectX 8.1 is not tested), patched for your CPU and
  your amount of memory as you already have it running.
- A keyboard that works before Windows starts (the PS/2 port, or USB
  with the BIOS's legacy USB keyboard support on): you need the F8 boot
  menu to get out of trouble (section 8).
- Today's driver on Windows: probably "Standard PCI Graphics Adapter
  (VGA)" or VBEMP. Either is fine to start from.

## 2. BIOS settings (GA-H55M-UD2H)

The settings below are the test PC's board's (Award BIOS, Delete at
power-on); other boards have the same settings under similar names. The
names below are what Gigabyte's H55 boards usually call them **(not
sure** of the exact names and menus on your BIOS version**)**:

- **Advanced BIOS Features > Init Display First: PEG.** The GTS 250 in
  the long PCIEX16 slot must be the primary display.
- **The processor's own graphics: off, or at least not first.** If there is
  an option for the onboard/internal graphics (Integrated Peripherals or
  Advanced BIOS Features, "Internal Graphics", "On-Chip VGA" or similar),
  set it to Disabled. Without such an option, PEG first usually turns
  the onboard graphics off when a card is in the slot **(not sure)**.
  Check in Windows: Device Manager > Display adapters should list one
  adapter only. Windows 98 with two display adapters is not what the
  driver was tested with.
- **SATA mode: leave it as Windows 98 was installed** (IDE / native IDE).
  Changing it now stops Windows from booting; it has nothing to do with
  the display driver.
- **Onboard Serial Port 1:** either way. Without a null-modem cable the
  driver does not touch COM1 on a PC. For the cable later (section 7):
  Enabled, 3F8/IRQ4.
- **Integrated Peripherals > USB Legacy Function: Enabled** if your
  keyboard is USB (for the F8 menu and the DOS prompt). Seen Enabled on
  BIOS F11, 2026-11-15.
- **Power management:** do not use Windows' Standby or the BIOS's
  suspend to RAM (S3) with this driver. It has no resume path; after a
  suspend the screen would most likely stay dark. Monitor power-off
  (the screen blanking after some minutes) is fine.
- **CPU power saving (EIST, C1E) and benchmarks (a hint, not
  measured):** the BIOS's defaults on this board most likely have Intel
  SpeedStep (EIST) and C1E on. Both let the CPU clock down while it
  waits, which can cost a few per cent in CPU-bound tests (3DMark2001
  SE's game tests, Quake timedemos). With the BIOS at its defaults for
  the runs of 2026-11-18 the test PC's 3DMark2001 SE score was 2 % lower
  (19981 against 20395), mostly in the high-detail game tests. The VM's
  comparison of the two builds puts the driver's share at about 0.4 % of
  the total (1 to 1.4 % in the high-detail game tests), gone with the
  build of 2026-11-18 (docs/compat.md, 3DMark2001 SE); the rest is the
  PC. To compare scores with older runs, set EIST and C1E as they were
  then (Advanced BIOS Features or MB Intelligent Tweaker; the names vary)
  and run again.
- **HPET: Enabled on the test PC.** Seen on this board (2026-11-15):
  with HPET disabled, a fresh Windows 98 install hung at "Setting up
  Hardware" even without a card, and a card in a PCI slot got no proper
  resources from the BIOS (Device Manager showed the PCI card at I/O
  0000-003F, the system's own DMA and interrupt controller); after HPET
  was enabled the BIOS gave PCI cards proper addresses. Other things
  changed in that session too (the phantom COM ports below), so HPET
  being the reason is not established, and the setting has not been
  taken back to check. Windows 98 itself does not use HPET. If your
  setup hangs there or a PCI card sits at odd addresses, try the other
  setting; the driver does not care which it is.
- **Serial port disabled? Then remove Windows' COM ports.** If Onboard
  Serial Port 1 is Disabled, Windows 98 may still have "Communications
  Port (COM1)" and "(COM2)" installed (Device Manager > Ports). They
  keep IRQ 4 and IRQ 3 reserved, and the BIOS hands exactly those free
  IRQs to the USB controllers and to PCI cards: USB controllers with a
  yellow mark (Code 12, "cannot find enough free resources") and a
  Windows that hangs as soon as a PCI card is in. Remove both entries
  (select, Remove, restart). On the test PC a card in the PCI slot was
  then detected without a hang (2026-11-15). If you
  enable the serial port later for the null-modem cable (section 7),
  add COM1 back with Add New Hardware.
- **IRQ steering:** leave it at its defaults. This board's BIOS routing
  table is faulty (wrong checksum, extra garbage entries), so Windows
  switches steering off by itself ("IRQ Steering Disabled. IRQ Table
  has some errors." on the PCI bus's IRQ Steering tab) and uses the
  IRQs the BIOS assigned, which are consistent. That is expected.
- **Interrupt sharing:** Windows 98 runs the interrupt controller in
  the old PIC mode; the GeForce shares IRQ 10 with other devices, which
  the driver handles (it shares the line properly). Note the card's IRQ
  for a report: Device Manager > the GeForce > Resources.
- **To look at the PCI state without Windows:** `PCIDUMP > C:\PCI.TXT`
  from F8 > Command prompt only (in the kit: `BENCH\PCIDUMP.EXE`) lists
  every device with the addresses and IRQ the BIOS gave it.

## 3. What to copy

On the Linux machine: `make baremetal`. It builds everything and makes

- `install/out/baremetal/NVLEGACY/`, a folder with short (8.3) names, and
- `install/out/nv50-legacy-0.9.0.zip` (the release's version), the same
  folder in one file.

Copy the folder to `C:\NVLEGACY` on the Windows 98 SSD by whatever works
for you (CD-R, USB stick with a USB storage driver, a network share, or
the SSD mounted on Linux while Windows is off). What is in it:

| File | What |
| --- | --- |
| `NV50.INF` | the driver's INF, for Display Properties |
| `NV50.DRV`, `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL`, `NV50GL.DLL` | the driver: display driver, the GPU owner (loads at boot), DirectDraw/Direct3D, the GeForce tab, OpenGL (the INF registers it as the system's OpenGL driver) |
| `NVLOG.EXE` | gets the driver's log into `C:\NVLOG.TXT` (section 6) |
| `NVSET.EXE` | the driver's settings from the command line (`nvset` shows them) |
| `INSTALL.BAT` | copies newer driver files over an installed driver (section 9) |
| `VGAMODE.REG`, `VGAMODE.BAT` | make Windows start on its plain 16-colour VGA driver next time (section 8) |
| `NV50MODE.REG`, `NV50MODE.BAT` | make Windows start on this driver again next time (section 8) |
| `LOGCOM1.REG`, `LOGAUTO.REG` | the log on COM1 too, for a null-modem cable / back to normal (section 7) |
| `MINIVDD0.REG`, `MINIVDD1.REG`, `DOSFLIP0.REG`, `DOSRETR0.REG` | the driver's part in full-screen DOS boxes off / every switch of it back to its default / only the page flips' part off / only the longer retrace signal off; restart after each |
| `LFBWC0.REG`, `LFBWC1.REG` | the faster video memory for DOS programs in VESA linear-framebuffer modes off / on again; restart |
| `REMOVE.REG` | after going back to the standard VGA driver: takes out the OpenGL entry, the tab's registration and the driver's settings (section 8) |
| `BENCH\` | test programs (`DDTEST`, `D3DTEST`, `D3D8TEST`, `GLTEST`, ...; section 6) and the DOS tools of sections 2 and 6 |
| `README.TXT` | the short version of this guide, the entry point |
| `GUIDE.TXT` | this guide |
| `RELNOTES.TXT` | the release notes: what is in this version, known limits and issues, tested games |
| `LICENSE.TXT` | the licence (MIT) |
| `VERSION.TXT` | which version and build this is: please mention it in reports |

## 4. Install

The first installation goes through Windows' driver wizard with
`NV50.INF`. (`INSTALL.BAT` only copies files; it does not install the
driver.)

1. Right-click the desktop > Properties > Settings > **Advanced...** >
   **Adapter** > **Change...**. (Device Manager > Display adapters > the
   card > Driver > Update Driver opens the same wizard.)
2. Next > **"Display a list of all the drivers in a specific location, so
   you can select the driver you want"** > Next > **Have Disk...** >
   type `C:\NVLEGACY` (or Browse to it) > OK.
3. A "Select Device" window lists **"NVIDIA GeForce GTS 250
   (nv50-legacy)"**: OK. Back in the wizard ("Location of driver:
   `C:\NVLEGACY\NV50.INF`"): Next; Windows copies the files. If Windows
   warns that the driver was not written for this hardware or asks
   whether to keep a newer file, answer so that our files are used. If it
   asks for the "nv50-legacy display driver disk", point it at
   `C:\NVLEGACY`.
4. Finish. The adapter page now names the GeForce: **Close**, and
   **Close** Display Properties. Only then Windows asks to restart: **Yes**.

Checked on a fresh Windows 98 SE with DirectX 9.0c and VBEMP, in the VM
(2026-11-18, docs/testing.md "Fresh install"): exactly these steps, no
other question on the way.

If the model is not offered: the INF knows only the PCI id
`VEN_10DE&DEV_0615` (the GTS 250 of the VM). A card with another id
needs that id added to `[Models]` in `NV50.INF`; report the id
(regedit: `HKEY_LOCAL_MACHINE\Enum\PCI\`, the key starting with
`VEN_10DE&DEV_`).

## 5. The first start

- The boot screens come from the card's own BIOS as before. Windows'
  start logo, then the desktop: in the resolution and colours you had
  before when the driver offers them (from VBEMP at 1024x768 True Color
  it came up at 1024x768 True Color), otherwise **at 640x480, True
  Color** (what the INF starts with). If you have two screens connected,
  the one on the card's port 1 is the primary; with one screen, that one.
- Pick your resolution and refresh rate in Display Properties > Settings
  (and Advanced > Adapter for the refresh). The lists only offer what
  your screen says it can take (its EDID); a screen without EDID gets at
  most 1024x768 at 60 Hz. A digital (DVI) screen always runs at its own
  native timing and the desktop is placed into it (centred by default);
  its refresh list on the Adapter page then shows only "Optimal" and
  "Adapter default".
- **The GeForce tab:** Display Properties > Settings > Advanced... >
  **GeForce**. Display: which port is the primary screen, the same
  picture on a second screen, scaling for digital screens (centred,
  full, aspect), "Identify ports" (shows a big 1 or 2 on each screen for
  3 seconds). Direct3D and DirectDraw: v-sync, frame limit, anisotropic
  filtering, antialiasing. Fan: automatic by temperature, a fixed floor,
  or left as the card's BIOS set it. About: the versions. Settings are
  kept in `HKEY_LOCAL_MACHINE\Software\nvlegacy\nv50`.
- **A screen plugged in while Windows runs** is found when the GeForce
  page is shown (and every few seconds while it stays open): the page
  names it, and with "Second screen: Same picture" set it shows the
  desktop at once. The desktop itself stays on the screen Windows
  started on; choose the other port as the primary on the page to move
  it. `NVSET rescan` does the same from the command line.
- **Full-screen DOS boxes** belong to the card's BIOS: it shows every
  DOS mode as a 640x480 picture at 60 Hz. With two screens the driver
  puts the second one on the BIOS's picture before the DOS box starts
  (on the test PC a DOS game showed on both screens, 2026-11-19; if the
  second stays without the DOS picture on your PC, make the other port
  the primary on the GeForce page and please report it with the log).
  `MINIVDD0.REG` and a restart turn the driver's part in DOS boxes off,
  `MINIVDD1.REG` on again.
- Then try what you like: the desktop, DOS boxes (full screen and back),
  DirectDraw and Direct3D games up to DirectX 8.1. Run `C:\NVLEGACY\NVLOG`
  afterwards (next section).

## 6. Getting the log

The driver logs what it does (every mode set, every screen it finds,
every error, timeouts with the GPU's state) into a 4 MB buffer in
memory, oldest lines dropped first. Each line starts with the seconds
since the driver loaded. The buffer is lost at every restart, so get it
before you restart:

- **Start > Run > `C:\NVLEGACY\NVLOG`**. It writes everything into
  **`C:\NVLOG.TXT`** and says how much. The three files before it are
  kept as `C:\NVLOG.1` (the last one) to `C:\NVLOG.3`. `NVLOG /q` does the
  same without the message box, `NVLOG D:\X.TXT` writes elsewhere,
  `NVLOG /clear` empties the buffer (for example right before trying one
  thing).
- **For hangs and crashes:** a hang takes the buffer with it, so let
  nvlog write along while it happens: put a shortcut to
  `C:\NVLEGACY\NVLOG.EXE /follow` into the StartUp folder (Start Menu >
  Programs > StartUp; in the shortcut's properties, Run: Minimized). It
  writes `C:\NVLOG.TXT` from the start of each boot and adds every new
  line within a fraction of a second, saved to disk each time, until you
  close its window or Windows shuts down (it stops by itself then; its
  last line says why). After a hang and a restart, the hung boot's log is
  **`C:\NVLOG.1`** (the new boot's nvlog has moved it there). What
  happens before the desktop (StartUp runs late) only the null-modem
  cable catches (section 7).
- **What to send:** `C:\NVLOG.TXT` (and `C:\NVLOG.1` after a hang),
  `VERSION.TXT`'s line, what you did and what you saw (a phone photo of
  an error message or a broken picture helps), and for boot trouble
  `C:\BOOTLOG.TXT` (F8 > "Logged" makes it).

Lines in `[E]`, `[W]`, `[I]` come from the VxD (the GPU owner), lines
starting `nv50drv:` from the display driver, `nv50hal:` from DirectDraw/
Direct3D. `NVSET` and the test programs you may be asked to run
(`ddtest`, `d3dtest`, `d3d8test`, `gltest`, `gdibench`, ...) put their result lines
into the same buffer, starting with their name (`nvset:`, `ddtest:`, ...),
so the same `NVLOG` afterwards collects them too. If nvlog says
"nv50core.vxd is not loaded", the driver did not start at all in this
boot (see section 8).

The DOS programs in `BENCH\` (`VGATEST`, `LFBTEST`, `VBEPACE`) write
their answers to the screen and to `C:\VGATEST.LOG`, `C:\LFBTEST.LOG`
and `C:\VBEPACE.LOG` instead. `VBEPACE 20` measures what a DOS game
meets in a full-screen DOS box or in plain DOS: how long the program is
kept from running, a 120 Hz timer's ticks, and page flips in a VESA
mode (it shows coloured pages with a white band at the bottom; a band
that jumps to the top is a frame from a wrong position).
`LFBTEST` is a 32-bit program with its DOS extender built in (start it
from a windowed MS-DOS Prompt or the DOS games boot: `LFBTEST 10`, or
`LFBTEST 10 101` for 8 bpp). This product uses DOS/32 Advanced DOS Extender
technology; its licence and copyright notice are `BENCH\DOS32A.TXT`.

## 7. The log on a serial cable (later)

With a null-modem cable from COM1 to another machine (115200 baud, 8N1,
no flow control; on Linux e.g. `picocom -b 115200 /dev/ttyUSB0 | tee
nv50.log`):

1. BIOS: Onboard Serial Port 1 enabled (3F8/IRQ4).
2. Windows: Device Manager > Ports > COM1 > Properties > "Disable in this
   hardware profile" (Windows' own serial driver must leave the port to
   the driver).
3. Double-click `C:\NVLEGACY\LOGCOM1.REG`, restart. From then on every
   line also goes out on COM1, from the driver's first line at boot, so
   even a hang before the desktop is on the other machine. It makes
   logging slower (each character takes about 0.1 ms on the wire); turn
   it off with `LOGAUTO.REG` when the cable is not needed.

(The value behind it, `LogTo` in `HKEY_LOCAL_MACHINE\Software\nvlegacy\
nv50`: 0 or absent = automatic, which on a PC means the memory buffer
only; 7 = everything also on COM1. The full list is in the source,
`core/include/nv50core/api.h`, section "log".)

## 7a. Remote test sessions (not in this kit)

For test sessions in which a developer's machine drives the PC over the
LAN (starting programs, copying files, typing, screenshots), a separate
tool exists, nvagent, in its own repository; it is not part of the
driver and not in this kit. It sends everything in clear text: use it
only on your own network, and only when a developer asks for it.

## 8. When the display does not come up, and going back to VGA

**Windows comes up in 640x480 with 16 colours.** This is the known
issue: when the driver fails to start once, Windows switches to its own
16-colour VGA driver (`vga.drv`, which the INF names for 16-colour mode)
and **stays there at every later start**, even when the cause is gone.
The driver is still installed. In that state:

1. First run `C:\NVLEGACY\NVLOG`: if the failure happened in this boot,
   the log has it. (If nvlog says the VxD is not loaded, that boot's log
   is gone.)
2. Bring the driver back: Display Properties > Settings > Colors: **High
   Color (16 bit)** (True Color is not offered while VGA runs) > OK, and let Windows
   restart. Then pick True Color and the resolution you want.
   `C:\NVLEGACY\NV50MODE.REG` (double-click, then restart) does the same:
   True Color at 640x480 from the next start.

**The screen stays black, or Windows hangs while starting.**

1. Restart, hold **F8** (or Ctrl) at "Starting Windows 98", pick **Safe
   mode**. Safe mode always uses the plain VGA driver.
2. In Safe mode, double-click `C:\NVLEGACY\VGAMODE.REG` and restart
   normally: Windows starts in 16-colour VGA, with nv50-legacy still
   installed, so you can look around, run nvlog (the VxD should still
   load and log at boot in this mode **(not sure)**) and come back with
   Display Properties as above.
   - Without Safe mode: F8 > **"Command prompt only"**, then
     `cd \NVLEGACY` and `VGAMODE` (it imports `VGAMODE.REG` with the DOS
     registry editor; `NV50MODE` is the way back). **(not sure:** the DOS
     REGEDIT import was not tried on this setup.**)**
3. A second thing to try before giving up: add `NativeDisplay=0` under
   `[display]` in `C:\WINDOWS\SYSTEM.INI` (Notepad, in Safe mode or
   VGA mode) and restart. The driver then leaves the screen to the card's
   BIOS (VESA modes) instead of programming the display itself; most of
   the acceleration stays. Remove the line to undo it. Please report
   which of the two worked.

**Back to the standard VGA driver for good:** Display Properties >
Settings > Advanced... > Adapter > Change... > Next > "Display a list of
all the drivers in a specific location..." > Next > **Show all hardware**
> Manufacturers: **(Standard display types)** > Models: **Standard PCI
Graphics Adapter (VGA)** > Next > Finish > Close > Close, and **Yes** to
the restart. Windows comes back in 640x480 with 16 colours on its VGA
driver; the driver's VxD no longer loads. This works in Safe mode too. (Or
your VBEMP disk the same way, with Have Disk; VBEMP is also in the list
under "Show compatible hardware" if it was installed before.) Checked in
the VM on 2026-11-18.

What Windows leaves behind, none of it in use any more:

- the files `NV50*.*` in `C:\WINDOWS\SYSTEM` (delete them after the
  restart if you like);
- our INF in `C:\WINDOWS\INF\OTHER\`, named after the provider:
  `nv50-legacyNV50.INF` **(not sure** of the exact name; a development
  build's was `nvlegacyNV50.INF`**)**: delete it if Windows should stop
  offering the driver;
- the OpenGL entry, the GeForce tab's registration and the driver's
  settings (`HKEY_LOCAL_MACHINE\Software\nvlegacy`): double-click
  `C:\NVLEGACY\REMOVE.REG` (Yes, OK). Harmless if left: Windows' own
  OpenGL asks the display driver which OpenGL driver to use, and the VGA
  driver names none.

## 9. Updating to a newer build

Copy the new kit over `C:\NVLEGACY`, then copy the files into place from
the DOS prompt, where Windows does not hold them: F8 > "Command prompt
only" (or Start > Shut Down > "Restart in MS-DOS mode"), then
`cd \NVLEGACY`, `INSTALL`, and restart (`win`, or Ctrl+Alt+Del). The INF
is only needed again when a new build says so.

## 10. Where trouble on another PC is most likely

One real PC (the test PC above) has run the driver so far; on other
boards these are the places to watch:

- The card POSTed by the board's BIOS instead of the VM's SeaBIOS; the
  VBIOS's choice of output at boot with your screens.
- Write-combining for the framebuffer through the CPU's MTRRs or PAT on
  real hardware (in the VM MTRR.VXD refuses, so the PAT path is the one
  tested); the log line `bar1: write-combining
  ...` says which way it went. Without it the desktop is slow, not broken.
- 4 GB of memory (the VM has 512 MB). If the log shows
  `_MapPhysToLinear ... failed` or `_PageAllocate ... failed`, try
  `MaxPhysPage=20000` under `[386Enh]` in `SYSTEM.INI` (limits Windows to
  512 MB, as in the VM).
- The interrupt shared with real devices (section 2).
- The memory log and nvlog themselves. If nvlog writes only a few lines, the VxD's first lines still say how it decided where
  to log (`log: LogTo ...`).
