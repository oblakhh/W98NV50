# install/

- `install.bat`: copies nv50.drv, nv50core.vxd, nv50hal.dll,
  nv50cpl.dll and nv50gl.dll into `WINDOWS\SYSTEM` (where
  `drv16/nv50.inf` installs them) for an update after the first
  installation; from the DOS prompt on a PC, where the running driver
  does not hold the files. The driver tab's registration comes from the
  INF; without it, `regedit /s nv50cpl.reg` (`tab32/`, next to the files
  in `out/`; `nv50cpl-remove.reg` undoes it; its `Class\Display\0002` is
  the VM's key). The OpenGL driver's registration (the `OpenGLDrivers`
  value) comes from the INF too; on a system installed before the INF
  had it, `regedit /s nv50gl.reg` (`gl32/`, in `out/`;
  `nv50gl-remove.reg` undoes it: OpenGL is the system's software
  renderer again).
- `devcopy.bat`: the dev loop's `D:\DEVCOPY.BAT` (docs/environment.md).
- `BAREMETAL.md`: installing on a real PC, for the owner (the kit, BIOS,
  the log, the way back to VGA). `baremetal.sh` (`make baremetal`) makes
  the kit it describes: `out/baremetal/NVLEGACY/` and
  `out/nvlegacy-baremetal.zip`, with the binaries, nvlog, nvset and the
  files below, text in CR LF.
- `vgamode.reg` / `nv50mode.reg` (and `.bat` for the DOS prompt, through
  the real-mode REGEDIT): the colour depth in
  `HKLM\Config\0001\Display\Settings` set to 4 (Windows starts on the
  INF's `MODES\4\640,480` entry, vga.drv) or to 32 at 640x480 (back on
  nv50.drv).
- `logcom1.reg` / `logauto.reg`: `LogTo` (api.h "log") 7, the whole log on
  COM1 as well, or 0, automatic.
- `remove.reg`: for after the switch back to the standard VGA driver
  (BAREMETAL.md section 8): deletes what the INF wrote outside the
  adapter's key and Windows keeps (the `OpenGLDrivers` value, the tab's
  CLSID) and the driver's settings key. Win98's REGEDIT takes its `;`
  comment lines and the `"NV50GL"=-` value deletion (checked 2026-11-18).

**Known issue: a failed display start leaves Windows on vga.drv.** When
nv50.drv fails to start once, Windows switches the colour depth to 16
colours, which the INF maps to vga.drv, and keeps that at every later
start, even when the cause is gone (seen 2026-11-06, docs/hw/STATUS.md).
Choosing High Color in Display Properties and restarting brings nv50.drv
back (or `nv50mode.reg`). BAREMETAL.md section 8 has the steps.

The INF is `drv16/nv50.inf`. `tools/vm/package.sh` (`make win98`) fills
`out/` (gitignored) with the INF, these scripts and the binaries from
`build/win98/`, the guest tools in `out/bench/`; `tools/vm/deploy.sh`
(`make deploy`) copies `out/` to the share and, with the VM off, onto the
transfer disk (D:\NV50, D:\BENCH, D:\DEVCOPY.BAT).
