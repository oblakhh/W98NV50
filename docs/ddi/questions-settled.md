# Questions about the Win9x DDI, settled and open

The numbered questions about runtime behaviour that the `hal32/ddi/`
headers cannot answer, with what is known now. Code and other documents
cite them by number ("questions-settled.md 19"; formerly open-questions.md), so
every number stays, also for a question that is closed. The facts
themselves live in [runtime.md](runtime.md) and the other topic files of
this directory; the questions still open are tracked in
[docs/open-points.md](../open-points.md), section "Windows runtime", under
the same numbers.

Each entry has one of three states:

- **Settled**: the answer, with a pointer to where the fact is recorded.
- **Open**: tracked in `docs/open-points.md`; what is already known is
  given here.
- **Not pursued**: the question only matters to a DX9-level driver. The
  driver is DX8-level (Direct3D ends at DX8.1), so these are not pursued;
  [docs/history.md](../history.md) records the dropped DX9 work.

Sources besides the guest: the Microsoft-derived references (windows-rs
bindings and the Windows SDK `d3dhal.h`/`ddrawi.h` text,
`hal32/ddi/SOURCES.md`), reviewed 2026-10-30.

Contents: Hand-off and versions (1-7); DrawPrimitives2 (8-17); Surfaces
and handles (18-21); Formats and caps (22-23); Gamma (24-26); State
blocks; Raised since (27-35).

## Hand-off and versions

1. **Runtime version numbers.** Settled for what the driver sees:
   `DDVERSIONINFO` arrives twice, `dwParam1` 0x930 then 0x902
   ([runtime.md](runtime.md) section 2); DX8 applications send
   `D3DGDI2_TYPE_DXVERSION` 0x802 ([runtime.md](runtime.md) section 3).
   Open: the `dwDXVersion` a DX7 application sends on the 9.0c runtime,
   if it sends one (`DD_RUNTIME_VERSION` is 0x0902 in ReactOS, 0x0700 in
   the DX7-era headers); the HAL logs every DXVERSION.
2. **`D3DGDI2_TYPE_GETDDIVERSION`.** Settled for the driver: DX8
   applications do not send it to a DX8-level driver (runtime.md section
   3, 2026-11-07). Not pursued: whether DX9 applications send it and
   whether the runtime requires `DX9_DDI_VERSION` = 4 before it uses DX9
   tokens (what a DX9 application on this driver gets is question 28).
3. **Caps queries per runtime.** Settled for a DX8-level driver: it is
   asked `GETD3DCAPS8` only, and no `GETMULTISAMPLEQUALITYLEVELS`,
   `GETEXTENDEDMODECOUNT`, `GETADAPTERGROUP` or `DEFER_AGP_FREES` has
   arrived, the FSAA runs included (runtime.md section 3). Not pursued:
   what a DX9-level driver is asked.
