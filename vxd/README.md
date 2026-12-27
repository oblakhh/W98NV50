# vxd/ — nv50core.vxd

Here you find the ring-0 owner of the GPU: the portable core (`core/`) with the Win9x
OS layer `core/os/win9x_vxd.c` and the files here, built with Open
Watcom. It loads at boot as the display's mini-VDD, serves every client's
requests (nv50.drv through its protected-mode API, the Win32 DLLs and
tools through DeviceIoControl), runs the interrupt handler, the fan and
display timers and the log ring, keeps the driver's settings in the
registry, and steps in for full-screen DOS boxes. `design.md` explains
all of it, and `SOURCES.md` records where the VMM interface's numbers
come from.

## Contents

| File | What |
| --- | --- |
| `main.c` | the DDB (exported as ordinal 1), the control procedure (a naked register-interface wrapper around `nv50vxd_control`), the 16-bit PM API entry, the fan timer and the display supervisor tick |
| `ioctl.c` | the requests of `core/include/nv50core/api.h`, for DeviceIoControl and the PM API alike, and the display test switches |
| `shadow.c` | the shadow framebuffer (`ShadowLfb`): a DOS program's linear framebuffer kept in ordinary memory (`design.md` section 11) |
| `dostrace.c` | the test hook `DosTrace`: what comes around a full-screen DOS box, logged, and the measurements `VBEPACE` asks for (`design.md` section 7) |
| `minivdd.c` | the mini-VDD functions: the release before the VBIOS's mode set for a DOS box, a DOS program's display start written as one (the CRTC port trap), the longer retrace bit (CR11), the switches `MiniVDD`, `DosSecond`, `DosFlip`, `DosRetrace` |
| `process.c` | the Win32 processes Windows announced, for BO_OWN, CHAN_OWN and the reclaim of a dead process's buffers and channels |
| `registry.c` | the settings in `HKLM\Software\W98NV50\nv50`, the switches read from there, the refresh rates written into the display class key's `MODES`, the record of nv50.drv's last start and the repair of Windows' display settings after a failed one |
| `log.c`, `vxdlog.h` | the 4 MiB log ring (`core/logring.c`): every `os_log` line with a time stamp, LOG_WRITE from nv50.drv, nv50hal.dll and nv50gl.dll, LOG_READ for `tools/win98/nvlog`, and where each part logs (`LogTo`) |
| `vmm9x.h`, `vmm9x.c` | the VMM, VPICD, VDD, MTRR and registry services used, written fresh (`SOURCES.md`) |
| `vxd.h` | declarations shared by these files |
| `Makefile` | GNU make driving wcc386 and wlink, then `tools/gen/w9xfix.py vxd` |
| `SOURCES.md` | the provenance of `vmm9x.h`: each service number and layout, where it was checked |

## Building

    make -C vxd          # or: make win98  ->  build/win98/vxd/nv50core.vxd

Needs `WATCOM` (Open Watcom 2, `/opt/watcom`). The compiler flags are the
VxD flags `tools/gen/watcom_check.py` proves the core compiles with. The
link is wlink's `win_vxd dynamic` format with every segment preloaded and
non-discardable, the DDB as ordinal 1 and only clib3s's 64-bit helpers
from the C library, and `w9xfix.py` then sets the object flags and bases.
`make watcom-check` links it and checks the LE fix, the DDB export and
the C library helpers (`docs/toolchain.md`).

## Installing and trying a build

The INF (`drv16/nv50.inf`) installs it as the display's mini-VDD.
In the development loop (`docs/environment.md`, `docs/testing.md`):

    make win98 && make deploy      # install/out/ to the VM share and, VM off, the transfer disk
    # in the guest: D:\DEVCOPY.BAT, reboot

The log is the ring (`nvlog` writes `C:\NVLOG.TXT`, `nvlog /follow` keeps
it up to date) and, in the VM, COM1 (`$VM_DIR/serial.log` on the host).

For a guest with another display driver, `tools/win98/nvinfo` loads the
VxD from its own directory with
`CreateFile("\\.\D:\NV\NV50CORE.VXD", ..., FILE_FLAG_DELETE_ON_CLOSE)`, so
it unloads when nvinfo exits (output in `D:\NV\NVINFO.TXT`). A console
tool that draws on the screen needs `start /m`, or the console window's
repaint on exit erases part of the drawing.

The registry switches (`MiniVDD`, `DosSecond`, `DosFlip`, `DosRetrace`,
`LfbWC`, `LogTo`, the test hooks) are listed in `design.md` "Registry
switches". The kit has `.REG` files for them and the VM loop
`tools/vm/nvreg.sh`.

## Tests

The portable parts are unit-tested in `core/tests` (`make test`): the
settings model and registry form (`test_settings.c`), the log ring
(`test_logring.c`), the reclaim (`test_owner.c`, `test_chanown.c`), the
fan (`test_therm.c`), the display path the VxD drives (`test_native.c`,
`test_disp.c`). The VxD itself runs in the reference VM and on the test
PC (`docs/testing.md`): the gate programs, the DOS-box round trips
(`tools/vm/dosbox-rt.sh`), `VBEPACE` for the mini-VDD's flips.
