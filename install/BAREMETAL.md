# Installing nv50-legacy on a real PC

The full guide of nv50-legacy 0.9.0 for the GeForce GTS 250 in a real
Windows 98 SE machine: the BIOS settings and why, the install step by
step, the first start, the log, DOS boxes, what to do when the screen
stays dark, the way back to the VGA driver, and the files of the kit. In
the kit this file is `GUIDE.TXT`; `README.TXT` is the short way in, and
`RELNOTES.TXT` says what this version does, what it needs and what is
known not to work. The driver has run on few PCs so far (`RELNOTES.TXT`
"Tested on"): expect surprises on yours, and please send the log
(section 6) with every report, good or bad.

Marked **(not sure)**: things nobody has checked yet on a real PC.

Contents: 1. Before you start; 2. BIOS settings; 3. The files of the
kit; 4. Install; 5. The first start; 6. Getting the log; 7. The log on a
serial cable; 7a. Remote test sessions; 8. When the display does not
come up, and going back to VGA; 9. Updating to a newer build; 10. Where
trouble is most likely.

## 1. Before you start

- Make an image of the Windows 98 disk first (for example with `dd`
  from Linux). That is the real undo button. Windows 98's own registry
  backup (`scanreg /restore` at the DOS prompt) also works for the
  registry.
- Windows 98 SE must already run on the PC, patched for your CPU and
  your amount of memory as you have it. The driver you have now is
  probably "Standard PCI Graphics Adapter (VGA)" or VBEMP; either is
  fine to start from.
