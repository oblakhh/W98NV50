# hal32/ — nv50hal.dll (MinGW i686, phases 3–7)

DirectDraw and Direct3D HAL, DX9 DDI level, as laid out in DESIGN.md.

- `ddi/` — `ddrawi.h`, `d3dhal.h`, `d3dnthal.h` equivalents assembled from
  Wine and ReactOS, plus the DX8/DX9 additions (phase 0 task: check what is
  missing and write it from the DDK documentation; keep a `SOURCES.md` here
  naming where each structure came from)
- `ddraw/` — phase 3
- `d3d/` — phases 5–7; `caps9.c` is governed by CLAUDE.md rule 1
- links `shader/` and `pushbuf/`

Link flags (direction 17): `-march=i686 -mno-sse -mfpmath=387 -static-libgcc
-nostdlib`-ish discipline, Win98-era imports only, audited with `objdump -p`.
