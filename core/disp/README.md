# core/disp — native modesetting track

Port of nouveau's `nvkm/engine/disp/nv50.c` (EVO core channel, head
configuration, DAC/SOR programming via the VBIOS init tables) with the g84
class this chip uses, and of the dispnv50 side that drives it (core507d,
head507d, sor507d). Developed and tested on Linux through VFIO with
`nv50tool disp-*` commands, folded into the VxD when it can set the modes
VBE sets today (M7). Sets `NV50_COREF_NATIVE_DISP` when active. Plan and
status: `docs/plans/modeset-plan.md`; what the card showed: `docs/hw/STATUS.md`
(2026-11-08 "M3 and M4").

- `i2c.c` (M0): the bit-banged PNVIO I2C ports (`subdev/i2c/busnv50.c`,
  `bit.c`), used by the VBIOS interpreter (`core/bios`) and, from M2, for
  EDID reads.
- `disp.h`: the API and the state (`struct nv50_disp`, reached as
  `c->disp`, allocated by `nv50_disp_init`).
- `evo.c` (M3): the core channel. 64 KiB instance block with the 4 KiB
  RAMHT at offset 0 (`nvkm_ramht_new`; entries `handle, chid << 28 | chid
  | inst offset << 10`), the sync and VRAM ctxdmas (`nv50_dmaobj_bind`
  words for TARGET_VRAM/ACCESS_RW: flags0 0x0019003d, flags5 0x00010000;
  the access bits are required, the EVO answers INVALID_ARG without them),
  `nv50_disp_core_init` (deactivating a channel left running first), the
  4 KiB VRAM push buffer with nouveau's wait/wind/kick (507c headers,
  JUMP, the 5-dword GET distance, the 12 unusable tail dwords), UPDATE
  with the notifier, GET_CAPABILITIES, and the method mirror dump
  (`nv50_disp_chan_mthd`, g84 lists). The deactivation's state wait
  (`nv50_evo_core_fini`) is nouveau's "0x001e0000 clear" plus the state
  nouveau's core_init unsticks, `(ctrl & 0x009f0000) == 0x00020000`: the
  channel the VBIOS leaves after a DOS box reads 0x0d02001b and, after the
  deactivation, 0x0d020008, where the old wait took its 2 s timeout at
  every re-init; a foreign channel in another state is capped at 100 ms
  with one line, our own keeps the 2 s and the state dump.