- A keyboard that works before Windows starts (the PS/2 port, or USB
  with the BIOS's legacy USB keyboard support on): you need the F8 boot
  menu to get out of trouble (section 8).

## 2. BIOS settings

BIOS setups name these differently; look for the nearest thing.

- **The GTS 250 is the primary display** ("Init Display First: PEG",
  "Primary Graphics Adapter: PCI Express" or similar): the card's own
  BIOS must start it, and the boot screens must be on it.
- **Onboard or processor graphics: off.** If there is an option for the
  internal graphics, disable it; on some boards choosing the card as
  the first display does that by itself **(not sure)**. Check in
  Windows: Device Manager > Display adapters should list one adapter
  only. Windows 98 with two display adapters is not what the driver was
  tested with.
- **Disk controller mode: leave it as Windows 98 was installed** (IDE /
  native IDE). Changing it stops Windows from booting; it has nothing to
  do with the display driver.
- **USB legacy support: on** if your keyboard is USB (for the F8 menu
  and the DOS prompt).
- **Power management:** do not use Windows' Standby or the BIOS's
  suspend to RAM (S3). The driver has no resume path; after a suspend
  the screen would most likely stay dark. Monitor power-off (the screen
  blanking after some minutes) is fine.
- **CPU power saving** (Intel SpeedStep/EIST, C1E, AMD Cool'n'Quiet):
  either way for the driver. It lets the CPU clock down while it waits,
  which can cost a few per cent in CPU-bound benchmarks (a tested PC
  scored 2 % lower in 3DMark2001 SE with it on); to compare scores, keep
  it the same between runs.
- **Serial port:** either way. The driver does not touch COM1 on a PC
  unless you ask for the log on a cable (section 7), which needs the
  port enabled at 3F8/IRQ4.
- **A serial port disabled in the BIOS but still in Windows.** Windows
  98 may keep "Communications Port (COM1)" and "(COM2)" in Device
  Manager > Ports after the BIOS's port is switched off. They keep IRQ 4
  and IRQ 3 reserved while the BIOS hands exactly those to other
  devices: USB controllers with a yellow mark (Code 12, "cannot find
  enough free resources"), or a Windows that hangs with a PCI card in.
  Remove both entries and restart (seen on a tested board). To use the
  port later, add COM1 back with Add New Hardware.
- **HPET** (if your BIOS has the setting): either way for the driver;
  Windows 98 does not use it. On a tested board Windows 98's setup hung
  and PCI cards got no proper addresses in a session with HPET disabled,
  and not after it was enabled; the phantom COM ports above were removed
  in the same session, so which of the two mattered is not established.
  If your Windows hangs at "Setting up Hardware" or a PCI card sits at
  odd addresses, try the other setting.
- **Interrupts:** leave IRQ steering at its defaults. Windows 98 runs
  the interrupt controller in the old PIC mode, so the GeForce usually
  shares its IRQ with other devices; the driver shares the line
  properly. If the PCI bus's IRQ Steering tab says "IRQ Steering
  Disabled. IRQ Table has some errors.", the BIOS's routing table is
  faulty and Windows uses the IRQs the BIOS assigned; the driver runs
  that way (seen on a tested board). Note the card's IRQ for a report:
  Device Manager > the GeForce > Resources.
- **To look at the PCI state without Windows:** `PCIDUMP > C:\PCI.TXT`
  from F8 > Command prompt only (`BENCH\PCIDUMP.EXE`) lists every device
  with the addresses and the IRQ the BIOS gave it.

## 3. The files of the kit

Copy the kit's `NVLEGACY` folder to `C:\NVLEGACY` by whatever works for
you (CD-R, a USB stick with a USB storage driver, a network share, or
the disk mounted on another machine while Windows is off). All names
are short (8.3).

| File | What |
| --- | --- |
| `NV50.INF` | the driver's INF, for Display Properties |
| `NV50.DRV`, `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL`, `NV50GL.DLL` | the driver: display driver, the GPU owner (loads at boot), DirectDraw/Direct3D, the GeForce page, OpenGL (the INF registers it as the system's OpenGL driver) |
| `NVLOG.EXE` | gets the driver's log into `C:\NVLOG.TXT` (section 6) |
| `NVSET.EXE` | the driver's settings from the command line (`NVSET` alone shows them) |
| `INSTALL.BAT` | copies newer driver files over an installed driver (section 9); it does not install the driver |
| `VGAMODE.REG`, `VGAMODE.BAT` | make Windows start on its plain 16-colour VGA driver next time (section 8) |
| `NV50MODE.REG`, `NV50MODE.BAT` | make Windows start on this driver again next time (section 8) |
| `LOGCOM1.REG`, `LOGAUTO.REG` | the log on COM1 too, for a null-modem cable / back to normal (section 7) |
| `MINIVDD0.REG`, `MINIVDD1.REG`, `DOSFLIP0.REG`, `DOSRETR0.REG` | the driver's part in full-screen DOS boxes off / every switch of it back to its default / only the page flips' part off / only the longer retrace signal off; restart after each (section 5) |
| `LFBWC0.REG`, `LFBWC1.REG` | the fast video memory for DOS programs in VESA linear-framebuffer modes off / on again; restart |
| `REMOVE.REG` | after going back to the standard VGA driver: takes out the OpenGL entry, the GeForce page's registration and the driver's settings (section 8) |
| `BENCH\` | test programs you may be asked to run (`DDTEST`, `D3DTEST`, `D3D8TEST`, `GLTEST`, ...) and the DOS tools of sections 2 and 6 |
| `README.TXT`, `GUIDE.TXT`, `RELNOTES.TXT`, `LICENSE.TXT` | the short way in, this guide, the release notes, the license (MIT) |
| `VERSION.TXT` | which version and build this is |

## 4. Install

The first installation goes through Windows' driver wizard with
`NV50.INF`.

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
   whether to keep a newer file, answer so that the kit's files are
   used. If it asks for the "nv50-legacy display driver disk", point it
   at `C:\NVLEGACY`.
4. Finish. The adapter page now names the GeForce: **Close**, and
   **Close** Display Properties. Only then Windows asks to restart: **Yes**.

On a fresh Windows 98 SE with DirectX 9.0c these are exactly the steps,
with no other question on the way (checked 2026-11-18).

If the model is not offered: the INF knows only the PCI ID
`VEN_10DE&DEV_0615`. Please report the ID of your card (regedit:
`HKEY_LOCAL_MACHINE\Enum\PCI\`, the key starting with `VEN_10DE&DEV_`).

## 5. The first start

- The boot screens come from the card's own BIOS as before. Then
  Windows' start logo and the desktop: in the resolution and colours you
  had before when the driver offers them, otherwise at 640x480, True
  Color. With two screens connected, the one on the card's port 1 is the
  primary.
- **Resolution and refresh rate:** Display Properties > Settings (and
  Advanced > Adapter for the refresh rate). The lists offer what your
  screen says it can take (its EDID); `RELNOTES.TXT` "Known limits" says
  what a screen without EDID and a digital screen get.
- **The GeForce page:** Display Properties > Settings > Advanced... >
  **GeForce**. Display: which port is the primary screen, the same
  picture on a second screen, scaling for digital screens (centred,
  full, aspect), "Identify ports" (a big 1 or 2 on each screen for 3
  seconds). Direct3D and DirectDraw (full screen): v-sync, frame limit,
  anisotropic filtering, antialiasing (the antialiasing applies to
  OpenGL games too). Fan: automatic by temperature, a fixed minimum
  speed, or left as the card's BIOS set it. About: the versions. `NVSET` does
  the same from the command line; the settings are kept in
  `HKEY_LOCAL_MACHINE\Software\nvlegacy\nv50`.
- **A screen plugged in while Windows runs** is found when the GeForce
  page is shown (and every few seconds while it stays open), or with
  `NVSET rescan`. With "Second screen: Same picture" set it shows the
  desktop at once. The desktop itself stays on the screen Windows
  started on; choose the other port as the primary on the page to move
  it.
- **Full-screen DOS boxes** belong to the card's BIOS, with the driver's
  help (`RELNOTES.TXT` "DOS games"). With two screens both show the DOS
  picture; if the second stays without it on your PC, make the other
  port the primary on the GeForce page and please report it with the
  log. If a DOS box misbehaves, `MINIVDD0.REG` and a restart turn the
  driver's part off (`MINIVDD1.REG` on again); `DOSFLIP0.REG`,
  `DOSRETR0.REG` and `LFBWC0.REG` turn off one part each.
- **DOS games that stop with "DOS/16M error: [6] not enough memory"**
  (games with the DOS/4GW extender on a PC with a lot of memory): this
  is Windows 98, not the driver. In the program's Properties > Memory,
  set "DPMI memory" from Auto to a fixed size such as 16384 or 32768.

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
  close its window or Windows shuts down. After a hang and a restart,
  the hung boot's log is **`C:\NVLOG.1`** (the new boot's nvlog has moved
  it there). What happens before the desktop (StartUp runs late) only
  the null-modem cable catches (section 7).
- **For boot trouble** add `C:\BOOTLOG.TXT` (F8 > "Logged" makes it) to
  what `README.TXT` "Reporting a problem" lists.

Lines in `[E]`, `[W]`, `[I]` come from the VxD (the GPU owner), lines
starting `nv50drv:` from the display driver, `nv50hal:` from DirectDraw/
Direct3D. `NVSET` and the test programs in `BENCH\` put their result
lines into the same buffer, starting with their name (`nvset:`,
`ddtest:`, ...), so the same `NVLOG` afterwards collects them too. If
nvlog says "nv50core.vxd is not loaded", the driver did not start at all
in this boot (section 8).

The DOS programs in `BENCH\` (`VGATEST`, `LFBTEST`, `VBEPACE`) write
their answers to the screen and to `C:\VGATEST.LOG`, `C:\LFBTEST.LOG`
and `C:\VBEPACE.LOG` instead. `VBEPACE 20` measures what a DOS game
meets in a full-screen DOS box or in plain DOS: how long the program is
kept from running, a 120 Hz timer's ticks, and page flips in a VESA
mode (it shows coloured pages with a white band at the bottom; a band
that jumps to the top is a frame from a wrong position). `LFBTEST 10`
(or `LFBTEST 10 101` for 8 bits per pixel) draws colour bars in a VESA
linear-framebuffer mode. Both are 32-bit programs with their DOS
extender built in: this product uses DOS/32 Advanced DOS Extender
technology; its license and copyright notice are `BENCH\DOS32A.TXT`.

## 7. The log on a serial cable

With a null-modem cable from COM1 to another machine (115200 baud, 8N1,
no flow control; on Linux e.g. `picocom -b 115200 /dev/ttyUSB0 | tee
nv50.log`):

1. BIOS: the serial port enabled (3F8/IRQ4).
2. Windows: Device Manager > Ports > COM1 > Properties > "Disable in this
   hardware profile" (Windows' own serial driver must leave the port to
   the driver).
3. Double-click `C:\NVLEGACY\LOGCOM1.REG`, restart. From then on every
   line also goes out on COM1, from the driver's first line at boot, so
   even a hang before the desktop is on the other machine. It makes
   logging slower (each character takes about 0.1 ms on the wire); turn
   it off with `LOGAUTO.REG` when the cable is not needed.

(The value behind it is `LogTo` in `HKEY_LOCAL_MACHINE\Software\nvlegacy\
nv50`: 0 or absent = automatic, which on a PC means the memory buffer
only; 7 = everything also on COM1.)

## 7a. Remote test sessions (not in this kit)

For test sessions in which a developer's machine drives the PC over the
LAN (starting programs, copying files, typing, screenshots), a separate
tool exists, RCAGENT, in its own repository; it is not part of the
driver and not in this kit. It sends everything in clear text: use it
only on your own network, and only when a developer asks for it.

## 8. When the display does not come up, and going back to VGA

**Windows comes up in 640x480 with 16 colours.** When the driver fails
to start, Windows says "There is a problem with your display settings"
and runs its own 16-colour VGA driver (`vga.drv`) for that start. The
next start tries the driver again. If you answered the message with OK,
then OK and Yes in Display Properties, Windows switched to 16 colours
for good. The driver notices that at the next start and puts back the
colours and resolution it last started with, once: that start runs the
driver again. If the driver fails again right after that, Windows stays
in 16 colours. The driver is still installed. In that state:

1. First run `C:\NVLEGACY\NVLOG`: the top of its file says why the last
   start failed (the driver keeps that in the registry, so it is there
   in the next boot too). If the failure happened in this boot, the log
   below has the details. (If nvlog says the VxD is not loaded, that
   boot's log is gone.)
2. Bring the driver back: Display Properties > Settings > Colors: **High
   Color (16 bit)** (True Color is not offered while VGA runs) > OK, and
   let Windows restart. Then pick True Color and the resolution you
   want. `C:\NVLEGACY\NV50MODE.REG` (double-click, then restart) does the
   same: True Color at 640x480 from the next start.

**The screen stays black, or Windows hangs while starting.**

1. Restart, hold **F8** (or Ctrl) at "Starting Windows 98", pick **Safe
   mode**. Safe mode always uses the plain VGA driver.
2. In Safe mode, double-click `C:\NVLEGACY\VGAMODE.REG` and restart
   normally: Windows starts in 16-colour VGA, with nv50-legacy still
   installed, so you can look around, run nvlog (the VxD still loads
   and logs at boot in this mode: checked in a virtual machine, **not
   sure** on a real PC) and come back with Display Properties as above.
   If the driver's last start had failed, it puts its own mode back once
   at that start (see above): then use `VGAMODE.REG` once more.
   - Without Safe mode: F8 > **"Command prompt only"**, then
     `cd \NVLEGACY` and `VGAMODE` (it imports `VGAMODE.REG` with the DOS
     registry editor; `NV50MODE` is the way back). **(not sure:** the DOS
     REGEDIT import has not been tried on a real PC.**)**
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
driver; the driver's VxD no longer loads. This works in Safe mode too.
(Or your VBEMP disk the same way, with Have Disk; VBEMP is also in the
list under "Show compatible hardware" if it was installed before.)
Checked 2026-11-18.

What Windows leaves behind, none of it in use any more:

- the files `NV50*.*` in `C:\WINDOWS\SYSTEM` (delete them after the
  restart if you like);
- the INF in `C:\WINDOWS\INF\OTHER\`, named after the provider:
  `nv50-legacyNV50.INF`: delete it if Windows should stop offering the
  driver;
- the OpenGL entry, the GeForce page's registration and the driver's
  settings (`HKEY_LOCAL_MACHINE\Software\nvlegacy`): double-click
  `C:\NVLEGACY\REMOVE.REG` (Yes, OK). Harmless if left: Windows' own
  OpenGL asks the display driver which OpenGL driver to use, and the VGA
  driver names none.

## 9. Updating to a newer build

Copy the new kit over `C:\NVLEGACY`, then copy the files into place from
the DOS prompt, where Windows does not hold them: F8 > "Command prompt
only" (or Start > Shut Down > "Restart in MS-DOS mode"), then
`cd \NVLEGACY`, `INSTALL`, and restart (`win`, or Ctrl+Alt+Del). The INF
is only needed again when a new build's release notes say so.

## 10. Where trouble is most likely

Most of the driver's testing was done in a virtual machine with the
card passed through; on a real PC these are the places to watch:

- The card started by your board's BIOS, and the card's BIOS's choice
  of output at boot with your screens.
- Write-combining for the framebuffer through the CPU's MTRRs or PAT;
  the log line `bar1: write-combining ...` says which way it went.
  Without it the desktop is slow, not broken.
- More than 512 MB of memory. If the log shows `_MapPhysToLinear ...
  failed` or `_PageAllocate ... failed`, try `MaxPhysPage=20000` under
  `[386Enh]` in `SYSTEM.INI` (limits Windows to 512 MB).
- The interrupt shared with other devices (section 2).
- The memory log and nvlog themselves. If nvlog writes only a few
  lines, the VxD's first lines still say how it decided where to log
  (`log: LogTo ...`).
