# Direct3D on the 9x runtime: what the DX7 path does (observed)

Observed 2026-11-03 on Windows 98 SE with the DirectX 9.0c runtime, with
nv50hal.dll's D0 build (hal32/README.md: a DX7-level HAL device without
hardware T&L and without GetDriverInfo2, logging to debugcon). Programs:
the DX7.0a SDK samples Boids (windowed, then closed) and Billboard
(windowed, then Alt+Enter to full screen, then closed). Later additions
are dated. The DX8 path (GetDriverInfo2, state blocks, user-memory
streams), the legacy DX5/DX6 interfaces and everything else the runtime
does are summarised by topic in [runtime.md](runtime.md).

## GetDriverInfo

Asked once per DirectDraw object, in this order (DriverInit runs again
for every new DirectDraw object; DestroyDDLocal follows the enumeration
object's release):

| GUID | Expected size | D0 answer |
| --- | --- | --- |
| `d7b70ee0-4340-11cf-...` (the value of CLSID_DirectDraw) | 40 | declined |
| GUID_Miscellaneous2Callbacks | 24 | CreateSurfaceEx, GetDriverState, DestroyDDLocal |
| GUID_VideoPortCallbacks | 72 | declined |
| GUID_MotionCompCallbacks | 48 | declined |
| GUID_ColorControlCallbacks | 12 | declined |
| GUID_D3DCallbacks2 | 28 | SetRenderTarget, Clear (never called) |
| GUID_D3DCallbacks3 | 24 | Clear2, ValidateTextureStageState, DrawPrimitives2 |
| GUID_D3DParseUnknownCommandCallback | 0 | pointer kept per process |
| GUID_KernelCallbacks | 16 | declined |
| GUID_ZPixelFormats | 996 (room for the count and 41 formats) | 3 formats |
| GUID_D3DExtendedCaps | 116 (the whole DX7 structure) | DX7 caps |
| GUID_KernelCaps | 12 | declined |
| GUID_DDMoreSurfaceCaps | 16 | declined (D0); since D3: `DDSCAPS2_CUBEMAP` |

GUID_MiscellaneousCallbacks is asked as well (answered by the DirectDraw
part since H1). Declining the others does no harm.

GUID_DDMoreSurfaceCaps (2026-11-03): without it, DirectDraw 7 refuses to
create cube maps in video memory (CreateSurface fails before the HAL is
called). The reply is `dwSize` and `ddsCapsMore` followed by one
heap-restriction pair per heap of `vmiData`; with no heaps that is 16
bytes, the expected size. A 40-byte reply (the C structure with its one
array entry, `dwSize` 40) made DirectDraw drop the hardware driver
altogether: every CreateSurface of the process then failed with
DDERR_NODIRECTDRAWHW.

## Contexts and surfaces

- `ContextCreate` gets **3** in `dwhContext` for these DX7 applications
  (the interface version: 3 = DX7). Target and Z are surface locals
  (`lpDDSLcl`, `lpDDSZLcl`); `dwPID` / `lpDDLcl` are set. A DX5
  application (Motorhead, 2026-11-10) gets **1** there (DX8 applications
  get 4; which interface gets 2 is open-questions.md 27) with the *same*
  structure: the local and the surface locals, never the legacy
  `lpDDGbl`/`lpDDS` interface pointers (the structure's form follows the
  driver's level, DrawPrimitives2, not the application's). Reading
  `lpDDS` as an interface object took the local's `lpGbl` for `lpLcl` and
  the global's reference count for `lpSurfMore`, and the game died in the
  dereference under DirectDraw's lock: the desktop froze with the CPU idle. Even when a Z
  buffer exists, the runtime may create the context without one
  (`z: none`) and attach it with the first DrawPrimitives2's
  `SETRENDERTARGET` (target handle, Z handle).
- `CreateSurfaceEx` is called for the render target, the Z buffer, the
  textures and the runtime's **system-memory vertex and command buffers**
  (caps `DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY`, ddsCaps2 0x40 or
  0x20 on two of them), each with its `dwSurfaceHandle`. A handle is
  released with `fpVidMem == 0` and is reused by the runtime later.
- Windowed: the target is an offscreen video-memory surface with
  `DDSCAPS_3DDEVICE` (here 292x254), presented by Blt to the primary.
  Full screen: a flip chain of two buffers with `DDSCAPS_3DDEVICE`, the
  context renders into the back buffer, Flip presents.
- Managed textures (`DDSCAPS2_TEXTUREMANAGE`, 0x10 in ddsCaps2): the
  runtime first creates the system-memory copy, then the video-memory
  copy (ddsCaps2 0x00100000), and fills it without a TEXBLT token
  (through DirectDraw).
- A video-memory texture created without its own pixel format has the
  display's format.

## DrawPrimitives2

- Vertices come from the runtime's system-memory vertex buffer surface
  (`lpDDVertex`, not `D3DHALDP2_USERMEMVERTICES`): pre-transformed, FVF
  0x1c4 (XYZRHW, diffuse, specular, one texture coordinate set, 32 bytes)
  or 0x144 (XYZRHW, diffuse, one set, 28 bytes).
- `dwFlags` in: 0x8 (SWAPCOMMANDBUFFER), 0xc, 0x1c (with SWAPVERTEXBUFFER,
  REQVERTEXBUFSIZE). The HAL (D0 and every build since) swaps nothing and
  leaves the flags as they came; the runtime carries on.
- Tokens seen (counts from about 20 s of each sample): WINFO,
  RENDERSTATE, TEXTURESTAGESTATE, VIEWPORTINFO, SETRENDERTARGET, CLEAR,
  POINTS, LINELIST, LINELIST_IMM, TRIANGLESTRIP, TRIANGLEFAN_IMM,
  INDEXEDTRIANGLELIST2. All are sized by the DDK layouts; the runtime's
  parser has never been needed.
- WINFO (2026-11-13, d3dtest TF): the DX7 runtime sends a context of
  the plain HAL device no SETTRANSFORM, even for untransformed
  vertices it transforms itself; the projection reaches the driver only
  as WINFO's w range, sent again after each SetTransform(PROJECTION),
  measured as
  1 .. 1 for identity and orthographic matrices, 1 .. 19.999 for a
  perspective one with near 1 and far 20. A T&L HAL context gets both.
  The table-fog depth select (hal32/d3d/draw.c vs_constants) reads it.
- The first call sets 45 render states and 192 stage states (8 stages x
  24) to their defaults.
- Without drawing, the samples' loop runs unthrottled: Boids made 188,735
  DrawPrimitives2 calls in about 20 s. Clear arrives as a DP2 CLEAR
  token (Clear2 is not called).
- Full screen (Billboard, flip-paced: 2,198 calls), every frame carries a
  `SETRENDERTARGET`: after each Flip the runtime names the new back
  buffer again (Flip swaps the chain's memory between its surfaces).

## DX8 format list: multisample types (2026-11-10)

`DDPIXELFORMAT.MultiSampleCaps.wFlipMSTypes` / `wBltMSTypes` in a
GETFORMAT reply: bit n - 1 stands for D3DMULTISAMPLE_n_SAMPLES. Measured
in the VM (docs/plans/fsaa-plan.md F5): R5G6B5 with bits 2 and 3 set made the
DX9.0c runtime's CheckDeviceMultiSampleType answer yes for 3 and 4 and
no for 2, full screen and windowed alike; all other formats (bits 0)
answered no. `hal32/d3d/init.c` MS_BIT. The runtime sent no
D3DGDI2_TYPE_GETMULTISAMPLEQUALITYLEVELS during that run (the HAL
answers it "1 level" and logs it should it arrive).
