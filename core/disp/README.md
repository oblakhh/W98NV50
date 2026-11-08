# core/disp — native modesetting track

Port of nouveau's `nvkm/engine/disp/nv50.c` (EVO core channel, head
configuration, DAC/SOR programming via the VBIOS init tables) with the g84
class this chip uses, and of the dispnv50 side that drives it (core507d,
head507d, sor507d). Developed and tested on Linux through VFIO with
`nv50tool disp-*` commands, folded into the VxD when it can set the modes
VBE sets today (M7). Sets `NV50_COREF_NATIVE_DISP` when active. Plan and
status: `docs/modeset-plan.md`; what the card showed: `docs/hw/STATUS.md`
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
  (`nv50_disp_chan_mthd`, g84 lists).
- `disp.c` (M3, M7 prep): `nv50_disp_init` (caps copies, VBIOS handover
  at 0x610024 bit 8 / 0x6194e8, 0x610010, 0x61002c = 0x370, IOR power,
  the armed outputs from the hardware; a failed init unwinds through
  `nv50_disp_fini`), `nv50_disp_fini` (an UPDATE in flight drained, the
  core channel deactivated as nouveau's core_fini, interrupts off, memory
  freed; outside os_lock), `nv50_disp_intr` (interrupt context: errors
  acked and recorded, vblanks acked, supervisor bits acked and left
  pending, other bits acked and counted, nothing logged),
  `nv50_disp_log_isr` (the poll reports the ISR's records),
  `nv50_disp_super` (stages 1.0, 2.0, 2.1 VPLL, 2.2 OnInt2 + rg/SOR
  clock, 3.0 OnInt3, through `core/bios`' interpreter; run with os_lock
  released behind a busy flag), `nv50_disp_super_poll` (the VxD's
  timer/DPC entry), `nv50_disp_super_recover` (a request whose interrupt
  was lost, acked at a wait's error exit or in the fini), the head/IOR
  state readers, IOR power and clocks. PMC source 0x04000000 reaches it
  from `core/intr.c` once `c->disp` exists. Test hooks
  `nv50_disp_hooks.fail_init/skip_super` (nv50tool `--fail-init`,
  `--skip-super`). Deactivating the core channel blanks the display on
  this card (STATUS.md 2026-11-08 M7 prep): `keep_channel` (nv50tool
  `--keep`) leaves it running at exit.
- `mode.c` (M4): `nv50_head_atomic_check_mode`'s timing math,
  head507d's view/mode/core/base/ovly/dither/procamp methods,
  `SOR_SET_CONTROL` (SINGLE_TMDS_A/B by link; DUAL_TMDS at >= 165 MHz
  untested), DAC detach, and `nv50_disp_set_mode`, which pushes it all
  and runs the supervisor stages inside the notifier wait. M6 added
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

Every wait has a timeout and logs the PDISPLAY state first
(`nv50_disp_log_state`: 0x610020/24/28/2c/30, the channel registers,
PUT/GET, the error record, the method mirror). Not ported: DP, LVDS, TV,
HDMI infoframes (the sink is driven as DVI), the base/overlay/cursor
channels, the overscan compensation of nouveau's view math (an HDMI
connector property), scaler taps other than nouveau's TAPS_1, the DAC
(M5).

Tests: `core/tests/test_disp.c` (`make test`): the M7 preparation (the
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
BAR0; with the card's ROM (`~/win98/gts250.rom` or `NV50_TEST_ROM`) the
whole mode set's methods (also scaled) and the three supervisor stages
with the IED scripts and the VPLL.

Tools: `nv50tool disp-state` (read only), `disp-init [--dump f] [--hold
s]`, `disp-set [--out N] [--src WxH] [--scale none|centre|full|aspect]
[--mode 1920x1080] [--fill bars|grey|white|black] [--overscan RRGGBB]
[--hold s] [--dump f]` (output timing from the EDID, the pattern drawn
at the source size); both take `--cycles N` (fini + init, and the mode
set, N times in one process), `--keep` (the channel left running at
exit so the picture stays), `--fail-init N` and `--skip-super N` (the
test hooks).

The VBIOS side (tables, init-script interpreter, POST) is `core/bios/`.
