# Open questions about the Win9x DDI (to settle on the VM)

What `hal32/ddi/` headers alone cannot tell us. Each question names how to
answer it on the Windows 98 SE + DirectX 9.0c VM (a logging nv50hal.dll
build: every GetDriverInfo GUID/type, every DP2 token with its raw bytes,
every DDHAL callback with its data block, to COM1). When answered, move
the entry to the matching topic file in this directory with the date, the
runtime version and the evidence, and fix the header if needed.

Status of everything below: open, 2026-10-24. Sources noted as "DDK docs"
are recollections of the DX9 DDK documentation, not checked text.

## Hand-off and versions

1. **Runtime version numbers.** What `DDVERSIONDATA.dwHALVersion` does
   ddraw ask/tell in `DDVERSIONINFO`, and what `dwDXVersion` arrives in
   `D3DGDI2_TYPE_DXVERSION` for DX7, DX8 and DX9 applications on the 9.0c
   runtime? (`DD_RUNTIME_VERSION` is 0x0902 in ReactOS, 0x0700 in the
   DX7-era headers.) Log both.
2. **`D3DGDI2_TYPE_GETDDIVERSION` on 9x.** Does the 9x runtime query it, and
   does it require `DX9_DDI_VERSION` = 4 (single reference: ReactOS) before
   it uses DX9 tokens and `GETD3DCAPS9`? What happens when it is refused?
3. **Caps queries per runtime.** Does a DX9-level driver still get
   `GETD3DCAPS8` (for d3d8.dll applications under the 9.0c runtime) or only
   `GETD3DCAPS9`? Are `GETEXTENDEDMODECOUNT`, `GETADAPTERGROUP`,
   `GETMULTISAMPLEQUALITYLEVELS` and `DEFER_AGP_FREES` ever sent on 9x?
4. **GetDriverInfo order and refusals.** Order of GUID queries on 9x and
   the runtime's reaction to `DDHAL_DRIVER_NOTHANDLED` versus `HANDLED` +
   `DDERR_CURRENTLYNOTAVAIL` (vmhal9x answers unknown GDI2 types with the
   latter).
5. **32-bit init entry.** What exactly is done with the return value of the
   `DD32BITDRIVERDATA.szEntryPoint` function: is it the `dwContext` of
   `DDHAL_GETDRIVERINFODATA` and `dwInstance` of
   `DDHAL_GETHEAPALIGNMENTDATA`? vmhal9x returns 1 on success.
6. **DLL placement.** vmhal9x's README says the HAL DLL must be loaded in
   the shared arena (image base above 2 GB) with its sections marked
   `IMAGE_SCN_MEM_SHARED`, because the 16-bit driver calls into it and it
   stays loaded for all processes. Confirm, and decide the base for
   nv50hal.dll (hal32 link step).
7. **`DDHAL_SetInfo(reset)` on mode changes.** When does the 16-bit driver
   have to call it again, and does the runtime then re-query
   GetDriverInfo?

## DrawPrimitives2

8. **DX9 DP2 structure layouts** (no reference has them; see
   `headers.md`, "Known gaps"). Record raw token bytes for:
   `CREATEVERTEXSHADERDECL`/`FUNC`, `SETSTREAMSOURCE2`, `SETSTREAMSOURCEFREQ`,
   `SETSCISSORRECT`, `BLT` (StretchRect), `COLORFILL`, `SURFACEBLT`
   (UpdateSurface), `CREATEQUERY`, `ISSUEQUERY`, `DELETEQUERY`,
   `SETRENDERTARGET2`, `SETDEPTHSTENCIL`, `GENERATEMIPSUBLEVELS`,
   `SET*SHADERCONSTI/B`. Use a test program per token with known
   arguments. Until then the HAL logs and rejects unexpected sizes.
9. **Vertex declarations.** Does `dwNumVertexElements` count the
   `D3DDECL_END()` terminator, and is the terminator present in the stream?
10. **Query results.** How do `D3DDP2OP_RESPONSEQUERY` /
    `RESPONSECONTINUE` work on 9x: where does the driver write responses
    (into the command buffer at `dwErrorOffset`? a separate buffer?), and how
    does the runtime poll (`GetData` → DP2 with only an ISSUEQUERY?).
