# DDI header provenance

Everything in `hal32/ddi/` was written for nvlegacy (MIT). No Wine, ReactOS
or Microsoft text (code or comments) was copied; names, numeric values and
structure layouts are interface facts of the Microsoft DDK and were checked
against the references below. The check is mechanical: `make ddi-check`
(`tools/gen/ddi_layout_check.sh` → `hal32/ddi/tests/ddi_layout.py`) compiles
every reference with the MinGW i686 compiler and compares every `sizeof`,
`offsetof`, constant and GUID that our headers declare. The per-item result
(which reference has the item) is written to `build/ddi-check/presence.txt`.

## References

| Tag | What | Revision | Licence | How it is used |
| --- | --- | --- | --- | --- |
| `wine` | `ref/wine/include/ddrawi.h`, `d3dhal.h`, `ddraw.h` (DX7 DDI, Ove Kaaven 2001) | wine-mirror 840a939 | LGPL-2.1 | layout/value reference only |
| `mingw` | MinGW-w64 `<ddrawi.h>`, `<d3dhal.h>`, `<dciddi.h>` (the Wine headers as shipped by MinGW) | mingw-w64 11.0.1 (Ubuntu `mingw-w64-i686-dev 11.0.1-3build1`) | LGPL-2.1 (ddrawi/d3dhal), public domain (dciddi) | reference only; **not** included by our headers |
| `ros7` | `ref/reactos/sdk/include/psdk/ddrawi.h` (+`dvp.h`, `ddkernel.h`, `dmemmgr.h`) and `ddk/d3dhal.h`, compiled with `WIN95` | reactos b44f5ce | LGPL-2.1 | reference only |
| `ros9` | ReactOS `ddk/d3dhal.h` with `DIRECT3D_VERSION 0x900` (its DX9 GetDriverInfo2 part) | reactos b44f5ce | LGPL-2.1 | reference only |
| `rosdd` | ReactOS `psdk/ddraw.h` | reactos b44f5ce | LGPL-2.1 | cross-check of MinGW `<ddraw.h>` |
| `vmh` | `ref/vmhal9x/ddrawi_ddk.h`, `d3dhal_ddk.h` on top of MinGW `<ddrawi.h>` | vmhal9x 8bc480e | repository MIT, **but** `d3dhal_ddk.h` carries "Copyright (C) 1995-1997 Microsoft Corporation" and `ddrawi_ddk.h` is Microsoft DDK text | reference only (see "Licence finding") |
| `vmd` | `ref/vmdisp9x/ddk/ddrawi.h` (+`dmemmgr.h`), the 16-bit driver's DX5-era DDK copy, compiled 32-bit with a small type prelude | vmdisp9x 767761d | repository MIT; file is Microsoft DDK text without a notice | reference only |
| `dx7` | MinGW `<d3dtypes.h>`, `<d3dcaps.h>` | mingw-w64 11.0.1 | LGPL-2.1 (Wine) | values for `d3dlegacy9x.h` |
| `dx8` | MinGW `<d3d8types.h>`, `<d3d8caps.h>` | mingw-w64 11.0.1 | LGPL-2.1 (Wine) | values for `d3dlegacy9x.h` |
| `wine9` | Wine `d3d9types.h`, `d3d9caps.h`, `d3d8caps.h` | 840a939 | LGPL-2.1 | cross-check of the MinGW DX9 headers we include |
| `ros9t` | ReactOS `psdk/d3d9types.h`, `d3d9caps.h` | b44f5ce | LGPL-2.1 | cross-check of the MinGW DX9 headers we include |

Included directly (system headers, not copied): MinGW-w64 `<windows.h>`,
`<ddraw.h>`, `<d3d9types.h>`, `<d3d9caps.h>`, `<d3d8caps.h>`. They are
LGPL-2.1 Wine headers; using them through `#include` for the public
interface is the same as any MinGW program does.

### Licence finding

