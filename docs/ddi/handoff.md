# The DirectDraw hand-off on Windows 98 SE

How DirectDraw finds and initialises a display driver's HAL, step by
step, as observed with nv50.drv (`drv16/dd.c`) and nv50hal.dll
(`hal32/nv50hal.c`) on the GTS 250 in the reference VM with the DirectX
9.0c runtime (4.09.0000.0904). It is the detailed companion of
[runtime.md](runtime.md) section 2, which summarises everything the
runtime does by topic; the Direct3D side of the same handshake is
[d3d-handshake.md](d3d-handshake.md). Evidence: the debugcon log (port
0xE9 lines of nv50.drv, nv50hal.dll and `tools/win98/ddtest`; not in the
repository), dates as given.

## Observed sequence

The first DirectDrawCreate after boot (ddtest, 2026-11-02):

1. `Control(QUERYESCSUPPORT, DCICOMMAND)`; nv50.drv answers `DD_HAL_VERSION`
   (0x100). (A `Control(8)` comes first: QUERYESCSUPPORT itself.)
2. `DCICOMMAND` `DDVERSIONINFO`, `dwParam1` = **0x930**; then a second
   `DDVERSIONINFO` with `dwParam1` = **0x902**. nv50.drv answers
   `dwHALVersion` = 0x902 (`DD_RUNTIME_VERSION`) both times.
