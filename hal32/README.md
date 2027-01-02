# hal32/: nv50hal.dll, the DirectDraw and Direct3D HAL

Here you find `nv50hal.dll`, the 32-bit half of the Windows 98 display
driver: the DirectDraw HAL and the Direct3D HAL that the DirectX
runtimes (DirectX 7 to 9.0c) call. It offers a DX8.1-level device
(vertex shader 1.1, pixel shader 1.4, hardware T&L, multisampling) to
DirectDraw, DX5 to DX8 applications and, through the 9.0c runtime's own
conversion, DX9 ones. Below is what the folder holds and how you build,
test and switch it. `design.md` holds the contracts, the HAL lock, crash
protection, surfaces, flips, shaders and the measured facts behind them,
and `history.md` how it was built step by step. The driver as a whole
is in `docs/architecture.md` (sections 5 to 7).

## What it is

- One DLL image for every process: linked at 0xB0100000 with every
  section shared, so its globals exist once for the whole system.
  DirectDraw loads it by the name nv50.drv hands over and calls
  `DriverInit` with the block the two share (`nv50dd.h`).
- DirectDraw: video-memory surfaces as buffer objects of nv50core.vxd,
  Blt on the 2D engine, flips with vsync and a frame limit, no palette or
  overlay callbacks.
- Direct3D: a DX8-level driver (DDI 8). The 3D engine runs on the
  DirectDraw channel. Render targets get block-linear shadows, textures
  block-linear copies. Fixed-function programs and the applications'
  shaders are compiled by `shader/`, which is linked in.
- Every entry point runs under one lock across processes and inside a
  structured-exception frame: a fault in the HAL gives the application
  an error and a log line instead of hanging Windows.
- Requires a CPU with SSE2.

## Files

| File | Role |
| --- | --- |
| `nv50hal.c` | `DllMain` (the SSE2 check, attach and detach), `DriverInit` (DDHALINFO, caps, callback tables, mode list), `GetDriverInfo`, the log |
| `vxd.c` | per-process VxD handles, `vxd_call`, `hal_enter`/`hal_leave`, the HAL lock's use (`hal_recover`, `hal_leave_fault`, LockCensus), the settings and a game's own ones over them, the census of ended processes (`hal_gone_poll`) |
| `games.h` | the lookup of a program's own settings in the registry, shared with nv50gl.dll |
| `lock.h` | the HAL lock, header only over six hooks |
| `slots.h` | which part of a large table is in use: the surface, texture and handle records |
| `guard.c`, `seh.h` | the frame around every entry: `hal_call`, the trampoline, the fault handler's stages, `SehOff`, fault injection |
| `hal.h` | internals shared by the source files. `HAL_ENTRY` |
| `surface.c` | CreateSurface, DestroySurface, Lock, GetAvailDriverMemory, the two VRAM budgets |
| `blt.c` | the DirectDraw channel, fences, Blt on the 2D engine, GetBltStatus, the GDI ordering |
| `flip.c` | Flip, GetFlipStatus, WaitForVerticalBlank, GetScanLine, vsync and the frame limit |
| `prof.c`, `prof.h` | the CPU-time profile |
| `crt.c` | the small C library the linked-in shader compiler uses |
| `nv50dd.h` | the block shared with nv50.drv |
| `nv50hal.def`, `k32ord.def` | exports. KERNEL32's ordinal 96 import |
| `nv50hal.rc`, `version.rc` | the version resource (numbers from `core/include/nv50core/version.h`) |
| `d3d/init.c` | Direct3D in DDHALINFO and GetDriverInfo, the DX7 and DX8 caps, the format lists |
| `d3d/context.c` | ContextCreate/Destroy, CreateSurfaceEx and the surface handle table, PsDebug, TaaVariant and Profile switches |
| `d3d/dp2.c` | DrawPrimitives2's token walk, state blocks, vertex declarations, the other per-context calls |
| `d3d/draw.c` | the draw path: keys, the program cache, constants, render states, viewport, streams, indices, points |
| `d3d/tnl.c` | transforms, lights, material, clip planes into the fixed-function constants |
| `d3d/texture.c`, `d3d/texmap.h` | texture copies, uploads, TIC slots, the TSC cache, bindings. The formats and sampler states as `pushbuf/g3d_tex` descriptions |
| `d3d/pal.c`, `d3d/paltab.h` | P8 textures' palettes from the DP2 tokens, the `PalTextures` switch |
| `d3d/shadow.c` | render-target shadows, multisampled shadows and their resolve, Z companions, the 16-bit Z buffer's twin and its choice of the scaled 24-bit format |
| `d3d/zpass.c` | the 16-bit Z lock's conversion pass on the card |
| `d3d/hw.c` | the 3D context's buffers, the framebuffer binding, clears |
| `d3d/shader.c` | DX8 vertex and pixel shader tokens |
| `d3d/legacy.c`, `d3d/legacy.h` | DX5/DX6 texture render states mapped to stage 0 |
| `d3d/d3d.h` | the Direct3D part's internals, PsDebug's bits |
| `d3d/hidx.h`, `hown.h`, `idx.h`, `vtx.h`, `sb.h`, `zconv.h`, `zconv24.h`, `zbias.h`, `dblend.h`, `texconv.h` | header-only pieces free of Windows types: the handle hash, handle ownership, SSE2 index work, vertex copies, the state-block arena, the Z conversion, the scaled 24-bit Z buffer's conversions, ZBIAS's polygon offset, which blended draws carry the dither through the blend, texel conversions |
| `ddi/` | the Win9x DirectDraw/Direct3D DDI declarations (`dx9ddi.h` and the files it includes), written for this project. Provenance in `ddi/SOURCES.md`, coverage in `docs/ddi/headers.md` |
| `tests/` | host tests of the header-only pieces (below) |

