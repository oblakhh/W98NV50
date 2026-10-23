# drv16/ — nv50.drv (Open Watcom 16-bit, phase 2)

Fork of vmdisp9x's display driver on DIBENG. Files per DESIGN.md:
`init.c enable.c modes.c dib.c accel.c ddhal16.c flat.asm vxdcall.asm
nv50.def nv50.rc makefile`. The GDI acceleration path writes the GDI
channel's pushbuffer through a flat selector (`pushbuf/pb.h`) and only
calls the VxD for allocation, mode set and fence waits.

Start by building vmdisp9x unchanged with the installed Open Watcom as the
toolchain check (CLAUDE.md direction 19), then copy its makefile here.