3. `DDGET32BITDRIVERNAME` **before** `DDNEWCALLBACKFNS` (neither
   vmdisp9x's code nor ours depends on the order). Out: `NV50HAL.DLL`,
   `DriverInit`, the shared block's flat address.
4. ddraw loads NV50HAL.DLL and calls `DriverInit(context)` (stdcall, one
   DWORD) at once; it returns 1 (as vmhal9x's does; what ddraw does with
   the value is [questions-settled.md](questions-settled.md) 5).
5. `DDNEWCALLBACKFNS`: `dwParam1` = 0x24370000, a **16:16** pointer to
   DDHALDDRAWFNS (`dwSize` 16), whose `lpSetInfo` is 16:16 too
   (0x23B70070, in DDRAW16), not flat.
6. `DDCREATEDRIVEROBJECT`: nv50.drv writes the current mode into
   DDHALINFO (in the shared block) and calls `SetInfo(sel:off, FALSE)`,
   which returns TRUE; out: the HAL's module handle.
7. Two classic DCI requests follow (`dwVersion` 0x100, `dwCommand` 1 =
   DCICREATEPRIMARYSURFACE). nv50.drv declines them (Control returns 0);
   DirectDraw works without DCI.

With DDHALINFO carrying only a Lock callback (`DDHAL_SURFCB32_LOCK`, which
returns NOTHANDLED after waiting for the GDI channel), `dwCaps` =
DDCAPS_GDI and no heaps, the runtime reports for the driver: `dwCaps`
0x00000400 (DDCAPS_GDI), `dwCaps2` 0x00080000 (CANRENDERWINDOWED, added by
the runtime), `ddsCaps` 0x40200000 (STANDARDVGAMODE | MODEX, added by the
runtime), video memory 0. The primary locks at the BAR1 address nv50.drv
puts in `vmiData.fpPrimary` (0x80038000), pitch 4096 at 1024x768x32, and
pixels written there read back through GDI (121 of 121).

## Placement of the HAL DLL

DirectDraw does not load the HAL into the application's process: in
ddtest, after DirectDrawCreate and many HAL calls,
`GetModuleHandle("NV50HAL.DLL")` returns NULL (2026-11-02); the
callbacks are reached at their shared-arena addresses. DDHELP.EXE holds
the load, and only it (the HAL logging every attach, 2026-11-15;
runtime.md section 2). A test program that loads the DLL itself maps the
same shared instance. The HAL therefore opens its nv50core.vxd handle
lazily in whichever process calls (`hal32/vxd.c`). For the same reason
DLL_PROCESS_DETACH does not come when an application exits, and Win98
reuses process ids, so a table of handles keyed by process id goes
stale: the next DDEx sample got the previous one's closed handle
(ERROR_INVALID_HANDLE, 2026-11-02). The HAL marks each process that
opened a handle with a committed marker page in the process's private
arena, which the process does not pass on and which goes away with it,
checked with `VirtualQuery`. A local atom cannot serve as the mark:
`FindAtomA` thunks to 16-bit KERNEL and takes the Win16 lock (runtime.md
section 10).

nv50hal.dll is linked at 0xB0100000 with every section shared
(`tools/gen/w9xfix.py shared`); it loads there and DriverInit's writes to
the shared block are visible to nv50.drv. That is sufficient; whether a
private-arena base would fail is untried (questions-settled.md 6).

## Mode changes

A mode change through `IDirectDraw::SetDisplayMode` (and any other mode
change) brings **no new DDCREATEDRIVEROBJECT**: the runtime kept
describing the old mode (1024x768x32, pitch 4096) after nv50.drv had set
640x480x8 (`ddtest modes`, 2026-11-02). The driver has to tell it:
nv50.drv calls `SetInfo(DDHALINFO, reset = TRUE)` at the end of every
successful Enable (`dd_mode_changed`, as vmdisp9x's enable.c does), after
which the primary, the pitch and new surfaces are right at
640x480x8/16/32 and back at 1024x768x32. After each such SetInfo the
runtime re-queries three GetDriverInfo GUIDs (D3DExtendedCaps,
KernelCaps, DDMoreSurfaceCaps) and the classic DCI command 1.

## GetDriverInfo queries

With `DDHALINFO_GETDRIVERINFOSET`, right after the first SetInfo, the 9x
runtime asks for, in this order (GUID: expected size; 2026-11-02),
everything declined except GUID_MiscellaneousCallbacks, which nv50hal
answers and does not log (its position in the order is therefore not
recorded): CLSID_DirectDraw d7b70ee0-4340 (40; not a DDI GUID,
presumably a probe for drivers that answer every GUID),
Miscellaneous2Callbacks (24), VideoPortCallbacks (72),
MotionCompCallbacks (48), ColorControlCallbacks (12), D3DCallbacks2
(28), D3DCallbacks3 (24), KernelCallbacks (16), ZPixelFormats (996),
D3DExtendedCaps (116), KernelCaps (12), DDMoreSurfaceCaps (16).
Declining all of them leaves a working DirectDraw object (no 3D). With
Direct3D answered, the order and the answers are in
[d3d-handshake.md](d3d-handshake.md).

## Driver-allocated surfaces

With no heaps in `vmiData` (`dwNumHeaps` 0), the 9x runtime accepts a
CreateSurface callback that sets `lpGbl->fpVidMem` (a BAR1 address of a
VRAM buffer object) and `lPitch` itself and returns HANDLED/DD_OK
(ddtest, 2026-11-02): Lock hands out `fpVidMem`, the surface reports
DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM (set by the HAL),
DestroySurface is called on Release, and GetAvailableVidMem takes its
numbers from GetAvailDriverMemory (GUID_MiscellaneousCallbacks).
DirectDraw's own emulation blits from such surfaces to the primary.

- Surfaces wider than the primary are refused by the runtime itself
  (DDERR_INVALIDPARAMS, the driver is not called) unless the driver sets
  `DDCAPS2_WIDESURFACES`; with it a 2048x2048x32 surface works at
  1024x768.
- `ddCaps.dwCaps2` as reported gains DDCAPS2_CANRENDERWINDOWED
  (0x00080000), set by the runtime.
- The emulation's Blt onto the primary goes through the driver's Lock
  callback (one Lock per blit and per read-back, logged by nv50hal), so
  the HAL's wait for the GDI channel's last fence orders CPU writes after
  GDI's queued GPU drawing. A program that checks a blit by reading the
  screen back must own the area: after a mode change Explorer repaints
  asynchronously, and a blit beside a 1x1 window was painted over (ddtest
  at 640x480x32); with the window covering the screen and its messages
  pumped, as a full-screen program does, every mode passes.
- With `DDCAPS_CANBLTSYSMEM` set, a system-to-video Blt the driver
  declines is not emulated: the application gets DDERR_UNSUPPORTED
  (3DMark2000, 2026-11-03; runtime.md section 2).

## Palettes

The 9x runtime sets the 8-bit primary's palette through DDRAW16 and the
display driver's SetPalette (DDI ordinal), for CreatePalette,
SetPalette and SetEntries alike: none of the HAL's palette callbacks
(DDHAL_CB32_CREATEPALETTE, DDHAL_SURFCB32_SETPALETTE,
DDHAL_PALCB32_SETENTRIES/DESTROYPALETTE) is called, with or without
DDCAPS_PALETTE in dwCaps and DDSCAPS_PALETTE in the surface caps (ddtest,
2026-11-02).

## Flip chains

Observed with nv50hal logging every Flip, GetFlipStatus,
FlipToGDISurface and DestroySurface (ddtest, 2026-11-02; EnvCube full
screen, 2026-11-03):

- `Flip` reaches the HAL with `dwFlags` 0 even when the application
  passed DDFLIP_WAIT: the runtime keeps the flag and calls Flip again
  for as long as the HAL answers DDERR_WASSTILLDRAWING (11 calls while a
  flip was pending in one case).
- After the HAL's Flip the runtime moves the memory along the chain
  (lpSurfCurr's `fpVidMem` becomes the target's, and so on), so a
  surface's memory changes under its GBL; nv50hal finds chain buffers
  by address (`hal32/surface.c`).
- **The surface handles move with the memory too**: with a two-buffer
  chain, Flip's target local kept its address and GBL while its
  `fpVidMem` and its `lpSurfMore->dwSurfaceHandle` alternated together
  (800d8000 with handle 2, 80038000 with handle 1; EnvCube). A handle
  names memory, not a surface local: DP2 SETRENDERTARGET(h) means the
  local that holds h now. nv50hal's handle table resolves a handle to its
  current holder (`hal32/d3d/context.c` `d3d_surface`).
- **CreateSurfaceEx comes for a chain's front only.** The back buffers
  (and mip levels, cube faces) are on the attach list, each with its own
  handle; the driver walks the list (cyclic for a flip chain).
- **FlipToGDISurface changes how the runtime flips.** With the callback
  registered, the first flip of every chain after the first one in a
  DirectDraw object (once a chain had been torn down, which calls
  `FlipToGDISurface(dwToGDI 1)`) came as `FlipToGDISurface(dwToGDI 0)`
  ("away from GDI's surface") instead of a Flip: the runtime moved its
  pointers, the HAL was never asked to show the new front, and the
  display stayed on GDI's screen. vmhal9x does not register the
  callback, and nv50hal does not either; the runtime then uses
  ordinary Flips to get back to GDI's surface.
- DestroySurface: when a chain is released, the runtime calls
  DestroySurface for a chain member whose caps no longer have
  DDSCAPS_FLIP, and not for every member; nv50hal frees the whole chain
  on the first one and answers DD_OK for members already gone.