## Building

`make win98` builds the DLL with the rest of the Windows side into
`install/out/`. `make -C hal32` builds it alone into
`build/win98/hal32/`. It needs `i686-w64-mingw32-gcc` on the PATH
(`docs/build.md`). The link recipe is `docs/toolchain.md`'s "MinGW DLL
recipe": no CRT startup, `DllMain` as the entry, `-nodefaultlibs` with
libgcc static, `-march=pentium4 -msse2 -mfpmath=sse`, image base
0xB0100000. After linking, `tools/gen/w9xfix.py` marks every section
shared and checks it, and `tools/gen/check_imports.py` fails the build
unless every import comes from KERNEL32, USER32 or ADVAPI32 and exists in
Win98 SE's export lists (`tools/win98/exports/win98se`). The map file
`build/win98/hal32/nv50hal.map` (not installed) turns the `nv50hal+offset`
of a `FAULT` line into a function.

## Testing

- **On the host** (`make test`, no card): `hal32/tests/` builds each
  header-only piece with gcc and checks it: `test_lock` (the HAL lock
  with pthreads and fake hooks: exclusion with four threads, nesting,
  the abandon rule, dead owners, the 3 s line, the 10 s takeover),
  `test_seh` (the exception handler's stage machine), `test_sb` (the
  state-block arena), `test_hidx`, `test_slots`, `test_hown`, `test_idx`, `test_vtx`,
  `test_zconv`, `test_zconv24`, `test_zbias`, `test_dblend`, `test_z16rows`, `test_texconv`, `test_legacy`, and `test_texmap`
  (texture.c's layouts, TIC and TSC words and zpass.c's depth entries,
  word for word against the outputs of the code before
  `pushbuf/g3d_tex.c` took them over, with their digests. `tex_old.h` is
  the old code). `make ddi-check` (needs `ref/`) compares the `ddi/`
  headers with the reference headers.
