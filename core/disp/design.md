# The display engine: design

The reference for `core/disp/`: how the driver drives the G92's display
engine (EVO) natively, from the VBIOS handover to the two heads, scaling,
cursor, LUT, the release for DOS boxes and the recovery of a wedged
engine. It is written for someone changing this code. What the hardware
does, with the register values measured on the card, is in
`docs/hw/display.md`; the user-facing rules (ports, screens, which timing
a screen gets) are in `docs/display-policy.md`; the VxD's side (the
supervisor tick, the mini-VDD, the registry switches) is in
`vxd/design.md`. `README.md` beside this file has the file list, the tests
and the tools.

## 1. Sources and scope

The code is a port of nouveau's `nvkm/engine/disp/nv50.c` (the core
channel, the supervisor, the output resources, with the g84 class this
chip uses: G92 is g84 display and g84 devinit in nouveau's device table)
and of the dispnv50 side that drives it (`core507d`, `head507d`,
`sor507d`, `dac507d`, `curs507a`, `head.c`'s view math). Line references
in the sources name the pinned nouveau tree (`tools/gen/fetch-refs.sh`).
The VBIOS side (tables, scripts, PLLs) is `core/bios/`.

Where the port differs from nouveau, on purpose:

- The core channel's push buffer is a VRAM buffer object (0x610204 target
  01); nouveau uses host memory.
- A channel left running is deactivated before its re-init (nouveau's
  init assumes a fresh engine).
- The supervisor runs the scripts and clocks of **every** output resource
  (IOR) attached to a head (`super_ior_next`); nouveau's
  `nv50_disp_super_ior_asy` takes the first, since DRM never gives a CRTC
  two encoders. That is what lets one head drive a DAC and a SOR at once.
- The supervisor never runs in the interrupt handler (section 5).
- The overscan (border) colour defaults to 0x010101, not nouveau's black
  (section 7).
- Centre scaling keeps the proportions when the desktop is larger than the
  screen; nouveau clamps each side on its own (section 7).
- Time budgets, the stall latch, the storm guard and the recovery ladder
  are ours (sections 15 and 16); nouveau logs one line or nothing at a
  timeout and has no opcode budget in its script interpreter.

## 2. State and lifetime

| State | Where | Lifetime |
| --- | --- | --- |
| `struct nv50_disp` (`disp.h`) | `c->disp` | from `nv50_disp_init` to `nv50_disp_fini`; a release keeps it (marked `released`) |
| `struct nv50_disp_mem`: the 64 KiB instance block, RAMHT, ctxdmas, push buffer, notifier | `c->disp_mem` | allocated by the first init, kept until the core's fini: the VBIOS keeps using the instance block 0x610010 points at after a release; a re-init clears the RAMHT, push buffer and notifier and rebinds the ctxdmas |
| `struct nv50_native`: the ROM, the ports and screens, the heads' configuration, the LUT and cursor buffers, the gamma ramp, the cursor shape | `c->native` | from the first MODE_LIST or DISP_PORTS to the core's close (`nv50_native_fini`); outlives the engine across releases |
| the attempt's budget (`c->disp_att_*`) | the core | one mode-set attempt; it spans a fini and the init that clears `c->disp` (section 15) |

`nv50_disp_init`, `_fini`, `_release` and the supervisor run outside
`os_lock`: they wait. The lock is held only around register pairs. In the
VxD a ring-0 call is not pre-empted, so every wait freezes Windows for its
length (hardware interrupts are still served): hence the budgets of
section 15.

## 3. Engine init and the VBIOS handover

`nv50_disp_init` is nouveau's `nvkm_disp_oneinit` + `nv50_disp_init` for
the g84 class: heads and IORs from the hardware, the DCB outputs, the caps
copies, the VBIOS handover, 0x610010 = instance block | 9, 0x61002c =
0x370 (interrupt enables), IOR power, the armed outputs read back, then
the core channel (section 4) with its ctxdmas and notifier, then the
cursor channels (section 11; not fatal when they fail).

- **The handover** is nouveau's "steal from the VBIOS" block, unchanged:
  when 0x610024 (INTR_1) bit 8 or 0x6194e8 bit 1 says the VBIOS holds the
  engine, clear 0x6194e8 bit 0 and wait (2 s) for bit 1 to clear. Under a
  VBE desktop it always runs (bit 8 is set, 0x6194e8 = 0x803); it takes
  microseconds. The init records that it ran (`vbios_handover`) and the
  VBIOS's 0x610010 for a FULL release.
