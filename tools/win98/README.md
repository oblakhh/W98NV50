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
  one line per check to port 0xE9, failures say FAIL, the last line counts
  them. H0: DirectDrawCreate, caps, the primary written through Lock and
  read back with GDI. H1: video-memory surfaces at 8/16/32 bpp written and
  read back, a 64-surface leak check, a 16 MB surface, a blit to the
  primary. H2 (bltcheck): every Blt case on video memory (the HAL) and on
  system memory (DirectDraw's emulation), compared: fills, copies,
  overlaps, clip lists, source colour keys, stretches (the source carries
  its own coordinates, so each pixel's origin is checked against the
  HAL's sampling rule). Then exclusive full screen at 640x480x8/16/32
  (switches the mode; `ddtest desktop` skips this part).

All built with `i686-w64-mingw32-gcc -march=i686 -mno-sse -mfpmath=387 -static-libgcc`
and audited with `objdump -p` against Win98 exports (CLAUDE.md direction 17).
