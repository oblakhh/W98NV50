# Open questions about the Win9x DDI

What the `hal32/ddi/` headers cannot tell and the VM has not yet shown:
runtime behaviour on Windows 98 SE with the DirectX 9.0c runtime. Each
question names how to settle it (usually a logging nv50hal.dll build:
every GetDriverInfo GUID/type, every DP2 token, every DDHAL callback with
its data block, to the log). When one is settled, the answer goes into
[runtime.md](runtime.md) (or a topic file of this directory) with the date
and the evidence, and the header is fixed if needed.

Numbers are stable: code and other documents cite them ("open-questions.md
19"). A settled question keeps its number with a one-line pointer to the
answer.

Sources besides the VM: the Microsoft-derived references (windows-rs
bindings and the Windows SDK `d3dhal.h`/`ddrawi.h` text,
`hal32/ddi/SOURCES.md`), reviewed 2026-10-30.

## Hand-off and versions

1. **Runtime version numbers.** Known: `DDVERSIONINFO` arrives twice,
   `dwParam1` 0x930 then 0x902 (handoff.md); DX8 applications send
   `D3DGDI2_TYPE_DXVERSION` 0x802 (runtime.md §3). Open: the
   `dwDXVersion` DX7 and DX9 applications send on the 9.0c runtime, if
   they send one (`DD_RUNTIME_VERSION` is 0x0902 in ReactOS, 0x0700 in the
   DX7-era headers). The HAL logs every DXVERSION.
2. **`D3DGDI2_TYPE_GETDDIVERSION` on 9x.** DX8 applications do not send it
   to a DX8-level driver (2026-11-07). Open: do DX9 applications, and does
   the runtime require `DX9_DDI_VERSION` = 4 (single reference: ReactOS)
   before it uses DX9 tokens and `GETD3DCAPS9`? What happens when it is
   refused?
3. **Caps queries per runtime.** A DX8-level driver gets `GETD3DCAPS8`
   only, and `GETMULTISAMPLEQUALITYLEVELS` was not sent during the FSAA
   runs (runtime.md §3). Open: does a DX9-level driver still get
   `GETD3DCAPS8` (for d3d8.dll applications) or only `GETD3DCAPS9`? Are
   `GETEXTENDEDMODECOUNT`, `GETADAPTERGROUP` and `DEFER_AGP_FREES` ever sent
   on 9x?
4. **Refusals.** The GetDriverInfo order is recorded (runtime.md §3), and
   the runtime carries on when GetDriverInfo2 types are answered HANDLED +
   `DDERR_CURRENTLYNOTAVAIL` (the HAL's answer, as vmhal9x's). Open: its
   reaction to `DDHAL_DRIVER_NOTHANDLED` for a GetDriverInfo2 type.
5. **32-bit init entry.** What exactly is done with the return value of
   the `DD32BITDRIVERDATA.szEntryPoint` function (`DriverInit` returns 1,
   as vmhal9x does): is it the `dwContext` of `DDHAL_GETDRIVERINFODATA` and
   the `dwInstance` of `DDHAL_GETHEAPALIGNMENTDATA`?
6. **DLL placement.** Settled as sufficient (runtime.md §2: base
   0xB0100000, every section shared). Left: whether a private-arena base
   fails; not worth a test.
7. *Settled:* `SetInfo(reset = TRUE)` at the end of every mode change; the
   runtime then re-queries three GUIDs and DCI command 1 (runtime.md §2).

## DrawPrimitives2

8. **DX9 token details.** The DX9 DP2 layouts match windows-rs and the SDK
   text (2026-10-30). Open: the element format of `SET*SHADERCONSTI` (4
   ints per register?) and `SET*SHADERCONSTB` (one `BOOL` DWORD per
   register?), and one raw stream per DX9 token with known arguments.
9. **Vertex declarations, DX9.** The DX8 form is settled (runtime.md §6:
   `D3DVSD_END()` inside `dwDeclSize`, handle bit 0 set,
   `D3DHAL_DP2VERTEXSHADER` reused, the types refused for fixed function).
   Open: does `dwNumVertexElements` count the `D3DDECL_END()` terminator,
   and is the terminator in the stream?
10. **Responses.** Answered from documentation in
    [dp2-responses.md](dp2-responses.md). Open there: what
    `RESPONSECONTINUE` asks of the runtime, and how the 9x runtime polls.
11. **Sampler encoding.** The runtime maps every `D3DSAMP_*` to a
    `D3DTSS_*` number (SDK text; the DX9-only ones are
    `D3DTSS_SRGBTEXTURE` 29, `D3DTSS_ELEMENTINDEX` 30,
    `D3DTSS_DMAPOFFSET` 31). Open: how `wStage` encodes the
    displacement-map sampler and the vertex samplers
    (`D3DHAL_SAMPLER_MAXVERTEXSAMP` = 4).
12. *Settled:* DX7 contexts send DX7 filter numbers, DX8 contexts
    `D3DTEXF_*` (runtime.md §5). Untested: DX8 applications on a DX7-level
    driver.
13. **World matrices.** Does `D3DDP2OP_SETTRANSFORM` carry world matrices
    as `D3DTRANSFORMSTATE_WORLD` (1, 4, 5, 6) or `D3DTS_WORLDMATRIX(n)`
    (256 + n), per application DX version? Sega Bass Fishing sends the
    DX6 numbers (type 1 WORLD, 3 PROJECTION); the HAL accepts both forms.
14. **DDI-only render states** (numbers confirmed by windows-rs and the SDK
    text; `D3DINFINITEINSTRUCTIONS` = 0xffffffff is the default of
    196/197): `D3DRENDERSTATE_SCENECAPTURE` (62) versus the `SceneCapture`
    callback, `EVICTMANAGEDTEXTURES` (61), `D3DRS_DELETERTPATCH` (169),
    `D3DRS_MAXVERTEXSHADERINST`/`MAXPIXELSHADERINST` (196/197): when are
    they sent, and with what values?
15. **`lpdwRStates`.** Must the driver mirror render state changes into the
    runtime's array (DX7 behaviour), also for DX8/DX9 contexts? The HAL
    does not mirror them, and nothing in the DX7 or DX8 samples or the
    games has visibly missed it.
16. **Buffer swapping.** The DX7 path offers `SWAPCOMMANDBUFFER`,
    `SWAPVERTEXBUFFER` and `REQVERTEXBUFSIZE` (flags 0x8, 0xc, 0x1c); a
    driver that swaps nothing is accepted (runtime.md §6). Vertices come
    from a vertex buffer surface for the DX7 samples and from user memory
    (`D3DHALDP2_USERMEMVERTICES`) for DX8's DrawPrimitiveUP. Open: when a
    DX6/7 application gets user-memory vertices (Sega Bass Fishing's flags
    0x9 say so, its trace notes say vertex-buffer surfaces), what the
    runtime gains when the driver swaps (fewer copies?), and what it
    expects in `dwVertexLength` / `dwReqVertexBufSize` then.
17. **Clear paths.** *Settled for DX3 to DX8 (2026-11-17):* the DP2
    `CLEAR` token only, from every interface: DX7, the DX6/DX5 viewports'
    Clear2 and Clear, the DX3 viewport's Clear, D3D8 (runtime.md §5, §6);
    neither `Clear2` nor D3DCallbacks2's `Clear` nor `SetRenderTarget` is
    called. Open: a DX9 application's clear (none run with the log on).

## Surfaces and handles

18. *Settled:* CreateSurfaceEx covers render targets, Z buffers, textures,
    command and vertex buffers for every interface, DX5 included;
    `TextureCreate`/`TextureDestroy` are not needed and the texture handle
    is the surface handle (runtime.md §7, §9).
19. **Vertex and index buffers with the D3DBuffer callbacks.** Without
    them (the HAL's state) DX8 buffers stay in the runtime's system memory
    and the driver sees no Lock (runtime.md §6). Open: with
    `DDHAL_DDEXEBUFCALLBACKS` registered, which callbacks create them
    (`CreateExecuteBuffer` with `DDSCAPS_EXECUTEBUFFER` +
    `DDSCAPS2_VERTEXBUFFER`/`INDEXBUFFER`, or `CreateSurface`), what
    `lpGbl->dwLinearSize` holds, and whether the DX8 runtime's Locks then
    reach the driver.
20. *Settled from the SDK text (2026-10-30):* nothing follows `prDestRects`
    (`DDHAL_BLTDATA`), `dwFlags` (`DDHAL_LOCKDATA`), `lpVB`
    (`DDRAWI_DDRAWSURFACE_MORE`) or `ddsCapsMore` (`DDRAWI_DIRECTDRAW_GBL`)
    in the 9x branch; the layout is the `WIN95` one (headers.md).
21. **Lock of buffers.** Are `DDLOCK_DISCARDCONTENTS` /
    `DDLOCK_NOOVERWRITE` passed through on 9x for DX8/9 buffer locks (the
    renaming scheme in DESIGN.md depends on it)? Needs 19 first.

## Formats and caps

22. **DX8 format list.** Must the `DDPF_D3DFORMAT` entries
    (GETFORMATCOUNT/GETFORMAT) also appear in
    `D3DHAL_GLOBALDRIVERDATA.lpTextureFormats`, or are the two lists
    independent? What is `dwPrivateFormatBitCount` used for on 9x? (The HAL
    keeps both lists in step, so nothing has shown it.)
23. **Z formats.** Is `GUID_ZPixelFormats` still queried when the DX8 format
    list contains `D3DFORMAT_OP_ZSTENCIL` entries? Not recorded since the
    driver became DX8-level.

## Gamma

24. *Settled (2026-11-10):* DirectDraw's and Direct3D 8's ramps end in
    GDI's device gamma, nv50.drv's `DDIGammaRamp` (runtime.md §11).
25. **Which caps the runtimes want.** gammatest passed (0 failures, 0
    skips) with `DDCAPS2_PRIMARYGAMMA` and `D3DCAPS2_FULLSCREENGAMMA` set
    (the native path sets them, `hal32/vxd.c` `hal_gamma`). Open: does
    DirectDraw offer `IDirectDrawGammaControl` and honour `SetGammaRamp`
    without the cap (deriving it from GDI's `C1_GAMMA_RAMP`), and does d3d8
    forward `SetGammaRamp` without it? gammatest logs "skip ..." lines
    without the caps; a run on the VBE path, where the caps are off, tells.
    (Settled on the way: Win98's GDI passes ramps far from the identity
    through, runtime.md §11.)
26. **The ramp at release.** Settled for DirectDraw: it puts the identity
    back itself when the application releases its primary (2026-11-10).
    Open: whether d3d8 does at device Release, and whether DDHELP does for
    a killed process (the VxD's own reset at process death put the
    identity back 203 ms after the kill, which hides DDHELP's part).

## State blocks

*Settled (2026-11-07, 2026-11-10):* the DX8 runtime sends STATESET to the
driver and emulates nothing; MultiplyTransform is never recorded; CAPTURE
refreshes shader constants (runtime.md §6).

## Raised since

27. **ContextCreate's interface numbers.** `hal32/d3d/context.c` documents
    `dwhContext` as 5 DX9, 4 DX8, 3 DX7, 2 DX6, 1 DX5, 0 DX3 (after
    vmhal9x). Observed: 1 for Motorhead (DX5), 3 for DX7 applications, 4
    for DX8 ones, and 3 for Sega Bass Fishing, recorded as an
    IDirect3DDevice3 (DX6) application that receives untransformed
    vertices, SETTRANSFORM and SETLIGHT on the T&L HAL (STATUS 2026-11-13).
    `shader/frontend/FF.md` §8 and docs/history/open-points-2026-11-13.md §3 say DX6-and-older
    interfaces get no hardware T&L. Either Bass Fishing is a DX7
    application, or a DX6 interface gets 3 and T&L. Settle with the HAL
    log's `ContextCreate` line for `d3dtest legacy`'s L3 scenes (certainly
    IDirect3DDevice3) and L2 scenes (IDirect3DDevice2).
28. **DX9 applications on a DX8-level driver.** Which tokens reach the
    driver for a d3d9 application's vs_1_1/ps_1_1 (CREATEVERTEXSHADER with
    the declaration and code, nothing, or a failure)? Are `dcl` tokens
    stripped? Is `GETD3DCAPS9` needed? Settle with docs/plans/phase6-plan.md P6:
    a d3d9 build of a d3d8test scene. Whether Max Payne 2 calls d3d8.dll or
    d3d9.dll is not recorded.
29. **PresentationIntervals.** Answered 2026-11-15: d3d8 keys on
    `DDCAPS2_FLIPINTERVAL` and `DDCAPS2_FLIPNOVSYNC` in the driver's
    D3DCAPS8.Caps2 (runtime.md section 4); the HAL sets them.
30. **Legacy state translation.** Which of TEXTUREMAPBLEND's values and the
    DX5 filter and address states the runtime translates into stage states
    itself (it did MODULATE for Motorhead). Both paths work; the HAL logs
    `legacy:` lines that tell.
31. **Colour keys on managed textures.** Does the runtime's video-memory
    copy of a managed texture carry the source colour key (d3dtest's `CK
    colour key, managed texture` line)?
32. **Which process holds the HAL's load** (DDHELP presumably).
33. **The windowed DOS box.** Which of VDD's mini-VDD callbacks keep the
    windowed DOS box's text right after a full-screen round trip (the
    stale text is probably its copy of the text screen).
34. **Windows on a real PC** (install/BAREMETAL.md §8, §10): whether the VxD
    loads and logs while vga.drv runs; whether the real-mode REGEDIT import
    of `vgamode.reg` works; port 0xE9 reading 0xFF where nothing decodes
    it.
35. **NVIDIA's own driver as the reference for fog**: whether it
    interpolates the fog z linearly on the screen or perspective-correctly
    under varying rhw (nvlegacy does the latter; shader/frontend/FF.md §7).
