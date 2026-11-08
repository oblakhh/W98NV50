# install/

- `install.bat`: copies nv50.drv, nv50core.vxd, nv50hal.dll and
  nv50cpl.dll into `WINDOWS\SYSTEM` (where `drv16/nv50.inf` installs
  them) for an update after the first installation. The driver tab's
  registration comes from the INF; without it, `regedit /s nv50cpl.reg`
  (`tab32/`, next to the files in `out/`; `nv50cpl-remove.reg` undoes it).
- `devcopy.bat`: the dev loop's `D:\DEVCOPY.BAT` (docs/SETUP.md).

The INF is `drv16/nv50.inf`. `tools/vm/package.sh` (`make win98`) fills
`out/` (gitignored) with the INF, these scripts and the binaries from
`build/win98/`, the guest tools in `out/bench/`; `tools/vm/deploy.sh`
(`make deploy`) copies `out/` to the share and, with the VM off, onto the
transfer disk (D:\NV50, D:\BENCH, D:\DEVCOPY.BAT).
