# hal32/ — nv50hal.dll (MinGW i686, phases 3–7)

DirectDraw and Direct3D HAL, DX9 DDI level, as laid out in DESIGN.md.

- `ddi/` — the Win9x DirectDraw/Direct3D DDI declarations (`dx9ddi.h`),
  written for this project and checked against Wine, ReactOS, vmhal9x,
  vmdisp9x and Microsoft's windows-rs bindings by `make ddi-check`;
  provenance in `ddi/SOURCES.md`, coverage in `docs/ddi/headers.md`
- `ddraw/` — phase 3
- `d3d/` — phases 5–7; `caps9.c` is governed by CLAUDE.md rule 1
- links `shader/` and `pushbuf/`

Link flags (direction 17): `-march=i686 -mno-sse -mfpmath=387 -static-libgcc
-nostdlib`-ish discipline, Win98-era imports only, audited with `objdump -p`.
