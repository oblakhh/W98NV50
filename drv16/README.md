# drv16/ — nv50.drv (Open Watcom 16-bit, phase 2)

The Win98 display driver: a DIB-engine (DIBENG) minidriver. GDI draws
through DIBENG in software by default; nv50.drv sets modes and accelerates
the calls that matter (solid/pattern fills, screen-to-screen blits, later
text and stretches) on the GDI channel of nv50core.vxd.

## Provenance

DESIGN.md: forked from vmdisp9x's display driver (JHRobotics, itself based
on Michal Necasek's boxv9x; MIT, notices kept in forked files). The
headers are written fresh (owner decision 2026-11-01, docs/history/handover.md §9.2):
vmdisp9x's `ddk/*.h` and `minidrv.h` are references only, checked like
hal32/ddi (layouts compiled with wcc and compared). vmdisp9x's resources
(`res/*.c`: config, colour table, font descriptions) are Necasek's own C
sources and can be forked.

## Toolchain rules (docs/toolchain.md)

- vmdisp9x's 16-bit drivers built with our Open Watcom 2.0 do not load:
  `extern char __based(__segname("_TEXT")) *pText` in its init.c leaves a
  fixup into a segment the NE table does not have, and KERNEL refuses the
  module before DriverInit (BOOTLOG.TXT: `LoadFail = ... Failure code is
  0000`). Do not copy that idiom; take the code selector from a far
  function pointer. The build runs `tools/gen/check_ne.py check
  --min-expver 4.0` on nv50.drv after `w9xfix.py expver`; `make
  watcom-check` keeps the toolchain fact under test.
- Debug output goes to port 0xE9 (QEMU debugcon, `$VM_DIR/debugcon.log`),
  which works from ring-3 16-bit code in the System VM; the VxD logs to
  COM1. If the DRV logs nothing at all, read BOOTLOG.TXT first: in 16
  colours Windows loads vga.drv instead of ours, and a refused module never
  runs a single line (docs/environment.md "Boot log every boot").
- `pb.h` in the 16-bit small model has near pointers (toolchain.md "The
  16-bit headers"): the GDI pushbuffer is written through a flat 32-bit
  selector, or the acceleration moves into 32-bit code.

## Plan

| Step | What | Done when |
| --- | --- | --- |
| D0 | VxD: device id 0x4E35 (free in RBIL table 02642), PM API entry (`DDB_PM_API_Proc`) taking the api.h codes from 16-bit callers | **done 2026-11-01**: pm16test (a probe, removed 2026-11-14) got GET_INFO and REG_PEEK through INT 2Fh AX=1684h (STATUS.md) |
| D1 | **done 2026-11-01** (STATUS.md): 8/16/32 bpp, 640x480 to 1600x1200, live switches, DOS box, shutdown. VxD loads at boot as the display class's `minivdd`; nv50.drv unaccelerated: DriverInit, Enable/Disable/ReEnable, ValidateMode, VBE modes (4F00/4F01/4F02 with LFB) via the VxD or DPMI INT 10h, framebuffer selector, palette (8 bpp), DIBENG for all drawing, INF | desktop at 640x480..1600x1200 in 8/16/32 bpp, mode switches without restart, DOS box and shutdown work |
| D2 | GDI channel: the DRV opens a channel through the VxD, writes the pushbuffer through a flat selector, fence before DIBENG touches the framebuffer (busy flag) | a 16-bit fill reaches the screen: **done 2026-11-01** (accel.c; STATUS.md) |
| D3 | Accelerated BitBlt (solid/pattern fills, screen-to-screen copies), then text/stretch | desktop visibly faster; stress (windows dragged, menus) clean. **Done 2026-11-02** (STATUS.md): every ROP3 with the screen or no source and every brush but transparent hatches on the GPU, asynchronous, identical to the DIB engine (`gdibench check`, 8/16/32 bpp); SaveScreenBitmap through off-screen VRAM; BAR1 write-combining (PAT) makes the CPU path (text, small fills, memory->screen, stretching) 10-29x faster; scrolling x1400, PATINVERT x550, large fills x2; stress with the mouse moving and DOS box round trips clean |
| D4 | Phase-2 exit: stable accelerated desktop in all modes, hours of use | STATUS.md gate. **All modes done 2026-11-02**: `gdibench matrix`, 15 modes, 0 pixels off (STATUS.md). First hour of use done: `gdibench soak 60`, 2.9 million operations, 59 checks, 5 mode switches, all clean. Gate: owner sign-off |

Shutdown must be tested from D1 on: with vmdisp9x's vesamini the guest
never finished shutting down on this card (docs/hw/STATUS.md).

## Native modes (modesetting M7, docs/plans/modeset-plan.md)

Since M7 the modes come from nv50core.vxd's display engine when it has
one to offer: DriverInit asks MODE_LIST after the VBE list (which stays
the fallback) and, when the VxD's probe found the ROM and a TMDS output,
offers its fixed table (640x480..1920x1200 at 8/16/32 bpp) to GDI as
`modelist` (`modes.c`; the VBE list otherwise). SetDisplayMode then
calls MODE_SET (`native_set`) with the scaling and outputs of the
driver's settings and takes
the pitch the VxD answers (a 256-byte multiple); if the VxD refuses or
the set fails, it logs `NATIVE SET FAILED` and runs the VBE 4F02 path for
the rest of the session. Before the VBIOS gets the display, `native_release`
parks the engine (MODE_RELEASE): in SwitchToBgnd for a full-screen DOS box
and in PhysicalDisable before Disable's text mode; RestoreDesktopMode sets
the mode again through MODE_SET, which initialises the engine anew.
SYSTEM.INI `[display]`: `NativeDisplay=0` forces the VBE path (the
safe-mode escape when the desktop stays dark), `DisplayRelease=1..3`
(full, leave, fini; default 2, leave). Every step logs to debugcon; the
VxD's side to COM1.

The settings (docs/plans/drivertab-plan.md T2; the display policy since API 9,
docs/display-policy.md): the primary port, the second screen and each
port's scaling come from nv50core.vxd (`SETTINGS_GET`, `settings_get` in
`init.c`, at DriverInit and before every native set; the VxD keeps them
in `HKLM\Software\nvlegacy\nv50`, the tab and nvset change them), the
refresh from DISPLAYINFO. `ValidateMode` and `IsModeOK` keep to what the
primary screen takes (MODE_LIST's verdicts, `native_verdicts`), and
`FallbackMode` starts in 640x480 at 60 Hz when it cannot take the stored
mode. SYSTEM.INI's `ScalingMode` and `Outputs` overrides are gone
(API 9). The private escape `NV50_ESC_SETTINGS` (0x4E3A, no
data; `nv50drv.h`) makes nv50.drv read the settings again and, when the
scaling or the outputs differ from the mode up, set the same mode again
with them (`native_settings` in `modes.c`: the full set SetDisplayMode
does after a DOS box, no view-only path); if that set fails the old
values are stored in the VxD and set again, natively (-1) or, after an
engine failure, on the VBE path until a restart (-2). debugcon:
`settings: ...` lines.

The hardware cursor (M8, `hwcur.c`): on the native path SetCursor hands
USER's CURSORSHAPE to the VxD (CURSOR_SET), which shows it with the
display engine's cursor (every shape up to 64x64, inverting pixels
included), and the DIB engine gets a NULL shape, so it draws no cursor and
accel.c's CURSOREXCLUDE brackets and cursor waits are skipped
(`hwcur_active`). MoveCursor at interrupt time writes the cursor channel's
user page through a DPMI selector (GET_INFO `curs_lin`): FREE, POINT (the
hot spot subtracted), UPDATE; no VxD call. A shape the VxD declines (too
large, no cursor channel) is the DIB engine's as before, for that shape;
the VBE path keeps the software cursor throughout. A mode set or release
turns the page writes off and the set turns them on again with the shape
the VxD kept. debugcon: `hwcur: ...` lines.

