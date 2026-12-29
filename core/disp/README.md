# core/disp/ — the display engine

Here you find native modesetting for the GTS 250: a port of nouveau's NV50 display code
(the EVO core channel, the supervisor, the output resources, with the g84
class this chip uses) and of the dispnv50 side that drives it. It sets
the desktop's modes on one or two screens, scales the desktop onto a
digital screen's own timing, shows the hardware cursor, loads the LUT,
hands the display to the VBIOS for DOS boxes and recovers from a wedged
engine. It runs in nv50core.vxd behind the api.h display calls and in
`nv50tool` on Linux. `design.md` is the reference (how each part works and
why), `docs/hw/display.md` has what the hardware showed, and
`docs/display-policy.md` the rules for ports and screens.

When the native path is up, the core sets `NV50_COREF_NATIVE_DISP` in
GET_INFO and nv50.drv uses it. Otherwise (no ROM, no screen found, a
failed set, `NativeDisplay=0`) the VBIOS keeps the display and
`core/mode_vbe.c` serves the same calls on the VBE path.

## Contents

| File | What |
| --- | --- |
| `disp.h` | the engine's API and state (`struct nv50_disp`, reached as `c->disp`, and the native path's `struct nv50_native`), the test hooks |
| `i2c.c/.h` | the bit-banged PNVIO I2C ports, for the VBIOS interpreter and the EDID reads |
| `edid.c/.h` | EDID block 0 and one extension: identity, name, input type, range limits, listed modes, detailed timings |
| `evo.c` | the core channel: instance block, RAMHT, ctxdmas, the VRAM push buffer, UPDATE with the notifier, the method mirror, deactivation and the 500 us idle wait, the stall latch, the drain |
| `disp.c` | `nv50_disp_init` (the VBIOS handover, IOR power, the armed outputs), `_fini`, `_release`, the interrupt handler, the supervisor stages, the lost-request recovery, the tick's watch, DAC load detect, the PDISPLAY reset, the time budget |
| `mode.c` | timing and view (scaling) math, the head, SOR and DAC methods, `nv50_disp_set_heads` (both heads in one UPDATE), the DMT/GTF/1080p fallback timings, LUT writes |
| `curs.c` | the cursor PIO channels, the head's cursor methods, `nv50_cursor_convert` (USER's AND/XOR shape to a 64x64 image) |
| `native.c` | the api.h calls on the native path: the probe and the ports, the policy's decisions, MODE_LIST/SET/RELEASE, the recovery ladder, DISP_PORTS/RESCAN/IDENTIFY, scanout base and status, palette, gamma, cursor, the second screen in a DOS box |

## Use

The display calls are in `core/include/nv50core/api.h` (MODE_LIST,
MODE_SET, MODE_RELEASE, DISP_PORTS, DISP_RESCAN, DISP_IDENTIFY,
SCANOUT_BASE, SCANOUT_STATUS, PALETTE_SET, GAMMA_SET/GET/LUT, CURSOR_SET,
CURSOR_MOVE). nv50.drv makes them (`drv16/design.md` "Native modes"),
the HAL flips through SCANOUT_BASE/STATUS, the tab asks DISP_PORTS,
DISP_RESCAN and DISP_IDENTIFY. In the VxD (`vxd/design.md`) MODE_LIST and
MODE_SET bring the core up first and log every step, a 20 ms tick runs
the supervisor poll while the engine is ours, and the mini-VDD releases
the engine before the VBIOS's mode set for a DOS box.

The registry and SYSTEM.INI switches that reach this code: `NativeDisplay`
and `DisplayRelease` (nv50.drv, SYSTEM.INI `[display]`), the display
policy's settings (`primary`, `secondary`, `scale1`, `scale2`, `scale3`),
`DosSecond`, `DispTest`, `DispFallback`, `RescanTest` (the VxD's key,
`vxd/design.md` "Registry switches").

## Tests

`make test`, on the fake card (`core/tests/fake_os.c`, virtual time):

- `core/tests/test_disp.c`:
  - every wait against a register that does not answer (its limit, one
    state block an attempt, the 50 ms after the first timeout), a dead
    engine's init within the budget, the stall latch, the storm guard,
    the tick's watch,
  - the ISR's records and the poll's report, a lost request acked at a
    wait's exit and not from the poll,
  - the fini's order by register write sequence with the lock released,
    a failed init's unwind at each step and the next init from the same
    memory, the quiet release,
  - the 507c encoding, the 1080p60 head values against
    `ref/dumps/2026-11-08-nouveau-tmds.txt`'s mirror,
  - the view math: aspect on 1080p (640x480, 1024x768 and 1280x1024 ->
    1440, 1440, 1350 columns), full, none and centre, the clamp,
  - the EDID parser on the capture device's EDID
    (`ref/dumps/2026-11-08-ms2130-edid.bin`, embedded) and a DMT
    descriptor,
  - the init register sequence, RAMHT and ctxdma words, the pushes, the
    interrupt and supervisor decode,
  - with the card's ROM (`$VM_DIR/gts250.rom` or `NV50_TEST_ROM`) the
    whole mode set's methods (also scaled) and the three supervisor
    stages with the IED scripts and the VPLL.
