# Open questions about the Win9x DDI (to settle on the VM)

What `hal32/ddi/` headers alone cannot tell us. Each question names how to
answer it on the Windows 98 SE + DirectX 9.0c VM (a logging nv50hal.dll
build: every GetDriverInfo GUID/type, every DP2 token with its raw bytes,
every DDHAL callback with its data block, to COM1). When answered, move
the entry to the matching topic file in this directory with the date, the
runtime version and the evidence, and fix the header if needed.

Status: open unless marked otherwise (2026-10-24; updated 2026-10-30 after
the review found Microsoft-derived references: windows-rs bindings and the
Windows SDK `d3dhal.h`/`ddrawi.h` text, see `hal32/ddi/SOURCES.md`).

Partly answered 2026-11-03 for the DX7 path by `d3d-handshake.md`
(questions 4, 16, 17, 18): the GetDriverInfo order with D3D, the
buffer flags DrawPrimitives2 receives, Clear as a DP2 token, and
CreateSurfaceEx covering targets, Z, textures and the runtime's
system-memory vertex buffers. The DX8/DX9 questions wait for D7.

Partly answered 2026-11-07 by D7 (docs/hw/STATUS.md, a DX8-level driver):
DX8 applications on the 9.0c runtime send DXVERSION 0x802 (question 1)
and ask GETD3DCAPS8, GETFORMATCOUNT and GETFORMAT only (question 3: no
GETD3DCAPS9 for a DX8-level driver so far); their contexts get interface
4 and D3DTEXF filter numbers (question 12: no translation for a DX8-level
driver); CreateSurfaceEx names vertex and index buffers too, but its
locals are temporary for DX8 applications (question 18: copy what is
needed during the call); vertex and index buffers stay in system memory
without execute-buffer callbacks (question 19).

## Hand-off and versions

1. **Runtime version numbers.** (Partly answered 2026-11-02,
   `handoff.md`: `DDVERSIONINFO` arrives twice, `dwParam1` 0x930 then
   0x902; the GDI2 `dwDXVersion` values are still open.) What `DDVERSIONDATA.dwHALVersion` does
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
4. **GetDriverInfo order and refusals.** (Order of the declined GUIDs
   recorded 2026-11-02 in `handoff.md`; declining all but the
   miscellaneous callbacks leaves a working DirectDraw object.) Order of GUID queries on 9x and
   the runtime's reaction to `DDHAL_DRIVER_NOTHANDLED` versus `HANDLED` +
   `DDERR_CURRENTLYNOTAVAIL` (vmhal9x answers unknown GDI2 types with the
   latter).
5. **32-bit init entry.** What exactly is done with the return value of the
   `DD32BITDRIVERDATA.szEntryPoint` function: is it the `dwContext` of
   `DDHAL_GETDRIVERINFODATA` and `dwInstance` of
   `DDHAL_GETHEAPALIGNMENTDATA`? vmhal9x returns 1 on success.
6. **DLL placement.** (Answered as sufficient 2026-11-02, `handoff.md`:
   base 0xB0100000 with all sections shared works.) vmhal9x's README says the HAL DLL must be loaded in
   the shared arena (image base above 2 GB) with its sections marked
   `IMAGE_SCN_MEM_SHARED`, because the 16-bit driver calls into it and it
   stays loaded for all processes. Confirm, and decide the base for
   nv50hal.dll (hal32 link step).
7. **`DDHAL_SetInfo(reset)` on mode changes.** When does the 16-bit driver
   have to call it again, and does the runtime then re-query
   GetDriverInfo?

## DrawPrimitives2

8. *Layouts answered (2026-10-30):* the DX9 DP2 structures match
   windows-rs and the SDK text. Still worth recording one raw stream per DX9
   token on the VM, with known arguments, before the HAL depends on it.
   Open part: the element format of `SET*SHADERCONSTI` (4 ints per
   register?) and `SET*SHADERCONSTB` (one `BOOL` DWORD per register?).
9. **Vertex declarations.** Does `dwNumVertexElements` count the
   `D3DDECL_END()` terminator, and is the terminator present in the stream?
   (Confirmed: `D3DHAL_DP2VERTEXSHADER` is reused for
   SET/DELETE VERTEXSHADERDECL/FUNC; in SETVERTEXSHADERDECL bit 0 set marks
   a declaration handle, clear an FVF code.) DX8 part answered on the card
   (2026-11-07, d3d8test): CREATEVERTEXSHADER carries the D3DVSD_* tokens
   with D3DVSD_END() inside dwDeclSize (16 bytes for STREAM, two REGs,
   END); the runtime's handle has bit 0 set (3 for d3d8test's) and is
   the one SETVERTEXSHADER and DELETEVERTEXSHADER pass. For fixed-function
   processing it refuses SKIP and every type the FVF has no form for
   (FLOAT4/UBYTE4 colours, SHORT/UBYTE4/D3DCOLOR texture coordinates,
   SHORT4 normals) before the driver sees them. The DX9 element-count
   question stays open.
10. *Answered from documentation (2026-10-30):* see
    [dp2-responses.md](dp2-responses.md). Still open there:
    `RESPONSECONTINUE` semantics and how the 9x runtime polls.
11. *Answered from the SDK text (2026-10-30):* the runtime maps every
    `D3DSAMP_*` to a `D3DTSS_*` number for the driver; the DX9-only ones are
    `D3DTSS_SRGBTEXTURE` 29, `D3DTSS_ELEMENTINDEX` 30, `D3DTSS_DMAPOFFSET` 31
    (`d3dlegacy9x.h`). Open: how `wStage` encodes the displacement-map
    sampler and the vertex samplers (`D3DHAL_SAMPLER_MAXVERTEXSAMP` = 4).