The gamma ramp (`palette.c` `DDIGammaRamp`, export ordinal 32, as
vmdisp9x has it): on the native path Enable sets `C1_GAMMA_RAMP` in
GDIINFO, and GDI's SetDeviceGammaRamp / GetDeviceGammaRamp call
`DDIGammaRamp(lpDev, fGetSet, lpRamp)` with the ramp as WORD[3][256]
(red, green, blue). Set copies it into GAMMA_SET, get answers from
GAMMA_GET (api.h): the VxD keeps the ramp and loads it into the heads'
LUT (HIRES at 16/32 bpp, the palette through it at 8 bpp), and puts the
identity back at every mode set and release. On Win9x DirectDraw's
IDirectDrawGammaControl and Direct3D 8's SetGammaRamp are expected to end
here too (hal32/README.md "Gamma"). The VBE path sets no `C1_GAMMA_RAMP`.
debugcon: the first `DDIGammaRamp: ...` lines; the VxD logs `native:
gamma ...`.

## Trying a build in the VM

    make -C vxd && make -C drv16
    # VM off: D:\NV50 holds the INF, the DRV and the VxD
    mcopy -o -i $VM_DIR/transfer.img@@1M drv16/nv50.inf ::/NV50/NV50.INF
    mcopy -o -i $VM_DIR/transfer.img@@1M build/win98/drv16/nv50.drv ::/NV50/NV50.DRV
    mcopy -o -i $VM_DIR/transfer.img@@1M build/win98/vxd/nv50core.vxd ::/NV50/NV50CORE.VXD
    qemu-img snapshot -a p2-base $VM_DIR/win98.qcow2   # VBEMP desktop
    tools/vm/run-win98.sh &                            # wait for the desktop
    tools/vm/install-display.sh 'd:\nv50'              # Have Disk, restart

The DRV logs to `$VM_DIR/debugcon.log` (port 0xE9), the VxD to
`$VM_DIR/serial.log`. A DRV that faults at boot leaves Windows unusable:
revert to `p2-base` and reinstall rather than repairing in place.

