# Troubleshooting W98NV50

Here you find what to try when something does not work: how you get
the driver's log, what to do when the screen stays dark, the known
problems and what helps, the driver's known limits, how you go back
to the standard VGA driver, and how you remove W98NV50 by hand.

## Getting the log

The driver logs what it does into a 4 MB buffer in memory: every mode
it sets, every screen it finds, every error. The buffer is lost at
every restart, so get it before you restart.

- **Start > Run > `C:\W98NV50\NVLOG`** writes everything into
  `C:\NVLOG.TXT` and says how much. The three files before it are kept
  as `C:\NVLOG.1` (the last one) to `C:\NVLOG.3`.
- `NVLOG /q` does the same without the message box, `NVLOG D:\X.TXT`
  writes elsewhere, and `NVLOG /clear` empties the buffer, for example
  right before you try one thing.
- **For hangs and crashes**, let NVLOG write along while it happens.
  Put a shortcut to `C:\W98NV50\NVLOG.EXE /follow` into the StartUp
  folder (Start Menu > Programs > StartUp, Run: Minimized). It writes
  `C:\NVLOG.TXT` from the start of each boot and saves every new line
  to disk within a fraction of a second. After a hang and a restart,
  the hung boot's log is `C:\NVLOG.1`.
- **For boot trouble**, also make `C:\BOOTLOG.TXT` (F8 > "Logged").
- If NVLOG says "nv50core.vxd is not loaded", the driver did not start
  at all in this boot. The top of its file still says why the last
  start failed, because the driver keeps that in the registry.