4. **Refusals.** Open. Known: the GetDriverInfo order (runtime.md section
   3), and the runtime carries on when a GetDriverInfo2 type is answered
   HANDLED with `DDERR_CURRENTLYNOTAVAIL` (the HAL's answer, as
   vmhal9x's). Not known: its reaction to `DDHAL_DRIVER_NOTHANDLED` for a
   GetDriverInfo2 type.
5. **32-bit init entry.** Open: what is done with the return value of the
   `DD32BITDRIVERDATA.szEntryPoint` function (`DriverInit` returns 1, as
   vmhal9x's does): is it the `dwContext` of `DDHAL_GETDRIVERINFODATA`
   and the `dwInstance` of `DDHAL_GETHEAPALIGNMENTDATA`?
6. **DLL placement.** Settled as sufficient: base 0xB0100000, every
   section shared (runtime.md section 2). Whether a private-arena base
   fails is not worth a test.
7. **Mode changes.** Settled: `SetInfo(reset = TRUE)` at the end of every
   mode change; the runtime then re-queries three GUIDs and DCI command 1
   (runtime.md section 2).

## DrawPrimitives2

8. **DX9 token details.** Not pursued. The DX9 DP2 layouts match
   windows-rs and the SDK text (2026-10-30, [headers.md](headers.md));
   the element format of `SET*SHADERCONSTI/B` and the raw streams of the
   DX9 tokens were never observed.
9. **Vertex declarations.** Settled for DX8 (runtime.md section 6:
   `D3DVSD_END()` inside `dwDeclSize`, handle bit 0 set,
   `D3DHAL_DP2VERTEXSHADER` reused, the types refused for fixed
   function). Not pursued: the DX9 form (`dwNumVertexElements` and the
   `D3DDECL_END()` terminator).
10. **Responses.** Not pursued: DX9 queries. A DX8-level driver announces
    no query types and no query token has arrived (runtime.md section 6).
    The summary of the documentation is archived as
    [docs/history/dp2-responses.md](../history/dp2-responses.md).
11. **Sampler encoding.** Not pursued: how `wStage` encodes the DX9
    displacement-map and vertex samplers. The runtime maps every
    `D3DSAMP_*` to a `D3DTSS_*` number (SDK text; the DX9-only ones are
    `D3DTSS_SRGBTEXTURE` 29, `D3DTSS_ELEMENTINDEX` 30,
    `D3DTSS_DMAPOFFSET` 31).
12. **Filter numbering.** Settled: DX7 contexts send DX7 filter numbers,
    DX8 contexts `D3DTEXF_*` (runtime.md section 5). Not pursued: DX8
    applications on a DX7-level driver (the driver is DX8-level).
13. **World matrices.** Open: does `D3DDP2OP_SETTRANSFORM` carry world
    matrices as `D3DTRANSFORMSTATE_WORLD` (1, 4, 5, 6) or
    `D3DTS_WORLDMATRIX(n)` (256 + n), per application DX version? Sega
    Bass Fishing sends the DX6 numbers (type 1 WORLD, 3 PROJECTION); the
    HAL accepts both forms (runtime.md section 6).
14. **DDI-only render states** (numbers confirmed by windows-rs and the
    SDK text; `D3DINFINITEINSTRUCTIONS` = 0xffffffff is the default of
    196/197). Open for the DX7 ones: when `D3DRENDERSTATE_SCENECAPTURE`
    (62, against the `SceneCapture` callback) and `EVICTMANAGEDTEXTURES`
    (61) are sent, and with what values. Not pursued:
    `D3DRS_DELETERTPATCH` (169; patches are not advertised) and
    `D3DRS_MAXVERTEXSHADERINST`/`MAXPIXELSHADERINST` (196/197, DX9).
15. **`lpdwRStates`.** Open: must the driver mirror render state changes
    into the runtime's array (DX7 behaviour), also for DX8 contexts? The
    HAL does not mirror them, and nothing in the DX7 or DX8 samples or
    the games has visibly missed it.
16. **Buffer swapping.** Open. Known: the DX7 path offers
    `SWAPCOMMANDBUFFER`, `SWAPVERTEXBUFFER` and `REQVERTEXBUFSIZE` (flags
    0x8, 0xc, 0x1c), and a driver that swaps nothing is accepted
    (runtime.md section 6). Vertices come from a vertex buffer surface for
    the DX7 samples and from user memory (`D3DHALDP2_USERMEMVERTICES`)
    for DX8's DrawPrimitiveUP. Not known: when a DX6/7 application gets
    user-memory vertices (Sega Bass Fishing's flags 0x9 say so, its trace
    notes say vertex-buffer surfaces), what the runtime gains when the
    driver swaps, and what it expects in `dwVertexLength` /
    `dwReqVertexBufSize` then.
17. **Clear paths.** Settled for DX3 to DX8 (2026-11-17): the DP2 `CLEAR`
    token only, from every interface (runtime.md sections 5 and 6);
    neither `Clear2` nor D3DCallbacks2's `Clear` nor `SetRenderTarget` is
    called. Not pursued: a DX9 application's clear.

## Surfaces and handles

18. **CreateSurfaceEx coverage.** Settled: it covers render targets, Z
    buffers, textures, command and vertex buffers for every interface,
    DX5 included; `TextureCreate`/`TextureDestroy` are not needed and the
    texture handle is the surface handle (runtime.md sections 7 and 9).
19. **Vertex and index buffers with the D3DBuffer callbacks.** Open.
    Known: without them (the HAL's state) DX8 buffers stay in the
    runtime's system memory and the driver sees no Lock (runtime.md
    section 6). Not known: with `DDHAL_DDEXEBUFCALLBACKS` registered,
    which callbacks create them (`CreateExecuteBuffer` with
    `DDSCAPS_EXECUTEBUFFER` + `DDSCAPS2_VERTEXBUFFER`/`INDEXBUFFER`, or
    `CreateSurface`), what `lpGbl->dwLinearSize` holds, and whether the
    DX8 runtime's Locks then reach the driver.
20. **Structure tails.** Settled from the SDK text (2026-10-30): nothing
    follows `prDestRects` (`DDHAL_BLTDATA`), `dwFlags`
    (`DDHAL_LOCKDATA`), `lpVB` (`DDRAWI_DDRAWSURFACE_MORE`) or
    `ddsCapsMore` (`DDRAWI_DIRECTDRAW_GBL`) in the 9x branch; the layout is
    the `WIN95` one ([headers.md](headers.md)).
21. **Lock of buffers.** Open, after 19: are `DDLOCK_DISCARDCONTENTS` /
    `DDLOCK_NOOVERWRITE` passed through on 9x for DX8 buffer locks (the
    renaming scheme of [docs/design.md](../design.md) depends on it)?

## Formats and caps

22. **DX8 format list.** Open: must the `DDPF_D3DFORMAT` entries
    (GETFORMATCOUNT/GETFORMAT) also appear in
    `D3DHAL_GLOBALDRIVERDATA.lpTextureFormats`, or are the two lists
    independent? What is `dwPrivateFormatBitCount` used for on 9x? The
    HAL keeps both lists in step, so nothing has shown it.
23. **Z formats.** Open: is `GUID_ZPixelFormats` still queried when the
    DX8 format list contains `D3DFORMAT_OP_ZSTENCIL` entries? Not
    recorded since the driver became DX8-level.

## Gamma

24. **Where the ramps go.** Settled (2026-11-10): DirectDraw's and
    Direct3D 8's ramps end in GDI's device gamma, nv50.drv's
    `DDIGammaRamp` (runtime.md section 11).
25. **Which caps the runtimes want.** Open. Known: gammatest passes (0
    failures, 0 skips) with `DDCAPS2_PRIMARYGAMMA` and
    `D3DCAPS2_FULLSCREENGAMMA` set (the native path sets them,
    `hal32/vxd.c` `hal_gamma`), and Win98's GDI passes ramps far from the
    identity through (runtime.md section 11). Not known: does DirectDraw
    offer `IDirectDrawGammaControl` and honour `SetGammaRamp` without the
    cap (deriving it from GDI's `C1_GAMMA_RAMP`), and does d3d8 forward
    `SetGammaRamp` without it? gammatest logs "skip ..." lines without
    the caps; a run on the VBE path, where the caps are off, tells.
26. **The ramp at release.** Settled for DirectDraw: it puts the identity
    back itself when the application releases its primary (2026-11-10,
    runtime.md section 11). Open: whether d3d8 does at device Release,
    and whether DDHELP does for a killed process (the VxD's own reset at
    process death puts the identity back 203 ms after the kill, which
    hides DDHELP's part).

## State blocks

Settled (2026-11-07, 2026-11-10): the DX8 runtime sends STATESET to the
driver and emulates nothing; MultiplyTransform is never recorded; CAPTURE
refreshes shader constants (runtime.md section 6).

## Raised since

27. **ContextCreate's interface numbers.** Open. `hal32/d3d/context.c`
    documents `dwhContext` as 5 DX9, 4 DX8, 3 DX7, 2 DX6, 1 DX5, 0 DX3
    (after vmhal9x). Observed: 1 for Motorhead (DX5), 3 for DX7
    applications, 4 for DX8 ones, 0 for the DX3 interface (`d3dtest
    entries`, runtime.md section 5), and 3 for Sega Bass Fishing,
    recorded as an IDirect3DDevice3 (DX6) application that receives
    untransformed vertices, SETTRANSFORM and SETLIGHT on the T&L HAL
    (2026-11-13). `shader/frontend/design.md` section 8 says DX6-and-older
    interfaces get no hardware T&L. Either Bass Fishing is a DX7
    application, or a DX6 interface gets 3 and T&L. Settles with the HAL
    log's `ContextCreate` line for `d3dtest legacy`'s L3 scenes
    (certainly IDirect3DDevice3) and L2 scenes (IDirect3DDevice2).
28. **DX9 applications on a DX8-level driver.** Open: which tokens reach
    the driver for a d3d9 application's vs_1_1/ps_1_1 (CREATEVERTEXSHADER
    with the declaration and code, nothing, or a failure)? Are `dcl`
    tokens stripped? Is `GETD3DCAPS9` needed? Settles with a d3d9 build
    of a d3d8test scene (docs/history/plans/phase6-plan.md P6). Whether
    Max Payne 2 calls d3d8.dll or d3d9.dll is not recorded
    ([docs/compat.md](../compat.md)).
29. **PresentationIntervals.** Settled (2026-11-15): d3d8 keys on
    `DDCAPS2_FLIPINTERVAL` and `DDCAPS2_FLIPNOVSYNC` in the driver's
    D3DCAPS8.Caps2 (runtime.md section 4); the HAL sets them.
30. **Legacy state translation.** Open: which of TEXTUREMAPBLEND's values
    and the DX5 filter and address states the runtime translates into
    stage states itself (it does MODULATE for Motorhead). Both paths
    work; the HAL logs `legacy:` lines that tell.
31. **Colour keys on managed textures.** Settled (2026-11-10): `d3dtest
    ckey`'s "colour key, managed texture" scene passes on the HAL; the HAL
    reads the key from the runtime's surface local at draw time
    (runtime.md section 7).
32. **Which process holds the HAL's load.** Settled (2026-11-15): DDHELP,
    and only it (runtime.md section 2).
33. **The windowed DOS box.** Settled (2026-11-14): after full-screen
    round trips the windowed box shows what the full-screen session
    wrote, with no stale text and without mini-VDD callbacks
    (`docs/hw/display.md` "Release and DOS boxes"). The mini-VDD's calls
    as they arrive are in runtime.md section 13.
34. **Windows on a real PC** (install/BAREMETAL.md sections 8 and 10).
    Narrowed (2026-12-03): the VxD loads and logs while vga.drv runs in
    the reference VM, after Windows was switched to 16 colours (runtime.md
    section 12). Open: the same on a PC; whether the real-mode REGEDIT
    import of `vgamode.reg` works; port 0xE9 reading 0xFF where nothing
    decodes it.
35. **NVIDIA's own driver as the reference for fog.** Open: whether it
    interpolates the fog z linearly on the screen or perspective-correctly
    under varying rhw (nv50-legacy does the latter;
    `shader/frontend/design.md` section 7). Needs a capture from NVIDIA's
    driver on a GeForce 8.
