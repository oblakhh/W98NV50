# Plan: robustness against the failures a player meets

The plan for a robustness pass over the failures a player of nv50-legacy
can run into outside a game's own rendering: a start that fails, a mode
set that fails, the way back from a full-screen DOS box, a screen pulled
while Windows runs, a game killed, a gamma ramp that goes away, a channel
that hangs. It takes the open items of `docs/open-points.md` listed in
section 1 and says for each what fails, what the code and the documents
show of the cause, what the driver can change, what stays Windows' or the
VBIOS's, and how it is tested. Section 8 orders the work into steps an
agent can carry out one at a time. It is written for the owner, who
agrees the scope and decides the questions of section 11, and for the
agents who carry out the steps. Roadmap item 1 (stabilisation and
compatibility) is its frame.

Written 2026-12-03 from the code at 83a0e54 and the documents, without
the card, the VM or a build. Markers: **V** verified by reading the code
or the document named, **M** measured (the evidence named, usually in the
reference document), **I** inferred, **RQn** a question a probe step
answers (section 6). The owner decided questions 1 to 4 on 2026-12-03
(section 11.1, folded into the sections and steps they touch), questions
5 to 7 are open (section 11.2).

Read first: `CLAUDE.md` (rules 3, 5 and 7 and the documentation rules),
`core/disp/design.md` sections 12 to 16, `docs/hw/display.md` "Mode
list", "Mode sets", "Recovering a wedged engine", "What survives the VM's
POST" and "Not understood", `drv16/design.md` sections 4, 5, 8 and 10,
`docs/ddi/runtime.md` sections 2, 10, 11 and 12, `hal32/design.md`
sections 1, 3, 4 and 9, `vxd/design.md` sections 3, 5, 7 and 13,
`docs/hw/bringup.md` "Known gaps", and the plan this one continues,
`docs/history/plans/display-recovery-plan.md` sections 13 to 15.

## Contents

1. Scope and summary
2. Display
3. Killed programs
4. Gamma
5. GPU core
6. Questions for the probes
7. Tests
8. Steps
9. Risks
10. Not planned, and the limits that stay
11. The owner's decisions and open questions

## 1. Scope and summary

The items, with the short names the plan uses (their full text is in
`docs/open-points.md`, in the section named):

| Id | Item | Section of open-points |
| --- | --- | --- |
| D1 | One failed start leaves Windows on vga.drv | Display |
| D2 | A native mode set that fails twice ends dark | Display |
| D3 | After a give-up the native path stays off until Windows restarts | Display |
| D4 | Give-up C's log line names the wrong state | Display |
| D5 | The VBE path's way back from a full-screen DOS box can fail (and "OpenGL across a DOS-box switch on the VBE path", which waits on it) | Display, VxD and DOS boxes |
| D6 | An analog screen pulled while it shows the desktop stays listed | Display |
| D7 | After the PDISPLAY reset only the VBIOS's POST brings the picture back | Display |
| P1 | The HAL's own records of a process nobody cleans up after | DirectDraw and Direct3D |
| P2 | TerminateProcess inside DirectDraw wedges DDRAW.DLL's other clients | Windows runtime |
| P3 | A killed owner with an interrupt pending costs the next boot minutes | VxD and DOS boxes |
| P4 | Motorhead after a kill | Applications |
| G1 | A game's gamma ramp is lost at a D3D8 Reset or a DirectDraw mode change, with question 26 (the ramp at release) | DirectDraw and Direct3D, Windows runtime |
| C1 | Channel teardown drains only PFIFO | GPU core |
| C2 | Interrupts held off for long stretches | GPU core |
| C3 | Fence waits spin | GPU core |

In short:

- **The display items are one chain** (section 2.1). A native set that
  fails twice ends in give-up B, which leaves an engine without a mode.
  The VBIOS refuses a mode set on such an engine (M, the test PC), so
  nv50.drv's VBE fallback fails too. At a DOS-box return the desktop then
  stays dark, at Windows' start Enable fails, and Windows goes to vga.drv
  for good (I: the chain from D2 to D1 is not observed end to end). The
  VBE fallback also has nothing to set for a desktop the VBIOS does not
  list (V: 1920x1080 and 1920x1200, and every mode above 800x600 once its
  list has shrunk). The plan breaks the chain in three places: the native
  path is tried again after give-up B (D3), give-up B ends in a state
  the VBIOS takes or in a native set of a safe configuration (D2), and
  the DOS-box return and Enable fall back to a mode that is set rather
  than to nothing (D5, D1).
- **Two probes come first**, because the causes are not known: a trace
  of what the VBIOS reads before it answers 014F (QEMU's trace of the
  card's register window, the method of 2026-11-01), and Windows'
  reaction to each way a display driver can fail to start.
- **Killed programs**: the HAL's part is right (M, `haltest`). DDRAW.DLL's
  wedge and the mode a killed game leaves are the runtime's. The driver
  can show the desktop instead of the dead game's last frame, and reclaim
  its own records if a census finds any left over. The census comes
  first.
- **Gamma**: every native mode set loads the identity. The fix keeps the
  ramp across a native mode set while the program that set it holds
  video buffers, and the desktop gets its normal ramp back when that
  program ends (rule K2, the owner's decision of 2026-12-03), after a
  probe of what the runtimes send around SetDisplayMode, Reset and
  Release (question 26).
- **GPU core**: C2's failing-channel case (up to 10 s in ring 0 with
  interrupts off) is bounded in this pass, C1 is measured on the card and
  closed by a PGRAPH wait or as harmless, C3 is not a robustness risk and
  stays (section 5.3).
- **No api.h change is planned** (rule 3). The owner is needed for two
  sessions: one at the test PC (screens pulled, card A's VBIOS, a reset
  by the button), one at the reference host's card under Linux (the
  PDISPLAY reset, the DVI-I hotplug pin).

## 2. Display

### 2.1 The chain as the code runs it

What happens today when the native path fails (V, `drv16/modes.c`,
`core/disp/native.c`):

1. nv50.drv's `SetDisplayMode` calls MODE_SET. The core's ladder (rungs
   0 to 2) ends in a give-up when the sets keep failing
   (`core/disp/design.md` 16). A whole MODE_SET with the ladder takes up
   to 30 s of ring 0 (section 15 there).
2. Give-up B (the engine alive, the sets fail): fini, an init without a
   mode, the cursor channels down, released LEAVE. The core's state is
   FAILED and stays so for the session: `nv50_native_avail` is false and
   every later MODE_SET answers `NV50_ERR_UNSUPP`.
3. nv50.drv logs `NATIVE SET FAILED`, switches `modelist` to the VBE
   list and calls 4F02h for the same mode. When the mode is not a VBE
   mode it returns 0 at once. `native_failed` is written and never read:
   the lock-out is `native_active` and the core's state.
4. After give-up B the VBIOS's 4F02h answers 014F, with all three forms
   of `DispFallback` on the test PC, and with the FULL release in the VM
   (M, `docs/hw/display.md` "Recovering a wedged engine", 2026-11-08,
   2026-11-14, 2026-11-15).
5. `SetDisplayMode` returns 0. From `RestoreDesktopMode` (a DOS-box
   return) the log says "SET FAILED: the desktop may be dark" and nothing
   else is tried. From `PhysicalEnable` (Windows' start, a live mode
   change through ReEnable) Enable fails.

### 2.2 D4: give-up C's label

