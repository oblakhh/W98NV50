# nv50-legacy 0.9.0: Windows 98 SE driver for the GeForce GTS 250

This is the first public release of nv50-legacy, a beta. It is a display
driver for Windows 98 SE and the NVIDIA GeForce GTS 250 (G92b chip, PCI
ID 10DE:0615) only: the accelerated desktop, DirectDraw, Direct3D up to
DirectX 8.1, OpenGL for Quake 2, Quake III Arena, Return to Castle
Wolfenstein and the Unreal engine games, antialiasing, and a "GeForce"
page in Display Properties.

In the kit this file is `README.TXT`. The other text files:

- `GUIDE.TXT`: the full installation guide (BIOS settings, every step
  of the install, the log, what to do when the screen stays dark, going
  back to the VGA driver). In the repository: `install/BAREMETAL.md`.
- `RELNOTES.TXT`: what is in this version, the requirements, the known
  limits and issues, the tested games. In the repository:
  `RELEASE-NOTES.md`.
- `VERSION.TXT`: which build this is. Please quote its line in reports.
- `LICENSE.TXT`: the licence (MIT).

## Before you start

- Windows 98 SE, DirectX 9.0c recommended, a CPU with SSE2.
- In the BIOS, the GTS 250 is the primary display (PEG first) and the
  processor's own graphics is off. On the tested board (a Gigabyte H55)
  HPET is enabled (`GUIDE.TXT` section 2 says what was seen without).
- **Back up your Windows 98 disk** (an image of it). This is a beta.
- A keyboard that works before Windows starts, for the F8 boot menu.

## Installing

1. Copy this folder to `C:\NVLEGACY`.
2. Right-click the desktop > Properties > Settings > Advanced... >
   Adapter > Change... > Next > "Display a list of all the drivers in a
   specific location..." > Next > Have Disk... > `C:\NVLEGACY` > OK.
3. Choose "NVIDIA GeForce GTS 250 (nv50-legacy)", Next, Finish. Close the
   adapter page and Display Properties; then let Windows restart.
4. Pick your resolution and colours in Display Properties > Settings.
   The driver's own page is Settings > Advanced... > GeForce.

`GUIDE.TXT` section 4 has the same steps with every dialog Windows shows.

## If something goes wrong

- **Black screen or a hang at start**: F8 at "Starting Windows 98" >
  Safe mode, double-click `C:\NVLEGACY\VGAMODE.REG`, restart. Windows
  then starts in 16-colour VGA with the driver still installed.
- **Windows comes up in 640x480 with 16 colours**: choose High Color in
  Display Properties and restart, or double-click `NV50MODE.REG` and
  restart.
- Both are in `GUIDE.TXT` section 8, with the way back to Windows'
  standard VGA driver and `REMOVE.REG` to clean up afterwards.

## Reporting a problem

Run `C:\NVLEGACY\NVLOG.EXE` before you restart: it writes the driver's
log to `C:\NVLOG.TXT`. Send that file, the line in `VERSION.TXT`, your
hardware (board, CPU, memory, screens) and what you did and saw to the
project's issue tracker. For hangs, `NVLOG /follow` keeps the log on disk
while it happens (`GUIDE.TXT` section 6).

## Updating

Copy the new kit over `C:\NVLEGACY`, then from "Command prompt only" (F8
at boot): `cd \NVLEGACY`, `INSTALL`, and restart (`GUIDE.TXT` section 9).

---

## The files of install/ (for developers)

What this directory of the repository holds and how the kit is made.

- `README.md` (this file, the kit's `README.TXT`), `BAREMETAL.md` (the
  kit's `GUIDE.TXT`). `baremetal.sh` (`make baremetal`) makes the kit:
  `out/baremetal/NVLEGACY/` and `out/nv50-legacy-<version>.zip` (the version
  from `core/include/nv50core/version.h`), with the binaries, nvlog,
  nvset, the test programs in `BENCH\`, the files below,
  `../RELEASE-NOTES.md` as `RELNOTES.TXT` and `../LICENSE` as
  `LICENSE.TXT`, text in CR LF. `docs/build.md` lists the kit's
  contents.
- `install.bat`: copies nv50.drv, nv50core.vxd, nv50hal.dll,
  nv50cpl.dll and nv50gl.dll into `WINDOWS\SYSTEM` (where
  `drv16/nv50.inf` installs them) for an update after the first
  installation; from the DOS prompt on a PC, where the running driver
  does not hold the files. The driver tab's registration comes from the
  INF; without it, `regedit /s nv50cpl.reg` (`tab32/`, next to the files
  in `out/`; `nv50cpl-remove.reg` undoes it; its `Class\Display\0002` is
  the reference VM's key). The OpenGL driver's registration (the `OpenGLDrivers`
  value) comes from the INF too; on a system installed before the INF
  had it, `regedit /s nv50gl.reg` (`gl32/`, in `out/`;
  `nv50gl-remove.reg` undoes it: OpenGL is the system's software
  renderer again).
- `devcopy.bat`: the dev loop's `D:\DEVCOPY.BAT` (docs/environment.md).
- `vgamode.reg` / `nv50mode.reg` (and `.bat` for the DOS prompt, through
  the real-mode REGEDIT): the colour depth in
  `HKLM\Config\0001\Display\Settings` set to 4 (Windows starts on the
  INF's `MODES\4\640,480` entry, vga.drv) or to 32 at 640x480 (back on
  nv50.drv).
- `logcom1.reg` / `logauto.reg`: `LogTo` (api.h "log") 7, the whole log on
  COM1 as well, or 0, automatic.
- `minivdd0.reg` / `minivdd1.reg` / `dosflip0.reg` / `dosretr0.reg`: the
  mini-VDD's switches (docs/testing.md 2.3): `MiniVDD` 0 (nothing
  registered with the VDD: full-screen DOS boxes as Windows handles them
  without the driver's part; restart), the four switches deleted (the defaults; restart), `DosFlip`
  0 (a DOS program's display start left to the VBIOS's three writes),
  `DosRetrace` 0 (port 3DAh's retrace bit the card's own); the last two
  from the next mode set.
- `lfbwc0.reg` / `lfbwc1.reg`: `LfbWC` 0 (the VBE modes' linear
  framebuffer, BAR3's upper half, left uncached) / deleted (write-combining
  through MTRR.VXD or PAT, the default); read when the VxD loads.
- `remove.reg`: for after the switch back to the standard VGA driver
  (BAREMETAL.md section 8): deletes what the INF wrote outside the
  adapter's key and Windows keeps (the `OpenGLDrivers` value, the tab's
  CLSID) and the driver's settings key. Win98's REGEDIT takes its `;`
  comment lines and the `"NV50GL"=-` value deletion (checked 2026-11-18).

**Known issue: a failed display start leaves Windows on vga.drv.** When
nv50.drv fails to start once, Windows switches the colour depth to 16
colours, which the INF maps to vga.drv, and keeps that at every later
start, even when the cause is gone (2026-11-06, docs/hw/history.md).
Choosing High Color in Display Properties and restarting brings nv50.drv
back (or `nv50mode.reg`). BAREMETAL.md section 8 has the steps.

The INF is `drv16/nv50.inf`. `tools/vm/package.sh` (`make win98`) fills
`out/` (gitignored) with the INF, these scripts and the binaries from
`build/win98/`, the guest tools in `out/bench/`; `tools/vm/deploy.sh`
(`make deploy`) copies `out/` to the share and, with the VM off, onto the
transfer disk (D:\NV50, D:\BENCH, D:\DEVCOPY.BAT).
