<!-- Driver tab plan, drafted 2026-11-08 by a Fable planning agent from the
code and docs at commit 0e7b965 (branch p0-hw-bringup, M8 passed in the
VM), for the working session to review and adopt. "V" = verified by
reading the named file, "I" = inferred, "D" = DDK/SDK knowledge with no
copy in ref/ (to verify in the VM where marked). N = ref/linux/drivers/
gpu/drm/nouveau, W = ref/wine, R = ref/reactos, VM9 = ref/vmdisp9x,
VH9 = ref/vmhal9x. Steps follow the modeset plan's pattern: small, each
done when its check passes, the result in docs/hw/STATUS.md. -->

# Driver tab plan (2026-11-08)

Goal (DESIGN.md "Scope decision", owner 2026-11-07; docs/history/open-points-2026-11-13.md §6):
a tab of our own in Display Properties > Settings > Advanced with, in the
owner's words, vsync (application / on / off), the fan mode, an fps
limiter at fractions of the refresh rate (1/1, 1/2, 1/3, ...) and the
scaling mode (none / centre / full / aspect, today SYSTEM.INI `[display]
ScalingMode`, read by nv50.drv at mode set). A place for the output /
clone choice M5 is adding, and for gamma, which is still open (M8).
Nothing here needs new hardware knowledge except the fan's final
register diff (rule 5) and one measurement of EVO's UPDATE queue.

## 1. What exists

- **Settings today (V).** nv50.drv reads SYSTEM.INI `[display]` with
  `GetPrivateProfileInt` in `ReadDisplayConfig` (`drv16/init.c:85-193`):
  `NativeDisplay` (114), `ScalingMode` (115, clamped to 0..3),
  `DisplayRelease` (117, clamped to 1..3), plus vmdisp9x's `dpi`,
  `x_resolution`, `bpp`, `refreshRate`, `IgnoreRegistry`, `palettized`.
  The resolution comes from the registry through the VDD
  (`CallVDDGetDispConf(VDD_GET_DISPLAY_CONFIG)`, 131). `wScalingMode`
  goes into `mode_set_in.scale` at every native set (`drv16/modes.c:208`).
  No 16-bit code touches the registry (same in VM9 `init.c:90-113`).
- **The VxD's registry access (V).** None yet: `vxd/vmm9x.c` wraps no
  `_Reg*` service. VMM has them (VM9 `vmm.h:1154-1164`: `_RegOpenKey` 328,
  `_RegCloseKey` 329, `_RegQueryValueEx` 337, `_RegSetValueEx` 338) and
  vmdisp9x's VxD reads `HKLM\Software\vmdisp9x\driver` with them
  (VM9 `vxd_lib.c:169-179` `RegReadConf`, `vxd_main.c:601-617`).
- **The HAL's settings (V).** None. `hal32/flip.c` has no vsync policy:
  `Flip32_body` (179-249) writes the new start at once (`set_base`,
  SCANOUT_BASE) and the display takes it at `take_line`; a second Flip
  while the first is not taken answers `DDERR_WASSTILLDRAWING` (192-196),
  so the runtime's `DDFLIP_WAIT` loop makes every chain run at one flip a
  frame. `flip_done` (89-123) decides on the line counter, with a time
  limit of a frame plus the lines to the take point as the fallback.
  `flip_wait_for` (126-132) holds the CPU and GPU off memory still on
  screen (`blt.c:409,515`, `surface.c:394`). `d->dwFlags` is only logged
  (185); the caps carry neither `DDCAPS2_FLIPNOVSYNC` nor
  `DDCAPS2_FLIPINTERVAL` (`nv50hal.c:224`: `DDCAPS2_WIDESURFACES` only),
  and `hal32/ddi/ddrawi9x.h` does not define the `DDFLIP_*` values yet
  (only the field, 701). DX8: `PresentationIntervals =
  D3DPRESENT_INTERVAL_ONE` with the comment "Flip32 waits for the take
  point whatever the flags" (`hal32/d3d/init.c:169-170`). OPENPOINTS §2
  lists the consequence: 3DMark2000's numbers are capped at 60 Hz.
- **nv50.drv <-> HAL (V).** The NV50DD block (`hal32/nv50dd.h`,
  version 4): nv50.drv writes `fbOffset`, the mode and the channel
  fields, the HAL reads them live ("read it, do not copy it", 62-66);
  `reserved[16]` (113) is free. 32-bit programs reach nv50.drv's
  `Control` through `ExtEscape` on a display DC (`tools/win98/gdibench`
  149, 311; `drv16/control.c` answers `NV50_ESC_ACCEL..DISPSTART`
  0x4E35-0x4E39, `nv50drv.h:116-131`) and the VxD through
  `CreateFile("\\\\.\\NV50CORE")` + `DeviceIoControl` (`api.h:25-27`;
  `hal32/vxd.c` keeps one handle per process). Both proven on the card
  since phase 2/3.
- **Fan (V).** `core/therm.c` runs the VBIOS's linear mode since
  2026-11-06 (STATUS.md entry of that date: GPIO 4 = PWM 0, 0xe114/0xe118,
  period 4155 as the VBIOS left it, 27-100 % over 60-90 C, bump 500 ms,
  slow 2500 ms; the VBIOS leaves 73 % fixed; idle 41-48 C at 27 %).
  `nv50_therm_tick` every `FAN_TICK_MS` from a VMM global time-out
  (`vxd/main.c:35-88`), `nv50_therm_safe` puts the fan at `max_duty` on
  unload or a failed re-arm. Temperature and duty are only in the COM1
  log; no ioctl (OPENPOINTS §5 "Fan control: done", which also asks for
  a nouveau dump of 0xe100/0xe114/0xe118 to diff against, rule 5).
  `struct nv50_therm` (`core/include/nv50core/core.h:191-199`) has
  `percent`, `temp`, `min_duty`, `max_duty`, `t_lo`, `t_hi`.
- **Scaling (V).** `nv50_native_mode_set` (`core/disp/native.c:437-558`)
  always runs the full `nv50_disp_set_mode` (`core/disp/mode.c:233`):
  head mode, view, core surface, SOR control, then an UPDATE whose wait
  runs the three supervisor stages (`mode.c` "3 expected"). The view is
  `nv50_disp_view_calc` (`mode.c:65`) and pushed by `head_view` (117).
  Mode changes at the same output timing worked in the VM (M7/M8 runs;
  `n->inits` stays 1), so a scale change through a full re-set is known
  to work; whether it blanks for a frame or more is not measured.
- **Gamma (V).** `nv50.def` leaves `DDIGammaRamp` out and `enable.c:357`
  does not set `C1_GAMMA_RAMP`; vmdisp9x has both (VM9 `dibcall.c:183`
  `DDIGammaRamp(lpDev, fGetSet, lpGammaRamp)`, `enable.c:378`). The
  native path has a 256-entry LUT for 8 bpp only (`native.c:260-289`
  `lut_ensure`, two tables; `nv50_disp_set_lut`, `nv50_disp_lut_write`
  `mode.c:193-222`). nouveau enables the core output LUT at every depth
  when a gamma LUT is set (`N/dispnv50/head.c:246-279`
  `nv50_head_atomic_check_lut`; `head507d.c:434-435` olut, 256 entries).
  DirectDraw's `GammaControl` on Win9x goes through GDI's
  `SetDeviceGammaRamp` to the display driver's `DDIGammaRamp` (D).
