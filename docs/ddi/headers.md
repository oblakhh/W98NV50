# DDI headers for nv50hal.dll

Oct 24, 2026 · phase 0 item 3 · status: headers written, checked against all
available references, **not yet exercised on a Windows 98 runtime**.

`hal32/ddi/` declares the Windows 9x DirectDraw and Direct3D driver interface
the 32-bit HAL DLL needs to serve the DirectX 9.0c runtime (and through it
DX3..DX8.1 applications). Provenance per structure: `hal32/ddi/SOURCES.md`.

## Files

| Header | Content |
| --- | --- |
| `dx9ddi.h` | umbrella; include this |
| `ddi9x_base.h` | pulls in the MinGW public headers of the "DX9 type world" (`<windows.h>`, `<ddraw.h>`, `<d3d9types.h>`, `<d3d9caps.h>`, `<d3d8caps.h>`), `DDI_ANON`, `DDI_CB`, guards against conflicting headers |
| `ddhandoff9x.h` | 16-bit display driver → DirectDraw hand-off: `DCICOMMAND` sub-codes, `DCICMD`, `DD32BITDRIVERDATA`, `DDVERSIONDATA`. Only `DWORD`/`char` members and block comments so drv16 (Open Watcom) can share it |
| `ddrawi9x.h` | DirectDraw HAL (`ddrawi.h` content, Win9x/WIN95 layout): video memory, `DDCORECAPS`, `DDHALINFO`, all callback tables and data blocks, `DDRAWI_*` runtime objects, `D3DFORMAT_OP_*`, GetDriverInfo GUIDs |
| `d3dlegacy9x.h` | DX3..DX8 public names the DDI still uses but that the DX9 headers lack (`D3DPRIMCAPS`, `D3DLIGHT7`, `D3DMATERIAL7`, legacy render state numbers, DX8 sampler-as-TSS numbers, DX7 filter enums, DX7-only caps bits) |
| `d3dhal9x.h` | Direct3D HAL (`d3dhal.h` content): global driver data, extended caps, callback tables 1/2/3, DrawPrimitives2 tokens 1..96 and their structures, DDI-only render states, GetDriverInfo2 and every reply structure |

Naming follows Microsoft's identifiers so DDK documentation applies
directly; file names carry `9x` because these are not drop-in copies of the
DDK files (one type world, Win9x layout only).

### Why one "DX9 type world"

MinGW's `<d3dtypes.h>` (DX7) and `<d3d8types.h>` both clash with
`<d3d9types.h>` (duplicate enumerators), and `<d3d8types.h>` clashes with
`<d3d9types.h>` too. A HAL needs DX7 types (`D3DPRIMCAPS` in
`D3DHAL_GLOBALDRIVERDATA`), DX8 (`D3DCAPS8`) and DX9 (`D3DCAPS9`,
`D3DVERTEXELEMENT9`, `D3DQUERYTYPE`) in the same file. The real DDK had
the same problem. We include the DX9 headers plus `<d3d8caps.h>` (which
coexist cleanly) and supply the missing DX3..DX8 names ourselves in
`d3dlegacy9x.h`, each value checked against MinGW's DX7/DX8 headers in a
separate translation unit. The headers `#error` if a conflicting header was
included first, and make later `#include <ddrawi.h>`/`<d3dhal.h>`/
`<dmemmgr.h>` no-ops.

### Language and packing

Plain C, compiles with `i686-w64-mingw32-gcc -std=c99` and `-std=gnu99`
(also `-std=c11`) with `-Wall -Wextra -pedantic` clean. Anonymous unions are
written `__extension__ union` (`DDI_ANON`), which keeps the DDK member
names. No `#pragma pack`: none of the references packs these structures and
every member is naturally aligned 1/2/4-byte data, so default packing gives
the DDK layout (verified). Note that MinGW aligns `double`/64-bit members
to 8 inside structures; no DDI structure here contains one.

Deviations from the DDK spelling, all layout-neutral:
`SURFACEALIGNMENT` is a union (DDK: struct around an anonymous union);
`D3DTLVERTEX`, `D3DHVERTEX`, `D3DMATERIAL7` declare one name per DDK union
(`sx`, `dcvDiffuse`, ...) because an all-anonymous-union struct is not C99;
`DD_MULTISAMPLEQUALITYLEVELSDATA` bit-fields are `unsigned int` (DDK: `BOOL`
and `D3DMULTISAMPLE_TYPE`; same MS bit-field unit, compared bit-for-bit);
the D3D execute-buffer callback slots in `D3DHAL_CALLBACKS` are `LPVOID`.

## Verification

| Check | Command | Needs |
| --- | --- | --- |
| `hal32/ddi/tests/layout.c`: ~2000 compile-time assertions on `sizeof`/`offsetof` of every structure (ours and the public ones we rely on), built in c99 and gnu99 with `-Werror` | part of `make test` | MinGW i686 (skipped with a message otherwise) |
| Reference diff: every `sizeof`, `offsetof`, constant and GUID of our headers (3279 items, plus the `D3DRS_`/`D3DTSS_`/`D3DSAMP_`/`D3DFMT_`/caps/DirectDraw flag families of the MinGW headers we include) compared with 11 reference translation units | `make ddi-check` (~9 min) | MinGW i686, `ref/` |

