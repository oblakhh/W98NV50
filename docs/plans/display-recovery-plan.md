# Display engine: loud waits and recovery of a wedged engine

Plan, 2026-11-15 (stabilisation, `docs/open-points.md` section 2: "Silent
hang on the first native mode set after Linux nv50tool sessions" and "a
native mode set that fails twice still ends dark"). Written from the code
and the documents; nothing ran on the card or in the VM for it, and
`make test` was not run (the lead was building in the same tree). Line
numbers are the working tree's at 56cd077 plus the lead's uncommitted
change to `core/disp/disp.c` (`nv50_disp_log_isr`).

Sections 1-6 are findings, 7-9 the design, 10-12 tests and steps, 13-15
what must be measured, the risks and what stays open.

## 0. Summary

- Every register wait on the display path has a time limit today. Of 17
  waits in the core, none spins without one; 7 time out without the
  PDISPLAY state in the log (one line with one register instead), and one
  loop (the VBIOS script interpreter) is bounded only by the ROM's
  content.
- The one way the VxD can stop with no log line is not a wait: an
  interrupt source that a handler "handles" without making it drop is
  re-armed and taken again for ever (`nv50_intr_locked`, `irq_service`).
  The log has one warning at most, or none. This is the same class as the
  2026-11-07 freeze ("the card asserted IRQ 16", `docs/environment.md`
  4.5). It is the first gap to close.
- The time limits do not add up to a limit: one MODE_SET on a dead engine
  can spin for about two minutes in ring 0 (section 4), each timeout
  logged, Windows frozen meanwhile.
- Recovery today covers one case (a set that died on an idle channel:
  fini, init, set again). An init that fails, a channel still busy, and a
  handover the hardware does not answer go straight to "native path off".
- Item 2: the failure path releases FULL, which deactivates the core
  channel. Every INT 10h mode set on record that worked found the channel
  either running (the VBIOS takes it itself, DOS box) or in the VBIOS's
  own parked state (`0x48070008`); every one that failed found a channel
  we had deactivated. The proposal: never deactivate on the way to the
  VBIOS. The failure path re-initialises the engine without a mode and
  releases it LEAVE (channel running and idle), which is the state the
  VBIOS takes over in every DOS-box switch. Whether its 4F02 works from
  there with the heads at the placeholder raster is the measurement that
  decides (section 13, M3).
- No ABI change (rule 3). New: a storm guard in the interrupt dispatch, a
  per-attempt time budget, a stall latch on the core channel, a recovery
  ladder in `nv50_native_mode_set`, a registry test switch `DispTest`,
  an `nv50tool disp-reset` for the measurement of the PDISPLAY reset.

## 1. What is on record about the two items

**Item 1.** One sentence, twice: "the guest stopped after nv50.drv's
DriverInit with no VxD log line; one `nv50tool disp-init` on Linux
cleared it" (`docs/history/open-points-2026-11-13.md` line 128;
`docs/hw/display.md` "Recovering a wedged engine", last sentence of the
first bullet). No log, no register dump and no entry in
`docs/history/hw-log.md` exist for it. On 2026-11-09 the VxD logged to
COM1 only (the log ring is a086b77/73494aa, 2026-11-10).

What follows from the code as it was that day (c8605ec, 2026-11-08
22:56, is the last display commit before it):

