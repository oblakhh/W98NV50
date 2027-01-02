# install/: the kit and its files

Here you find what makes the kit a user installs on a real PC, and the
batch and registry files the kit carries. `baremetal.sh` builds it
(`make baremetal`, and `docs/build.md` "`make baremetal`" lists what goes
in): the root `README.md` down to its kit-end marker as `README.TXT`,
the root `INSTALL.md` as `INSTALL.TXT`, `GAMES.md`, `SETTINGS.md` and
`TROUBLESHOOTING.md` as `GAMES.TXT`, `SETTINGS.TXT` and `TROUBLE.TXT`,
`RELEASE-NOTES.md` as `RELNOTES.TXT`. What each file of the kit means
to a user is in `INSTALL.md` section 9. The switches behind the `.reg` files are in
`vxd/design.md` section 7.

| File | What |
| --- | --- |
| `baremetal.sh` | makes `out/baremetal/W98NV50/` and `out/W98NV50-<version>.zip` from what `make win98` built |
| `install.bat` | copies the five driver binaries into `WINDOWS\SYSTEM` for an update after the first installation, from the DOS prompt, where the running driver does not hold the files. COMMAND.COM in plain DOS copies nothing into a folder named with a backslash at its end |
| `devcopy.bat` | the development loop's `D:\DEVCOPY.BAT` (`docs/environment.md`) |
| `vgamode.reg`, `nv50mode.reg` (and `.bat`, through the real-mode REGEDIT) | the colour depth in `HKLM\Config\0001\Display\Settings`: 4 (Windows starts on the INF's `MODES\4\640,480` entry, vga.drv) or 32 at 640x480 (nv50.drv again). Why Windows can be stuck on vga.drv: `docs/ddi/runtime.md` section 12 "What switches Windows to vga.drv for good" |
| `logcom1.reg`, `logauto.reg` | `LogTo` 7 (the whole log on COM1 as well) or 0 (automatic) |
| `minivdd0.reg`, `minivdd1.reg`, `dosflip0.reg`, `dosretr0.reg` | `MiniVDD` 0, the mini-VDD's four switches deleted (the defaults), `DosFlip` 0, `DosRetrace` 0 |
| `lfbwc0.reg`, `lfbwc1.reg` | `LfbWC` 0, the value deleted (the default) |
| `remove.reg` | deletes what the INF wrote outside the adapter's key and Windows keeps (the `OpenGLDrivers` value, the tabs' CLSID) and the driver's settings key. Windows 98's REGEDIT takes its `;` comment lines and the `"NV50GL"=-` value deletion (checked 2026-11-18) |

The INF is `drv16/nv50.inf`. It registers the tabs and the OpenGL driver.
On a system installed before the INF did, `regedit /s nv50cpl.reg`
(`tab32/README.md`) and `regedit /s nv50gl.reg` (`gl32/README.md`) do it
by hand. `tools/vm/package.sh` (`make win98`) fills `out/` (gitignored)
with the INF, these scripts, the binaries and the guest tools.
`tools/vm/deploy.sh` (`make deploy`) copies `out/` to the reference VM's
share and transfer disk.
