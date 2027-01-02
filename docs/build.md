# Building W98NV50

Here is how you build W98NV50 from source on Linux: what you need,
what each make target builds and from what, where the version lives,
how the kit is put together, the build container, CI and the releases
on GitHub, the generated files, and the cross-checks against reference
sources with their pins. The evidence behind the Open Watcom and MinGW
facts used here is in [toolchain.md](toolchain.md), how you set up the
host and the VM in [environment.md](environment.md), the tests in
[testing.md](testing.md) and the tools in [tools.md](tools.md).
A rule cited by number is one of
[CONTRIBUTING.md](../CONTRIBUTING.md) "What the code relies on", where
each has its reason.

The repository builds in two halves from one top-level `Makefile`:

- **The Linux side** (`make`): the portable GPU core, the shader
  compiler and the OpenGL driver's portable part as host libraries, the
  bring-up tool `nv50tool`, the card-side runners `shader-gpu` and
  `gl-gpu` and every unit test. It needs GCC only: nothing here needs
  the card, Open Watcom, MinGW or `ref/`.
- **The Windows 98 side** (`make win98`): `nv50core.vxd` and `nv50.drv`
  with Open Watcom 2, `nv50hal.dll`, `nv50cpl.dll` and `nv50gl.dll` with
  MinGW-w64 (i686), and the guest test programs, gathered into
  `install/out/`.

The cross-checks against reference sources (`gen-check`,
`shader-hw-check`, `ddi-check`, `drv16-check`, `dxtc-check`) need the pinned clones in
`ref/` and, for some, a build of envytools. A normal build needs
nothing from `ref/`, since the generated files are committed (rule 4).

## Requirements