**What fails.** When give-up B's re-init fails, `native_give_up` turns
the give-up into C and logs "give-up C: the core channel is busy for good
(0x610200 ...)", and its last line takes `rung_name(GIVE_UP_C)`, "give-up
C (busy for good)", although the engine reads idle (M, `nv50tool
native-set --fail-init 3`, card B, 2026-11-15, and V, `native.c`).

**Fix.** Give-up C keeps its two causes apart: busy for good (E5, the
present text) and "B's re-init failed, the engine idle" with its own
label in both lines. The rest of the path is unchanged.

**Tests.** `core/tests/test_native.c`: the give-up B case with
`fail_init` covering B's init checks the new line with `fake_log_count`
and that "busy for good" does not appear, the E5 case keeps its text. On
the card, when a card slot is there anyway: `nv50tool native-set
--fail-init 3`.

### 2.3 D3: the native path after a give-up

**What fails.** After give-up B the session stays on the VBE path with
its limits (no gamma, no scaling choice, the software cursor, flip chains
capped at 16 MB, and D5's way back), although the engine would take a set
again: give-up B's own init without a mode works, and fini, init and set
recovered E6 and E7 eight times of eight (M, `docs/hw/display.md`
"Recovering a wedged engine").

**Cause** (V). The core makes every give-up final for the session, and
nv50.drv never asks again.

**Fix.**

- The core: after give-up B (not A, not C) a later MODE_SET is accepted
  and runs the ladder once more, at most twice a session, then the
  native path is off until Windows restarts (the owner's decision,
  2026-12-03, section 11.1), each retry logged as an error with its
  count. A retry that ends in a give-up again counts. Give-up A (the handover
  never answered) and C (busy for good) stay final. The state stays
  FAILED until a retry succeeds, so DISP_RESCAN and the tab behave as
  today meanwhile.
- nv50.drv: keeps its native list after a fallback and, at a DOS-box
  return (`RestoreDesktopMode`) and at a settings change
  (`native_settings`), tries MODE_SET first when the session started on
  the native path. The core's answer decides: `NV50_ERR_UNSUPP` means
  final, and nv50.drv stops asking. A retry goes ahead only when the
  native table's pitch for the desktop mode equals the pitch GDI draws
  with (`wScreenPitchBytes`): after a fallback mid-session that holds,
  since the VBE set asked 4F06 for the native pitch (V, `SetDisplayMode`),
  but a session that fell back at its start draws with the VBIOS's pitch
  (800x600x32: 3200 against 3328). Otherwise the VBE path stays, logged.
  The switch back goes through the same `mode_is_set` tail as today
  (`fb_rebase`, `dd_fb_changed`, the cursor, the screen report).
- No new ioctl, no new state value: the core's answer to MODE_SET
  carries it.

**Outside the driver.** Nothing.

**Tests.** `test_native`: give-up B, then a MODE_SET that the fake card
completes (state UP), two failed retries then `NV50_ERR_UNSUPP`, give-up
A and C refused at once. VM: `DispTest` kind 1 count 2 (two failed sets)
armed before a DOS-box round trip (`tools/vm/dosbox-rt.sh`): the return
falls back (a picture or not, D2 decides), the next round trip's return
is native again, every later MODE_SET 0. Then `tools/vm/gates.sh` and
`gltest swap:mode`.

### 2.4 D2: a native set that fails twice ends dark

**What fails.** Step 4 of 2.1: the VBE fallback's 4F02h answers 014F
after give-up B, so the desktop is dark (a DOS-box return) or Enable fails
(the start). It also fails, whatever the VBIOS does, for a desktop the
VBIOS does not list: the native table goes to 1920x1200, the VBIOS's list
stops at 1600x1200 (V, `drv16/design.md` 5, `docs/hw/display.md` "Mode
list").

**Cause.** What 4F02h checks before it answers 014F is not known
("Not understood"). Known (M): the VBIOS takes over an engine with a mode
up (every DOS box) and refuses ours without a mode, running or
deactivated. A QEMU trace of the ROM during a stuck POST (2026-11-01,
with `x-no-mmap`) recorded its accesses to PMC, PFB and PTIMER through
the card's I/O window (BAR5), its PDISPLAY accesses and bursts of reads
of the VGA CRTC registers CR22 and CR4B (`docs/hw/card.md` "POST and
reset behaviour"), so a trace of a refused 4F02h is within reach (RQ1).

**Fix**, chosen by what S2 finds (the cheaper one that gives a desktop in
the VM is built):

- (a) **Give-up B leaves what the VBIOS checks.** If the trace shows the
  4F02h reading a head's armed mode, an attached output or a VBIOS
  scratch value and stopping on what our init leaves (head 0 at the
  placeholder raster `00050008`, SOR 0), give-up B's re-init leaves
  that state (a raster on head 0 with the primary's output attached, for
  instance), diffed against the state a DOS-box switch hands the VBIOS
  (rule 5: the engine's own state at a 4F02h that works is the
  reference, since nouveau never hands an engine to the VBIOS).
- (b) **A safe native set before the hand-over.** Before giving up, one
  more set of the desktop's mode with everything optional left out: head
  0 alone, no second screen, no cursor channel, the LUT off. If it comes
  up the desktop is native and the VBE path is not needed. This is also
  the only way to a picture for a desktop the VBIOS does not list. It is
  a step of the ladder of its own (not "rung 3", which names the PDISPLAY
  reset in `core/disp/design.md` 16 and keeps that meaning), once per
  MODE_SET, inside the 30 s budget.
- (c) When (b) fails too and (a) is not possible: the safe configuration
  at 640x480 at 60 Hz only to hand the VBIOS an engine with a mode up,
  then the release LEAVE and nv50.drv's 4F02h as today.

**Outside the driver.** The VBIOS's checks. If the trace shows the
refusal depends on something the engine does not hold (a DDC read of the
screen at the call, for one), (a) is impossible and (b) is the fix.

**Tests.** `test_native`: the writes of the chosen give-up or the safe
set's methods on the fake card, and the log lines. VM: `DispTest` kind 1
count 2 (a) at a DOS-box return and (b) at the start (the value written
before a restart arms at the boot's first MODE_SET, `docs/testing.md`
2.3): a picture both times, Windows on nv50.drv after the start, the
`[E]` lines naming the path taken. The test PC with the owner (S14): the
same two runs on card A's VBIOS.

### 2.5 D5: the VBE path's way back

**What fails** (M, `docs/hw/display.md` "Mode sets"). With
`NativeDisplay=0` in the reference VM `RestoreDesktopMode`'s 4F02h 0118h
answers 014F at every return and the desktop stays dark (five of five,
three sessions, 2026-12-03). After the VBIOS's own text mode set its list
holds 18 modes up to 800x600, where it held 30 before, with the ROM image
intact at the call. A live mode change on the VBE path meets the same
answer: `gltest swap:mode`'s third mode set (0112h after the boot's 0118h
worked, 0117h and 0118h after it did not). The test PC is untried.
`RestoreDesktopMode` tries nothing after the failure (V).

**Cause.** Not known (RQ2). The 18 modes are the list the VBIOS offered
when the capture device's DDC was unreliable at boot (M, "Mode list"), and
the list follows the display seen at POST and at each 4F02h (M,
2026-11-04 to 2026-11-08). Candidates for the probe, none assumed: a DDC
read at the mode set that fails, a VBIOS scratch value in the VGA CRTC
registers, its view of the memory (TotalMemory changed with the display
in the same table). The driver drives the same DDC lines on the VBE path
too, when the GeForce page asks for the ports (DISP_PORTS probes them,
load tests of idle DACs included) and then every 4 s while the page is
shown (V, `nv50_native_ports`, `nv50_native_rescan`), so the probe notes
whether the page was open.

**Fix.**

- (a) **Cause-based**, after S2: if a register or the DDC bus's state
  explains the shrink, `RestoreDesktopMode` (and the VBE path's mode set)
  puts it back before 4F02h, checked against the state at POST.
- (b) **Cause-independent**, always built as the last resort (the
  owner's decision, 2026-12-03, section 11.1): on 014F
  `RestoreDesktopMode` reads the VBE list again, logs it, and sets the
  largest mode the VBIOS still offers inside the desktop, at GDI's depth
  with GDI's pitch (4F06), so the top-left part of the desktop shows
  instead of nothing, with a loud log line that names both modes and
  says that a restart brings the whole desktop back. A live mode change
  that meets 014F fails back to Windows as today. What Windows then does
  (RQ18) is recorded, not changed.
- The native path is not used as a rescue here: `NativeDisplay=0` is the
  user's escape from it. After a give-up (the other way onto the VBE
  path) D3's retry comes first.

**Outside the driver.** The VBIOS's list and its refusal where no
register explains them, and on a PC the screen's DDC.

**Tests.** VM with `NativeDisplay=0`: `dosbox-rt.sh 5`,
`tools/vm/gl-dosbox.sh`, `gltest swap:mode`: five returns of five with a
picture, with (a) the whole desktop and 0 failures (which also closes the
VxD item "OpenGL across a DOS-box switch on the VBE path"). The test PC
with the owner (S14): the same, the first run there.

### 2.6 D1: one failed start

**What fails** (M, 2026-11-06, `docs/ddi/runtime.md` 12). After one
failed start Windows sets 16 colours and runs vga.drv at every later
start, with the cause gone. High Color and a restart, or
`install/nv50mode.reg`, bring the driver back. The log of the failed start
is gone at the next boot unless nvlog ran in it (`install/BAREMETAL.md`
8).

**The ways nv50.drv fails to start** (V, `drv16/init.c`, `enable.c`,
`modes.c`): DriverInit returns 0 when nv50core.vxd is not loaded, when
GET_INFO fails or answers another API version (a kit whose files do not
match), when there are no modes at all, or when the framebuffer selector
cannot be made. Enable fails when `PhysicalEnable` finds the mode not
valid or `SetDisplayMode` fails, which is the chain of 2.1 at the start.

**Cause.** Which of these makes Windows switch to 16 colours for good,
where it records that, and whether a failure in DriverInit is treated
otherwise than one in Enable is not known (RQ3). Whether nv50core.vxd
loads while vga.drv runs is question 34's first point (RQ4).

**Fix**, after S5:

- (a) **Fewer ways to fail.** With D2's change the start's first mode set
  ends in a picture more often. `PhysicalEnable` also tries, before it
  returns 0, every mode set of the same size and depth it has: the
  native set, the safe set (2.4 b), the VBE set. If RQ3 shows that a
  DriverInit failure is not sticky and an Enable failure is, the first
  mode set moves before Enable tells GDI the screen size (FallbackMode's
  point), so that a mode which cannot be set is replaced by one that can.
  That move is built only on that answer (risk, section 9).
- (b) **The reason survives the boot.** nv50.drv's failure reason (the
  failing point, the last MODE_SET's answer, the VBE answer) goes into
  the driver's registry key through the VxD, and nvlog reads it from the
  registry at the next boot, whether or not the driver or the VxD runs
  then. When the VxD itself is the missing piece the reason stays in
  nv50.drv's own log line. No api.h change: the VxD writes the settings
  key already.
- (c) **The repair** (the owner's decision, 2026-12-03, section 11.1),
  built where RQ3 shows where Windows keeps the 16 colours and RQ4 shows
  the VxD loading under vga.drv: nv50.drv records each good start's mode
  in the driver's key, and the VxD, finding Windows' setting at 4 bits
  with the driver installed, writes the last good mode back for the next
  start, with a loud line. Once per failure: a counter in the driver's
  key, cleared by the next good start, lets the VxD repair once, and when
  the start after a repair fails again Windows stays on vga.drv (logged)
  and the way back is the user's (`install/BAREMETAL.md` 8). If RQ3 or
  RQ4 make the repair impossible, S6 says so and (d) holds.
- (d) Whatever stays is recorded as Windows' behaviour in
  `docs/ddi/runtime.md` 12, and `RELEASE-NOTES.md` keeps the way back.

**Outside the driver.** Windows' switch to vga.drv itself.

**Tests.** VM, on a temporary snapshot of the reference VM
(`docs/environment.md` 5.5): a new SYSTEM.INI test key read by nv50.drv
(`StartTest`, set with `iniset`) makes DriverInit or Enable fail once.
`DispTest` kind 1 count 2 at the boot covers the mode-set case. For each,
the guest's registry before and after (`tools/vm/w9xreg.py` on SYSTEM.DAT),
SYSTEM.INI, BOOTLOG.TXT and the next boot's driver. After the fix: the
same runs end on nv50.drv, or one restart brings it back with (c). The
test PC is not needed.

### 2.7 D6: an analog screen pulled

**What fails** (V, `core/disp/native.c` `port_detect`,
`nv50_native_rescan`). The rescan looks at every port but the primary's:
an EDID read, then on an idle DAC the load test. A screen on head 1's DAC
that is pulled answers no EDID, the load test cannot run on a driven DAC
(M, `core/disp/design.md` 14), and `driven` keeps the port ANALOG, "a
screen without EDID". `test_native`'s rescan test asserts this today.

**Fix.** A screen that answered an EDID when it was found is gone when
its port's DDC does not answer at all (no acknowledge at address 0x50) in
two rescans in a row (8 s with the GeForce page shown), so that a single
flaky read does not turn head 1 off. The rescan runs only while the page
is shown and at a settings change (`core/disp/design.md` 14), and the
change keeps that. A screen found by the load test alone stays
listed: the accepted limit, already in `RELEASE-NOTES.md` "Known limits".
Rule 5: nouveau's connector detection (`nouveau_connector.c` under
`ref/linux/drivers/gpu/drm/nouveau/`) for a DVI-I connector with an
analog encoder (the EDID first, load detection without one, what it does
on a DAC in use, its poll flags for analog connectors) is read before
the change and the difference written into `core/disp/design.md` 14.
Hotplug interrupts (0xe050/0xe054, `gpio/nv50.c`) stay unused. Whether
DVI-I's hotplug pin sees an analog screen through a DVI-I-to-VGA adapter
is RQ5, measured in S15, a follow-up for EDID-less screens only.

**Outside the driver.** A screen without EDID on a driven DAC.

**Tests.** `test_native` with `nv50_native_hooks.edid`: an EDID screen
pulled is still listed after one rescan and gone after two, back when
plugged again, an EDID-less screen on a driven DAC stays. VM: the
`RescanTest` procedure (`docs/testing.md` 2.3) unchanged. The test PC with
the owner (S14): the analog screen as the second screen pulled while it
shows the desktop, and the open hands-on test "Rescan with real screens"
(`docs/testing.md` 3.5, steps 1 to 4).

### 2.8 D7: after the PDISPLAY reset

**What fails** (M, card B, 2026-11-18). The reset frees a core channel
busy for good (E5), but the next set errors at UPDATE (RESERVED_METHOD),
and only `nv50tool --force post` brings the picture back. It matters for
give-up C, which today says "only a power cycle". E5 is on record only
under Linux with a test hook, and the same dropped request in the VM is
E4, which rung 2 recovers (M, 2026-12-03).

**The two ways not tried** (RQ6): the VBIOS's display scripts alone
after the reset (without the memory and clock init, so usable under a
running Windows), and nouveau's unstick writes (`engine/disp/nv50.c`
`nv50_disp_core_init`: 0x610200 bit 23, bits 21-22) from E5 without the
reset. The driver's init already runs them under nouveau's conditions
(`core/disp/evo.c`), which E5's `0x8f0d001b` meets neither of (its state
field is 0xd, the conditions ask 0x2 and 0x3), so the probe writes them
outside those conditions.

**Decision.** Measured in this pass, not wired in: a card session with
the owner (S15), since a failure may need a power cycle. The result goes
to `docs/hw/display.md` "Recovering a wedged engine". A rung 3 on the
ladder is a follow-up plan if one of the two gives a picture.

## 3. Killed programs

### 3.1 P4: a game killed in exclusive mode

**What fails** (M, `docs/ddi/runtime.md` 2, `docs/compat.md`
"Motorhead"). After TerminateProcess of a full-screen DirectDraw game the
desktop stays at the game's mode, the screen keeps the flip chain's last
frame while GDI draws the desktop underneath until the next mode set, the
first key is swallowed, and the next start of Motorhead hangs without a
window. Win9x runs no `DLL_PROCESS_DETACH` for a terminated process, so
DirectDraw neither restores the mode nor (I) gives up exclusive mode.

**Cause of the hang.** Not known: the game's or DirectDraw's state
(RQ7). DDHELP does clean up a terminated process's surfaces and contexts
(M, `ddtest reclaim`, `d3dtest exitlive`), but whether that includes the
flip chain the screen shows, and whether the VxD's reclaim sees that
buffer (`core/owner.c` keeps a BO the display shows), is RQ8.

**Fix.** The picture: when the process whose surface the display shows
is gone, the display goes back to the desktop's base (the native
SCANOUT_BASE at the desktop's offset, or the VBE path's CRTC start), in
the HAL when DDHELP destroys the shown surface, or in the VxD's reclaim
when it finds a shown BO of a dead process, whichever RQ8 shows sees it.
The mode stays the game's: restoring it would mean calling USER's
ChangeDisplaySettings from the driver, which takes the Win16 lock inside
the runtime's locks (`hal32/design.md` 1). The hang: recorded as the
runtime's if RQ7 shows DirectDraw refusing exclusive mode to the second
start, else traced further.

**Outside the driver.** The desktop's mode after a kill, and DirectDraw's
exclusive-mode state.

**Tests.** A stand-in for Motorhead in `ddtest` (`exclkill`): a child
takes exclusive mode, sets 640x480x16, flips, and is terminated. The
parent reads SCANOUT_STATUS against the desktop's base, then a second
child asks for exclusive mode and logs every HRESULT. VM, then Motorhead
itself ended with a plain TerminateProcess (without the WM_CLOSE and the
mode restore that `rcremote kill` adds, `docs/testing.md` 3.3) and
started again, the HAL's log read.

### 3.2 P2: TerminateProcess inside DirectDraw

**What fails** (M, 2026-11-14, `docs/ddi/runtime.md` 10). After two to
four kills of a DX7 process inside CreateSurfaceEx (held there 2 s by
`LockHoldMs`), the next DX7 or DirectDraw process stops inside DirectDraw
for good (no entry reaches the HAL), a D3D8 process goes on. With the HAL
lock off it came after two kills, with it after four. The HAL's part
(the lock's takeover, the dropped words) is right.

**Open.** Which cross-process lock DDRAW.DLL leaves owned (RQ9), and
whether End Task of a game hung inside a HAL entry does the same (RQ10).
The disassembly of DDRAW.DLL's entry stubs that RQ9 needs also answers
the runtime item "To verify: what serialises the HAL's entries across
processes".

**Decision.** No driver change: releasing a lock DDRAW.DLL owns from
outside is the runtime's business, and the HAL already gives a hung
channel up after 2 s, so a game hung on the GPU is not held inside an
entry for longer. The facts go to `docs/ddi/runtime.md` 10, and the known
issue in `RELEASE-NOTES.md` gets RQ10's answer.

### 3.3 P1: the HAL's records of a dead process

**What fails** (V, `hal32/design.md` 1). The HAL's SURFRECs, `vid_used`,
contexts, state blocks, vertex declarations and shader tokens go only
with DirectDraw's cleanup (DestroySurface, ContextDestroy,
ContextDestroyAll) or with the fault answers. The cases where nobody
cleans up that are known are handled: a failed creation or destruction
(the fault answers free what the HAL holds), and DDHELP not calling
ContextDestroyAll again after a fault answer (the slots of the pid are
freed) (M, 2026-11-14, 2026-11-17). What is left in practice is not known
(RQ11), apart from P2's wedge, after which DirectDraw is unusable anyway.

**Decision.** A census first (S9): the HAL logs, at the first entry after
a process it knew is gone and again 5 s later, the records, bytes and
contexts each process key holds. Run over `haltest kill`, `haltest
abandon`, `ddtest reclaim`, `d3dtest exitlive`, `gammatest crash`,
`gltest crash` and a Motorhead kill. If records of a dead process remain
after DDHELP's cleanup while DirectDraw still works, the HAL sweeps them
(S10): each SURFREC gets its owner's process key (contexts have their
pid), and at an entry the records of a key whose process has been gone
longer than a grace period are freed as the fault answers free them,
after the HAL's own channel fence. A record freed that way is marked so
that a late DestroySurface from the runtime finds nothing (as a late
BO_FREE does in the VxD). If nothing remains, the item closes as decided
against, with the census as evidence.

### 3.4 P3: a killed owner with an interrupt pending

**What fails** (M, `docs/hw/display.md` "What survives the VM's POST").
Only after an owner that dies without a fini with a source pending (QEMU
killed, a Linux tool killed): PMC_INTR_EN survives the bus reset and the
POST, and the next VM start crawls through the storm until the VxD's
open unarms it (263 s). Every ordinary end unarms (the quiesce at
System_Exit and Device_Reboot_Notify).

**Decision.** Judged VM-only unless the test PC shows it. On a PC a reset
clears the card (I: the platform reset reaches the slot, untried), and a
Windows that hangs is restarted by a reset. One check in S14: a reset by
the button while a 3D program runs, then the next start's time to the
desktop and the VxD's "left armed by a previous owner" warning, which
must not appear. "Restart in MS-DOS mode" (RQ12) is read in the VM's log
in S9. If the test PC shows the storm, an early unarm (a static VxD's
Sys_Critical_Init) is a follow-up plan.

## 4. Gamma

**What fails** (V, `core/disp/native.c`, and `RELEASE-NOTES.md` "Known
issues"). `nv50_native_mode_set` calls `gamma_forget(n, "mode set")`, so
every native mode set loads the identity. A ramp a game set is lost at
its own D3D8 Reset or DirectDraw mode change until it sets it again. The
release to the VBIOS (a DOS box, Disable) and a give-up load the identity
too. The VBE path has no gamma by design.

**What the runtimes do around it** is not known:

- whether DirectDraw or d3d8 send the application's ramp again after a
  mode change or a Reset (DirectDraw keeps it and the original in the
  primary's `DDRAWI_DDRAWSURFACE_MORE`, `docs/ddi/runtime.md` 11), and in
  which order to the mode set (RQ13),
- question 26: whether d3d8 puts the identity back at the device's
  Release while its process lives, and whether DDHELP does for a killed
  process (RQ14). The VxD's own reset hides DDHELP's part, and it resets
  only when the dead process still owned buffers at its death (V,
  `vxd/process.c`): a DirectDraw game whose surfaces DDHELP freed first
  gets no reset from the VxD.

**Fix**, after S7. Two rules were put to the owner, who chose K2
(2026-12-03, section 11.1):

- **K1, keep always.** A native mode set loads the current ramp into the
  new mode's LUT (HIRES at 16 and 32 bpp, the palette through it at 8
  bpp) instead of the identity, also at a DOS-box return. The identity
  comes back when someone sets it (DirectDraw at the primary's release,
  a game at its exit), at the death of a process that owned buffers (as
  today), at a give-up and on the VBE path. A calibration loader's ramp
  then survives a desktop resolution change, which today it does not.
  If RQ14 shows d3d8 leaving its ramp at Release, a game's ramp would
  outlive its exit on the desktop, so K1 needs RQ14's answer to be yes.
- **K2, keep while the setter owns buffers.** The ramp is kept across a
  mode set only while the process that set it owns buffers (a running
  DirectX or OpenGL program). A ramp set by a process with no buffers
  (a calibration loader) behaves as today. A game that exits frees its
  buffers first, so its exit's mode set loads the identity whatever
  RQ14 says. K2 needs the VxD to name the process of a GAMMA_SET that
  arrives through nv50.drv (RQ15).

**The rule built: K2.** The VxD records, at each GAMMA_SET, the process
that sets the ramp and whether it holds buffers then. A ramp set by a
process that holds buffers is kept across every native mode set (the
current ramp loaded into the new mode's LUT as K1 describes) for as long
as that process holds buffers. When it ends, or gives up its last buffer,
the identity goes back at once, logged, whether or not a mode set
follows: the desktop gets its normal ramp back when the program ends,
also where DDHELP freed the program's buffers before its death (the gap
of today's reset at a death, above). A ramp set by a process that holds
no buffers (a calibration loader) behaves as today: kept until the next
mode change. The release to the VBIOS, a give-up and the VBE path load
the identity as today. If RQ15 finds no way for the VxD to name the
process, S7 reports it and the rule comes back to the owner before S8.
The VBE path stays without gamma.

**Tests.** `test_native` (or `test_disp`): a ramp, a mode set, GAMMA_GET
still the ramp and the LUT methods armed HIRES with its entries, a release
then the identity, the rule's cases. VM, `gammatest` new cases: `ddraw`
with SetDisplayMode while a ramp is set, `d3d8` with Reset, `d3d8` with
the device released and the process alive, each read back through the
API, GAMMA_GET and GAMMA_LUT, every GAMMA_SET's place against the MODE_SET
lines in the log, and `crash` with a new VxD test switch that leaves the
identity reset at a death out (`GammaDeathReset` 0, `vxd/design.md` 7).
Regression: `gates.sh` (gammatest's 176 lines and the new ones). The test
PC: one look at the capture after a Reset, in S14, optional.

## 5. GPU core

### 5.1 C2: interrupts held off

**What fails** (V, `core/os/win9x_vxd.c`, `core/fifo.c`). The VxD's core
lock turns interrupts off (`os_lock`: `pushfd`, `cli`). `chan_drain`
polls a channel for up to `NV50_CHAN_MSEC` (10 s) under it, calling the
interrupt handler itself, and the run-list waits and `nv50_core_init`
hold it too. Windows 98 runs
nothing else during a ring-0 call in any case (`vxd/ioctl.c`'s comment
at FENCE_WAIT), and with interrupts off the timer ticks, the mouse, the
serial log and the sound and network interrupts are lost besides (I: the
clock falls behind by the stretch).

**Where a player meets it.** A channel that does not go idle: an OpenGL
program whose GPU work hangs, closed or killed. gl32's CHAN_DESTROY
drains for 10 s, and a dead process's orphan channel that never goes idle
is torn down after 10 s regardless (`vxd/design.md` 5). Each is a 10 s
freeze with the clock stopped.

**Decision: in this pass.** S12 measures the holds first (RQ17). The fix
(S13): no call holds the lock longer than a short bound (proposed 200 ms)
on a channel that does not go idle. CHAN_DESTROY hands such a channel to
the reclaim path that already exists for a dead process's channels
(`core/owner.c`: destroyed once idle, looked at again at CHAN_CREATE,
BO_ALLOC and BO_STATS), and the teardown after 10 s happens in steps that
each hold the lock briefly. Run-list waits get the same bound if S12
shows them long. `nv50_core_init` is changed only if S12 shows a hold
above about 100 ms on a working card. The Linux build's lock is a mutex
with an interrupt thread, so the change is tested on both.

### 5.2 C1: the teardown drains only PFIFO

**What fails** (V, `core/fifo.c`, `docs/hw/bringup.md` "Known gaps").
`chan_drain` waits for the IB, the pushbuffer and CACHE1's pointers, not
for PGRAPH, before the context unbind. The clients cover it: gl32 waits
for its buffers' fences before CHAN_DESTROY (`gl/context.c`
`screen_free`), the HAL's and nv50.drv's channels are never destroyed
(nobody's), and the reclaim of a dead process's channel waits for PGRAPH
not busy twice, 2 ms apart. The open case is a client that destroys a
channel with work queued and no fence waited for (a tool, gl32 after a
lost channel).

**Decision.** A card probe (S12, RQ16): a channel destroyed while PGRAPH
runs a long job of it without a fence. Does the job's last write land
after CHAN_DESTROY returns, does PGRAPH trap, does the next channel's
first job run right. If the write lands after, the drain also waits for
PGRAPH not busy, bounded as in 5.1 (S13). If not, the item closes as
harmless with the probe as evidence.

### 5.3 C3: fence waits spin

**Not a robustness risk** (V). No client waits through FENCE_WAIT: the
HAL, gl32 and nv50.drv poll their channel's REF themselves (`hal32/blt.c`
`chan_wait`, `gl32/vxd.c` `os_wait`, `drv16/accel.c` `long_wait`) in ring
3, where the HAL's and gl32's Win32 threads are preempted, and call
FENCE_WAIT only after their own 2 s, with 50 ms, so that the core logs
the hang state. The ring-0 spin lasts
at most 50 ms and only on a GPU that is already hung. The CPU time ring-3
polling takes while the GPU works is a performance question (the item
"No performance pass"). **Decision:** stays, outside this pass. The
close-out rewrites the item to say where the waits really are.

## 6. Questions for the probes

| Id | Question | Step | Decides |
| --- | --- | --- | --- |
| RQ1 | What the VBIOS's 4F02h reads before it answers 014F on the engine give-up B leaves, against a 4F02h that works (a DOS-box switch on the native path) | S2 | D2's fix (a) or (b) |
| RQ2 | Why the VBIOS's list shrinks to 18 modes after its own text mode set on the VBE path: a DDC read at the call and what the bus answers then, a scratch value, its view of the memory | S2, S14 | D5's fix (a) |
| RQ3 | Which failure of the display driver makes Windows switch to 16 colours for good, where Windows records it, and whether DriverInit and Enable failures differ | S5 | D1's fixes (a) and (c) |
| RQ4 | Whether nv50core.vxd loads and logs while vga.drv runs (question 34's first point) | S5 | D1 (b) and (c) |
| RQ5 | Whether DVI-I's hotplug pin reports an analog screen through a DVI-I-to-VGA adapter | S15 | a follow-up for EDID-less screens |
| RQ6 | Whether the display scripts alone after the PDISPLAY reset, or the unstick writes from E5 without it, bring the engine back to a picture | S15 | a later rung 3 |
| RQ7 | Where the second start of a game killed in exclusive mode stops (a HAL entry or none, SetCooperativeLevel's answer) | S9 | P4's hang |
| RQ8 | Whether DDHELP's cleanup of a killed exclusive-mode process destroys the shown surface through the HAL, and whether the VxD's reclaim finds a shown BO of a dead process | S9 | where P4's scanout fix goes |
| RQ9 | Which cross-process lock DDRAW.DLL holds, and its owner after the wedge | S9 | P2's record |
| RQ10 | Whether End Task of a game hung inside a HAL entry wedges DirectDraw as TerminateProcess does | S9 | P2's known-issue text |
| RQ11 | Which HAL records of a dead process remain after DDHELP's cleanup, per kill case | S9 | P1: sweep or decided against |
| RQ12 | Whether "Restart in MS-DOS mode" quiesces the card and the next start finds nothing armed | S9 | P3 |
| RQ13 | What DirectDraw and d3d8 send to DDIGammaRamp around SetDisplayMode and Reset with a ramp set, in which order to the mode set | S7 | G1's rule |
| RQ14 | Question 26: whether d3d8 restores the identity at the device's Release with the process alive, and DDHELP for a killed process (the VxD's reset off) | S7 | question 26 settled (K2 holds either way) |
| RQ15 | How the VxD names the process of a GAMMA_SET that comes through nv50.drv (VWIN32's current process against the value Create_Process gives) | S7 | how K2 is built, or back to the owner |
| RQ16 | Whether a channel's PGRAPH work lands after CHAN_DESTROY returns when no fence was waited for | S12 | C1 |
| RQ17 | How long the core lock is held in `nv50_core_init`, run-list updates and drains, normally and with a hung channel | S12 | C2's bounds |
| RQ18 | What Windows does when a live mode change on the VBE path meets 014F (ReEnable failing) | S2 | D5's record |

## 7. Tests

| Kind | What | Steps |
| --- | --- | --- |
| Host (`make test`, `make watcom-check`) | `core/tests/test_native.c`: give-up labels, the retry and its cap, the safe set or the new give-up B, the rescan's EDID rule, the gamma rule. `core/tests/test_fifo.c` with the simulator: a channel that never goes idle is handed to the reclaim within the bound | S1, S3, S8, S11, S13 |
| Card (`make hw-test`, `nv50tool`, card B on vfio-pci, the VM off) | the lock holds and the destroy during PGRAPH work (new `nv50tool` commands, a channel stuck on a semaphore acquire that is never released), then a hung-channel destroy case in `hw-test.sh` | S12, S13 |
| VM, display switches | `DispTest` kind 1 count 2 at a DOS-box return and at the start, `DispFallback`, `RescanTest`, `NativeDisplay=0` with `dosbox-rt.sh` and `gl-dosbox.sh`, `gltest swap:mode` | S1, S3, S4, S11 |
| VM, start | `StartTest` (new, SYSTEM.INI), the registry diff, on a temporary snapshot | S5, S6 |
| VM, programs | `gammatest` (new cases), `ddtest exclkill` (new), `haltest kill`, `abandon`, `ddtest reclaim`, `d3dtest exitlive`, `gltest crash`, Motorhead | S7, S8, S9, S10 |
| VM, regression | `tools/vm/gates.sh` (`--hal` after HAL changes), `dosbox-rt.sh 5` after display changes, `gltest` whole after core changes | every VM step |
| The test PC with the owner | card A's VBIOS under a forced give-up, the VBE path's returns, real screens pulled, a reset by the button, the capture on the owner's signal | S14 |
| The reference host's card with the owner | the PDISPLAY reset's ways out, the hotplug pin with the adapter | S15 |

## 8. Steps

Where: **Linux** (no card, any time), **card** (card B on vfio-pci, the VM
off, `make hw-test`'s preconditions in `docs/testing.md` 2.1), **VM** (the
reference VM runs the build), **test PC** and **host card** with the
owner. One agent at a time. Every step ends with `make test` and `make
watcom-check` green, `make win98` building, and its folder's README or
design.md current (rule 5 of the documentation). Commits name the part:
`disp: ...`, `drv16: ...`, `hal32: ...`, `vxd: ...`, `core: fifo: ...`.

| Step | Items | Where | Owner | After |
| --- | --- | --- | --- | --- |
| S1 | D4, D3 | Linux, VM | no | |
| S2 | RQ1, RQ2, RQ18 | VM | no | |
| S3 | D2 | Linux, VM | no | S1, S2 |
| S4 | D5 | Linux, VM | no | S2 |
| S5 | RQ3, RQ4 | VM | no | |
| S6 | D1 | Linux, VM | no | S3, S5 |
| S7 | RQ13 to RQ15 | Linux, VM | no | |
| S8 | G1 | Linux, VM | no | S7 |
| S9 | RQ7 to RQ12 | Linux, VM | no | |
| S10 | P4, P1, P2, P3 | Linux, VM | no | S9 |
| S11 | D6 | Linux, VM | no | |
| S12 | RQ16, RQ17 | Linux, card | no | |
| S13 | C2, C1 | Linux, card, VM | no (question 6 first) | S12 |
| S14 | D2, D5, D6, P3, G1 | test PC | **yes** | S3, S4, S8, S10, S11 |
| S15 | D7, RQ5, RQ6 | host card | **yes** | |
| S16 | close-out | Linux | no | all |

**S1 — Give-up C's label and the native retry (Linux to write, VM to
check).** Section 2.2 and 2.3. *Files:* `core/disp/native.c`,
`core/disp/disp.h`, `core/tests/test_native.c`, `drv16/modes.c`,
`core/disp/design.md` 16, `drv16/design.md` 5 and 8. *Done when:* the
host tests of 2.2 and 2.3 pass, and in the VM a forced give-up at one
DOS-box return is followed by a native return at the next, every MODE_SET
after it 0, `gates.sh` 0 failures.

**S2 — Probe: the VBIOS's refusals (VM).** A trace option for
`tools/vm/run-win98.sh` (QEMU's `vfio_region_*` and `vfio_vga_*` trace
events, the card's I/O window first, `x-no-mmap` only when the PDISPLAY
accesses are missing from that trace), and a script that cuts the trace
at the VBE call by the debugcon log's marks. Traced: (a) give-up B by
`DispTest` kind 1 count 2 at a DOS-box return, then nv50.drv's 4F02h
(014F), against a DOS-box switch on the native path (the VBIOS's 4F02h
that works), (b) with `NativeDisplay=0`, the boot's 4F02h, the text mode
set of a DOS box, the return's 4F02h (014F), and `gltest swap:mode`'s
three sets. With each, `vbetest`'s list and a VBE/DDC read (4F15h)
before and after, an EDID read of the primary's port through the core's
own DDC code at the same moments (a test read written for the probe: the
rescan skips the primary's port), the runs repeated with the GeForce
page open and closed, and the VGA CRTC registers the VBIOS reads. What
Windows does after a live mode change's 014F (RQ18) comes from the same
runs. *Files:* `tools/vm/`, `tools/win98/vbetest/`, `docs/hw/display.md`
("Mode sets", "Not understood"), `docs/environment.md` (the trace
option), `docs/tools.md`.
*Done when:* RQ1, RQ2 and RQ18 are answered with their evidence in
`docs/hw/display.md`, or the trace is recorded as showing no cause, and
the step says which fix of 2.4 and 2.5 follows. **The step with the
hardware unknowns of the display part**: if neither question is
answered, S3 builds 2.4 (b) and S4 builds 2.5 (b).

**S3 — A give-up the VBIOS takes, or the safe set (Linux, VM).** Section
2.4, the variant S2 points to. *Files:* `core/disp/native.c`,
`core/disp/disp.c` if the init leaves another state,
`core/tests/test_native.c`, `drv16/modes.c`, `core/disp/design.md` 16,
`docs/hw/display.md` "Recovering a wedged engine". *Done when:* the host
tests pass, and in the VM `DispTest` kind 1 count 2 at a DOS-box return
and at the start each end with a picture and Windows on nv50.drv, a
desktop of 1920x1200 or 1920x1080 included if the reference VM's screen
takes one, `dosbox-rt.sh 5` and `gates.sh` 0 failures.

**S4 — The VBE path's way back (Linux, VM).** Section 2.5: (a) if S2
found the cause, and (b) in every case as the last resort (decided).
*Files:* `drv16/modes.c`,
`drv16/vbe.c`, `drv16/design.md` 4 and 8, `docs/hw/display.md`. *Done
when:* with `NativeDisplay=0` in the VM five DOS-box returns of five give
a picture (with (a) the whole desktop, and `gl-dosbox.sh` and `gltest
swap` with 0 failures, with (b) alone the top-left part and its log
line), and with the native path `dosbox-rt.sh 5` as before.

**S5 — Probe: a failed start (VM, a temporary snapshot).** The
`StartTest` key (1: DriverInit fails, 2: Enable fails, 3: an API version
other than the VxD's), a script that diffs the guest's registry and
SYSTEM.INI around a boot (`w9xreg.py`), one boot per kind and one with
`DispTest` kind 1 count 2 at the start. Each: the next boot's driver,
Windows' 16-colour setting and where it sits, whether nv50core.vxd loads
and logs under vga.drv, BOOTLOG.TXT. *Files:* `drv16/init.c`,
`drv16/enable.c`, `tools/vm/`, `docs/ddi/runtime.md` 12,
`docs/ddi/questions-settled.md` 34 (the first point), `docs/testing.md`.
*Done when:* RQ3 and RQ4 are answered in `docs/ddi/runtime.md` 12 and the
snapshot is gone.

**S6 — A failed start (Linux, VM).** Section 2.6 (a), (b) and (c) (the
repair decided, built where RQ3 and RQ4 allow), (d) for the rest.
*Files:* `drv16/modes.c`, `drv16/init.c`, `drv16/enable.c`,
`vxd/registry.c`, `vxd/design.md` 6 and 7, `tools/win98/nvlog/`,
`install/BAREMETAL.md` 8, `RELEASE-NOTES.md`.
*Done when:* S5's runs end on nv50.drv, or with (c) one restart brings it
back, a second failure in a row stays on vga.drv with its line, each
failure's reason printed by nvlog at the next boot, `gates.sh` 0
failures.

**S7 — Probe: gamma around mode changes and Release (Linux, VM).** The
new `gammatest` cases and the `GammaDeathReset` test switch of section 4,
and RQ15 (how the VxD names a GAMMA_SET's process, read from VWIN32's
services and checked against the `Create_Process` value in the log).
*Files:* `tools/win98/gammatest/`, `vxd/process.c`, `vxd/design.md` 7,
`docs/ddi/runtime.md` 11, `docs/ddi/questions-settled.md` 26,
`docs/testing.md`. *Done when:* RQ13, RQ14 and RQ15 are answered in
`docs/ddi/runtime.md` 11, question 26 is settled or narrowed, the old
`gammatest` cases still pass.

**S8 — The ramp across a mode set (Linux, VM).** Rule K2 (decided,
section 4). *Files:* `core/disp/native.c`, `core/tests/test_native.c`,
`core/owner.c`, `vxd/ioctl.c`, `vxd/process.c`, `core/disp/design.md` 10,
`drv16/design.md` 10, `hal32/design.md` 9. *Done when:* the host tests
pass, the new `gammatest` cases show the ramp after SetDisplayMode and
Reset, the identity after the program's Release and exit and after
`crash` (with and without `GammaDeathReset`), and a GDI ramp of a process
without buffers kept until the next mode change, `gates.sh` 0 failures,
`gltest swap:gamma` passes.

**S9 — Probe: killed programs (Linux, VM).** `ddtest exclkill`, the
HAL's census lines, the kill runs of section 3.3, End Task through the
agent's keys (Ctrl+Alt+Del, End Task) on a `haltest` child held in an
entry, DDRAW.DLL's entry stubs disassembled and its lock read through
QEMU's monitor after the wedge, Motorhead killed and started again, and
"Restart in MS-DOS mode" read in the VxD's log. *Files:*
`tools/win98/ddtest/`, `hal32/nv50hal.c` or `hal32/vxd.c` (the census),
`docs/ddi/runtime.md` 2 and 10, `docs/compat.md` "Motorhead",
`docs/testing.md`. *Done when:* RQ7 to RQ12 are answered in their
reference documents.

**S10 — After a kill (Linux, VM).** The scanout back to the desktop
(section 3.1, where RQ8 says), the HAL's sweep only if RQ11 asks for it,
the records of P2 and P3. *Files:* `hal32/flip.c` or `hal32/surface.c`,
`core/owner.c` and `vxd/process.c` if the VxD does it, `hal32/design.md`
1 and 7, `vxd/design.md` 5, `RELEASE-NOTES.md` "Known issues". *Done
when:* `ddtest exclkill` finds the desktop's base on the display after the
kill, a killed Motorhead leaves the desktop visible, `haltest kill` and
`abandon` and `ddtest reclaim` keep their leak checks at 0, `gates.sh
--hal` 0 failures.

**S11 — A pulled screen with an EDID (Linux, VM).** Section 2.7, with
nouveau's detection read first. *Files:* `core/disp/native.c`,
`core/tests/test_native.c`, `core/disp/design.md` 14,
`docs/display-policy.md` if it says otherwise. *Done when:* the host tests
pass and the VM's `RescanTest` procedure gives the results on record.

**S12 — Probe: the core lock and the teardown (card).** Two `nv50tool`
commands, written on Linux beforehand: a channel stuck on a semaphore
acquire nothing releases, destroyed, with the lock's hold times logged
(RQ17), and a long PGRAPH job destroyed without a fence, with its last
write read before and after (RQ16). The hold time of `nv50_core_init` and
a run-list update on a working card. *Files:* `tools/linux/nv50tool.c`,
`tools/linux/bringup.c`, `docs/hw/bringup.md` "Known gaps",
`docs/testing.md` 2.3. *Done when:* RQ16 and RQ17 are answered with
numbers and `make hw-test` passes after the session.

**S13 — Bounded ring-0 waits and the teardown (Linux, card, VM).**
Section 5.1 and, if RQ16 asks for it, 5.2. *Files:* `core/fifo.c`,
`core/owner.c`, `core/tests/test_fifo.c`, `tools/linux/hw-test.sh`,
`vxd/design.md` 3, 5 and 13, `docs/hw/bringup.md`. *Done when:* the host
test of a channel that never idles passes, `make hw-test` passes with the
hung-channel case (CHAN_DESTROY back within the bound, the channel
reaped, the next channel right), and in the VM `gltest crash`, `gltest`
whole, the pair of `gltest scenes` and `d3d8test draw` and `gates.sh` give
0 failures with no `therm: tick: ... late` line above the bound.

**S14 — The test PC with the owner.** One session, the capture started on
the owner's signal: (1) `DispTest` kind 1 count 2 at a DOS-box return and
at the start on card A (S1, S3), (2) `NativeDisplay=0` with five DOS-box
returns and `vbetest` around one of them (S4, RQ2 on a PC), (3)
`docs/testing.md` 3.5 "Screens plugged in while Windows runs" steps 1 to
4, and the analog screen pulled while it shows the desktop as the second
screen (S11), (4) a reset by the button while a 3D program runs, then the
next start (P3), (5) optionally `gammatest` with a Reset on the capture
(S8). *Files:* the results in `docs/hw/display.md`,
`docs/ddi/runtime.md`, `docs/environment.md`. *Done when:* each result is
recorded, and any failure is a new item or a correction of the step it
belongs to.

**S15 — The reference host's card with the owner.** Under Linux, the
VM off, the analog monitor watched: (1) from E5 (`disp-set --skip-super
1`), the unstick writes outside nouveau's conditions, (2) after
`disp-reset`, the VBIOS's display scripts alone (an `nv50tool` option
that runs a chosen part of the scripts, written beforehand), each followed
by `disp-set`, (3) the hotplug pins' state (read through the registers of
nouveau's `gpio/nv50.c`, an `nv50tool` command written beforehand) with
the DVI-I-to-VGA adapter and the analog monitor plugged and pulled on each
port. Recovery: `nv50tool --force post`, else a power cycle by the owner.
*Files:* `tools/linux/nv50tool.c`, `docs/hw/display.md`, `docs/testing.md`
2.3. *Done when:* RQ5 and RQ6 are answered in `docs/hw/display.md` and
`make hw-test` passes at the end.

**S16 — Close-out (Linux).** Each item closed goes out of
`docs/open-points.md` with its fact in the reference document named there,
the items that stay are rewritten as limits (C3 as section 5.3 says),
`RELEASE-NOTES.md` "Known issues" and "Known limits" follow,
`docs/history.md` gets the decisions (the gamma rule, the retry cap, the
failed-start repair, P3 judged), `docs/testing.md` and `docs/tools.md`
the new switches, cases and commands, and this plan moves to
`docs/history/plans/` with `docs/README.md` updated. *Done when:* the
facts live in their reference documents and no document cites this plan
by its old path.

**Exit criteria of the plan.** A native set that fails twice ends in a
picture at a DOS-box return and at the start (VM and the test PC), a
later DOS-box return or settings change goes back to the native path
after give-up B, the VBE path's DOS-box return gives a picture in five of
five (the whole desktop where S2 found the cause, else its top-left
part), a forced failed start no
longer leaves Windows on vga.drv without its reason in the next boot's
log, an EDID screen pulled from a driven DAC is gone within two rescans,
a game's ramp survives its own Reset and mode change, a killed
full-screen game leaves the desktop visible, no CHAN_DESTROY freezes
Windows for more than the bound, every regression gate stays at 0
failures, and every item of section 1 is closed or recorded as a limit
with its evidence.

## 9. Risks

- **The probes may not find the causes.** The VBIOS's checks and Windows'
  bookkeeping live in code the project does not read. Each fix has a
  cause-independent variant (2.4 b, 2.5 b, 2.6 a), and an item may close
  as a recorded limit.
- **The trace may be slow or change timing.** With `x-no-mmap` every BAR
  access traps, the framebuffer's too. The 2026-11-01 trace saw the ROM
  use the I/O window, which traps without it, so the probe starts there
  and turns `x-no-mmap` on only for the PDISPLAY accesses it misses.
- **Each retry and safe set costs a ladder**: up to 30 s of ring 0 when it
  fails. The retry cap and one safe set per MODE_SET bound it.
- **A forced failed start leaves the guest on vga.drv.** S5 and S6 run on
  a temporary snapshot, with `install/nv50mode.reg` as the way back.
- **Behaviour users notice**: a partial desktop after a refused VBE
  return, the VxD writing Windows' display settings after a failed start,
  a game's ramp kept across its own mode changes. Each is the owner's
  decision of 2026-12-03 (section 11.1), and `RELEASE-NOTES.md` says
  them at the close-out.
- **Moving the first mode set before GDIINFO** (2.6 a) changes the order
  of nv50.drv's start that the VDD and GDI see. Built only on RQ3's
  answer, and tested at 8, 16 and 32 bpp and with `FallbackMode`'s cases.
- **Shorter lock holds** let the interrupt handler and a wait loop touch
  a channel at once, and the VxD's lock (interrupts off) and the Linux
  one (a mutex) differ. The host tests, `make hw-test` and the VM's pair
  of 3D programs run after the change.
- **The HAL's sweep could free what the runtime frees later.** Built only
  if the census asks for it, with a grace period and a mark that a late
  DestroySurface finds.
- **A flaky DDC line declares a screen gone** and the next mode set turns
  head 1 off. Two rescans in a row, and only screens that had an EDID.
- **An API mismatch is itself a failed start** (2.6): no api.h change is
  planned, and if one becomes necessary the kit's files ship together and
  S6's line names the mismatch.
- **`DispTest` kind 1 at the start** stays in the registry and arms
  again at the next boot's first mode set, so the value is deleted after
  the run (`docs/testing.md` 2.3).

## 10. Not planned, and the limits that stay

- **An analog screen without EDID pulled from a driven DAC** stays listed
  (the load test cannot run on it), unless RQ5 opens a follow-up.
- **The desktop's mode after a killed full-screen game**, the next start's
  hang if RQ7 shows DirectDraw refusing exclusive mode, and **DDRAW.DLL's
  wedge after TerminateProcess inside DirectDraw**: the runtime's.
- **The VBIOS's list and refusals** where no register explains them, and
  **Windows' switch to vga.drv** where RQ3 shows no lever.
- **The PDISPLAY reset on the ladder** (rung 3): a follow-up plan if S15
  gives a picture.
- **Hotplug interrupts** for any screen: the rescan stays the mechanism.
- **An early unarm in a static VxD** (P3): only if the test PC shows the
  storm.
- **Fence waits that sleep on the interrupt** (C3), and the ring-3
  polling's CPU time.
- **Gamma on the VBE path.**
- **The native path as a rescue under `NativeDisplay=0`**, and a desktop
  size change the driver asks of Windows after a refused set.
- **`nv50_core_init`'s hold** unless S12 measures it long.

## 11. The owner's decisions and open questions

The questions keep their numbers: the text cites them.

### 11.1 Decisions (the owner, 2026-12-03)

1. **The gamma rule: K2.** The ramp is kept while the program that set it
   holds video buffers, and the desktop gets its normal ramp back when it
   ends. Folded into section 4 ("The rule built") and S8.
2. **A refused VBE return shows part of the desktop**: the largest mode
   the VBIOS still offers, the top-left part of the desktop, logged
   loudly. Folded into section 2.5 (b) and S4.
3. **The failed-start repair is wanted**: the VxD writes Windows' display
   settings back once per failure after a failed start, logged, and a
   second failure stays on vga.drv. Folded into section 2.6 (c) and S6.
4. **Two native retries a session after a give-up**, then the native path
   is off until Windows restarts. Folded into section 2.3 and S1.

S16 copies these into `docs/history.md`'s decision log.

### 11.2 Open questions

5. **P3**: judged a VM-only matter if the test PC's reset shows no
   storm? Section 3.4.
6. **The GPU core in this pass**: C2's bound and C1's probe now (S12, S13),
   or after the display and process steps as a separate pass? Section 5.
7. **The two hands-on sessions** (S14 at the test PC, S15 at the reference
   host's card): when they suit, and whether the webcam may watch the
   analog monitor in S15 instead of the owner.