- `core/tests/test_native.c`:
  - the API layout, the mode table, the dispatch without a ROM,
  - with the card's ROM, the sequence nv50.drv runs: probe with the EDID
    fallback, list, set with the handover as the VM showed it, the 32
    and 8 bpp methods, scanout base and status and the scanout window,
    the LUT, the three release policies, the re-take, a failed set,
  - the recovery ladder: E8 and give-up A, a failed init and rung 1, rung
    2 then rung 1, busy for good and give-up C, give-up B, the three
    `DispFallback` forms, a stall found on entry, give-up C after B's
    failed re-init with its own label, the native retry after give-up B
    and its cap of two, A and C final,
  - the safe set (`test_safe_set`): two failed sets with the second
    screen up, the third on head 0 alone without cursor channels, both
    back after the next release,
  - the second screen in a DOS box (`test_dos_prepare`): the fold, the
    dark setting, the release that does it itself, a release that finds
    the display released, the VBIOS there first,
  - the boards' sockets (`test_board`): the DCB and the connector table of
    the 9800 GT, the GTS 250, the 8800 GT, the XFX GTS 250 and a
    reference 9800 GT put into the ROM's tables, one, two and three
    screens on every port with every port as the primary, the second
    screen, each port's own scaling, the blind port at takeover, a
    screen found beside it later, the sockets' names.
- `core/tests/test_cursor.c`: the shape conversion (mono and colour
  shapes, the 64x64 layout, every verdict), the cursor channel's
  init/fini sequence and order, the position writes with negative values,
  the head methods, the chid-7 error interrupt.
- `core/tests/test_edid.c`: the screens' declared capabilities and the
  policy's checks against them.

On the card (Linux, VFIO, under the conditions of `make hw-test`: a card
nothing has used since the host booted, the VM off), with `nv50tool`:

| Command | What |
| --- | --- |
| `disp-probe [--save prefix]` | DCB, connectors, DDC ack and EDID per port, the load detect on every idle DAC. `--save` writes each port's EDID |
| `disp-ports` | the probe and DISP_PORTS: what is on each port |
| `disp-state` | the engine's state and the core method mirror, read only |
| `disp-init [--dump f] [--hold s]` | the engine's init alone: notifier UPDATE, GET_CAPABILITIES |
| `disp-set [--out N[,M]] [--load-detect] [--src WxH] [--scale none\|centre\|full\|aspect] [--mode WxH] [--fill bars\|grey\|white\|black] [--overscan RRGGBB] [--bpp 8\|32] [--lut ramp\|inv] [--hold s] [--dump f]` | heads driven directly: the output timing from the first output's EDID, else `--mode` from the DMT table, else the source's DMT raster for an analog-only set, else CEA 1080p60. `--out 1,2` is one-head clone. The pattern is drawn at the source size. `--out2 N[,M] [--mode2 WxH[@Hz]] [--scale2 m]` drives head 1 too (one UPDATE), `--flip-test N` times base flips on every head, `--cursor quad\|arrow\|ibeam\|mixed\|colour [--curs-at X,Y] [--curs-comp alpha\|premult\|xor] [--curs-size 32\|64] [--curs-walk] [--no-cursor]` the hardware cursor |
| `native-set ...` | the VxD's own sequence through the api.h calls: core init, MODE_LIST, GET_INFO, MODE_SET, the pattern at `fb_offset`, MODE_RELEASE (options: `docs/testing.md` 2.3) |
| both of the above | `--cycles N`, `--keep` and the recovery's test hooks (`--fail-init`, `--skip-super`, `--fail-set`, `--early-take`, `--stick-intr`, `--fallback`. See `docs/testing.md` 2.3, `design.md` section 17) |
| `disp-reset` | nouveau's PDISPLAY reset alone (`design.md` section 16) |

The full option list is `nv50tool`'s usage line (`tools/linux/nv50tool.c`).
`docs/testing.md` 2.3 has the other commands and the test hooks, and the
VM and test-PC procedures (`DispTest`, the DOS-box round trips).