- After DriverInit returns, the next VxD lines are `ioctl: MODE_SET ...`
  (`vxd/ioctl.c:208`) and `native: mode set ...` (`core/disp/native.c:963`),
  both written before the engine is touched. DriverInit itself has
  already caused `init: engines, first client request` and `ioctl:
  MODE_LIST` (`native_init`, `drv16/modes.c:206`). "No VxD log line"
  therefore means the VxD's code was not running a logged path: either
  the CPU was in an interrupt loop, or it never reached the VxD again
  (Windows, the VDD or the VBIOS's INT 10h between DriverInit and Enable).
- Whether the state Linux left reaches the VxD at all is not shown. Every
  QEMU start runs the option ROM and POSTs the card
  (`docs/environment.md` 4.4), and the POST's script 0 brings even the
  busy-for-good engine back to `0x610200 = 0x48000008` (`docs/hw/display.md`
  "Recovering a wedged engine", third bullet). Known to survive a POST:
  the PBUS BAR registers, and whatever asserted IRQ 16 on 2026-11-07
  (three VM starts froze "after the VxD's init", until the host
  rebooted; `docs/environment.md` 4.5 row 2).
- The wedge `disp-init` clears on Linux (first bullet of "Recovering a
  wedged engine": `0x6194e8 = 0x803`, INTR_1 bit 8, `0x0d07001b`, the
  channel taken as up at `0x8d0f001b`) is the busy-flag flicker that
  d9d10f3 (2026-11-14) closed with the 500 us idle wait
  (`core/disp/evo.c:295`). In the VxD that failure is loud (4 s notifier
  timeout, state dump) and was loud on 2026-11-09 too.

Reading: the silent part is an interrupt-time loop or code outside the
VxD, not an unbounded register wait. Section 12.4 reproduces it instead
of guessing further.

**Item 2.** `docs/hw/display.md`:

- "Release and DOS boxes", second bullet (VM, 2026-11-08, policy FULL):
  the core fini timed out (`0x0d070008`), the return's native set failed,
  the VBE fallback's 4F02 answered 014F, the DOS box crashed.
- Same section, third bullet: "With FULL (our fini first) the shutdown's
  INT 10h could not light the output again (raster 8x5, SOR detached; the
  VM never powered off). With LEAVE: full-screen DOS box and back, and a
  plain shutdown powers the VM off."
- "Recovering a wedged engine", second bullet: after the second failed
  set the driver releases FULL; 4F02 answered 014F (2026-11-08, and
  2026-11-14 with an intact VBIOS image) and the shutdown did not power
  the VM off.
- "The core channel", fourth bullet: "Deactivating the core channel
  blanks the display ... The 'channel off, scanout on' state the VBIOS
  leaves after a VBE set is not reachable by deactivating a channel that
  owns the heads."
- `docs/history/hw-log.md` 2026-11-06 (line 3577): on the pure VBE path
  the VBIOS refused 4F02 for 1024x768 (014F) while 800x600 still set; it
  decides outputs and modes from the screen's EDID at each 4F02, and the
  capture card's DDC answers unreliably. 014F therefore has a second
  possible cause that has nothing to do with EVO.

## 2. The path and its contexts

| Entry | Called from | Context |
| --- | --- | --- |
| `nv50_native_probe` (`native.c:391`) | MODE_LIST, DISP_PORTS | ring-0 ioctl, interrupts on |
| `nv50_native_mode_set` (`native.c:878`) | MODE_SET (`vxd/ioctl.c:204`) | ring-0 ioctl, interrupts on; nv50.drv's Enable, ReEnable, RestoreDesktopMode |
| `nv50_native_release` (`native.c:1144`) | MODE_RELEASE; the failure path of the mode set | ring-0 ioctl; from SwitchToBgnd (INT 2Fh time) and Disable |
| `nv50_disp_init` / `_fini` / `_release` (`disp.c:916`, `:990`, `:945`) | the three above; `nv50_core_fini` (`core/bar.c:200`, outside `os_lock`) | as the caller |
| `nv50_disp_intr` (`disp.c:665`) | `nv50_intr_locked` (`core/intr.c:519`) | interrupt time, under `os_lock` (cli) |
| `nv50_disp_super_poll` (`disp.c:548`) | every wait; `nv50vxd_disp_tick` (`vxd/main.c:118`, every 20 ms) | ioctl, or VMM event time; stages run with interrupts on |
| flips, LUT, cursor shape | SCANOUT_BASE, PALETTE/GAMMA_SET, CURSOR_SET | ring-0 ioctl |
| cursor position | nv50.drv writes the cursor channel's user page (`drv16/hwcur.c:72`) | mouse interrupt time, in nv50.drv |

Facts that bound the analysis:

- No display wait runs under `os_lock`: the lock is held only around
  register pairs (`disp.c:467`, `:524`, `:934`, `:965`, `:1025`, `:1052`,
  `native.c:1202`).
- `os_time_us` is the TSC (`core/os/win9x_vxd.c:257`), calibrated at
  Device_Init (`vxd/main.c:179`): it advances with interrupts off and at
  interrupt time. `os_sleep_us` spins on it (`:263`). A time limit
  therefore always expires; and a wait freezes Windows for its length
  (one CPU, a ring-0 call is not pre-empted; hardware interrupts are
  served).
- A VMM time-out runs at event time, never inside a ring-0 ioctl: the
  tick and a mode set's poll do not interleave (`vxd/main.c:104`).

## 3. Inventory of waits and polls

"State" = `nv50_disp_log_state` (`evo.c:607`: INTR, enables, supervisor,
core and cursor channel, software counters, notifier, PLL/SOR/DAC, the
method mirror). Rule 7 for this engine: a bounded wait that logs that
state before anything else is written.

### 3.1 Core register waits

| # | Where | Waits for | Limit | Logs on timeout | After | Gap |
| --- | --- | --- | --- | --- | --- | --- |
| W1 | `power_wait`, `disp.c:184` (twice per `nv50_ior_power`, `:216`, `:218`) | 0x61a004/0x61c004/0x61e004 bit 31 clear | 2 s | one line, the register | goes on (nouveau: silent, goes on) | no state; adds up (section 4) |
| W2 | `nv50_ior_power`, `disp.c:221` | 0x61c030 bit 28 clear | 2 s | one line | goes on | no state; adds up |
| W3 | `init_regs`, `disp.c:824` | 0x6194e8 bit 1 clear (handover) | 2 s | line + state | `NV50_ERR_BUSY`, init unwinds | no retry, bit 0 not restored (R1) |
| W4 | `nv50_disp_wait`, `disp.c:556` | notifier done; runs stages | caller's (4 s mode set) | line + state | one more poll, lost request acked once, `-1` | none for rule 7 |
| W5 | `nv50_disp_release`, `disp.c:955` | core channel not busy | 100 ms | warning, 0x610200 | releases anyway | no state |
| W6 | `evo_wind`, `evo.c:91` | GET leaves 0 | 2 s | line + state | `-1` | none |
| W7 | `nv50_evo_wait`, `evo.c:123` | room in the push buffer | 2 s | line + state | `-1` | not latched: every later push waits 2 s and dumps again (flips, cursor, LUT) |
| W8 | `core_wait_inactive`, `evo.c:301` | 0x610200 bit 31 clear for 500 us | 2 s | line + state | `NV50_ERR_HW`, init unwinds | no retry (R1) |
| W9 | `core_drain`, `evo.c:343` | channel not busy; runs stages | 2 s | line; state unless `nv50_disp_super_recover` finds an ack latched (`disp.c:531`) | goes on to the deactivation | no state in the latched-ack branch |
| W10 | `core_fini_wait`, `evo.c:367` | 0x610200 state bits clear, or state 0x02 | 100 ms (a channel not ours), 2 s (ours) | ours: line + state; foreign: warning, 0x610200 | goes on (nouveau: error, goes on) | no state for the foreign channel, which is the re-take's interesting one |
| W11 | `curs_wait_state` in `curs_chan_init`, `curs.c:79`, `:86` | cursor channel state 0, then 1 | 2 s each, per head | one line, the register | no hardware cursor | no state; adds up |
| W12 | `curs_chan_fini`, `curs.c:118` | cursor channel state 0 | 2 s per head | one line | goes on (as nouveau) | no state; adds up |
| W13 | `curs_space`, `curs.c:145` | FREE >= 4 | 100 ms | one line, once | position lost | none (a position, not the engine) |
| W14 | `nv50_bar_flush`, `core/bar.c:214` (every EVO kick, `evo.c:65`) | 0x070000 bit 1 clear | 2 s | one line | goes on | not PDISPLAY; none here |
| W15 | `init_condition_time`, `core/bios/init.c:529` (IED scripts in the stages) | a script condition | 2 s (100 x 20 ms) | warning | skips to RESUME | none |
| W16 | `nv50_bios_exec`, `core/bios/init.c:963`; `init_repeat`, `:389` | end of script | none: opcode count and nesting are the ROM's | - | - | unbounded on a damaged image |
| W17 | `raise_scl`, `core/disp/i2c.c:69` (probe only) | SCL high | 2.2 ms per clock | caller: "no EDID" | transfer fails | none |

nouveau has the same 2 s limits (`nvkm/engine/disp/nv50.c:73`, `:205`,
`:224`, `:575`, `:594`, `:604`, `:951`, `:983`, `:1564`;
`dispnv50/disp.c:145`, `:179`, `:211`; `dispnv50/core507d.c:65`) and logs
one line or nothing at each. It has no opcode budget in `nvbios_exec`.

### 3.2 Interrupt time

| # | Where | What | Limit | Gap |
| --- | --- | --- | --- | --- |
| I1 | `nv50_intr_locked`, `core/intr.c:498`; `irq_service`, `core/os/win9x_vxd.c:565` | a source counted as handled is re-armed (`:557`); if it is still asserted the line fires again at once | none | **silent endless loop**; at most one warning |
| I1a | the same, `core/intr.c:519-536`: PDISPLAY with no owner | enables cleared, nothing acked, logged once | none if the PMC bit stays | part of I1 |
| I1b | `nv50_disp_intr`, `disp.c:671-680`: released engine | enables cleared, counted, nothing acked | none | part of I1 |
| I2 | `nv50_disp_intr`, `disp.c:685`, `:690` | bit loops | 9 and 5 passes | none |
| I3 | `nv50_disp_intr`, `disp.c:715-732` | unknown INTR_0/1 bits | masked after 1000 (`NV50_DISP_INTR_STORM`) | none |

### 3.3 OS layer and glue

| # | Where | What | Limit | Gap |
| --- | --- | --- | --- | --- |
| O1 | `os_sleep_us`, `win9x_vxd.c:263` | spin on the TSC | the argument | none |
| O2 | `time_calibrate`, `win9x_vxd.c:241`, `:244` | Get_System_Time advancing | 5 x 10^8 VMM calls, silent meanwhile | none while it runs at Device_Init with interrupts on (it does) |
| O3 | `com1_putc`, `win9x_vxd.c:72`, inside `os_log`'s cli | UART transmitter empty | 100000 port reads per character | a UART that is there and never empties costs that for every character of every line, interrupts off; not latched |
| T1 | `nv50vxd_disp_tick`, `vxd/main.c:118` | no loop; runs a stage at event time | the stage's | does not notice a channel busy with nothing recorded |
| D1 | `drv16/hwcur.c:72` | FREE >= 4 | 2000 reads | none |
| D2 | `vbe_set_mode` and every INT 10h (`drv16/vbe.c:162`; the VDD's at Disable) | the VBIOS's code | none, not ours | the shutdown hang of item 2 lives here |
| H1 | `hal32/flip.c:274`, `:396`, `:677-685` | scan line, flip taken (SCANOUT_STATUS reads) | 5 ms, 100 ms (GetTickCount) | none |

`drv16/dbgprint.c:212` (`while (is_transmit_empty() == 0);`) is inside
`#ifdef FULL_SERIAL`, which no build defines.

### 3.4 Count

17 core waits: 16 with a time limit, 1 (W16) without. With the limit, 7
log no PDISPLAY state (W1, W2, W5, W10 foreign, W11, W12, W9's latched
branch). 1 unbounded interrupt-time loop (I1). 3 structural gaps: no
latch after a channel stall (W7), no budget over a whole attempt
(section 4), no recovery after W3/W8 or with a busy channel (section 5).

## 4. The limits do not add up

Worst case of one MODE_SET on an engine that answers nothing, from the
code: the init's power waits, 3 DACs x 2 + 2 SORs x 3 + 3 PIORs x 2 = 18
waits of 2 s (`disp.c:894`, for the IORs 0x610184 reports); the handover
2 s; the pre-init deactivation 2.1 s; W8 2 s; the first push 2 s; the
cursor channels 8 s: 52 s. The set: 2 s + 4 s. The second attempt: fini
8 s, init 52 s, set 6 s. The FULL release: 8 s. About 130 s of spinning
in ring 0, some forty log lines, the same state dump a dozen times. Loud,
and for the user a hang.

## 5. Recovery today

`nv50_native_mode_set` (`native.c:973-1077`):

- A set that fails (`nv50_disp_set_heads`) with 0x610200 bit 31 clear:
  fini, init, the same set once more (`NATIVE_SET_ATTEMPTS` 2). Measured
  8 of 8 for the set that died in a channel taken too early (2026-11-14).
- A set that fails with bit 31 set: "not tried again" (`:1056`), FULL
  release, `NV50_DISPS_FAILED`.
- An init that fails (`:989-996`: W3, W8, the first push, the memory):
  `NV50_DISPS_FAILED` at once. No second attempt, no release: 0x6194e8
  bit 0 stays cleared and INTR_1 bit 8 acked after a W3 timeout, although
  the VBIOS still holds the engine (bit 1).
- After any of these nv50.drv sets `native_failed` and calls 4F02
  (`drv16/modes.c:381-409`); the native path stays off until the reboot.
- `vxd/ioctl.c:216` starts the supervisor tick after a failed MODE_SET
  too when `c->disp` is still there.

## 6. Item 2: why the fallback cannot work after a FULL release

What FULL does (`native.c:1192-1208`): `nv50_disp_release` (enables off),
`nv50_disp_fini` (the core channel deactivated: the armed heads fall to
the 8x5 placeholder raster, the SOR is detached), 0x610010 back to the
VBIOS's value, 0x6194e8 bit 0 set (the hardware answers with bit 1 and
INTR_1 bit 8).

The INT 10h mode sets on record, by the core channel's state when the
VBIOS started:

| Channel when the VBIOS's set starts | Result | Record |
| --- | --- | --- |
| the VBIOS's own parked state, `0x48070008` (after its POST and x86 display init) | works | every VBE boot; "The VBIOS's EVO state under a VBE desktop" |
| ours, running, idle (`0x2d0b001b`), 0x610010 ours, 0x6194e8 bit 0 clear | works: the VBIOS sets bit 0 itself, the channel goes to `0x0d07001b`, it runs the set through EVO with its own stage handshake | 12 DOS-box round trips and the shutdowns after them, VM 2026-11-14; five on the i3, 2026-11-15 |
| ours, deactivated (`0x49000008` / `0x490e0008`), 0x610010 = 1, bit 0 set by us | 4F02 = 014F; mode 3 at shutdown lights nothing, the VM does not power off | 2026-11-08, 2026-11-14 (intact ROM image) |
| the VBIOS's, deactivated by our fini under it (`0x0d070008`) | 4F02 = 014F | the first VM attempt, 2026-11-08 |

So the registers FULL restores (0x610010, bit 0) are not what the VBIOS
needs. What it needs, on this evidence, is a core channel that runs: its
mode-set code takes over a live channel and pushes through it, and it
starts a channel from nothing only in the x86 display init of its POST
("the good state followed the VBIOS's x86 display init, which the init
scripts do not contain", third bullet of "Recovering a wedged engine").
After our deactivation there is no channel to take and no scanout to
keep; the VBIOS's set waits out its own limit and answers 014F, and its
text-mode set at shutdown does the same or does not return.

This is an inference from four rows, not a traced fact: no register
trace of a failing 4F02 exists. The second possible cause (the VBIOS
refusing the mode after its own EDID read, 2026-11-06) is not excluded
for the 014F; it does not explain the dark shutdown. M3 and M4 in
section 13 settle both.

Proposal (the ladder's last rung, section 8): the failure path never
deactivates. It leaves the engine as a DOS-box switch finds it: the
channel initialised again without a mode set (fini, init: the measured
recovery, `0x490a001b` idle), interrupts off, nothing pending, marked
released, 0x610010 ours, bit 0 clear: policy LEAVE. The VBIOS's 4F02
then takes the channel itself. `NV50_PARK_FULL` stays in the API for
experiments (`DisplayRelease=1`) and is no longer used by the core.

The difference to a DOS-box switch: there the armed state is a real mode
of ours, here it may be the placeholder raster or the VBIOS's stale text
mode. Whether the VBIOS's set minds is M3.

## 7. Closing the gaps

Each fix names its nouveau counterpart; "ours" means nouveau has none.

**G1, interrupt storm guard (I1; ours; Linux has it in the kernel,
`kernel/irq/spurious.c`, for unhandled lines only).** In
`nv50_intr_locked`, after the handlers and before the re-arm: read
NV_PMC_INTR_HOST again. If a bit that was in `stat` and counted as
handled is still set, count it (`c->intr_stuck_n`, per pass, reset by a
pass that leaves none). At `NV50_INTR_STUCK` (1000, the value
`NV50_DISP_INTR_STORM` uses) consecutive passes: log, as errors,
PMC_INTR_HOST and PMC_INTR_EN_HOST, then for each stuck unit its status
and enable words (PDISPLAY: INTR_0, INTR_1, 0x610028, 0x61002c,
0x610030, 0x610200, 0x6194e8, `c->disp` present / released; PFIFO and
PGRAPH: their INTR and INTR_EN), then take the existing path of an
unhandled source: `c->intr_unhandled |= bits`, `c->have_irq = NV_FALSE`,
return unarmed. `irq_service` then answers "not ours"
(`*irq_pmc_en == 0`), the shared line is free, fences and the supervisor
poll. The log lines are written inside the ISR with interrupts off; that
is what `os_log` is built for (`win9x_vxd.c:196`). 1000 passes of a
level-triggered line take milliseconds.

**G2, the state at every timeout, once per attempt (W1, W2, W5, W9, W10,
W11, W12).** One helper in `disp.c`, `disp_timeout(c, what, reg)`: the
existing one line, then `nv50_disp_log_state` unless this attempt logged
it already (`d->attempt` counter set by the caller, `d->state_logged_at`).
Later timeouts of the same attempt add "state above". Keeps rule 7 and
ends the dozen identical dumps of section 4.

**G3, a budget per attempt (section 4; ours).** `struct nv50_disp` gets
`timeouts` (this attempt) and `deadline_us`. `disp_ms(c, ms)` returns
the limit to use: `ms` normally; 50 ms once `timeouts` is non-zero; 0
(one read) past the deadline. Every wait in the table takes its limit
through it and reports through `disp_timeout`, which increments
`timeouts`. `nv50_native_mode_set` sets the deadline per attempt
(`NV50_DISP_ATTEMPT_MS` 8000: an init is 20-50 ms and a set under 100 ms
when they work; the 4 s notifier limit and one 2 s register limit fit).
A power wait that times out does not fail the init (nouveau goes on
too); it only shortens what follows. Worst case per attempt: 8 s; of a
whole MODE_SET with the ladder of section 8: under 30 s.

**G4, the stall latch (W7; ours).** `struct nv50_evo_core` gets
`stalled`. `evo_wind` and `nv50_evo_wait` set it at their timeout;
`nv50_evo_wait` answers `-1` at once while it is set, logging every
256th refusal. Cleared by `nv50_evo_core_init`. `nv50_native_scanout_base`
and the cursor and LUT calls then fail in microseconds instead of 2 s
each; the next MODE_SET sees `stalled` (or `errored`) and starts on the
ladder's rung 1 instead of pushing into the dead channel.

**G5, the script budget (W16; ours).** `nv50_bios_exec` counts opcodes
in `init->ops` already. A top-level run stops, loudly, with
`NV50_ERR_HW` at `NV50_BIOS_OPS_MAX`, and at a nesting depth of 16
(`init->nested`). The value: four times the largest count any script of
`core/tests/bios/gts250-scripts.txt` and of card B's ROM reaches in
`test_bios` (the implementer reads it from the test's output; the POST's
script 0 is the largest). Checked by the existing golden traces: no
script of the ROM may hit it.

**G6, the tick watches the channel (T1; ours).** `nv50_disp_watch(c)`
called from `nv50vxd_disp_tick` after the poll: when 0x610200 bit 31 has
been set at every tick for 2 s (100 ticks) with nothing recorded and no
stage running, log the state once (G2) and call
`nv50_disp_super_recover(c, "tick")`, which acks a lost request once or
says why not. A flip's UPDATE that loses its stage interrupt is then
loud within 2 s instead of at the next mode set.

**G7, COM1 (O3; ours).** `com1_putc` counts timeouts; at 16 in a row
`com1_absent = NV_TRUE` and one line goes to the ring. To check against
the 2026-11-15 phantom-port finding before writing it
(`docs/environment.md` section 6): if `LogTo` already keeps COM1 off on
a PC, this is two lines of belt and braces.

**G8, the tick after a failure.** `vxd/ioctl.c:216`: start the tick only
when `r == NV50_OK`.

Not changed: W4, W6, W8 (complete); W13, W14, W15, W17, D1, H1 (not the
engine's state); the supervisor's rule that no stage is skipped and no
ack is written twice.

## 8. The recovery ladder

### 8.1 What the registers tell

From `docs/hw/display.md` ("The core channel", "The supervisor",
"Release and DOS boxes", "Recovering a wedged engine"). C = 0x610200, H =
0x6194e8, S = 0x610030.

| State | Signature | Meaning | Recovery | Measured |
| --- | --- | --- | --- | --- |
| E0 | C `0x48000008` or `0x48070008`, 0x610010 = 1; H `0x803` and INTR_1 bit 8 under VBE | the VBIOS's, parked | init with the handshake | every boot |
| E1 | C bits 0x13 set, bit 31 clear, H bit 1 clear | a channel left running (ours, `--keep`, a run that never finished) | pre-init deactivation (100 ms cap), init | 2026-11-08 |
| E2 | H bit 1 set or INTR_1 bit 8; C `0x0d07001b` / `0x0f07001b` | the VBIOS took it (DOS box, shutdown) | handshake, deactivate (`0x0d020008`), unstick, init, idle for 500 us | 12 of 12, 2026-11-14 |
| E3 | C bit 31, a supervisor request recorded or in INTR_1 | an UPDATE in flight | poll: the stages run | every mode set |
| E4 | C bit 31, nothing recorded, INTR_1 0x70 clear, S bit 31 clear | a request whose interrupt was lost | one ack without a stage (`nv50_disp_super_recover`) | by hand, 2026-11-08: the engine moved on |
| E5 | C bit 31 with S bit 31 latched (`0x800002b0`), or still busy 2 s after E4's ack; `0x8f0d001b`, deactivated `0x8f0d0008` | busy for good | none known short of the POST's script 0 | 2026-11-08 |
| E6 | `core.errored` (ERROR interrupt), C idle | a method refused (ERROR 5 code 08 on the UPDATE) | fini, init, set again | 8 of 8, 2026-11-14 |
| E7 | notifier never done, no supervisor, C idle (`0x490a001b`), methods in the assembly copy only | the set went into a channel not ready | fini, init, set again | 8 of 8, 2026-11-14 |
| E8 | H bit 1 still set 2 s after bit 0 was cleared (W3) | the handover is not answered | none known; the engine is still the VBIOS's | never seen |
| E9 | W8: C not idle for 500 us within 2 s after the init write | E4 or E5 at init | as E4, then E5 | Linux, 2026-11-08 (`0x8d0f001b`, before the idle wait) |

E4 and E5 differ only by what one ack does; E5 is known only after it.

### 8.2 The ladder in `nv50_native_mode_set`

One function `native_recover(c, n, r)` decides the next rung from the
failed step and the registers; each rung is logged as an error with its
number, the signature it saw and the registers C, H, S, INTR_1.

- **Rung 0**: the path as it is (re-take after a release, init if
  needed, set).
- **Rung 1, clean re-init** (exists for a failed set; new for a failed
  init other than E8, and for `stalled`/`errored` found on entry): C not
  busy: `lut_free`, `nv50_disp_fini`, init, set. Once.
- **Rung 2, drain** (new; replaces "not tried again", `native.c:1056`):
  C busy: `core_drain`'s loop for up to 2 s (stages run), then
  `nv50_disp_super_recover` once (E4). C idle afterwards: rung 1. Still
  busy: E5.
- **Rung 3, PDISPLAY reset** (new, **off until M1 and M2 pass**): for
  E5 only. nouveau's sequence for the engine's reset, the one its
  script interpreter runs for the POST's `INIT_IO` on port 0x3c3
  (`nvkm/subdev/bios/init.c:1639-1651`; ours `core/bios/init.c:621-632`):
  VPLL 0x614100 and 0x614900 parked, 0x00e18c bit 17, PMC_ENABLE bit 30
  off, 10 ms, on, the PLL words, 10 ms. Then the caps copies and rung 1.
  Wrapped as `nv50_disp_reset(c)` in `disp.c`, logging the state before
  (rule 7) and C, S, H after. `nv50tool disp-reset` runs it alone.
- **Giving up**, by what was reached:
  - **A, never taken** (E8): 0x6194e8 bit 0 set again (the one write
    the init made), `c->disp` finished without a deactivation
    (`nv50_disp_fini` leaves a VBIOS-held channel alone already,
    `disp.c:1007`). The VBIOS's state is untouched; the VBE fallback is
    the VBE path of every boot.
  - **B, alive** (C idle, the sets fail): fini, init without a set
    (rung 1's first half), cursor channels down, `nv50_disp_release`,
    LEAVE. Section 6's proposal. If that last init fails: C.
  - **C, busy for good** (E5 with rung 3 off or failed): nothing more is
    written. `nv50_disp_release` (enables off), no fini, no handback.
  - In all three: `NV50_DISPS_FAILED`, `c->fb_offset = 0`, the error
    returned as today; nv50.drv tries 4F02.

What the user sees: A and (if M3 holds) B: the desktop through the VBE
path for this session, one error block in the log, the native path back
after a reboot. C: a dark screen; the log's last error line says the
engine is busy for good and names the power cycle; the shutdown may not
finish (D2). C is reachable today only through a dropped stage (a test
hook) or a hardware fault.

The ladder runs at most: rung 0, rung 2, rung 1, (rung 3, rung 1), the
give-up init: five attempts of 8 s at worst when every one times out,
and each later one is cut short by G3 once the first has (50 ms limits):
under 30 s.

### 8.3 Release and fini

- `nv50_native_release`: unchanged for LEAVE and FINI. FULL remains for
  `DisplayRelease=1` only.
- W5's timeout (the release finds the channel busy) logs the state (G2)
  and records `n->released_busy`: the next MODE_SET then starts at rung
  2 after the handshake instead of pushing a set at once.
- `nv50_disp_fini` of an engine that timed out in this attempt takes its
  limits through G3: 50 ms each instead of 2 s.

## 9. The test switch

Registry, `HKLM\Software\nvlegacy\nv50` (DWORD, absent = 0), read by
`vxd_reg_number` at every MODE_SET so a test arms it without a reboot:

- `DispTest` = `kind << 8 | count`: the next `count` occurrences.
  - 1: `nv50_disp_set_heads` answers `NV50_ERR_TIMEOUT` before it pushes
    anything (new hook `fail_set`): the engine is healthy; exercises the
    ladder's bookkeeping and the give-up path B.
  - 2: `core_wait_inactive` accepts the first idle read (new hook
    `early_take`, nouveau's behaviour): at a DOS-box re-take about every
    second set dies as on 2026-11-14 (E6/E7), rung 1.
  - 3: `fail_init` 1-3 in the low byte's place (existing hook), count 1.
  - 4: a supervisor request dropped (`skip_super`, existing): E4, rung 2.
    With count 1 at stage 1 it produced E5 on 2026-11-08: on the card
    only as the last test of a session (section 12.3).
  - 5: `nv50_disp_intr` returns without acking a supervisor bit (new
    hook `stick_intr`): the storm guard G1 must trip. Interrupts are
    polled for the rest of that boot.
  - 6: the storm guard G1 allows `count` x 1000 passes instead of 1000
    (255: about a quarter of a million): for 12.4, to see what the code
    of 2026-11-09 would have done.
- `DispFallback`: 0 the new give-up (B: LEAVE after a re-init); 1 the
  old one (FULL); 2 LEAVE without the re-init. For M3 only.

The hooks live in `nv50_disp_hooks` (`core/disp/disp.h:254`), which is in
every build already and is all zero without the registry values.
`nv50tool` gets `--fail-set N`, `--early-take`, `--stick-intr`.

## 10. Unit tests (`make test`)

The fake card (`core/tests/fake_os.c`) has virtual time (`os_time_us`
counts, `os_sleep_us` adds), so every limit is testable in milliseconds
of real time. New in `core/tests/fake_os.h`: `fake_log_count(substr)`
(lines logged containing a string) and `fake_reg_sticky(off, mask)`
(writes do not clear those bits), both a few lines.

`core/tests/test_disp.c`:

1. Each wait W1-W12 against a register that never answers: returns
   within its limit of virtual time; exactly one "PDISPLAY state" block
   per attempt (G2); the second timeout of the attempt takes 50 ms (G3).
2. A whole `nv50_disp_init` on a fake that answers nothing: under
   `NV50_DISP_ATTEMPT_MS` of virtual time.
3. `nv50_evo_wait` after a stall: the second call returns at once (G4);
   after `nv50_evo_core_init` it works again.
4. Storm guard: INTR_1 bit 4 sticky and PMC_INTR's DISP bit set: 1000
   calls of `nv50_intr`, then `have_irq` false, PMC_INTR_EN 0, one error
   block; with the bit not sticky 100000 calls leave `have_irq` true.
   The same with no `c->disp` (I1a) and with a released engine (I1b).
5. `nv50_disp_watch`: busy for 100 ticks with nothing recorded: one
   state block, one ack; busy with a request recorded: nothing.

`core/tests/test_native.c` (beside the existing "a set that dies once",
`:1094`, and "a failed set releases the engine", `:1119`, which changes:
0x6194e8 bit 0 stays clear, `core.disp` stays, released):

6. E8: 0x6194e8 bit 1 sticky: `NV50_ERR_BUSY`, bit 0 set again, 0x610010
   not written, 0x610200 not written.
7. Init fails once (`fail_init` 3, count 1): rung 1, the mode comes up,
   `set_retries` 1.
8. Busy after a failed set, the busy bit clearing on the ack (the fake's
   0x610030 behaviour): rung 2 then rung 1, mode up.
9. Busy for good (0x610200 bit 31 sticky): give-up C: no write to
   0x610200, 0x610010, 0x6194e8 after the decision
   (`fake_reg_write_seq`), state FAILED, under 30 s of virtual time.
10. `fail_set` 2: give-up B: 0x610200 = `0x01000013` written last (the
    re-init), enables 0, `d->released`, 0x6194e8 bit 0 clear.
11. `DispFallback` 1 reproduces today's register sequence (the old test).

`core/tests/test_bios.c`: a script that jumps to itself through
INIT_REPEAT / a sub-script stops at the budget with `NV50_ERR_HW` (G5);
the golden traces are unchanged.

`make watcom-check` for rule 2 (no new language features are needed).

## 11. In the VM

After the unit tests, with the lead's VM loop (`tools/vm/cycle.sh`,
`tools/vm/dosbox-rt.sh`, the log ring and COM1). Each run keeps the ring
and the capture.

1. Regression: boot, the gates of `tools/vm/gates.sh`, `dosbox-rt.sh 12`:
   no retry, no new line in the log except the tick's.
2. `DispTest` 0x0201 (early take) with `dosbox-rt.sh 12`: the re-takes
   that die come back through rung 1; 12 desktops.
3. `DispTest` 0x0301..0x0303 at a ReEnable (a mode change from Display
   Properties): rung 1, mode up.
4. `DispTest` 0x0102 (two failed sets) at a ReEnable, `DispFallback` 0,
   1, 2 in turn: M3 (section 13). For each: AX of 4F02, the capture
   card, 0x610200 / 0x6194e8 / 0x610010 / 0x610af8 through the monitor
   (`xp`) before and after the 4F02, then Start, Shut Down: does the VM
   power off.
5. `DispTest` 0x0501 (stuck interrupt): the guard's block in the log
   within a second, the desktop stays usable (polled), reboot.
6. `DispTest` 0x0401 last: rung 2, or E5 and give-up C. After E5 the
   card needs `nv50tool --force post` and a fresh VM start
   (`docs/environment.md` 4.5 row 3).

Then the same on the i3 through nvagent for 1, 2 and 4 (card A, no QEMU
aids): the VBIOS there is another build (`docs/hw/card.md`).

## 12. On the card under Linux

Run on card B, 2026-11-15: 12.1, 12.2 and 12.4 (L1 to L4), results in
`docs/hw/display.md` ("Recovering a wedged engine", "What survives the
VM's POST"). 12.4 found item 1's cause outside the engine (a pending
interrupt with PMC_INTR_EN left on); `DispTest` kind 6 was not needed,
the storm guard is not in that path. 12.2's stage choice is `nv50tool
--skip-super-at 2|3`, its single failing init `--fail-init-count 1`.
12.3 ran on 2026-11-18 (the owner at the EIZO): M1 yes, M2 no
(`docs/hw/display.md`, "Recovering a wedged engine"); rung 3 stays off.

`make hw-test` first (a card nothing has used since the host booted, or
after the recovery of `docs/environment.md` 4.5; never while the VM
runs). Then, with `nv50tool`:

### 12.1 Regression

`disp-init`, `native-set` with each `--release`, `disp-set --cycles 20`:
as before, no new log lines.

### 12.2 The ladder

- `native-set --fail-set 1`, `--early-take` after a state E2 (leave a VM
  session in a full-screen DOS box, then bind to vfio), `--fail-init 3`:
  rung 1 each, the mode on the capture card.
- `native-set --skip-super 1` with the drop at stage 2 or 3: E4, rung 2.

### 12.3 The reset (M1, M2), last in a session

- `disp-set --skip-super 1` at stage 1: E5 (`0x8f0d001b`). `disp-state`.
- `nv50tool disp-reset`: 0x610200, 0x610030, 0x6194e8, 0x610010 after
  it. M1: is bit 31 clear.
- `disp-set`: three stages? The capture card: a picture? M2. If dark:
  `dump` of 0x610000-0x61ffff against the same dump of a good state
  (the 2026-11-08 comparison names 0x610600-0x61063c, 0x610740-0x6107f4,
  0x610080, 0x610ac0/c4, 0x61c704-0x61c7fc, 0x61cf04-0x61cffc).
- Recovery whatever happens: `nv50tool --force post`, then a VM start.

### 12.4 Reproducing item 1

The question is what survives the VM's POST. For each state below: make
it on Linux, save `disp-state` and a `dump` of 0x610000-0x61ffff plus
0x100, 0x140, 0x200 (PMC), start the VM paused (`-S`), read the same
registers through the monitor (after the bus reset, before the ROM),
continue to the boot menu, read again (after the POST), then boot with
the ring, COM1 and debugcon captured and the host's `/proc/interrupts`
line of the card sampled every second.

| State | How | Why |
| --- | --- | --- |
| L1 | `native-set --release full` | the FULL-release state (bit 0 set, channel deactivated) |
| L2 | `disp-set --keep` | a channel left running with a mode |
| L3 | `native-set --hold 60`, SIGKILL during the hold | channel running, 0x61002c = 0x370 and PMC_INTR_EN still on: an interrupt source armed with no owner (the 2026-11-07 class) |
| L4 | a VM session ended inside a full-screen DOS box (`hmp quit`), then `native-set` on Linux without `disp-init` | the 2026-11-08 wedge's entry state (E2 on Linux) |
| L5 | L3 killed between the UPDATE and stage 3 (`--skip-super 1`) | E5; needs 12.3's recovery; last |

Outcome to record per state: which registers the POST left changed
against a clean boot; whether Windows reaches the desktop; with G1 in,
whether the guard trips and what it names. If no state reproduces the
hang with the guard held back (`DispTest` kind 6), item 1's 2026-11-09
instance stays
unexplained and is closed on the inventory alone (section 15).

## 13. What must be measured to decide

| # | Question | Where | Decides |
| --- | --- | --- | --- |
| M1 | Does PMC_ENABLE bit 30 (nouveau's 0x3c3 sequence) clear a core channel busy for good? | Linux, 12.3 | whether rung 3 exists. **Yes** (2026-11-18: 0x610200 `8f0d0008` -> `48000008`) |
| M2 | Does a native set after it show a picture, and if not, which of the registers of the 2026-11-08 diff make it | Linux, 12.3 | whether rung 3 ends in a desktop or only in a quiet engine. **No picture** (2026-11-18: RESERVED_METHOD at 0x0080; with the diff's groups or all 340 differing registers written back, at 0x0780); a POST (init tables and display scripts) brings it back. Open: whether the display scripts alone do |
| M3 | After two failed sets: 4F02's answer, the picture and the shutdown for `DispFallback` 0 (re-init, LEAVE), 1 (FULL), 2 (LEAVE as it is) | VM 11.4, then the i3 | item 2's proposal; the default |
| M4 | In the failing case of M3: the trace of 0x610200, 0x6194e8, 0x610024, 0x610030 during the 4F02 (`xp` every 2.6 ms, as on 2026-11-08), and 4F02 for 640x480 (0x101, 0x111, 0x112) and 800x600 after the 014F | VM | whether the VBIOS fails at the channel (section 6) or refuses the mode (EDID, 2026-11-06); whether nv50.drv should try a smaller VBE mode |
| M5 | After M1's reset inside the VM (`DispTest` extension, only if M1 passes): does the VBIOS's 4F02 and its mode 3 work | VM | whether give-up C can end in a VBE desktop and a clean shutdown |
| M6 | What of PDISPLAY and PMC survives the VM's POST (12.4) | Linux + VM | item 1's cause |
| M7 | The largest opcode count of a script on both ROMs | `make test` | G5's constant |

## 14. Steps

Each a commit (`stab: disp: ...`), `make test` and `make watcom-check`
green after each; the VM and card steps wait for the lead's slot.

1. `fake_log_count`, `fake_reg_sticky`; tests 1-5 written against the
   code as it is, the expected failures marked.
2. G1 (storm guard) with test 4; `stick_intr`.
3. G2 + G3 (`disp_timeout`, `disp_ms`, the attempt counter and deadline)
   in `disp.c`, `evo.c`, `curs.c`; tests 1, 2.
4. G4 (stall latch), test 3. G6 (tick watch), test 5. G8.
5. G5 (script budget) with M7's number; `test_bios`.
6. The ladder: `native_recover`, rungs 1 and 2, give-up A, B, C,
   `released_busy`; hooks `fail_set`, `early_take`; tests 6-11.
   `DispFallback` in the core as a hook field.
7. `vxd/ioctl.c`: `DispTest` / `DispFallback` read at MODE_SET;
   `nv50tool` options; `nv50_disp_reset` and `nv50tool disp-reset`
   (not wired into the ladder).
8. G7 after checking the 2026-11-15 COM finding.
9. VM: section 11, steps 1-5. Card: 12.1, 12.2. Then M3/M4 and the
   default of `DispFallback`.
10. Card: 12.4 (item 1), then 12.3 (M1, M2), then VM 11.6. Rung 3 wired
    in only if M1 and M2 pass; M5 after it.
11. The i3: 11.1, 11.2, 11.4.
12. Documents (below); the two items leave `docs/open-points.md`.

Documents when done: `docs/hw/display.md` ("Recovering a wedged engine":
the ladder as measured, the states table; "Release and DOS boxes": what
the VBIOS needs, with M3/M4; "Open": the two bullets this closes),
`docs/environment.md` 4.5 (the rows for the wedges, `disp-reset`),
`docs/architecture.md` (display: the budget, the ladder, the guard),
`docs/testing.md` and `docs/tools.md` (`DispTest`, `DispFallback`,
`disp-reset`, the new nv50tool options), `vxd/README.md`,
`core/disp/README.md`, `docs/hw/STATUS.md` (the runs).

## 15. Risks, and what stays open

- **The guard trips on a legitimate burst.** 1000 consecutive passes in
  which a handled source is still set after its handler: a PGRAPH trap
  storm from a broken client could do it. The consequence is polling,
  not a failure, and it is logged; the count is a constant to raise.
- **50 ms after the first timeout is too short for something real.** The
  measured waits are 32 ms (the deactivation of an idle channel) and up
  to 15.4 ms (the busy flag after the unstick). A first timeout already
  means the attempt is lost; the next attempt starts with full limits.
- **Rung 2's ack on a channel that is busy for another reason** latches
  0x610030 bit 31 and makes E5 (2026-11-08). The existing rule holds:
  one ack, only with nothing recorded and nothing in INTR_1; never a
  second.
- **Give-up B pushes one more init into an engine that failed twice.**
  It is the measured recovery (8 of 8) without the set; if it fails the
  path is C, which writes nothing more.
- **`DispTest` kinds 4 and 5 wedge the card or the boot** by design.
  Kind 4 only as a session's last test; the recovery is on record.
- **The PDISPLAY reset is unmeasured** and resets the VPLLs under a
  running raster. It stays out of the driver until M1 and M2; as a tool
  command it runs on Linux first.
- **The FAILED state stays for the session.** A DOS-box return that goes
  through give-up B leaves the user on the VBE path until the reboot. A
  later native retry needs nv50.drv to drop `native_failed`; not in this
  plan.

Stays open after this plan:

- The cause of the 2026-11-09 hang, unless 12.4 reproduces it. The plan
  closes the item on its own terms (every wait bounded and loud, the
  interrupt path bounded, the engine recovered or given up in bounded
  time); the instance has no evidence left to examine.
- The shutdown after give-up C: the VDD's INT 10h is the VBIOS's code on
  an engine nothing can revive (unless M1 and M5 pass). A mini-VDD hook
  that keeps the VDD from calling it is the modeset plan's "DOS boxes on
  bare metal" work, not this one.
- Why the VBIOS cannot start from a deactivated channel, register by
  register (M4 gives the trace; the ROM's code is not read).
- E8 (the handover never answered) has never been seen; its give-up is
  written from nouveau's `-EBUSY` and tested on the fake card only.
- 0x610200 bit 25 and the engine's own sequence between the unstick and
  idle (`docs/hw/display.md` "Open") are not touched by this plan.
