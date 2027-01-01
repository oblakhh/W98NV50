# What the Windows 9x runtime really does

Reference statements about how the Windows 98 SE DirectX runtime, GDI and
the DIB engine, Display Properties, VMM, the input stack and OPENGL32.DLL
behave toward W98NV50's driver, each with its evidence. It is for
whoever works on the driver's Windows side and needs to know what really
arrives, in which order and under which locks. Where the DDK
documentation says otherwise, the observation wins. The numbered
questions, settled and open, are in
[questions-settled.md](questions-settled.md). What individual
applications do is in [../software.md](../software.md). The hardware facts
are in [../hw/](../hw/).

Conventions. Evidence in parentheses names the tool or log and the date
it was seen. Logs and captures kept outside the repository are marked
"(not in the repository)". "The HAL" is `hal32/` (nv50hal.dll), "the
DRV" `drv16/` (nv50.drv), "the VxD" `vxd/` (nv50core.vxd), "the ICD"
`gl32/` (nv50gl.dll). "The VM" is the reference VM, "the test PC" the
bare-metal PC ([../hardware.md](../hardware.md)). A fact
without a setup named was seen in the VM.

## 1. The system the facts were taken on

- Windows 98 SE 4.10.2222 A, installed from QuickInstall v1.1.0, variant
  "Windows 98SE (Patched, Stock Installation, DirectX 6.1a)", then DirectX
  9.0c (4.09.0000.0904) from the same ISO's extras (docs/environment.md 5.3,
  2026-11-01).