Each line starts with the seconds since the driver loaded. Lines with
`[E]`, `[W]` and `[I]` come from `NV50CORE.VXD`, lines starting
`nv50drv:` from the display driver and `nv50hal:` from DirectDraw and
Direct3D. `NVSET` and the test programs in `BENCH\` write their result
lines into the same buffer.

### The log on a serial cable

A hang before the desktop appears is caught only on a null-modem
cable from COM1 to another machine (115200 baud, 8N1, no flow
control).

1. In the BIOS, enable the serial port (3F8, IRQ 4).
2. In Windows, open Device Manager > Ports > COM1 > Properties and
   tick "Disable in this hardware profile", so that Windows' own
   serial driver leaves the port to the driver.
3. Double-click `C:\W98NV50\LOGCOM1.REG` and restart. Every line now
   also goes out on COM1, from the driver's first line at boot.

Logging on the cable is slower, so turn it off with `LOGAUTO.REG` when
you do not need it.

## The display does not come up

### Windows comes up in 640x480 with 16 colours

The driver failed to start. Windows says "There is a problem with your
display settings" and runs its own VGA driver for that start. The next
start tries W98NV50 again. If you answered the message with OK, then
OK and Yes in Display Properties, Windows switched to 16 colours for
good. The driver notices that at the next start and puts back the mode
it last started with, once. If it fails again right after that,
Windows stays in 16 colours with the driver still installed. Then:

1. Run `C:\W98NV50\NVLOG` first. The top of its file says why the
   last start failed. Please send that log.
2. Bring the driver back: Display Properties > Settings > Colors:
   **High Color (16 bit)** > OK, and let Windows restart. Then pick
   True Color and your resolution. `C:\W98NV50\NV50MODE.REG`
   (double-click, then restart) does the same.

### The screen stays black, or Windows hangs while starting

1. Restart, hold **F8** (or Ctrl) at "Starting Windows 98" and choose
   **Safe mode**. Safe mode runs the plain VGA driver.
2. In Safe mode, double-click `C:\W98NV50\VGAMODE.REG` and restart
   normally. Windows starts in 16-colour VGA with W98NV50 still
   installed, so you can look around, run NVLOG and come back as
   described above.
3. Without Safe mode: F8 > "Command prompt only", then `cd \W98NV50`
   and `VGAMODE`, and restart with Ctrl+Alt+Del. `NV50MODE` is the way
   back. If Windows still starts with W98NV50, do the same once more:
   after a failed start the driver puts its settings back one time.
4. Then try the VESA fallback: add `NativeDisplay=0` under `[display]`
   in `C:\WINDOWS\SYSTEM.INI` and restart. The driver leaves the
   display modes to the card's BIOS. Remove the line to undo it.
   Please report which of the two worked.

### A card that is not confirmed

On a card that only `C:\W98NV50\TRY` offers (`INSTALL.md` section
10), the driver checks the card when Windows starts. It refuses a card
it cannot drive before it changes anything on it. You see one of these:

- **"There is a problem with your display settings"**, and Windows
  comes up in 640x480 with 16 colours. The driver refused the card at
  once. Answer OK, then **Cancel** in Display Properties: Windows runs
  its VGA driver for this start and tries W98NV50 again at the next
  one (OK there switches to 16 colours for good, see "Windows comes up
  in 640x480 with 16 colours" above).
- **The desktop comes up as usual, but slowly, and no game finds 3D.**
  The driver refused the card's 3D engine and runs the desktop on the
  modes of the card's BIOS, without acceleration. Direct3D, DirectDraw
  and OpenGL programs do not run in this state.
- **Anything else**: a black screen, a hang, wrong colours, a fan that
  stays slow while the card gets hot. Go back as "The screen stays
  black, or Windows hangs while starting" says.

In each case run `C:\W98NV50\NVLOG` first: the top of its log says
why. Please send it with `NV50INFO.ZIP` (`INSTALL.md` section 10 "Your
help is highly appreciated"). To stop trying, go back to the standard VGA
driver and remove the driver (both below).

## Known problems and what to try

### Have Disk does not offer the driver

`C:\W98NV50` offers the driver for the confirmed cards, the PCI IDs
`10DE:0615` (GeForce GTS 250), `10DE:0611` (GeForce 8800 GT) and
`10DE:0614` (GeForce 9800 GT).
`C:\W98NV50\TRY` offers it for other G92 cards, on which it is not
confirmed yet (`INSTALL.md` section 10). You find your card's ID with
regedit under `HKEY_LOCAL_MACHINE\Enum\PCI\`, in the key that starts
with `VEN_10DE&DEV_`. If neither folder offers your card, please report
it: `INSTALL.md` section 10 says what to send.

### The desktop is slow

The driver could not make the card's memory write-combined, which is
what makes drawing fast. The log line `bar1: write-combining ...` says
what happened. Please send the log.

### USB devices show a yellow mark, or Windows hangs with a PCI card in

Windows 98 may keep "Communications Port (COM1)" and "(COM2)" in
Device Manager > Ports after the BIOS's serial port is switched off.
They keep IRQ 4 and IRQ 3 reserved while the BIOS hands exactly those
to other devices. Remove both entries and restart. To use the port
later, add COM1 back with Add New Hardware.

### Windows hangs at "Setting up Hardware"

If your BIOS has an HPET setting, try the other value. On a tested
board Windows 98's setup hung and PCI cards got no proper addresses
with HPET disabled, and not after it was enabled.

### The log shows failed allocations

If the log shows `_MapPhysToLinear ... failed` or `_PageAllocate ...
failed` on a PC with more than 512 MB of memory, add
`MaxPhysPage=20000` under `[386Enh]` in `C:\WINDOWS\SYSTEM.INI`. It
limits Windows to 512 MB.

### A DOS game stops with "DOS/16M error: [6] not enough memory"

DOS/4GW games such as Duke Nukem 3D stop with this on a PC with a lot
of memory, with or without the driver. Right-click the game's program
or shortcut > Properties > Memory and set the DPMI memory from Auto to
a fixed size, such as 16384 or 32768.

### A full-screen DOS box misbehaves

The switch files turn the driver's help for DOS boxes off part by part
(`SETTINGS.md` "The switch files"). Try `DOSFLIP0.REG` and
`DOSRETR0.REG` first, then `MINIVDD0.REG`, and tell us which one
helped.

### The second screen shows no DOS picture

Show the desktop on the other socket (the Output tab), and please send
a report with the log.

### OpenGL fails after a DOS box on the VESA fallback

With `NativeDisplay=0`, an OpenGL program started after a full-screen
DOS box may fail to start (seen in a virtual machine). The cause is
not found yet. If you meet it, please send the log.

### A game does not run or looks wrong

`GAMES.md` lists the tested games with the settings some of them need.
If yours is not there, or runs differently, please report it.

## Known limits

- **Direct3D ends at the DirectX 8.1 level** (vertex shaders 1.1,
  pixel shaders 1.1 to 1.4). Games that need DirectX 9 shaders, such
  as 3DMark03's main tests, Far Cry or Half-Life 2, do not run.
- **OpenGL stops at 1.4**: no OpenGL 1.5 or 2.0, no shaders, no
  accumulation buffer and no colour-index mode.
- **The card runs at its BIOS's start-up clocks**, not at the higher
  3D clocks NVIDIA's own drivers switch to (`README.md` "Supported
  cards").
- **Transparency antialiasing needs 4x or 8x FSAA** and works on
  alpha-tested cutouts. Cutouts a game blends stay as they are.
- **Antialiasing with V-sync off** can show black bands in games that
  draw on a picture that is still on the screen, such as the Driver
  demo. Set V-sync to "Always on" for such a game.
- **Direct3D with software vertex processing and antialiasing chosen in
  the game**: polygons that cover the screen's top row and left column
  lose some of their samples there. Hardware vertex processing and the
  FSAA of the driver's tab are not affected.
- **No suspend or standby.** After Windows' Standby or the BIOS's
  suspend to RAM the screen most likely stays dark. Monitor power
  saving, the screen switching off after some minutes, is fine.
- **No video overlays.** Video players fall back to their other output
  methods.
- **Programs see at most 256 MB of video memory**, which is what many
  Windows 98 games expect. The driver itself uses all of it.
- **Two screens at a time**, also on a card with three sockets. A third
  one stays dark, and the Output tab says which.
- **An HDMI screen can stay dark in a full-screen DOS box** when another
  screen is connected too. It comes back with the desktop. Beside a DVI
  screen it helps to make the HDMI screen the primary one, beside a VGA
  screen it does not.
- **No TV output**, and no sound over HDMI.
- **A screen without EDID** (an old analog monitor, some switch boxes
  and adapters) gets at most 1024x768 at 60 Hz. On a DVI socket a
  digital one is not found when another screen is. A digital screen's refresh list
  shows only "Optimal" and "Adapter default", since it runs at its own
  timing.
- **The VESA fallback** has no flat-panel scaling choice and no gamma.
  After a full-screen DOS box the card's BIOS offers no mode above
  800x600 (on the tested cards), so with a larger desktop you see only
  its top-left part until Windows restarts.
- **Full-screen DOS boxes belong to the card's BIOS.** On the tested
  digital screens it shows every DOS mode in a 640x480 picture at 60
  Hz, and an 800x600 game is scaled down into it.
- **The primary screen is the one Windows started on.** A screen you
  plug in later becomes the second screen.
- **Gamma ramps**: a game's ramp ends with the game. A ramp set by a
  program that uses neither DirectX nor OpenGL, such as a monitor
  calibration loader, lasts until the next change of the display mode.
- **`NV50CORE.VXD` has no Version tab** in Explorer. Its version is on
  the GeForce tab and in the log.

## Going back to the standard VGA driver

Display Properties > Settings > Advanced... > Adapter > Change... >
Next > "Display a list of all the drivers in a specific location..." >
Next > **Show all hardware** > Manufacturers: **(Standard display
types)** > Models: **Standard PCI Graphics Adapter (VGA)** > Next >
Next > Finish > Close > Close, and **Yes** to the restart.

Windows comes back in 640x480 with 16 colours on its VGA driver, and
W98NV50 is not loaded any more. This works in Safe mode too. You can
install another driver the same way with Have Disk.

## Removing the driver by hand

After you went back to the standard VGA driver, Windows leaves a few
things behind. None of them is in use any more.

1. Double-click `C:\W98NV50\REMOVE.REG` and answer Yes. It removes
   the driver's registry entries. Without the file, delete these with
   regedit:
   - the value `NV50GL` in
     `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers`
   - the key
     `HKEY_CLASSES_ROOT\CLSID\{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}`
   - the key `HKEY_LOCAL_MACHINE\Software\W98NV50`
2. Delete the five driver files in `C:\WINDOWS\SYSTEM`: `NV50.DRV`,
   `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50GL.DLL` and `NV50CPL.DLL`.
3. Delete `C:\WINDOWS\INF\OTHER\W98NV50NV50.INF`, so that Windows
   stops offering the driver. After a try from `C:\W98NV50\TRY` the
   file is `W98NV50NV50TRY.INF`.
4. Remove the line `NativeDisplay=0` from `C:\WINDOWS\SYSTEM.INI` if
   you added it, and the NVLOG shortcut from the StartUp folder.
5. Delete the folder `C:\W98NV50` and the files `C:\NVLOG.*`.

If Windows does not start far enough for this, start in Safe mode
(F8), which runs the plain VGA driver, and do the same there.

## Reporting a problem

Open an issue at https://github.com/oblakhh/W98NV50/issues/new/choose
and pick "Bug report". Reports from other PCs, cards and games are
welcome, good news included. It helps a lot if you send:

- the driver's log, `C:\NVLOG.TXT` ("Getting the log"),
- the line in `C:\W98NV50\VERSION.TXT`,
- your card, mainboard, CPU, memory, the DirectX version, your screens
  and how they are connected,
- what you did and what you saw. A photo of the screen helps.
