# DDI headers for nv50hal.dll

`hal32/ddi/` declares the Windows 9x DirectDraw and Direct3D driver
interface the 32-bit HAL DLL needs to serve the DirectX 9.0c runtime (and
through it DX3..DX8.1 applications). This document says what the headers
cover, how they are verified against the references, and which pitfalls
other headers hold; it is for whoever changes a declaration or wonders
why the HAL does not include the DDK's files. Provenance per structure is
in `hal32/ddi/SOURCES.md`; what the runtime does with the structures is in
[runtime.md](runtime.md).

Every declaration is matched by at least one reference (all but three by
a Microsoft-derived one; reviewed 2026-10-30). The hand-off, DirectDraw,
the DX7 and DX8 Direct3D paths and the legacy interfaces run through
these declarations on Windows 98 SE with the DirectX 9.0c runtime
([handoff.md](handoff.md), [d3d-handshake.md](d3d-handshake.md),
runtime.md); the DX9-only parts (DX9 DP2 tokens, GetDriverInfo2 DX9
replies, responses) are declared and not exercised, since the driver is
DX8-level.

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
`D3DVERTEXELEMENT9`, `D3DQUERYTYPE`) in the same file. The real DDK has
the same problem. The headers include the DX9 headers plus `<d3d8caps.h>`
(which coexist cleanly) and supply the missing DX3..DX8 names themselves in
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
the D3D execute-buffer callback slots in `D3DHAL_CALLBACKS` are `LPVOID`;
on the 32-bit side `DCICMD` comes from MinGW's `<dciddi.h>` (the HAL may
include it too), the 16-bit side keeps its own declaration.

Confirmed details worth knowing (windows-rs and SDK text):
`D3DHAL_DP2SETSCISSORRECT` is `typedef RECT`; the four
`SET{VERTEX,PIXEL}SHADERCONST{I,B}` structures are typedefs of
`D3DHAL_DP2SET{VERTEX,PIXEL}SHADERCONST`; `D3DHAL_DP2VERTEXSHADER` is reused
for SET/DELETE VERTEXSHADERDECL and FUNC (in SETVERTEXSHADERDECL bit 0 set
marks a declaration handle, clear an FVF code); the DX5 draw data blocks
carry `dwFVFControl` (union with `VertexType`, and in place of
`D3DHAL_DRAWPRIMITIVESDATA.dwReserved`). DX9 query results come back through
`D3DHAL_DP2RESPONSE` (a summary of the documentation is archived in
[docs/history/dp2-responses.md](../history/dp2-responses.md)).

## Verification

| Check | Command | Needs |
| --- | --- | --- |
| `hal32/ddi/tests/layout.c`: 1600 generated compile-time `sizeof`/`offsetof` assertions (212 structures, ours and the public ones we rely on) plus 16 hand-computed ones | part of `make test` | MinGW i686 (skipped with a message otherwise) |
| `hal32/ddi/tests/values.c`: 1693 constants and 20 GUIDs (byte by byte), so a changed token, flag or GUID breaks `make test` | part of `make test` | MinGW i686 |
| `hal32/ddi/tests/handoff16.c`: `ddhandoff9x.h` with Open Watcom `wcc -ml -zp2` and `wcc386` | part of `make test` | Open Watcom (skipped otherwise) |
| Reference diff: every `sizeof`, `offsetof`, constant and GUID of our headers (3292 items, including the `D3DRS_`/`D3DTSS_`/`D3DSAMP_`/`D3DFMT_`/caps/DirectDraw flag families of the MinGW headers we include) against 12 reference translation units | `make ddi-check` (~11 min) | MinGW i686, `ref/` incl. `ref/windows-rs` (`tools/gen/fetch-refs.sh`) |