- DLL versions, from the export lists in `tools/win98/exports/win98se/`:
  KERNEL32 4.10.0.2222, USER32 4.10.0.2231, GDI32 4.10.0.2225, ADVAPI32
  4.80.0.1675, MSVCRT 6.0.8397.0, DDRAW 4.9.0.904, OLE32 4.71.2900 (the test PC's). USER32, GDI32 and
  ADVAPI32 carry updates over the original SE build, so an export found
  there may be missing on an unpatched SE.
- Every DirectX interface an application uses (DX3 to DX8.1) goes through
  this one 9.0c runtime. Nothing here was seen on DirectX 6, 7 or 8
  runtimes themselves.
- The VM: QEMU/KVM, one vCPU (`-cpu pentium3,+sse2`, facts dated before
  2026-11-09 were seen with `-cpu pentium3`), 512 MB, the GTS 250 passed
  through. Timing facts (§15) are the VM's.
- The test PC: Windows 98 SE from QuickInstall with DirectX 9.0a. Facts
  seen there say so.
- The DX7 observations dated 2026-11-03 that name Boids and Billboard
  come from the DX7.0a SDK samples Boids (windowed, then closed) and
  Billboard (windowed, then Alt+Enter to full screen, then closed) on a
  DX7-level build of the HAL without hardware T&L and without
  GetDriverInfo2, logging to debugcon.

## 2. DirectDraw: hand-off, HAL placement, mode changes

How DirectDraw finds and initialises the HAL: the first
DirectDrawCreate after boot, as the DRV (`drv16/dd.c`), the HAL
(`hal32/nv50hal.c`) and `ddtest` log it (2026-11-02, debugcon log, not
in the repository):

| Step | What the runtime does |
| --- | --- |
| 1 | `Control(QUERYESCSUPPORT, DCICOMMAND)` (after a `Control(8)`, QUERYESCSUPPORT itself). The DRV answers `DD_HAL_VERSION` 0x100 |
| 2 | `DCICOMMAND` `DDVERSIONINFO` twice, `dwParam1` **0x930** then **0x902**. The DRV answers `dwHALVersion` 0x902 (`DD_RUNTIME_VERSION`) both times |
| 3 | `DDGET32BITDRIVERNAME` **before** `DDNEWCALLBACKFNS` (neither vmdisp9x's code nor the DRV depends on the order). Out: `NV50HAL.DLL`, `DriverInit`, the shared block's flat address |
| 4 | DDRAW loads NV50HAL.DLL and calls `DriverInit(context)` (stdcall, one DWORD) at once. It returns 1, as vmhal9x's does (what DDRAW does with the value is questions-settled.md 5) |
| 5 | `DDNEWCALLBACKFNS`: `dwParam1` = 0x24370000, a **16:16** pointer to DDHALDDRAWFNS (`dwSize` 16), whose `lpSetInfo` is 16:16 too (0x23B70070, in DDRAW16), not flat |
| 6 | `DDCREATEDRIVEROBJECT`: the DRV writes the current mode into DDHALINFO (in the shared block) and calls `SetInfo(sel:off, FALSE)`, which returns TRUE. Out: the HAL's module handle |
| 7 | Two classic DCI requests (`dwVersion` 0x100, `dwCommand` 1 = DCICREATEPRIMARYSURFACE). The DRV declines them (Control returns 0): DirectDraw works without DCI |

- **DriverInit can run again within a boot**, and DestroyDDLocal follows
  the release of the enumeration's object (Boids and Billboard,
  2026-11-03). Neither exclusive mode nor a mode change brings it:
  `ddtest`, with exclusive mode and six mode sets, has one DriverInit in
  its log, as has `d3dtest` with its 187 DX7 contexts. Direct3D 8
  programs do: 25 in one `d3d8test` run (the VM, 2026-12-22), 32 and
  more in one 3DMark2001 SE run. `haltest`'s hundreds of windowed
  DirectDraw objects in other processes brought none (2026-11-14).
- **The HAL is not loaded into the application.** After DirectDrawCreate
  and many HAL calls, `GetModuleHandle("NV50HAL.DLL")` in ddtest returns
  NULL. The callbacks are reached at their shared-arena addresses
  (2026-11-02). A test program that loads the DLL itself maps the same
  shared instance. **DDHELP.EXE holds the load, and only it**: one
  `DLL_PROCESS_ATTACH` a boot, `DLL attach (pid fffd29cb,
  C:\WINDOWS\SYSTEM\DDHELP.EXE)`, and no attach or detach of any
  application through the gate programs and a `d3d8test` killed with
  TerminateProcess (VM, 2026-11-15, the HAL logging both). The 3D
  context buffers are made at the first 3D use of a session and stay
  until DDHELP leaves. The program after a killed one reuses them (`d3dtest
  legacy` 0 failures, no `BO_ALLOC error`). Consequences, all seen:
  - `DLL_PROCESS_DETACH` does not come when an application exits, and
    Win98 reuses process ids: a table of per-process VxD handles keyed by
    pid went stale, and the next DDEx sample got the previous one's closed
    handle (`ERROR_INVALID_HANDLE` from SCANOUT_BASE, 2026-11-02). The HAL
    marks each process that opened a handle with a committed marker page
    in the process's private arena, which the process does not pass on
    and which goes away with it, checked with `VirtualQuery`
    (`hal32/vxd.c`). A local atom cannot serve, since `FindAtomA` takes
    the Win16 lock (§10).
  - The HAL must open its VxD handle lazily in whichever process calls.
- **Base and sections.** nv50hal.dll linked at 0xB0100000 with every
  section shared (`tools/gen/w9xfix.py shared`) loads there, and
  DriverInit's writes to the shared block are visible to the DRV
  (2026-11-02).
- **DirectDraw aliases the card's physical ranges for every process**
  (`HEAPALIASINFO` in `DDRAWI_DIRECTDRAW_GBL.phaiHeapAliases`: A0000,
  B0000, BAR0 16 MB, BAR1 256 MB, BAR3 32 MB at user-writable
  shared-arena addresses, read in DirectDraw's global object,
  2026-11-03).
- **Mode changes bring no new DDCREATEDRIVEROBJECT.** After the DRV set
  640x480x8 the runtime kept describing 1024x768x32, pitch 4096. The DRV
  calls `SetInfo(DDHALINFO, reset = TRUE)` at the end of every successful
  Enable (`drv16/dd.c` `dd_mode_changed`, called from `drv16/enable.c`, as
  vmdisp9x's enable.c does). Then the primary, the pitch and new surfaces
  are right at 640x480x8/16/32 and back. After each such SetInfo the
  runtime re-queries D3DExtendedCaps, KernelCaps and DDMoreSurfaceCaps and
  sends classic DCI command 1 again (`ddtest modes`, 2026-11-02). The
  runtime may free surfaces a mode change loses from another process than
  the one that made them (`hal32/design.md`): after a
  `ChangeDisplaySettings`, also one the program makes itself, DDHELP
  destroys the video memory of a normal cooperative level program's
  offscreen surface 30 ms after the mode set
  (`gammatest gdimode` with a DirectDraw surface, the reference VM,
  2026-12-04). The program's own `SetDisplayMode` in exclusive mode frees
  its flip chain and leaves its offscreen surfaces' memory until the
  program releases them (`gammatest ddmode`, the same day).
- **Caps the runtime adds itself.** With a DDHALINFO of only a Lock
  callback (`DDHAL_SURFCB32_LOCK`, which returns NOTHANDLED after waiting
  for the GDI channel), `dwCaps` = `DDCAPS_GDI` and no heaps, the runtime
  reports `dwCaps` 0x00000400 (DDCAPS_GDI), `dwCaps2`
  `DDCAPS2_CANRENDERWINDOWED` (0x00080000) and `ddsCaps` `STANDARDVGAMODE |
  MODEX` (0x40200000), video memory 0. The primary locks at the BAR1
  address the DRV puts in `vmiData.fpPrimary` (0x80038000), pitch 4096 at
  1024x768x32, and pixels written there read back through GDI (121 of
  121) (2026-11-02).
- **Driver-allocated surfaces work without heaps** (`dwNumHeaps` 0): a
  CreateSurface callback that sets `lpGbl->fpVidMem` (a BAR1 address of
  a VRAM buffer object) and `lPitch` itself and returns HANDLED/DD_OK is
  accepted, Lock hands out `fpVidMem`, the surface reports
  `DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM` (set by the HAL),
  DirectDraw's own emulation blits from such surfaces to the primary,
  DestroySurface comes on Release, and `GetAvailableVidMem` asks
  `GetAvailDriverMemory` (GUID_MiscellaneousCallbacks) (ddtest,
  2026-11-02, 240 MB reported, and 246784 KB free in `ddtest reclaim`,
  2026-11-10).
- **Surfaces wider than the primary** are refused by the runtime
  (`DDERR_INVALIDPARAMS`, driver not called) unless `DDCAPS2_WIDESURFACES`
  is set. With it a 2048x2048x32 surface works at 1024x768 (2026-11-02).
- **DirectDraw's emulation locks through the driver.** Its Blt onto the
  primary calls the driver's Lock callback once per blit and per
  read-back, so a HAL that waits there for the GDI channel orders CPU
  writes after GDI's queued GPU drawing (2026-11-02). A program that
  checks a blit by reading the screen back must own the area: after a
  mode change Explorer repaints asynchronously, and a blit beside a 1x1
  window was painted over (ddtest at 640x480x32). With the window
  covering the screen and its messages pumped, as a full-screen program
  does, every mode passes.
- **`DDCAPS_CANBLTSYSMEM` changes the fallback.** With the cap set, a
  system-to-video Blt the HAL declines (`DDHAL_DRIVER_NOTHANDLED`) is not
  emulated: the application gets `DDERR_UNSUPPORTED` (3DMark2000's
  "DirectDrawSurface4 ... DDERR_UNSUPPORTED", 2026-11-03). The HAL
  therefore takes every plain same-format SRCCOPY onto video memory itself
  (`hal32/blt.c`).
- **The emulation cannot blit bump formats**: a managed V8U8 texture's
  video copy is filled by a DirectDraw Blt, which fails, and DrawPrimitive
  returns `E_NOTIMPL` (2026-11-03, BumpEarth). The cap above plus the HAL's
  own copy fixes it.
- **Palettes** of the 8-bit primary go through DDRAW16 and the display
  driver's SetPalette DDI, for CreatePalette, SetPalette and SetEntries
  alike. None of the HAL's palette callbacks
  (`DDHAL_CB32_CREATEPALETTE`, `DDHAL_SURFCB32_SETPALETTE`,
  `DDHAL_PALCB32_SETENTRIES`/`DESTROYPALETTE`) is ever called, with or
  without `DDCAPS_PALETTE`/`DDSCAPS_PALETTE` (ddtest, 2026-11-02).
- **DDHELP cleans up after a killed full-screen DirectDraw application,
  unless it ends with it.** Win9x runs no `DLL_PROCESS_DETACH` for a
  terminated process. DDHELP does the work instead: after a plain
  `TerminateProcess` of a program in exclusive mode at 640x480x16 with its
  flip chain's second buffer on display (`ddtest exclkill`), DDHELP's
  process flipped back to GDI's surface (a Flip to offset 0), destroyed
  the chain through the HAL's DestroySurface (`flip chain destroyed`, the
  HAL's `flip_reset`), called DestroyDDLocal and set the desktop's mode
  again, the desktop's base on display 101 ms after the end. A second
  start then got exclusive mode, the mode, a chain and a Flip without an
  error. Motorhead killed the same way at a 16-bit screen of its intro got
  the same cleanup. Killed at 640x480x8 (its main menu), DDHELP was gone
  from the process list right after Motorhead, six times of six (with and
  without rcremote's mode restore, also when DDHELP was not the game's
  child, for a reason not known): no DLL detach, so the HAL's DLL went
  with it, and no cleanup came. The game's own `Destroy_Process` did not
  reach the VxD in the next two minutes (DDHELP's did, and those of
  programs that ended later), so no part of the driver sees such a kill
  (a diagnostic build, 2026-12-04). The desktop then stays at the game's
  mode with its palette, GDI draws underneath (screenshots through GDI
  show the desktop) and the monitor keeps the game's last frame until the
  next mode set. The next start
  of the game starts a new DDHELP, which loads the HAL afresh, and runs
  (five starts right after a kill, three of them after a plain
  TerminateProcess, the reference VM, 2026-12-04). The hang of a second start seen on 2026-11-13 did not
  come back. A flip chain lives in the scanout window, not in a buffer
  object (`hal32/design.md` section 7), so the VxD's reclaim of a dead
  process never finds the shown memory among its BOs. That case stays
  the runtime's: nothing of it reaches the driver to act on, and the
  next mode set (`NVSET mode`, a restart) brings the desktop back
  (Motorhead's tip in the game tips of the root README). `tools/remote`
  `kill` posts `WM_CLOSE` first and restores the mode with
  `ChangeDisplaySettings(NULL, 0)` (`--keep-mode`: not).
- **Windows' idle monitor power-off** reaches the DRV as `SwitchToBgnd`
  (black screen, backlight on). A key press brings `SwitchToFgnd`, a mode
  set and a repaint (2026-11-02, during Dink Smallwood).

### Flip chains

Observed with the HAL logging every Flip, GetFlipStatus,
FlipToGDISurface and DestroySurface (ddtest, 2026-11-02, and EnvCube full
screen, 2026-11-03):

- `Flip` reaches the HAL with `dwFlags` 0 even when the application passed
  `DDFLIP_WAIT`. The runtime keeps the flag and calls Flip again for as
  long as the HAL answers `DDERR_WASSTILLDRAWING` (11 calls in one case).
  3DMark2000's flips arrive with flags 0.
- After the HAL's Flip the runtime moves the memory along the chain
  (`fpVidMem` of each surface changes under its GBL), **and the surface
  handles move with the memory**: in a two-buffer chain the target local
  kept its address while `fpVidMem` and `dwSurfaceHandle` alternated
  together (800d8000 with handle 2, 80038000 with handle 1). A handle
  names memory, not a surface local: DP2 `SETRENDERTARGET(h)` means the
  local that holds h now (`hal32/d3d/context.c` `d3d_surface`). The HAL
  finds chain buffers by address (`hal32/surface.c`).
- `CreateSurfaceEx` comes for the chain's front only. Back buffers (and
  mip levels, cube faces) are on the attach list, each with its own
  handle. The driver walks the list, which is cyclic for a flip chain.
- **A registered FlipToGDISurface callback changes how the runtime
  flips**: with it, the first flip of every chain after the first one in
  a DirectDraw object (once a chain had been torn down, which calls
  `FlipToGDISurface(dwToGDI 1)`) came as `FlipToGDISurface(dwToGDI 0)`
  ("away from GDI's surface") instead of a Flip: the runtime moved its
  pointers, the HAL was never asked to show the new front, and the
  display stayed on GDI's screen. Without the callback (vmhal9x and
  `hal32/nv50hal.c` register none) the runtime uses ordinary Flips to
  get back to GDI's surface.
- On release the runtime calls DestroySurface for a chain member whose
  caps have lost `DDSCAPS_FLIP`, not for every member. The HAL
  frees the whole chain on the first one and answers DD_OK for members
  already gone.
- Full-screen Direct3D re-sends `SETRENDERTARGET` every frame after Flip
  (Billboard: 2,198 DrawPrimitives2 calls, flip-paced). A triple-buffered
  chain's render-target handles cycle 1, 2, 3 (3DMark2000, 2026-11-03).
- **The DX8 runtime's release of a full-screen device flips back to GDI's
  surface** before it destroys the chain: one last Flip to the buffer at
  offset 0 with `dwFlags` 0x01000000 (an interval of 1, the application's
  own flips came with `DDFLIP_NOVSYNC`), then DestroySurface, then
  ContextDestroy (the UT2003 demo, 2026-11-18). Commands the
  application recorded after its last Present reach the HAL only if
  something flushed them (the demo's vertex-buffer locks did: two
  DrawPrimitives2 calls after its last Flip). Otherwise the release drops
  them (a Clear without a Present, `d3d8test exit` before its vertex
  buffer lock). The UT2003 demo destroys its window before it releases
  the device, so Windows repaints the desktop into GDI's screen while
  the chain still exists, between those draws and that Flip (debugcon
  lines against the screen's memory read every 30 ms).

### DirectDraw's emulation, measured

What the software emulation does, as ddtest measured it against the HAL
(2026-11-02, and the HAL follows these rules, `hal32/blt.c`):

- **Stretching**: destination pixel i takes source pixel
  floor((i * sw + e0) / dw), with e0 = sw - floor(dw / 2) when shrinking
  (exact for 256->200, 256->150, 256->100, 255->3) and e0 = floor(sw / 2)
  when enlarging (exact for 100->256 and 5->41, but for 7->255 and 3->37 one
  position lands one pixel lower: where (i * sw + e0) / dw is exactly an
  integer the emulation, like the 2D engine, lands one source pixel
  lower).
- Clipped stretches deviate by +-1 from the unclipped mapping (sub-blits
  with rounded source rectangles, presumably). The 16-bpp shrink 200x150
  <- 256x256 picks source pixels up to 2 away from its own 8/32-bpp
  result (a 16-bit fast path, presumably), and its keyed shrink stays within
  one pixel.
- **32-bpp source colour keys are compared as 24 bits**: a pixel equal to
  the key except for the top byte is transparent.
- `DDBLT_DEPTHFILL` onto a Z buffer goes to the emulation, which writes
  the surface Lock returns (2026-11-12).

## 3. GetDriverInfo and GetDriverInfo2

- **Order of the GetDriverInfo queries**: with
  `DDHALINFO_GETDRIVERINFOSET`, once per DirectDraw object, right after
  the first SetInfo, in the order of the table (2026-11-02 with
  everything but MiscellaneousCallbacks declined, when
  D3DParseUnknownCommandCallback did not appear in the list, and with
  Direct3D answered 2026-11-03). The answer column is the HAL's
  (`hal32/d3d/init.c` `d3d_get_driver_info`, `hal32/nv50hal.c`).

  | GUID | Expected size | The HAL's answer |
  | --- | --- | --- |
  | `d7b70ee0-4340-11cf-...` (the value of CLSID_DirectDraw, not a DDI GUID: presumably a probe for drivers that answer every GUID) | 40 | declined |
  | GUID_Miscellaneous2Callbacks | 24 | CreateSurfaceEx, GetDriverState, DestroyDDLocal |
  | GUID_VideoPortCallbacks | 72 | declined |
  | GUID_MotionCompCallbacks | 48 | declined |
  | GUID_ColorControlCallbacks | 12 | declined |
  | GUID_D3DCallbacks2 | 28 | SetRenderTarget, Clear (never called) |
  | GUID_D3DCallbacks3 | 24 | Clear2, ValidateTextureStageState, DrawPrimitives2 |
  | GUID_D3DParseUnknownCommandCallback | 0 | pointer kept per process |
  | GUID_KernelCallbacks | 16 | declined |
  | GUID_ZPixelFormats | 996 (room for the count and 41 formats) | 3 formats: Z16, Z24 in 32 bits, Z24S8 |
  | GUID_D3DExtendedCaps | 116 (the whole DX7 structure) | DX7 caps |
  | GUID_KernelCaps | 12 | declined |
  | GUID_DDMoreSurfaceCaps | 16 | `DDSCAPS2_CUBEMAP` |

  GUID_MiscellaneousCallbacks is asked as well. Declining everything but
  MiscellaneousCallbacks leaves a working DirectDraw object without 3D,
  and declining the ones marked so above does no harm.
- **GUID_DDMoreSurfaceCaps**: without `DDSCAPS2_CUBEMAP` there, DirectDraw
  7 refuses video-memory cube maps before calling the HAL. The reply is
  `dwSize` and `ddsCapsMore` followed by one heap-restriction pair per
  heap of `vmiData`: 16 bytes with no heaps. A 40-byte reply (the C
  structure with its one array entry) made DirectDraw drop the hardware
  driver altogether: every CreateSurface of the process failed with
  `DDERR_NODIRECTDRAWHW` (2026-11-03).
- **D3DParseUnknownCommandCallback**: the pointer lives in each process's
  runtime DLL, so a shared-arena HAL keeps one per process
  (`hal32/d3d/init.c` `d3d_parse_unknown`). It has never been needed: every
  token seen is sized by the DDK layouts.
- **GetDriverInfo2** (a DX8-level driver, `DDHALINFO_GETDRIVERINFO2`,
  2026-11-07): DX8 applications send `DXVERSION` with 0x802, then
  `GETD3DCAPS8` (212 bytes expected, and the request's own `dwExpectedSize`
  equals the outer one on the 9x runtime, `hal32/d3d/init.c`
  `driver_info2`), `GETFORMATCOUNT` and `GETFORMAT` (52 bytes each).
  Nothing else has been asked: no `GETD3DCAPS9`, no `GETDDIVERSION`, and
  no `GETMULTISAMPLEQUALITYLEVELS` during the FSAA runs (2026-11-10). The
  HAL answers unknown types `DDERR_CURRENTLYNOTAVAIL` (as vmhal9x) and the
  runtime carries on.
- **A DX7 application sends no `DXVERSION`** on the 9.0c runtime:
  `d3dtest` (IDirect3DDevice7) logs every GetDriverInfo query and no
  GetDriverInfo2 at all, `d3d8test` on the same build 66 times 0x802 (the
  VM, 2026-12-22).
- **GUID_ZPixelFormats is asked for with the DX8 format list too**: once
  in a `d3dtest` run and 25 times in a `d3d8test` run, once for each
  DriverInit (the VM, 2026-12-22), though the list has `ZSTENCIL`
  entries.
- **Multisample types in the DX8 format list**:
  `DDPIXELFORMAT.MultiSampleCaps.wFlipMSTypes` / `wBltMSTypes`, bit n - 1
  = `D3DMULTISAMPLE_n_SAMPLES`. With bits 2 and 3 on R5G6B5 the runtime's
  `CheckDeviceMultiSampleType` answered yes for 3 and 4 and no for 2, full
  screen and windowed, and all other formats (bits 0) answered no (a test
  build, 2026-11-10). The HAL sets the bits per format
  (`hal32/d3d/init.c` `MS_BIT`), answers
  `D3DGDI2_TYPE_GETMULTISAMPLEQUALITYLEVELS` with "1 level" and logs it
  should it arrive.

## 4. Which caps each runtime reads

- **DX5-DX7 applications**: `D3DHAL_GLOBALDRIVERDATA` and its
  `D3DPRIMCAPS`, the DX7 extended caps (116 bytes), the texture format
  list in `lpTextureFormats`, ZPixelFormats, and DDHALINFO's DirectDraw
  caps. A HAL with `D3DDEVCAPS_HWTRANSFORMANDLIGHT` and lights, texgen,
  material sources, vertex fog and local viewer gets the T&L HAL device
  offered (2026-11-03).
- **DX8 applications on a DX8-level driver**: `D3DCAPS8` through
  GetDriverInfo2 plus the DX8 format list (`DDPF_D3DFORMAT` entries).
  DDHALINFO is the one block DirectDraw and Direct3D 8 both get. The
  9.0c runtime accepts such a driver for DX8 applications (3DMark2001 SE,
  Max Payne, the UT2003 demo and the DX8.1 SDK, 2026-11-07).
- **PresentationIntervals come from two DirectDraw bits in the
  driver's D3DCAPS8.Caps2**, not from its `PresentationIntervals` field and
  not from DDHALINFO (static disassembly of the DX9.0c cab's d3d8.dll,
  2026-11-15): the caps conversion (0x410A90) copies the driver's
  D3DCAPS8, masks Caps2 with 0x320A0002, then sets
  `PresentationIntervals` = ONE, = ONE..FOUR (0xF) when the driver's Caps2
  has `DDCAPS2_FLIPINTERVAL` (0x00200000), and ORs IMMEDIATE when it has
  `DDCAPS2_FLIPNOVSYNC` (0x00400000). In ddraw.dll the block is filled from
  ddCaps first (0xBAAC67C3) but the driver's GETD3DCAPS8 answer replaces it
  whole, so a DX8-level driver must repeat the bits there. The same two
  bits gate the swap chain's flip flags (d3d8.dll 0x45BB56: IMMEDIATE ->
  DDFLIP_WAIT | DDFLIP_NOVSYNC, intervals 2/3/4 -> DDFLIP_INTERVALn). The
  HAL sets them: the runtime offers 8000000f, and `d3d8test present`
  measures ONE 59.9, IMMEDIATE 4464, TWO 29.9, THREE 19.9, FOUR 14.9
  presents a second at 60 Hz, with the driver's forced vsync and
  frame-limit combinations unchanged (2026-11-15). Without the bits the
  runtime offers 00000001 and DX8 games present at ONE (2026-11-08).
- **`D3DPTEXTURECAPS_PROJECTED`**: without it the runtime rewrites
  `D3DTTFF_COUNT3 | D3DTTFF_PROJECTED` to `COUNT2` before the driver sees
  it, on hardware vertex processing too (BumpWaves' undivided water stripes,
  HAL log `ttff 2`, 2026-11-07).
- **Bump formats in DX8**: the runtime passes Q8W8V8U8 and V16U16 as
  `DDPF_FOURCC` with the D3DFORMAT number as the FourCC (63, 64). Without
  them offered, 3DMark2001's Nature says "device does not support bump
  normal maps" (2026-11-07).
- **Caps bits that differ by version**: `D3DPTEXTURECAPS_TRANSPARENCY`
  (0x8) exists in the DX5-7 caps only. DX8 has no colour keying and no
  such bit (`hal32/d3d/init.c` masks it out of D3DCAPS8).
  `D3DCAPS2_FULLSCREENGAMMA` is the same bit as `DDCAPS2_PRIMARYGAMMA`
  (0x20000).
- **The driver version** that IDirect3D8 and 9 GetAdapterIdentifier and
  IDirectDraw7 GetDeviceIdentifier return is the numeric FILEVERSION of
  the HAL's DLL (NV50HAL.DLL, which they name as the driver), not
  nv50.drv's (2026-12-29).
- **The vertex shader handle** the runtime gives a declaration has bit 0
  set (3 for d3d8test's), and is the one SETVERTEXSHADER and
  DELETEVERTEXSHADER pass (2026-11-07).

## 5. Contexts

- **`dwhContext` in ContextCreate carries the application's interface
  version**: 4 for DX8 applications, 3 for IDirect3DDevice7 (the DX7 SDK
  samples, Deus Ex, Sega Bass Fishing), 2 for IDirect3DDevice3 (DX6), 1
  for IDirect3DDevice2 (DX5, Motorhead) and 0 for the DX3 interface.
  `d3dtest legacy` logs 2 for each of its IDirect3DDevice3 devices and 1
  for each IDirect3DDevice2 (the VM, 2026-12-22). vmhal9x's table, which
  `hal32/d3d/context.c` cites, adds 5 for DX9.
- **The structure is the DX7 form for every interface**: the DirectDraw
  local and the surface locals (`lpDDLcl`, `lpDDSLcl`, `lpDDSZLcl`, and `dwPID`
  is set too), never the legacy `lpDDGbl`/`lpDDS` interface pointers.
  The form follows the driver's level (a DrawPrimitives2 driver), not the application's. A HAL
  that read `lpDDS` as an interface object for `dwhContext < 3` took the
  local's `lpGbl` for `lpLcl` and the global's reference count (3) for
  `lpSurfMore`. Motorhead died in the dereference with DirectDraw's lock
  held and the desktop froze with the CPU idle (2026-11-10, §10).
- **The Z buffer may come later**: even when one exists, the runtime may
  create the context without it and attach it with the first
  DrawPrimitives2's `SETRENDERTARGET` (target handle, Z handle)
  (2026-11-03).
- **The first DrawPrimitives2 of a context** sets 45 render states and 192
  stage states (8 stages x 24) to their defaults (DX7, 2026-11-03).
- **DX8 contexts** send the stage filters as `D3DTEXF_*` numbers, the
  defaults arriving as MIPFILTER 0 (which DX7 lacks). DX7 contexts send
  the DX7 `D3DTFG_`/`D3DTFN_`/`D3DTFP_` numbers. With the DX8-level
  driver the numbering follows the application's interface
  (`hal32/d3d/draw.c` maps for interface 4 and up, and d3dtest's DX7 filter
  scenes and d3d8test's DX8 ones pass).
- **DX8 applications number lights freely**: 3DMark2001 uses numbers
  above 31, more of them in high detail. A HAL that dropped lights from 32
  up left Dragothic's rider, the High Polygon Count creatures and the EMBM
  creature black (2026-11-07). The HAL keeps 128 slots keyed by the
  application's index (`hal32/d3d/tnl.c` `light_slot`, and d3d8test checks a
  light numbered 1000).
- **Most entry points arrive with the Win16 lock held. CreateSurfaceEx
  and GetDriverInfo from Direct3D 8 do not.** Counted per entry point
  with KERNEL32 ordinal 96 (`_ConfirmWin16Lock`) over `ddtest`,
  `d3d8test` and `d3dtest` (2026-11-14): Blt, Flip, GetBltStatus,
  GetScanLine, WaitForVerticalBlank, Lock (count up to 3),
  CanCreateSurface, CreateSurface, DestroySurface (DDHELP's too),
  GetAvailDriverMemory, ContextCreate, ContextDestroy, DestroyDDLocal
  and DrawPrimitives2 (DX7 and DX8 contexts) with it on every call.
  GetDriverInfo 88 with, 64 without (d3d8test's process).
  CreateSurfaceEx 136 with, more than 4096 without (d3d8test's process
  and a DX7 child of `ddtest reclaim`). The Win16 lock is not the
  runtime's only serialisation across processes: entries without it did
  not overlap any other either (below). Not counted in that census:
  DllMain, GetFlipStatus, the Clear callbacks, ContextDestroyAll and
  games. DriverInit and 3DMark2001 SE are counted below.
- **Entries the runtimes never called in the fault-injection runs**
  (2026-11-14): Clear, Clear2 and SetRenderTarget (DX5 interfaces in
  `d3dtest legacy`, DX7 in `d3dtest`, D3D8 in `d3d8test` and `haltest`:
  clears and targets arrive as DrawPrimitives2 tokens), GetDriverState.
  `IDirectDrawSurface::GetFlipStatus` reaches GetFlipStatus,
  `IDirect3DDevice8::ValidateDevice` reaches ValidateTextureStageState,
  and D3D8's `CreateDevice` calls GetDriverInfo.
- **What reaches the rarely called entries** (DirectX 9.0c's
  D3DIM700.DLL, `d3dtest entries` and `d3dtest exitlive`, 2026-11-17):
  - Clear, Clear2 and SetRenderTarget are not reached through any
    interface: `IDirect3DDevice7::Clear` and `SetRenderTarget`,
    `IDirect3DViewport3::Clear2` and `Clear` (background material),
    `IDirect3DDevice3::SetRenderTarget`, `IDirect3DViewport2::Clear`,
    `IDirect3DDevice2::SetRenderTarget` and the DX3 interface's
    `IDirect3DViewport::Clear` (a device from the surface's
    `QueryInterface(IID_IDirect3DHALDevice)`, ContextCreate interface 0)
    all arrive as DP2 `CLEAR` and `SETRENDERTARGET` tokens, each clear
    read back right, and `SehTest` armed on each of the three entries fired
    no fault. A driver that reports DrawPrimitives2 gets no other path.
  - **GetDriverState is `IDirect3DDevice7::GetInfo`** for an id the
    runtime does not answer itself: ids 1-3 (TEXTUREMANAGER,
    D3DTEXTUREMANAGER, TEXTURING) return S_FALSE without a call into the
    HAL. Id 4 arrives as GetDriverState with `dwFlags` 4 and the
    context's handle, and the HAL's DDERR_UNSUPPORTED comes back to the
    application as E_FAIL (80004005).
  - **ContextDestroyAll is DDHELP's cleanup of a DX7-family process that
    ends with DirectDraw objects alive**: a DX7 device, its target and
    DirectDraw left at ExitProcess (`d3dtest exitlive`) give DDHELP's
    `ContextDestroyAll: pid <the process>, 1 contexts`, then
    DestroyDDLocal. Sega Bass Fishing's own exit gives one with 0
    contexts after its ContextDestroy. A process that releases
    everything (`d3dtest entries`) gets none. A D3D8 process terminated
    with a device alive (`haltest role d3d8`, `rcremote kill --hard`)
    gets DDHELP's ContextDestroy of its context instead.
- **The D3D8 runtime hands a state block over whole**: STATESET BEGIN,
  the recorded states and END arrive in one DrawPrimitives2 batch at
  EndStateBlock, whatever happened between BeginStateBlock and
  EndStateBlock (a Clear and a lock of the target, which flush the
  command buffer, did not make the BEGIN arrive early). Two processes
  recording at once (`haltest sb`, BeginStateBlock and EndStateBlock
  interleaved across them by semaphores, 20 rounds) gave 24 blocks
  recorded whole, one after the other, and never "BEGIN while another
  context records" (2026-11-14, with the HAL recording per process and
  per context alike).
- **DX7 texture creation and DriverInit arrive without the Win16 lock
  too** (LockCensus, `haltest stress`, 2026-11-14, counts per process):
  every CreateSurfaceEx of a DX7 process making mipmapped textures through
  IDirectDraw7, about a third of a D3D8 process's CreateSurfaceEx and all
  of its GetDriverInfo, a DriverInit. Every other entry of those runs
  (Blt, Lock, CanCreateSurface, CreateSurface, DestroySurface,
  DrawPrimitives2, ContextCreate, ContextDestroy, DestroyDDLocal,
  GetAvailDriverMemory) with it. 3DMark2001 SE's default run (counts at
  the last power of two logged, so lower bounds): CreateSurfaceEx 8192
  with, 14765 without. GetDriverInfo 406 with, 512 without. DriverInit 32
  without. With it every one of DrawPrimitives2 (262144), Flip (65536),
  ValidateTextureStageState (16384), DestroySurface, Lock, Blt,
  CreateSurface, CanCreateSurface, ContextCreate, ContextDestroy,
  DestroyDDLocal, GetAvailDriverMemory. Not called by it: Clear, Clear2,
  SetRenderTarget, GetFlipStatus, ContextDestroyAll, GetDriverState.
- **HAL entries do not overlap, even those without the Win16 lock**
  (`haltest stress`, 2026-11-14): with every CreateSurfaceEx kept inside
  20 ms (LockHoldMs 20, `Sleep(1)` in a loop) beside a dd, a tex7 and two
  d3d8 processes for 30 s and 60 s, the HAL's "entered while" detector
  logged nothing, and the other processes did not get in meanwhile: they
  slowed down (60 s: tex7 2375 iterations, dd 737, a d3d8 child 98.
  Without the hold 13813, 12116 and 23470 in 20 s). Without the hold, 20 s
  with 42332 CreateSurfaceEx without the Win16 lock: no overlap either.
  Something besides the Win16 lock serialises the callbacks across
  processes: DirectDraw's own critical section, which DDRAW.DLL's entries
  take and which was held at every read while processes stayed inside
  CreateSurfaceEx (section 10, "DDRAW.DLL's lock is one critical section
  in its shared data"). Two processes inside the HAL at once cannot be
  forced through the runtime from these programs.
- **DDERR_SURFACEBUSY from Blt and Lock while another process holds a
  video-memory lock**: a DirectDraw process blitting 64x64 surfaces beside
  a D3D8 process that locks its render target after every draw got
  DDERR_SURFACEBUSY from Blt (DDBLT_WAIT) in 10874 of 12116 iterations
  in 20 s, and never with the two in one process (`haltest mix`). DDBLT_WAIT
  does not wait for it. Retried after `Sleep(1)`, 59 retries in 2789
  iterations got through (2026-11-14).
- **"DestroySurface entered while DrawPrimitives2 is inside"**
  (3DMark2001, 2026-11-07) is the cleanup after a process that died
  inside the HAL, not two live processes: both logs with the line have
  it directly after the 280-character log line that overflowed
  `wvsprintf`'s buffer (§10), as the last lines before the hang, and the
  clean runs of that day have none. `d3d8test` beside four `ddtest
  desktop` runs: 45 changes of process between entries, no overlap
  (2026-11-14).

## 6. DrawPrimitives2: what arrives

### DX7 and older interfaces

- **Vertices** come from the runtime's system-memory vertex buffer surface
  (`lpDDVertex`), pre-transformed, FVF 0x1c4 (XYZRHW, diffuse, specular,
  one texture coordinate set, 32 bytes) or 0x144 (XYZRHW, diffuse, one
  set, 28 bytes), not `D3DHALDP2_USERMEMVERTICES`, for the plain HAL
  device (Boids, Billboard, 2026-11-03). Sega Bass Fishing's
  untransformed draws came with flags 0x8, 0x9 and 0x1c (2026-11-13),
  and 0x1 is `D3DHALDP2_USERMEMVERTICES`, although the trace notes describe
  all its draws as coming from vertex-buffer surfaces
  (questions-settled.md 16).
- **`dwFlags` in**: 0x8 (SWAPCOMMANDBUFFER), 0xc, 0x1c (with
  SWAPVERTEXBUFFER, REQVERTEXBUFSIZE). A driver that swaps nothing and
  returns the flags as they came is accepted, and the runtime carries on
  (2026-11-03, still the HAL's behaviour).
- **Tokens seen from DX7 samples** (about 20 s of each): WINFO,
  RENDERSTATE, TEXTURESTAGESTATE, VIEWPORTINFO, SETRENDERTARGET, CLEAR,
  POINTS, LINELIST, LINELIST_IMM, TRIANGLESTRIP, TRIANGLEFAN_IMM,
  INDEXEDTRIANGLELIST2, all sized by the DDK layouts.
- **Clear** arrives as a DP2 `CLEAR` token, and `Clear2` is not called, nor
  D3DCallbacks2's `Clear` (2026-11-03). The same holds for the DX6, DX5
  and DX3 interfaces' viewport clears (2026-11-17, section 5).
- **No throttling**: without drawing, Boids made 188,735 DrawPrimitives2
  calls (10.8 million draw tokens) in about 20 s windowed.
- **The plain HAL device gets no SETTRANSFORM**, even for untransformed
  vertices the runtime transforms itself. The projection reaches the
  driver only as `WINFO`'s w range, sent again after each
  `SetTransform(PROJECTION)`: 1 .. 1 for identity and orthographic
  matrices, 1 .. 19.999 for a perspective one with near 1 and far 20. A
  T&L HAL context gets both (d3dtest TF, 2026-11-13). The table-fog
  depth select reads the range (`hal32/d3d/draw.c` `vs_constants`).
- **The T&L HAL device gets untransformed vertices** with SETTRANSFORM
  (DX6 numbering: type 1 WORLD, 3 PROJECTION), WINFO, SETLIGHT and
  SETMATERIAL. Sega Bass Fishing, ContextCreate interface 3: FVF 0x112
  (XYZ | NORMAL | TEX1), flags 0x8/0x9/0x1c, 17 SETLIGHT tokens a frame
  (lights 1-15 disabled, light 0 one directional), WINFO 1 .. 20021, a
  projection with near 1 and far at infinity (2026-11-13). Interface 3
  is a DX7 device (section 5), so this agrees with
  `shader/frontend/design.md` §8: DX6-and-older interfaces have no
  hardware T&L, and the runtime lights them with its DX6 rules and sends
  TL vertices.
- **SETTRANSFORM numbering**: a DX7 application's world matrices come as
  1, 4, 5 and 6 (`D3DTRANSFORMSTATE_WORLD` to `WORLD3`), a DX8
  application's as 256 + n (`D3DTS_WORLDMATRIX(n)`), the first one, which
  is `D3DTS_WORLD`, as 256 (the types `d3dtest` and `d3d8test` log, the
  VM, 2026-12-21). View and projection are 2 and 3, the texture matrices
  16 to 23. `hal32/d3d/tnl.c` handles all of them.
- **`D3DRENDERSTATE_SCENECAPTURE` (62) arrives as 1** in a DX7 context's
  first DrawPrimitives2 call, after its clear (`d3dtest`, the VM,
  2026-12-21).
- **Indices**: the runtime batches, and 3DMark2000's Adventure never sent an
  index beyond the call's `dwVertexLength` (the HAL's scan, 16 log lines
  budgeted, never fired, 2026-11-03). DRAWINDEXEDPRIMITIVE's
  MinIndex/NumVertices are not reliable bounds: applications pass 0..all
  of the buffer (`hal32/design.md`).

### DX8 applications

- **`dwVertexLength` is no size for DX8 calls**: 10 vertices of 32 bytes
  in every logged DX8 call since 2026-11-07, with draws or without.
- **`wPrimitiveCount` of a DRAWPRIMITIVE/DRAWPRIMITIVE2 header counts draw
  records**, each with its own start and PrimitiveCount
  (`D3DHAL_DP2DRAWPRIMITIVE`), and each draw reads exactly its own vertices
  (`hal32/d3d/dp2.c` `draw8`, 2026-11-10).
- **DrawPrimitiveUP hands the application's array to the driver** as
  user memory (`SETSTREAMSOURCEUM`): 204 vertices ending at a
  `PAGE_NOACCESS` page, stride 20 under a 28-byte FVF, drew with "stream 0
  from user memory: 204 vertices ... 4080 bytes read" (d3d8test,
  2026-11-10). Reading past the last vertex faults (in the old HAL: a
  fault inside DrawPrimitives2, Windows hung).
- **Short strides are legal**: DX8 does not check a stream stride against
  the declaration (CubeMap's teapot, FVF 0x112 of 32 bytes over a 24-byte
  vertex buffer, 2026-11-07).
- **Vertex and index buffers stay in the runtime's system memory**,
  announced by CreateSurfaceEx (caps 0x00810800 with DDSCAPS2 0x24/0x28
  for vertex buffers, 0x04000004/8 for index buffers, dynamic/static), and
  the driver is told of no Lock or Unlock without the D3DBuffer
  (`DDHAL_DDEXEBUFCALLBACKS`) callbacks (the profile shows 0.1 Lock calls a
  frame in 3DMark2001, 2026-11-09). What changes with those callbacks
  registered is not known (questions-settled.md 19).
- **Vertex declarations** (CREATEVERTEXSHADER without code) carry the
  `D3DVSD_*` tokens with `D3DVSD_END()` inside `dwDeclSize` (16 bytes
  for STREAM, two REGs, END). For fixed-function processing the runtime
  refuses SKIP, FLOAT4/UBYTE4 colours, SHORT2/UBYTE4/D3DCOLOR texture
  coordinates and SHORT4 normals with `D3DERR_INVALIDCALL` before the
  driver sees them. FLOAT1 point size and D3DCOLOR specular are taken
  (d3d8test probe, 2026-11-07), also with vertex shaders offered (the
  same probe on the VM and the test PC, 2026-12-22). No game seen sends
  a declaration: they use FVF codes, or software vertex processing where
  they want vertex shaders (the UT2003 demo, and 3DMark2001's shader
  tests on a driver that offers no vertex shaders).
- **State blocks are the driver's job.** The DX8 runtime sends
  `D3DDP2OP_STATESET` (BEGIN, END, EXECUTE, CAPTURE, DELETE) to a
  DX8-level driver for a non-pure HAL device and emulates nothing. The
  tokens between BEGIN and END come in the same DP2 buffer as everything
  else. Ignored, CD3DFont's capture and its two applies per text draw left
  its alpha test and blending set in every DX8.1 SDK sample (meshes with
  material alpha 0 vanished). OptimizedMesh sends 116446 in one context. A
  `D3DSBT_ALL` block from CreateStateBlock arrives as BEGIN, about 21 KB of
  state tokens, END (2026-11-07). CREATE (pure devices only) is not seen.
  - **MultiplyTransform is never recorded**: while a block is being
    recorded it changes the device's transform at once and is not in the
    block (d3d8test, 1336 pixels = exactly the at-once picture,
    2026-11-10, and Wine's `test_multiply_transform` agrees). The DX8.1
    runtime sends the token outside the recording.
  - **CAPTURE refreshes shader constants and the pixel shader handle** as
    well as the recorded states (d3d8test `state block D3DSBT_ALL ...` and
    `state block recorded: SetPixelShader ...`, 2026-11-07).
  - 3DMark2001 sends no state blocks.
- **TEXBLT and system-memory Blts carry signed formats too**: 3DMark2001
  Nature's Q8W8V8U8 normal map reaches video memory that way, as a FourCC
  surface that is not compressed (2026-11-07).
- **Around pixel shaders, Windows gives** (from Wine's tests, which record
  Windows' results): no specular add
  after a pixel shader (vs + ps + SPECULARENABLE gives 0x7f00, while the
  fixed-function pixel stage behind a vs adds it, 0x7f3f,
  `test_specular_shaders`). Fog after a ps below 3.0 is the
  fixed-function fog stage, oFog the factor as it is, table fog winning
  with the fragment depth, no oFog meaning fully fogged
  (`fog_with_shader_test`). Programs for ps 1.1 get the [-8, 8] range when ps
  1.4 is advertised (`cnd_test`). d3d8test has scenes for the fog
  (`fog_with_shader_test`), cnd and constant-clamp cases, which pass on
  the card (2026-11-07).
- **Signed formats as Windows drivers sample them** (Wine's
  `test_signed_formats`): L6V5U5 du/dv 15 -> 1.0 and -16 -> -1.0 (negative
  v as v * 8, positive v as v * 8 + v / 2 in 8-bit terms), luminance
  round(L * 255 / 63) (`hal32/d3d/texconv.h`).

A DX8-level driver announces no DX9 query types, and no query token has
arrived (questions-settled.md 10).

### Palettes

From `d3dtest palprobe` and `d3d8test palprobe` (the VM, 2026-12-21),
which log what reaches the HAL for P8 textures on the DX7, DX6, DX5 and
DX8 interfaces:

- **Every interface hands a texture's palette over in DrawPrimitives2.**
  Before the first draw that samples a P8 texture comes `SETPALETTE`
  (the palette handle, the palette's `DDRAWIPAL_*` flags, the
  CreateSurfaceEx handle of the texture's top level), then
  `UPDATEPALETTE` with all 256 entries. A `SetEntries` between two draws
  sends an `UPDATEPALETTE` before the second, in the same buffer. A
  `SetPalette` of another palette sends `SETPALETTE` and `UPDATEPALETTE`
  of it. DirectDraw's palette callbacks (CreatePalette, SetPalette,
  SetEntries, DestroyPalette), registered for the probe, are never called
  for a texture's palette. The live surface local's `lpDDPalette` is set
  too, and `dwContentsStamp` grows with every `SetEntries`.
- **The handles.** DX5 to DX7: the palette handle is the palette
  global's `dwHandle`, numbered from 1 for each DirectDraw object, and a
  released palette's number is given out again. No token says a palette
  is gone. A mip chain gets one `SETPALETTE`, for its top level, and
  `SetPalette` on a lower level fails with `DDERR_NOTONMIPMAPSUBLEVEL`.
  DX8: the handle is the palette's number + 1. `SetCurrentTexturePalette`
  and `SetTexture` send `SETPALETTE` for the bound texture with the
  palette then current, and `SetPaletteEntries` an `UPDATEPALETTE`.
- **`UPDATEPALETTE`** carries `wStateCount` 1, one
  `D3DHAL_DP2UPDATEPALETTE` and its `wNumEntries` DWORDs. An entry is a
  `PALETTEENTRY` read as a DWORD: red in the low byte, then green,
  blue and `peFlags` in the top byte (0x00ff0300 is R 0, G 3, B 255).
- **Alpha.** `peFlags` arrives as the application gave it, with and
  without `DDPCAPS_ALPHA`. Only `SETPALETTE`'s flags tell the two apart:
  0x381 without, 0x2381 with (`DDRAWIPAL_ALPHA`, 0x2000). DX8 sends
  0x2201: its palettes always have alpha, 0xff unless the application
  sets another with `D3DPTEXTURECAPS_ALPHAPALETTE` reported.
  `CreatePalette(DDPCAPS_ALPHA)` needs no palette cap of the HAL.
- **Managed textures.** DX7 announces the system-memory original's
  palette first, then makes the video copy, sends `SETPALETTE` and
  `UPDATEPALETTE` for the copy's handle and fills it with a TEXBLT.
- **A DX8 state block** that records `SetCurrentTexturePalette` reaches
  the driver as no token while it is recorded. `ApplyStateBlock` sends
  the `SETPALETTE` (`d3d8test p8`).
- **Without P8 in the format list** DirectDraw still creates video-memory
  P8 textures on every interface, while DX8 refuses `D3DFMT_P8`:
  `CheckDeviceFormat` gives `D3DERR_NOTAVAILABLE`, `CreateTexture`
  `D3DERR_INVALIDCALL`.
- **The DX5 interface** has no managed textures: `GetHandle` of a
  `DDSCAPS2_TEXTUREMANAGE` texture fails with `DDERR_INVALIDOBJECT`, and
  of a texture whose width is no power of two with
  `D3DERR_TEXTURE_BADSIZE`.

## 7. Legacy Direct3D (DX3, DX5 and DX6 applications)

- **CreateSurfaceEx handles exist for every interface.** For Motorhead
  (interface 1, DX5) the runtime calls CreateSurfaceEx for the render
  target, the Z buffer, textures (video and system memory) and command
  buffers like for a DX7 application (2026-11-10).
- **`D3DRENDERSTATE_TEXTUREHANDLE` carries the CreateSurfaceEx handle** of
  the texture's surface (`TEXTUREHANDLE 210 -> stage 0`, and 210, 158, 74, 176
  were all handles Motorhead's textures were created with). `TextureCreate`
  / `TextureDestroy` are not registered and nothing misses them.
- **The runtime translates at least part of TEXTUREMAPBLEND**:
  `TEXTUREMAPBLEND` 2 (MODULATE) came once at the start together with
  stage 0 `COLOROP MODULATE / TEXTURE / DIFFUSE` (Motorhead,
  2026-11-10). The values themselves reach the driver all the same:
  `d3dtest legacy`'s 1 (DECAL) and 2 arrive as render state 21
  (2026-12-20). Which other values and which DX5 filter and address
  states the runtime turns into stage states besides is not known
  (questions-settled.md 30). The HAL maps them to stage 0 itself
  (`hal32/d3d/legacy.c`, Wine's ddraw table), and both paths work in
  `d3dtest legacy` through IDirect3DDevice3 and IDirect3DDevice2.
- **DX7's SetTexture of a mip level or a cube face binds texture handle 0**
  (no texture): the call succeeds and the driver sees handle 0 (d3dtest,
  `ctx N stage 0 texture handle 0`, 2026-11-10). D3D8's SetTexture takes
  whole textures only.
- **Colour keys are read from the runtime's own surface local at draw
  time**: two SetColorKeys between the draws of one DrawPrimitives2 batch
  make both draws see the later key, on the HAL and on the RGB device
  alike (`d3dtest ckey`, 2026-11-10). A copy of the local taken at
  CreateSurfaceEx has no `ddckCKSrcBlt`. Read that way, keys work on
  managed textures too (`d3dtest ckey` "colour key, managed texture",
  2026-11-10).
- **`IDirect3DDevice7::Load` (TEXBLT) refuses a NULL source rectangle**
  (`E_INVALIDARG`, 2026-11-03).
- **Fog semantics Windows gives** (from Wine's tests, which record
  Windows' results. The HAL matches them, d3dtest TF 2026-11-13):
  XYZRHW vertices under a perspective projection get w fog (w = 1/rhw),
  not z fog (`test_table_fog_zw`). LINEAR table fog with FOGSTART ==
  FOGEND is a step at FOGEND (`test_fog_special`), while vertex fog fogs
  everything. W fog came with DX6. Not known: whether NVIDIA's Windows
  driver interpolates the fog z linearly on the screen or
  perspective-correctly under varying rhw (questions-settled.md 35).
- **ZBIAS** (DX5-DX8): what applications expect is a polygon offset of n
  steps of the Z format they asked for (the HAL's measured units,
  2026-11-13). Wine's legacy depth bias adds a slope factor of n. That
  factor puts Motorhead's shadow over its car (DX5, `docs/software.md`
  "Motorhead"), while the DX7 and DX8 games on record run with it, so
  the HAL keeps it for DX7 and DX8 contexts only (`hal32/design.md`
  14).
- **The DX7 runtime gives no way to swap the HAL for software.** The DX7
  reference rasterizer is not installed (the SDK ships only its symbols,
  so `enablerefrast.reg` finds nothing), and the SDK's EnableRefRast only
  adds the reference device to the enumeration. Nothing hands an
  application the RGB device in place of the HAL (2026-11-03,
  2026-11-13).
- **The RGB software device is a loose reference** (d3dtest, 2026-11-03):
  it draws pixels on right edges and leaves out pixels on left edges
  through pixel centres (the top-left rule broken). It expands 5/6-bit
  channels by shifting (16-bit textures within 7 levels of a bit
  replication). Its bilinear weights are coarse (5 levels off). It
  ignores the LOD bias. It does one texture stage. It interpolates colours
  linearly on the screen (up to 9 levels off perspective-correct across
  large triangles). It does not texture untransformed vertices (vertex
  colour, or nothing with texgen).
- **DX3 execute buffers reach DrawPrimitives2 as they are**
  (IDirect3DDevice, ContextCreate interface 0): `dwFlags` 2
  (`D3DHALDP2_EXECUTEBUFFER`), the command surface the application's
  execute buffer (a CreateSurfaceEx handle with caps 0x00800800 made for
  it) from its instruction offset in `dwCommandOffset`, the vertices the
  runtime's TL buffer (64 KB, 2048 vertices of FVF 0x1c4). The runtime's
  parser (GUID_D3DParseUnknownCommandCallback) refuses PROCESSVERTICES
  (9) and EXIT (11) with `D3DERR_COMMAND_UNPARSED`. Handed that error
  with `dwErrorOffset` at such an instruction, counted from the command
  surface's start, the runtime does the instruction and calls again from
  the next one, and an EXIT so handed ends the Execute with D3D_OK.
  Counted from `dwCommandOffset`, the Execute returned 1 and drew nothing
  (d3dtest legacy L1, 2026-12-06). In a whole run of the Shadows of the
  Empire demo, whose calls start at instruction offsets up to 16660, no
  PROCESSVERTICES reached the HAL: the runtime does the ones before the
  first instruction it hands over itself (2026-12-06).
- **The Shadows of the Empire demo (DX3) takes its Z depth from the
  device description** (`D3DDEVICEDESC.dwDeviceZBufferBitDepth`): a
  32-bit Z buffer when it offered 16, 24 and 32, a 16-bit one when it
  offered 16 alone. It clears the Z buffer through a write-only Lock
  (flags 0x20) every frame and sends no CLEAR (the HAL's log,
  2026-12-06). What the HAL does about it: `hal32/design.md` 14.

## 8. DX9 applications on a DX8-level driver

- The 9.0c runtime runs DX9 applications on a DX8-level driver through
  its own conversion (`docs/architecture.md`). d3d9.dll asks
  GetDriverInfo2 for D3DCAPS9 (type 16, 304 bytes) under version 902,
  and when the driver declines, for D3DCAPS8 and the DX8 format list
  under version 802 (2026-12-29).
- **A DX8-level driver cannot offer a DirectX 9 cap.** d3d9.dll takes the
  bits DirectX 8 does not know out of the caps of a driver that
  answered D3DCAPS8. RasterCaps is cut to 0x00F7F19F (0x42B4D4), without
  DEPTHBIAS and SLOPESCALEDEPTHBIAS: a HAL that returned 0x06326191 gave
  the program 0x00326191. A driver that answers D3DCAPS9 keeps
  0x0F77E191 (0x42B3B6), which has both. (d3d9.dll 4.09.00.0904: static
  disassembly, and seen in the VM, 2027-01-01.)
- **Render states that DirectX 8 does not know** (numbers from 172 on, so
  SLOPESCALEDEPTHBIAS 175 and DEPTHBIAS 195): d3d9.dll has a limit for a
  DX8-level driver (0x484B30: 172, or 174 with N-patches), but a plain
  SetRenderState looks at it only for the states in the runtime's own
  table (0x416C78), and these two are not in it (0x46623D to 0x4662E1).
  They go out as DP2 RENDERSTATE tokens. On a pure device (0x46C38D), for
  the device's defaults and when a state block is applied (0x47D54F) the
  limit holds, and the driver does not see them. So a value that a state
  block takes back stays in the driver, and a SetRenderState of 0 after it
  does not go out either: the runtime has the 0 already. (Static
  disassembly of 4.09.00.0904, and seen in the VM but for the pure device,
  2027-01-01.)
- A managed volume texture made, locked, drawn and changed through
  IDirect3DDevice9 needs nothing DX8 does not (2026-12-29).
- Max Payne 2 v1.01 runs with its vertex and pixel shaders on the
  DX8-level device.

## 9. Surfaces and handles

- **CreateSurfaceEx covers** the render target, the Z buffer, the
  textures, and the runtime's system-memory vertex and command buffers
  (caps `DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY`, ddsCaps2 0x40 or
  0x20 on two of them), each with its `dwSurfaceHandle` (DX7,
  2026-11-03), and for DX8 the vertex and index buffers too (2026-11-07).
- **Releases**: a handle is released with `fpVidMem == 0` and reused by the
  runtime later. The release names the top surface only (not its mip
  levels or attached surfaces), and video-memory surfaces get no release
  at all, only DestroySurface. A handle table that counted on releases
  overflowed in 3DMark2000 ("handle table full" 698 times, 2026-11-06).
  3DMark2000's texture tests hold more than 4096 handles at once.
- **The DX8 runtime's CreateSurfaceEx locals are temporary**: a vertex
  buffer's local read during a later draw had `fpVidMem` 4, video-memory
  textures' locals likewise (the global is not the one CreateSurface
  tagged). Anything needed later must be copied during the call
  (2026-11-07).
- **Those temporary locals come from DirectDraw's shared heap, and their
  addresses come back as other surfaces' locals, in other processes
  too**: with a D3D8 process and a DX7 process side by side, DestroySurface
  in the DX7 process names locals (0x931f8d4c, 0x932001cc, 0x931f8db0,
  0x931fffe8, 0x932006a4) at which the D3D8 process's CreateSurfaceEx brought
  its vertex buffer (caps 0x00810800) and the system and video copies of
  its managed textures (2026-11-14, `haltest stress 15 d3d8,tex7`, the
  HAL logging each DestroySurface whose local equals the local of
  another process's handle entry: 15 of them, at five addresses, before
  600 draws were done). A driver that drops a
  handle because DestroySurface names "its" local drops live handles of
  the D3D8 process (a DX7 process releasing textures took the D3D8
  process's handles with them: 0.4 % of that run's draws wrong while the
  HAL matched the local, 0 since). What identifies a surface for its whole life is the
  driver's own record of the memory, not the local
  (`hal32/d3d/hown.h`).
- **D3D8 fills a managed texture's video copy with a TEXBLT token**
  (source: the system copy's handle, destination: the video copy's),
  unlike DX7's DirectDraw Blt below (2026-11-14:
  `texblt 9 <- 8 at 0,0 src 0,0-16,16`, handle 8 caps 0x00001800,
  handle 9 caps 0x10005000). The video copy's memory is whatever the
  allocation held: with the source handle gone the texture shows the
  texture released just before it (the same record, address and
  block-linear copy come back).
- **Managed textures** (`DDSCAPS2_TEXTUREMANAGE`, 0x10 in ddsCaps2): the
  runtime first creates the system-memory copy, then the video-memory copy
  (ddsCaps2 0x00100000), and fills it with a DirectDraw Blt, not a TEXBLT
  token (2026-11-03). While it cannot load one, it announces the handle
  again with CreateSurfaceEx every frame (BumpWaves' bump map, 278 times in
  one run).
- **A video-memory texture created without its own pixel format** has the
  display's format.
- **The render target of a DX7 application**: windowed, an offscreen
  video-memory surface with `DDSCAPS_3DDEVICE` (292x254 for Boids),
  presented by Blt to the primary. Full screen, a flip chain of two
  buffers with `DDSCAPS_3DDEVICE`, the context renders into the back
  buffer and Flip presents (2026-11-03).
- **DXT surfaces**: the rows of 4x4 blocks are packed one after the other
  (as applications copy them), the driver's `lPitch` is the whole size,
  and DirectDraw reports it to the application as `dwLinearSize`
  (Windows' behaviour per Wine's tests, `hal32/design.md`).
- **Volume textures** (DX8, `d3d8test volume`, the VM, 2026-12-29):
  - Each mip level is a surface of its own with `DDSCAPS2_VOLUME`
    (0x00200000) in ddsCaps2, the lower ones with
    `DDSCAPS2_MIPMAPSUBLEVEL` too. Its slices stand in the low word of
    dwCaps4. No capability bit in DDMoreSurfaceCaps is needed.
  - The application's SlicePitch is the driver's `lSlicePitch`. DXT1-5
    slices with packed rows of blocks and `lPitch` as for 2D surfaces
    (above) come out right.
  - A locked box arrives in DDHAL_LOCKDATA's `rArea` with `bHasRect` set:
    left and right in the low words, front and back in the high words of
    the same two fields, top and bottom plain. The lock flags are 0x841,
    without `DDLOCK_HASVOLUMETEXTUREBOXRECT` (0x8000). Without a box
    `bHasRect` is 0 and `rArea` holds leftovers. Only dynamic volumes
    are locked in the driver. The runtime locks managed and
    system-memory ones itself.
  - Managed volumes and UpdateTexture come as one `D3DDP2OP_VOLUMEBLT`
    for all levels, with the box that was locked, not the whole volume.
  - Outside `D3DPOOL_SCRATCH` a volume has at most as many levels as its
    width or height gives. 4x4x64 with four levels, or with 0 (all),
    fails with D3DERR_DRIVERINTERNALERROR in system memory too, and
    the driver is not asked.
- **Handles belong to a DirectDraw local** (one per process and DirectDraw
  object). The table is keyed by both (`hal32/d3d/context.c`).
- **Texture memory as applications see it**: a 1024x1024x32 texture and a
  render target each take 4096 KB of `GetAvailableTextureMem` at creation,
  the same after drawing, 0 after Release (2026-11-10).

## 10. Process lifetime and the shared-arena HAL

- **DDHELP calls into the HAL** to clean up after processes: a context
  destroyed by DDHELP's `ContextDestroyAll (pid fffd4151)` followed within
  8 ms the death of a process inside ContextCreate (pid fffd09fd)
  (Motorhead, 2026-11-10). After 3DMark2000 exited, DDHELP faulted in the
  HAL's `clear_entry` reading a surface copy at 006a5e70, an address in
  3DMark2000's private heap (2026-11-09). Every read of per-process data
  in a shared-arena DLL must check the owner first.
- **DirectDraw's own cleanup runs for ExitProcess and TerminateProcess**:
  a child with 6 surfaces and 2 textures (2216 KB) leaving either way got
  its memory back (246784 KB free again, VxD BOs 9 before and after)
  before the VxD's own reclaim had anything to do (`ddtest reclaim`,
  2026-11-10).
- **Windows announces processes to VxDs** with `Create_Process` (0x33) and
  `Destroy_Process` (0x34), the process in EDX: the value
  `GetCurrentProcessId` returns in ring 3 (EDX ffcf72e3 / fffe71eb, the
  family of the HAL's logged pids such as fffd2065, serial log
  2026-11-10, `vxd/SOURCES.md`). At `Create_Process` the process that
  runs is the creator, not the new one (the reference VM, 2026-12-04).
- **A VxD names the process that calls it** with VWIN32's
  `VWIN32_GetCurrentProcessHandle` (002Ah, service 000Dh): EAX is the
  ring-0 handle of the Win32 process whose thread runs, also inside a
  16-bit driver's PM API call. A pid is that handle XOR one value per
  boot: 6e2b148d in one boot, 6e2b1473 in the next, the same for every
  process that owned a buffer and for the creators' handles at
  `Create_Process`. The handle is also `tagProcess` in DeviceIoControl's
  DIOCParams. GDI's `SetDeviceGammaRamp` reaches nv50.drv's
  `DDIGammaRamp` on the calling program's thread: its GAMMA_SET named
  gammatest (pid fffd2845, handle 91d63cc8), its killed child, gltest,
  and DDHELP (pid fffd5ddb) when it cleans up after a killed program
  (the reference VM, `gammatest` and `gltest swap:gamma`, 2026-12-04,
  `vxd/process.c`).
- **The DLL's one import table is patched by the first process.** A
  shared-arena DLL may import only from DLLs that are in the shared arena
  in every process: KERNEL32 (image base 0xBFF70000), USER32 (0xBFC00000),
  GDI32 (0xBFF20000), ADVAPI32 (0xBFE80000). MSVCRT (0x78000000) is per
  process. A HAL that imported memset/memcmp from msvcrt.dll (supplied by
  the gcc driver's default `-lmsvcrt`) hung Windows in the second
  Direct3D process's first ContextCreate: its import slot (0xB0297108)
  held 0x78001000, where nothing is mapped in the second process (QEMU
  monitor, 2026-11-03, docs/toolchain.md).
- **ADVAPI32's registry functions are VxDCalls into VMM**
  (`RegOpenKeyExA` pushes service 0x10011 and calls KERNEL32 ordinal 2):
  no 16-bit thunk, no Win16 lock (disassembly, 2026-11-08).
- **Nothing in a DirectDraw/Direct3D callback may take the Win16 lock.**
  Callbacks run under DirectDraw's and Direct3D's locks, and a thread
  holding the Win16 lock may be waiting for those. KERNEL32 functions that
  thunk to 16-bit KERNEL take it: `FindAtomA` does (`push 21h` / `jmp` to
  the `mov cl, n` thunk dispatcher, KERNEL32 disassembly, 2026-11-03). A
  `mov cl, n` / `jmp` into the dispatcher gives a thunk away.
  `VirtualQuery` goes to VMM directly.
- **Threads, waits and what they cost** (the HAL lock rests on these,
  `hal32/design.md` section 3. KERNEL32 4.10.2222 disassembled in the
  reference VM, 2026-11-14):
  - Thread ids are system-wide: `GetCurrentThreadId` returns the
    thread's kernel object address xored with a constant (disassembly
    at 0xBFF813EC). The ids are of the same family as the pids (tid
    fffd415d in pid ffffc139).
  - `Sleep` is VxDCall 0x2A0009 into VWIN32 (disassembly at
    0xBFF92D08): no 16-bit thunk, legal with the Win16 lock held.
  - Windows 98 has no `OpenThread`: a thread killed while its process
    lives cannot be seen from another process.
  - `EnterCriticalSection` has no timeout and `TryEnterCriticalSection`
    is a stub, so a critical section cannot carry a time-out.
  - `OpenProcess`, `GetExitCodeProcess` and `CloseHandle` are
    KERNEL32-internal, with no `mov cl, n` thunk at their heads.
  - Cost in the reference VM (KVM): 1 000 000 x (`GetCurrentThreadId` +
    locked compare-exchange + store + release) take 18 378 ticks of the
    1 193 180 Hz counter, 15.4 ns each, and `GetCurrentProcessId` is 6.0 ns
    (7 155 ticks per million).
- **A fault inside a HAL callback is caught by the HAL's own frame**
  (`hal32/guard.c`, `hal32/seh.h`, measured 2026-11-14 with
  `tools/win98/sehtest` and `haltest fault`):
  - A processor fault in ring-3 32-bit code is dispatched on the
    faulting thread's own stack, below the faulting frame, through the
    chain at `fs:[0]`, innermost frame first: access violations
    (c0000005), integer division (c0000094), illegal instructions
    (c000001d), a call to an address outside any module (EIP 00000ff0).
    The handler is called as `int __cdecl h(EXCEPTION_RECORD *, void
    *frame, CONTEXT *, void *)`, and 1 passes the exception on. While it
    runs, the dispatcher has a frame of its own below ours, and a fault
    inside the handler reaches our frame again. No vectored handlers, no
    handler validation: a handler in the shared arena (0xB01xxxxx) with
    its record on the application's stack is taken, for entries that
    arrive with the Win16 lock (DrawPrimitives2, Blt, Lock ...) and
    without it (CreateSurfaceEx of a DX7 texture, with a DirectDraw
    process beside it), in DDHELP's cleanup thread (a DestroySurface
    during `ddtest reclaim`) and inside a mode change (the runtime's
    DestroySurface of a flip chain within SetDisplayMode).
  - The access-violation record carries two parameters, 0 and ffffffff,
    whatever the access: no read/write flag, no address.
  - KERNEL32's `RtlUnwind` (0xBFF88388) calls the handlers of the frames
    below the target with `EXCEPTION_UNWINDING`, leaves `fs:[0]` at the
    target and returns through VWIN32's continue service (VxDCall
    0x2A0015) with only ESP and EBP kept, no 16-bit thunk. A handler may
    then load its own stack pointer and jump. Changing the CONTEXT and
    continuing works too. A fault costs 1.0 to 1.5 us.
  - **Without a frame of the HAL's own (`SehOff` 1) a fault hangs
    Windows.** The unhandled fault's dialog cannot appear
    while the faulting thread holds the runtime's locks: case H
    (2026-11-14, a D3D8 process's DrawPrimitives2 faulted by `SehTest`):
    the screen stopped (the taskbar clock stayed at 5:30 for four
    minutes, a GDI screenshot came back black), KERNEL32's fault dialog
    ("Haltest", class #32770, owned by KERNEL32's process) existed and
    was never painted, the faulting thread stayed "inside
    DrawPrimitives2". Win32 code that needs no Win16 lock (rcagent,
    haltest's parent) ran on. Terminating the faulting process after 60
    s let the HAL lock be taken over at once, but DirectDraw stayed
    wedged: every Blt of other processes DDERR_SURFACEBUSY (887601ae),
    a new process's CreateSurface DDERR_NODIRECTDRAWHW (88760233), the
    screen still stopped. A reset ended it. Seen before: the msvcrt
    import and a stale surface local ("invalid page fault in module
    <unknown> at 0000:b0106fc4", 2026-11-03), a DX8 temporary local (the
    screen frozen behind the fault dialog, 2026-11-07), Motorhead's
    ContextCreate (desktop frozen, Ctrl+Alt+Del did nothing, 2026-11-10).
- **What an application gets after a fault answer** (`haltest fault`
  victims and the gate programs under `SehTest`, 2026-11-14):

  | Entry faulted | The HAL's answer | What the application saw |
  | --- | --- | --- |
  | DrawPrimitives2, D3D8 | DDERR_GENERIC, HANDLED | that frame's `Present` returns D3DERR_DRIVERINTERNALERROR (88760827), every other call S_OK. The device draws its next frames right (29 of 29, kinds 1 and 3-7) |
  | DrawPrimitives2, DX7 (d3dtest) | the same | the batch is lost: one scene wrong, the next ones right |
  | DrawPrimitives2 of a dead context (16 faults) | D3DHAL_CONTEXT_BAD, without running | every `Present` 88760827, nothing drawn. The device releases normally |
  | ContextCreate | DDERR_GENERIC | `CreateDevice` D3DERR_INVALIDCALL (8876086c) |
  | ContextDestroy | the slot freed, DD_OK | nothing |
  | CreateSurfaceEx | DDERR_GENERIC | D3D8 `CreateDevice` 88760827. DX7 `CreateSurface` of a mipmapped texture DDERR_GENERIC (80004005) |
  | GetDriverInfo (inside CreateDevice) | DDERR_GENERIC, `dwActualSize` 0 | nothing: the device is made and draws right |
  | ValidateTextureStageState | DDERR_GENERIC | `ValidateDevice` 80004005, the next pictures right |
  | CreateSurface, Blt, Lock, Flip, GetFlipStatus, WaitForVerticalBlank, GetScanLine | DDERR_GENERIC | that call returns DDERR_GENERIC (80004005). The next calls work |
  | DestroySurface | DDERR_GENERIC | nothing (`Release` returns 0). Inside a mode change, SetDisplayMode succeeds |
  | GetDriverState (`d3dtest entries`, 2026-11-17) | DDERR_GENERIC | `GetInfo` E_FAIL (80004005), as without the fault. The next calls and clears right |
  | ContextDestroyAll (DDHELP's, after `d3dtest exitlive`, 2026-11-17) | the process's slots freed, DD_OK | nothing: DestroyDDLocal follows, the next programs run (`d3dtest entries` 0 failures). A later process with the same pid gets its own context alone |

  Not reachable (section 5, 2026-11-17): Clear2, Clear and
  SetRenderTarget. A driver that reports DrawPrimitives2 gets clears and
  targets of every interface, DX3 to DX8, as DrawPrimitives2 tokens.
- **DDHELP does not call ContextDestroyAll again after a fault answer**
  (2026-11-17): answered DDERR_GENERIC, the process's slot stayed until a
  later process that got the same pid had its own ContextDestroyAll
  (`pid fffd9c13, 2 contexts`). With another pid it stays for good, and
  32 such slots would refuse every ContextCreate. The HAL's fault answer
  therefore frees every slot of the pid, as ContextDestroy's frees its
  slot (`FAULT: ContextDestroyAll's answer: pid fffd0f99, 1 contexts
  freed`, and the next process with that pid: `1 contexts`).
- **Neither runtime destroys a surface whose creation failed, nor one
  whose DestroySurface failed** (2026-11-14): after a failed
  CreateSurfaceEx (a DX7 mipmapped texture, four levels, or a D3D8
  device's surface) or DestroySurface the buffer objects went only with
  the process (the VxD's reclaim) and the HAL's records and `vid_used`
  stayed for good (28, 16, 16 KB). The fault answers of CreateSurface,
  CreateSurfaceEx and DestroySurface free what the HAL holds of those
  surfaces.
- **Windows 98 gives a new process the pid of one that has just
  exited** (a haltest parent's pid went to the d3dtest started next, and
  victims of consecutive runs had one pid, 2026-11-14): anything kept
  per process must be keyed by more than the pid (the HAL uses its VxD
  slot's cookie, `hal_process_key`).
- **`GetModuleFileNameA` waits for the process's loader lock.** It takes
  no Win16 lock and touches no disk: it copies the path KERNEL32 keeps
  with the module. But it does so inside the process's own critical
  section (process database + 0x60), and `LoadLibrary` holds that one
  while it maps the DLL and runs its `DllMain`. KERNEL32 orders this
  section before the Win16 lock: `CreateProcess` takes it, then the Win16
  lock, then KERNEL32's own. Most HAL entries arrive with the Win16 lock
  held (section 5), so a call there takes the two the other way round. A
  thread that waits for the Win16 lock in its `DllMain` or in
  `CreateProcess` and a HAL entry that waits for that thread would then
  stop Windows for good (KERNEL32 4.10.2222 disassembled. Measured in the
  reference VM, 2026-12-27, the other thread asleep for 1500 ms):

  | Call | Another thread holds the Win16 lock | Another thread is in a `DllMain` |
  | --- | --- | --- |
  | `GetModuleFileNameA` | 0 ms | 1496 ms, with the caller holding the Win16 lock too |
  | Toolhelp's process snapshot | 0 ms | 0 ms |
  | `OpenProcess`, `CreateFileA` of the VxD, `VirtualAlloc`, `RegOpenKeyExA` | 0 ms | 0 ms |
  | `FindAtomA`, for comparison | 1496 ms | 0 ms |

- **Toolhelp names a process by the same path.**
  `CreateToolhelp32Snapshot` with `TH32CS_SNAPPROCESS` and
  `Process32First` / `Process32Next` gave in `szExeFile` the string of
  `GetModuleFileNameA` in every case below. It takes KERNEL32's own lock,
  as `OpenProcess` does, and 7 us with the reference VM's desktop running.
- **Toolhelp names a process's parent, and never a wrong one.**
  `th32ParentProcessID` is made from the parent pointer in the child's
  process database (+0x48). `CreateProcess` takes a reference on the
  parent's database for it, and KERNEL32 gives it back when the child's
  own is freed. So while a child lives, its parent's ID belongs to no
  other process, also after the parent has ended. The snapshot lists the
  processes in the order they were created, a parent before its children
  (KERNEL32 4.10.2222 disassembled. Measured in the reference VM,
  2026-12-27: a child whose starter had ended at once started 300
  programs. All 300 stood last in the list, none got the starter's ID, and
  299 had the ID of the one before them. After the child's end, 100 of 100
  programs got the starter's ID in one run and none in another).
- **A process that has ended has no path.** It leaves the snapshot at
  once. `OpenProcess` with its ID still works while a child lives, and
  gives its exit code. Its modules and its command line are freed.
- **Toolhelp's snapshot is safe in `DllMain`.** It takes KERNEL32's own
  lock and no other. KERNEL32 takes the process's loader lock, which
  `DllMain` runs under, before that one.
- **Windows reports a program's path in the long form with A to Z in
  capitals**, however it was started: by its long, short or mixed path,
  by a relative name in a DOS box or from Start > Run
  (`C:\PPLONG~1\PATHPR~1.EXE` is `C:\PP LONG FOLDER NAME\PATH
  PROBE.EXE`), and from a CD. Letters outside ASCII keep the case the
  folder has. `GetShortPathNameA` turns them into capitals. A program on a
  SUBST drive has the SUBST drive's letter. The HAL sees the program's own
  path inside its entries, and DDHELP's in DriverInit (the reference VM,
  2026-12-27).
- **A thread killed inside a HAL entry point** can leave methods written
  and not kicked in a shared pushbuffer, and the HAL lock owned: the next entry from any process takes the lock over at
  once and drops the words (`hal_recover`). Measured 2026-11-14 with
  every CreateSurfaceEx held 2 s (LockHoldMs 2000): `haltest kill`
  terminated four DX7 texture makers inside CreateSurfaceEx, each taken
  over 0 ms after the death by the D3D8 process beside them (whose checks
  stayed right), and rcagent's `kill --hard` from the host one more,
  taken over by DDHELP's DestroyDDLocal, `ddtest desktop` 0 failures
  after it.
- **DDRAW.DLL's lock is one critical section in its shared data.**
  DDRAW.DLL 4.9.0.904 (image base 0xBAAA0000, its `.data` shared) makes
  three critical sections global at its first process's attach
  (`ReinitializeCriticalSection`, then KERNEL32's
  `MakeCriticalSectionGlobal`): DirectDrawCSect at 0xBAAF8370 (the
  pointer to it at 0xBAAFD7FC) and two at 0xBAAFD7E0 and 0xBAAFD7C0. 201
  of the 223 direct `EnterCriticalSection` calls in the DLL take
  DirectDrawCSect, and the entries take the Win16 lock beside it through
  KERNEL32's ordinals 97 and 98 on the pointer ordinal 93 gives
  (disassembly, 2026-12-04). KERNEL32's `EnterCriticalSection` follows the
  section's second DWORD to a shared object, decrements its DWORD at
  +0x10 and, when that does not reach 0 and the owner at +8 (a ring-0
  thread pointer) is not the caller, waits through VWIN32 (002A001Dh).
  The entry count is at +4, and `LeaveCriticalSection` wakes a waiter
  through 002A001Eh. Read through QEMU's monitor while `haltest kill 20`
  ran with LockHoldMs 2000 (400 reads, 0.5 s apart): an owner at every
  read, mostly one thread at a count of 1 or 2 for the whole run (the
  D3D8 child that ran throughout, each of its CreateSurfaceEx kept 2 s
  inside the HAL), now and then another, the DWORD at +0x10 at -1 to -3.
  After the run no owner, and the next DirectDraw program ran.
- **A thread killed inside the HAL leaves DirectDraw usable** (the
  reference VM, 2026-12-04): 19 TerminateProcess of DX7 texture makers
  inside CreateSurfaceEx (`haltest kill 5` and `kill 20`, LockHoldMs 2000)
  and 4 End Tasks of one hung there (`haltest endtask`: Ctrl+Alt+Del,
  End Task, End Task again at "This program is not responding") were each
  taken over by the next entry at once, and a DirectDraw child after
  each End Task and after the kills, and `ddtest desktop` afterwards, ran
  without a failure. On 2026-11-14, with an earlier build, two to four
  such kills had left the next DX7 or DirectDraw process stopped inside
  DirectDraw for good while a D3D8 process went on. That did not come
  back. What the same switch does show: while a D3D8 process's
  CreateSurfaceEx calls each stay 2 s inside the HAL, it holds
  DirectDrawCSect nearly all the time, and other DirectDraw processes wait
  for it for minutes (kill children that announced no iteration in 30 s,
  a DirectDraw child that did not get in within 120 s, 2026-12-04), until
  the D3D8 process ends. The record of 2026-11-14, with a D3D8 process
  running beside the kills, fits that. What each death leaves in the HAL is in `hal32/design.md`
  section 1 ("The census"): the four SURFRECs of the texture whose
  creation it died in.
- **`wvsprintf` writes up to 1024 characters without a bound**: a
  280-character log line overflowed a 256-byte stack buffer and the guest
  CPU looped on a page fault in ring 0 with a constant CR2 (3DMark2001
  fill rate, 2026-11-07).
- **DLL loading** (docs/toolchain.md, 2026-11-01): a DLL with a TLS
  directory and 0 callbacks loads. Static TLS in a `LoadLibrary`'d DLL does
  not work before Vista (Microsoft's documentation). A DLL with subsystem
  or OS version 5.0 fails `LoadLibrary` with `GetLastError` 31. Absent from
  Win98 SE's DLLs: `EncodePointer`/`DecodePointer`, `_aligned_malloc`,
  `_get_errno`, the `*_s` functions, C99 `vsnprintf` (only `_vsnprintf`),
  `strtoull`, `GetFileSizeEx`, `SetFilePointerEx`. Present:
  `InitializeCriticalSectionAndSpinCount`.
- **SSE state is per thread**: Win98 SE saves XMM and MXCSR per thread
  (`tools/win98/xmmtest`: 4 threads x 4000 switches, no change, VM with
  `-cpu pentium3,+sse2`, 2026-11-09). Ring-0 code gets no such save.

## 11. GDI, USER and the DIB engine

- **The DIB engine widens a 16-bpp channel by a step rule**: a 5-bit value
  v reads as (v << 3) + 8 (green, 6 bits: (v << 2) + 4) from v = 1 on, 0 as
  0, the top as ff. A `SetPixel` writes symmetrically one step lower. GDI's
  reads leave DirectDraw's words unchanged, and pure colours agree both
  ways (`ddtest gdi16`, `ddtest desktop` at 16 bpp, 2026-11-10). So
  `GetPixel` returns 0x18 as 0x20 and 0x30 as 0x38 (2026-11-06).
- **Brushes as the DIB engine realises them** (gdibench check, 0 pixels
  off at 8/16/32 bpp, 2026-11-02): the brush origin is already applied and
  rows run top-down. The `dp*BrushMono` rows are 4 bytes, most significant bit
  leftmost. For a brush from a 1-bpp bitmap, 0 bits take the DC's text
  colour and 1 bits the background colour. The `dp*BrushBits` colour cells are
  in the screen's format. `dp*BrushBpp` is a format code: 32 and 8 in
  those modes, **20 in the 5-6-5 16-bpp mode** (flags then 0x81:
  COLORSOLID plus a bit 0x80 the DDK does not name).
- **What an ordinary session draws** (boot, Explorer, menus, Notepad,
  Alt+Tab, the mouse moving, with `gdibench stats`, 2026-11-02): to the GPU
  2357 fills and 4 copies. Left to the DIB engine 3542 small fills, 1021
  BitBlts between memory bitmaps, 358 memory->screen (271 at screen depth,
  87 from 1 bpp), 1653 ExtTextOut calls. Menus 12 saves and 12 restores.
  **Screen->memory 0**. Earlier, while only solid fills and screen copies
  went to the GPU (boot, Start menu, Explorer, Notepad, counted over the
  GPU's first 512 operations, 2026-11-02), the BitBlts left to the DIB
  engine were: destination not the screen 813, memory->screen SRCCOPY 162,
  other ROPs 151 (0x5A PATINVERT 110, 0x88 16, 0xBB 13, 0x66 8, 0xB8 4),
  patterned brushes 8. Also left to it: 150 ExtTextOut calls on the screen.
- **The software cursor**: the DIB engine draws the cursor back into the
  framebuffer at EndAccess, so every GPU operation that overlaps it has to
  be bracketed with `DIB_BeginAccess`/`EndAccess` (`drv16/accel.c`).
  A NULL shape to the DIB engine makes it draw no cursor (the DRV's
  hardware cursor path, `drv16/hwcur.c`).
- **USER calls `MoveCursor`, `SetCursor` and `CheckCursor` at interrupt
  time** (mouse and timer interrupts), on top of whatever 16-bit or 386
  code was running. Nothing saves the upper halves of EAX..EDI. A helper
  that used EAX/EDX hung Windows at random after a full-screen DOS box
  (2026-11-02). Interrupt-time code must change no 32-bit register state
  and must not call the VxD.
- **A 16-bit driver's DGROUP moves in linear memory after DriverInit**
  (the VM and the test PC, 2026-11-15): nv50.drv's selector stays, its
  base does not (VM: `90969640` before, `909ac480` from the first Enable
  on. The test PC: `9077c640`, then `907bf480`, also at the first
  Enable), although the linker marks the data segment `preload fixed`.
  A linear address of anything in DGROUP (what LOG_WRITE and CURSOR_SET
  take) is computed from `GetSelectorBase` when it is used, never kept:
  a log buffer address kept from DriverInit sends every later line to
  the ring as the bytes of other code. `drv16/dbgprint.c` notes a move
  in the ring.
- **SaveScreenBitmap** (DDI ordinal 92, GDIINFO `RC_SAVEBITMAP`): USER calls
  it for menus, the Run dialog and other `CS_SAVEBITS` windows: save (0)
  when the window appears, restore (1) with the same rectangle when it
  goes, discard (2) when the area underneath changed. A second save while
  the first is held may be refused. USER then saves the area its own way,
  correctly (the Start menu's Programs submenu, 2026-11-02).
- **Gamma ramps all end in the display driver's DDIGammaRamp** (export
  ordinal 32, `DDIGammaRamp(lpDev, fGetSet, lpRamp)`, fGetSet nonzero =
  set, the ramp WORD[3][256] red, green, blue), offered when GDIINFO
  `dpCaps1` has `C1_GAMMA_RAMP` (0x0020): GDI `SetDeviceGammaRamp`,
  `IDirectDrawGammaControl` at 8, 16 and 32 bpp, and
  `IDirect3DDevice8::SetGammaRamp` at 32 and 16 bpp (full screen only.
  On Win9x d3d8.dll sits on DirectDraw's internals and takes DirectDraw's
  path) (gammatest, 0 failures, 0 skips, with the caps set, 2026-11-10). The Win9x DDI has no HAL
  callback for the primary's ramp (DdControlColor is brightness and
  contrast). DirectDraw keeps the application's ramp and the original in
  the primary's `DDRAWI_DDRAWSURFACE_MORE` (`lpGammaRamp`,
  `lpOriginalGammaRamp`, `DDRAWISURF_SETGAMMA` in Wine's ddrawi.h) and
  puts the identity back itself when the primary is released (observed
  2026-11-10). Win98's GDI passes ramps far from the identity through
  (Windows 2000 and later refuse such ramps): gammatest's "half" (the
  brightest of 16 grey bands at 135,135,135, the darkest 8,8,8) and
  "channels" (R full, G half, B none: 255,126,0) arrived alike through
  GDI, DirectDraw and D3D8, at 8, 16 and 32 bpp (the capture device,
  2026-11-10). Not known: whether the runtimes need
  `DDCAPS2_PRIMARYGAMMA` / `D3DCAPS2_FULLSCREENGAMMA` from the driver
  (questions-settled.md 25).
- **What the runtimes send around a mode change, a Reset and a
  release** with an application's ramp set (`gammatest ddmode`,
  `d3dreset`, `d3drelease` and `crash` in the reference VM, 2026-12-04,
  each request's process named by the VxD as section 10 says, the VxD's
  and the programs' logs merged in arrival order on the host):
  - **DirectDraw's `SetDisplayMode`** sets the mode, then sends the
    identity (the primary's original ramp) itself before it returns,
    then frees the lost flip chain. It never sends the application's
    ramp again: a new primary's gamma control answers the identity, and
    the application sets its ramp on it again.
  - **Direct3D 8's `Reset`** sends the identity (its old primary
    released) and then the application's ramp again, which d3d8 keeps:
    the ramp is on after every Reset. At the same size no mode is set.
    To another size the mode set comes first, while the old buffers
    still exist, and both ramps follow once they are freed, before the
    new ones are made.
  - **Direct3D 8's device `Release`** sends the identity, with the
    process alive: before its buffers go when no mode change is needed
    (a device at the desktop's own mode), after the desktop's mode set
    otherwise.
  - **DDHELP**, cleaning up after a Direct3D 8 program killed with its
    ramp set, sends the identity from its own process 60 ms after the
    kill, before it sets the desktop's mode again, also with the VxD's
    own reset at a death switched off (`GammaDeathReset` 0).
- **The framebuffer selector must come from DPMI**: a selector made by
  KERNEL's `AllocSelector(0)` + `SetSelectorLimit` with a limit above 1 MB
  made the DIB engine raise exception 0D at its first drawing. DPMI
  0000h/0007h/0008h selectors work (2026-11-01).
- **DPMI 0501h memory lands in the shared arena**, so one allocation gives
  a 16:16 address for DDRAW16 and the DRV and a flat one for the HAL
  (`hal32/nv50dd.h`, the shared block, 2026-11-02).
- **A console tool's window repaints over screen drawing when it closes**.
  Run screen tests with `start /m` (2026-11-01).

## 12. Display Properties, the registry and the display class

- **Where Display Properties loads a tab from** (`tools/win98/tabprobe`,
  three CLSIDs registered at once, Display Properties opened with
  `control desk.cpl`, hosted by RUNDLL32.EXE, 2026-11-08):

  | Registration | Loads | Initialize gets |
  | --- | --- | --- |
  | A: `HKLM\System\CurrentControlSet\Services\Class\Display\NNNN\shellex\PropertySheetHandlers` (the adapter's class key) | on Settings > Advanced, in the adapter's sheet ("NVIDIA GeForce GTS 250 (W98NV50) Properties", the INF's DeviceDesc), last | `hkeyProgID` = HKLM (not the class key) and a data object with "Display Device" (`\\.\Display1`, UTF-16), "Display Name" (the DriverDesc), "Monitor Device" |
  | B: `HKLM\Software\Microsoft\Windows\CurrentVersion\Controls Folder\Display\shellex\PropertySheetHandlers` | when Display Properties opens, on the **main** sheet next to Web/Settings (Microsoft's "PlusPack CPL Extension" and "DeskHtmlExt" live there) | `hkeyProgID` = HKLM, `pdtobj` NULL |
  | C: `...\Controls Folder\Device\shellex\PropertySheetHandlers` ("ICM Monitor Management" lives there) | on Settings > Advanced, before A | as A |

  The Advanced sheet's order: General, Adapter, Monitor, Performance, Color
  Management, then C, then A. A page 256 DLU wide fills the sheet's width
  like the General page (2026-11-10). The DLL unloads cleanly (objects 0,
  pages 0 at PROCESS_DETACH).
- **One handler can add several pages.** `AddPages` calls the sheet's
  callback once a page, and three calls succeed. With Windows' five tabs
  that makes two rows, and the row of the chosen tab comes to the front.
  With pages of 256x218 DLU the sheet is 410x466 pixels at small fonts,
  the page 384x354, and OK's lower edge is 456 below the sheet's top: on
  the screen at 640x480. At large fonts (120 dpi) they are 542x568 and
  512x436, and OK's lower edge is at 557: on the screen at 800x600, not
  at 640x480 (the reference VM, 2026-12-27).
- **A page that answers `PSNRET_INVALID` to `PSN_APPLY`** keeps the sheet
  open, and the sheet turns to it. The pages after it get no `PSN_APPLY`
  and stay changed until the next OK, which reaches them (the same run).
- **Win98 SE's regedit removes keys** with `regedit /s` of a REGEDIT4 file
  with `[-key]` lines (2026-11-08).
- **The display class key**: `Enum\PCI\VEN_10DE&DEV_0615...\Driver` names
  `Class\Display\NNNN` (0002 in the VM). Its `DEFAULT\drv` and
  `DEFAULT\minivdd` are the 16-bit driver and the mini-VDD the VDD loads
  (`HKR,DEFAULT,minivdd,,nv50core.vxd` in the INF). `Config\0001\Display\
  Settings` holds the current `BitsPerPixel` and `Resolution`
  (docs/environment.md 5.16).
- **Display Properties offers the resolutions in the class key's `MODES`**:
  1920x1080 and 1920x1200 desktops became choosable after their `MODES`
  keys were added with regedit (the installed INF predated them,
  2026-11-08). The VxD writes the primary's refresh rates into `MODES`
  after a successful MODE_LIST (`vxd/registry.c`). Display Properties'
  Adapter tab shows its "Refresh rate" box from them: with a digital
  monitor on DVI-D (EDID range 59-61 Hz) it offers "Adapter default", "Optimal" and
  "60 Hz". With an analog screen without EDID (one rate, `@="60"`) the box
  is not there (VM, 2026-11-15). The DRV takes the
  refresh Windows asks for from DISPLAYINFO (85 Hz asked on a screen whose
  EDID stops at 75: set at 75, 2026-11-09).
- **16 colours means vga.drv**: the INF's `MODES\4\640,480` entry names
  `drv=vga.drv`, and in 16 colours Windows runs vga.drv, not the installed
  driver. SYSTEM.INI's `display.drv=pnpdrvr.drv` is the normal PnP stub.
  While vga.drv runs, Display Properties offers only 16, 256 and High
  Color, and under nv50.drv True Color too (2026-11-06). Display Properties
  lists colour depths through the active driver, so a display driver
  KERNEL refused (below, BOOTLOG.TXT) looks like one that offers few
  depths: Windows boots into VGA, and choosing 16 bit reports "There is
  a problem with your display settings. The adapter type is incorrect,
  or the current settings do not work with your hardware." (vmdisp9x's
  vesamini, 2026-11-01).
- **A failed display start** (`StartTest` 1, 2 and 3 and a native set
  that fails at the start with a 1920x1080 desktop the VBIOS does not
  list, `docs/testing.md` 2.3, each once in the reference VM, the
  registry and the INI files taken around every boot with
  `tools/vm/regsnap.sh`, 2026-12-03): whether DriverInit returns 0
  (BOOTLOG.TXT: `LoadFail = nv50.drv Failure code is 0000`, then
  `LoadFail = DISPLAY.drv Failure code is 0002`) or Enable fails (nv50.drv
  and DISPLAY.drv load, GDI calls Enable once and not again), Windows
  loads vga.drv in the same boot at 640x480 with 16 colours and, before
  the shell starts, shows "There is a problem with your display
  settings. The adapter type is incorrect, or the current settings do
  not work with your hardware." with an OK button. A DriverInit failure
  and an Enable failure behave alike. So does a card the core refuses
  at the open (`RefuseCardTest` 2, 2026-12-14). Windows itself writes
  nothing: `Config\0001\Display\Settings` keeps its BitsPerPixel and
  Resolution, SYSTEM.INI keeps `[boot] *DisplayFallback=0`, and the
  next boot loads nv50.drv again.
- **What switches Windows to vga.drv for good is the answer to that
  message** (StartTest 2, answered through rcagent's keys, the reference
  VM, 2026-12-03): OK opens Display Properties with only its Settings
  page, at 16 colours and 640x480. OK there asks "At this time, display
  properties settings are limited to trouble shooting changes only. The
  next time you restart your system the display will be set to
  640x480x16 color mode, custom refresh rates will be removed, and any
  secondary displays will be disabled. [...] Are you sure you want to
  continue?" (Yes the default). Yes writes `Config\0001\Display\Settings`
  `BitsPerPixel` "4", `Resolution` "640,480" and `AttachToDesktop` "0"
  (and `RefreshRate` "0" in another display class key's `DEFAULT`), then
  offers a restart. From then on every boot runs vga.drv, since the INF's
  `MODES\4\640,480` entry names it, whatever caused the failure, until
  something writes the settings back: nv50core.vxd does once after a
  failed start of nv50.drv (`vxd/design.md` 6). By hand: High Color in
  Display Properties and a restart, or
  `install/nv50mode.reg` (BitsPerPixel 32 at 640x480) and a restart
  (INSTALL.md §8). Safe mode always uses the plain VGA driver.
- **nv50core.vxd loads while vga.drv runs** (the boot after that switch,
  the reference VM, 2026-12-03): the VDD loads it from the class key's
  `DEFAULT\minivdd` as at every boot, it logs (COM1, its ring) and
  registers its mini-VDD functions, and sees vga.drv's INT 10h mode 12h
  sets (`PRE_INT_10_MODE_SET`). nv50.drv does not load.
- **Mode change confirmation**: a live mode change shows "keep this
  setting?", confirmed with "y" within 15 s. Answered with Y through QEMU's
  `sendkey` it reverted twice, and "restart with the new settings" kept it
  (2026-11-06).
- **First boot on the card**: Windows boots on the card's VGA BIOS with
  the 16-colour VGA driver, finds the GTS 250 as "Standard PCI Graphics
  Adapter (VGA)" (MSDISP.INF, 640x480x4). VBEMP, though QuickInstall ships
  it, is not in the driver database and installs through Have Disk. With
  VBEMP Windows offers 2, 16, 256, 16-bit and 32-bit colour (no 24-bit,
  matching the VBE list) (2026-11-01).
- **Installing from the INF**: matched by PCI id, no "closer match"
  question (2026-11-01). Windows keeps a copy of the INF as
  `C:\WINDOWS\INF\OTHER\W98NV50NV50.INF`, the provider's name and the
  INF's ([testing.md](../testing.md) 3.4).
- **An INF in a subfolder** finds its files one folder up when
  `[SourceDisksFiles]` names the subdirectory `..` (`nv50.drv=1,..`):
  Have Disk at `C:\W98NV50\TRY` installs `NV50TRY.INF` with the five
  files of `C:\W98NV50`, without asking for a disk, and Windows keeps
  the INF as `INF\OTHER\W98NV50NV50TRY.INF` (the reference VM,
  2026-12-14).
- **The monitor's name** comes from the EDID read through the VBIOS
  (VBE/DDC): "<the EDID's model name> on <the INF's DeviceDesc>", e.g.
  "EV2436W on NVIDIA GeForce GTS 250 (...)" for the analog monitor, the
  INF's name in the brackets (2026-11-01).
- **Live mode switches** go through the DRV's ReEnable without a restart
  (`ChangeDisplaySettings`, gdibench matrix through 15 modes, 2026-11-02).
- **A live switch the driver cannot set**: when Enable fails inside
  ReEnable, GDI calls Enable once more for the same mode, then ReEnable
  with the mode before, which the driver sets again.
  `ChangeDisplaySettings` answers `DISP_CHANGE_FAILED` (-1) and the
  desktop stays at its old mode (nv50.drv on the VBE path, the VBIOS
  refusing 1024x768x32 after 800x600x32 with 014F twice, `NVSET mode`,
  the reference VM, 2026-12-03).

## 13. VMM, VxDs and the DOS box

- **"Restart in MS-DOS mode" leaves CR0.TS set.** At the DOS prompt
  after Start > Shut Down > "Restart in MS-DOS mode" CR0 reads
  `0000001a` (TS, MP, ET) with Windows on nv50.drv and on vga.drv
  alike. The first x87 instruction in real mode then raises #NM, the
  BIOS's INT 7 is a bare IRET, and the instruction traps again for
  ever. DOS/32A's FPU probe (`fninit`) at the start of every program
  bound with it hangs that way, before the program's own code runs
  (NV50INFO, QEMU's monitor `info registers`, the reference VM,
  2026-12-15). On a PC it is not observed.
- **Control messages seen**: a dynamic load gets `Sys_Dynamic_Device_Init`
  0x1B, then `W32_DeviceIoControl` 0x23 per request, and
  `Sys_Dynamic_Device_Exit` 0x1C on unload. A boot load as the display's
  mini-VDD gets 0x1B, 0x22, 0x02, 0x03, ..., also 0x0F, 0x1D, 0x1E, 0x20, 0x21,
  0x33 (Set_Device_Focus, Create_Thread, Thread_Init,
  Thread_Not_Executeable, Destroy_Thread, Create_Process). At shutdown,
  after the DRV's Disable, it gets `System_Exit` 0x05 and `System_Exit2` 0x25
  (2026-11-01).
- **Dynamic loading**: `CreateFile("\\.\D:\NV\NV50CORE.VXD", 0, 0, NULL,
  OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL)` loads a VxD from that
  path and closing the handle unloads it, and `_MapPhysToLinear` hands back
  the same linear addresses on every load (BAR0 e55c0000, BAR1 8312a000,
  BAR3 e6600000 in the VM), so reloading leaks no address space. The
  load arrives as Sys_Dynamic_Device_Init, the unload as
  Sys_Dynamic_Device_Exit. The DDB need not be the first thing in the
  file (ours at 0002:797c, vesamini.vxd's at 0002:0e4c,
  docs/toolchain.md, 2026-11-01).
- **The PM API**: a Win16 program gets a VxD's entry from INT 2Fh AX=1684h
  BX=device id (003b:03e2 for 0x4E35) and passes 16:16 pointers, which
  `_SelectorMapFlat` translates (pm16test, 2026-11-01).
  **`_GetDescriptor` and `_SelectorMapFlat` disagree for DGROUP below
  1 MB**: `_GetDescriptor(00c7)` gave 0000f301:cbd01fff, base 0001cbd0,
  where `_SelectorMapFlat` gave c281cbd0: the VMM reaches such memory
  through the system VM's high-linear alias (`CB_High_Linear` c2800000),
  and base + CB_High_Linear is the same memory (2026-11-10).
- **VPICD accepts a display IRQ**: `VPICD_Virtualize_IRQ`, shareable, on
  the card's INTx (IRQ 11 in the VM) succeeds (vmdisp9x had given up on it,
  believing VDD owns every PCI display IRQ). A provoked PGRAPH trap is
  serviced in 9.8 ms, most of it the serial log (2026-11-02).
- **MTRR.VXD** (VxD 004Ah) answers `MTRRSetPhysicalCacheTypeRange`
  (FRAMEBUFFERCACHED) with `STATUS_NOT_SUPPORTED` c00000bb in the VM
  (2026-11-02). MTRR.VXD is written for Intel P6 CPUs. On the test PC it
  refuses the VBE framebuffer's range too (2026-11-19,
  `docs/hw/display.md`). Win98 never sets bit 7 (PAT) in its PTEs. The
  PAT MSR read 0007010600070106 (entry 1 already WC) (2026-11-02).
- **VMM's registry services work from a VxD at DEVICE_INIT**
  (`_RegOpenKey`, `_RegQueryValueEx`, `_RegCreateKey`, `_RegSetValueEx`,
  `_RegFlushKey`): the settings the VxD wrote were read back at each of 12
  boots, after the Start menu's shutdown and after a remote poweroff alike
  (2026-11-13).
- **`VMM_GetDDBList`** returns VMM's DDB first. The chain had 86 devices,
  VKD 2.10 with 25 services and VMOUSE 9.0 with 12 (rcinput.vxd, 2026-11-13).
  `Out_Debug_String` does nothing in the retail VMM.
- **The mini-VDD** (2026-11-19, the VM, Windows 98 SE's VDD 4.00,
  `vxd/minivdd.c`, `vxd/design.md`). The VDD loads the VxD
  the display's key names as `minivdd` with `Sys_Dynamic_Device_Init`
  (the VxD's own log says "dynamic") and that VxD later gets
  `Init_Complete` like a boot device. `VDD_Get_Mini_Dispatch_Table` (VDD
  service 0Eh) returns EDI = a table of 62 dwords at 0xC007FAE8, all 0
  until the mini-VDD fills in entry points. The VDD calls a non-zero
  entry with EBX = the VM and EBP = its client registers and reads the
  carry flag of some. `VDD_Get_VM_Info` (10h) returns EDI = the VM that
  owns the CRTC (the system VM on the desktop and with windowed DOS
  boxes, the DOS VM while it is full screen). With nothing registered
  the windowed and full-screen boxes work too (2026-11-14). The calls,
  as they arrive:
  - **To full screen** (Alt+Enter in a windowed prompt, or a windowed
    program setting a graphics mode): RESTORE_REGISTERS (9) and
    SAVE_REGISTERS (8) for the system VM, **PRE_HIRES_TO_VGA** (4) with
    EBX = the DOS VM and the display engine still the driver's, the
    VBIOS's mode set in that VM, **POST_HIRES_TO_VGA** (5) 172 ms later,
    nv50.drv's `SwitchToBgnd` about 30 ms after that, then ENABLE_TRAPS
    (13) and RESTORE_REGISTERS for the DOS VM.
  - **Back**: SAVE_REGISTERS (DOS VM), **PRE_VGA_TO_HIRES** (6, system
    VM), PRE_CRTC_MODE_CHANGE (28), nv50.drv's `RestoreDesktopMode`,
    **POST_VGA_TO_HIRES** (7), RESTORE_REGISTERS.
  - **A windowed prompt** opening, or a mode set in it: ENABLE_TRAPS,
    PRE_INT_10_MODE_SET (48, EAX = the mode, twice a set), no
    PRE_HIRES_TO_VGA. PRE_HIRES_TO_VGA was never seen without a switch
    of the display following.
  - **Every VBE call of any VM** (the system VM's too) ends in
    VESA_CALL_POST_PROCESSING (47): EDX's low word the function
    (`4f02`), its high word the mode of a 4F02h as the program gave it
    (`4103`, `c103`), the client's AX the VBIOS's answer. It comes twice
    for one 4F02h of a DOS program (VM).
  - **Before the VBIOS runs a VBE call** the VDD calls VESA_SUPPORT (41,
    EAX's low word the function, the client's registers as the program
    set them).
  - **A full-screen VBE program sent to the background** (Alt+Tab,
    Alt+Enter or Ctrl+Esc, the same calls in the same order): the
    VM stops at once, CHECK_SCREEN_SWITCH_OK (43), the VDD's own 4F05h,
    4F01h and 4F07h, **PRE_HIRES_SAVE_RESTORE** (39), then the VDD saves
    the VM's video memory through the
    VBIOS's bank calls (27 s for 14 MB in the VM, where every VGA port
    access is an exit to QEMU), POST_HIRES_SAVE_RESTORE (40), then
    PRE_VGA_TO_HIRES and the desktop. No Set_Device_Focus or VM_Suspend
    comes before the save. **What a mini-VDD writes to the card in
    function 39 is in the save**: marks written there at four offsets
    from 384 KB to 3 MB are in the program's memory after its return
    (`VBEPACE` phase `a`). Function 39 comes before the restore as well.
    The program can also go on right after function 40, with no
    PRE_VGA_TO_HIRES and no restore (seen once, after Ctrl+Esc). **Back to it** (its taskbar
    button): nv50.drv's `SwitchToBgnd` comes *first* here, then
    ENABLE_TRAPS, PRE_HIRES_TO_VGA, the VDD's own 4F02h with bit 15 set
    (`c103`: keep the memory), the memory restored, POST_HIRES_SAVE_
    RESTORE, POST_HIRES_TO_VGA.
  - Control messages around a VM (EBX = the VM): 07 Create_VM, 08, 09
    its init, 0A VM_Terminate, 0D VM_Suspend, 0B VM_Not_Executeable, 0C
    Destroy_VM (the "2" forms 27, 2A, 28, 29 after each).
- **The VDD's CRTC ports** (read from the VDD's code in the VM's memory,
  0xC025DB08 and 0xC025DB1C in this installation, 2026-11-19). Its
  routines for 3D4h and 3D5h take byte accesses only, with EDI = the
  VDD's data of the VM and the flags as input: ZF set = a write, CF set
  = the VM has the hardware (the access goes to the port as well as into
  the VM's copy, index at +4Eh, registers 00h-18h from +0Ch). For a
  write to 3D5h it loads ECX with the index and, when table entry 17
  (VIRTUALIZE_CRTC_OUT) is not 0, calls it with AL = the data. Carry back
  means "done, nothing more". A read of 3D5h that the VDD answers from
  its copy (CF clear) goes to entry 16 (VIRTUALIZE_CRTC_IN) the same way,
  AL = the answer with carry. With CF set the read is the port's, no
  call. `VDD_Takeover_VGA_Port` (13h: EDX = the port, ECX = a handler,
  and it returns the VDD's routine in ECX) hands back these internal routines:
  a handler that jumps on to them must keep the flags and EDI and gets
  no word or string access to split. A first version that compared
  registers before the jump sent every windowed VM's writes down the
  read path: the VBIOS in a console program's VM looped at C000:53CD
  waiting for CRA8 to read 0. With the flags saved and restored around
  its own test the takeover works: a build that took port 3DAh this way
  (the VDD's routine at 0xC025DBB4. ZF set on entry is a write, which
  goes on to it untouched) ran windowed prompts, console programs and
  the gate programs unchanged (2026-11-19). The driver does not take
  3DAh (a game polls it 82000 times a second: `docs/hw/display.md`). For
  3D4h/3D5h it uses the table's entries 16 and 17.
- **A physical range is mapped once**: a DOS program's DPMI 0800h
  mapping of the VBE framebuffer (BAR3 + 16 MiB) uses the page-table
  entries of the VxD's own `_MapPhysToLinear` of BAR3: PAT bits set on
  the VxD's mapping changed the speed of the DOS program's writes (VM,
  `VBEPACE` phase `m`, 2026-11-19). `_MapPhysToLinear` keeps a list of
  the ranges it has mapped (first and last physical address, linear
  address) and looks there first. A range that lies inside a listed one
  gets the address in that mapping, and no page-table entry is read or
  written. Any other range, one that only overlaps too, gets a mapping
  with entries of its own (read from VMM's code in the VM's memory,
  0xC02317FB in this installation). The service takes a lock, so it is
  for contexts that may wait. A DOS program that maps the framebuffer
  twice and a part of it at an offset gets three addresses in the one
  mapping (`VBEPACE` phase `2`).
- **All VMs run on one page directory**: CR3 and the directory entries
  of the VxD's mappings are the same at `Init_Complete` and in a
  full-screen DOS VM. CR4 is 200h: no global pages (PGE), no virtual
  8086 extensions (VME) (VM).
- **The V86 interrupt chain sees every INT 10h of a DOS program**
  (`Hook_V86_Int_Chain`, VMM 0041h, installed at `Init_Complete`): one
  issued in real mode, one through DPMI 0300h and an `INT 10h`
  instruction in protected mode under DOS/32A, each before the VBIOS
  runs. The VDD's own calls in a VM pass it too.
- **`_PageAllocate` works while a DOS program is full screen**: 64 fixed
  pages in about 10 us, from a mini-VDD function in the VM's context and
  from a `Schedule_VM_Event` (VMM 000Fh) callback, which a time-out may
  schedule and which comes within microseconds (VM).
- **A global time-out is as fine as the interrupts that arrive.** VMM
  serves it when it handles the next event. In a full-screen DOS program
  that computes and touches no port a 1 ms time-out comes 2 to 5 ms late,
  and 5 to 10 ms late when the program has set the timer to 120 Hz: once
  a tick. A program that flips through INT 10h all the time brings most
  of them within 1 ms (`VBEPACE` phase `s`, VM, 2026-12-26).
- **`Get_VM_Exec_Time`** (VMM 0040h, EBX = the VM) returns the
  milliseconds the VM has run: it stands still while the VM is off the
  CPU (the driver's time-out for held CRTC bytes counts by it,
  2026-11-19).
- **A full-screen VM's CRTC ports are not trapped**: 4F07h's writes
  reach entry 17 only after `Enable_Local_Trapping` (VMM 0098h) on 3D4h
  and 3D5h for that VM. The VDD keeps its copy of the index from the
  trapped 3D4h writes. `Disable_Local_Trapping` (009Ah) puts it back.
  A trapped access costs about 0.5 us in the VM (a 3D4h write and 3D5h
  read pair 20.6 us untrapped, 21.6 us trapped: the rest is QEMU's
  handling of the port).
- **The VDD blank-fills 16 pages from 0xB8000 when the System VM gets
  the display back** from a full-screen DOS box: a routine in the VDD's
  code (at 0xC025CCB2 in this installation) takes a page number, turns
  it into an address in the VDD's linear mapping of the VGA window
  (`page << 12 - 0xA0000 + [0xC0080314]`) and stores `20 07` into the
  4 KiB byte by byte. Sampled through the QEMU monitor during the
  return (25,000 register samples in 9 s) it ran for the pages 0xB8 to
  0xC7 with EBX the System VM's handle, more than once. The pages
  0xC0-0xC7 are the first 32 KiB of the video ROM: write-protected on a
  PC, not in the VM (`docs/environment.md` 5.7, `romguard.py`). With the
  mini-VDD's functions registered the fill is the same (romguard's
  restores after every return, 2026-11-19): a DOS program that calls the
  VBIOS right after its own return to a window can still die at
  C000:FFFF in the VM (`VBEPACE` did in several of its runs).
- **Full-screen DOS box** (VBE path): the DRV gets `SwitchToBgnd`, the
  screen goes to text mode, and back comes `RestoreDesktopMode` and a
  repaint (2026-11-01). On the native display path the VBIOS takes the
  display about 0.75 s after Alt+Enter and the DRV's `SwitchToBgnd` comes
  about 3 s later. It does not wait for the driver (2026-11-08,
  `docs/hw/display.md`). The VxD releases the display in the mini-VDD's
  PRE_HIRES_TO_VGA, before the VBIOS's mode set (above), and
  `SwitchToBgnd`'s release finds it done (2026-11-19).
- **Ctrl+Alt+Del's text screen** ("System is busy waiting for the Close
  Program dialog") reaches the DRV as `SwitchToBgnd` (2026-11-09).
- **Shutdown with another driver**: with vmdisp9x's VESA driver
  (vesamini) active the guest never finishes shutting down (the DRV's `Disable` runs, the
  screen stays black, the VxD's System_Exit never logs, no power-off after
  4 minutes). With vga.drv, VBEMP or nv50.drv it powers off (2026-11-01).
- **BOOTLOG.TXT** names every VxD and 16-bit driver load and the failure
  code of a refused one: `LoadFail = vesamini.drv Failure code is 0000`
  for an NE module with a fixup into a missing segment, which KERNEL
  refuses before DriverInit (2026-11-01). MSDOS.SYS `BootMenu=1`,
  `BootMenuDefault=2`, `BootMenuDelay=2` logs every boot. `win /b` does not
  work from "Restart in MS-DOS mode" (Windows takes `/b` for a program).
- **AUTOEXEC.BAT runs before Windows loads its drivers**, so a line there
  can copy new driver files into `C:\WINDOWS\SYSTEM` while nothing holds
  them (`D:\DEVCOPY.BAT`, 2026-11-02), and `install/install.bat` does the same
  from the DOS prompt.
- **Port 0xE9** works from ring-3 16-bit code in the System VM and from DOS
  boxes (`tools/win98/e9test`, DEBUG.EXE `o e9 41`, 2026-11-01). Under QEMU
  the debugcon device reads back 0xE9 ("port 0xE9 reads e9", 2026-11-10):
  the device answers reads with its `readback` property, 0xE9 by
  default (QEMU's hw/char/debugcon.c, from memory of the source). On a
  PC nothing decodes the port: it does not read back 0xE9 there (the
  test PC, 2026-11-15: the VxD's automatic `LogTo` chose the ring).
- **COM1**: a VxD writing COM1's ports directly works with Windows' COM1
  enabled or disabled in Device Manager. Disabling it keeps Windows'
  serial driver off the port (2026-11-01). An enabled UART makes each
  character wait about 87 us with interrupts off.
- **Windows caches the directory of a fixed disk**: files added to the
  transfer disk from the host are not seen until the next boot, while a CD
  image changed through the QEMU monitor is seen at once (2026-11-02,
  2026-11-07).

## 14. Input: USER, DirectInput and the virtual devices

- **`keybd_event`/`mouse_event` reach only window messages.** On Win9x
  DirectInput's keyboard and mouse read from the VxD layer (VKD and
  VMOUSE), not from USER: inputtest's DirectInput 5 keyboard and mouse saw
  nothing of `keybd_event`/`mouse_event` and everything of rcinput.vxd's
  keys (b, Up as E0 48) and mouse (dx 40, left button) (2026-11-13).
  Motorhead's menu ignores `keybd_event`'s Down and follows the VxD's
  (2026-11-13). QEMU's `sendkey` (at the emulated keyboard controller)
  reaches DirectInput too (2026-11-12).
- **VKD_Force_Keys** (VKD 000Dh, service 0007h, ESI = set-1 scan codes,
  ECX = count) types exactly (Notepad), and ECX comes back unchanged with
  carry clear (2026-11-13).
- **Ctrl+Alt+Del is VKD's**: forced through VKD it opens Close Program,
  through `keybd_event` it does not. While that dialog is up, Win98
  freezes ring 3 (the agent included), so it can only be closed from
  outside (2026-11-13).
- **VMOUSE packets** (`VMD_Post_Pointer_Message`, service 0003h, ESI = dx,
  EDI = dy in mickeys, AL = buttons, EDX = a MOUSE_INSTANCE. A zeroed
  64-byte block works): positive dy goes down. **Button bits as measured**:
  0x20 left, 0x10 right, 0x08 middle, 0x04 button 4. The Win95 DDK pages
  have right and middle swapped (inputtest, 2026-11-13).
  `VMD_Post_Absolute_Pointer_Message` (service 000Bh, 0..65535 on both
  axes) lands exactly on the pixel: 100,100, the four corners and 512,384
  at 1024x768 (KB Q139292's Win95 problem is not there).
- **Not every machine's mouse VxD is VMOUSE.** The VM's is VMOUSE
  (Get_Version 9.0, 12 services). The test PC's Windows 98 SE loads the
  plain VMD 3.0 with 3 services, so services 0003h and 000Bh do not
  exist there and a VxD cannot post mouse packets. VKD (3.0, 25
  services) is the same (`rcremote input status`, 2026-11-29).
- **VMOUSE may keep the MOUSE_INSTANCE pointer a VxD hands it** (not
  verified either way), so unloading a VxD that has posted mouse packets
  is not known to be safe (RCAGENT's docs/architecture.md "Limits").
- **Screenshots through GDI** (BitBlt from the screen DC) do not see an
  exclusive full-screen DirectDraw/Direct3D application's flips, the
  hardware cursor or overlays (RCAGENT's docs/architecture.md "Limits").
- **Focus**: Win98 refuses `SetForegroundWindow` to a process not in the
  foreground and flashes its taskbar button. A program started while a
  full-screen game runs can take the game's focus (regedit did,
  2026-11-13).
- **COMMAND.COM** has no `2>`, and its exit code is usually 0 whatever the
  program returned.
- **The Run dialog completes a typed command from its history**: send
  Delete before Enter when typing into it remotely (2026-11-09).

## 15. Time inside the guest

- **Idle, the guest's clocks agree**: QueryPerformanceCounter 3001 ms,
  timeGetTime and GetTickCount 3002 ms over the same interval, and the
  display's line counter wraps 60 times per QPC second (`ddtest rate`,
  2026-11-02).
- **Under load they run slow** (a VM property, not Windows'): the HAL's
  600-flip statistics lines arrived 10.04 s apart by the host's clock but
  measured 9.66 s inside the guest, **3.8 % slow**, during Donuts, whose
  own frame counter therefore showed 62 at 60 Hz. With flip completion
  timed to exactly the take point 2 % of Donuts' flips counted done early
  (61.2 a second by the host's clock at 59.96 Hz). Flip completion
  therefore keeps a frame of margin (2026-11-02).
- **GetTickCount's steps are too coarse for frame timing**: flips judged
  by it counted "done" inside the frame (78 a second at 60 Hz). QPC is the
  clock to use (2026-11-02).
- **The TSC** was calibrated at 3202 MHz against `Get_System_Time` over 50
  ms (2026-11-01).

## 15a. OpenGL: OPENGL32.DLL and the ICD

Measured with `glprobe` (`tools/win98/glprobe`), the same in the VM and
on the test PC (2026-11-15):

- **Windows 98 SE ships NT 4's OPENGL32.DLL**: version 4.0.1381.4,
  753808 bytes, dated 1999-04-24. It contains the ICD loader's strings:
  `Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers` (capital
  D) and the NT key as UTF-16, the 18 `Drv*` entry names including
  `DrvValidateVersion` and `DrvSetCallbackProcs`, `MCD32.DLL` and
  `DCIMAN32.dll`. No `OpenGLDrivers` key exists on a system without an
  ICD.
- **GDI32 4.10.0.2225 forwards pixel formats to OPENGL32 by name**: it
  holds "OPENGL32" and `wglChoosePixelFormat`, `wglDescribePixelFormat`,
  `wglGetPixelFormat`, `wglSetPixelFormat`, `wglSwapBuffers`. A
  `DescribePixelFormat` before anything loaded OPENGL32 answers 0
  (error 126), after `LoadLibrary("OPENGL32")` the formats.
- **Without an ICD OpenGL is Microsoft's software one**: 24 generic
  formats (8 of them `SUPPORT_OPENGL` with `DRAW_TO_WINDOW`), a game's
  request (32-bit colour, depth 24, stencil 8, double-buffered) and
  Quake 2's (24, 32, 0) both get index 3 (generic, depth 32,
  `SWAP_COPY`). Its `GL_RENDERER` is "GDI Generic", version 1.1.0, extensions
  `GL_WIN_swap_hint GL_EXT_bgra GL_EXT_paletted_texture`. No
  `wglSwapIntervalEXT`, no multitexture, no compiled vertex arrays.
- **`GetRandomRgn(hdc, rgn, SYSRGN)` works and is DC-relative**: a
  window's visible region comes back in the DC's coordinates (NT: the
  screen's): a client at 104,123 with its right half covered gives
  0,0-156,213. Costs: GetClientRect + ClientToScreen 45 ns,
  GetRandomRgn + GetRegionData 109 ns, one GET_INFO ioctl 595 ns (the
  test PC).

### How OPENGL32.DLL finds and loads an ICD

Read from the DLL's code (a disassembly of the VM's copy, image base
0x78A80000. The loader is the function at 0x78AB021C, its helper at
0x78AB0086) and seen with nv50gl.dll in the VM (2026-11-15):

1. `ExtEscape(hdc, QUERYESCSUPPORT, 4, &0x1101, 0, NULL)` must answer
   above 0. **GDI passes it to the display driver's `Control`**: with
   nv50.drv answering 1, `ExtEscape` returns 1. (A display driver's -1
   for a code it does not know comes back from `ExtEscape` as -1 with
   error 87, and nv50.drv answers so for 0x1100 `OPENGL_CMD` and 0x1102
   `WNDOBJ_SETUP`, which it does not serve and the ICD path does not
   ask for.)
2. `ExtEscape(hdc, OPENGL_GETINFO 0x1101, 4, &zero, 0x214, buf)` must
   answer above 0. The 532-byte buffer is read as `long version`,
   `long driver_version`, then the driver's name **in single bytes on
   Windows 9x** (the DLL tests the platform it runs on: UTF-16 and the
   `Windows NT` key on NT). nv50.drv answers `{2, 1, "NV50GL"}`
   (`drv16/control.c`).
3. `RegOpenKeyExA(HKLM, "Software\Microsoft\Windows\CurrentVersion\
   OpenGLDrivers")`, `RegQueryValueExA` of the value named like the
   driver: a `REG_SZ` holding the DLL's file name (`NV50GL` =
   `nv50gl.dll`, written by `drv16/nv50.inf`). Registry key names do
   not distinguish case, so vmdisp9x's `OpenGLdrivers` spelling names
   the same key.
4. A DLL of that name already in its list is reused, else
   `LoadLibraryA`, then `GetProcAddress` for `DrvValidateVersion`,
   `DrvSetCallbackProcs` and sixteen more, in this order (the order of
   its internal table): `DrvCreateContext`, `DrvDeleteContext`,
   `DrvSetContext`, `DrvReleaseContext`, `DrvCopyContext`,
   `DrvCreateLayerContext`, `DrvShareLists`, `DrvGetProcAddress`,
   `DrvDescribeLayerPlane`, `DrvSetLayerPaletteEntries`,
   `DrvGetLayerPaletteEntries`, `DrvRealizeLayerPalette`,
   `DrvSwapLayerBuffers`, `DrvDescribePixelFormat`, `DrvSetPixelFormat`,
   `DrvSwapBuffers`. **Required**, or the DLL is unloaded again:
   `DrvCreateContext` or `DrvCreateLayerContext`, `DrvDeleteContext`,
   `DrvSetContext`, `DrvReleaseContext`, `DrvDescribePixelFormat`,
   `DrvSetPixelFormat`, `DrvSwapBuffers`, `DrvValidateVersion`. The
   escape's version must be 2 and `DrvValidateVersion(driver_version)`
   must answer non-zero. Then `DrvSetCallbackProcs(3, table)` if it is
   exported.
5. **The escape pair is sent again before every pixel-format call**
   (`DescribePixelFormat`, `ChoosePixelFormat`, `SetPixelFormat`) on a
   DC whose window has no ICD format yet: each enumeration step costs
   two calls into the 16-bit driver. The DLL itself is loaded once.
   With the escape answered and no registry value (or no DLL), the load
   fails quietly at every call and the generic formats serve the DC.

### The ICD's exports as OPENGL32.DLL calls them

From nv50gl.dll's own log (`gl32/icd.c` logs every export call with its
arguments, the thread and the Win16 lock, in `gltest`, 2026-11-15) and the
call sites in the DLL. All `__stdcall`:

| Export | Called as | When |
| --- | --- | --- |
| `BOOL DrvValidateVersion(ULONG)` | `(1)`: the escape's `driver_version` | once, at the load |
| `VOID DrvSetCallbackProcs(INT, PROC *)` | `(3, table)`: three functions of OPENGL32 (set and get the thread's current-context value, the driver's context of an `HGLRC`) | once, after it |
| `LONG DrvDescribePixelFormat(HDC, INT, ULONG, PIXELFORMATDESCRIPTOR *)` | `(dc, 1, 0, NULL)` for the count, `(dc, i, 40, pfd)` for a format. The answer is the number of formats | for every `DescribePixelFormat`, several times inside `ChoosePixelFormat` and `SetPixelFormat` |
| `BOOL DrvSetPixelFormat(HDC, LONG)` | `(dc, i)` | `SetPixelFormat` on one of the ICD's formats |
| `DHGLRC DrvCreateLayerContext(HDC, INT)` | `(dc, 0)` | **`wglCreateContext`, whenever the export exists**, `DrvCreateContext(HDC)` only without it |
| `PGLCLTPROCTABLE DrvSetContext(HDC, DHGLRC, PFN_SETPROCTABLE)` | `(dc, ctx, 0x78AB0544)`. The answer is `{ int 336; 336 entries }` in `GLDISPATCHTABLE` order, which the DLL installs for the calling thread | `wglMakeCurrent` |
| `BOOL DrvReleaseContext(DHGLRC)` | `(ctx)` | `wglMakeCurrent(NULL, NULL)` |
| `BOOL DrvDeleteContext(DHGLRC)` | `(ctx)` | `wglDeleteContext` |
| `BOOL DrvSwapBuffers(HDC)` | `(dc)` | GDI's `SwapBuffers` on a window with an ICD format |
| `PROC DrvGetProcAddress(LPCSTR)` | `(name)`, for GL 1.1 names too (`"glBegin"`) and for the core names of later versions (`"glTexImage3D"`), which OPENGL32.DLL does not export: a program reaches GL 1.2 and 1.3 entries only through it, and the ICD answers them while their version is reported (`gltest getproc`, 2026-11-22) | every `wglGetProcAddress` |
| `BOOL DrvShareLists(DHGLRC, DHGLRC)` | the two driver contexts | `wglShareLists` |
| `BOOL DrvCopyContext(DHGLRC, DHGLRC, UINT)` | the two driver contexts and the attribute mask | `wglCopyContext` (`gltest copy`, 2026-11-21) |
| `DrvDescribeLayerPlane` (5 arguments), `DrvSetLayerPaletteEntries` (5), `DrvGetLayerPaletteEntries` (5), `DrvRealizeLayerPalette` (3), `DrvSwapLayerBuffers` (2) | as Mesa's `gldrv.h` declares them | not seen called (no layer planes offered) |

The signatures and the 336-entry table are those of Mesa's `gldrv.h`
and ReactOS's `icd.h`, written for NT: nothing differs on Windows 98.
The table is used from its start to near its end (`glBegin` is entry 7,
`glClear` 203, `glReadPixels` 256, `glViewport` 305, `glPolygonOffset`
319 of 0..335): the four scene groups of `gltest` pass through them,
352 checks, each read back and compared.

- **Thread and locks**: every export arrives on the application's own
  thread (the one that called GDI or `wgl*`), **without the Win16
  lock** (`_ConfirmWin16Lock` 0 in every line: pixel formats, contexts,
  the swap). The ICD may block, wait for the GPU and call USER
  (`WindowFromDC`, `GetClientRect`, `ClientToScreen`) inside an export.
- **Pixel formats**: the ICD's formats are numbered first, the 24
  generic ones follow (36 with nv50gl.dll's twelve, at 32 and at 16
  bpp, and 27 with three). `SetPixelFormat` of each of the ICD's numbers
  reaches `DrvSetPixelFormat` with that number (`gltest pf`, `wgl:set`,
  2026-11-23). An ICD that answers 0 formats (nv50gl.dll
  with `GlOff` = 1, or on an 8-bpp desktop) is skipped: the list is the
  24 generic ones and a context is "GDI Generic".
- **`ChoosePixelFormat`** on a 32-bpp desktop picks format 1 (depth 24,
  stencil 8) for (colour 32, depth 24, stencil 8), for Quake 2's (24,
  32, 0), for (32, 24, 0) and for Unreal Tournament's (24, 32, 8),
  and format 3 (depth 16) for
  (16, 16, 0). A request without stencil does not prefer the format
  without stencil: format 2 is reached only by its number. The same
  picks at 16 bpp, also with the nine formats with samples after the
  three (2026-11-23).
- **`wglGetProcAddress` with no context current** returns NULL (last
  error 6) and never reaches the ICD. A program that wants
  `wglChoosePixelFormatARB` before it has its real window's format (the
  usual flow: a dummy window's context, the pointer, the context
  deleted, the choice on the real window) gets the pointer under a
  context and calls it after that context is gone. The ICD's WGL
  functions therefore use only static tables and the VxD
  (`gl32/wgl.c`, `gltest wgl:flow`, 2026-11-23).
- **The DLL is not unloaded** when the last context goes, nor before
  the process exits: `DLL_PROCESS_DETACH` arrives with the process's
  end only. A process killed with `TerminateProcess` gives no detach.
  The VxD's `Destroy_Process` reclaim returns its channel and buffers
  (`gltest crash`: 9 buffer objects and the channel back within 55 ms,
  53 ms in another run of 2026-11-15).
- **The VxD's linear addresses in an ordinary process**: the pushbuffer
  (0x82054000), the IB ring and the channel's control page (0xE3F65000)
  that `CHAN_CREATE` returns, and BAR1 addresses of `BO_ALLOC`, are
  writable from a private-arena process's ring 3 as they are for the
  shared-arena HAL: the first kick of a process's channel passes its
  fence.

### wglUseFontBitmaps and wglUseFontOutlines

Both live in OPENGL32.DLL and build display lists through the current
context's table, so on an ICD they are the ICD's lists. Counted with a
traced build that counts calls between `glPassThrough` markers placed
around each call (`gltest font`, the reference VM, 2026-11-21), for 96
glyphs from 32:

| Call | GL calls made |
| --- | --- |
| `wglUseFontBitmapsA` | `glNewList` 96, `glEndList` 96, `glBitmap` 96, `glPixelStorei` 4, `glGetIntegerv` 2, `glGetError` 3 (also with the System raster font) |
| `wglUseFontOutlinesA`, `WGL_FONT_POLYGONS` | `glNewList`/`glEndList` 96, `glBegin`/`glEnd` 1225, `glVertex2fv` 9157, `glNormal3f` 96, `glFrontFace` 96, `glTranslatef` 96, `glGetError` 97 |
| `wglUseFontOutlinesA`, `WGL_FONT_LINES` | `glBegin`/`glEnd` 136, `glVertex2fv` 6927 |
| `wglUseFontOutlinesA`, extrusion 0.2 | `glBegin`/`glEnd` 2830, `glVertex3f` 33494, `glNormal3fv` 6969, `glNormal3f` 288, `glFrontFace` 383 |

The bitmaps save and restore the unpack state through `glGetIntegerv`
and `glPixelStorei`. An ICD context and a context of the system's
software renderer ("GDI Generic") work side by side in one process.

### Windows, the swap and the display

Measured with `gltest swap`, `gldemo` and Quake 2 3.14 through
nv50gl.dll in the VM (2026-11-15 and 2026-11-16):

- **The visible region for a swap is `GetRandomRgn(hdc, rgn, SYSRGN)`
  on the DC the application swaps with**, read with `GetRegionData`, in
  the DC's coordinates, and `GetDCOrgEx` gives the point of the screen they
  are relative to. A `CS_OWNDC` window's DC, held since the window was
  made, answers the region as it is now: a window put above the GL
  window's middle gives four rectangles at the next swap, one above its
  right half gives one, a window dragged half off any edge of the screen
  gives the part on it, a minimised window an empty region (its client
  area is 0 x 0). No DCI, no DirectDraw clipper is needed. `gltest
  swap:covered`, `swap:move`, `swap:resize` read the screen back around
  and under the covering window. With the region query taken out the
  same cases fail (7 of 21).
- **A resize reaches the driver only through the window**: nothing calls
  the ICD when the client area changes. nv50gl.dll looks at
  `GetClientRect` after every swap and at `DrvSetContext`, so the frame
  in flight at a resize is drawn at the old size.
- **`wglGetProcAddress("wglSwapIntervalEXT")` reaches
  `DrvGetProcAddress`** with a context current, and the function it
  returns is called directly by the application (`BOOL (int)`,
  `__stdcall`). Quake 2 looks for `WGL_EXT_swap_control` in
  `GL_EXTENSIONS` and calls it with `gl_swapinterval`.
- **`SetDeviceGammaRamp` on a GL window's DC is the display driver's
  ramp**: GDI hands it to nv50.drv's `DDIGammaRamp` (the native path:
  `GAMMA_SET`, the VxD holds the same 768 words and the heads' LUT is
  on), `GetDeviceGammaRamp` on the desktop's or the window's DC reads it
  back. On the VBE path, where nv50.drv sets no `C1_GAMMA_RAMP`, both
  calls fail with error 50 and a game keeps its own brightness scaling.
  A mode set keeps the ramp while the program that set it holds video
  memory (the ICD's buffers), otherwise it puts the identity back and a
  game sets its ramp again after `ChangeDisplaySettings` (gldemo does,
  `core/disp/design.md` section 10).
- **`ChangeDisplaySettings` under a live GL window and context**: the
  window and its DC stay, `SwapBuffers` goes on reaching
  `DrvSwapBuffers`. After a change of size the swaps land in the new
  desktop (nv50.drv's report: `SCREEN_GET`'s generation moves by 3 a
  mode set), after a change of depth they still arrive and the ICD drops
  them until the depth is back.
- **Alt+Tab needs a second task and a real key**: with only the game
  and the shell there is nothing to switch to, and `keybd_event`'s
  Alt+Tab (rcagent's default input) does not switch. QEMU's `sendkey
  alt-tab` with Notepad open does. The game gets `WM_ACTIVATEAPP`
  0 and 1. Quake 2 3.14 minimises its full-screen window and leaves the
  mode as it is (no mode set at either Alt+Tab, 8207 swaps with nothing
  visible meanwhile), and gldemo restores the desktop's mode and sets its
  own again (three round trips each).
- **A full-screen DOS box does not stop the System VM's Win32 threads**:
  a GL program that keeps drawing swapped 5000 to 60000 times during
  each ten seconds of text screen (all dropped by the ICD). Around the
  switch itself it does not run: on the native path and on the VBE path
  the last copy before a switch was queued 0.5 to 1.3 s before the first
  swap after it, and that swap found nv50.drv's `SwitchToBgnd` report
  made (six switches, `gl: window ... screen generation` lines). On the
  VBE path the VBIOS's first register write of its text mode set came
  260 ms before the report and its last 96 ms before it, with the
  program's last copy 274 ms before that first write (register trace
  through QEMU's monitor beside the logs, one switch), and on the native
  path 0.41 s (one switch). USER and GDI calls of the swap waited up to
  373 ms at other moments (the Win16 lock). The mini-VDD's
  PRE_HIRES_TO_VGA reports the screen lost before the VBIOS's mode set
  on both paths (`screen: gen N: not Windows' (PRE_HIRES_TO_VGA)`, on the
  VBE path 0.2 s before nv50.drv's `SwitchToBgnd` report). On the native
  path a program drawing across the switch gets its copies back:
  `tools/vm/gl-dosbox.sh 1` ran gldemo through two returns (50057 and
  68289 frames dropped, 0 failures of 18 checks) and `gltest swap` after
  it had 0 failures of 167 checks (reference VM, 2026-12-03). On the VBE
  path (`NativeDisplay=0`) the return's 4F02h answers 014F and the
  desktop stays dark (`docs/hw/display.md` "Mode sets"), so nothing
  after the switch can pass there (three sessions, 2026-12-03).
- **An MS-DOS Prompt opens the way the last one was closed**: full
  screen at once when the last was closed full screen.
- **nv50gl.dll can be replaced while no process has it loaded**: a copy
  into `C:\WINDOWS\SYSTEM` between two runs of a test takes effect at
  the next `LoadLibrary` (`tools/vm/glrun.sh`).

## 16. Questions

The numbered questions about the runtime, settled or not pursued,
are in [questions-settled.md](questions-settled.md). Code and other
documents cite them by number.
