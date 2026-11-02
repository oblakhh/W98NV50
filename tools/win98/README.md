# tools/win98 — guest-side utilities (MinGW i686)

- `fbdump.c` — dumps the primary surface to `D:\fbdump.raw` through the DirectDraw
  primary lock, for screen checks without a capture dongle (phase 3).
- `dp2rec/` — a shim `d3d8.dll`/`ddraw.dll` proxy that records the DP2 token
  stream a game sends, for the Linux replay tool (phase 5).
- `nvinfo.c` — opens `\\.\NV50CORE`, calls GET_INFO and prints it; the first
  thing to run after the VxD loads (phase 2).
- `gdibench/` — measures and checks nv50.drv's 2D path through plain GDI
  calls; all output goes to port 0xE9 (`~/win98/debugcon.log`), nothing to
  disk. Uses nv50.drv's private escapes 0x4E35..0x4E38 (`drv16/nv50drv.h`).
  - `gdibench`: times fills, scrolls, PATINVERT, text, memory<->screen with
    GPU drawing on, off, on again.
  - `gdibench check`: 27 cases drawn on the GPU and by the DIB engine on the
    same background, compared pixel by pixel.
  - `gdibench matrix`: the check in every mode of 8 bpp and up, switched live.
  - `gdibench soak N`: N minutes of random drawing with the cursor visible,
    the check every minute, a mode switch every ten (D4 "hours of use").
  - `gdibench stats`: the driver's BitBlt statistics into the log.
  - `gdibench trap`: provokes a PGRAPH trap and times the recovery (IRQ path).
  Copy `build/win98/gdibench/gdibench.exe` to the transfer disk (`D:\BENCH`)
  and restart the guest (SETUP.md "Dev loop") before running it.
- `ddtest/` — checks of nv50hal.dll, the DirectDraw HAL (hal32/README.md);
  output to port 0xE9. H0: DirectDrawCreate, the driver and HEL caps, a
  pattern written into the primary through Lock and read back with GDI.

All built with `i686-w64-mingw32-gcc -march=i686 -mno-sse -mfpmath=387 -static-libgcc`
and audited with `objdump -p` against Win98 exports (CLAUDE.md direction 17).
