# nv50.drv: design

The reference for `drv16/`, Windows 98's 16-bit display driver for the
card: how it sits on the DIB engine, what it draws on the GPU and how it
stays in step with the CPU, how it sets modes on the VBE and the native
path, how it hands the display to DOS boxes, and the hardware cursor,
gamma, settings and DirectDraw hooks. `README.md` has the file list and
how to build and try it; `FORKED.md` what came from vmdisp9x;
`ddi16/SOURCES.md` how the 16-bit DDK headers were written and checked.
The runtime's side of the same calls (GDI, USER, the DIB engine, the
VDD) is in `docs/ddi/runtime.md` sections 11 to 13; the display engine
behind the native calls in `core/disp/design.md`.

## 1. Shape of the driver

nv50.drv is a DIB-engine (DIBENG) minidriver: Windows' DIB engine draws
everything in software into the framebuffer, and the driver takes over
what is worth taking on the GPU. It is forked from vmdisp9x's display
driver (itself built on Michal Necasek's boxv9x; MIT, notices kept in the
forked files, `FORKED.md`). The 16-bit DDK headers are written fresh in
`ddi16/` and checked against vmdisp9x's DDK headers by `make
drv16-check`; vmdisp9x's resources (`res/*.c`: configuration, colour
table, font descriptions) are Necasek's own C and are forked.

The framebuffer GDI and the DIB engine draw into is a selector over the
VxD's BAR1 mapping of the scanout window (`init.c`, GET_INFO `bar1_lin`);
its base moves with the framebuffer's VRAM offset (`fb_rebase`:
`deBitsOffset` stays 0).

## 2. Talking to the VxD

`nvvxd.c`: DriverInit finds nv50core.vxd's protected-mode API entry with
`INT 2Fh AX=1684h BX=4E35h` and far-calls it with the api.h code in EAX
and 16:16 pointers to the in and out structures in ECX and EDX
(`vxd/design.md` section 2). GET_INFO must answer the driver's
`NV50CORE_API_VERSION`, a chipset and a BAR1 mapping, or DriverInit
fails. No call into the VxD runs at interrupt time (`nvvxd_busy` marks a
call in progress for the logging path).

## 3. The GDI channel

`accel.c`. The driver opens one channel through the VxD (CHAN_CREATE,
which also brings up the engines on first use), gives each region a DPMI
selector (a 64 KiB pushbuffer, the IB ring of 512 entries, the control
page, the fence page) and writes the methods itself with `pushbuf/pb.c`
and `pb_nv50.c`, compiled 16-bit: no VxD call per operation. Kicks write
IB_PUT in the control page; waits read the channel's REF there (`pb_ref`).

- **What runs on the GPU.** `accel_bitblt` takes every ROP3 whose source
  is the screen or absent: solid and pattern fills, screen-to-screen
  copies, every brush except transparent hatches. The rest (text, small
  fills, memory-to-screen blits, stretches) stays in the DIB engine, which
  writes through the write-combined BAR1. SaveScreenBitmap copies into
  off-screen VRAM below the visible screen (unless a DirectDraw flip chain
  holds that VRAM). Every operation is identical to the DIB engine's
  pixel for pixel at 8, 16 and 32 bpp (`gdibench check`, all 15 modes of
  `gdibench matrix` with 0 pixels off, reference VM, 2026-11-02).
- **Asynchronous.** An operation is kicked and the driver returns.
  `accel_busy` records outstanding work; something waits for the GPU only
  before the CPU touches the screen: the DIB engine's `deBeginAccess`
  (`enable.c` calls `accel_sync`), the software cursor (MoveCursor,
  SetCursor, CheckCursor, which USER may call from the mouse interrupt),
  mode sets, the DOS box and Disable.
- **The software cursor** (the VBE path): the cursor lives in the
  framebuffer, so each operation brackets itself with
  `DIB_BeginAccess`/`EndAccess` CURSOREXCLUDE and waits before EndAccess
  only if the cursor's last rectangle intersects the operation. With the
  hardware cursor (section 9) none of this runs.
- **Waits** (CLAUDE.md rule 7): a spin of 5000 REF reads (an operation
  normally ends within microseconds), then up to about 2 s of them, then
  a short FENCE_WAIT that cannot succeed, issued so that the core logs
  PGRAPH and PFIFO at its timeout (`accel.c` `long_wait`). After that, acceleration is switched off for good,
  the last operation goes to the log, and the driver carries on in
  software. A self-test (a fill and overlapping copies, read back) runs
  after every mode set and DOS-box return; a failure switches
  acceleration off. It draws into the top left 256 x 6 pixels of the
  picture on show, and the CPU writes black over them before the result is
  judged or logged, also when it fails: GDI does not repaint under a
  full-screen game.
- **Interrupt-time safety.** The cursor entry points never call the VxD
  and change no 32-bit register state: `pb_rd32_16`/`pb_wr32_16` (inline
  assembly in `pushbuf/pb.h`) do one 32-bit load or store each with the
  work in ECX, saved and restored, because 16-bit code running at
  interrupt time must not change the upper halves of registers belonging
  to the 386 code it interrupted (a first version that used EAX/EDX hung
  Windows at random after a DOS box). The control area takes only 32-bit
  accesses: split 16-bit stores to IB_PUT made the pusher fetch IB entries
  never written (`docs/toolchain.md` "16-bit code that talks to the GPU", `docs/hw/bringup.md`).
- **Measured effect** (`gdibench`, reference VM, 2026-11-02): scrolling
  1400 times and PATINVERT 550 times faster than the DIB engine, large
  fills twice; BAR1 write-combining makes the CPU
  path (text, small fills, memory to screen, stretches) 10 to 29 times
  faster. `gdibench soak 60`: 2.9 million operations, 59 checks, 5 mode
  switches, all clean.
- **Ordering with DirectDraw**: the GDI and DirectDraw channels are
  ordered only by waits on each other's fences (the GDI channel's last
  fence is published in the DirectDraw block, section 12).

## 4. Modes on the VBE path

`vbe.c`: INT 10h through DPMI's "simulate real-mode interrupt" (INT 31h
AX=0300h) with one 1 KiB DOS-memory buffer (`GlobalDosAlloc`): 4F00 and
4F01 for the list, 4F02 with the linear-framebuffer bit 0x4000 and the
keep-memory bit 0x8000 (the BIOS's clear is trapped write by write under
passthrough), 4F06 when the BIOS's pitch is not a multiple of 64 bytes
(the 2D engine needs it), 4F07, 4F09, the text mode. The VxD has no INT
10h. A VBE set that keeps GDI's globals (a DOS box's return, a settings
fallback) asks 4F06 for the pitch GDI draws with, which after a native
mode is the native table's. The VBE path takes the BIOS's default
refresh and cannot choose a scaling (the VBIOS stretches), and has no
gamma. `FallbackMode` takes the largest offered mode inside the requested
one when the VBIOS's list shrank (it depends on what is plugged in at
POST).

**A refused return** (`SDM_PARTIAL`, `vbe_partial`): when the VBIOS
answers 014F to the desktop's mode at a DOS box's return, or has dropped
it from its list, nv50.drv reads its list again into a copy of its own (the
driver's list and the pointers into it stay), logs it, and sets the
largest mode the VBIOS still offers inside the desktop at GDI's depth.
4F06 then gives it the pitch GDI draws with, so the display shows the
desktop's top-left part: "PARTIAL DESKTOP" in the log names both modes
and says that a restart brings the whole desktop back. The screen report
keeps the desktop's size and pitch. In the VM the VBIOS lists nothing
above 800x600 from its second mode set after the boot on
(`docs/hw/display.md` "Mode sets"), so a 1024x768 desktop shows its
top-left 800x600 after a DOS box. A live mode change the VBIOS refuses
is not caught: Enable fails and Windows sets the old mode again
(`docs/ddi/runtime.md` 12). The same fallback follows a native give-up
at a DOS box's return, after the retry of section 5.

## 5. Native modes

When nv50core.vxd's display engine has modes to offer
(`NV50_COREF_NATIVE_DISP`), the modes come from it:

- **DriverInit** asks MODE_LIST after building the VBE list (which stays
  the fallback) and, when the VxD's probe found the ROM and a screen,
  offers its fixed table (640x480 to 1920x1200 at 8/16/32 bpp) to GDI as
  `modelist` (`modes.c` `native_init`).
- **SetDisplayMode** calls MODE_SET (`native_set`) with the settings'
  display policy and the refresh Display Properties chose (DISPLAYINFO),
  and takes the pitch (a multiple of 256 bytes) and the framebuffer's
  VRAM offset the VxD answers. If the VxD refuses or the set fails, the
  driver logs `NATIVE SET FAILED` and runs the VBE 4F02 path.
- **Before a set of another mode** (`SDM_FULL`) `clear_picture` writes
  black over the new picture's memory. MODE_SET clears nothing, and the
  old picture would show in the new size and depth until GDI paints. A
  settings change keeps the picture: nobody repaints after it.
- **After a fallback** a DOS box's return (`RestoreDesktopMode`) and a
  settings change (the settings escape, section 11) ask MODE_SET again
  first (`SDM_RETRY`, `native_retry`), when the native table's pitch for
  the desktop mode is the one GDI draws with: after a fallback mid-session
  it is (the VBE set asked 4F06 for it), after one at the start the
  VBIOS's may differ (800x600x32: 3200 against 3328), and the VBE path
  stays, logged. A set that comes up moves the desktop back to the native
  base through the same tail as every set (`fb_rebase`, `dd_fb_changed`,
  the cursor, the screen report). `ERROR_NOT_SUPPORTED` (a final give-up,
  or the core's two retries after give-up B used, `core/disp/design.md`
  16) ends the asking until Windows restarts, and at a settings change
  the VBE mode up stays untouched then (`SDM_VBEUP`). Both ways brought
  the native path back after a forced give-up in the reference VM: the
  DOS box's next return, and `NVSET scale1 full` with the desktop on the
  VBE path (`DispTest` 0x0102, card B, 2026-12-03).
- **At the start** (and at every Enable) a SetDisplayMode that fails is
  not yet the end: when the core gave the native path up with give-up B
  (`native_failed`, not `native_final`) PhysicalEnable asks MODE_SET once
  more (`SDM_RETRY`, the core's retry, without the pitch check, since a
  full set gives GDI the pitch of the mode it sets) before Enable fails. Every set of the desktop's size and depth is tried
  then: the native set with the core's ladder and its safe set, the VBE
  set, the native set once more.
- **The settings** (the display policy, `docs/display-policy.md`): the
  primary port (1 to 3), the second screen and each port's scaling come from the
  VxD (SETTINGS_GET, `init.c` `settings_get`, at DriverInit and before
  every native set); the VxD keeps them in the registry and the tab and
  nvset change them.
- **Before the VBIOS gets the display**, `native_release` parks the
  engine (MODE_RELEASE with the `DisplayRelease` policy): in SwitchToBgnd
  for a full-screen DOS box and in PhysicalDisable before Disable's text
  mode. `RestoreDesktopMode` sets the mode again through MODE_SET, which
  initialises the engine anew.
- **SYSTEM.INI `[display]`** keeps the engineering switches, editable
  from Safe mode: `NativeDisplay=0` forces the VBE path (the escape when
  the desktop stays dark), `DisplayRelease=1..3` (1 full, 2 leave, 3
  fini; default 2; an out-of-range value is leave), and the test switch
  `StartTest` (1 DriverInit fails, 2 Enable fails, 3 the API check
  fails, `docs/testing.md` 2.3). SYSTEM.INI's `ScalingMode` and
  `Outputs` of API 8 are not read since API 9.

## 6. Mode validation

The INF lists a superset of modes. `ValidateMode` (export 700) and
`IsModeOK` accept what the current list offers; on the native path that
is what the primary screen can take (MODE_LIST's `NV50_MODEF_FITS`,
computed from its EDID or the no-EDID cap: `native_verdicts`).
`FallbackMode` starts in 640x480 at 60 Hz when the stored mode does not
fit the primary (another monitor, the other port).

## 7. Palettes

The 9x runtime sets the primary's palette through DDRAW16 and the display
driver whatever the HAL offers, so the speed is made in `SetRAMDAC`
(`palette.c`): one PALETTE_SET loads up to 256 entries (the DAC through
the display engine's mirror on the VBE path, the head's LUT natively)
instead of 768 trapped port writes; the VGA DAC ports stay the fallback.
At 8 bpp the palette is reloaded after every mode set and DOS-box
return.

## 8. DOS boxes and Disable

`scrsw.c`, `sswhook.asm` (the INT 2Fh 4001h/4002h hooks):

- **SwitchToBgnd** (a full-screen DOS box): reports the screen not
  Windows' (SCREEN_SET) first, waits for the GPU, discards the
  SaveScreenBitmap copies and parks the native display with
  MODE_RELEASE. With the VxD's mini-VDD the engine is released already
  (before the VBIOS's mode set) and the call answers "released already"
  (`vxd/design.md` "The mini-VDD"); without it the VBIOS has taken the
  core channel by then and nothing is pushed.
- **SwitchToFgnd** runs `RestoreDesktopMode`: the desktop mode set again
  (a native MODE_SET re-initialises the engine, and after a fallback the
  native path is asked again first, section 5. A VBE set the VBIOS
  refuses falls back to the desktop's top-left part, section 4), the
  palette reloaded at 8 bpp, the GDI channel's self-test run again.
- **PhysicalDisable** (text mode at exit, shutdown, a driver change)
  releases the engine first.
- **Screen reports** (SCREEN_SET, for the OpenGL driver's swaps): not
  Windows' first thing in SwitchToBgnd, in PhysicalDisable and before
  every mode set; Windows' with the mode after every set that succeeded.
  SwitchToFgnd reports nothing itself (its mode set does).

The windowed DOS box is the VDD's own work; the driver takes no part.

## 9. The hardware cursor

`hwcur.c`, on the native path:

- **SetCursor** hands USER's CURSORSHAPE to the VxD (CURSOR_SET), which
  converts it and shows it with the display engine's cursor (every shape
  up to 64x64, inverting pixels included; `core/disp/design.md` section
  11). The DIB engine gets a NULL shape, so it draws no cursor, and
  `accel.c`'s CURSOREXCLUDE brackets and cursor waits are skipped
  (`hwcur_active`). A shape the VxD declines (larger than 64x64, no
  cursor channel) goes to the DIB engine, for that shape only.
- **MoveCursor** runs at mouse-interrupt time and makes no VxD call: it
  writes the cursor channel's user page through a DPMI selector made at
  the mode set over GET_INFO `curs_lin` (wait for FREE >= 4 for at most
  2000 reads, the image's top-left with the hot spot subtracted, UPDATE).
  Nothing is allocated and no lock is taken.
- A mode set or release turns the page writes off first; the set turns
  them on again with the shape the VxD kept and re-sends the last
  position.
- The VBE path keeps the software cursor throughout.

Log lines: `hwcur: ...` (the reason when a shape goes to software: 1
size, 2 format, 3 no channel).

## 10. Gamma

`palette.c` `DDIGammaRamp` (export ordinal 32, as vmdisp9x has it; `C1_GAMMA_RAMP` as in vmdisp9x's `ddk/gdidefs.h`). On the
native path Enable sets `C1_GAMMA_RAMP` in GDIINFO, and GDI's
SetDeviceGammaRamp/GetDeviceGammaRamp call `DDIGammaRamp(lpDev, fGetSet,
lpRamp)` with the ramp as WORD[3][256] (red, green, blue). Set copies it
into GAMMA_SET, get answers from GAMMA_GET: the VxD keeps the ramp and
loads it into the heads' LUT, keeps it across a mode set while the
program that set it holds video memory, and otherwise puts the identity
back at a mode set and a release (`core/disp/design.md` section 10). DirectDraw's IDirectDrawGammaControl and Direct3D 8's
SetGammaRamp end in this DDI on Win9x (`gammatest`, reference VM,
2026-11-10; `docs/hw/display.md` "The LUT: palette and gamma"). The VBE
path sets no `C1_GAMMA_RAMP`.

## 11. The settings escape

`ExtEscape(NV50_ESC_SETTINGS)` (0x4E3A, no data; also answered by
QUERYESCSUPPORT) is how the tab and nvset make nv50.drv apply changed
settings (`modes.c` `native_settings`):

- nv50.drv reads the settings again. When the display policy (primary
  port, second screen, scaling) differs from the mode up, it sets the
  same mode again with it, the full mode set SetDisplayMode does after a
  DOS box (there is no view-only path). With the same policy it asks
  DISP_RESCAN and sets the mode again all the same when the screens
  changed and the second screen is on.
- It returns 1 + `NV50_ESCS_*` bits (`nv50drv.h`): RESET (the mode was
  set again), NOTNATIVE (the VBE path: the policy does not apply),
  NEXTBOOT (the new primary cannot take the desktop mode: MODE_SET
  answered `NV50_ERR_RANGE` with nothing touched; the desktop stays with
  the old values, the new ones stay stored and apply at the next start,
  in 640x480 at 60 Hz if needed).
- On failure the old values are stored in the VxD again (SETTINGS_SET, so
  the next boot does not take the failing ones) and set again: -1
  natively (SETTINGS_GET failed, or the core refused the new values
  before touching the engine), -2 on the VBE path (the set failed in the
  display engine and the core gave the path up: GET_INFO's `disp_state`
  FAILED, so the old values go straight to the VBE path instead of a
  retry).
- On the VBE path after a failed native set the escape asks for the
  native path again with the stored policy (section 5) and repaints: RESET
  when it came back, else NOTNATIVE.

The other private escapes (0x4E35-0x4E39: ACCEL, COUNT, LOG, TRAP,
DISPSTART) serve the test tools (`gdibench`, `dispprobe`); OPENGL_GETINFO
(0x1101) names the OpenGL ICD (`NV50GL`) to OPENGL32.DLL
(`docs/ddi/runtime.md` section 15a).

## 12. The DirectDraw hand-off

`dd.c`: DirectDraw talks to the display driver through
`Control(DCICOMMAND)` with a DCICMD (`hal32/ddi/ddhandoff9x.h`).
nv50.drv keeps DDRAW16's `SetInfo`, names the 32-bit HAL
(`NV50HAL.DLL`, entry `DriverInit`) and gives it a 16 KiB shared block,
allocated once with DPMI 0501h (it lands in the shared arena) with an LDT
selector over it. At every mode set `dd_fb_changed` writes the
framebuffer's flat address, window and VRAM offset into the block (also
for a native-to-VBE fallback in mid-session; on the VBE path the HAL gets
only the first 16 MiB for flip chains); the block also carries the GDI
channel's control page and last fence, the DirectDraw channel's id,
control page and `struct pb` (it outlives the DLL), and the flip-chain
flag that keeps SaveScreenBitmap out of the window. While a flip chain
exists nv50.drv counts its BitBlt and ExtTextOut calls onto the screen
(`dd_screen_drawn`, called from `accel.c`) in the block's
`gdiScreenDraws` (block version 5): the screen's memory is then the
chain's buffer at offset 0, and the count tells the HAL that GDI's
picture is newer than a Direct3D shadow of it (`hal32/design.md`
section 13, "The GDI check"). Only GDI's own thread changes it; the HAL
only compares. The HAL's side and the block's layout: `hal32/` and
`docs/ddi/runtime.md` section 2.

## 13. Logging

`dbgprint.c`: `dbg_printf` lines go to port 0xE9 (QEMU's debugcon,
`$VM_DIR/debugcon.log`), which works from ring-3 16-bit code in the
System VM, or into nv50core.vxd's log ring (LOG_WRITE) on a PC, as the
VxD's `LogTo` decides (`vxd/design.md` "Logging"). The log buffer's
linear address is taken from `GetSelectorBase` at every line, because
DGROUP moves after DriverInit (`docs/ddi/runtime.md` section 11). The VxD's own lines go
to the ring and, in the VM, to COM1. Every mode-set step logs (`native_set:
...`, `settings: ...`, `hwcur: ...`, the first `DDIGammaRamp: ...`
lines).

**The start report** (`dbg_start_report`, `init.c`, `modes.c`): nv50.drv
logs one line about its start, `start: OK WxHxB on the native path` (or
`VBE path`) after the first PhysicalEnable that worked, or `start:
FAILED <where>: <why>` before DriverInit returns 0 (the VxD missing, its
API version another, no modes, no framebuffer selector) and before Enable
fails (the mode, the native set's state and MODE_SET's answer, the VBE
mode tried and the VBIOS's answer). The line goes where every line goes,
and nv50core.vxd keeps it in the registry for the next boot
(`vxd/design.md` 6): the VxD takes every LOG_WRITE whose text begins
with `nv50drv: start: `, so where the lines go to the port (the VM) a
copy is sent with LOG_WRITE. A failure before the VxD answers stays in
the log only. A failed live mode change (ReEnable) is not reported: Windows
sets the old mode again (`docs/ddi/runtime.md` 12).

## 14. Toolchain rules

`docs/toolchain.md` has the evidence; the rules that shape this code:

- **No `__segname("_TEXT")`**: vmdisp9x's
  `extern char __based(__segname("_TEXT")) *pText` leaves, with Open
  Watcom 2, a fixup into a segment the NE table does not have, and
  KERNEL refuses the module before DriverInit (BOOTLOG.TXT: `LoadFail =
  ... Failure code is 0000`). The code selector comes from a far function
  pointer. The build runs `tools/gen/check_ne.py check --min-expver 4.0`
  on nv50.drv after `w9xfix.py expver`; `make watcom-check` keeps the
  toolchain fact under test (`docs/toolchain.md` "16-bit NE fixups").
- **A version string of an even length ends in an explicit `"\0"`**
  (`res/display.rcv`, `res/nv50.rc`): wrc drops the NUL of such a string
  and Windows then finds no version in nv50.drv; check_ne fails the build
  on it (`docs/toolchain.md` "16-bit version resources").
- **`pb.h` in the 16-bit small model has near pointers**: the GDI
  pushbuffer is written through far pointers (`PB_FAR`), each region one
  64 KiB selector (`docs/toolchain.md` "The 16-bit headers").
- **16-bit inline assembly addresses statics only**: Watcom's 16-bit
  register convention keeps parameters in registers, which `_asm` cannot
  name (`nvvxd.c`, `vbe.c`; `docs/toolchain.md` "16-bit inline assembly").
- If the driver logs nothing at all, read BOOTLOG.TXT first: in 16
  colours Windows loads vga.drv instead, and a refused module never runs
  a line.
