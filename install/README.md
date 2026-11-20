# nv50-legacy 0.9.0: Windows 98 SE driver for the GeForce GTS 250

nv50-legacy is a display driver for Windows 98 SE and one graphics card,
the NVIDIA GeForce GTS 250. This version is a beta. In the kit this file
is `README.TXT`, the short way in. The other text files:

- `GUIDE.TXT`: the full guide (BIOS settings, every step of the install,
  the first start, the log, DOS boxes, what to do when the screen stays
  dark, the way back to the VGA driver, the files of the kit).
- `RELNOTES.TXT`: what this version does, the requirements in full, the
  known limits and issues, the tested games.
- `VERSION.TXT`: which build this is. `LICENSE.TXT`: the licence (MIT).

## What you need

- A GeForce GTS 250 (PCI ID 10DE:0615) as the PC's primary and only
  display adapter.
- Windows 98 Second Edition, DirectX 9.0c recommended, a CPU with SSE2.
- A backup of your Windows 98 disk, and a keyboard that works before
  Windows starts (for the F8 boot menu).

The details are in `RELNOTES.TXT` "Requirements"; the BIOS settings in
`GUIDE.TXT` section 2.

## Installing

1. Copy this folder to `C:\NVLEGACY`.
2. Right-click the desktop > Properties > Settings > Advanced... >
   Adapter > Change... > Next > "Display a list of all the drivers in a
   specific location..." > Next > Have Disk... > `C:\NVLEGACY` > OK.
3. Choose "NVIDIA GeForce GTS 250 (nv50-legacy)", Next, Finish.
4. Close the adapter page and Display Properties; then let Windows
   restart.
5. Pick your resolution and colours in Display Properties > Settings.
   The driver's own page is Settings > Advanced... > GeForce.

If anything on the way looks different, or the screen stays dark
afterwards: `GUIDE.TXT` sections 4 (every dialog) and 8 (the way out).

## Removing

Change the adapter back to "Standard PCI Graphics Adapter (VGA)" in the
same wizard, restart, then double-click `REMOVE.REG` (`GUIDE.TXT`
section 8).

## Reporting a problem

Use the project's issue tracker, good news included. Please send:

- the driver's log: run `C:\NVLEGACY\NVLOG.EXE` before you restart; it
  writes `C:\NVLOG.TXT` (`GUIDE.TXT` section 6 has more, also for hangs);
- the line in `VERSION.TXT`;
- your board, CPU, memory, the DirectX version, your screens and how
  they are connected;
- what you did and what you saw (a photo of the screen helps).

<!-- kit-end: baremetal.sh leaves this line and everything below out of README.TXT -->

## The files of install/ (for developers)

What this directory of the repository holds. The kit is made by
`baremetal.sh` (`make baremetal`; `docs/build.md` "`make baremetal`" lists what
goes in): this file down to the marker above as `README.TXT`,
`BAREMETAL.md` as `GUIDE.TXT`. The user-visible meaning of every file
is in `BAREMETAL.md` section 3; the switches behind the `.reg` files are
in `vxd/design.md` section 7.

| File | What |
| --- | --- |
| `README.md`, `BAREMETAL.md` | the kit's user documents; both name the version in their first lines (`tools/gen/check_version.py`) |
| `baremetal.sh` | makes `out/baremetal/NVLEGACY/` and `out/nv50-legacy-<version>.zip` from what `make win98` built |
| `install.bat` | copies the five driver binaries into `WINDOWS\SYSTEM` for an update after the first installation; from the DOS prompt, where the running driver does not hold the files |
| `devcopy.bat` | the development loop's `D:\DEVCOPY.BAT` (`docs/environment.md`) |
| `vgamode.reg`, `nv50mode.reg` (and `.bat`, through the real-mode REGEDIT) | the colour depth in `HKLM\Config\0001\Display\Settings`: 4 (Windows starts on the INF's `MODES\4\640,480` entry, vga.drv) or 32 at 640x480 (nv50.drv again); why Windows can be stuck on vga.drv: `docs/ddi/runtime.md` "A failed display start sends Windows to vga.drv for good" |
| `logcom1.reg`, `logauto.reg` | `LogTo` 7 (the whole log on COM1 as well) or 0 (automatic) |
| `minivdd0.reg`, `minivdd1.reg`, `dosflip0.reg`, `dosretr0.reg` | `MiniVDD` 0; the mini-VDD's four switches deleted (the defaults); `DosFlip` 0; `DosRetrace` 0 |
| `lfbwc0.reg`, `lfbwc1.reg` | `LfbWC` 0; the value deleted (the default) |
| `remove.reg` | deletes what the INF wrote outside the adapter's key and Windows keeps (the `OpenGLDrivers` value, the tab's CLSID) and the driver's settings key. Windows 98's REGEDIT takes its `;` comment lines and the `"NV50GL"=-` value deletion (checked 2026-11-18) |

The INF is `drv16/nv50.inf`; it registers the tab and the OpenGL driver.
On a system installed before the INF did, `regedit /s nv50cpl.reg`
(`tab32/README.md`) and `regedit /s nv50gl.reg` (`gl32/README.md`) do it
by hand. `tools/vm/package.sh` (`make win98`) fills `out/` (gitignored)
with the INF, these scripts, the binaries and the guest tools;
`tools/vm/deploy.sh` (`make deploy`) copies `out/` to the reference VM's
share and transfer disk.