- **The core never POSTs.** It relies on the VBIOS having initialised the
  display at boot; a native set after only the init-script POST
  completes but the screen stays dark (`docs/hw/display.md` "Recovering
  a wedged engine").
- **A failed init unwinds** through `nv50_disp_fini`: 0x61002c =
  0x610028 = 0, a started channel deactivated, `c->disp` NULL; the next
  init starts clean from the same instance memory. Failing at the
  handover is E8 (section 16).

## 4. The core channel

`evo.c`, nouveau's `nv50_disp_core_init` and dmac code:

- **Instance block and objects**: 64 KiB instance block with the 4 KiB
  RAMHT at offset 0 (`nvkm_ramht_new`: entries `handle, chid << 28 | chid
  | inst offset << 10`), a sync and a VRAM ctxdma with nouveau's words for
  TARGET_VRAM/ACCESS_RW (flags0 0x0019003d, flags5 0x00010000, built from
  `NV_G80_DMAOBJ_*`); the EVO refuses a ctxdma without the access bits
  (INVALID_ARG). The LUT and cursor buffers use the same words.
- **Push buffer**: 4 KiB in VRAM with nouveau's wait/wind/kick: 507c
  headers, a JUMP back to the start, the 5-dword distance to GET, the 12
  unusable tail dwords. `nv50_evo_wait` refuses (and logs) a request for
  more dwords than the buffer holds.
- **UPDATE** with the notifier: `nv50_evo_update` pushes UPDATE and waits
  for the notifier while polling the supervisor (section 5); an UPDATE
  without a head change raises no supervisor interrupt.
- **Bring-up** (`nv50_evo_core_init`): a channel found running (ours from
  an earlier run, or the VBIOS's after a DOS box) is deactivated first;
  nouveau's unstick for state 0x02; then the init write and **a wait for
  0x610200 bit 31 to stay clear for 500 us** (2 s limit). Bit 31
  flickers while the engine unsticks the VBIOS's channel (up to a frame),
  and nouveau's single read took the channel as up too early about every
  second time after a DOS box: the mode set pushed into it then died
  (`docs/hw/display.md` "The core channel").
- **Deactivation** (`nv50_evo_core_fini`, nouveau's `core_fini`): bits 4
  and 1:0 off, the state wait (0x001e0000 clear, or nouveau's unstick
  state `(ctrl & 0x009f0000) == 0x00020000`, which is what the VBIOS's
  channel reads after a DOS box: treated as finished), PUT recorded, the
  channel's error interrupt off. A channel not ours is capped at 100 ms
  with one line; ours keeps the 2 s and logs the state. Deactivating a
  channel that owns the heads blanks the display: the VxD never
  deactivates while the desktop is on the engine (`keep_channel`,
  nv50tool `--keep`, leaves it running at exit).
- **The stall latch**: a push that found no room (or GET stuck at 0) for
  its whole limit sets `core.stalled`; from then `nv50_evo_wait` refuses
  at once (every 256th refusal logged) until the next
  `nv50_evo_core_init`. Flips, cursor and LUT calls then fail in
  microseconds instead of 2 s each, and the next MODE_SET starts on the
  ladder (section 16).
- **The method mirror** (`nv50_disp_chan_mthd`, g84 lists): the armed and
  assembly copies of every core method, dumped with the PDISPLAY state
  and read back for GAMMA_LUT.

## 5. Interrupts and the supervisor

- **The ISR records, nothing more** (`nv50_disp_intr`, interrupt time,
  under `os_lock`): errors acked and recorded (address, data, counts, in
  single 32-bit fields), vblanks acked, supervisor bits (INTR_1 bits 4-6)
  acked and left pending in `super_pending`, other bits acked and
  counted (masked after `NV50_DISP_INTR_STORM`, 1000). Nothing is logged
  in interrupt context; `nv50_disp_log_isr` (from the poll) decodes the
  records as nouveau's `nv50_disp_intr_error` does and dumps the mirror
  for an UPDATE error. INTR_1 bit 8 alone (the VBIOS taking the engine for
  an INT 10h mode set) is logged as information, anything else unknown as
  an error. PMC source 0x04000000 reaches the handler from `core/intr.c`
  once `c->disp` exists.
- **A PDISPLAY interrupt with no owner** (no `c->disp`, or the engine
  released: the VBIOS may enable interrupts for its own mode set) clears
  the engine's enables, acks, counts (`disp_orphan_intr`) and warns once,
  so the GDI and Direct3D fences keep their interrupts across a DOS box.
- **The stages run outside the interrupt** (`nv50_disp_super`): it claims
  the pending bits under `os_lock` and runs them with the lock released
  behind a busy flag (`super_busy` turns a re-entry away). Stage 1.0 runs
  OffInt1 of the armed OR; 2.0; 2.1 the VPLL; 2.2 the OnInt2 script of
  each OR plus the RG clock divider and the OR clock; 3.0 OnInt3 (the
  clock-compare script). The scripts run through `core/bios`'
  interpreter with its TIME opcodes (ms waits), which is why nothing of
  this runs in the ISR.
- **Who polls**: a mode set's notifier wait polls `nv50_disp_super_poll`
  itself; in the VxD a 20 ms global time-out runs the poll while the
  engine is ours, for requests outside a mode set (a flip's UPDATE, a lost
  interrupt's recovery) and for the ISR's error records. VMM time-outs run
  at event time, never inside a ring-0 call, so the tick and a mode set
  never interleave.
- **Rules the hardware forces** (`docs/hw/display.md` "The supervisor"):
  a stage is never skipped (a stage 2 run with stale state leaves the
  engine busy for good); an ack is written only for a request the ISR
  recorded, never twice (an ack with no request outstanding latches
  0x610030 bit 31). An outstanding request shows as 0x610200 bit 31, not
  in 0x610030.
- **A lost request** (`nv50_disp_super_recover`): at a wait's error exit
  the wait polls once more, then acks once a request the ISR never
  recorded (channel busy, INTR_1 bits 4-6 clear, nothing pending) and logs
  the state; the fini's drain does the same after 2 s. The periodic poll
  never acks by itself.
- **The tick's watch** (`nv50_disp_watch`, after each tick's poll and in
  nv50tool's polls): the core channel busy at `NV50_DISP_WATCH_TICKS`
  (100) ticks in a row with nothing recorded, raised or running is a lost
  request: the state once, one `nv50_disp_super_recover`.
- **The storm guard** (`core/intr.c`): a PMC source a handler counted as
  handled that is still set after it for 1000 passes in a row (the
  level-triggered line would be taken again at once, for ever) is treated
  as unhandled: an `intr: STORM` block with the PMC words and each stuck
  unit's status and enables (PDISPLAY's from `nv50_disp_log_storm`), PMC
  interrupts off, the core polls from then on, and the VxD's IRQ handler
  answers "not ours".

## 6. Heads, outputs and timings

`mode.c`:

- **Timing math** is nouveau's `nv50_head_atomic_check_mode`; the head's
  view, mode, core surface, base, overlay, dither and procamp methods are
  head507d's.
- **Output control**: `SOR_SET_CONTROL` with SINGLE_TMDS_A or B by the
  DCB link (DUAL_TMDS at 165 MHz and above is written but untested; the
  policy keeps digital screens on one link); `DAC_SET_CONTROL` (owner
  head, RGB_CRT) and `DAC_SET_POLARITY` from the timing's sync polarities.
- **`nv50_disp_set_heads`** takes per head a state (on/off), a mask of DCB
  outputs, a timing and a scaling, detaches every other OR the hardware
  shows on a head, pushes it all and runs the supervisor stages inside the
  notifier wait. One head with two outputs (a DAC and a SOR) is the clone
  case; two heads on one framebuffer with their own timings is the
  secondary screen. One UPDATE carries both heads, and also moves outputs
  between heads (the primary swap). `nv50_disp_set_mode` is the one-head
  form.
- **Fallback timings**: `nv50_disp_timing_dmt` (the DMT rasters of the
  desktop sizes, 60 Hz and the other DMT rates), GTF for a screen that
  declares it, `nv50_disp_timing_1080p60` (CEA) for a digital sink
  without a usable descriptor.
- **EDID** (`edid.c`): block 0 (identity, name, extension count, input
  type, range limits, the listed modes) and one extension, read with
  retries over the port's DDC (`i2c.c`, the bit-banged PNVIO ports); the
  detailed timing descriptors to `nv50_disp_timing` (digital separate
  sync only); the first descriptor is the preferred mode (EDID 1.3 and
  later).
- **Rule 6**: `nv50_disp_set_heads` refuses a surface below
  `vram_rsvd_head`; the LUT, cursor, notifier and push buffer come from
  the core's heap, never the VBIOS's first 256 KiB or last 1 MiB.

## 7. Scaling

`nv50_disp_view_calc` is nouveau's `nv50_head_atomic_check_view`: the
source size is the framebuffer's, the output timing the sink's;
VIEWPORT_SIZE_IN and VIEWPORT_SIZE_OUT carry the view, the scaler runs
TAPS_1, and the hardware centres the out viewport (507d has no POINT_OUT
method). Modes: none and centre (1:1 centred), full (stretch), aspect
(pillar- or letterbox in 13.19 fixed point). A source larger than the
screen keeps its proportions in centre mode. The border colour
(HEAD_SET_OVERSCAN_COLOR, `nv50_disp_overscan_color`) is 0x010101: a pure
black border of certain widths made the capture device drop the picture
(`docs/hw/display.md` "Scaling", with the measured picture positions).
The view math does not include nouveau's overscan compensation (an HDMI
connector property).

A scaling change sets the same mode again in full (head, view, outputs,
three supervisor stages). `NV50_MODE_SETF_VIEW_ONLY` is reserved in api.h
for a view-only UPDATE; the core refuses any `mode_set_in.flags`.

## 8. The native path

`native.c` serves the api.h display calls when the native path is in use;
`core/mode_vbe.c` keeps the VBE-path implementations and dispatches to it.

- **Probe** (the first MODE_LIST or DISP_PORTS): the ROM from PROM into a
  64 KiB `os_malloc` buffer, the DCB's entries grouped by connector into
  ports 1 to 3 (connectors 0 to 2, `NV50_NATIVE_PORTS`), each with an
  ANALOG (DAC) or a TMDS (SOR) entry or both, sharing the connector's DDC
  lines. A port without an entry is not there: the 8800 GT's connector 2
  is a TV output, which is neither. `nv50_native_sockets` names the ports'
  sockets, and `takeover_port` reads which port the VBIOS drives (the
  armed DAC and SOR control mirrors against the DCB's OR and link, as
  `route_from_hw` does at the init) for the blind rule. One EDID read
  per port (3 tries); nouveau's DAC load detect (the BIT A test value) on
  the port's DAC when no head drives it. A port's screen is digital or
  analog by the EDID's input byte, analog by the load detect without an
  EDID, digital by the HDMI socket's hotplug pin (section 14), else none.
  Only reads, the I2C bit-bang and the ~10 ms load test:
  the VBIOS's picture stays. A failure is kept (state FAILED) and
  `NV50_COREF_NATIVE_DISP` stays clear, so nv50.drv keeps the VBE path.
- **Policy functions** (pure, unit-tested): `nv50_native_primary` (the
  only screen, or with more the port `mode_set_in.primary` names when it
  has one, else the lowest with one), `nv50_native_second` (the lowest
  other port with a screen, a third stays dark). None found: `blind_port`,
  the VBIOS's port at the probe or the board's first, with all its
  signals at the no-EDID cap of 1024x768 at 60 Hz.
  `nv50_native_port_timing`, `_port_rates`, `_pick_hz`. A digital screen
  runs at its preferred timing on one TMDS link (the largest listed
  descriptor that fits one link otherwise) with the desktop scaled in by
  its port's scaling; an analog one at the desktop mode's DMT timing (GTF
  when it declares GTF) at the refresh asked, inside its range limits or
  listed modes and the DAC's 400 MHz. The refresh nobody chose (the
  secondary, "Optimal") is the preferred timing's rate or the highest
  rate at or below it.
- **MODE_LIST** says per mode whether the primary takes it
  (`NV50_MODEF_FITS`) and at which rates (`refresh_mask`); MODE_SET
  refuses a mode the primary cannot take with `NV50_ERR_RANGE` before
  anything is touched.
- **The mode table** is fixed: 640x480, 800x600, 1024x768, 1280x1024,
  1600x1200, 1920x1080, 1920x1200 at 8/16/32 bpp (21 modes, id = index),
  pitch = width x bytes rounded up to 256 (the core surface's STORAGE
  pitch; also a multiple of 64 for the 2D engine).
- **Framebuffer placement**: at VRAM `NV50_NATIVE_FB_OFFSET` = 1 MiB,
  inside the scanout window `[0, bar1_ident)` that every client uses as
  BAR1 offset 0 / GET_INFO `fb_gpu`, and above the VBIOS's first 256 KiB
  (VGA planes, font, its EVO instance block; rule 6). The base is
  reported in `mode_set_out.fb_offset` and GET_INFO `fb_offset` (0 again
  after a release or a failed set: the VBE path's base); clients take it
  from there. The window is 32 MiB: three 1920x1200x32 flip buffers fit
  above the base (`docs/hw/display.md` "Framebuffer placement"). Every
  set logs the base on each side: the VxD's `ioctl: MODE_SET -> ... at
  VRAM x`, nv50.drv's `framebuffer at VRAM offset x: selector ...` and
  `dd: framebuffer at VRAM x`, so a dark screen with the picture at the
  wrong base is read from the logs.
- **MODE_SET** initialises the engine on the first set and after a
  release (section 3), then sets head 0 (and head 1 for the secondary)
  with the sinks' timings and the requested scaling. The engine stays up
  across mode changes; it is never finished while the desktop is on it.
  A failed set goes through the ladder (section 16).
- **The secondary** (the setting on and a second screen): head 1 with its
  own timing, scaler and OR on the same framebuffer, set with head 0 in
  one UPDATE; off when nothing fits (`NV50_SEC_NOFIT`) or the setting is
  off, head 1 then cleared with its ORs detached. A combined set that
  fails other than by a timeout is tried again with the primary alone.
  Flips, the LUT and the cursor go to every head up; SCANOUT_STATUS
  follows head 0.
- **DISP_PORTS** reports the ports and screens; **DISP_IDENTIFY** points
  each head at a picture of its port's number (drawn by
  `nv50_native_ident_draw`) for the tab's "Identify ports", then back.

## 9. Flips and scanout status

- **SCANOUT_BASE** pushes HEAD_SET_OFFSET for every head up and one
  UPDATE, without a notifier; offsets are 256-byte aligned, from
  `fb_offset` to the end of the window (below the base is the VBIOS's
  VRAM: refused). The head takes it at its vertical blank.
- **SCANOUT_STATUS** reads head 0's raster (the sink's timing: 1125
  lines at 1080p), reports `take_line` = the active end (where an UPDATE
  is taken, measured on the card) and names the desktop's rows:
  `pic_first`/`pic_lines` (the out viewport) and `src_lines` (the mode's
  height), so the HAL's GetScanLine maps the line onto the desktop under
  scaling.
- One start is pending at a time; the EVO UPDATE queue's depth is not
  relied on.

## 10. The LUT: palette and gamma

Two 4 KiB tables in one 8 KiB buffer object (head507d_olut_load's layout:
257 x (R, G, B, pad) u16), double-buffered: PALETTE_SET and GAMMA_SET
write the table not in use and point the heads at it with an UPDATE, as
nouveau does.

- **8 bpp**: format I8, HEAD_SET_BASE_LUT_LO ENABLE/LORES, _HI = offset
  >> 8; entries are value << 6, entry 256 = entry 255; the palette goes
  through the gamma ramp. The palette is kept across modes.
- **16/32 bpp**: a ramp other than the identity is loaded HIRES (bit 30;
  head507d_olut's mode for cpp != 1), each entry `drm_color_lut_extract(v,
  11) << 3`, entry 256 repeating 255; the identity (every entry's high
  byte its index) turns the LUT off again (head827d_olut_clr), bit for
  bit what was there before.
- **When the identity comes back: the gamma rule** (`core/owner.c`,
  rule K2, [decision log](../../docs/history.md#2026-12-03-gamma-k2),
  `docs/history/plans/robustness-plan.md` section 4). The VxD names
  the process of every GAMMA_SET (`vxd/process.c`), and
  `nv50_gamma_set_by` records it when it holds buffers or channels then
  (BO_OWN, CHAN_OWN: a running DirectX or OpenGL program). Its ramp
  stays across every native mode set while it holds them: before each
  MODE_SET `nv50_gamma_mode_set_keep` arms the set's `gamma_keep`, the
  set's own methods go out with the LUT off (the palette alone at 8 bpp)
  and, once the mode is up, the ramp is loaded into the new mode's LUT
  with one more UPDATE (`native: gamma: the ramp is kept across mode set
  N`). When that process gives up its last buffer (a BO_FREE or
  CHAN_DESTROY) or ends, the identity goes back at once
  (`nv50_gamma_owner_gone`, `nv50_gamma_owner_end`), also when its
  buffers went before its death (DDHELP's or the ICD's cleanup). A ramp
  set by a process that holds nothing, or one the VxD cannot name (a
  calibration loader), stays until the next mode set, also after that
  process's death. The VxD also puts the identity back when any process
  that still owned buffers dies (`vxd/process.c`: a crashed game). The
  release to the VBIOS, a give-up and the safe set load the identity
  whatever the rule says, and the VBE path has no ramp. An identity from
  anyone ends the rule, and so does a ramp from another process.
- What the runtimes send around these points (DirectDraw's
  SetDisplayMode its own identity, d3d8's Reset the ramp again, their
  releases and DDHELP the identity) is `docs/ddi/runtime.md` section 11.
  The rule measured (`gammatest gdimode`, `gdiexit`, `gdiloader`,
  `d3dreset`, the reference VM, 2026-12-04): a ramp set through GDI by a
  program with an OpenGL context current (the ICD's channel and 10
  buffers) stays across `ChangeDisplaySettings` to 800x600 and back, the
  LUT armed HIRES with the ramp after each, and the identity is back
  when the program deletes its context (the ICD's CHAN_DESTROY) and
  when such a program exits without putting its ramp back (the ICD's
  channel destroyed at its exit). A calibration loader's ramp stays
  after its exit until the next mode change. A Direct3D 8 Reset to
  another size keeps the ramp across its mode set, and the release of
  the old buffers that follows puts the identity back before d3d8 sends
  the ramp again.
- GAMMA_LUT reads the armed LUT methods back from the core channel's
  method mirror.
- The hardware cursor is composed after the LUT: no ramp or palette
  touches it.

## 11. The hardware cursor

`curs.c`, nouveau's `curs507a`:

- **Channels**: one cursor PIO channel per head (chid 7 for head 0, 8 for
  head 1; `nv50_disp_pioc_init/fini`), their error interrupt in 0x610028
  (bit 23 for chid 7), the user pages at BAR0 0x647000 + head x 0x1000:
  FREE, UPDATE, SET_CURSOR_HOT_SPOT_POINT_OUT. Brought up by
  `nv50_disp_init` after the core channel and taken down by the fini
  before it; a channel that does not come up is not fatal (no hardware
  cursor).
- **Position**: `nv50_curs_point` waits for FREE >= 4 (100 ms), then
  stores the image's top-left as signed 16 bits and UPDATE; the engine's
  hot spot stays 0, the caller subtracts it. nv50.drv writes the pages
  itself at mouse-interrupt time through GET_INFO `curs_lin`.
- **Shape** (`nv50_cursor_convert`): USER's AND/XOR CURSORSHAPE (mono, or
  8/16/32 bpp colour with vmdisp9x's packed-row rule; 8 bpp through the
  palette the core holds) into a 64x64 A8R8G8B8 image for
  COMPOSITION_XOR, which is GDI's model pixel for pixel: alpha 0xff
  opaque, any other alpha the screen XOR the colour (0x00000000
  transparent, 0x00ffffff invert). Every shape up to 64x64 is a hardware
  cursor; the image is always laid out 64x64 because a W32_H32 cursor
  reads 256-byte rows. A larger shape, or no cursor channel, answers
  `NV50_CURSOR_SOFT` and the display driver draws that shape.
- **CURSOR_SET** converts into the other half of a 2 x 16 KiB image BO
  (from the heap, checked against the reservations) and pushes the
  head's cursor methods (CONTROL_CURSOR, OFFSET_CURSOR,
  CONTEXT_DMA_CURSOR) with an UPDATE. The shape is kept (`hwcur`) and
  pushed again by every mode set and re-take, with the last position.
- The cursor is composed before the scaler and after the LUT: positions
  are desktop pixels in every mode and depth, and the cursor scales with
  the picture.

## 12. Release

MODE_RELEASE parks the engine before the VBIOS gets the display (a
full-screen DOS box, Disable at shutdown or driver exit):

1. The cursor is parked (off with an UPDATE, the cursor channels
   deactivated: `curs_park`) and head 1 turned off, **unless the VBIOS has
   the engine already** (0x6194e8 bit 1, or INTR_1 bit 8 seen): then
   nothing is pushed and only the cursor channels go down.
2. `nv50_disp_release`, with every policy: an UPDATE in flight drained
   (100 ms), 0x61002c = 0x610028 = 0, `super_pending` cleared, the engine
   marked `released`. From then the ISR acks nothing (the VBIOS polls
   INTR_1 bit 8 itself for its own handover) and only re-clears the
   enables, the supervisor runs no stage and writes no ack, and the fini
   of a released engine is quiet. One log line.
3. The policy (`mode_release_in.policy`, nv50.drv's `DisplayRelease`):
   - **LEAVE** (the default): nothing more. The VBIOS takes the running
     channel itself for its mode set.
   - **FINI**: `nv50_disp_fini` (the channel deactivated: the picture
     goes).
   - **FULL**: the fini, then 0x6194e8 bit 0 set and 0x610010 written back
     (the inverse of nouveau's steal). The VBIOS cannot set a mode from a
     deactivated channel (4F02h answers 014F), so FULL is kept only for
     experiments.

A release that finds the channel busy logs the state and records
`released_busy`: the next MODE_SET starts at rung 2 (section 16). The
next MODE_SET after any release finishes the released engine quietly (no
stage, no ack; a channel the VBIOS took is left to it) and re-inits with
the handover, which runs on the INTR_1 bit 8 still pending. The engine's
memory stays. The tick stops at the release (`vxd/design.md`).

## 13. DOS boxes: the release before the VBIOS and the fold of the second screen

The VxD's mini-VDD releases the engine in the VDD's PRE_HIRES_TO_VGA,
before the VBIOS's mode set, with the engine still the driver's
(`vxd/design.md` "The mini-VDD"); nv50.drv's release from `SwitchToBgnd`
then finds it released. When nv50.drv's release comes first (a VBE
program brought back from the background), it does the same preparation
itself (reason SWITCH).

The VBIOS's mode set programs head 0 and attaches the output it lit at
POST; an output on head 1 it leaves there, still scanning the desktop's
surface (`docs/hw/display.md` "Release and DOS boxes"). So before the
release, with a second screen up, `nv50_native_dos_prepare` does by the
`DosSecond` switch (`nv50_core.dos_second`):

- **Same picture** (the default): one `nv50_disp_set_heads` with head 0
  as it is plus the second screen's outputs, and head 1 off, in one
  UPDATE (the clone case of section 6). The VBIOS then finds both
  outputs on head 0. Until its mode set the second screen gets the
  primary's timing. Not done, and head 1 turned off instead, when the
  second screen is digital and head 0's pixel clock is above one TMDS
  link's 165 MHz, or when the fold fails before pushing.
- **Dark**: head 1 off with its outputs.
- **The VBIOS there first** (0x6194e8 bit 1 or INTR_1 bit 8): nothing is
  pushed; the second screen stays as it is.

nouveau drives one output resource per head (`possible_clones` 0), so
there is no nouveau dump to compare the fold against; the method stream
is the driver's own clone case, and the supervisor's per-OR handling is
nouveau's. On the way back nothing is special: nv50.drv's
`RestoreDesktopMode` sets both heads again.

## 14. Rescan and hotplug

DISP_RESCAN (`nv50_native_rescan`; the GeForce tab when it is shown and
every 4 s while it is, nv50.drv on the settings escape) looks again at
every port but the primary's, while the path is available or up: the
EDID read and, on an idle DAC, the load test. It touches no head; the
next mode set applies what it found. The primary's port is not looked at
again and head 0 stays on it while the requests name the same `primary`
(`session_primary`): a screen plugged in later becomes the second screen
at once and can be made the primary from the tab or at the next start.

**A screen pulled** (`port_detect`, `edid_lost`). A DAC in use cannot be
load-tested, so for a screen found with an EDID the DDC lines decide.
When its EDID does not read, the rescan asks the port's address 0x50
(`nv50_i2c_probe`, nouveau's `nvkm_probe_i2c`: a one-byte read of
register 0):

| The DDC lines | The screen |
| --- | --- |
| answer (a read that failed) | stays as it was found, one log line for a run of such reads |
| silent, the first rescan in a row | stays as it was found (`ddc_silent` 1, logged) |
| silent, the second rescan in a row (`NV50_NATIVE_DDC_GONE`) | gone: no screen, `pulled` set, the rescan's change line; the next mode set turns its head off |
| an EDID reads again | found as usual, both counts back to 0 |

A single bad read therefore turns no head off, and a pulled screen is
gone within two rescans (8 s with the tab shown). While a head still
drives the DAC of a port `pulled` marks, the driven DAC does not make
"a screen without EDID" (nv50.drv's settings escape rescans before its
mode set). `pulled` clears when an EDID reads or the DAC is idle again
(the load test decides then). A screen found by the load test alone has
no EDID to lose: on a driven DAC it stays listed (the accepted limit).
A DVI-I connector's hotplug pin cannot tell either: it follows the
DVI-I-to-VGA adapter, not the screen behind it (`docs/hw/display.md`
"Outputs and connectors").

**The HDMI socket's hotplug pin** (`hpd_plugged`) does tell, since only a
digital screen fits there. The port named the HDMI socket takes the pin
from the connector table's HDMI entry (`hdmi_hpd`):

- Plugged and no EDID: a digital screen without EDID. It gets the desktop
  mode's own timing within the no-EDID cap of 1024x768 at 60 Hz. As the
  primary it keeps that until the next start, since the rescan does not
  look at the primary's port.
- A screen found with an EDID stays listed while the pin says plugged,
  also when its DDC lines go silent.

The VBIOS drives the VGA socket's DAC when it finds no screen at all, and
a driven DAC counts as an analog screen (`assumed`). With that and an
HDMI screen without EDID both are guesses, so both get the picture, also
with the second screen switched off (`both_guessed`).

**Against nouveau** (`nouveau_connector.c` `nouveau_connector_detect`,
`nouveau_connector_ddc_detect`, rule 5). nouveau asks the address probe
first and reads the EDID only when it answers; "DDC responded, but no
EDID" goes on to the analog encoder's load detection, which it runs only
on a forced detect (a user-space probe), there also on a DAC in use (its
OR is already acquired, `nvkm_outp_acquire_or`). Its poll worker passes
no force and polls a connected connector only with
`DRM_CONNECTOR_POLL_DISCONNECT`, which nouveau never sets
(`DRM_CONNECTOR_POLL_CONNECT`, or `_HPD` with a hotplug GPIO): it learns
of a pull from the hotplug interrupt (the GPIO lines' interrupt,
0xe050/0xe054). Ours reads the EDID first and asks the address only when
that fails (one transfer less while a screen is there), keeps a screen
through one silent rescan where nouveau's interrupt has no such grace,
never runs the load test on a driven DAC, and uses no hotplug
interrupt.

## 15. Loud waits

CLAUDE.md rule 7 for this engine: every wait has a limit and logs the
PDISPLAY state (`nv50_disp_log_state`: 0x610020/24/28/2c/30, the core
and cursor channel registers, PUT/GET, the error record, the software
counters, the notifier, PLL/SOR/DAC, the method mirror) before anything
else is written.

| Wait | Where | For | Limit |
| --- | --- | --- | --- |
| W1, W2 | `power_wait`, `nv50_ior_power` | the IORs' power bits (0x61a004/0x61c004/0x61e004 bit 31), 0x61c030 bit 28 | 2 s; goes on (as nouveau) |
| W3 | `init_regs` | the handover: 0x6194e8 bit 1 clear | 2 s; `NV50_ERR_BUSY`, the init unwinds (E8) |
| W4 | `nv50_disp_wait` | the notifier; runs the stages | the caller's (4 s for a mode set); one more poll, a lost request acked once |
| W5 | `nv50_disp_release` | the channel not busy | 100 ms; releases anyway, records `released_busy` |
| W6, W7 | `evo_wind`, `nv50_evo_wait` | GET leaves 0; room in the push buffer | 2 s; latches `stalled` |
| W8 | `core_wait_inactive` | 0x610200 bit 31 clear for 500 us | 2 s; `NV50_ERR_HW`, the init unwinds |
| W9 | `core_drain` | the channel not busy; runs the stages | 2 s; then the deactivation |
| W10 | `core_fini_wait` | the deactivation's state bits | 2 s ours, 100 ms a foreign channel |
| W11, W12 | `curs_chan_init`, `curs_chan_fini` | the cursor channel's state | 2 s each, per head |
| W13 | `curs_space` | FREE >= 4 | 100 ms; the position is lost, logged once |
| W14 | `nv50_bar_flush` (`core/bar.c`, before every kick of the VRAM push buffer) | 0x070000 bit 1 clear (nouveau's `g84_bar_flush`) | 2 s; one line, goes on (not PDISPLAY: no state block) |
| W15 | `init_condition_time` (`core/bios`) | a script's condition | 2 s (100 x 20 ms); skips to RESUME |
| W16 | `nv50_bios_exec` | the end of a script | 840 opcodes or 16 levels (`core/bios/README.md`) |
| W17 | `raise_scl` (`i2c.c`, probe only) | SCL high | 2.2 ms a clock; "no EDID" |

nouveau has the same 2 s limits and logs one line or nothing at each.

**The time budget** (`nv50_disp_attempt_begin`, `nv50_disp_ms`,
`nv50_disp_timeout`): every wait W1-W12 takes its limit through
`nv50_disp_ms` and reports a timeout through `nv50_disp_timeout`. Inside
an attempt the first timeout gets the wait's own limit and logs the
PDISPLAY state; every later one gets 50 ms and a line pointing at that
block; past the attempt's `NV50_DISP_ATTEMPT_MS` (8 s) every wait is one
read. `nv50_disp_init`, `_fini` and `_release` open an attempt when none
is open. Without the budget one MODE_SET on an engine that answers
nothing summed to about 130 s of spinning in ring 0; with it an attempt
takes at most 8 s and a whole MODE_SET with the ladder under 30 s. A
working init takes 20-50 ms and a set under 100 ms.

## 16. The recovery ladder

`nv50_native_mode_set` with `native_recover`, `native_drain` and
`native_give_up`. Each rung is an attempt of its own (section 15) and is
logged as an error with its number, the signature it saw and the
registers C = 0x610200, H = 0x6194e8, S = 0x610030 and INTR_1.

**What the registers tell.** The engine states E0 to E9, each with its
register signature, its meaning and what was measured to clear it, are
the table of `docs/hw/display.md` "Recovering a wedged engine" (also
"The core channel", "The supervisor"). What the driver does in each:

| State | The driver's recovery |
| --- | --- |
| E0 the VBIOS's, parked | init with the handover |
| E1 a channel left running | the pre-init deactivation (100 ms cap), init |
| E2 the VBIOS took it | handover, deactivate, unstick, init, 500 us idle |
| E3 an UPDATE in flight | the poll runs the stages |
| E4 a request whose interrupt was lost | one ack without a stage |
| E5 busy for good | none short of the VBIOS's POST scripts |
| E6 a method refused (`core.errored`) | fini, init, set again |
| E7 the set went into a channel not ready | fini, init, set again |
| E8 the handover is not answered | none; the engine is still the VBIOS's |
| E9 not idle within 2 s of the init (wait W8) | as E4, then E5 |

**The rungs**:

- **Rung 0**: the path as is (the re-take after a release, init if
  needed, set).
- **Rung 1, clean re-init** (a failed set or init other than E8, or
  `stalled`/`errored` found on entry), when C is not busy: the LUT freed,
  `nv50_disp_fini`, init, set. Once. A set that a rung got through is
  logged as an error (`native: mode set N needed 2 attempts ...`,
  `core/tests/test_native.c`).
- **Rung 2, drain**, when C is busy: `nv50_evo_core_drain` (the stages
  run for up to 2 s), then one `nv50_disp_super_recover` (E4). Idle
  afterwards: rung 1. Still busy: E5. Once.
- **The safe set** (`RUNG_SAFE`), when rung 1 has run and the channel is
  idle but the sets still fail: the LUT freed, `nv50_disp_fini`, an init
  without cursor channels (`c->disp_no_curs`), and the desktop's mode on
  head 0 alone: no second screen (head 1 off, `sec_why`
  `NV50_SEC_FAILED`), no cursor, the identity ramp (the LUT off at 16 and
  32 bpp, the palette alone at 8). Once, and only while the ladder has
  spent less than 16 s (`NV50_NATIVE_SAFE_BEFORE_MS`), so its attempt
  ends inside the 30 s. A set it brings up is logged as an error ("up
  through the safe set"), and the software cursor stays until the engine
  is initialised again (a DOS box's return, a restart). It is the
  fallback that does not depend on the VBIOS: the trace of a refused
  4F02h shows no engine state the VBIOS checks that a give-up could leave
  (`docs/hw/display.md` "Mode sets"), and it is the only way to a picture
  for a desktop the VBIOS does not list. Not "rung 3": that names the
  PDISPLAY reset below.
- A channel found latched stalled or errored, or still busy after a
  release that left it busy (`released_busy`), goes to the ladder before
  anything is pushed.

**Giving up**, by what was reached (B after the safe set failed or was
left out); in every case the path is FAILED
(GET_INFO's `disp_state`, the tab), `fb_offset` is 0 and the error
returns, so nv50.drv's VBE fallback runs:

- **A, never taken** (E8): 0x6194e8 bit 0 set again (the one write the
  init made), nothing else written; the VBIOS's state is untouched. E8
  has never been seen; this path follows nouveau's `-EBUSY` and is tested
  on the fake card only.
- **B, alive** (C idle, the sets fail): fini, init without a mode, cursor
  channels down, released LEAVE: the engine is never deactivated on the
  way to the VBIOS. If that init fails: C after B's re-init (below).
  `DispFallback` (`nv50_disp_hooks.fallback`) chooses B's form: 0 as
  above, 1 the FULL release, 2 LEAVE as it is.
- **C, busy for good** (E5): only the interrupt enables are written. Its
  last log line says the engine is busy for good and needs a power cycle.
- **C after B's re-init** (`GIVE_UP_C_INIT`, the init without a mode
  failed): nothing more is written either. Both its lines name it
  "give-up C (B's re-init failed)", the first with 0x610200 read idle or
  BUSY (every init failing, `nv50tool native-set --fail-init 3`: idle,
  card B, 2026-11-15).

**After a give-up.** A and both forms of C are final for the session:
every later MODE_SET answers `NV50_ERR_UNSUPP` before anything is
touched, with one line that says why. After B the engine takes a set
again (B's own init works, and fini, init and set recovered E6 and E7
eight times of eight, `docs/hw/display.md` "Recovering a wedged
engine"), so a later MODE_SET runs the ladder once more
(`nv50_native_settable`), at most `NV50_NATIVE_RETRIES` (2) times a
session (a decision of 2026-12-03). Each retry is logged as an
error with its count ("retry N of 2"). A retry that gives up again
counts, and one that brings a mode up sets the state UP again ("the
native path is back"). Until then the state stays FAILED, so DISP_RESCAN
and the tab behave as after any give-up. A release never lifts a give-up.
nv50.drv asks again at a DOS box's return and at a settings change
(`drv16/design.md` 5). In the reference VM the retry at the return after
a forced give-up B came up at the first attempt (`DispTest` 0x0102, card
B, 2026-12-03, `docs/hw/display.md` "Recovering a wedged engine").

On the test PC none of B's three forms let the VBIOS set a VBE mode
afterwards (4F02h answers 014F; a restart recovers): the VBIOS takes over
an engine with a mode up (every DOS box), not one without
(`docs/hw/display.md` "Recovering a wedged engine").

**The PDISPLAY reset** (`nv50_disp_reset`, nouveau's 0x3c3 sequence of
the POST: VPLLs parked, 0x00e18c bit 17, PMC_ENABLE bit 30 off for 10 ms,
the state logged before; `nv50tool disp-reset` runs it alone) is not on
the ladder. It frees a channel busy for good, but a mode set after it
fails until the VBIOS's scripts run again (`docs/hw/display.md`
"Recovering a wedged engine").

## 17. Test hooks

`nv50_disp_hooks` (`disp.h`) is in every build and all zero unless a test,
nv50tool or the VxD's `DispTest` registry value sets it
(`vxd/design.md` "Registry switches"): `fail_init` and `fail_init_count`
(the init fails after step N: instance memory, registers, core channel),
`skip_super` (drop the next N recorded requests: a lost interrupt),
`stick_intr` (leave a supervisor bit unacked until the storm guard
trips), `stuck_passes` (the guard's count), `fail_set` (a set fails
before it pushes), `early_take` (the init takes the first idle read, as
nouveau), `no_curs` (no cursor channel), and for the unit tests
`fake_update_done` and `lose_updates`. `nv50_native_hooks.load` makes a
port's load test answer a given value (the VxD's `RescanTest`, ports 1
and 2);
`nv50_native_hooks.edid` and `ddc_ack` give the unit tests a port's EDID
and an address probe that answers without one (section 14).

## 18. Not ported

DisplayPort, LVDS, TV, HDMI infoframes (a digital sink is driven as DVI),
the base and overlay channels, nouveau's overscan compensation, scaler
taps other than TAPS_1, dual-link TMDS in the policy, hotplug interrupts.
