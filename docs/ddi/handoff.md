# The DirectDraw hand-off on Windows 98 SE

How DirectDraw finds and initialises a display driver's HAL, as observed
with nv50.drv (`drv16/dd.c`) and nv50hal.dll (`hal32/nv50hal.c`) on the
GTS 250 in the Win98 SE VM, DirectX 9.0c runtime (4.09.0000.0904).
Evidence: `~/win98/debugcon.log` of `tools/win98/ddtest` (port 0xE9 lines
of nv50.drv, nv50hal.dll and ddtest).

## Observed sequence (2026-11-02, first DirectDrawCreate after boot)

1. `Control(QUERYESCSUPPORT, DCICOMMAND)`; nv50.drv answers `DD_HAL_VERSION`
   (0x100). (A `Control(8)` comes first: QUERYESCSUPPORT itself.)
2. `DCICOMMAND` `DDVERSIONINFO`, `dwParam1` = **0x930**; then a second
   `DDVERSIONINFO` with `dwParam1` = **0x902**. nv50.drv answers
   `dwHALVersion` = 0x902 (`DD_RUNTIME_VERSION`) both times.
3. `DDGET32BITDRIVERNAME` **before** `DDNEWCALLBACKFNS` (vmdisp9x's code
   does not depend on the order; ours does not either). Out:
   `NV50HAL.DLL`, `DriverInit`, the shared block's flat address.
4. ddraw loads NV50HAL.DLL and calls `DriverInit(context)` (stdcall, one
   DWORD) at once; it returns 1 (as vmhal9x does; what ddraw does with the
   value is still open-questions.md 5).
5. `DDNEWCALLBACKFNS`: `dwParam1` = 0x24370000, a **16:16** pointer to
   DDHALDDRAWFNS (`dwSize` 16), whose `lpSetInfo` is 16:16 too
   (0x23B70070, in DDRAW16). The header comment said flat; corrected.
6. `DDCREATEDRIVEROBJECT`: nv50.drv writes the current mode into
   DDHALINFO (in the shared block) and calls `SetInfo(sel:off, FALSE)`,
   which returned TRUE; out: the HAL's module handle.
7. Two classic DCI requests follow (`dwVersion` 0x100, `dwCommand` 1 =
   DCICREATEPRIMARYSURFACE). nv50.drv declines them (Control returns 0);
   DirectDraw works without DCI.

With DDHALINFO carrying only a Lock callback (`DDHAL_SURFCB32_LOCK`, which
returns NOTHANDLED after waiting for the GDI channel), `dwCaps` =
DDCAPS_GDI and no heaps, the runtime reported for the driver: `dwCaps`
0x00000400 (DDCAPS_GDI), `dwCaps2` 0x00080000 (CANRENDERWINDOWED, added by
the runtime), `ddsCaps` 0x40200000 (STANDARDVGAMODE | MODEX, added by the
runtime), video memory 0. The primary locked at the BAR1 address nv50.drv
put in `vmiData.fpPrimary` (0x80038000), pitch 4096 at 1024x768x32, and
pixels written there read back through GDI (121 of 121).

## Placement of the HAL DLL

nv50hal.dll is linked at 0xB0100000 with every section shared
(`tools/gen/w9xfix.py shared`); it loaded there and DriverInit's writes to
the shared block were visible to nv50.drv. Whether a private-arena base
would fail has not been tried (open-questions.md 6: confirmed as
sufficient, not as necessary).
