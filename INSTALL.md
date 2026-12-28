# Installing W98NV50

Here is how you get W98NV50 onto your Windows 98 PC, step by step: the
BIOS settings, the install, the first start, updating, and the quick
way back if the screen stays dark. `README.md` has the short version
and what the PC needs. `TROUBLESHOOTING.md` has what to try when
something goes wrong, and `SETTINGS.md` every setting. Please send the
driver's log (section 6) with every report, good or bad.

## 1. Before you start

- **Make an image of your Windows 98 disk first**, for example with
  `dd` from Linux. That is your real undo button. Windows 98's own
  registry backup (`scanreg /restore` at the DOS prompt) also works for
  the registry.
- Windows 98 SE already runs on the PC, patched for your CPU and your
  amount of memory. The driver you have now is probably "Standard PCI
  Graphics Adapter (VGA)" or VBEMP. Either is fine to start from.
- What else the PC needs (the card, DirectX, the CPU) is in `README.md`
  "Requirements".

## 2. BIOS settings

BIOS setups name these differently. Look for the nearest thing.

- **The card is the primary display** ("Init Display First: PEG",
  "Primary Graphics Adapter: PCI Express" or similar). The card's own
  BIOS then starts it, and the boot screens appear on it.
- **Onboard or processor graphics: off.** If there is an option for the
  internal graphics, disable it. To see where you stand, open Device
  Manager > Display adapters in Windows: it lists one adapter when all
  is well. The driver was not tested with two display adapters in
  Windows 98.
- **Power management:** after Windows' Standby or the BIOS's suspend to
  RAM (S3) the screen most likely stays dark, because the driver has no
  resume path. Monitor power-off, the screen blanking after some
  minutes, is fine.
- **CPU power saving** (Intel SpeedStep or EIST, C1E, AMD Cool'n'Quiet):
  either way for the driver. It lets the CPU clock down while it waits,
  which can cost a few per cent in CPU-bound benchmarks (a tested PC
  scored 2 % lower in 3DMark2001 SE with it on). To compare scores, keep
  it the same between runs.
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
short (8.3), so any of these keeps them. Section 9 lists what is in the
folder.

## 4. Installing

The first installation goes through Windows' driver wizard with
`NV50.INF`.

1. Right-click the desktop > Properties > Settings > **Advanced...** >
   **Adapter** > **Change...**. (Device Manager > Display adapters > the
   card > Driver > Update Driver opens the same wizard.)
2. Next > **"Display a list of all the drivers in a specific location,
   so you can select the driver you want"** > Next > **Have Disk...** >
   type `C:\W98NV50` (or Browse to it) > OK. If W98NV50 was installed
   before, the list already shows your card. Use Have Disk all the
   same, so that Windows takes the files of this kit.
3. A "Select Device" window lists your card's model, e.g. **"NVIDIA
   GeForce GTS 250 (W98NV50)"**: OK. Back in the wizard ("Location of driver:
   `C:\W98NV50\NV50.INF`"): Next. Windows copies the files. If Windows
   warns that the driver was not written for this hardware, or asks
   whether to keep a newer file, answer so that the kit's files are
   used. If it asks for the "W98NV50 display driver disk", point it at
   `C:\W98NV50`.
4. Finish. The adapter page now names the GeForce: **Close**, and
   **Close** Display Properties. Only then does Windows ask to restart:
   **Yes**. Over an installed W98NV50 it may ask right after Finish.

On a fresh Windows 98 SE with DirectX 9.0c these are exactly the steps,
with no other question on the way. On
some Windows 98 installs the wizard's first page asks what you would
like to do: choose "Specify the location of the driver (Advanced)" and
Next, and the next page offers "Display a list of all the drivers in a
specific location".

