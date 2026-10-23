# tools/win98 — guest-side utilities (MinGW i686)

- `fbdump.c` — dumps the primary surface to `D:\fbdump.raw` through the DirectDraw
  primary lock, for screen checks without a capture dongle (phase 3).
- `dp2rec/` — a shim `d3d8.dll`/`ddraw.dll` proxy that records the DP2 token
  stream a game sends, for the Linux replay tool (phase 5).
- `nvinfo.c` — opens `\\.\NV50CORE`, calls GET_INFO and prints it; the first
  thing to run after the VxD loads (phase 2).

All built with `i686-w64-mingw32-gcc -march=i686 -mno-sse -mfpmath=387 -static-libgcc`
and audited with `objdump -p` against Win98 exports (CLAUDE.md direction 17).
