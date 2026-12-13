# Installing W98NV50 0.10.0

Here is how you get W98NV50 onto your Windows 98 PC: the BIOS settings,
every step of the install, the first start, how you get the driver's
log for a report, and how you get back to the standard VGA driver if
the screen stays dark. The short version is the quick start in
`README.TXT`. This file takes each step slowly. In the kit it is
`INSTALL.TXT`.

The settings, the DOS games, troubleshooting and the known limits are
in `README.TXT` (the project's `README.md`). What each version brought
and what it was tested on is in `RELNOTES.TXT`. The driver has been
tested on two PCs, so expect surprises on yours, and please send the log
(section 6) with every report, good or bad.

## 1. Before you start

- **Make an image of your Windows 98 disk first**, for example with
  `dd` from Linux. That is your real undo button. Windows 98's own
  registry backup (`scanreg /restore` at the DOS prompt) also works for
  the registry.
- Windows 98 SE already runs on the PC, patched for your CPU and your
  amount of memory. The driver you have now is probably "Standard PCI
  Graphics Adapter (VGA)" or VBEMP. Either is fine to start from.
- A keyboard that works before Windows starts (the PS/2 port, or USB
  with the BIOS's legacy USB keyboard support on). You need it for the
  F8 boot menu if you get into trouble (section 8).
- What else the PC needs (the card, DirectX, the CPU) is in `README.TXT`
  "What you need".

## 2. BIOS settings

BIOS setups name these differently. Look for the nearest thing.

- **The GTS 250 is the primary display** ("Init Display First: PEG",
  "Primary Graphics Adapter: PCI Express" or similar). The card's own
  BIOS then starts it, and the boot screens appear on it.
- **Onboard or processor graphics: off.** If there is an option for the
  internal graphics, disable it. On some boards, choosing the card as
  the first display switches the onboard graphics off by itself. Nobody
  has checked this on a real PC yet. To see where you stand, open Device
  Manager > Display adapters in Windows: it lists one adapter when all
  is well. The driver was not tested with two display adapters in
  Windows 98.
- **Disk controller mode: leave it as Windows 98 was installed** (IDE or
  native IDE). If you change it, Windows stops booting. It has nothing
  to do with the display driver.
- **USB legacy support: on** if your keyboard is USB, for the F8 menu
  and the DOS prompt.
- **Power management:** after Windows' Standby or the BIOS's suspend to
  RAM (S3) the screen most likely stays dark, because the driver has no
  resume path. Monitor power-off, the screen blanking after some
  minutes, is fine.
- **CPU power saving** (Intel SpeedStep or EIST, C1E, AMD Cool'n'Quiet):
  either way for the driver. It lets the CPU clock down while it waits,
  which can cost a few per cent in CPU-bound benchmarks (a tested PC
  scored 2 % lower in 3DMark2001 SE with it on). To compare scores, keep
  it the same between runs.
- **Serial port:** either way. The driver leaves COM1 alone on a PC
  unless you ask for the log on a cable (section 7), which needs the
  port enabled at 3F8, IRQ 4.
- **A serial port disabled in the BIOS but still in Windows.** Windows
  98 may keep "Communications Port (COM1)" and "(COM2)" in Device
  Manager > Ports after the BIOS's port is switched off. They keep IRQ 4
  and IRQ 3 reserved while the BIOS hands exactly those to other
  devices. You then see USB controllers with a yellow mark (Code 12,
  "cannot find enough free resources"), or a Windows that hangs with a
  PCI card in. Remove both entries and restart (seen on a tested board).
  To use the port later, add COM1 back with Add New Hardware.
- **HPET**, if your BIOS has the setting: either way for the driver.
  Windows 98 does not use it. On a tested board Windows 98's setup hung
  and PCI cards got no proper addresses in a session with HPET
  disabled, and not after it was enabled. The phantom COM ports above
  were removed in the same session, so which of the two mattered is not
  known. If your Windows hangs at "Setting up Hardware" or a PCI card
  sits at odd addresses, try the other setting.
- **Interrupts:** leave IRQ steering at its defaults. Windows 98 runs
  the interrupt controller in the old PIC mode, so the GeForce usually
  shares its IRQ with other devices, and the driver shares the line
  properly. If the PCI bus's IRQ Steering tab says "IRQ Steering
  Disabled. IRQ Table has some errors.", the BIOS's routing table is
  faulty and Windows uses the IRQs the BIOS assigned. The driver runs
  that way (seen on a tested board). Note the card's IRQ for a report:
  Device Manager > the GeForce > Resources.
- **To look at the PCI state without Windows**, choose F8 > Command
  prompt only and run `PCIDUMP > C:\PCI.TXT` (`BENCH\PCIDUMP.EXE`). It
  lists every device with the addresses and the IRQ the BIOS gave it.

## 3. Copying the kit to the PC

Copy the kit's `W98NV50` folder to `C:\W98NV50` by whatever works for
you: a CD-R, a USB stick with a USB storage driver, a network share, or
the disk mounted on another machine while Windows is off. All names are
short (8.3), so any of these keeps them. Section 11 lists what is in the
folder.

## 4. Installing

The first installation goes through Windows' driver wizard with
`NV50.INF`.

1. Right-click the desktop > Properties > Settings > **Advanced...** >
   **Adapter** > **Change...**. (Device Manager > Display adapters > the
   card > Driver > Update Driver opens the same wizard.)
2. Next > **"Display a list of all the drivers in a specific location,
   so you can select the driver you want"** > Next > **Have Disk...** >
   type `C:\W98NV50` (or Browse to it) > OK.
3. A "Select Device" window lists your card's model, **"NVIDIA
   GeForce GTS 250 (W98NV50)"** or **"NVIDIA GeForce 8800 GT
   (W98NV50)"**: OK. Back in the wizard ("Location of driver:
   `C:\W98NV50\NV50.INF`"): Next. Windows copies the files. If Windows
   warns that the driver was not written for this hardware, or asks
   whether to keep a newer file, answer so that the kit's files are
   used. If it asks for the "W98NV50 display driver disk", point it at
   `C:\W98NV50`.
4. Finish. The adapter page now names the GeForce: **Close**, and
   **Close** Display Properties. Only then does Windows ask to restart:
   **Yes**. Over an installed W98NV50 it may ask right after Finish.

On a fresh Windows 98 SE with DirectX 9.0c these are exactly the steps,
with no other question on the way (tested in a virtual machine). On
some Windows 98 installs the wizard's first page asks what you would
like to do: choose "Specify the location of the driver (Advanced)" and
Next, and the next page offers "Display a list of all the drivers in a
specific location".

If the model is not offered, your card may have another PCI ID: the INF
knows `VEN_10DE&DEV_0615` (the GTS 250) and `VEN_10DE&DEV_0611` (the
8800 GT). Please report the ID of your card. You
find it with regedit under `HKEY_LOCAL_MACHINE\Enum\PCI\`, the key that
starts with `VEN_10DE&DEV_`.

## 5. The first start

- The boot screens still come from the card's own BIOS. Then you see
  Windows' start logo and the desktop: in the resolution and colours
  you had before when the driver offers them, otherwise at 640x480,
  True Color. With two screens connected, the one on the card's port 1
  is the primary.
- **Resolution and refresh rate:** Display Properties > Settings (and
  Advanced > Adapter for the refresh rate). The lists offer what your
  screen says it can take (its EDID). `README.TXT` "Known limits" says
  what a screen without EDID and a digital screen get.
- **The GeForce page** (Display Properties > Settings > Advanced... >
  **GeForce**), `NVSET`, the switch files and a screen plugged in while
  Windows runs: `README.TXT` "Settings".
- **Full-screen DOS boxes**, what the driver does for them and the
  "DOS/16M error: [6]" of DOS/4GW games: `README.TXT` "DOS games".

## 6. Getting the log

The driver logs what it does (every mode set, every screen it finds,
every error, timeouts with the GPU's state) into a 4 MB buffer in
memory, oldest lines dropped first. Each line starts with the seconds
since the driver loaded. The buffer is lost at every restart, so get it
before you restart:

- **Start > Run > `C:\W98NV50\NVLOG`**. It writes everything into
  **`C:\NVLOG.TXT`** and says how much. The three files before it are
  kept as `C:\NVLOG.1` (the last one) to `C:\NVLOG.3`. `NVLOG /q` does
  the same without the message box, `NVLOG D:\X.TXT` writes elsewhere,
  and `NVLOG /clear` empties the buffer, for example right before you
  try one thing.
- **For hangs and crashes:** a hang takes the buffer with it, so let
  nvlog write along while it happens. Put a shortcut to
  `C:\W98NV50\NVLOG.EXE /follow` into the StartUp folder (Start Menu >
  Programs > StartUp, and in the shortcut's properties Run: Minimized).
  It writes `C:\NVLOG.TXT` from the start of each boot and adds every
  new line within a fraction of a second, saved to disk each time, until
  you close its window or Windows shuts down. After a hang and a
  restart, the hung boot's log is **`C:\NVLOG.1`**, because the new
  boot's nvlog has moved it there. What happens before the desktop
  (StartUp runs late) only the null-modem cable catches (section 7).
- **For boot trouble**, add `C:\BOOTLOG.TXT` (F8 > "Logged" makes it)
  to what `README.TXT` "Reporting a problem" lists.

Lines in `[E]`, `[W]`, `[I]` come from the VxD (the part of the driver
that owns the card), lines starting `nv50drv:` from the display driver,
`nv50hal:` from DirectDraw and Direct3D. `NVSET` and the test programs
in `BENCH\` put their result lines into the same buffer, starting with
their name (`nvset:`, `ddtest:`, ...), so the same `NVLOG` afterwards
collects them too. If nvlog says "nv50core.vxd is not loaded", the
driver did not start at all in this boot (section 8).

The DOS programs in `BENCH\` (`VGATEST`, `LFBTEST`, `VBEPACE`) write
their answers to the screen and to `C:\VGATEST.LOG`, `C:\LFBTEST.LOG`
and `C:\VBEPACE.LOG` instead. `VBEPACE 20` measures what a DOS game
meets in a full-screen DOS box or in plain DOS: how long the program is
kept from running, a 120 Hz timer's ticks, and page flips in a VESA
mode. It shows coloured pages with a white band at the bottom, and a
band that jumps to the top is a frame from a wrong position. `LFBTEST
10` (or `LFBTEST 10 101` for 8 bits per pixel) draws colour bars in a
VESA linear-framebuffer mode. Both are 32-bit programs with their DOS
extender built in. Its license is `BENCH\DOS32A.TXT`, and `README.TXT`
"Licenses" names it.

## 7. The log on a serial cable

With a null-modem cable from COM1 to another machine (115200 baud, 8N1,
no flow control, on Linux for example `picocom -b 115200 /dev/ttyUSB0 |
tee nv50.log`):

1. In the BIOS, enable the serial port (3F8, IRQ 4).
2. In Windows, open Device Manager > Ports > COM1 > Properties and tick
   "Disable in this hardware profile", so that Windows' own serial
   driver leaves the port to the driver.
3. Double-click `C:\W98NV50\LOGCOM1.REG` and restart. From then on every
   line also goes out on COM1, from the driver's first line at boot, so
   even a hang before the desktop is on the other machine. It makes
   logging slower (each character takes about 0.1 ms on the wire), so
   turn it off with `LOGAUTO.REG` when you do not need the cable.

The value behind it is `LogTo` in
`HKEY_LOCAL_MACHINE\Software\W98NV50\nv50`: 0 or absent means
automatic, which on a PC is the memory buffer only, and 7 sends
everything to COM1 as well.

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

1. First run `C:\W98NV50\NVLOG`. The top of its file says why the last
   start failed, because the driver keeps that in the registry, so it is
   there in the next boot too. If the failure happened in this boot, the
   log below has the details. (If nvlog says the VxD is not loaded, that
   boot's log is gone.)
2. Bring the driver back: Display Properties > Settings > Colors:
   **High Color (16 bit)** (True Color is not offered while VGA runs) >
   OK, and let Windows restart. Then pick True Color and the resolution
   you want. `C:\W98NV50\NV50MODE.REG` (double-click, then restart) does
   the same: True Color at 640x480 from the next start.

**The screen stays black, or Windows hangs while starting.**

1. Restart, hold **F8** (or Ctrl) at "Starting Windows 98", and pick
   **Safe mode**. Safe mode runs the plain VGA driver.
2. In Safe mode, double-click `C:\W98NV50\VGAMODE.REG` and restart
   normally. Windows starts in 16-colour VGA with W98NV50 still
   installed, so you can look around, run nvlog and come back with
   Display Properties as above. The VxD still loads and logs at boot in
   this mode. That is seen in a virtual machine, and nobody has checked
   it on a real PC yet. If the driver's last start had failed, it puts
   its own mode back once at that start (see above). Then use
   `VGAMODE.REG` once more.
   - Without Safe mode: F8 > **"Command prompt only"**, then
     `cd \W98NV50` and `VGAMODE`. It imports `VGAMODE.REG` with the DOS
     registry editor, and `NV50MODE` is the way back. Nobody has tried
     this DOS REGEDIT import on a real PC yet.
3. A second thing to try before you give up: add `NativeDisplay=0`
   under `[display]` in `C:\WINDOWS\SYSTEM.INI` (Notepad, in Safe mode
   or VGA mode) and restart. The driver then leaves the screen to the
   card's BIOS (VESA modes) instead of programming the display itself.
   Most of the acceleration stays. Remove the line to undo it. Please
   report which of the two worked.

**Back to the standard VGA driver for good:** Display Properties >
Settings > Advanced... > Adapter > Change... > Next > "Display a list of
all the drivers in a specific location..." > Next > **Show all
hardware** > Manufacturers: **(Standard display types)** > Models:
**Standard PCI Graphics Adapter (VGA)** > Next > Finish > Close > Close,
and **Yes** to the restart. Windows comes back in 640x480 with 16
colours on its VGA driver, and the driver's VxD is not loaded any more.
This works in Safe mode too. You can use your VBEMP disk the same way,
with Have Disk. VBEMP is also in the list under "Show compatible
hardware" if it was installed before. The way back to "Standard PCI
Graphics Adapter (VGA)" is tested on a fresh Windows 98 SE in a virtual
machine.

What Windows leaves behind, none of it in use any more:

- the files `NV50*.*` in `C:\WINDOWS\SYSTEM`. Delete them after the
  restart if you like.
- the INF in `C:\WINDOWS\INF\OTHER\`, named after the provider:
  `W98NV50NV50.INF`. Delete it if Windows should stop offering the
  driver.
- the OpenGL entry, the GeForce page's registration and the driver's
  settings (`HKEY_LOCAL_MACHINE\Software\W98NV50`). Double-click
  `C:\W98NV50\REMOVE.REG` (Yes, OK) to remove them. They are harmless
  if left: Windows' own OpenGL asks the display driver which OpenGL
  driver to use, and the VGA driver names none.

## 9. Updating to a newer build

Copy the new kit over `C:\W98NV50`. Then copy the files into place from
the DOS prompt, where Windows does not hold them: F8 > "Command prompt
only" (or Start > Shut Down > "Restart in MS-DOS mode"), then
`cd \W98NV50`, `INSTALL`, and restart (`win`, or Ctrl+Alt+Del). You need
the INF again only when a new build's release notes say so.

## 10. Where trouble is most likely

Most of the driver's testing ran in a virtual machine with the card
passed through to it. On a real PC these are the places to watch:

- **The card's start.** Your board's BIOS starts the card, and the
  card's BIOS chooses an output at boot with your screens.
- **Write-combining for the framebuffer.** The CPU collects writes to
  the card's memory and sends them in bursts, which makes drawing fast.
  The driver sets this up through the CPU's memory type range registers
  (MTRRs) or its page attribute table (PAT). The log line `bar1:
  write-combining ...` says which way it went. Without it the desktop is
  slow, not broken.
- **More than 512 MB of memory.** If the log shows `_MapPhysToLinear
  ... failed` or `_PageAllocate ... failed`, Windows could not map or
  allocate memory for the driver. Try `MaxPhysPage=20000` under
  `[386Enh]` in `SYSTEM.INI`, which limits Windows to 512 MB.
- **The interrupt shared with other devices** (section 2).
- **The memory log and nvlog themselves.** If nvlog writes only a few
  lines, the VxD's first lines still say how it decided where to log
  (`log: LogTo ...`).

## 11. The files of the kit

All names are short (8.3).

- `NV50.INF`: the driver's INF, for Display Properties.
- `NV50.DRV`, `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL`,
  `NV50GL.DLL`: the driver. The display driver, the part that owns the
  card (it loads at boot), DirectDraw and Direct3D, the GeForce page,
  and OpenGL (the INF registers it as the system's OpenGL driver).
- `NVLOG.EXE`: gets the driver's log into `C:\NVLOG.TXT` (section 6).
- `NVSET.EXE`: the driver's settings from the command line. `NVSET`
  alone shows them (`README.TXT` "Settings").
- `INSTALL.BAT`: copies newer driver files over an installed driver
  (section 9). It does not install the driver.
- `VGAMODE.REG`, `VGAMODE.BAT`: make Windows start on its plain
  16-colour VGA driver next time (section 8).
- `NV50MODE.REG`, `NV50MODE.BAT`: make Windows start on this driver
  again next time (section 8).
- `LOGCOM1.REG`, `LOGAUTO.REG`: the log on COM1 too, for a null-modem
  cable, and back to normal (section 7).
- `MINIVDD0.REG`, `MINIVDD1.REG`, `DOSFLIP0.REG`, `DOSRETR0.REG`: the
  driver's part in full-screen DOS boxes off, every switch of it back to
  its default, only the page flips' part off, only the longer retrace
  signal off. Restart after each (`README.TXT` "Settings").
- `LFBWC0.REG`, `LFBWC1.REG`: the fast video memory for DOS programs in
  VESA linear-framebuffer modes off, and on again. Restart after each.
- `REMOVE.REG`: after going back to the standard VGA driver, takes out
  the OpenGL entry, the GeForce page's registration and the driver's
  settings (section 8).
- `BENCH\`: test programs you may be asked to run (`DDTEST`, `D3DTEST`,
  `D3D8TEST`, `GLTEST`, ...) and the DOS tools of sections 2 and 6, with
  `BENCH\DOS32A.TXT`, the license of their DOS extender.
- `README.TXT`: what W98NV50 is, the quick start, the settings, DOS
  games, game tips, troubleshooting, the known limits.
- `INSTALL.TXT`: this file.
- `RELNOTES.TXT`: the release notes.
- `LICENSE.TXT`: the MIT license of W98NV50.
- `VMDISP9X.TXT` and `BOXV9X.TXT`: the MIT licenses of vmdisp9x and
  boxv9x, whose code `NV50.DRV` contains.
- `NOUVEAU.TXT`: the copyright notices and MIT licenses of nouveau, the
  Linux driver whose code `NV50CORE.VXD` contains.
- `VERSION.TXT`: which version and build this is.