11. **Sampler states without a DX8 number.** How does the runtime pass
    `D3DSAMP_SRGBTEXTURE`, `D3DSAMP_ELEMENTINDEX`, `D3DSAMP_DMAPOFFSET` in
    `D3DDP2OP_TEXTURESTAGESTATE` (TSS numbers)? Log all TSS values seen
    above 32.
12. **DX7 filter values.** For DX7 (and DX6) applications, do
    `D3DTSS_MAGFILTER`/`MINFILTER`/`MIPFILTER` arrive as `D3DTFG_`/`D3DTFN_`/
    `D3DTFP_` (DX7 numbering) or translated to `D3DTEXF_*`, and does that
    depend on the DX version the driver announces?
13. **World matrices.** Does `D3DDP2OP_SETTRANSFORM` carry world matrices
    as `D3DTRANSFORMSTATE_WORLD` (1, 4, 5, 6) or `D3DTS_WORLDMATRIX(n)`
    (256+n), per application DX version?
14. **DDI-only render states** (only in vmhal9x `mesa3d.c`):
    `D3DRENDERSTATE_SCENECAPTURE` (62) versus the `SceneCapture` callback,
    `EVICTMANAGEDTEXTURES` (61), `D3DRS_DELETERTPATCH` (169),
    `D3DRS_MAXVERTEXSHADERINST`/`MAXPIXELSHADERINST` (196/197): when are
    they sent, and with what values?
15. **`lpdwRStates`.** Must the driver mirror render state changes into the
    runtime's array (DX7 behaviour), also for DX8/DX9 contexts?
16. **Buffer swapping.** Does the 9x runtime offer
    `D3DHALDP2_SWAPVERTEXBUFFER`/`SWAPCOMMANDBUFFER`, and in which cases
    are vertices in user memory (`D3DHALDP2_USERMEMVERTICES`) versus a
    vertex buffer surface?
17. **Clear paths.** Does the DX9 runtime ever call `Clear2` once
    `D3DDP2OP_CLEAR` is supported, or only DP2?

## Surfaces and handles

18. **CreateSurfaceEx coverage.** Is `CreateSurfaceEx` called for every
    surface that DP2 tokens name (textures, render targets, vertex/index
    buffers, system-memory surfaces), and for DX5/DX6 applications that use
    texture handles: are `TextureCreate`/`TextureDestroy` still called?
19. **Vertex and index buffers.** Which callbacks create them on 9x
    (`CreateExecuteBuffer` from `DDHAL_DDEXEBUFCALLBACKS` with
    `DDSCAPS_EXECUTEBUFFER` + `DDSCAPS2_VERTEXBUFFER`/`INDEXBUFFER`, or
    `CreateSurface`)? What does `lpGbl->dwLinearSize` hold?
20. **Trailing fields.** Does the 9.0c ddraw extend `DDHAL_BLTDATA`,
    `DDHAL_LOCKDATA`, `DDRAWI_DDRAWSURFACE_MORE` or `DDRAWI_DIRECTDRAW_GBL`
    past the DX7 layout we declare? (Reads of declared fields are safe either
    way; this only matters if we want a newer field.)
21. **Lock of block-linear surfaces.** Is `DDLOCK_DISCARDCONTENTS` /
    `DDLOCK_NOOVERWRITE` passed through on 9x for DX8/9 buffer locks (the
    renaming scheme in DESIGN.md depends on it)?

## Formats and caps

22. **DX8 format list.** Does the 9x runtime require the
    `DDPF_D3DFORMAT` entries (GETFORMATCOUNT/GETFORMAT) to also appear in
    `D3DHAL_GLOBALDRIVERDATA.lpTextureFormats`, or are the two lists
    independent? What is `dwPrivateFormatBitCount` used for on 9x?
23. **Z formats.** Is `GUID_ZPixelFormats` still queried when the DX8
    format list contains `D3DFORMAT_OP_ZSTENCIL` entries?