- **Toolchain (V).** `hal32/Makefile`: MinGW i686, `-nostartfiles
  -nodefaultlibs -static-libgcc`, our `DllMain`, `check_imports.py check
  --exports tools/win98/exports/win98se --only-dlls kernel32.dll,user32.dll`
  (the shared-arena rule is the HAL's, not a general one: a per-process
  DLL may import any system DLL with an export list). Export lists exist
  for kernel32, user32, gdi32, advapi32, msvcrt, ddraw only
  (`tools/win98/exports/win98se/`); `RegOpenKeyExA`, `RegSetValueExA`,
  `RegCreateKeyExA`, `RegQueryValueExA` (advapi32), `DialogBoxParamA`,
  `SetTimer`, `SendDlgItemMessageA` (user32), `GetPrivateProfileIntA`,
  `CreateFileA`, `DeviceIoControl` (kernel32) are in them.
  `i686-w64-mingw32-windres` is installed (dialog resources). vmhal9x's
  recipe for Win9x-safe DLLs (docs/toolchain.md) is the template; ours
  is proven by nv50hal.dll and the tools.
- **INF (V).** `drv16/nv50.inf`: `HKR,DEFAULT,drv/minivdd/vdd/Mode/
  RefreshRate/DDC`, the MODES list, `DelReg` of `Ver`, `DevLoader`,
  `DEFAULT`, `MODES`, `CURRENT`. HKR is
  `HKLM\System\CurrentControlSet\Services\Class\Display\000x`
  (docs/environment.md 150: `Enum\PCI\...\Driver` names it; `tools/vm/w9xreg.py
  SYSTEM.DAT 'class\display'` prints it).

## 2. The mechanism, question by question

### 2.1 How a driver adds a tab to Settings > Advanced