How the diff works: each reference set (Wine, MinGW, ReactOS DX7 and DX9
parts, ReactOS `ddraw.h`, vmhal9x, vmdisp9x, MinGW DX7/DX8 public, Wine and
ReactOS d3d9) is compiled by a generated C file in which every number
becomes an absolute assembler symbol (`.set nvk_N, value`); `nm` reads them
back, so nothing has to run on Windows. Items a reference lacks are dropped
iteratively from the compiler's error lines; alternative spellings
(`dwWNear`, `lpReserved10`, `X_t` type names, ...) are in
`hal32/ddi/tests/ddi_extra.txt`. Understood differences are listed in
`hal32/ddi/tests/ddi_known_diffs.txt`; anything else fails the target.

Result (2026-10-24): **0 unexplained differences.** The understood ones:
`DD_RUNTIME_VERSION` (0x0902 vs DX7-era 0x0700), the DX9 widening of
`D3DFVF_POSITION_MASK`/`D3DFVF_RESERVED2`, three obsolete DirectDraw flags
that MinGW/Wine still give non-zero values (ReactOS and Microsoft: 0), and
vmdisp9x's edited DX5-era `DDRAWI_DIRECTDRAW_LCL/GBL`.

## Known gaps

Items in our headers that exist in **no** reference (written from the DX9
DDK documentation; layout plausible but unconfirmed):

1. DX9 DrawPrimitives2 structures (14 structures, 53 size/offset items):
   `D3DHAL_DP2CREATEVERTEXSHADERDECL`, `..CREATEVERTEXSHADERFUNC`,
   `..SETSTREAMSOURCE2`, `..SETSTREAMSOURCEFREQ`, `..BLT`, `..COLORFILL`,
   `..SURFACEBLT`, `..CREATEQUERY`, `..DELETEQUERY`, `..ISSUEQUERY`,
   `..RESPONSEQUERY`, `..SETRENDERTARGET2`, `..SETDEPTHSTENCIL`,
   `..GENERATEMIPSUBLEVELS`, plus the `_CONSTI`/`_CONSTB` typedefs and
   `D3DHAL_DP2SETSCISSORRECT` (= `RECT`), and the values `DP2BLT_POINT`,
   `DP2BLT_LINEAR`. The token *numbers* (71..96) are verified (ReactOS and
   vmhal9x agree).
2. DDI-only render states `D3DRENDERSTATE_EVICTMANAGEDTEXTURES` (61),
   `D3DRENDERSTATE_SCENECAPTURE` (62), `D3DRS_DELETERTPATCH` (169),
   `D3DRS_MAXVERTEXSHADERINST` (196), `D3DRS_MAXPIXELSHADERINST` (197): only
   in vmhal9x `mesa3d.c`, no header.

Single-reference items (verified, but by one source only): most DX8 DP2
structures and the legacy DX5 callback data (vmhal9x's Microsoft DDK copy);
`DX9_DDI_VERSION`, the GetDriverInfo2 replies for extended modes, adapter
group, multisample quality levels, queries and DDI version (ReactOS);
`DDSTEREOMODE` and six DirectDraw data blocks (ReactOS). Full list:
`build/ddi-check/presence.txt` after `make ddi-check`.

Not declared on purpose (non-goals or NT only): video port, motion
compensation, kernel-mode interface and colour control structures (only
their GUIDs, so the HAL can refuse them), `DDHAL_CALLBACKS` (runtime-private),
`d3dnthal.h`/`ddrawint.h` (NT), the DX3 execute-buffer data structures
(`D3DHAL_EXECUTEDATA` etc.), the Vista DX9L tokens (97+).

Gap size: **60 items with no reference at all** (14 DX9 DP2 structures =
53 size/offset items, 2 `DP2BLT_*` flags, 5 DDI-only render states).

## Pitfalls found

- MinGW/Wine `<ddraw.h>` still define `DDSCAPS_PRIMARYSURFACELEFT` (0x400),
  `DDSCAPS2_HARDWAREDEINTERLACE` (0x2) and `DDPCAPS_INITIALIZE` (0x8); in the
  Microsoft headers they are 0 (retired). Never test these names.
- ReactOS `DDRAWI_DDRAWSURFACE_MORE` has the NT-only `dmiDDrawReserved7`
  unless `WIN95` is defined; with it, `dwSurfaceHandle` would be read 8
  bytes too far. Wine/MinGW and vmhal9x (works on real 9x) use the WIN95
  layout, as we do.
- ReactOS `ddk/d3dhal.h` misspells `D3DDP2OP_SETCLIPPLANE` as
  `D3DPP2OP_SETCLIPPLANE`, defines `D3DERR_COMMAND_UNPARSED` with a trailing
  `;`, declares its own `D3DCAPS8` (clashes with `<d3d8caps.h>`), and its DX9
  part includes `<d3d9.h>` after `<d3dtypes.h>`, which cannot compile with
  the MinGW headers. It also lacks every DX8/DX9 DP2 structure.
- MinGW `<d3dhal.h>`/`<ddrawi.h>` (what vmhal9x builds on) are the DX7 Wine
  headers; vmhal9x adds the rest from Microsoft DDK copies
  (`d3dhal_ddk.h`, `ddrawi_ddk.h`), which also redefine `D3DFORMAT` and
  friends because the DX7 and DX9 public headers cannot be combined.
- vmhal9x/vmdisp9x DDK headers carry Microsoft copyright; their repository
  MIT licence does not cover them. Used as references only.
- vmdisp9x's 16-bit `DDRAWI_DIRECTDRAW_LCL/GBL` do not match the DX7+
  runtime layout (two pointers removed, wrong `cDriverName` size). drv16
  must not take those structures from vmdisp9x.

## What the headers cannot tell us

Runtime behaviour that has to be observed on the Win98 VM is collected in
[open-questions.md](open-questions.md).