| What | For | Where it comes from |
| --- | --- | --- |
| `gcc`, `make`, `ar`, `python3` | everything on Linux | distribution (`build-essential`, `python3`) |
| `python3-pil` | `tools/capture/capwatch.py`, `tools/vm/run3dm.sh`, `tools/gen/dxtc_corpus.py` | distribution |
| Open Watcom 2 (`wcc`, `wcc386`, `wasm`, `wlink`, `wlib`, `wrc`, `wcl`) | `vxd/`, `drv16/`, the Win16 test programs, `make watcom-check`, `make drv16-check` | the `ow-snapshot.tar.xz` of an open-watcom-v2 GitHub release, unpacked into `/opt/watcom` (environment.md). The build image pins a dated one ("The build container") |
| `i686-w64-mingw32-gcc` (win32 thread model) | `hal32/`, `tab32/`, `tools/win98`, `make mingw-check`, `make ddi-check` | Ubuntu package `gcc-mingw-w64-i686-win32` |
| `i686-w64-mingw32-windres` | `tab32/` (the tab's dialog resource), the version resources of `hal32/`, `tab32/` and `gl32/` | same package family (binutils-mingw-w64) |
| `mtools` | `make deploy` (transfer disk), `tools/vm/*` | distribution |
| `zip` (optional) | `make baremetal` (falls back to Python's `zipfile`) | distribution |
| `ref/` clones, envytools build | the cross-checks only | `tools/gen/fetch-refs.sh`, then CMake (below) |

Use the `-win32` variant of the MinGW compiler: `i686-w64-mingw32-gcc
--version | head -1` ends in `-win32`. The `-posix` variant links
winpthreads, whose imports this project has not audited. You switch with
`update-alternatives --config i686-w64-mingw32-gcc`. `make mingw-check`
fails on any import Windows 98 SE lacks, which is how a changed default
CRT (`ucrtbase`, `api-ms-win-crt-*`, `libwinpthread` imports) would show
up. The remedy then is to pin the CRT in `tools/win98/Makefile`
(toolchain.md "MinGW DLL recipe and import findings").

### Toolchain versions measured

The versions every toolchain fact was measured with (the build
container's and the reference host's), and the check results on both,
are in [toolchain.md](toolchain.md) "Versions".

GCC 15 defaults to C23. The Makefile pins `-std=c99` and the context
program harness `-std=gnu11`, so the project does not depend on the
default. If envytools fails to build as C23 (`bool`, old-style
prototypes), configure it with `-DCMAKE_C_FLAGS=-std=gnu17`.

## The Linux side: `make`

`make` (target `all`) builds into `build/`:

| Output | What | Built from |
| --- | --- | --- |
| `build/libnv50core.a` | the GPU core with the VFIO OS layer: what `nv50tool` and `shader-gpu` link | `core/*.c`, `core/bios/*.c`, `core/disp/*.c`, `core/os/linux_vfio.c` |
| `build/libnv50core_mmio.a` | the same core sources built with `-DNV50_OS_MMIO_FUNCS=1` (register access through extern functions, `core/os/os.h`), no OS layer | the core sources, into `build/mmio/` |
| `build/libnv50core_sim.a` | the MMIO-function core plus `core/os/sim_os.c`, the OS layer over the simgpu device model. Built only when `tools/simgpu/simgpu.h` exists | `build/mmio/` objects + `sim_os.o` |
| `build/libshader.a` | the shader compiler: IR, sm1 front end, NV50 back end, CPU interpreter | `shader/ir`, `shader/frontend`, `shader/backend/nv50`, `shader/interp` |
| `build/libsimgpu.a` | simgpu, a software model of the G92 for hardware-free tests (`tools/simgpu/README.md`) | `tools/simgpu/*.c` |
| `build/pushbuf/*.o` | pushbuffer writer and NV50 method helpers | `pushbuf/*.c` |
| `build/libgl.a` | the OpenGL driver's portable part (`gl/design.md`), built by GCC here and by MinGW in `nv50gl.dll`, not by Open Watcom | `gl/*.c`, `gl/gen/gl_entries.c` (generated: `make gen-gl`) |
| `build/nv50tool` | the Linux bring-up and card-test tool over VFIO (testing.md) | `tools/linux/*.c` + core + shader + pushbuf |
| `build/shader-gpu` | the shader tests on the card, run by `make hw-test` | `shader/tests/gpu/*.c`, `tools/linux/bringup.c`, `tools/gen/d3dasm.c`, the NV50 ISA simulator, `-lm` |
| `build/gl-gpu` | gl/ and its scenes on the card, run by `make hw-test` | `tools/linux/gl-gpu/*.c`, `gl/tests/scenes*.c`, `tools/linux/bringup.c`, libgl, core, shader, pushbuf |
| `build/gl-ref` | the same scenes on the host's Mesa, run by `make gl-ref-check` (testing.md 2.7) | `tools/linux/gl-ref/*.c`, `gl/tests/scenes*.c`, `core/msaa.c`, with libEGL opened at run time |
| `build/core/tests/test_*` | core unit tests: the MMIO-function core over the fake OS layer `core/tests/fake_os.c` | `core/tests/test_*.c` |
| `build/core/tests/sim/test_sim_*` | integration tests: the core over simgpu, running `nv50tool`'s bring-up and stress code | `core/tests/sim/*.c`, `tools/linux/bringup.c`, `stress.c` |
| `build/shader/tests/test_*` | compiler tests, linked with the test assembler `tools/gen/d3dasm.c` and the ISA simulator | `shader/tests/test_*.c` |
| `build/pushbuf/tests/test_*` | pushbuffer tests | `pushbuf/tests/test_*.c` |
| `build/hal32/tests/test_*` | the HAL's portable pieces (`hal32/d3d/*.h` without Windows types) on Linux | `hal32/tests/test_*.c` |
| `build/gl/tests/test_gl_*` | gl/'s host tests over a fake channel that decodes the pushbuffer and carries out clears and 2D blits | `gl/tests/test_gl_*.c`, `fake.c`, `scenes*.c`, libgl, libshader (the interpreter) |
| `build/tools/simgpu/tests/test_*` | the device model's own tests | `tools/simgpu/tests/test_*.c` |

So the core exists in three variants: the VFIO build for the card, the
MMIO-function build for the unit tests (fake registers) and the same
objects over simgpu for the integration tests. The fourth build of the
same sources is the VxD's (Open Watcom, below).

**Compiler and flags.** `CC ?= gcc`, `AR ?= ar`, `PYTHON ?= python3`.

    CFLAGS ?= -O2 -g
    CFLAGS += -std=c99 -Wall -Wextra -Wpedantic -Wno-unused-parameter \
              -Wstrict-prototypes -Wmissing-prototypes -Wvla \
              -D_GNU_SOURCE -DNV50_HOST_LINUX=1
    INC     = -Icore/include -Icore -Ipushbuf -Ishader/include -Ishader

`-std=c99` and the warning set keep the portable directories honest about
the Open Watcom subset. GCC with these flags still misses several things
Watcom rejects or warns about, and `make watcom-check` catches those
(toolchain.md "Warnings are errors for core/ and pushbuf/"). Every object
is built with `-MMD -MP`, and the Makefile includes the dependency files,
so header changes rebuild what uses them. Every makefile and build
script runs Python with `-I` (isolated mode).

`NV50_HOST_LINUX` is the only host macro portable code may test besides
`__WATCOMC__`, `__386__` and `__MINGW32__` (toolchain.md).

## The Windows 98 side: `make win98`

`make win98` runs, in this order: `make -C vxd`, `make -C drv16`,
`make -C hal32`, `make -C tab32`, `make -C gl32`, `make -C tools/win98`, then
`tools/vm/package.sh`. Every component writes to `build/win98/<name>/`.

| Component | Output | Compiler and recipe | Post-link steps (each a build failure when it fails) |
| --- | --- | --- | --- |
| `vxd/` | `build/win98/vxd/nv50core.vxd` | GNU make driving `wcc386` with the flags `watcom_check.py` proves the core with (`-q -wx -we -wcd=303 -fr -s -zl -zls -mf -fpi87 -ei -6s -fp6 -oeatxhn -d0 -zastd=c99 -bt=vxd`). `wlink system win_vxd dynamic`, `option nodefaultlibs`, every segment `PRELOAD NONDISCARDABLE`, the DDB exported as ordinal 1, `clib3s.lib` for the 64-bit helpers only | `tools/gen/w9xfix.py vxd` (LE objects executable, relocation base 0), in place of vmdisp9x's `fixlink -vxd32` |
| `drv16/` | `build/win98/drv16/nv50.drv` | `wcc` 16-bit, small model (`-q -wx -we -wcd=303 -fr -s -zu -zls -6 -fp6 -zW -bt=windows -ms`), `wasm` for two assembler files, `wrc` resources, `wlink system windows dll` | `wrc` binds the resources, `w9xfix.py expver 4.0` (what `fixlink -40` did), `check_ne.py check --min-expver 4.0` (the dangling-fixup trap, toolchain.md "16-bit NE fixups") |
| `hal32/` | `build/win98/hal32/nv50hal.dll` | `i686-w64-mingw32-gcc -O2 -march=pentium4 -msse2 -mfpmath=sse -mtune=generic -std=gnu99`, `-shared -nostartfiles -nodefaultlibs -static-libgcc`, entry `_DllMain@12`, image base `0xB0100000` (the shared arena) | `w9xfix.py shared` and `check-shared` (every section shared), `check_imports.py check` against the Win98 SE export lists with `--only-dlls` (kernel32, user32, advapi32: DLLs at one address in every process) |
| `tab32/` | `build/win98/tab32/nv50cpl.dll` (the pages Output, Games and GeForce) | MinGW, `-march=i686 -mno-sse -mfpmath=387 -std=c99`, the same DLL recipe | `check_imports.py check` against the export lists |
| `gl32/` | `build/win98/gl32/nv50gl.dll` (the OpenGL ICD) with `nv50gl.map` | MinGW with the HAL's compiler flags (`-march=pentium4 -msse2 -mfpmath=sse`), `gl32/*.c`, `gl/*.c`, `gl/gen/*.c`, `hal32/crt.c`, `pushbuf/`, the shader compiler. `-shared -nostartfiles -nodefaultlibs -static-libgcc`, entry `_DllMain@12`, image base `0x6A000000`, an ordinary DLL (relocations kept, nothing shared). `libk32ord.a` from `hal32/k32ord.def` | `check_imports.py check` against the export lists |
| `tools/win98/` | `build/win98/<tool>/<tool>.exe` | MinGW for the 32-bit tools (CRT-free, own entry points), Open Watcom `wcl` for the Win16 ones | `check_imports.py` per 32-bit binary, `check_ne.py` per Win16 one |

`tools/win98`'s `all` builds the guest programs of
`tools/win98/README.md` (the remote-control agent and its input VxD
are RCAGENT's, from its own repository: environment.md 5.17). Built only on request:
`hellodll` (the toolchain probe `make mingw-check` builds), `hello-test`
(the loader and the three probe DLL variants) and `vbetest`
(`make -C tools/win98 <name>`). `d3d8test`'s shader tokens are assembled
at build time from `d3d8test/shaders.asm` by `tools/gen/d3dasm.c` built
for the host (`HOSTCC ?= cc`), because Windows 98 has no d3dx8 assembler.

**Environment.** Every Watcom makefile sets `WATCOM ?= /opt/watcom` and
runs each tool with `WATCOM`, `PATH=$WATCOM/binl64:$PATH` and `INCLUDE`
set for that command, so `make win98` works with Watcom at `/opt/watcom`
and nothing exported. For another location pass `WATCOM=...`. Running
Watcom by hand needs all three:

    export WATCOM=/opt/watcom PATH=/opt/watcom/binl64:$PATH INCLUDE=/opt/watcom/h

`INCLUDE` is not optional: vmdisp9x's `dbgprint.c` is compiled without
`-I` and fails with "Unable to open 'stdint.h'" without it. The 16-bit
builds add `$WATCOM/h/win`. MinGW only needs `i686-w64-mingw32-gcc` on
`PATH`.

**Debug and release.** `drv16/Makefile` has `DEBUG ?= 1`: the default
build compiles `dbgprint.c` with `-DDBGPRINT`, the log path nv50.drv uses
(port 0xE9 in the VM, the VxD's log ring on a PC, as the registry value
`LogTo` says, environment.md 5.9). `make win98 DEBUG=0` leaves it out.

**Rebuilds after an ABI change.** The HAL and every guest tool depend on
`core/include/nv50core/*.h` in their makefiles, so a change of `api.h`
rebuilds them. Without that dependency a stale binary is the result: a
`ddtest` whose SCANOUT_STATUS the VxD refused (2026-11-02), an API 5
`nv50hal.dll` that failed every HAL device in the VM (2026-11-08). A
component that talks to the VxD and is not rebuilt with a new
`NV50CORE_API_VERSION` fails its `GET_INFO` check (rule 3).

**What `package.sh` gathers** into `install/out/` (gitignored, recreated
on every run):

| Path | Contents |
| --- | --- |
| `install/out/` | `nv50.inf` (from `drv16/`), `nv50.drv`, `nv50core.vxd`, `nv50hal.dll`, `nv50cpl.dll`, `nv50cpl.reg`, `nv50cpl-remove.reg` (from `tab32/`), `nv50gl.dll`, `nv50gl.reg`, `nv50gl-remove.reg` (from `gl32/`: the `OpenGLDrivers` value for a system installed before the INF wrote it), `install.bat`, `devcopy.bat` |
| `install/out/bench/` | every `build/win98/*/*.exe`. From the rcagent repository's build, when there is one (`$RCAGENT_DIR/build/`, default `../rcagent` next to this repository): `rcagent.exe`, its `.reg` files and `rcinput.vxd` (the agent's input VxD, not part of the driver). Without that build `package.sh` says so and the VM's `D:\BENCH` keeps the copies it has |

`package.sh` stops with "missing: ... (not built yet)" when one of the
five driver binaries is absent.

## The version

**The name.** The project's name is **W98NV50**, in capitals for users
and inside ([decision log](history.md#2026-12-08-capitals)): the
registry key `HKLM\Software\W98NV50\nv50`, the tab's
`PropertySheetHandlers\W98NV50` key, the kit's folder `W98NV50`
(`C:\W98NV50`) and its zip, the `W98NV50_*` macros. Paths and
identifiers keep lower case: the repository's folder `w98nv50`, the
host's group, service and helper names (`w98nv50-gpu-bind`,
`w98nv50-capd`), the test programs' event names and the markers that
programs match (the MMIO trace header, the mmiotrace marks, the VBE
image's videoinfo lines). The file names keep `nv50` (`nv50core.vxd`,
`nv50.drv`, `nv50hal.dll`, `nv50cpl.dll`, `nv50gl.dll`, `nv50.inf`), and
the VxD's device name is `NV50CORE`. The name is `W98NV50_NAME_STR` in
`core/include/nv50core/version.h`. What users see takes it from there
(the About box, `GL_VENDOR`, `GL_RENDERER`, `GL_VERSION`, nvlog's
header, `VERSION.TXT`, the zip's name) or spells it as a copy that
`check_version.py` checks (the INF's `Provider`, hence its manufacturer,
disk and model names, the product names of the version resources, the
top of the user documents). `LICENSE` names "the W98NV50
contributors".

The release version is kept in one
place, `core/include/nv50core/version.h`: `W98NV50_VERSION_MAJOR`,
`_MINOR`, `_PATCH`, `_BUILD`, the string `W98NV50_VERSION_STR` and the
comma form `W98NV50_VERSION_RC` for resource files. The header holds
only `#define`s, so the C compilers and both resource compilers take it.
Derived from it at build time:

| Where | What shows it |
| --- | --- |
| `nv50core.vxd` | its first log line (`nv50core.vxd x.y.z: static, api ...`) and the DDB's device version (major and minor, `vxd/vxd.h`) |
| `nv50.drv` | its version resource (`drv16/version.h`, `res/display.rcv`, FILEVERSION x.y.z.0) and `DriverInit`'s first log line |
| `nv50hal.dll`, `nv50gl.dll`, `nv50cpl.dll` | a version resource each, built by windres (`hal32/version.rc`, included by `hal32/nv50hal.rc`, `gl32/nv50gl.rc` and `tab32/nv50cpl.rc`), and their first log lines (the HAL's `DLL attach`, the ICD's `loaded at`, the tabs' `loaded in`) |
| games | `nv50hal.dll`'s FILEVERSION is 10+x.y.z.0 (`hal32/nv50hal.rc`): Direct3D and DirectDraw report it as the driver's version, and games compare it with NVIDIA's (4.x to 6.x) |
| the GeForce tab | About's first line (`W98NV50 x.y.z`) |
| `nv50gl.dll` | `GL_VERSION` (`1.4.0 W98NV50 x.y.z`, `gl/caps.c`), with `GL_VENDOR` (`W98NV50`) and `GL_RENDERER` (`W98NV50 GeForce GTS 250 (NV92)`, on the 8800 GT `W98NV50 GeForce 8800 GT (NV92)`), which games print in their console |
| `nvlog.exe` | the header line of `NVLOG.TXT` (`nvlog: W98NV50 driver log, read ... by nvlog x.y.z`) |
| the kit | `VERSION.TXT`'s first line (`W98NV50 x.y.z, built ...`) and the zip's name (`install/baremetal.sh` reads both strings from the header) |

Kept as copies, because they cannot include a header, and checked
against it by `tools/gen/check_version.py` in `make test`: the INF's
`DriverVer` (`drv16/nv50.inf`, date and four numbers) and `Provider`
string, the product names in `drv16/res/display.rcv` and
`hal32/version.rc`, the version near the top of `RELEASE-NOTES.md`,
the name near the top of `README.md`, `INSTALL.md` and
`RELEASE-NOTES.md`, and every PCI ID of the INF in the README's
"Supported cards" table. A release changes the header, the INF line
and the release notes together. No other document names the current
release.

The version is for people. The binaries check each other with
`NV50CORE_API_VERSION` (api.h, rule 3). `GET_INFO` carries no release
version. The driver's tabs come up only when the VxD's API is the one
they were built for. With `SOURCE_DATE_EPOCH` set, the MinGW DLLs are
byte-identical across rebuilds (checked 2026-11-18). Without it, the
PE header's time stamp differs. Their version resources carry no time
stamp. nv50.drv's does, the time wrc compiled it, so a rebuild of
nv50.drv differs in four bytes ([toolchain.md](toolchain.md) "16-bit
version resources").

## `make deploy`

`make win98`, then `tools/vm/deploy.sh`:

- copies `install/out/*` to `$DEPLOY/nv50` (vm.conf: `tools/vm/deploy/`,
  gitignored), which QEMU exports to the guest as `\\10.0.2.4\qemu\nv50`
  when Samba is installed (the guest side of that share is not set up,
  environment.md 5.17).
- when no QEMU runs on the VM's disk (`pgrep -f "file=$DISK"`), also
  writes the transfer disk with mtools: the driver files into `D:\NV50`,
  `install/out/bench/*` into `D:\BENCH`, `devcopy.bat` as
  `D:\DEVCOPY.BAT`, every name upper-cased (`MTOOLS_SKIP_CHECK=1`).

With the VM running, only the share is written: a running Windows keeps
D:'s directory cached and does not see files added from the host
(environment.md 5.2, "Transfer disk rules"). The dev loop that installs the files at the next guest boot is
in environment.md 5.10.

## `make baremetal`

`make win98`, then `install/baremetal.sh`: the release kit, for a real PC
(the root `README.md` is its entry point, `INSTALL.md` the full
guide):

- `install/out/baremetal/W98NV50/`, a folder with 8.3 names: `NV50.DRV`,
  `NV50CORE.VXD`, `NV50HAL.DLL`, `NV50CPL.DLL`, `NV50GL.DLL`, `NVLOG.EXE`,
  `NVSET.EXE`. `BENCH\` with `DDTEST`, `D3DTEST`, `D3D8TEST`, `GLTEST`,
  `GDIBENCH`, `DISPROBE` (dispprobe in 8.3), `XMMTEST`, `GLPROBE`, `REGPEEK` (`.EXE`) and
  the DOS tools `PCIDUMP`, `VGATEST`, `LFBTEST`, `VBEPACE` (`.EXE`, with
  `DOS32A.TXT`, see `tools/dos/README.md`). `CARDINFO\` with the
  card-information program `NV50INFO.EXE` (`tools/dos/nv50info`), its
  `README.TXT` for the card's owner (`install/cardinfo.txt`),
  `DOS32A.TXT`, `LICENSE.TXT` and `NOUVEAU.TXT`. `TRY\` with
  `NV50TRY.INF`, the second INF for the G92 cards the driver is not
  confirmed on (INSTALL.md section 10): `tools/gen/tryinf.py` writes it
  from `drv16/nv50.inf` and the boards of `core/board.c` at every kit
  build, and `tools/gen/check_version.py` (`make test`) keeps the two
  in step. The text files
  `NV50.INF`, `INSTALL.BAT`, `VGAMODE.REG`/`.BAT`, `NV50MODE.REG`/`.BAT`,
  `LOGCOM1.REG`, `LOGAUTO.REG`, `MINIVDD0.REG`, `MINIVDD1.REG`,
  `DOSFLIP0.REG`, `DOSRETR0.REG`, `LFBWC0.REG`, `LFBWC1.REG`, `REMOVE.REG`, `README.TXT`
  (the root README.md down to its kit-end marker), `INSTALL.TXT` (INSTALL.md), `GAMES.TXT`, `SETTINGS.TXT` and `TROUBLE.TXT`
  (GAMES.md, SETTINGS.md, TROUBLESHOOTING.md), `RELNOTES.TXT`
  (RELEASE-NOTES.md), `LICENSE.TXT` (LICENSE), `VMDISP9X.TXT` and
  `BOXV9X.TXT` (drv16/LICENSE.vmdisp9x and drv16/LICENSE.boxv9x, the MIT
  notices of the code `NV50.DRV` takes from vmdisp9x and boxv9x), `NOUVEAU.TXT`
  (core/LICENSE.nouveau, the notices of the nouveau code in `NV50CORE.VXD`) with CR LF line ends, and
  `VERSION.TXT` (the release version, build time, `git rev-parse --short
  HEAD`, "with uncommitted changes" when the tree is dirty).
  The script refuses a kit with a path that is not 8.3 in capitals, or
  an `.INF`, `.REG` or `.BAT` file with a byte outside ASCII.
- `install/out/W98NV50-<version>.zip` (the
  name and the version from `core/include/nv50core/version.h`), the same folder (`zip`,
  else `python3 -m zipfile`).
- `install/out/NV50INFO-<version>.zip`, the folder `CARDINFO` alone, for
  the owner of a card the driver does not support yet.

Left out on purpose: `nvinfo` (it loads a second copy of the VxD from its
own folder), the VM-only test tools, `nv50cpl.reg` (its
`Class\Display\0002` is the VM's key, and the INF registers the tab on
any machine), and the remote-control agent `RCAGENT.EXE`, its input VxD
`RCINPUT.VXD` and their check `INPTEST.EXE` (inputtest): the agent is
not part of the driver and lives in its own repository.

## `make clean`

Removes `build/` and `install/out/` and runs `clean` in `vxd`, `drv16`,
`hal32`, `gl32` and `tab32` (errors ignored). The guest tools live under
`build/win98/` and go with `build/`.

## The build container

`docker/Dockerfile` is an image with every tool `make`, `make test`,
`make win98` and `make baremetal` need, so you can build the kit on any
x86-64 Linux machine with Docker, without installing Open Watcom or
MinGW. How you build and run it is in
[docker/README.md](../docker/README.md). It holds:

- make, gcc, libc6-dev, python3, git and zip from Ubuntu 26.04, the
  reference host's release,
- MinGW-w64 for i686 in its win32 thread variant
  (`gcc-mingw-w64-i686-win32`, `binutils-mingw-w64-i686`,
  `mingw-w64-i686-dev`) at the package versions the reference host has,
- Open Watcom 2 in `/opt/watcom` (`WATCOM` set) from the
  `ow-snapshot.tar.xz` of a dated release of open-watcom-v2 on GitHub,
  with DOS/32A in its `binw/`.

Three things are pinned, each in the Dockerfile: the base image by its
digest, the MinGW-w64 packages by their versions, and the Open Watcom
archive by its release tag (`OW_TAG`) and its sha256 (`OW_SHA256`,
GitHub's published digest of the asset, which the build checks). The
MinGW versions are those of Ubuntu 26.04's release pocket, which does
not change for the life of the release. The other packages are what
the archive serves when the image is built. To move a pin, change the
tag and its digest (or the package version) together, rebuild the
image, run `make test` and compare the kit with the last one. The
Dockerfile stops when `i686-w64-mingw32-gcc` is not the win32 thread
variant or `windres` is missing.

Nothing needs `ref/`, the card or the network once the image is built,
and the cross-checks that need `ref/` (`gen-check`, `shader-hw-check`,
`ddi-check`, `drv16-check`, `dxtc-check`) stay out of the container's
runs. `make test` in the container runs with Open Watcom and MinGW, so
`watcom-check` and `mingw-check` run in full, and prints `srccheck:
SKIP` (no `ref/linux`). The image has no `mtools`, so `make deploy` is
for the reference host only.

The versions of the image's compilers, and how its kit compares with
the reference host's, are in [toolchain.md](toolchain.md) "Versions".

## Continuous integration

[CONTRIBUTING.md](../CONTRIBUTING.md) "How code gets in" explains the
branches. These workflows in `.github/workflows/` serve them:

| Workflow | Runs on | Does |
| --- | --- | --- |
| `ci.yaml` | a push to a `feature/` or `fix/` branch, a pull request to `devel` or `main`, and by hand | the build |
| `target.yaml` | every pull request | refuses one to `main` that does not come from `devel` or `hotfix/` |
| `snapshot.yaml` | a push to `devel` | the build, then the snapshot |
| `release.yaml` | a merge into `main` | the build, then the release |
| `build.yaml` | called by the others | the one build they share |

A push to another branch starts nothing. To build one anyway, use "Run
workflow" of `CI` on the Actions page. A pull request from a `feature/` or
`fix/` branch of this repository is not built a second time: the check
belongs to the commit, and the push has built it. For the same reason
`devel` takes a branch's commits as they are once the last one is green,
and a rebase needs a new build.

The build runs `make`, `make test` and `make baremetal` (which runs
`make win98` first) in the build container, as the runner's user. The
image's layers are in the GitHub Actions cache, so it is built anew only
when the Dockerfile changes. `SOURCE_DATE_EPOCH` is the commit's time,
which the MinGW DLLs carry as their PE time stamp. The artifact
`w98nv50-kit` (Actions > the run > Artifacts) has the kit
`W98NV50-<version>.zip`, `NV50INFO-<version>.zip` and `SHA256SUMS`. A
newer push to a branch or pull request cancels its older run.

The workflows need no secrets. The publishing jobs ask for `contents:
write` for the run's own `GITHUB_TOKEN`. A pull request from a fork gets
a token that can only read.

### Snapshots

Each push to `devel`, a merge included, replaces the kit of the one
pre-release
[`snapshot`](https://github.com/oblakhh/W98NV50/releases/tag/snapshot).
Before the kit is built, `.github/stamp.sh snapshot` gives it the
version `X.Y.Z-snapshot-YYYYMMDD-HHMM`: `X.Y.Z` is the next release, the
time that of the commit. The GeForce tab, the log and `VERSION.TXT` show
it, so a report names the build it is about. The release's text is the
next version's section of `RELEASE-NOTES.md`.

### Repository settings

GitHub keeps these outside the repository (Settings > Rules and
General):

- The default branch is `main`.
- A ruleset for `main`: a pull request is required, with no approvals
  (nobody can approve their own), the checks `build / kit` and `target`
  must pass, no force push, no deletion.
- A ruleset for `devel`: the check `build / kit` must pass, linear
  history, no force push, no deletion. It requires no pull request and
  nobody bypasses it.
- Merge methods: merge commits, squash and rebase are on. The ruleset for
  `main` allows merge commits only, the linear history of `devel` the
  other two.
- "Automatically delete head branches" is on. The ruleset keeps `devel`
  from being deleted after a release.

## Releases

The version on `devel` is always the next release's. Its section in
`RELEASE-NOTES.md`, `## W98NV50 X.Y.Z` without a date, collects a line
from every change that users notice.

**To release:**

1. Bring `devel` to rest: what is not ready waits in its branch.
2. If the version or the notes need a last change, bring it to
   `devel`. A card new in this release has its row in the README's
   "Supported cards" table, with the version under "Since".
3. Test that state of `devel`, with the snapshot or a build of your own:
   the suites of [testing.md](testing.md) in the VM and on the test PC,
   `make hw-test`, and games. Note the games in `GAMES.md`.
4. Open a pull request from `devel` to `main`, titled "W98NV50 X.Y.Z". Say
   in it what was tested on which card.
5. Merge it with a **merge commit**. A squash would make the two
   branches differ for good.
6. `release.yaml` builds the kit, sets the tag `vX.Y.Z` and publishes the
   release with the section of the notes as its text. The date in the
   INF's `DriverVer` and in the kit's `RELNOTES.TXT` is the day of the
   merge (`.github/stamp.sh release`).
7. Start the next version on `devel`:

       git fetch --tags
       tools/setversion.py --minor     # or --bugfix, --major, or X.Y.Z

   It sets the numbers in `core/include/nv50core/version.h` and in the
   INF's `DriverVer`, puts a new section on top of `RELEASE-NOTES.md` and
   the date behind the old one's heading. It commits nothing. The same
   command raises a version that is not released yet and renames its
   section, but it refuses one that is not higher. `--dry-run` shows
   what it would do.

`release.yaml` stops before the build when the version is released
already, when the version's places do not agree
(`tools/gen/check_version.py`, "The version" above) or when the notes
have no section for it. The tag comes last, so a failed build leaves
none: run it again from the Actions page. A second run for the same
commit replaces the files and leaves the text as it is.

**An urgent fix** for the released driver, when `devel` cannot be released:

1. Start `hotfix/<topic>` from `main`. It holds the fix, its test, the
   next patch number (`tools/setversion.py --bugfix`) and its section in
   the notes.
2. Test it on a card, open a pull request to `main` and merge it with a
   merge commit. That publishes it.
3. Bring it into `devel` at once: start `fix/merge-<version>` from `devel`,
   merge `main` into it, keep `devel`'s version numbers and both sections
   of the notes. Push the branch, and when it is green, push it to
   `devel`. This is the one merge commit there: take "Require linear
   history" out of the ruleset for that push and put it back. Copying
   the fix instead would make the version conflict at the next release.

## Generators and committed generated files

Generated files are committed together with their generator and its input
snapshot, and the build does not regenerate them by itself (rule 4). `make
test` regenerates into `build/` and fails when the committed copy is
stale.

| Generated | Generator and input | Regenerate | Staleness check |
| --- | --- | --- | --- |
| `core/hw/nv50_defs.h`, `nv50_regs.h`, `nv50_2d.h`, `nv50_3d.h`, `nv50_m2mf.h` | `core/hw/gen/gen_regs.py` over the committed rnndb snapshot `core/hw/gen/rnndb/` (envytools f102b82, refreshing it is a deliberate step, `core/hw/gen/rnndb/SNAPSHOT`) | `make gen` | `make test` (`gen-stale`: generator unit tests, then a diff against a fresh generation) |
| `core/tests/ctxprog/`: `gr_ctxprog_nv92_tpc8.c`, `.h`, `gr_ctxprog_nv92_tpc7.c`, `.h` (nouveau's NV92 PGRAPH context programs, the tests' reference), `gr_ctxprog.h` (what they share), `digests.txt` (the golden digests) | `tools/gen/extract-ctxprog.sh`: nouveau's `ctxnv50.c`, copied verbatim into `tools/gen/ctxprog/nouveau/` (`SOURCE` records the commit and SHA-256), run by a host harness with the parameter sets in the script: `tpc8` (chipset 0x92, units 0x030f00ff, GDDR3: the GTS 250's) and `tpc7` (units 0x030f007f: the 8800 GT's), and with the digests' inputs in the script | `make gen-ctxprog` (part of `make gen`) | `make test` (`extract-ctxprog.sh --check`, byte for byte) |
| `gl/gen/gl_entries.c`, `gl/gen/gl_entries.h` (the GL 1.1 entry table and the extension entries) | `tools/gen/gldispatch.py gen` over the committed `gl/gen/gl11.in`, `gl_impl.in` and `glext.in` | `make gen-gl` | `make test` (`gen-stale`: a diff against a fresh generation) |
| `docs/hw/ctxprog-nv92-tpc8.txt`, `docs/hw/ctxprog-nv92-tpc7.txt` (disassemblies) | the same script, when envydis is built | `make gen-ctxprog`, or `extract-ctxprog.sh --disasm` | none |
| `core/tests/traces/*.trace`, `core/tests/traces/nv92-tpc7/*.trace` (golden MMIO traces of the core's register sequences, the second set with the 8800 GT's BOOT0 and unit mask) | `core/tests/test_trace` + `tools/gen/mmt2trace.py update` | `make gen-traces`, then review the diff line by line: every changed line is a changed register sequence | `make test` (`mmt2trace.py check`) |
| `shader/tests/nv50/*.lst` (key listings of the back end) | `make shader-hw-check UPDATE=1` (envydis) | as said, then review the diff | `make shader-hw-check` |
| `core/tests/bios/synthetic-scripts.txt` (nvbios's init-script listing of `test_bios`'s synthetic ROM) | `tools/gen/nvbios_fixture.py` over `nvbios -p scripts` of the ROM `core/tests/test_bios.c` builds (`NV50_TEST_WRITE_ROM`) | `make gen-bios` (needs `ref/envytools` built), then review the diff | `make test` (`test_bios` fails when its dry runs and the listing disagree) |
| `tools/win98/exports/win98se/*.txt` (Win98 SE export lists, 6355 names) | `check_imports.py exports` over the VM's KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT and DDRAW and the test PC's OLE32 (toolchain.md) | by hand from the guest's DLLs | none (they are interface facts) |

A card's VBIOS is NVIDIA's firmware. It is not committed, and neither is
a listing of it: `test_bios` makes the card ROM's listing at test time
when the ROM and nvbios are there.

## Cross-checks

Most rows hold a part of the driver against something independent: a
reference source in `ref/`, a second compiler, or the Windows 98 SE
export lists. The table also lists `make test`, `make doc-check` and two
targets that rewrite reference files. The last column is the result on
record, dated where a date is known.

| Target | Needs | What it proves | Result on record |
| --- | --- | --- | --- |
| `make test` | GCC, Python. It also uses Watcom and MinGW when they are installed | everything without hardware (testing.md) | "all tests passed" |
| `make watcom-check` (part of `make test`) | Open Watcom in `$WATCOM` or `/opt/watcom`. Without it, it prints SKIP and exits 0 | the Watcom facts of toolchain.md (27 probes), the portable sources under wcc386 with warnings as errors, the core's imports (only `os_*` and the 64-bit helpers), the 16-bit headers and drv16's DDI headers under wcc, the api.h layout under host GCC, MinGW, wcc386 and wcc (each Watcom also at `-zp1`), the NE fixup trap, the linked `nv50core.vxd`, and `test_logring`, `test_ctxprog` and `test_cardinfo` built with wcc386 and run (the core's files with the VxD's optimisation): `test_ctxprog` prints the digests of GCC's build | 27 probes. 49 of 49 portable files. api.h: 40 structs, 550 values identical across host GCC, MinGW i686, wcc386, wcc386 `-zp1`, wcc and wcc `-zp1`. `nv50core.vxd` 207540 bytes, clib3s modules i8d, i8m, i8s only (2026-11-14). At api.h version 2 it was 18 structs, 168 values |
| `make mingw-check` (part of `make test`) | `i686-w64-mingw32-gcc`, SKIP without it | the HAL's DLL recipe: `hellodll.dll` built and its imports audited against the Win98 SE export lists (no TLS directory, subsystem at most 4.0) | "hellodll.dll: 9 imports from 2 DLLs ok" (2026-11-14) |
| `make doc-check` (part of `make test`) | Python, git for the hash count | every relative link and every citation of a `.md` file in code and documents resolves (the file, the section number, the quoted heading, the dated entry). The wording counts only warn (`tools/gen/README.md`) | "doc-check: links and citations resolve" |
| `make gen-check` | `ref/` (Mesa, nouveau, envytools at the rnndb snapshot commit) and the envytools build (`ref/envytools/build`: `librnn`, `rnn/lookup`) | the generated headers against Mesa's rnndb headers, hand-picked nouveau constants, envytools' own librnn walking the snapshot (`tools/gen/rnnwalk.c`, full-set equality), envytools' lookup decoding every register and method, the extra constants, and compiles under Watcom and MinGW. Then `gldispatch.py check-ref`: `gl/gen/gl11.in` against `ref/mesa` and ReactOS's opengl32 (`ref/reactos`), `glext.in` against Mesa's `GL/glext.h`, `gl/glapi.h`'s enums against Mesa's `GL/gl.h`. Then `ctxprog-check` (below) | passed in the container and on the host (2026-10-30, 2026-11-01) |
| `make ctxprog-check` (also in `make gen-check`) | `ref/linux` | the core's context program generator (`core/grctx_nv50.c`) against nouveau's `ctxnv50.c` from `ref/linux`, in one process (`tools/gen/ctxprog/crosscheck.c`): per chipset the bits of 0x1540 and the RAM types that change nouveau's output against `nv50_grctx_units_mask`, then the program, the size and the whole default image over a sweep. `QUICK=1` samples | 4262048 inputs over the 14 chipsets, 0 differences: on 0x92 every value of the 20 bits that matter (2026-12-14, 287 s) |
| `make shader-hw-check` | envydis/envyas (`ENVYTOOLS ?= ref/envytools/build/envydis`) | every program the back end emits in the shader tests disassembles with envydis and round-trips through envyas, and the key listings match (`UPDATE=1` rewrites them) | 240 programs, 7181 instructions, 11 listings, 0 failures (2026-10-30, 2026-11-01) |
| `make ddi-check` | `ref/` (Wine, ReactOS, vmhal9x, vmdisp9x, windows-rs) and MinGW | `hal32/ddi` against the reference DDI headers: every sizeof, offsetof, constant and GUID (windows-rs bindings turned into C by `tools/gen/rs2c.py`). Output in `build/ddi-check/` | 3306 items, 3 without reference, 0 unexplained |
| `make dxtc-check` | `ref/mesa` (its `texcompress_s3tc_tmp.h`, compiled as it is). `DXTC_CORPUS=dir` adds the PAM files `tools/gen/dxtc_corpus.py` makes from a game's textures | `gl/dxtc.c`'s S3TC encoder against libtxc_dxtn, Mesa's: ten made images and the corpus, every mip level, both encoders on the same blocks, decoded by the card's rule. It fails when ours exceeds 1.1 times Mesa's mean squared error in a format, or when `gl_dxt_decode` differs from `gl/tests/dxtref.c` on any block | ours 0.74-0.80 of Mesa's error on the made images, 0.74-0.94 a format with Quake III's textures, the alpha better, 0 decode differences (2026-11-23) |
| `make drv16-check` | `ref/vmdisp9x` and Open Watcom, SKIP without them | `drv16/ddi16` against vmdisp9x's DDK headers: structures, typedefs, numeric defines, prototype argument sizes, `dibeng.lbc` ordinals, with an allowlist where an entry left unused fails the check. Output in `build/drv16-check/items.txt` | 951 items: 948 equal, 0 different, 3 different and allowlisted, 0 not in the reference (2026-11-01, `drv16/ddi16/SOURCES.md`) |
| `make gen-traces` | nothing beyond `make` | not a check: rewrites the golden traces (above) | |
| `make gen-bios` | `nvbios` (`ref/envytools/build/nvbios/nvbios`, or `NVBIOS=`) | not a check: rewrites `core/tests/bios/synthetic-scripts.txt`, nvbios's listing of `test_bios`'s synthetic ROM, after a change to that ROM (review the diff). `test_bios` compares its dry runs against it in every `make test`, and against a card ROM's listing, made at test time, when the ROM and nvbios are there | 9 sections, 52 instructions (2026-11-18) |

The `make test` part of the DDI check (`ddi_layout_check.sh
--layout-only`) needs only MinGW: it compiles `hal32/ddi/tests/layout.c`.
The srccheck of the golden traces (every trace line's nouveau citation
names lines that do this access) runs inside `make test` when
`ref/linux` exists and prints `srccheck: SKIP` otherwise.

Run `make test` before every commit, and `gen-check`, `shader-hw-check`
and `ddi-check` when the generator, the back end or `hal32/ddi` change. A
failure of a cross-check after a toolchain or pin change is a toolchain or
pin difference, not a hardware finding.

## Reference sources and pins

`tools/gen/fetch-refs.sh` makes shallow clones into `ref/` (gitignored
except `ref/README.md` and `ref/dumps/`), each at the commit the checks
were last run against. The script leaves existing clones as they are.

    tools/gen/fetch-refs.sh            # clone what is missing, at the pins (about 2 GB, mostly linux)
    tools/gen/fetch-refs.sh --status   # "pinned" or "MOVED" per clone, "missing" when absent
    tools/gen/fetch-refs.sh --latest   # clone what is missing at the default branch tip

| Clone | Pin | Used by |
| --- | --- | --- |
| `linux` (github.com/torvalds/linux) | 5b0764a53235d3c77e1ed674e836e1b3fe1a4b1f | nouveau source, `make test`'s srccheck (which cites it by file and line), the ctxprog copy |
| `mesa` (GitLab, `MESA_URL`) | b3dc6dcab56274df868bb1e00ae29cbdda5ca8d2 | `make gen-check` (also the GL table, enums and `glext.h`), the nv50 driver as reference |
| `wine` (GitLab, `WINE_URL`) | 840a939ee526137639665ff5f587224d6a36403f | `make ddi-check`, its ddraw/d3d8 tests as references |
| `reactos` | b44f5ceb7e4c4e50f2557a1afe1a2e9d1ccf3a2d | `make ddi-check`, `make gen-check` (the GL 1.1 table) |
| `envytools` | f102b82381f3f11cee113d16374c87091db039d9 | the rnndb snapshot commit, `make gen-check`, `make shader-hw-check`, the tools `nva`, `nvbios`, `demmio`, `envydis` |
| `vmdisp9x` (JHRobotics) | 767761d0a49e4c9d4c66e906f38e6118b8b44f89 | `make drv16-check`, `make ddi-check`, the forked 16-bit sources |
| `vmhal9x` (JHRobotics) | 8bc480e4d7a93bbf208526aa3b9c64079092487b | `make ddi-check`, the HAL template |
| `softgpu` (JHRobotics) | be7a6421068a1d1f475b8939a24237921490c2b8 | packaging reference |
| `patcher9x` (JHRobotics) | b6e30d4b5a396dcd453b6c8e6733fd5b5cbce59e | reference |
| `windows-rs` (Microsoft) | tag 0.58.0 (db06b51c2ebb743efb544d40e3064efa49f28d38), sparse: four binding files and the licenses | `make ddi-check` |
| `rbil` | `inter61b.zip`, SHA-256 713e9e21...b76b88a7 (checked by the script) | `vxd/SOURCES.md` |

When GitLab does not serve a commit by hash, the script clones the tip and
`--status` then shows the clone as MOVED. The pinned Mesa and Wine
commits also exist in the GitHub mirrors:
`MESA_URL=https://github.com/chaotic-cx/mesa-mirror.git`,
`WINE_URL=https://github.com/wine-mirror/wine.git`. To re-pin a clone,
delete it and run the script again. Moving a pin is a deliberate change:
rerun `make test`, `gen-check`, `shader-hw-check` and `ddi-check` against
the new commit and record the result.

envytools needs a build for `gen-check`, `shader-hw-check` and the
register-reading tools:

    cmake -S ref/envytools -B ref/envytools/build -DCMAKE_BUILD_TYPE=Release
    make -C ref/envytools/build -j"$(nproc)"

## The portable C subset

`core/`, `shader/` and `pushbuf/` compile with GCC and with Open Watcom
(rule 2). What the subset is, the evidence for every limit and the
probe that pins it: [toolchain.md](toolchain.md) "Open Watcom: the
portable subset, with evidence".

Two checks enforce the subset: `tools/gen/check_portable.py` (regexes,
run by every `make test`, with or without Watcom, plus the core-only rules: no C
library calls or headers, no floating point) and `make watcom-check`
(the authoritative one: it compiles the real files).

`core/include/nv50core/api.h` is an ABI shared by four compilers (rule 3,
`NV50CORE_API_VERSION`). `tools/gen/abi_layout.py`
reads every structure's layout out of the object files of all four and
requires them to be identical. It also checks that every u64 member sits at a multiple of 8
and every structure that holds one has a size that is a multiple of 8.