What ref/ shows (V, both agents' sweeps): **no Win9x source or INF in
ref/ registers a display property sheet.** vmdisp9x/vmhal9x add no tab
(tray3d is a tray icon from the `Run` key, VM9 `vmdisp9x.inf:300`).
ReactOS, which mirrors NT5/XP, builds the Advanced sheet in
`R/dll/cpl/desk/advmon.c:98-108`: `SHCreatePropSheetExtArrayEx(HKLM,
"Software\Microsoft\Windows\CurrentVersion\Controls Folder\Device",
...)` then the same for `...\Display`, each with an `IDataObject`
(`CreateDevSettings`) whose formats ("Display Device", "Display Name",
"Display Key", `DESK_EXT_INTERFACE`, `R/sdk/include/reactos/dll/desk/
deskcplx.h:6-43`) are "binary compatible to XP", i.e. NT-only. Its
adapter page is `deskadp.dll`: `DllGetClassObject` + `IShellExtInit::
Initialize` + `IShellPropSheetExt::AddPages` creating one
`PROPSHEETPAGE` and calling `pfnAddPage` (`R/dll/shellext/deskadp/
shxiface.c:57-64,92,186-202`, `deskadp.c:541-593`), registered under
`HKLM\...\Controls Folder\Device\shellex\PropertySheetHandlers\<name>` =
"{CLSID}" and `HKCR\CLSID\{...}\InProcServer32` (`R/boot/bootdata/
hivesft.inf:2025-2028`, `hivecls.inf:606-613`). Wine's
`SHCreatePropSheetExtArrayEx` (`W/dlls/shell32/shellord.c:1627-1699`)
is the enumerator: it opens `<key>\shellex\PropertySheetHandlers`, takes
the CLSID from each subkey's name or default value (1680),
`CoCreateInstance(IID_IShellPropSheetExt)`, QI `IShellExtInit`, and
calls `Initialize(NULL, pDataObj, hKey)` **with the base key it was
given** (1699). The interface ids: `IShellPropSheetExt` {000214E9-0000-
0000-C000-000000000046} (`W/include/shobjidl.idl:127-149`: after
IUnknown, `AddPages(LPFNSVADDPROPSHEETPAGE, LPARAM)`, `ReplacePage`),
`IShellExtInit` {000214E8-...} (`R/sdk/include/psdk/shlguid.h:64`).

What the Win9x DDK says (D, no copy in ref/; the primary hypothesis):
the Windows 95/98 Display Properties "Advanced" sheet is built by
desk.cpl from the **display adapter's driver key**, `HKLM\System\
CurrentControlSet\Services\Class\Display\000x\shellex\
PropertySheetHandlers\<name>` (default value or name = "{CLSID}"), and
the monitor's from `Class\Monitor\000x\shellex\PropertySheetHandlers`;
vendor INFs of the time wrote it as `HKR,"shellex\PropertySheetHandlers\
<name>",,,"{CLSID}"` plus `HKLM,Software\Classes\CLSID\{CLSID}\
InProcServer32,,,"<dll>"` and `ThreadingModel,,"Apartment"`. Consistent
with Wine's enumerator passing the base key to `Initialize`: a Win9x
extension receives the adapter key as `hkeyProgID` and reads its own
values there. Second candidate (also D): `HKLM\Software\Microsoft\
Windows\CurrentVersion\Controls Folder\Display\shellex\
PropertySheetHandlers`, which on 9x adds tabs to the *main* Display
Properties sheet (Plus! themes, vendor "Display Properties" tabs), and
`...\Controls Folder\Device` for the Advanced sheet as ReactOS has it.
**T1 settles it with a probe DLL registered under all three keys** that
logs which registration is called, with what `hkeyProgID` and which
`IDataObject` formats: a half-day in the VM, before any real UI is
written. Fallback if none works on this Win98 SE build: a standalone
applet (`nv50cpl.cpl` with `CPlApplet`, or an EXE under Start > Programs)
with the same pages; the owner asked for a tab, so this is a fallback
only.

What the DLL is: a 32-bit in-process COM server (`DllGetClassObject`,
`DllCanUnloadNow`; an `IClassFactory` and one object implementing
`IShellExtInit` + `IShellPropSheetExt`, vtables written in C, no ATL, no
CRT), loaded into the Control Panel's process (explorer/rundll32),
ANSI. Imports: kernel32, user32, advapi32 (registry), comctl32
(`CreatePropertySheetPageA`), gdi32 (optional, a temperature bar). The
page is a dialog resource (`windres`). Build like `tools/win98`'s DLLs
(`-nostartfiles -nodefaultlibs`, our `DllMain`, `check_imports.py
check --exports`); comctl32's export list has to be made from the VM's
`COMCTL32.DLL` first (the ole32/shell32 lists are not needed: the shell
calls us, we call nothing of theirs; `CoTaskMemAlloc` is not needed
when `AddPages` returns `S_OK` and the strings are static).

How the tab talks to the driver (V for every mechanism, all proven):
- **persist**: the registry, through advapi32 (the tab is the only
  writer; §2.6);
- **display-side apply** (scaling now, output/clone later, gamma): one
  private escape `NV50_ESC_SETTINGS` (0x4E3A) through `ExtEscape` on the
  display DC, carrying the settings struct; nv50.drv applies it and
  mirrors it into the NV50DD block for the HAL. The escape route is
  what gdibench uses today and what vmhal9x does for `OP_FBHDA_SETUP`
  (VH9 `fbhda.c:45-58`). nv50.drv's `Control` runs in GDI's context on
  the 16-bit side, where every mode-set entry point already lives
  (`modes.c`), with the BUSY flag and the hardware cursor handled;
- **VxD-side apply** (fan; a settings snapshot for the next boot's
  readers): `DeviceIoControl` on `\\.\NV50CORE` with `NV50_IOCTL_THERM_*`
  and `NV50_IOCTL_SETTINGS_SET`. The VxD is static since M7 (loaded as
  the mini-VDD), so the open by DDB name works as it does for the HAL;
- **HAL-side apply** (vsync, fps limit): nothing to call; the HAL reads
  the block's settings fields at each Flip, as it reads `fbOffset`.

Live versus next mode set: vsync/fps take effect at the next Flip (the
block); scaling at once through `NV50_ESC_SETTINGS` (§2.5); fan at once
(THERM_SET); output/clone at once when M5's MODE_SET takes the output
(the escape re-sets the mode); gamma at once (LUT with an UPDATE).

### 2.2 vsync: where the HAL decides, and what the three modes mean

The decision point is `Flip32_body` (`flip.c:179`): it either answers
`DDERR_WASSTILLDRAWING` (the previous start not yet taken) or writes the
new start. "Waiting for vblank" is therefore not a wait at all on our
hardware: the display engine takes a new start only at its take point
(VBE: the CRTC latches at `take_line`, measured 2026-11-02; native:
HEAD_SET_OFFSET + UPDATE, taken at the vertical blank, `api.h:357-359`).
Tearing cannot be produced by the base write; what "vsync off" changes
is only **whether the application is throttled to the take**.

The flags (V, `W/include/ddraw.h:246-251,717-718`): `DDFLIP_NOVSYNC`
0x00000008 and `DDFLIP_INTERVAL2/3/4` 0x02000000/0x03000000/0x04000000
(bits 24-26 hold 2..4), advertised with `DDCAPS2_FLIPNOVSYNC` 0x00400000
and `DDCAPS2_FLIPINTERVAL` 0x00200000; the DX8 runtime maps a swap
chain's `D3DPRESENT_INTERVAL_IMMEDIATE` (0x80000000, `W/include/
d3d8caps.h:123`) onto `DDFLIP_NOVSYNC` and INTERVAL_TWO..FOUR onto
`DDFLIP_INTERVALn` in the Flip it issues (D: the DX8 DDK's Flip notes;
to confirm by logging `d->dwFlags` from a d3d8test scene that sets
IMMEDIATE and TWO, which is T3's first check). `DDFLIP_DONOTWAIT`
0x00000020 is the runtime's, not ours.

The three settings, in `Flip32_body`/`flip_done`/`flip_wait_for`:
- **application** (default): honour the flags. No flag or
  `DDFLIP_WAIT`: today's behaviour. `DDFLIP_NOVSYNC`: the "off" path
  below for this flip. `DDFLIP_INTERVALn`: the limiter's N for this
  flip (§2.3). Caps gain `DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL`,
  `PresentationIntervals` gains IMMEDIATE | TWO | THREE | FOUR (rule 1
  applies in spirit: each advertised after d3d8test/ddtest measure it).
- **force on**: the flags are ignored; one flip per take, as today.
- **force off**: `Flip32_body` never answers WASSTILLDRAWING; if a start
  is pending it records the new target and returns `DD_OK` ("latest
  wins": one SCANOUT_BASE per frame, written when `flip_done` next sees
  the take or at the next Flip after it); `flip_done` answers TRUE to
  GetFlipStatus; `flip_wait_for` returns at once (the application draws
  into the buffer still on screen for the rest of the frame: the
  tearing "vsync off" always had). Latest-wins avoids the open question
  of how many UPDATEs the core channel absorbs per frame (an UPDATE
  stalls the channel until the vblank in nouveau's model, I; measuring
  it is T3's optional Linux check) and keeps the VBE path's two-write
  CRTC update (`flip.c:201-208`) at one per frame.

Windowed Direct3D (Present as a Blt onto the primary, `blt.c`) is not
throttled today and stays so; the tab says "full-screen applications".

### 2.3 fps limiter at refresh fractions

Where: `flip_done` (`flip.c:89`), which already counts the take point
on the display's own line counter (`flip_wraps`, `flip_take`): a flip
with divider N is done when **N takes** have passed since its write
(today N = 1). The runtime's `DDFLIP_WAIT` loop polls `Flip`/
`GetFlipStatus` continuously, so the counter is sampled far more than
once a frame and no take is missed; the time fallback (`flip.c:107-121`)
scales to N frames. N comes from the block (the tab's 1/1..1/4) or from
`DDFLIP_INTERVALn` in "application" mode; the larger of the two wins
(the tab's limit is a ceiling). With "force off" the limiter still
applies if set (a limiter without vsync is a valid combination: the
application runs at most refresh/N but is not held on the take).

Triple buffering: our HAL keeps **one** pending flip whatever the chain
length (`flip_pending`), so a third buffer never queues a second flip
today; the limiter does not change that. A queue of two pending starts
(true triple buffering) would be an improvement of its own and is out
of scope; note it in hal32/README.md.

A VxD vblank counter (PDISPLAY vblank interrupt, native only) would let
a sleeping client count frames without polling, but needs an ABI field
and an interrupt the VBE path does not have; not needed for a polled
DirectDraw runtime. Left for OpenGL (whose SwapBuffers will want
`wglSwapIntervalEXT` and may block differently).

### 2.4 Fan mode on G92

What nouveau does (V, agent sweep): G92 is the g84 therm class
(`N/nvkm/engine/device/base.c:958`), fan PWM through `nv50_fan_pwm_ctrl/
get/set` (`N/nvkm/subdev/therm/nv50.c:55-93`: 0xe100 bit `line` selects
the PWM function, `0xe114 + id*8` divisor, `0xe118 + id*8` duty with bit
31 as the write trigger; rnndb `io/pnvio.xml:274-316` names them
`GPIO_MODE_0`, `PWM[].DIVISOR/DUTY WR_TRIGGER`), `pwm_info` maps GPIO
line 4 -> PWM 0 (`nv50.c:28-52`), temperature from 0x20400 when fuse
0x1a8 == 1 (`g84.c:30-38`, raw degrees), auto mode = the VBIOS fan
table (`bios/therm.c:153-212`: 0x22 min/max duty, 0x24 trip points,
0x26 PWM frequency, 0x3b/0x3c bump/slow periods, 0x46 linear min/max
temperature) driven by `nvkm_therm_update` once a second
(`base.c:106-161`) and `nvkm_fan_update`'s 3 % steps (`fan.c:32-102`),
modes NONE/MANUAL/AUTO (`include/nvkm/subdev/therm.h:29-31`; MANUAL
holds a fixed duty with no polling, `base.c:121-127`). Thermal
protection (`therm/temp.c:27-42`): fan boost 90 C (fan to 100 %, then
AUTO), downclock 95 C and critical 105 C (no-ops in nouveau: nothing
sets `therm->emergency`), shutdown 135 C (orderly poweroff); g84
programs them as hardware thresholds with interrupts (`g84.c:54-91`,
0x20480/0x204c0/0x204c4/0x20414, PBUS bit 16). On our card the VBIOS
table says 27-100 % over 60-90 C, critical 105 C (STATUS.md 2026-11-06).

What the VBIOS does by default (V, STATUS.md): a fixed 73 % (period
4155, duty 3033) from POST, never changed by anything under Win98
before `core/therm.c`. nouveau reads that duty as its resume value and
switches straight to AUTO (`fan.c:255-256`, `base.c:369`).

The design (safe side everywhere; nothing here writes a register
therm.c does not write today):
- **Auto** (default, what runs today): the VBIOS's linear curve.
- **Fixed N %**: a user duty between `min_duty` (27 %) and 100 %, applied
  as a **floor**: duty = max(N, linear target of the current
  temperature); at or above `t_hi` (90 C) the duty goes to `max_duty` as
  it does now (`therm.c:318`), and an unreadable sensor means max.
  "Quiet" is Fixed at `min_duty`; a slider covers it, no separate mode.
- **VBIOS**: the duty the VBIOS left (recorded at init, 73 % here)
  with the same floor and the same `t_hi` rule; for an owner who wants
  the card exactly as the firmware runs it, minus the safety.
- The tick keeps running in every mode (the safety floor needs the
  temperature), `nv50_therm_safe` on unload stays, no mode can turn the
  fan off, and the thresholds nouveau programs in hardware are **not**
  programmed by us (they raise PBUS interrupts we do not handle; the
  polled floor covers the same ground for a card that idles at 48 C).
- Shown live in the tab: temperature, duty, target, mode, the curve's
  parameters, through `THERM_GET` on a 1 s `SetTimer`.

To verify on the card first (rule 5, before T4 ships): the nouveau dump
with nouveau driving the fan that OPENPOINTS §5 asks for (card on
nouveau through `tools/vm/switch-gpu.sh nouveau`, which works since
2026-11-08; `nouveau-dump.sh`; read 0xe100, 0xe114, 0xe118, 0x20400,
0x20000, 0x20480-0x204c4, and sysfs `pwm1`/`temp1_input` at the same
time), diffed against what therm.c writes. Expect: 0xe100 bit 4 set,
0xe114 = 4166 (nouveau's formula; we keep 4155), 0xe118 = duty |
0x80000000 at the same percent as `pwm1`. A difference beyond the
period is a stop.

### 2.5 Scaling: live change

Two ways (V): (a) re-run `MODE_SET` with the same id and the new scale,
which `nv50.drv` already knows how to do (`native_set`, `modes.c:200`;
the engine stays up, `n->inits` stays 1) at the cost of a full head
mode/SOR re-push and the three supervisor stages (`mode.c` "3
expected"), i.e. a blank of a few frames at least (not measured); (b) a
**view-only set**: push `head_view` (`mode.c:117`: VIEWPORT_SIZE_IN /
SIZE_OUT) plus the UPDATE and wait for it, no mode methods, no SOR, no
supervisor (M3's finding: an UPDATE without a head change raises no
supervisor interrupt, modeset-plan.md M3; nouveau flushes a viewport
change as a plain core flush, `N/dispnv50/head.c:69-73`
`nv50_head_flush_set`: `if (asyh->set.view) head->func->view(...)`,
with `set.view` set by `nv50_head_atomic_check_view`, 221). (b) is the
live path:
`nv50_disp_set_view(c, head, &view)` in `mode.c`, driven by
`nv50_native_mode_set` when `in->flags & NV50_MODE_SETF_VIEW_ONLY` and
the mode up matches `in->id` (`flags` is "0, reserved" in API 4,
`api.h:309`: using it changes no layout). Measured on Linux first:
`nv50tool disp-set --src 1024x768 --scale 3 --hold 2 --rescale 2`,
capshot shows 1440 then 1920 columns with no "no signal" in between
(the MS2130 drops the stream on a timing change; a view-only change must
not make it). Where the setting lives: `settings.scale` in the registry
(§2.6), mirrored in `wScalingMode`; the escape sets `wScalingMode`, then
`native_set` with VIEW_ONLY (or the full set when the VxD refuses it),
then `dd_fb_changed()` (nothing moves, but the HAL's `out_width`/view
bookkeeping for GetScanLine comes from SCANOUT_STATUS, unchanged). On
the VBE path the scaling control is disabled (the VBIOS stretches,
STATUS.md 2026-11-06).

### 2.6 Persisting settings

One key, one reader at boot, one writer:
- **Key**: `HKLM\Software\nvlegacy\nv50` (DWORD values `ScalingMode`,
  `VSync`, `FpsDivider`, `FanMode`, `FanFixed`, `Output`, `Gamma...`),
  written by the INF with the defaults (`HKLM,Software\nvlegacy\nv50,
  ScalingMode,0x00010001,3`; `0x00010001` = `FLG_ADDREG_TYPE_DWORD`, D;
  if Win98's setupx refuses the flag the INF writes strings and the
  readers parse both). Not under the display class key: the `000x`
  index changes with each reinstall, `DelReg` would have to be careful,
  and the VxD would have to find the key by matching `DEFAULT\drv`
  (vmhal9x's `vesamode.c:64-92` does exactly that enumeration for its
  MODES rewrite; avoidable). The registration of the tab itself is the
  one thing that goes under HKR (§2.1), as desk.cpl requires.
- **Reader at boot**: the VxD, at `DEVICE_INIT` (static load; `vxd/main.c:
  190`), through `_RegOpenKey`/`_RegQueryValueEx`/`_RegCloseKey`
  wrappers in `vmm9x.c` (VM9 `vxd_lib.c:169-179` as the template);
  defaults and clamps in `core/settings.c` (portable, unit-tested). The
  fan takes its mode from there at `fan_start`.
- **Who reads what**: nv50.drv asks `SETTINGS_GET` in `ReadDisplayConfig`
  (it already calls the VxD at `DriverInit`, `init.c:330`) and keeps
  SYSTEM.INI `[display]` for the **engineering switches only**
  (`NativeDisplay`, the safe-mode escape that must stay editable from
  Safe mode, and `DisplayRelease`); `ScalingMode` in SYSTEM.INI is read
  for one more release as an override when present and then dropped
  (the SETUP/STATUS notes that mention it are updated). The HAL reads
  the block (nv50.drv copies the settings there at every mode set and
  on every `NV50_ESC_SETTINGS`); the tab reads the registry for its
  controls and `THERM_GET`/`GET_INFO` for the live readouts.
- **Writer**: the tab (advapi32), then the two apply calls. `SETTINGS_SET`
  updates the VxD's copy (so a later `SETTINGS_GET`, e.g. nv50.drv
  after a VBE fallback, sees the current values) and never writes the
  registry: one writer, no ring-0 registry writes.

## 3. Steps

**T0 — Settings model, ABI reservation, the probe tool (Linux, no
hardware).** `core/settings.h/.c`: `struct nv50_settings` (u32 fields:
`scale`, `vsync` 0 app / 1 on / 2 off, `fps_div` 1..4, `fan_mode` 0 auto /
1 fixed / 2 vbios, `fan_fixed` %, `output` reserved for M5 (0 = auto),
`gamma[3]` reserved, `flags`), `nv50_settings_defaults`,
`nv50_settings_clamp`, both unit-tested (`core/tests/test_settings.c`).
`api.h`: appended at the end, nothing above touched (M5 owns
`mode_set_in`/`nv50_info` until it merges): `NV50_IOCTL_SETTINGS_GET`
0x0050, `SETTINGS_SET` 0x0051, `THERM_GET` 0x0052, `THERM_SET` 0x0053
(`nv50_therm_info_out`: temp, duty, target, mode, fixed, min/max duty,
t_lo/t_hi, ok), `NV50_MODE_SETF_VIEW_ONLY` (1u << 0) for `mode_set_in.
flags`; API 7 (new calls are compatible, but `vxd_ioctl_sizes` and the
`abi_layout.py` fixture change; one bump for the track, taken when M5
has bumped or together with it, whichever comes first: a note in
`core/disp/README.md` so both branches append). `hal32/nv50dd.h`
version 5: `settings` (the struct's u32s) and `settingsGen` in place of
`reserved[0..7]`. `drv16/nv50drv.h`: `NV50_ESC_SETTINGS` 0x4E3A.
`tools/win98/nvset/nvset.exe`: a CRT-free CLI (`nvset show`, `nvset scale
2`, `nvset vsync off`, `nvset fps 2`, `nvset fan fixed 40`) that does
exactly what the tab's Apply will do (registry, escape, ioctls), so
every later step is testable before any UI exists. *Done when:* `make
test` passes with the new tests, `make watcom-check` accepts the headers
(C89 for nv50.drv), `abi_layout.py` shows the new structs identical
under the four compilers. *Parallel with M5:* yes (new files; api.h
appended; one hunk in nv50dd.h and nv50drv.h, which M5 does not touch).

*Status 2026-11-08 (T0 done on Linux):* API 8 (M5 had taken 7).
`struct nv50_settings` is in api.h (the ABI, 64 bytes: `gen`, `scale`,
`vsync`, `fps_div`, `fan_mode`, `fan_fixed`, `output`, `gamma[3]`, `flags`,
`reserved[5]` for T9/T10 with 0 = the application's choice); the model
(defaults, clamp, the store SETTINGS_SET does with `gen` bumped on a
change, and the flip rules of T3) in `core/settings.{h,c}`, tested by
`core/tests/test_settings.c`; abi_layout: 27 structs identical under the
six compiler columns. The VxD keeps the settings in memory (defaults at
load); THERM_GET/SET have codes and layouts but answer
ERROR_NOT_SUPPORTED until T4; `NV50_MODE_SETF_VIEW_ONLY` is defined and
ignored by the core until T2; `NV50_ESC_SETTINGS` is reserved in
nv50drv.h, not answered. Deviation: no settings in the NV50DD block (no
nv50dd.h version 5): the HAL reads them from the VxD with SETTINGS_GET
(at every flip chain and D3D context, and at most every 250 ms while
flipping, by `gen`), so nothing has to mirror them and nvset works
without nv50.drv. nvset does the ioctl part of Apply only (the registry
and the escape come with T2).

**T1 — Registration probe (VM, half a day).** `tools/win98/tabprobe/
tabprobe.dll`: the COM skeleton of §2.1 (class factory, `IShellExtInit`,
`IShellPropSheetExt`, one page with a static text "nvlegacy probe"),
every entry logging to port 0xE9 (`debugcon.log`): which CLSID was
asked, `Initialize`'s `hkeyProgID` (read `DEFAULT\drv` and `DriverDesc`
from it to name it) and the `IDataObject`'s formats (`EnumFormatEtc`,
names through `GetClipboardFormatNameA`), `AddPages` and the page's
`WM_INITDIALOG`. Three CLSIDs, one per registration: HKR `shellex\
PropertySheetHandlers`, `Controls Folder\Display\...`, `Controls Folder\
Device\...`, all with `InProcServer32` under `Software\Classes\CLSID`.
Make `comctl32.txt` (and `ole32.txt`, `shell32.txt` for completeness)
from the VM's DLLs as `check_imports.py`'s docstring describes.
*Done when:* Display Properties > Settings > Advanced shows at least one
probe tab, the log says which key did it and what `Initialize`
received, and the finding is in docs/hw/STATUS.md and in this plan's
§2.1 (the other two registrations removed). If none shows: the
fallback decision (applet or EXE) goes to the owner. *Needs:* the VM.
*Parallel with M5:* yes (tools only).
*Done 2026-11-08 (VM): A (the adapter's class key) and C load on
Settings > Advanced, B on the main sheet; hkeyProgID is HKLM for all
three, the adapter comes from the data object ("Display Device"
`\\.\Display1`, "Display Name", "Monitor Device"). T5 registers under
A only; settings stay in `HKLM\Software\nvlegacy\nv50` (§2.6).
Details: STATUS.md "driver tab T1".* Built: `tools/win98/tabprobe/` (`make win98`
puts `tabprobe.dll`, `tabprobe.reg`, `tabprobe-remove.reg` into
install/out/bench). One DLL, three CLSIDs {9357C772-D8A5-47F1-8BC9-
19843DE8BA01/02/03} for A = HKR (`Class\Display\0002`, the VM's nv50.drv
key per STATUS.md 2026-11-08; the probe's context dump shows every
`Class\Display\NNNN`), B = `Controls Folder\Display`, C = `Controls
Folder\Device`; its tabs are titled "nvprobe A/B/C". hkeyProgID is named
by matching its contents against the known keys (Win9x cannot name an
HKEY). comctl32 is bound at run time with GetProcAddress, since no
comctl32 export list exists yet; the comctl32/ole32/shell32 lists are
still to be made from the VM's DLLs, for T5 (which may import comctl32).

**T2 — Settings plumbing (Linux + VM).** VxD: `_Reg*` wrappers in
`vmm9x.c`, `vxd_settings_load` at `DEVICE_INIT` (logs every value and
its source), `SETTINGS_GET/SET` in `ioctl.c`, `THERM_GET/SET` (T4 fills
the policy; here GET reports, SET stores). nv50.drv: `ReadDisplayConfig`
takes `SETTINGS_GET` (SYSTEM.INI `ScalingMode` as the override when
present), copies the settings into the block at every `dd_fb_changed`
(`dd.c`), `Control` gains `NV50_ESC_SETTINGS` (`control.c`: validate
size, clamp, store, block, then `native_rescale()` when the scale
changed, a new function at the end of `modes.c` so M5's edits there
merge). Core: `nv50_disp_set_view` and the VIEW_ONLY branch of
`nv50_native_mode_set`; `nv50tool disp-set --rescale N`; test
(`test_disp.c`: a VIEW_ONLY set pushes only the two viewport methods and
an UPDATE; `test_native.c`: VIEW_ONLY with another id is refused).
*Done when:* on the card (Linux) `--rescale` changes the picture width
on capshot without a supervisor stage or a stream drop; in the VM
`nvset scale 0|2|3` changes the desktop's pillarboxing at once with no
`display engine up` line and no VBE fallback, the value survives a
reboot through the registry, and SYSTEM.INI `ScalingMode` still
overrides when present. *Needs:* card (Linux) for the view-only check,
then the VM. *Parallel with M5:* the drv16 hunks are in `control.c`,
`init.c`, `dd.c` and one appended function in `modes.c`; M5 works in
`modes.c`'s `native_set`/`native_init` and `api.h`'s middle. Rebase
T2 after M5 if both touch `native_set` (T2 should not).

*Status 2026-11-08 (T2 written on Linux, not yet run in the VM), with
the working session's simplifications:* no view-only path: a scale or
output change sets the same mode again in full (`VIEW_ONLY` stays
unused; the core refuses any `mode_set_in.flags`, as it did). **The VxD
is the registry's one writer** (`vxd/registry.c`, a change from §2.6,
which had the tab write it): it reads `HKLM\Software\nvlegacy\nv50` at
load through VMM's `_RegOpenKey`/`_RegQueryValueEx` (DWORDs named like
the struct fields, `scale` `vsync` `fps_div` `fan_mode` `fan_fixed`
`output`; a decimal string is taken too; the defaults for what is
absent, then `nv50_settings_clamp`; one COM1 line per value) and writes
all six back with `_RegCreateKey`/`_RegSetValueEx`/`_RegFlushKey` after
every SETTINGS_SET that changed one; the name/field map and the value
parser are `core/settings.c` (`nv50_settings_reg_*`, tested). No INF
defaults (absent = default). nv50.drv: `settings_get` (`init.c`) at
DriverInit and before every native set takes scale and output from
SETTINGS_GET (an output the card does not offer becomes auto); SYSTEM.INI
`ScalingMode`/`Outputs` are overrides only when present.
`NV50_ESC_SETTINGS` (0x4E3A, also in QUERYESCSUPPORT) carries no data:
nv50.drv re-reads the settings and, when scale or output differ from the
mode up, runs `SetDisplayMode` again for the same mode without the VBE
fallback; on failure it stores the old pair in the VxD again
(SETTINGS_SET, so the next boot does not take the failing one) and sets
the mode with it: natively again (-1) when the core refused the new pair
before touching the engine, else on the VBE path until a restart (-2;
the core refuses native sets after an engine failure), repainted, with
the self-test run; success answers 1 + `NV50_ESCS_*` bits (re-set,
SYSTEM.INI overrides, VBE path). A VBE set that keeps GDI's globals (this
fallback, and RestoreDesktopMode's) now asks 4F06 for the pitch GDI draws
with, which after a native mode is the native table's. nvset sends the
escape when scale or output changed. Nothing in `dd.c` (no settings in
the NV50DD block, T0's deviation stands). THERM_GET/SET still answer ERROR_NOT_SUPPORTED (T4).
To check in the VM: the six `settings:` lines at boot, `nvset scale 2`
-> `written to HKLM` in serial.log and `settings: ... set again` /
`live` in debugcon with the picture stretched, a reboot keeps it
(`settings: scale 2 (registry)`), `ScalingMode=1` in SYSTEM.INI wins
over it.

**T3 — vsync and the fps limiter (VM; Linux optional).** `hal32/ddi/
ddrawi9x.h`: `DDFLIP_NOVSYNC`, `DDFLIP_INTERVAL2/3/4`, `DDFLIP_INTERVAL_
MASK`, `DDCAPS2_FLIPNOVSYNC`, `DDCAPS2_FLIPINTERVAL` (values from
`W/include/ddraw.h:246-251,717-718`, cross-checked by `make ddi-check`).
`flip.c`: the policy of §2.2/§2.3 (`flip_policy()` reads `blk->settings`;
`flip_pending_target` for latest-wins; `flip_takes_needed` = N;
`fs.skipped`/`fs.limited` counters in the 600-flip report). Caps:
`DDCAPS2_FLIPNOVSYNC | DDCAPS2_FLIPINTERVAL` (`nv50hal.c:224`),
`PresentationIntervals` IMMEDIATE | ONE | TWO | THREE | FOUR
(`d3d/init.c:170`), each only after its check below passes (rule 1 in
spirit; caps9 follows caps8). First check: log `d->dwFlags` for a
d3d8test scene created with INTERVAL_IMMEDIATE and one with TWO, to
confirm the runtime's mapping (D). Tests: `ddtest` gains a flip-rate
check per policy (flips in 2 s at 60 Hz: 120 +- 2 for 1/1, 60 for 1/2,
40 for 1/3, 30 for 1/4, > 150 for vsync off with a trivial scene; the
rates read from the HAL's `flips:` lines too); `d3d8test` the same
through Present with each interval; `nvset vsync|fps` between runs.
Then 3DMark2000 default run with vsync off (the number must rise from
4320; the owner watches for tearing, as expected, and for stutter, not
expected) and with 1/2 (every scene at 30 fps). Optional Linux check: how
many HEAD_SET_OFFSET + UPDATE pushes the core channel takes per frame
before `nv50_evo_wait` blocks (`nv50tool` loop), recorded in STATUS.md
for the day a queued flip is wanted. *Done when:* the ddtest and
d3d8test checks pass on both display paths (`NativeDisplay=0` once), the
3DMark2000 number is recorded, and no flip-related regression in the
DX7 samples (Donuts' rate 60 with 1/1). *Needs:* the VM. *Parallel with
M5:* yes (hal32 only).

*Status 2026-11-08 (T3 written, not yet run in the VM):* the rule per
Flip is `core/settings.c` `nv50_flip_rule` (unit-tested): `takes` =
max(DDFLIP_INTERVALn in application mode, fps_div), `nowait` for
NOVSYNC/off, `latest` = nowait with takes 1. The take points are counted
up to 4 after each write (`nv50_flip_takes_line`, the old one-take rule
for takes 1, checked equal in the test; `nv50_flip_takes_time` for the
time fallback with a frame to spare; 100 ms a take as the last limit).
Latest wins keeps one queued target, written by the next Flip or the
first HAL entry after the take (`hal_enter` -> `flip_poll`; Flip itself
writes the newer target instead; a Flip to the start written last writes
nothing, so two buffers flipped faster than the display do not restart
the count every other frame). Known hole, recorded by `ddtest vsync` as
an info line, not a check: an application that makes no HAL call after
its last flip leaves that start waiting (a static "loading" frame drawn
once). Writing at once on the VBE path, where repeated CRTC writes are
harmless, would close it there; the native path needs the EVO UPDATE
queue measured first. GetFlipStatus: ISFLIPDONE = taken once
(or nowait), CANFLIP = a Flip would be taken. The DDFLIP_* and
DDCAPS2_FLIP* names come from MinGW's <ddraw.h> (already frozen in
hal32/ddi/tests/values.c), so ddrawi9x.h is unchanged; the interval mask
is local to flip.c. Caps advertised with the checks in the same change:
`ddtest vsync` (20 cases, also at the end of the full run) and `d3d8test
present` (15 cases, also at the end of the full run). Still to do in the
VM: those runs on both display paths, the flag mapping in the log, the
3DMark2000 numbers, Donuts.

*Status 2026-11-10 (the frame limit in fps, written on Linux, not yet run
in the VM):* the owner replaced the refresh fractions (fps_div 1/1..1/4)
with an absolute limit, also above the refresh, for low input lag while
simple games stop rendering thousands of frames: `fps_max` (struct
nv50_settings' last reserved slot, same layout, no API bump; registry
value "fps_max") 0 = none or 15..200 fps in steps of 5 (the clamp: below
15 to 15, above 200 to 200, else down to the step). `fps_div` is retired:
kept for the layout, the clamp stores 1, the HAL ignores it; one
mechanism. `nv50_flip_rule` takes the frame time: where flips wait for
the display (on, or application without NOVSYNC) and 1e6 / fps_max is a
whole number k of frame times within 1 % (2..8: 30/20/15 at 60 Hz, 25 at
75 Hz), the limit is `takes` = max(k, the application's interval), paced
on the display without jitter; otherwise `min_us` = 1e6 / fps_max, kept
by QueryPerformanceCounter in flip.c: a Flip sooner than that after the
last one let through is held (WASSTILLDRAWING, counted in `limited` and
in the chain-done line), GetFlipStatus(CANFLIP) likewise. Counted from
the Flips let through, not from the starts written: under latest wins at
most one start a refresh is written anyway, so a cap above the refresh
can only be kept on the Flips (vsync off keeps latest wins for the take).
The take counting follows up to 8 refreshes (`NV50_FLIP_TAKES_MAX`, was
4). The tab's frame limit is a trackbar (none, 15..200 fps, the value
beside it with "2x of 60 Hz" / "every 2nd refresh" when the refresh
divides); `nvset fps none|N`; `ddtest vsync` sets the 1/N cases as
30/20/15 fps (60 Hz modes) and adds four (120 fps vsync off, 90 with
NOVSYNC, 120 under vsync on = the refresh, 45 by time over the waits).
`d3d8test present` still sets fps_div (another session's file): its
frame-limit cases fail until it sets fps_max. Still to do in the VM:
ddtest vsync, 3DMark2001 at vsync off with 120 (the chain-done line
~120 flips a second), the tab.

**T4 — Fan modes (Linux with the card on nouveau once; VM).** First the
rule-5 diff of §2.4 (nouveau driving the fan; dump to `ref/dumps/<date>-
nouveau-fan.txt`; a line in STATUS.md). Then `core/therm.c`: `mode`,
`fixed`, `vbios_percent` (the duty read at init), `nv50_therm_target()`
implementing the floor rule, `nv50_therm_set_mode()` (clamps: fixed in
[`min_duty`, 100]; a mode change steps at the bump/slow rate, never
jumps down), `nv50_therm_info()`; `test_therm.c` on the fake card
(targets per mode and temperature, the `t_hi` override, an unreadable
sensor, the clamp). VxD: `THERM_SET` applies, `THERM_GET` reports
(`vxd_settings_load` applies `FanMode`/`FanFixed` at `fan_start`).
*Done when:* on the fake card every rule has a test; in the VM `nvset
fan fixed 40` shows `therm: ... fan 40 %` within the slow-down period in
serial.log and `nvset fan show` reads the same; `fixed 20` is clamped to
27; a 3DMark2000 run at `fixed 27` logs the temperature peak (expect
< 60 C as on 2026-11-06, so the floor never engages) and `fixed 100`
is audible; the mode survives a reboot. *Needs:* the card on nouveau
(root helper exists), then the VM. *Parallel with M5:* yes (therm.c,
vxd/ioctl.c cases, api.h appended).

*Status 2026-11-09 (T4 written; rule-5 diff done on the card, not yet run
in the VM).* The owner changed the third mode: **do not control**
(NV50_FAN_VBIOS) puts the PWM back exactly as init found it (the
VBIOS's power-on 73 %, period 4155, duty 3033) and the tick no longer
touches the fan in that mode (no curve, no floor, no 90 C rule), and
unload leaves it there. Auto is the curve; fixed N is a floor under the
curve, raised to the VBIOS's minimum (27 %) by the VxD when it stores
(SETTINGS_SET reports it as clamped). The duty read at init is rounded
(73 %, nouveau truncates to 72). THERM_GET: the sensor read on the call,
duty, target, mode, the effective floor, vbios_duty, the curve; THERM_SET
a mode without storing (not used by the tab: SETTINGS_SET applies a
changed fan mode at once). The stored mode is applied at load. nvset
`fan auto|fixed N|vbios`, `nvset fan` prints THERM_GET. The tab's Fan
group: three radio buttons ("Do not control (card default, 73 %)" from
vbios_duty), the floor in an edit, a THERM_GET readout every second while
the page is shown. `nv50tool therm auto|fixed N|vbios [s]` runs it over
VFIO. Rule 5: STATUS.md 2026-11-09 (nouveau writes period 4166, we keep
4155; the duty formula and 0xe100 agree).

**T5 — The tab (VM).** `tab32/nv50cpl.dll` (new top-level directory,
like `hal32/`; MinGW; `tab32/Makefile` with the `check_imports` audit
against kernel32/user32/gdi32/advapi32/comctl32; `tab32/nv50cpl.rc`
dialog). From T1's skeleton: one page "nvlegacy" with groups
*Display* (scaling radio buttons; an *Output* combo box, disabled with
"native display only" until M5's output list exists in GET_INFO: auto /
DVI / VGA / clone), *Direct3D and DirectDraw* (vsync: application / on /
off; frame limit: none / 1/2 / 1/3 / 1/4 of the refresh rate, with the
sink's rate from `MODE_LIST`/`GET_INFO` shown as "60 Hz -> 30 fps"),
*Fan* (auto / fixed with a slider 27..100 / VBIOS; live temperature,
duty and target, 1 s timer; the curve's numbers in a tooltip), *About*
(nv50.drv version, VxD API, chipset, VRAM, the sink name and timing,
the display path). Apply = registry (advapi32), `NV50_ESC_SETTINGS`,
`SETTINGS_SET`, `THERM_SET`; OK = Apply + close; Cancel restores the
values read at `WM_INITDIALOG` (fan included: the live preview changes
the fan while the slider moves, Cancel puts it back). Every control
disabled with a reason when the path does not support it (VBE path:
scaling, output). The INF: the `shellex` registration T1 found, the
CLSID, `nv50cpl.dll` in `NV50.Copy`, the settings defaults;
`install/install.bat` copies the DLL and re-registers. *Done when:*
the tab appears after a clean INF install and after `install.bat`,
every control round-trips (set, Apply, reopen, reboot, still set) and
applies live where §2 says; the fan readout follows a 3DMark2000 run;
`gdibench soak 10` and `ddtest` pass with the tab open (the timer's
`THERM_GET` must not disturb anything); the owner uses it. *Needs:* the
VM. *Parallel with M5:* yes (new directory; the INF hunk is separate
from M5's MODES/outputs lines if M5 adds any).

*Status 2026-11-08 (T5 written on Linux, not yet run in the VM):*
`tab32/nv50cpl.dll` (`make win98`, `install/out/` with `nv50cpl.reg` and
`nv50cpl-remove.reg`), CLSID {3A5C76D8-D24B-4ED9-987B-3C4273421E6E}, one
page titled "GeForce" (230x190 DLU): *Display* (scaling none / centre /
full / aspect, output automatic / digital / analog / both as radio rows,
each output greyed unless GET_INFO `disp_outputs` offers it, the group
greyed when the native path is not up or nv50.drv does not answer
`NV50_ESC_SETTINGS`; a note line for SYSTEM.INI overrides), *Direct3D
and DirectDraw (full screen)* (vsync application / always on / always
off; frame limit none, 1/2, 1/3, 1/4 with the fps at the refresh from
SCANOUT_STATUS `frame_us`), *Fan* (greyed radios auto / fixed / VBIOS
and "not available yet" while THERM_GET answers ERROR_NOT_SUPPORTED; a
temperature/duty line once T4 serves it), *About* (VxD API, the page's
API, chipset, VRAM, display path and mode). No registry access in the
tab: Apply = SETTINGS_SET over the VxD's current copy (T2: the VxD
persists; only the controls the user changed go over the VxD's copy at
Apply), then `NV50_ESC_SETTINGS` on the display DC when scale or output
changed; a failed escape (nv50.drv has stored the old pair again) is
reported and keeps the sheet open (PSNRET_INVALID_NOCHANGEPAGE). After
a native failure this session (GET_INFO `disp_state` FAILED) the Display
group stays usable with "applies at the next start". Cancel has nothing
to undo (no live preview: the fan preview waits for T4). Reviewed
(Win32/COM, the escape's failure path) before registration in the INF;
the failure-path findings are in.
Initialize adds no page unless nv50core.vxd answers GET_INFO with API 8
(it also logs the data object's "Display Device"). Registration: the
INF's `NV50.Tab` (HKR `shellex\PropertySheetHandlers\nvlegacy` and the
HKCR class, `InprocServer32` = `nv50cpl.dll`, Apartment), `nv50cpl.dll`
in `NV50.Copy`; `devcopy.bat` and `install.bat` copy it. Imports:
kernel32, user32, gdi32 (check_imports `--only-dlls`); comctl32 still
bound with GetProcAddress (no export list). Log: `nv50cpl: ...` on port
0xE9.

**T6 — Output / clone control (after M5 merges; VM).** When M5's
`GET_INFO` lists outputs and `MODE_SET` takes one, the *Output* combo
box is enabled; `settings.output` goes into `mode_set_in` by
nv50.drv at every set and `NV50_ESC_SETTINGS` re-sets the mode (full
set: a routing change needs the supervisor) when it changes; the VBE
fallback is untouched. *Done when:* switching DVI / VGA / clone from the
tab shows the desktop where expected (capture card, the owner's
monitor, both) and the choice survives a reboot. *Needs:* M5 done, the
VM, the owner's monitor.

*Status 2026-11-08: replaced by the display policy* (docs/display-policy.md,
API 9): the Display group has the primary screen (port 1 / port 2 with
the screens' EDID names and signal types), the second screen (same
picture / off, with a note when it stays off), the scaling of each port
(digital screens only) and "Identify ports" (DISP_IDENTIFY, 3 s).
Settings `primary`, `secondary`, `scale1`, `scale2` (the registry
values of the same names; API 8's `scale` and `output` are no longer
read); SYSTEM.INI's `ScalingMode`/`Outputs` overrides are gone. Written
on Linux, not yet run in the VM.

**T7 — Gamma (optional, owner's decision; Linux then VM).** Core: the
LUT at every depth on the native path (`lut_ensure` always; the table =
the gamma ramp, or the palette through the ramp at 8 bpp; `nv50_disp_
set_lut` as now, double-buffered), `NV50_IOCTL_GAMMA_SET` (256 x RGB
u16, `nv50_gamma_set_in`), `nv50tool disp-set --gamma 1.4` checked on
capshot (a grey ramp's measured levels). nv50.drv: `C1_GAMMA_RAMP`
(`enable.c:357`) and `DDIGammaRamp` exported (vmdisp9x's signature,
VM9 `dibcall.c:183`), get/set through the VxD; DirectDraw's
`GammaControl` then works through GDI (D: `DDCAPS2_PRIMARYGAMMA` if the
runtime needs the cap on 9x; check in ddtest with
`IDirectDrawGammaControl::SetGammaRamp`). The tab: a brightness /
gamma slider per channel or one for all, persisted, applied at boot by
nv50.drv after the first set. VBE path: disabled (DESIGN.md's open
question on DAC writes in direct-colour modes stays open). *Done when:*
capshot measures the ramp, a game's brightness slider (Unreal
Tournament's) visibly works, the desktop ramp is back after a mode
change, a DOS-box round trip and a reboot. *Needs:* card (Linux), the
VM. *Parallel with M5:* core/disp (`native.c` LUT paths) is shared
ground with M5 only if M5 touches the LUT; coordinate.

**T9 — Anisotropic filtering (owner's request, 2026-11-08).** The TSC
already takes `D3DTSS_MAXANISOTROPY` (`hal32/d3d/texture.c` aniso); the
caps say `dwMaxAnisotropy` 1 because nothing tests it (rule 1). Add a
d3d8test/d3dtest check (a tilted textured plane, 1x vs 2/4/8/16x
compared against a reference pattern), then advertise up to 16x with
`D3DPRASTERCAPS_ANISOTROPY`; the tab's D3D group gets "application /
force 2x..16x" (the HAL raises the sampler's level when forced).
*Done when:* the check passes at every level and a game's distant
textures sharpen with the forced setting.

*Status 2026-11-09 (T9 written, not yet run in the VM).* Setting `aniso`
in reserved[0]'s slot (0 = the application's choice, 2/4/8/16; registry
value "aniso"; no layout change). The HAL raises LINEAR/ANISOTROPIC
minification to the forced level, POINT untouched (hal32/README.md). The
check: `d3d8test aniso` and `d3dtest aniso` draw a 128x128 floor (rhw 1
to 0.25; u one texel a pixel in every row; footprint ratio 2 at the
bottom to 32 at the top) textured with vertical stripes whose level 2
and up are grey, and measure the stripes' contrast (mean absolute
deviation of green per row) in four bands where the ratio is 2-4, 4-8,
8-15, 18-30: N x must beat 1x by 24 in its band, no level may lose
detail against the one below, 16x keeps 40 at the top where 1x keeps at
most 8, and MAXANISOTROPY 1 with ANISOTROPIC filters equals trilinear
exactly; d3d8test also forces 16x through SETTINGS_SET (equal to the
application's 16x; point minification unchanged). The caps (MaxAnisotropy
16, RASTERCAPS_ANISOTROPY, MIN/MAGFANISOTROPIC, not on cubes) are in a
commit of their own after the tests: reverted if the VM run fails. The
tab's D3D group has "Anisotropic filtering: Application's choice / 2x /
4x / 8x / 16x"; nvset `aniso app|2|4|8|16`.

**T10 — FSAA / multisampling (owner's request, 2026-11-08).** DESIGN.md
deferred it ("Multisampling"); the G92 does 2x/4x(/8x) with block-linear
multisampled surfaces and a resolve (Mesa nv50: `nv50_miptree` ms
layouts, `nv50_blit` resolve, `MULTISAMPLE_*` methods). Two halves:
(a) DX8 multisample types: render targets and depth with
`D3DMULTISAMPLE_2/4_SAMPLES` from CreateSurface, resolve on Present/Blt
to the primary, caps `MultiSampleTypes` only after a conformance check
(edge pixels of a rotated triangle against the expected coverage
averages, and the resolve); (b) forced FSAA from the tab for DX6/7/8
games that don't ask: the flip chain's back buffers (and Z) allocated
multisampled, resolved on Flip (the flip path in `hal32/flip.c` gains a
resolve blit before SCANOUT_BASE), with the VRAM cost shown in the tab.
Needs the card on Linux first (a resolve test in shader/tests/gpu or
nv50tool), then the VM. Larger than T0-T8 together; after T5 so the
tab can switch it.

*Status 2026-11-10:* planned in docs/plans/fsaa-plan.md (F0-F8); F0 done, the
code of F1-F5 written and building (`p6: fsaa:` commits), none of it
run: the card block is `build/shader-gpu msaa` (F1), the VM block
`nvset fsaa 4` + `d3d8test fsaa` + `d3dtest fsaa` + the usual runs
(F2/F3). The setting is `fsaa` (api.h, reserved[0] of API 9, no bump;
registry "fsaa"; nvset `fsaa app|2|4|8`; the tab's "Antialiasing
(FSAA)" combo with the cost line).

**T8 — Docs and close-out.** `docs/DESIGN.md` note for the owner's
living doc (the tab exists; settings key), `drv16/README.md`,
`hal32/README.md` (vsync/limiter/latest-wins, the single pending flip),
`vxd/README.md` (registry, settings, therm ioctls), `docs/environment.md`
(the key; `w9xreg.py` on `Software\nvlegacy`), docs/history/open-points-2026-11-13.md (close
"Flips always wait", "Fan control ... no ioctl", the tab item; add what
stays open), STATUS.md entries per step. *Done when:* the docs name
every setting, its default, where it lives and who reads it.

## 4. Risks and open questions

- **The registration key on Win98 SE** (§2.1): D, not V. T1 is cheap and
  first; the fallback (applet/EXE) keeps the track alive if desk.cpl on
  this build does not load per-adapter extensions.
- **The DX8 runtime's flag mapping** (IMMEDIATE -> `DDFLIP_NOVSYNC`,
  INTERVALn -> `DDFLIP_INTERVALn`): D; T3's first check logs it. If the
  runtime does not pass them, "application" equals "force on" for DX8
  and the tab's force modes are the only vsync control (still what the
  owner asked for).
- **Vsync off on the native path**: latest-wins keeps one UPDATE per
  frame, so EVO's queue depth does not matter; but `flip_wait_for`
  skipping means the GPU may draw into the buffer being scanned while
  the HAL's render-target shadow copy (`shadow_resolve`) runs: tearing
  only, no hang (I). Watch for `disp: ERROR` lines in serial.log during
  the vsync-off runs.
- **The fan floor and the VM's clocks**: the tick is a VMM time-out,
  which the M7 notes say can be starved during long ring-0 waits
  (OPENPOINTS §2 "the fan timer cannot tick meanwhile"); Fixed at a low
  duty makes that window matter more. Mitigation already in: the
  starved case leaves the duty where it was; a `fixed` below the VBIOS
  curve is impossible by construction. Record the longest observed tick
  gap (`therm:` log timestamps) in STATUS.md.
- **A live scale change and the hardware cursor**: the view-only UPDATE
  does not touch the cursor methods; the cursor is composed before the
  scaler (M8), so nothing moves. Check once in T2 (cursor over the
  pillarbox edge during `nvset scale`).
- **INF `0x00010001` DWORD flag on setupx** (D): if refused, strings.
- **Property page in a 16 KB-stack process**: the Control Panel runs the
  page in its own thread; no VxD call from the page may block for long
  (`THERM_GET` is a register read; `SETTINGS_SET` a copy; the escape's
  re-set is a mode set of a few hundred ms, acceptable on Apply).
- **Watcom C89 for the headers**: `settings.h` and the api.h additions
  are u32-only structs; `watcom-check` covers them.

## 5. Decisions for the owner

*2026-11-08: the recommendations below are adopted as defaults (main
session; the owner may override any of them): settings key 1, fan set 2,
vsync 3, gamma after T5 (4), fallback order .cpl then Start-menu EXE (5),
one page with four groups (6). Order of work: T0 and T3 once M5 has
merged (api.h), T1 and T5 when the VM is free, T4 after the rule-5 fan
dump.*

1. **Settings key**: `HKLM\Software\nvlegacy\nv50` (recommended, §2.6)
   rather than the display class key; SYSTEM.INI keeps only
   `NativeDisplay` and `DisplayRelease`.
2. **Fan modes offered**: Auto / Fixed N % (floor rule) / VBIOS
   (recommended set, §2.4); no mode may go below the VBIOS's minimum
   duty or turn the fan off.
3. **Vsync "application" as the default** (honour the game's choice),
   with the force modes as overrides; the fps limiter as a ceiling that
   also applies with vsync off.
4. **Gamma (T7)**: in this track, or after stabilisation? It is the one
   step with new display-engine work (the LUT at every depth) and a
   DDI export; recommended after T5 if time allows, since a working
   brightness slider is what games expose.
5. **Fallback if T1 finds no per-adapter extension on this Win98**: an
   applet in Control Panel (`.cpl`) or an EXE in the Start menu.
6. **Tab layout**: one page with four groups (recommended, fewer
   round-trips) or one page per topic.

## 6. Reviewers

Fable reviews for T0 (the settings ABI and the block layout, before M5
and this track both touch api.h), T3 (the flip state machine: latest-
wins, the divider, the time fallback; the same reviewer as H5's take
point if possible) and T4 (the floor rule and the clamps against the
nouveau dump). The tab's COM skeleton (T1/T5) gets a Win32 review for
ANSI/COM correctness (reference counting, `DllCanUnloadNow`, the page's
`PROPSHEETPAGE` callback) before it is registered in the INF.