- **In Windows 98** (`docs/testing.md`): `ddtest` (DirectDraw),
  `d3dtest` and `d3dtest legacy` (DX7, and DX3 to DX6 Direct3D), `d3d8test`
  and `d3d8test fsaa` (DX8), `gammatest`, `haltest` (several processes at
  once, deaths inside the HAL, fault injection) and `sehtest` (the frame
  in an ordinary process). `tools/vm/gates.sh` runs the six gate programs.
  Every change to the HAL passes them with 0 failures and no `FAULT` line.
- The HAL logs to port 0xE9 in the VM and to the VxD's log ring on a PC
  (`tools/win98/nvlog`). Every refusal, fault and fallback is one line.

## Registry switches

All are DWORD values under `HKLM\Software\W98NV50\nv50`, absent = 0 but for
`PalTextures`. The
user-facing settings (vsync, frame limit, anisotropy, FSAA, transparency
antialiasing) are not
here: they come from the driver tab or `nvset` through the VxD.

| Value | Effect | Read | More |
| --- | --- | --- | --- |
| `Profile` | the CPU-time profile: 1 = on, 500 or more = on with that interval in ms | every ContextCreate | `design.md` "Profile" |
| `PsDebug` | bisecting aids for ps 1.4 programs, samplers and point rules | every ContextCreate | `design.md` "PsDebug" |
| `TaaVariant` | transparency antialiasing's variant, for comparison and debugging (the tab has no control for it): absent, 0 and every value not named here the default (alpha to coverage of the alpha sharpened with its width from the derivatives), 2 alpha to coverage of the plain alpha, 3 the sharpened alpha with its width in bits 8-15 (1..254 a constant k, 0 and 255 the derivatives). nv50gl.dll reads the same value | every ContextCreate | `design.md` section 15 |
| `BlendDither` | 4: blended draws into a 16-bit target dither their colour alone, not the blend. For comparison, and as a way back | every ContextCreate | `design.md` section 24, "Dither" |
| `LogTo` | where the log goes. The VxD's switch, which the HAL's log follows | by the VxD at load | `vxd/design.md` section 7 |
| `LockOff` | 1: no HAL lock (the detector of before it) | DriverInit, ContextCreate | `design.md` section 3 |
| `LockHoldMs` | each outermost CreateSurfaceEx stays inside n ms | DriverInit, ContextCreate | `design.md` section 3 |
| `LockTest`, `LockTestPid` | one CreateSurfaceEx of that process leaves without giving the lock back | ContextCreate | `haltest abandon` |
| `LockCensus` | 1: count the entries that arrive with and without the Win16 lock | DriverInit, ContextCreate | `docs/ddi/runtime.md` section 5 |
| `SehOff` | 1: no exception frame (a fault hangs Windows as it did before) | DriverInit, ContextCreate | `design.md` section 4 |
| `SehTest`, `SehTestPid`, `SehTestAfter`, `SehTestCount` | fault injection | DriverInit, ContextCreate | `haltest fault`, `design.md` section 4 |
| `PalTextures` | absent or 1: P8 textures offered in the DX5-7 list, 2: to DX8 programs too (`d3d8test p8` sets and removes it), 0: not offered. The one value here that defaults to 1. nv50gl.dll reads the same value for its paletted extensions. `SETTINGS.md` names it for users | DriverInit | `design.md` section 18, "Paletted textures" |
| `GpuBudgetMB` | caps the budget of the GPU's own copies at that many MB, a test switch (`d3d8test textures` sets and removes it) | DriverInit, ContextCreate | `design.md` section 5 |

A `.reg` file and `regedit /s file.reg` set one in the guest (an example
is in `design.md` "PsDebug").

## See also

- `design.md`: the technical reference.
- `history.md`: the phase 3, 5 and 6 steps (H0-H5, D0-D7), the later
  changes, the decisions and what was overturned.
- `docs/ddi/`: what the runtime does (`runtime.md`, `headers.md`,
  `questions-settled.md`).
- `docs/hw/2d.md`, `docs/hw/3d.md`, `docs/hw/display.md`: the card's
  facts the HAL relies on.
- `docs/software.md`: games and benchmarks on the driver.
- `docs/open-points.md`: what is open.