12. **DX7 filter values.** For DX7 (and DX6) applications, do
    `D3DTSS_MAGFILTER`/`MINFILTER`/`MIPFILTER` arrive as `D3DTFG_`/`D3DTFN_`/
    `D3DTFP_` (DX7 numbering) or translated to `D3DTEXF_*`, and does that
    depend on the DX version the driver announces?
13. **World matrices.** Does `D3DDP2OP_SETTRANSFORM` carry world matrices
    as `D3DTRANSFORMSTATE_WORLD` (1, 4, 5, 6) or `D3DTS_WORLDMATRIX(n)`
    (256+n), per application DX version?
14. **DDI-only render states** (numbers confirmed by windows-rs and the SDK
    text; `D3DINFINITEINSTRUCTIONS` = 0xffffffff is the default of 196/197):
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

- *Answered on the card (2026-11-07):* **state blocks.** The DX8 runtime
  sends `D3DDP2OP_STATESET` (BEGIN, END, EXECUTE, CAPTURE, DELETE) to a
  DX8-level driver for a non-pure HAL device and expects the driver to
  record and replay them; nothing is emulated (ignoring them left
  CD3DFont's states set in every DX8.1 SDK sample). The tokens between
  BEGIN and END come in the same DP2 buffer as everything else. A
  D3DSBT_ALL block from CreateStateBlock arrives as BEGIN, about 21 KB of
  state tokens, END (d3d8test). Also: without
  `D3DPTEXTURECAPS_PROJECTED` the runtime rewrites
  `COUNT3 | PROJECTED` to `COUNT2` on hardware vertex processing (no
  divide anywhere).

## Surfaces and handles

18. **CreateSurfaceEx coverage.** Is `CreateSurfaceEx` called for every
    surface that DP2 tokens name (textures, render targets, vertex/index
    buffers, system-memory surfaces), and for DX5/DX6 applications that use
    texture handles: are `TextureCreate`/`TextureDestroy` still called?
    *Answered for DX5 (2026-11-10, Motorhead, ContextCreate interface 1):*
    `CreateSurfaceEx` is called for its render target, Z buffer, textures
    (video and system memory) and command buffers like for a DX7
    application; `TextureCreate`/`TextureDestroy` are not registered and
    nothing missed them; the texture reaches the driver as
    `D3DRENDERSTATE_TEXTUREHANDLE` carrying the surface handle (210, 158,
    74, 176 were handles its textures were created with). The
    ContextCreate data is the DX7 form too (`lpDDLcl`, `lpDDSLcl`,
    `lpDDSZLcl`): `dwhContext` is the application's interface, not the
    structure's version.
19. **Vertex and index buffers.** Which callbacks create them on 9x
    (`CreateExecuteBuffer` from `DDHAL_DDEXEBUFCALLBACKS` with
    `DDSCAPS_EXECUTEBUFFER` + `DDSCAPS2_VERTEXBUFFER`/`INDEXBUFFER`, or
    `CreateSurface`)? What does `lpGbl->dwLinearSize` hold?
20. *Answered (2026-10-30):* as of the Windows 10 SDK `ddrawi.h`, nothing
    follows `prDestRects` (`DDHAL_BLTDATA`), `dwFlags` (`DDHAL_LOCKDATA`),
    `lpVB` (`DDRAWI_DDRAWSURFACE_MORE`) or `ddsCapsMore`
    (`DDRAWI_DIRECTDRAW_GBL`) in the 9x branch. The SDK header defines
    `WIN95` itself when neither `WIN95` nor `WINNT` is set, and leaves
    `dmiDDrawReserved7` out under `WIN95`, so our layout is the 9x one.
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

## Gamma (2026-11-10, hal32/README.md "Gamma")

24. **Where DirectDraw's and Direct3D 8's gamma ramp go on 9x.** Expected:
    IDirectDrawGammaControl::SetGammaRamp and IDirect3DDevice8::
    SetGammaRamp end in GDI's device gamma, i.e. nv50.drv's DDIGammaRamp
    (ordinal 32, C1_GAMMA_RAMP); no HAL callback. To settle: `gammatest
    ddraw` / `gammatest d3d8` with nv50.drv's `DDIGammaRamp: ...` lines in
    debugcon and the VxD's `native: gamma set ...` lines: a set that
    shows up in both came that way.
25. **Which cap the 9x runtime wants.** Does DirectDraw offer
    IDirectDrawGammaControl / honour SetGammaRamp without
    `DDCAPS2_PRIMARYGAMMA` in the HAL's DDHALINFO (does it derive the cap
    from GDI's C1_GAMMA_RAMP)? Does d3d8 forward SetGammaRamp without
    `D3DCAPS2_FULLSCREENGAMMA` in the driver's D3DCAPS8? `gammatest`
    logs both caps and the outcome ("skip ..." lines without them); run
    it before and after the caps commit.
26. **The ramp at release.** Does DirectDraw put the original ramp back
    when the application releases its primary (DDRAWI_DDRAWSURFACE_MORE
    lpOriginalGammaRamp suggests so), and d3d8 at device Release; does
    DDHELP do it for a killed process? `gammatest` logs "after release
    ..." for each and runs the killed child (`gammatest crash`).