How the diff works: each reference set (Wine, MinGW, ReactOS DX7 and DX9
parts, ReactOS `ddraw.h`, vmhal9x, vmdisp9x, windows-rs, MinGW DX7/DX8
public, Wine and ReactOS d3d9) is compiled by a generated C file in which
every number becomes an absolute assembler symbol (`.set nvk_N, value`);
`nm` reads them back, so nothing has to run on Windows. windows-rs (Rust
bindings Microsoft generates from the SDK/WDK headers) is first turned into
a C header by `tools/gen/rs2c.py`. Items a reference lacks are dropped
iteratively from the compiler's error lines; alternative spellings
(`dwWNear`, `lpReserved10`, `X_t` type names, ...) are in
`hal32/ddi/tests/ddi_extra.txt`. Understood differences are listed in
`ddi_known_diffs.txt`, and the items no reference has in
`ddi_noref_expected.txt`; anything else fails the target, so coverage
cannot shrink silently (a renamed structure would appear as a new
no-reference item).

Result (2026-10-30): **0 unexplained differences.** windows-rs: 3065 items
equal, 20/20 GUIDs, differences only the three retired `ddraw.h` flags.
The independent review also compared against the Windows SDK 10.0.16299
`um/d3dhal.h`, `um/ddrawi.h`, `shared/dciddi.h` text (tpn/winsdk-10 @
9b69fd26; reference only, not fetched): 3271 of 3279 items equal, none
different. The understood differences: `DD_RUNTIME_VERSION` (0x0902 vs
DX7-era 0x0700), the DX9 widening of `D3DFVF_POSITION_MASK`/
`D3DFVF_RESERVED2`, three obsolete DirectDraw flags that MinGW/Wine still
give non-zero values (ReactOS and Microsoft: 0), and vmdisp9x's edited
DX5-era `DDRAWI_DIRECTDRAW_LCL/GBL`.

## Coverage

Every item is found in at least one compiled reference except three:
`D3DTSS_SRGBTEXTURE` (29), `D3DTSS_ELEMENTINDEX` (30), `D3DTSS_DMAPOFFSET`
(31), which only the SDK `d3dhal.h` text has (win32metadata drops those
macros). The DX9 DP2 structures, `DP2BLT_*`, `D3DHAL_DP2RESPONSE` and the
DDI-only render states (61, 62, 169, 196, 197) are matched by windows-rs and
the SDK text. Items with a single compiled reference are now mostly
"windows-rs plus one other"; `build/ddi-check/presence.txt` lists the
references per item after `make ddi-check`.

Not declared on purpose (non-goals or NT only): video port, motion
compensation, kernel-mode interface and colour control structures (only
their GUIDs, so the HAL can refuse them), `DDHAL_CALLBACKS` (runtime-private),
`d3dnthal.h`/`ddrawint.h` (NT), the DX3 execute-buffer data structures
(`D3DHAL_EXECUTEDATA` etc.), the Vista DX9L tokens (97+).

Behaviour rather than declarations (the element format of
`SET*SHADERCONSTI/B`, whether `dwNumVertexElements` counts `D3DDECL_END`,
both DX9 only) is in [questions-settled.md](questions-settled.md);
behaviour that is settled is in [runtime.md](runtime.md).

## Pitfalls found

- MinGW/Wine `<ddraw.h>` still define `DDSCAPS_PRIMARYSURFACELEFT` (0x400),
  `DDSCAPS2_HARDWAREDEINTERLACE` (0x2) and `DDPCAPS_INITIALIZE` (0x8); in the
  Microsoft headers they are 0 (retired). Never test these names.
- ReactOS `DDRAWI_DDRAWSURFACE_MORE` has the NT-only `dmiDDrawReserved7`
  unless `WIN95` is defined; with it, `dwSurfaceHandle` would be read 8
  bytes too far. Wine/MinGW and vmhal9x (works on real 9x) use the WIN95
  layout, as we do; so does the SDK `ddrawi.h` by default (it defines
  `WIN95` itself when neither `WIN95` nor `WINNT` is set).
- **MinGW GCC predefines `WINNT=1`** (`i686-w64-mingw32-gcc -dM -E`), so any
  Microsoft-derived `ddrawi.h` compiled with MinGW silently takes the NT
  branch (+8 bytes at `dwSurfaceHandle` and after) unless `WIN95` is
  defined. Our header has no such switch; the reference checks define
  `WIN95` explicitly.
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

## What the headers cannot tell

Runtime behaviour observed on Windows 98 SE is in [runtime.md](runtime.md);
the numbered questions, settled and open, are in
[questions-settled.md](questions-settled.md).
