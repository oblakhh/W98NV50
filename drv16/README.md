# drv16/ — nv50.drv (Open Watcom 16-bit, phase 2)

Fork of vmdisp9x's display driver on DIBENG. Files per DESIGN.md:
`init.c enable.c modes.c dib.c accel.c ddhal16.c flat.asm vxdcall.asm
nv50.def nv50.rc makefile`. The GDI acceleration path writes the GDI
channel's pushbuffer through a flat selector (`pushbuf/pb.h`) and only
calls the VxD for allocation, mode set and fence waits.

Start by building vmdisp9x unchanged with the installed Open Watcom as the
toolchain check (CLAUDE.md direction 19), then copy its makefile here.

Before writing code here, read docs/toolchain.md "16-bit NE fixups" and
"16-bit driver logging" (2026-11-01):

- vmdisp9x's 16-bit drivers built with our Open Watcom 2.0 do not load:
  `extern char __based(__segname("_TEXT")) *pText` in its init.c leaves a
  fixup into a segment the NE table does not have, and KERNEL refuses the
  module before DriverInit (BOOTLOG.TXT: `LoadFail = ... Failure code is
  0000`). Do not copy that idiom; take the code selector from a far
  function pointer. The makefile must run `tools/gen/check_ne.py check
  --min-expver 4.0` on nv50.drv after fixlink; `make watcom-check` keeps
  the toolchain fact under test.
- Debug output goes to port 0xE9 (QEMU debugcon, `~/win98/debugcon.log`),
  which works from ring-3 16-bit code in the System VM; the VxD logs to
  COM1. If the DRV logs nothing at all, read BOOTLOG.TXT first: in 16
  colours Windows loads vga.drv instead of ours, and a refused module never
  runs a single line (docs/SETUP.md "Boot log every boot").

