# install/

- `install.bat`: copies nv50.drv, nv50core.vxd and nv50hal.dll into
  `WINDOWS\SYSTEM` (where `drv16/nv50.inf` installs them) for an update
  after the first installation.
- `devcopy.bat`: the dev loop's `D:\DEVCOPY.BAT` (docs/SETUP.md).

The INF is `drv16/nv50.inf`. `tools/vm/package.sh` (`make win98`) fills
`out/` (gitignored) with the INF, these scripts and the binaries from
`build/win98/`, the guest tools in `out/bench/`; `tools/vm/deploy.sh`
(`make deploy`) copies `out/` to the share and, with the VM off, onto the
transfer disk (D:\NV50, D:\BENCH, D:\DEVCOPY.BAT).
