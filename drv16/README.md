# drv16/ — nv50.drv (Open Watcom 16-bit, phase 2)

The Win98 display driver: a DIB-engine (DIBENG) minidriver. GDI draws
through DIBENG in software by default; nv50.drv sets modes and accelerates
the calls that matter (solid/pattern fills, screen-to-screen blits, later
text and stretches) on the GDI channel of nv50core.vxd.

## Provenance

DESIGN.md: forked from vmdisp9x's display driver (JHRobotics, itself based
on Michal Necasek's boxv9x; MIT, notices kept in forked files). The
headers are written fresh (owner decision 2026-11-01, HANDOVER.md §9.2):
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
- Debug output goes to port 0xE9 (QEMU debugcon, `~/win98/debugcon.log`),
  which works from ring-3 16-bit code in the System VM; the VxD logs to
  COM1. If the DRV logs nothing at all, read BOOTLOG.TXT first: in 16
  colours Windows loads vga.drv instead of ours, and a refused module never
  runs a single line (docs/SETUP.md "Boot log every boot").
- `pb.h` in the 16-bit small model has near pointers (toolchain.md "The
  16-bit headers"): the GDI pushbuffer is written through a flat 32-bit
  selector, or the acceleration moves into 32-bit code.

## Plan

| Step | What | Done when |
| --- | --- | --- |
| D0 | VxD: device id 0x4E35 (free in RBIL table 02642), PM API entry (`DDB_PM_API_Proc`) taking the api.h codes from 16-bit callers | **done 2026-11-01**: `tools/win98/pm16test` gets GET_INFO and REG_PEEK through INT 2Fh AX=1684h (STATUS.md) |
| D1 | **done 2026-11-01** (STATUS.md): 8/16/32 bpp, 640x480 to 1600x1200, live switches, DOS box, shutdown. VxD loads at boot as the display class's `minivdd`; nv50.drv unaccelerated: DriverInit, Enable/Disable/ReEnable, ValidateMode, VBE modes (4F00/4F01/4F02 with LFB) via the VxD or DPMI INT 10h, framebuffer selector, palette (8 bpp), DIBENG for all drawing, INF | desktop at 640x480..1600x1200 in 8/16/32 bpp, mode switches without restart, DOS box and shutdown work |
| D2 | GDI channel: the DRV opens a channel through the VxD, writes the pushbuffer through a flat selector, fence before DIBENG touches the framebuffer (busy flag) | a 16-bit fill reaches the screen: **done 2026-11-01** (accel.c; STATUS.md) |
| D3 | Accelerated BitBlt (solid/pattern fills, screen-to-screen copies), then text/stretch | desktop visibly faster; stress (windows dragged, menus) clean. **Running 2026-11-02**: BLACKNESS, WHITENESS, PATCOPY with a solid brush and screen-to-screen SRCCOPY on the GPU (accel.c); thousands of operations clean at 1024x768x32; 8 and 16 bpp and the full-screen DOS box checked. Measured with tools/win98/gdibench (STATUS.md): fills x4 to x58, scrolling x2700; CPU reads of VRAM run at about 3 MB/s, so next: ROPs that read the destination (PATINVERT first) and pattern brushes on the GPU, then screen->memory. Done 2026-11-02: every ROP3 with the screen or no source, every brush but transparent hatches, `gdibench check` 0 pixels off at 8/16/32 bpp. SaveScreenBitmap through off-screen VRAM (menus without CPU reads). Next: screen->memory, memory->screen, text. Open: the windowed DOS box shows stale text after full screen (D1 too; mini-VDD) |
| D4 | Phase-2 exit: stable accelerated desktop in all modes, hours of use | STATUS.md gate |

Shutdown must be tested from D1 on: with vmdisp9x's vesamini the guest
never finished shutting down on this card (docs/hw/STATUS.md).

## Trying a build in the VM

    make -C vxd && make -C drv16
    # VM off: D:\NV50 holds the INF, the DRV and the VxD
    mcopy -o -i ~/win98/transfer.img@@1M drv16/nv50.inf ::/NV50/NV50.INF
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/drv16/nv50.drv ::/NV50/NV50.DRV
    mcopy -o -i ~/win98/transfer.img@@1M build/win98/vxd/nv50core.vxd ::/NV50/NV50CORE.VXD
    qemu-img snapshot -a p2-base ~/win98/win98.qcow2   # VBEMP desktop
    tools/vm/run-win98.sh &                            # wait for the desktop
    tools/vm/install-display.sh 'd:\nv50'              # Have Disk, restart

The DRV logs to `~/win98/debugcon.log` (port 0xE9), the VxD to
`~/win98/serial.log`. A DRV that faults at boot leaves Windows unusable:
revert to `p2-base` and reinstall rather than repairing in place.