If the model is not offered, your card has another PCI ID than the
supported cards. You find it with regedit under
`HKEY_LOCAL_MACHINE\Enum\PCI\`, the key that starts with
`VEN_10DE&DEV_`. Section 10 says which other cards the kit's second INF
offers and how you try one.

## 5. The first start

- The boot screens still come from the card's own BIOS. Then you see
  Windows' start logo and the desktop: in the resolution and colours
  you had before when the driver offers them, otherwise at 640x480,
  True Color. That is what you get after Windows' standard VGA driver,
  and on a flat panel it can be a small picture in the middle of the
  screen. Choose your resolution in Display Properties > Settings.
  With two screens connected, the one on the card's port 1 is the
  primary.
- **Resolution and refresh rate:** Display Properties > Settings (and
  Advanced > Adapter for the refresh rate). The lists offer what your
  screen says it can take (its EDID).
- **The driver's tabs** (Display Properties > Settings > Advanced... >
  **Output**, **Games** and **GeForce**) and `NVSET` have the driver's
  own settings: `SETTINGS.md`.
- **Games:** `GAMES.md` lists the tested ones and the settings some of
  them need.

## 6. Getting the log

The driver keeps a log in memory, which is lost at every restart.
**Start > Run > `C:\W98NV50\NVLOG`** writes it into `C:\NVLOG.TXT`.
Run it before you restart, and send the file with your report.
`TROUBLESHOOTING.md` "Getting the log" has the rest: hangs, boot
trouble and the log on a serial cable.

## 7. Updating to a newer build

Copy the new kit over `C:\W98NV50`. Then copy the files into place from
the DOS prompt, where Windows does not hold them: F8 > "Command prompt
only" (or Start > Shut Down > "Restart in MS-DOS mode"), then
`cd \W98NV50`, `INSTALL`, and restart (`win`, or Ctrl+Alt+Del). You need
the INF again only when a new build's release notes say so.

## 8. When the display does not come up

- **Windows comes up in 640x480 with 16 colours:** the driver failed
  to start. Run `C:\W98NV50\NVLOG` first, then set Display Properties
  > Settings > Colors to High Color (16 bit) and restart, or
  double-click `C:\W98NV50\NV50MODE.REG` and restart.
- **The screen stays black, or Windows hangs while starting:** restart,
  hold **F8** at "Starting Windows 98" and choose **Safe mode**. There,
  double-click `C:\W98NV50\VGAMODE.REG` and restart. Windows then
  starts on its own 16-colour VGA driver with W98NV50 still installed.

`TROUBLESHOOTING.md` explains both, the next things to try, the way
back to the standard VGA driver for good and how to remove W98NV50.

## 9. The files of the kit

All names are short (8.3).

- `NV50.INF`: the driver's INF, for Display Properties.
- `TRY\NV50TRY.INF`: the second INF, for the cards the driver is not
  confirmed on yet (section 10). It installs the same files from this
  folder.
- `NV50.DRV`, `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL`,
  `NV50GL.DLL`: the driver. The display driver, the part that owns the
  card (it loads at boot), DirectDraw and Direct3D, the driver's tabs,
  and OpenGL (the INF registers it as the system's OpenGL driver).
- `NVLOG.EXE`: gets the driver's log into `C:\NVLOG.TXT` (section 6).
- `NVSET.EXE`: the driver's settings from the command line. `NVSET`
  alone shows them (`SETTINGS.md`).
- `INSTALL.BAT`: copies newer driver files over an installed driver
  (section 7). It does not install the driver.
- `VGAMODE.REG`, `VGAMODE.BAT`: make Windows start on its plain
  16-colour VGA driver next time (section 8).
- `NV50MODE.REG`, `NV50MODE.BAT`: make Windows start on this driver
  again next time (section 8).
- `LOGCOM1.REG`, `LOGAUTO.REG`: the log on COM1 too, for a null-modem
  cable, and back to normal (`TROUBLESHOOTING.md`).
- `MINIVDD0.REG`, `MINIVDD1.REG`, `DOSFLIP0.REG`, `DOSRETR0.REG`: the
  driver's part in full-screen DOS boxes off, every switch of it back to
  its default, only the page flips' part off, only the longer retrace
  signal off. Restart after each (`SETTINGS.md` "The switch files").
- `LFBWC0.REG`, `LFBWC1.REG`: the fast video memory for DOS programs in
  VESA linear-framebuffer modes off, and on again. Restart after each.
- `REMOVE.REG`: after going back to the standard VGA driver, takes out
  the OpenGL entry, the tabs' registration and the driver's
  settings (`TROUBLESHOOTING.md` "Removing the driver by hand").
- `BENCH\`: test programs you may be asked to run. The Windows ones
  (`DDTEST`, `D3DTEST`, `D3D8TEST`, `GLTEST`, ...) write their results
  into the driver's log. The DOS ones write to the screen and to a
  `.LOG` file in `C:\`: `PCIDUMP` lists the PCI devices as the BIOS
  set them up (section 2), `VGATEST` and `LFBTEST 10` draw test
  pictures in VGA and VESA modes, and `VBEPACE 20` measures what a DOS
  game meets in a full-screen DOS box: timer ticks and page flips. A
  white band that jumps to the top is a frame from a wrong position.
  `BENCH\DOS32A.TXT` is the license of their DOS extender.
- `CARDINFO\`: `NV50INFO.EXE` and its `README.TXT`, for a GeForce the
  driver does not support yet. Run in plain DOS, it collects what we
  need to add the card, for an issue on GitHub. It reads the card and
  writes its result beside itself.
- `README.TXT`: what W98NV50 is, what it needs, the supported cards
  and the short install.
- `GAMES.TXT`: the tested games and how to report one.
- `SETTINGS.TXT`: every setting of the driver.
- `TROUBLE.TXT`: what to try when something does not work, the known
  limits, removing the driver.
- `INSTALL.TXT`: this file.
- `RELNOTES.TXT`: the release notes.
- `LICENSE.TXT`: the MIT license of W98NV50.
- `VMDISP9X.TXT` and `BOXV9X.TXT`: the MIT licenses of vmdisp9x and
  boxv9x, whose code `NV50.DRV` contains.
- `NOUVEAU.TXT`: the copyright notices and MIT licenses of nouveau, the
  Linux driver whose code `NV50CORE.VXD` contains.
- `VERSION.TXT`: which version and build this is.

## 10. A card that is not on the list

W98NV50 is confirmed on the cards in `README.md` "Supported cards".
Other GeForce cards with the same chip, the G92, are likely to work
too, but nobody has run the driver on them yet. For these the kit has
a second INF in its own folder, `C:\W98NV50\TRY\NV50TRY.INF`. Trying
it is your choice, and whatever happens, your report helps: it is how
a card gets on the list.

`NV50TRY.INF` offers the driver for these cards (the PCI IDs as
section 4 says how to find them):

- GeForce 8800 GTS 512: `10DE:0600`
- GeForce 9800 GT on another ID than the tested one: `10DE:0601`,
  `10DE:0605`, `10DE:0414`
- GeForce 8800 GT on another ID than the tested one: `10DE:0602`
- GeForce GT 230: `10DE:0603`
- GeForce 8800 GS: `10DE:0606`, `10DE:060D`
- GeForce GTS 240: `10DE:0607`
- GeForce 9600 GSO: `10DE:0610`
- GeForce 9800 GTX and 9800 GTX+: `10DE:0612`, `10DE:0613`
- GeForce GT 330: `10DE:0410`, `10DE:0418`

"Not confirmed" means that the driver knows the chip but has not run
on that card. Each card maker builds its own board around the chip:
the fan, the outputs, the amount of memory and the card's BIOS differ.
The driver reads all of that from the card. If it meets something it
does not know, it says so in its log. When Windows starts, the driver
checks the card and refuses one it cannot drive, before it changes
anything on it. Windows then comes up on its own VGA driver or without
acceleration (`TROUBLESHOOTING.md` "A card that is not confirmed").

### Before you try

1. In Windows, unzip the kit and copy its folder `W98NV50` to
   `C:\W98NV50`. **Do not install the driver yet.**
2. Restart the PC and press F8 while it starts. In the menu choose
   "Command prompt only". You are in plain DOS now, and no Windows
   driver has used the card since the PC started. NV50INFO needs that:
   it does not run in a DOS window, and not after Start > Shut Down >
   "Restart in MS-DOS mode".
3. Type these two lines, each with Enter. NV50INFO needs no switches:

   ```
   CD \W98NV50\CARDINFO
   NV50INFO
   ```

4. After a few seconds you see something like this, here from a
   GeForce 8800 GT. Long lines are cut short with "...":

   ```
   NV50INFO 0.13.0, the card-information tool of W98NV50
   MS-DOS 7.10, no Windows.
   NVIDIA graphics 01:00.0: ID 10de:0611, subsystem 10de:053c, ...
   VBE 3.0: "NVIDIA", 14336 KiB, 30 modes, 27 with a linear framebuffer.

   Reading card 01:00.0. For the copy of its BIOS NV50INFO may switch
   one setting off and back on.
     C:\W98NV50\CARDINFO\NV50INFO\REPORT.TXT, 8944 bytes
     ...
     C:\W98NV50\CARDINFO\NV50INFO.ZIP, 351868 bytes
     ...
   Register reads: 52324, refused: 0, writes: 2.
     Card: 01:00.0, ID 10de:0611 rev a2, class 030000, ...
     In the driver's INF: yes
     BOOT0: 092880a2, chipset 92 (G92: 8800 GT, 8800 GTS 512, ...
     ...
     Init scripts (the driver's interpreter, a dry run): 80 scripts, ...
     ...
     Verdict: supported. Install with NV50.INF (INSTALL.TXT section 4).

   The package of card 01:00.0 is C:\W98NV50\CARDINFO\NV50INFO.ZIP
   (344 KiB).
   Please attach it to an issue at
   https://github.com/oblakhh/W98NV50/issues
   ("New graphics card"). ...
   Press a key to end.
   ```

5. The line that starts with **`Verdict:`** tells you what to expect:
   - `supported. Install with NV50.INF`: your card is on the list. Use
     section 4.
   - `worth a try with TRY\NV50TRY.INF`: go on with this section.
   - `the chip fits, the kit has no entry for this ID`: do not install,
     but please send the report. Adding the ID is a small step for us.
   - `not yet: ...`: the driver cannot run this card today, because of
     its chip or of a step its BIOS asks for. Do not install. Your
     report tells us what the card needs.
   - `no: ...` or `none: ...`: not a card for this driver, or the card
     did not answer.

   The verdict comes from what NV50INFO read. It cannot promise that
   everything works: the fan, the outputs and the games show that only
   when you try.
6. Press a key, then restart the PC into Windows. `NV50INFO.ZIP` in
   `C:\W98NV50\CARDINFO` is the file you send with your report.

### Installing

Section 4, with one change: at **Have Disk...** type
`C:\W98NV50\TRY`. The model list then names your card with "not
confirmed", for example **"NVIDIA GeForce 9800 GT (W98NV50, not
confirmed)"**. The rest is the same.

### What to watch

1. **The fan and the temperature first.** Open the GeForce tab
   (Display Properties > Settings > Advanced... > **GeForce**). Its Fan
   group shows the card's temperature. Watch it at the desktop for a
   few minutes, then during a game. If the temperature keeps rising
   and the fan does not get faster, or you cannot hear the fan at all,
   stop and go back to the standard VGA driver (below).
2. **A picture on every output you use**: both screens if you have
   two, and a full-screen DOS box (Alt+Enter in an MS-DOS Prompt
   window).
3. **A game or two** (`GAMES.md`), and if you like the test programs
   in `BENCH` (`D3DTEST`, `D3D8TEST`, `GLTEST`).

About on the GeForce tab names your card with "not confirmed", and the
first lines of the driver's log say the same.

### Going back

`TROUBLESHOOTING.md` "Going back to the standard VGA driver". If
Windows does not start far enough, section 8 above has the way through
Safe mode.

### Your help is highly appreciated

Create an issue at https://github.com/oblakhh/W98NV50/issues/new/choose
and choose "New graphics card" to tell how it went. Attach:

- `NV50INFO.ZIP` from NV50INFO in plain DOS (above),
- the driver's log: Start > Run > `C:\W98NV50\NVLOG` before you
  restart, then `C:\NVLOG.TXT` (section 6),
- and say what worked and what did not: the desktop, each screen, the
  fan and the temperature, the games.

If it all works, your card moves to the supported list, and the next
kit installs on it with `NV50.INF`. If something does not work yet, we
look into it with you, and you might be asked for your card's BIOS
file from the folder `NV50INFO\FIRMWARE` that NV50INFO wrote.