- `disp.c` (M3, M7 prep): `nv50_disp_init` (caps copies, VBIOS handover
  at 0x610024 bit 8 / 0x6194e8, 0x610010, 0x61002c = 0x370, IOR power,
  the armed outputs from the hardware; a failed init unwinds through
  `nv50_disp_fini`), `nv50_disp_fini` (an UPDATE in flight drained, the
  core channel deactivated as nouveau's core_fini, interrupts off; the
  memory stays: `struct nv50_disp_mem`, the instance block, RAMHT,
  ctxdmas, push buffer and notifier, is allocated by the first init and
  kept in `c->disp_mem` until the core's fini, since the VBIOS keeps
  using the instance block 0x610010 points at after a release; a re-init
  clears the RAMHT, the push buffer and the notifier and rebinds the
  ctxdmas; outside os_lock), `nv50_disp_release` (the quiet release
  above), `nv50_disp_intr` (interrupt context: errors
  acked and recorded, vblanks acked, supervisor bits acked and left
  pending, other bits acked and counted, nothing logged),
  `nv50_disp_log_isr` (the poll reports the ISR's records),
  `nv50_disp_super` (stages 1.0, 2.0, 2.1 VPLL, 2.2 OnInt2 + rg/SOR
  clock, 3.0 OnInt3, through `core/bios`' interpreter; run with os_lock
  released behind a busy flag), `nv50_disp_super_poll` (the VxD's
  timer/DPC entry), `nv50_disp_super_recover` (a request whose interrupt
  was lost, acked at a wait's error exit or in the fini), the head/IOR
  state readers, IOR power and clocks, and `nv50_dac_sense` (M5:
  nouveau's DAC load detect with the BIT A test value, run on an idle DAC
  with or without the engine; it sees the owner's monitor, STATUS.md
  2026-11-08 M5). Divergence for clone (M5): the supervisor stages run
  the scripts and clock of every IOR attached to the head
  (`super_ior_next`), where nouveau takes the first one. PMC source
  0x04000000 reaches it from `core/intr.c` once `c->disp` exists. Test hooks
  `nv50_disp_hooks.fail_init/skip_super` (nv50tool `--fail-init`,
  `--skip-super`). Deactivating the core channel blanks the display on
  this card (STATUS.md 2026-11-08 M7 prep): `keep_channel` (nv50tool
  `--keep`) leaves it running at exit.
- `mode.c` (M4, M5): `nv50_head_atomic_check_mode`'s timing math,
  head507d's view/mode/core/base/ovly/dither/procamp methods,
  `SOR_SET_CONTROL` (SINGLE_TMDS_A/B by link; DUAL_TMDS at >= 165 MHz
  untested), `DAC_SET_CONTROL` + `DAC_SET_POLARITY` (M5: dac507d_ctrl,
  OWNER head and RGB_CRT, the sync polarities from the timing), and
  `nv50_disp_set_mode`, which takes a mask of DCB outputs (one TMDS, one
  ANALOG, or both = clone on one head with one timing), detaches every
  other OR the hardware shows on the head, pushes it all and runs the
  supervisor stages inside the notifier wait. `nv50_disp_timing_dmt`
  (M5): the DMT 60 Hz rasters of the desktop sizes, the output timing
  for an analog monitor without an EDID. M6 added
  `nv50_disp_view_calc`, nouveau's `nv50_head_atomic_check_view` math
  (none/centre: 1:1 centred, a larger source clamped; full: stretch;
  aspect: pillar/letterbox in 13.19 fixed point), and the scaling mode
  as a parameter of the mode set: the source size is the framebuffer's,
  the output timing the sink's, VIEWPORT_SIZE_IN/OUT carry the view and
  the hardware centres the out viewport (507d has no POINT_OUT method).
  The border colour (HEAD_SET_OVERSCAN_COLOR) is `nv50_disp_overscan_color`,
  default 0x010101 and not nouveau's black: a pure black border of
  certain widths makes the capture card drop the picture (STATUS.md
  2026-11-08 M6).
- `edid.c` (M6): EDID block 0 (identity, name, extension count) and the
  detailed timing descriptor to an `nv50_disp_timing` (digital separate
  sync only), plus the retried I2C read of block 0 and one extension.
  The output timing is the first descriptor (EDID 1.3+'s preferred
  mode); `nv50_disp_timing_1080p60` is the fallback when a sink has none.

- `curs.c` (M8): the hardware cursor. The cursor PIO channel (chid 7,
  `nv50_disp_pioc_init/fini`, its error interrupt at 0x610028 bit 23, the
  user page at 0x647000: FREE, UPDATE, SET_CURSOR_HOT_SPOT_POINT_OUT),
  brought up by `nv50_disp_init` after the core channel and taken down by
  the fini before it (not fatal when it fails: the engine runs without a
  cursor); `nv50_curs_point` (FREE >= 4, then the two stores, the image's
  top-left signed); the head's cursor methods (`head827d_curs_set/_clr`:
  CONTROL_CURSOR, OFFSET_CURSOR, CONTEXT_DMA_CURSOR), pushed by every mode
  set (`nv50_disp_set_mode`'s `cur`) and alone with an UPDATE by
  `nv50_disp_set_cursor`; and `nv50_cursor_convert`, USER's AND/XOR
  CURSORSHAPE (mono, or 8/16/32 bpp colour with vmdisp9x's packed row
  rule) into the 64x64 A8R8G8B8 image for COMPOSITION_XOR, which the card
  showed to be GDI's model pixel for pixel: alpha 0xff opaque, any other
  alpha the screen XOR the colour (so 0 transparent, 0x00ffffff invert).
  Every shape up to 64x64 is a hardware cursor; the image is always the
  64x64 layout because a W32_H32 cursor reads 256-byte rows (STATUS.md
  2026-11-08 M8). The cursor is composed before the scaler and after the
  LUT: desktop coordinates in every mode and depth.
- `native.c` (M7): the api.h display calls when the native path is in
  use, reached from `core/mode_vbe.c` (which keeps the VBE-era
  implementations for the other case), under the display policy since
  API 9 (docs/display-policy.md). State in `c->native` (`struct
  nv50_native`), which outlives the engine across a release. The probe
  (the first MODE_LIST or DISP_PORTS): the ROM from PROM into a 64 KiB
  `os_malloc` buffer, the DCB's two connectors as port 1 and port 2
  (an ANALOG and a TMDS entry each, both heads), one EDID read per port
  (3 tries; the entries share the DDC lines) parsed into its
  capabilities (`edid.c` `nv50_edid_caps_parse`: input type, range
  limits, the listed modes), and the load detect on the port's DAC when
  no head drives it; the screen is digital or analog by the EDID's input
  byte, analog by the load detect without one, else none. Only reads,
  the I2C bit-bang and the ~10 ms load test on an idle DAC, the VBIOS's
  picture stays. A failure is kept (state FAILED) and
  NV50_COREF_NATIVE_DISP stays clear. The policy's decisions are pure
  functions (`nv50_native_primary`, `_port_timing`, `_port_rates`,
  `_pick_hz`, tested): the primary is the only screen or the port
  mode_set_in.primary names (none found: port 1 blind, both signals at
  the no-EDID cap); a digital screen runs at its preferred timing (one
  TMDS link) with the desktop scaled in by its port's scaling, an analog
  one at the desktop mode's DMT timing (GTF when it declares GTF) at the
  refresh asked, inside its limits and the DAC's 400 MHz; MODE_LIST says
  per mode whether the primary takes it and at which rates, MODE_SET
  refuses a mode it cannot take (NV50_ERR_RANGE, nothing touched). The
  secondary (the setting on, a second screen) is head 1 with its own
  timing, set with head 0 in one UPDATE (`mode.c` `nv50_disp_set_heads`),
  off when nothing fits; flips, the LUT and the cursor go to both heads,
  SCANOUT_STATUS follows head 0, head 1 is turned off before a release.
  DISP_PORTS reports the ports, DISP_IDENTIFY points each head at a
  picture of its port's number.
  The mode table is fixed: 640x480, 800x600, 1024x768, 1280x1024,
  1600x1200, 1920x1080, 1920x1200 at 8/16/32 bpp (21 modes, id = index),
  pitch = width * bytes rounded up to 256 (the core surface's STORAGE
  pitch; also a 64-multiple for the 2D engine). MODE_SET puts the
  framebuffer at VRAM `NV50_NATIVE_FB_OFFSET` = 1 MiB (API 5; inside the
  scanout window `[0, bar1_ident)` every client uses as BAR1 offset 0 /
  GET_INFO fb_gpu, but above the VBIOS's first 256 KB, whose VGA planes,
  font and EVO instance block the desktop at VRAM 0 overwrote: rule 6;
  `nv50_disp_set_mode` refuses anything below `vram_rsvd_head`), reports
  it in `mode_set_out.fb_offset` / GET_INFO `fb_offset` (0 again after a
  release: the VBE path's base), initialises the engine on the first set
  and after a release (nv50_disp_init: the VBIOS handover runs, the init
  records `vbios_handover` and the VBIOS's 0x610010), then
  `nv50_disp_set_mode` with the sink's timing and the requested scaling;
  the engine stays up across mode changes (never fini while the desktop
  is on it). A failed set goes through the recovery ladder (below, "Loud
  waits and recovery") and, when that gives up, marks the path FAILED
  for the session so the display driver's VBE fallback runs. SCANOUT_BASE pushes HEAD_SET_OFFSET + UPDATE (no notifier;
  256-byte aligned offsets from `fb_offset` to the end of the window;
  below the base is the VBIOS's VRAM). SCANOUT_STATUS reads the
  head's raster (the sink's timing: 1125 lines at 1080p), `take_line =
  active_end` (an UPDATE is armed at the vertical blank; to measure on
  the card, later is the safe side for the HAL), and names the desktop's
  rows: `pic_first/pic_lines` (the out viewport, centred) and `src_lines`
  (the mode's height) for GetScanLine. PALETTE_SET (8 bpp: format I8,
  HEAD_SET_BASE_LUT_LO ENABLE/LORES, _HI = offset >> 8) writes the other
  table of a double-buffered LUT (two tables 4 KiB apart in one 8 KiB
  BO, head507d_olut_load's layout: 257 x (R, G, B, pad) u16, value << 6,
  entry 256 = entry 255) and points the head at it with an UPDATE, as
  nouveau does; the palette is kept across modes. GAMMA_SET (api.h,
  2026-11-10) uses the same tables: at 16/32 bpp a ramp other than the
  identity is loaded with HIRES (bit 30; head507d_olut's mode for cpp !=
  1), each entry `drm_color_lut_extract(v, 11) << 3` (head507d_olut_load),
  the identity turns the LUT off again (head827d_olut_clr); at 8 bpp the
  palette goes through the ramp. Every mode set and release puts the
  identity back; GAMMA_LUT reads the armed LUT methods back from the
  core channel's method mirror (evo.c's table). MODE_RELEASE parks the
  engine for the VBIOS: with every policy `nv50_disp_release` first (an
  UPDATE in flight drained for 100 ms, then 0x61002c = 0x610028 = 0,
  `super_pending` cleared, the engine marked `released`: the ISR acks
  nothing and only re-clears the enables, the supervisor runs no stage
  and writes no ack, one log line; the VBIOS takes the running channel
  itself and polls INTR_1 bit 8 for its own handover), then the policy
  (api.h): LEAVE (the default) = nothing more; FINI = `nv50_disp_fini`
  (the picture goes); FULL = the fini, then 0x6194e8 bit 0 set and
  0x610010 written back (ours, the inverse of nouveau's steal). The next
  MODE_SET finishes a released engine quietly (no stage, no ack; a channel
  the VBIOS took is left to it) and re-inits with the handshake on the
  bit 8 still in INTR_1. `nv50_native_fini` (core close) frees the ROM
  and the state. M8: CURSOR_SET converts the shape into the other half of
  a 2 x 16 KiB cursor image BO (our heap) and pushes the head's cursor
  methods with an UPDATE (HW), or turns the cursor off (HIDE, an empty
  shape, or SOFT: too large / no channel, then the display driver draws
  that shape); the shape is kept in `hwcur` and shown again by every mode
  set and re-take, the last CURSOR_MOVE position re-sent; CURSOR_MOVE
  subtracts the hot spot and writes the channel; GET_INFO `curs_lin` is
  the user page while the channel is up; a release parks the cursor first
  (off with an UPDATE, the channel deactivated: `curs_park`).

Every wait has a timeout and logs the PDISPLAY state first
(`nv50_disp_log_state`: 0x610020/24/28/2c/30, the channel registers,
PUT/GET, the error record, the method mirror), once per attempt (below,
"Loud waits and recovery"). Not ported: DP, LVDS, TV,
HDMI infoframes (the sink is driven as DVI), the base/overlay channels, the overscan compensation of nouveau's view math (an HDMI
connector property), scaler taps other than nouveau's TAPS_1. Two
heads: a head may drive several ORs (the blind port's DAC and SOR, M5),
and the secondary screen runs on head 1 (the display policy).

In nv50core.vxd (`vxd/ioctl.c`, `vxd/main.c`): MODE_LIST/MODE_SET bring
the core up first (ensure_ready) and log every step to COM1; a 20 ms
global time-out (`vxd_disp_tick_start`, from MODE_SET) runs
`nv50_disp_super_poll` while the engine is ours, so a supervisor request
the ISR records outside a mode set (a flip's UPDATE, a lost interrupt's
recovery) is run and the ISR's error records are reported; a release
that finishes the engine stops it. nv50.drv's side: `drv16/modes.c`
(`native_init`, `native_set`, `native_release`; SYSTEM.INI `[display]`
`NativeDisplay`, `DisplayRelease`; the display policy (primary,
secondary, scale1, scale2) from the driver's settings, the refresh from
DISPLAYINFO; `ValidateMode` and `FallbackMode` keep to what the primary
takes, 640x480 at 60 Hz when it cannot take the stored mode). The VxD
writes the primary's refresh rates into the display class key's MODES
values for Display Properties (`vxd/registry.c` `vxd_modes_refresh`).

Tests: `core/tests/test_cursor.c` (`make test`): the conversion (mono and
colour shapes, the 64x64 layout, every verdict), the cursor channel's
init/fini sequence and order, the position writes with negative values,
the head methods and their checks, the chid-7 error interrupt.
`core/tests/test_native.c`: the API v4 layout, the
table, the dispatch without a ROM, and with the card's ROM the whole
sequence nv50.drv runs on the fake card (probe with the EDID fallback,
list, set with the handover as the VM showed it, the 32 and 8 bpp
methods, scanout base/status, the LUT, the three release policies, the
re-init, a failed set) and the recovery ladder (tests 6-11 of
docs/plans/display-recovery-plan.md: E8 and give-up A, a failed init and
rung 1, rung 2 then rung 1, busy for good and give-up C, give-up B, the
three DispFallback forms, a stall found on entry). `core/tests/test_disp.c`:
tests 1-5 of the plan (every wait against a register that never answers,
the attempt's budget, a dead engine's init, the stall latch, the storm
guard, the tick's watch) and the M7 preparation (the
ISR's records and the poll's report, a lost supervisor request acked on
a wait's exit and never from the poll, the fini order by register write
sequence with the lock released, a failed init's unwind at each step and
the next init from the same instance memory), the 507c encoding, the
1080p60 head values against `ref/dumps/2026-11-08-nouveau-tmds.txt`'s
mirror, the view math (640x480, 1024x768 and 1280x1024 aspect on 1080p
-> 1440, 1440, 1350 columns; full; none/centre; the clamp), the EDID
parser on the capture card's EDID (`ref/dumps/2026-11-08-ms2130-edid.bin`,
embedded) and a DMT descriptor, the init register sequence, RAMHT and
ctxdma words, the pushes, interrupt and supervisor decode on the fake
BAR0; with the card's ROM (`$VM_DIR/gts250.rom` or `NV50_TEST_ROM`) the
whole mode set's methods (also scaled) and the three supervisor stages
with the IED scripts and the VPLL.

Tools: `nv50tool disp-probe` (DCB, connectors, DDC ack and EDID per
port, the load detect on every idle DAC), `disp-state` (read only),
`disp-init [--dump f] [--hold s]`, `disp-set [--out N[,M]] [--load-detect]
[--src WxH] [--scale none|centre|full|aspect] [--mode WxH] [--fill
bars|grey|white|black] [--overscan RRGGBB] [--hold s] [--dump f]` (output
timing from the first listed output's EDID, else `--mode` from the DMT
table, else the source's DMT raster for an analog-only set, else CEA
1080p60; `--out 1,2` is the clone; the pattern drawn at the source size),
`native-set [--outputs auto|tmds|dac|clone] [--src WxH] [--bpp 8|32]
[--scale m] [--hold s] [--release leave|fini|full]` (the VxD's sequence
through the api.h calls: core init, MODE_LIST, GET_INFO, MODE_SET, the
pattern at fb_offset, MODE_RELEASE), with `--bpp 8 [--lut ramp|inv]` for an 8 bpp
framebuffer through the LUT and `--cursor quad|arrow|ibeam|mixed|colour
[--curs-at X,Y] [--curs-comp alpha|premult|xor] [--curs-size 32|64]
[--curs-walk] [--no-cursor]` for the hardware cursor (M8: `quad` is the
raw composition test image, the others go through `nv50_cursor_convert`;
`--curs-walk` moves it around and past the edges during the hold); both take `--cycles N` (fini + init, and the mode
set, N times in one process), `--keep` (the channel left running at
exit so the picture stays), `--fail-init N`, `--skip-super N`,
`--fail-set N`, `--early-take`, `--stick-intr` and `--fallback 0|1|2` (the
test hooks); `disp-reset` (nouveau's PDISPLAY reset alone).

Loud waits and recovery (`docs/plans/display-recovery-plan.md`; the
numbers it leaves to measurement are its defaults, marked unmeasured in
the code):

- The storm guard (`core/intr.c`, G1): a PMC source a handler counted as
  handled that is still set after it (the line would be taken again at
  once, for ever) for 1000 passes in a row is treated as unhandled:
  `intr: STORM` with the PMC words and each stuck unit's status and
  enable words (PDISPLAY's from `nv50_disp_log_storm`), PMC interrupts
  off, the core polls from then on. Test hooks `stick_intr` (a
  supervisor request left unacked until the guard lets it go) and
  `stuck_passes` (the count).
- The stall latch (G4, `evo.c`): a push that found no room (or GET
  stuck at 0) for its whole limit latches `core.stalled`; `nv50_evo_wait`
  refuses at once from then on (every 256th refusal logged) until the
  next `nv50_evo_core_init`.
- The tick's watch (G6, `nv50_disp_watch`, from the VxD's 20 ms tick and
  nv50tool's polls): the core channel busy at 100 ticks in a row with
  nothing recorded, raised or seen is a lost request: the state once, one
  `nv50_disp_super_recover`.
- The script budget (G5, `core/bios/init.c`): one top-level run of the
  VBIOS interpreter stops with NV50_ERR_HW at 840 opcodes or 16 levels of
  nesting (four times the largest run of either card's ROM, 210, M7).
- The recovery ladder (section 8 of the plan, `native.c`
  `nv50_native_mode_set`, `native_recover`, `native_drain`,
  `native_give_up`): rung 0 is the path as before; a failure goes, by
  what failed and 0x610200/0x6194e8/0x610030/INTR_1 (one error line per
  rung with the signature it saw, E3-E8 of the plan's table), to rung 1
  (the channel idle: fini, init, set) or rung 2 (busy: the drain with the
  stages, one forced ack, `evo.c` `nv50_evo_core_drain`; then rung 1),
  each once, every rung an attempt of its own. A channel found latched
  stalled or errored, or still busy after a release that left it busy
  (`released_busy`), goes to the ladder before anything is pushed. Giving
  up: A (the handover never answered, E8: `init_regs` sets 0x6194e8 bit
  0 again, nothing else written), B (alive, the sets fail: fini, init
  without a mode, cursor channels down, released LEAVE: never deactivated
  on the way to the VBIOS), C (busy for good, E5: only the interrupt
  enables written). `nv50_disp_hooks.fallback` (the VxD's `DispFallback`)
  chooses B's form: 0 as above, 1 the old FULL release, 2 LEAVE without
  the re-init. The PDISPLAY reset (rung 3) is not on the ladder. Test
  hooks `fail_set` (a set fails before it pushes), `early_take` (the
  init's idle wait takes the first idle read, nouveau's), and
  `fail_init_count` (`fail_init` for N inits only).
- The PDISPLAY reset (`nv50_disp_reset`, rung 3 for the plan's M1/M2,
  not on the ladder): nouveau's 0x3c3 sequence of the POST (VPLLs parked,
  0x00e18c bit 17, PMC_ENABLE bit 30 off for 10 ms), the state logged
  before; `nv50tool disp-reset` runs it alone.
- The time budget (G2, G3; `disp.c` `nv50_disp_attempt_begin`,
  `nv50_disp_ms`, `nv50_disp_timeout`): every wait W1-W12 of the plan's
  inventory (IOR power, 0x61c030, the handover, the notifier wait, the
  release's drain, wind, room, the init's idle wait, the drain, the
  deactivation, the cursor channels) takes its limit through
  `nv50_disp_ms` and reports its timeout through `nv50_disp_timeout`.
  Inside an attempt (`c->disp_att_*` in the core: it spans a fini and the
  init that clears `c->disp`) the first timeout gets the wait's own
  limit and logs the PDISPLAY state, every later one 50 ms and a line
  pointing at that block, and past the attempt's 8 s every wait is one
  read. `nv50_disp_init`, `_fini` and `_release` open one when none is
  open; without one every wait has its own limit and logs the state.

The VBIOS side (tables, init-script interpreter, POST) is `core/bios/`.
