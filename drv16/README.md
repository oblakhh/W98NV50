# drv16/ — nv50.drv

Here you find Windows 98's display driver for the card: a 16-bit
DIB-engine minidriver built with Open Watcom. GDI draws through the DIB
engine in software, and nv50.drv sets the modes (natively through nv50core.vxd's display engine,
or through the VBIOS's VBE), accelerates the GDI calls that matter on its
own GPU channel, shows the hardware cursor, carries the gamma ramp and
hands DirectDraw to nv50hal.dll. `design.md` explains how it does each
of these, `FORKED.md` lists the files that started as
vmdisp9x's, and `ddi16/SOURCES.md` says how the 16-bit DDK headers were
written and checked.

## Contents

| File | What |
| --- | --- |
| `init.c` | DriverInit: connect to the VxD, GET_INFO, SYSTEM.INI and the settings, the VBE list, the native list |
| `enable.c` | Enable/Disable, GDIINFO (with `C1_GAMMA_RAMP` on the native path), the PDevice, the framebuffer selector. `deBeginAccess` waits for the GPU |
| `modes.c` | the mode lists and validation (`ValidateMode`), `SetDisplayMode` (native MODE_SET, else VBE 4F02), `FallbackMode`, `RestoreDesktopMode`, `PhysicalDisable`, the settings escape |
| `vbe.c`, `vbe.h` | VBE through DPMI's simulate-real-mode-interrupt with one DOS buffer |
| `accel.c` | the GDI channel: BitBlt on the GPU, SaveScreenBitmap, fences, the self-test, the software cursor's waits |
| `hwcur.c` | the hardware cursor (native modes) |
| `palette.c` | `SetRAMDAC` through PALETTE_SET, `DDIGammaRamp` (export 32) through GAMMA_SET/GET |
| `dd.c` | the DirectDraw hand-off and the shared block |
| `control.c` | `Control`: the escapes (the private `NV50_ESC_*`, `DCICOMMAND`, `OPENGL_GETINFO`) |
| `dibcall.c`, `dibthunk.asm` | the DIB engine entry points the driver wraps (BitBlt, ExtTextOut, the cursor calls) |
| `scrsw.c`, `sswhook.asm` | the screen switches of full-screen DOS boxes |
| `nvvxd.c`, `nvvxd.h` | the call into nv50core.vxd's protected-mode API |
| `dbgprint.c` | the log (port 0xE9 or the VxD's ring) and the start report the VxD keeps in the registry |
| `nv50drv.h` | state and functions shared by the sources, the private escapes |
| `nv50.def` | the export ordinals GDI and USER call (vmdisp9x's list, `ValidateMode` 700 and `DDIGammaRamp` 32 included) |
| `nv50.inf` | the installation: nv50.drv, nv50core.vxd as the display's mini-VDD, nv50hal.dll, nv50cpl.dll and its page registration, nv50gl.dll, the MODES list |
| `res/` | resources (configuration, colour table, fonts, version block) |
| `version.h` | the release version for the version block |
| `ddi16/` | the 16-bit DDK headers, written fresh, and their layout check (`ddi16/SOURCES.md`) |
| `Makefile` | wcc 16-bit, wlink, `w9xfix.py expver`, `check_ne.py` |

## Building

    make -C drv16        # or: make win98  ->  build/win98/drv16/nv50.drv

Needs `WATCOM` (Open Watcom 2). `pushbuf/pb.c` and `pb_nv50.c` are
compiled into it as 16-bit code. `make watcom-check` covers the toolchain
facts the driver depends on, `make drv16-check` (needs `ref/vmdisp9x`)
the layouts of `ddi16/` against vmdisp9x's DDK headers.

## Using it

The kit's INF installs it (`install/`, `docs/testing.md`). SYSTEM.INI
`[display]` holds two switches, editable from Safe mode, and a test
switch:

- `NativeDisplay=0` forces the VBE path (the way back when the desktop
  stays dark on the native path).
- `DisplayRelease=1..3` is the release policy before the VBIOS gets the
  display (1 full, 2 leave, 3 fini, default 2).
- `StartTest=1..3` makes every start fail on purpose (1 DriverInit, 2
  Enable, 3 the API check, `docs/testing.md` 2.3).

Every other setting (the display policy, vsync, frame limit, fan,
anisotropy, FSAA) lives in nv50core.vxd's registry key and is changed with
the driver's tabs or `nvset` (`vxd/design.md` "Settings and the
registry"). `ExtEscape(NV50_ESC_SETTINGS)` makes nv50.drv apply a change
(`design.md` "The settings escape").

## Trying a build in the VM

The development loop is `make win98 && make deploy`, then
`D:\DEVCOPY.BAT` in the guest and a restart (`docs/environment.md`,
`docs/testing.md`). A first install from scratch:

    make -C vxd && make -C drv16
    # VM off: D:\NV50 holds the INF, the DRV and the VxD
    mcopy -o -i $VM_DIR/transfer.img@@1M drv16/nv50.inf ::/NV50/NV50.INF
    mcopy -o -i $VM_DIR/transfer.img@@1M build/win98/drv16/nv50.drv ::/NV50/NV50.DRV
    mcopy -o -i $VM_DIR/transfer.img@@1M build/win98/vxd/nv50core.vxd ::/NV50/NV50CORE.VXD
    qemu-img snapshot -a p2-base $VM_DIR/win98.qcow2   # a VBE desktop
    tools/vm/run-win98.sh &                            # wait for the desktop
    tools/vm/install-display.sh 'd:\nv50'              # Have Disk, restart

The DRV logs to `$VM_DIR/debugcon.log` (port 0xE9), the VxD to
`$VM_DIR/serial.log`. On a PC both go to the VxD's ring (`nvlog`). A DRV
that faults at boot leaves Windows unusable: revert to the snapshot and
reinstall rather than repairing in place. If the DRV logs nothing at all,
read BOOTLOG.TXT first: in 16 colours Windows loads vga.drv instead, and
a refused module does not run a single line (`docs/environment.md`).

## Tests

The driver runs in the reference VM and on the test PC: `gdibench check`
and `gdibench matrix` compare every accelerated operation with the DIB
engine in every mode, `gdibench soak N` runs N minutes of mixed
operations, and the gate programs (`ddtest`, `d3dtest`, `d3d8test`,
`gammatest`) and the DOS-box round trips exercise the rest
(`docs/testing.md`). The display calls it makes are unit-tested in
`core/tests` (`test_native.c`, `test_cursor.c`).