vmhal9x and vmdisp9x are MIT at repository level, but their DDK headers are
copies of Microsoft DDK files (`d3dhal_ddk.h` still has the Microsoft
copyright banner; `ddrawi_ddk.h` and `vmdisp9x/ddk/ddrawi.h` contain the
DDK's original comments). The MIT grant cannot cover those files, so they
were used **only as layout/value references**, exactly like Wine and
ReactOS. Nothing was copied from them. They are nevertheless the strongest
references: they are the actual DDK declarations and vmhal9x works on real
Windows 9x runtimes up to DDI 8.

## Groups

"Agree" means every `sizeof`/`offsetof`/value of the group was equal in each
listed reference (apart from the entries under "Differences").

### `ddhandoff9x.h`

| Group | Agree | Notes |
| --- | --- | --- |
| `DCICOMMAND` sub-codes `DDCREATEDRIVEROBJECT` .. `DDVERSIONINFO` | wine, mingw, ros7, vmh | also used with these values in vmdisp9x `control.c` |
| `DD_VERSION`, `DD_HAL_VERSION`, `DCI_VERSION`, `QUERYESCSUPPORT` | wine, mingw, ros7, vmh, vmd | |
| `DCICMD` | wine, mingw, ros7, vmh, vmd | MinGW's `<dciddi.h>` version is used when included first |
| `DD32BITDRIVERDATA`, `DDVERSIONDATA` | wine, mingw, ros7, vmh, vmd | |
| `DD_RUNTIME_VERSION` | ros7 (0x0902) | wine/mingw/vmh/vmd say 0x0700 (DX7 headers); see open questions |
| `MAX_DRIVER_NAME`, `DDUNSUPPORTEDMODE`, DLL names | wine, mingw, ros7 | |

### `ddrawi9x.h`

| Group | Agree | Notes |
| --- | --- | --- |
| `DDHALMODEINFO`, `DDMODEINFO_*` | wine, mingw, ros7, vmh, vmd | |
| `VIDMEM`, `VIDMEMINFO`, `VIDMEM_*`, `HEAPALIAS(INFO)` | wine, mingw, ros7, vmh, vmd | |
| `SURFACEALIGNMENT`, `HEAPALIGNMENT` | ros7, vmh, vmd | declared as a union instead of a struct around an anonymous union; same layout and member names |
| `DDCORECAPS`, `DDNONLOCALVIDMEMCAPS` | wine, mingw, ros7, vmh, vmd | |
| `DDMORESURFACECAPS` | ros7, vmh | |
| `DDSTEREOMODE` | ros7 | single reference |
| `DDHAL_DDCALLBACKS`, `..SURFACECALLBACKS`, `..PALETTECALLBACKS`, `..EXEBUFCALLBACKS` and their `*_CB32_*` flags | wine, mingw, ros7, vmh, vmd | |
| `DDHAL_DDMISCELLANEOUSCALLBACKS`, `..MISCELLANEOUS2CALLBACKS`, flags | wine, mingw, ros7, vmh, vmd | |
| `DDHAL_GETDRIVERINFODATA` | wine, mingw, ros7, vmh | |
| `DDHALINFO`, `DDHALINFO_*`, `DDHALDDRAWFNS` | wine, mingw, ros7, vmh, vmd | |
| Callback data: CreateSurface, CanCreateSurface, DestroySurface, Flip, Lock, Unlock, Blt, SetPalette, SetEntries, DestroyPalette, CreatePalette, SetMode, SetExclusiveMode, DestroyDriver, UpdateOverlay | wine, mingw, ros7, vmh | |
| GetBltStatus, GetFlipStatus, WaitForVerticalBlank, SetColorKey, AddAttachedSurface, GetAvailDriverMemory, GetHeapAlignment, CreateSurfaceEx, GetDriverState, DestroyDDLocal | ros7, vmh | |
| GetScanLine, SetClipList, FlipToGDISurface, DrvSetColorKey, SetOverlayPosition, UpdateNonLocalHeap | ros7 | single reference |
| `DDRAWI_DIRECTDRAW_INT/LCL/GBL`, `DDRAWILCL_*`, `DDRAWI_*` | wine, mingw, ros7, vmh | vmd differs (see below) |
| `DDRAWI_DDRAWSURFACE_INT/LCL/GBL/GBL_MORE/MORE`, `DDRAWISURF*_*` | wine, mingw, ros7 (`WIN95`), vmh | `_MORE` is the WIN95 layout: without `dmiDDrawReserved7`; ReactOS adds it for NT |
| `DDRAWI_DDRAWPALETTE_INT/LCL/GBL`, `DDRAWIPAL_*` | wine, mingw, ros7, vmh | |
| `DDRAWI_DDRAWCLIPPER_INT` | ros7 | |
| `IUNKNOWN_LIST`, `PROCESS_LIST`, `ATTACHLIST`, `ACCESSRECTLIST`, `DBLNODE` | wine, mingw, ros7, vmh (+vmd for PROCESS_LIST, DBLNODE) | |
| `DDPF_D3DFORMAT`, `DDPF_NOVEL_TEXTURE_FORMAT`, `D3DFORMAT_OP_*` | ros7, vmh | `D3DFORMAT_OP_DMAP` only in vmh |
| `DDHAL_PLEASEALLOC_*`, `DDWAITVB_I_TESTVB`, `DDSCAPS_EXECUTEBUFFER`, `DDSCAPS2_VERTEXBUFFER/COMMANDBUFFER/INDEXBUFFER`, `ROP_HAS_*` | ros7, vmh (+wine/mingw for some) | |
| GetDriverInfo GUIDs (20) | ros7 (all 20), vmh (16), wine/mingw (10) | all equal |

### `d3dlegacy9x.h`

| Group | Agree | Notes |
| --- | --- | --- |
| `D3DTLVERTEX`, `D3DHVERTEX`, `D3DLIGHT7`, `D3DMATERIAL7` | dx7, wine, mingw, ros7, vmh | only one member name of each DDK union is declared |
| `D3DTRANSFORMCAPS`, `D3DLIGHTINGCAPS`, `D3DPRIMCAPS` | dx7, wine, mingw, ros7, vmh | |
| DX3..DX7-only caps bits (`D3DDD_*`, `D3DPSHADECAPS_*`, `D3DPTBLENDCAPS_*`, ...) | dx7 | 70 constants |
| `D3DRENDERSTATE_*` legacy numbers, `D3DTBLEND_*`, `D3DFILTER_*`, `D3DANTIALIAS_*`, `D3DTFG/TFN/TFP_*`, `D3DTRANSFORMSTATE_*`, `D3DVT_*` | dx7 | |
| DX8-only `D3DRS_*`, DX8 sampler `D3DTSS_*` | dx8 (and dx7 for 12..21) | |

### `d3dhal9x.h`

| Group | Agree | Notes |
| --- | --- | --- |
| `D3DDEVICEDESC_V1`, `D3DHAL_GLOBALDRIVERDATA`, `D3DHAL_D3DEXTENDEDCAPS` (+ DX5/DX6 sizes) | wine, mingw, ros7, ros9, vmh | sizes 172 / 192 / 116 (36, 84 for V5/V6 = vmh's `..CAPS5/6`) |
| `D3DHAL_CALLBACKS` | wine, mingw, ros7, ros9, vmh | execute-buffer slots typed `LPVOID` (Wine names them `lpReserved10..21`) |
| ContextCreate/Destroy/DestroyAll, SceneCapture, SetRenderTarget data | wine, mingw, ros7, ros9, vmh | |
| Texture{Create,Destroy,Swap,GetSurf}, Clear, DrawOne(Indexed)Primitive, DrawPrimitives, DrawPrimCounts data | vmh | single reference |
| `D3DHAL_CALLBACKS2/3`, flags | wine, mingw, ros7, ros9, vmh | |
| `D3DHAL_CLEAR2DATA`, `VALIDATETEXTURESTAGESTATEDATA` | vmh (+ros7) | |
| `D3DHAL_DRAWPRIMITIVES2DATA`, `D3DHALDP2_*` | wine, mingw, ros7, ros9, vmh | |
| `D3DERR_COMMAND_UNPARSED` | vmh | ReactOS defines it with a trailing `;` (not usable as an expression); Wine lacks it |
| `D3DDP2OP_*` 1..44 and the DX6/DX7 `D3DHAL_DP2*` structures | wine, mingw, ros7, ros9, vmh | `D3DDP2OP_EXT`, `RESERVED0`, `SETCLIPPLANE` and `D3DHAL_DP2EXT/SETCLIPPLANE` only in vmh; ReactOS spells the token `D3DPP2OP_SETCLIPPLANE` |
| `D3DDP2OP_*` 45..96 (DX8, DX9) | ros9, vmh (vmh compiled with `DIRECT3D_VERSION 0x900`) | identical numbering in both |
| DX8 `D3DHAL_DP2*` (shaders, streams, indices, draw, patches, volume/buffer blt, multiply transform, dirty rect/box) | vmh | single reference (MS DDK copy) |
| **DX9 `D3DHAL_DP2*`** (vertex decl/func, stream source 2, freq, scissor, BLT, COLORFILL, SURFACEBLT, queries, render target 2, depth stencil, mip sublevels) and `DP2BLT_*` | **none** | UNVERIFIED, written from the DX9 DDK documentation; see `docs/ddi/headers.md` |
| `D3DRENDERSTATE_EVICTMANAGEDTEXTURES/SCENECAPTURE`, `D3DRS_DELETERTPATCH`, `D3DRS_MAX{VERTEX,PIXEL}SHADERINST` | vmhal9x `mesa3d.c` (not a header) | single reference |
| `D3DSTATESET*`, `D3DHAL_SETLIGHT_*`, `D3DTSS_TEXTUREMAP`, `RTPATCHFLAG_*`, `D3DDEVCAPS_HW*BUFFER`, `SUBVOLUMELOCK` | ros7/ros9 and/or vmh | `D3DHAL_STATESETCREATE` only vmh |
| `DD_GETDRIVERINFO2DATA`, `D3DGDI2_MAGIC`, all `D3DGDI2_TYPE_*` | ros9, vmh | |
| GetDriverInfo2 replies: FORMATCOUNT, FORMAT, DXVERSION, DEFERRED_AGP_AWARE, FREE_DEFERRED_AGP | ros9, vmh | |
| GETEXTENDEDMODECOUNT/MODE, GETADAPTERGROUP, MULTISAMPLEQUALITYLEVELS, GETD3DQUERYCOUNT, GETD3DQUERY, GETDDIVERSION | ros9 | single reference; `DD_MULTISAMPLEQUALITYLEVELSDATA` bit-fields compared bit-for-bit |
| `DX9_DDI_VERSION` = 4 | ros9 | single reference |

### Public MinGW headers we include

`D3DCAPS8`, `D3DCAPS9`, `D3DVSHADERCAPS2_0`, `D3DPSHADERCAPS2_0`,
`D3DVERTEXELEMENT9`, `D3DBOX`, `D3DRANGE`, `D3DDISPLAYMODE`, `D3DLIGHT9`,
`D3DMATERIAL9`, patch info, and the `D3DRS_`, `D3DTSS_`, `D3DSAMP_`,
`D3DFMT_`, `D3DDECL*`, `D3DQUERYTYPE_`, caps-bit families: equal in wine9 and
ros9t (and dx8 where present). `DDPIXELFORMAT` (incl. `dwOperations`,
`MultiSampleCaps`, `dwPrivateFormatBitCount`), `DDSURFACEDESC(2)`, `DDSCAPS*`,
`DDBLTFX`, `DDOVERLAYFX`, `DDCOLORKEY`, `DDGAMMARAMP`, `DDCOLORCONTROL` and the
DirectDraw flag families: equal in wine, ros7, vmh, rosdd (and vmd where present).

## Differences

All are listed with reasons in `tests/ddi_known_diffs.txt`; `make ddi-check`
fails on any other difference.

- `DD_RUNTIME_VERSION`: 0x0902 here and in ReactOS, 0x0700 in the DX7-era
  Wine/MinGW headers and in vmdisp9x. Version-dependent, not a layout issue.
- `D3DFVF_POSITION_MASK`, `D3DFVF_RESERVED2`: public DX9 values (XYZW) differ
  from DX7/DX8. We use the DX9 values; DX7-era FVFs never set the new bits.
- `DDSCAPS_PRIMARYSURFACELEFT`, `DDSCAPS2_HARDWAREDEINTERLACE`,
  `DDPCAPS_INITIALIZE`: MinGW/Wine `<ddraw.h>` keep obsolete non-zero values;
  ReactOS and the Microsoft DDK copy in vmdisp9x define them as 0. Do not
  use these names.
- vmdisp9x `DDRAWI_DIRECTDRAW_LCL` drops `pUnkOuter` and `pD3DIUnknown`;
  its `DDRAWI_DIRECTDRAW_GBL` has a 32-byte `cDriverName` where DX7 has
  `cObsolete[12]` and ends at DX5A. Every other reference agrees with us;
  vmdisp9x's offsets after those fields are wrong for the DX7+ runtime.

## Regenerating

    make ddi-check                                        # needs ref/ and MinGW
    python3 hal32/ddi/tests/ddi_layout.py layout --out hal32/ddi/tests/layout.c

`layout.c` is generated from the headers and committed (CLAUDE.md rule 4);
regenerate it only together with a clean `make ddi-check`.
