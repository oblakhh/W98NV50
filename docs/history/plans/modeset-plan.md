<!-- Native modesetting plan, drafted 2026-11-08 by a Fable planning agent
from the code and docs at commit f0fe02c, reviewed and adopted by the
working session (spot checks: init.c 2347 lines, nvbios_post at
init.c:2321, devinit/nv50.c:96-103, cl507d.h:131 SOR_SET_CONTROL;
review notes in section 6). "V" = verified by reading, "I" = inferred.
N = ref/linux/drivers/gpu/drm/nouveau. Steps follow the phase 6 pattern:
small, each done when its check passes on the card, the result in
docs/hw/STATUS.md. -->

# Native modesetting plan (2026-11-08)

Goal (DESIGN.md "Scope decision", owner 2026-11-07): native modesetting
with flat-panel scaling and clone mode (VGA monitor and capture card at
once); then the driver tab, stabilisation, OpenGL. First practical win:
a picture on the capture card, the card's only display since 2026-11-07,
while our driver runs.

## 1. What exists

- **VBE path (V).** `drv16/modes.c:179-230` SetDisplayMode:
  VDD_PRE_MODE_CHANGE, accel_sync, `vbe_set_mode` (4F02 | 0xC000,
  `drv16/vbe.c:162`), 4F06 for a 64-byte pitch, FallbackMode (246) when
  the VBIOS's list shrinks. The VxD cannot do INT 10h
  (`core/os/win9x_vxd.c:595` returns -1). `core/mode_vbe.c`:
  MODE_LIST/MODE_SET are `NV50_ERR_UNSUPP` stubs (11-15); SCANOUT_BASE
  writes the VGA CRTC mirror at 0x619400 (43-80), SCANOUT_STATUS reads
  head timing from 0x610ad0/0x610ae8, `vbe_head()` picks the head whose
  vtotal >= 64 (19-24); PALETTE_SET writes 0x619800. `api.h` v3 already
  reserves `NV50_COREF_NATIVE_DISP`, `NV50_MODEF_NATIVE`,
  `struct nv50_mode`, `mode_set_in{id,refresh}` (224-251). `core/disp/`
  holds only a README. PDISPLAY interrupts are "unhandled, logged"
  (`core/intr.c:22`, 488). Registers: `core/hw/nv50_regs_extra.h:52-91`;
  `g80_pdisplay.xml` is in the generator's input (`gen_regs.py:63`),
  `nv_evo.xml` (EVO methods) is not.
- **Hardware facts (V, STATUS.md).** DCB (nvbios on
  `$VM_DIR/gts250.rom`): 0 ANALOG OR1 I2C0 conn0; 1 TMDS SOR0 I2C0 conn0
  (HDMI-capable); 2 ANALOG I2C1 conn1; 3 TMDS SOR1 I2C1 conn1. I2C ports
  0/1 = PNVIO loc 0/1 (bit-bang at 0xe138 + loc*0x18,
  `N/nvkm/subdev/i2c/busnv50.c:94`). Display script table v0x21: TMDS
  subtables 6/7 with scripts 0xb822/26/27 and clock-compare scripts of
  3-6 ZM_REG each; DAC subtable 0 scripts empty. Init script table: 5
  main scripts; the ROM uses ~28 opcodes (NV_REG, ZM_REG, CALL,
  ZM_REG_SEQUENCE, RAM_RESTRICT_ZM_REG_GROUP, COPY_ZM_REG, XLAT, TIME,
  CONDITION, MACRO, COPY_NV_REG, ZM_CR, SUB, RAM_RESTRICT_PLL,
  CONDITION_TIME, CR, REPEAT, CR_INDEX_ADDR, COPY, ZM_I2C_BYTE,
  IO_*CONDITION, IO, GPIO, COMPUTE_MEM, RESUME, NOT, DONE). nouveau's
  after-modeset dump (analog monitor): 0x610200=2d0b001b,
  0x610204=01085633, 0x610010=003fbb09 (a core channel exists),
  0x61c004/0x61c804=10000001 (SORs powered) while 0x610b70/74=0 (no SOR
  attached), head 0 clock 0x0080fde8 = 65000 kHz. G92 uses the g84
  display class (`N/nvkm/engine/device/base.c:963`) and g84 devinit
  (948).
- **Under VBE (V, STATUS 11-04..11-07):** the VBIOS picks outputs from
  DDC at POST and at each 4F02; with the MS2130 alone both SORs are off
  and head 0 drives the DAC; GetScanLine counts the panel's 1080 lines
  while the head registers show the 640x480 timing (the VBIOS uses the
  scaler through EVO; I).

## 2. Interim option: route a SOR after the VBE set, from the VxD

**Not feasible at register level; it needs the EVO core channel and the
IED scripts, i.e. M3 + M4.** Head-to-OR routing is a core-channel
method, `SOR_SET_CONTROL(or) = 0x600 + or*0x40`
(`N/include/nvhw/class/cl507d.h:131`, used by `N/dispnv50/sor507d.c:44`);
nouveau only reads that state back at 0x610b70
(`N/nvkm/engine/disp/nv50.c:231-249`) and writes no routing register.
Lighting TMDS also needs supervisor stages 2.0-3.0: VPLL
(`nv50.c:1308-1315`), the IED "on" scripts (`nv50.c:1029-1083`), RG
clock divider and SOR clock (`nv50.c:1296-1305`, 193-200), then the 3.0
script (1138-1155). `nv50_sor_power` (212-229) only powers the block:
the dump shows both SORs powered and dark.

**Found 2026-11-08 (V): no purchase needed.** The MS2130 answers DDC only
while its stream is open; with tools/vm/capview.sh started before the VM
the VBIOS lights TMDS and the desktop is on the capture card under the
VBE driver (docs/environment.md, STATUS.md 2026-11-08). M1 is done the same way.
The options considered before that finding: (a) an HDMI EDID emulator between the DVI-HDMI cable and
the MS2130 gives the VBIOS a stable EDID, so it should pick TMDS at every
POST (I; a purchase, the owner's call; also a stable reference later);
(b) at most an evening probing NVIDIA's INT 10h OEM display selection
(4F14) from a Win16 test program (I; unknown whether this ROM has it).

## 3. Steps

**M0 — VBIOS init-table interpreter and `nv50tool post` (Linux).** Port
`N/nvkm/subdev/bios/init.c` (only the ~28 opcodes above execute; the
rest trace and refuse loudly), `bit.c`, `dcb.c`, `conn.c`, `i2c.c`,
`gpio.c`, `disp.c` (display script table, `nvbios_outp_match`/`ocfg`/
`oclk`), `pll.c` + `nv04_pll_calc` + `nv50_devinit_pll_set`
(`N/nvkm/subdev/devinit/nv50.c:28-63`), VGA port access through the
0x601000 mirror (`N/nvkm/engine/disp/vga.c:27-115`), strap 0x101000 and
ramcfg (`init.c:1611`, 456). POST = `nvbios_post` (`init.c:2321-2345`)
then script[0] of every DCB entry (`devinit/nv50.c:120-135`). Guard with
nouveau's "already POSTed" heuristic (`devinit/nv50.c:96-103`) and a
`--force`. ROM from the card (PROM), not `$VM_DIR/gts250.rom`. Tests:
`core/tests/test_bios.c` runs every script against the fake BAR0 and
compares the trace with nvbios's (a committed fixture). *Done when:*
after a VM session, `nv50tool post && make hw-test` passes without a
host reboot, and the dry-run trace of scripts 0-4 matches nvbios opcode
by opcode. Step 0 because it ends the card-state trap (docs/environment.md
2026-11-07) for every later Linux step and gives M4 its output scripts.

*Status 2026-11-08:* the Linux side is in (`core/bios/`, `core/disp/i2c.c`,
`nv50tool bios-trace` and `post`, `core/tests/test_bios.c`; STATUS.md entry
of that date). The dry-run trace matches nvbios for every script; the
acceptance run on the card (bios-trace on the real PROM first, then `post`
on a card nothing has POSTed since the host booted, then `make hw-test`)
was done on the card the same day: bios-trace on the PROM matches, `post
--force` runs the whole POST cleanly (432 opcodes), and the post-VM failure
it was meant to cure turned out to be BAR1/BAR3 left in VM mode, now reset
at core open; `make hw-test` passes after a VM session. *M0 done.* Note
from the port: the ROM's non-VPLL PLL limits make
nouveau's calculator fail, so the POST's RAM_RESTRICT_PLL opcodes (MPLL,
core, shader, vdec) only warn in nouveau and here; the PFB register groups
(RAM_RESTRICT_ZM_REG_GROUP) do execute, which is the remaining
memory-init risk on a warm card.

**M1 — Golden TMDS dump (Linux, fresh card or after M0).** Bind nouveau
with the capture card attached (see section 6: switch-gpu.sh needs a
fix first), confirm the picture with `capshot.py`, dump with
`nouveau-dump.sh` to `ref/dumps/<date>-nouveau-tmds.txt`, save the EDID
from `/sys/class/drm/card*-DVI-I-*/edid`. *Done when:* the dump is kept
and shows 0x610b70/74 with the SOR attached, SOR 0x61c0xx state, head
timing 1920x1080@60 (rule 5 base for M4).
*Status 2026-11-08: done.* nouveau bound while capview streamed:
`ref/dumps/2026-11-08-nouveau-tmds.txt` (0x610b70/74 = 0x101, head 0
total 2200x1125) and the EDID `ref/dumps/2026-11-08-ms2130-edid.bin`
(STATUS.md).

**M2 — `core/disp` probe: DCB, connectors, EDID (Linux).** `nv50tool
disp-probe`: parse DCB/conn (M0's tables), bit-bang I2C EDID read at
0x50 on both ports (`busnv50.c`, `bus.c`), retries logged. *Done when:*
the MS2130's EDID (same bytes as M1) is read on the right port, which
settles DVI-I "port 1 vs 2" (STATUS is inconsistent), and the analog
port reports "no EDID" as nouveau does.
*Status 2026-11-08: done* (`nv50tool disp-probe`, 7603f21): DCB connector
0 = I2C 0 (port 0xe138) = DVI-I-1 under nouveau = the capture card; its
EDID ("HD TO USB", HJW 2130, preferred 1920x1080 CEA timing) on the
first try, identical to nouveau's; I2C 1: none. Read on a card the VM
had left un-POSTed for Linux.

**M3 — EVO core channel and supervisor (Linux).** From `nv50_disp_init`
(`nv50.c:1516-1578`: caps copy, steal-from-VBIOS handshake at 0x610024
bit 8 / 0x6194e8, 0x610010 = inst | 9, 0x61002c = 0x370), `oneinit`
(64 KB inst + 4 KB ramht, 1639-1646, from our instmem, never the VBIOS
areas), `nv50_disp_core_init` (963-990), the pushbuffer DMA object, the
notifier (`N/dispnv50/core507d.c:34-100`), supervisor dispatch
(`nv50.c:1365-1434`, intr 1471-1505). Polled in nv50tool; a PDISPLAY
handler in `core/intr.c` for the VxD. Every wait times out and logs
0x610020/24/30 and the core method mirror (rule 7). *Done when:*
SET_NOTIFIER + UPDATE completes, GET_CAPABILITIES reads back, and a
PDISPLAY interrupt is acked.
*Status 2026-11-08: done* (`core/disp/{disp.h,evo.c,disp.c}`, `nv50tool
disp-init`, `core/tests/test_disp.c`; STATUS.md entry "M3 and M4"). The
supervisor is not run in the interrupt: `nv50_disp_intr` acks and records
the stage, `nv50_disp_super` runs it when polled (nv50tool) — the VxD's
choice (ISR, timer or MODE_SET polling) is M7's. Divergences: the push
buffer is a VRAM BO (0x610204 target 01; nouveau uses host memory), the
ctxdma needs the ACCESS_RW bits (0x0019003d), a running channel is
deactivated before its re-init. An UPDATE without a head change raises
no supervisor interrupt; the first PDISPLAY interrupts seen and acked
were M4's three stages (the handover path never triggered: the VM-POSTed
card leaves EVO idle, 0x610024 bit 8 clear).

**M4 — First native mode on TMDS, visible on capshot (Linux).** Head
mode/view/base/core methods (`N/dispnv50/head507d.c:346-430`, 203-277),
`SOR_SET_CONTROL` proto SINGLE_TMDS_A/B by link
(`N/dispnv50/disp.c:1780-1795`), supervisor 1.0/2.0/2.1/2.2/3.0 with
the IED scripts, `nv50_sor_clock`, `nv50_sor_power`; no g94 WARs (g84
class). `nv50tool disp-set --out tmds0 --mode 1920x1080` scans a test
pattern from a VRAM BO. *Done when:* capshot shows the pattern and the
PDISPLAY diff against M1's dump has no unexplained difference.
*Status 2026-11-08: done* (`core/disp/mode.c`, `nv50tool disp-set
[--out N] [--hold s] [--dump f]`): the pattern is on the capture card at
1920x1080 pixel for pixel (`capshot.py --raw`: the default plane-swap
heuristic misfires on the flat bars), every method mirror word we push
matches nouveau's TMDS dump, and the remaining register differences are
listed in STATUS.md: all explained except a handful of bits (0x61c0e4,
0x610c00-38, 0x616404/470) that go with nouveau's HDMI path or its extra
channels, to settle in M5 and when HDMI is added. The sink is driven as
DVI (no infoframes, no 0x6165a4 HDMI_CTRL). Only CEA 1080p60 until M6;
the DAC detaches (DAC_SET_CONTROL 0) when it owns the head.

**M5 — DAC and clone (Linux; the owner's monitor for the DAC).**
`DAC_SET_CONTROL` (`N/dispnv50/dac507d.c`, disp.c:492-520), DAC power
and clock. Clone = both ORs owned by head 0 (one timing); two-head clone
only if the VGA monitor rejects the shared timing. *Done when:* the
pattern is on the monitor alone, then on monitor and capture card
together.

*Status 2026-11-08: done on the card and in the VM; the owner saw the
pictures* (nv50tool steps 2-5, step 6 with `Outputs=3` and
`Outputs=2`, Dink at 8 bpp in clone; STATUS.md "M5 on the owner's
monitor") (branch
commits `disp: M5:`; STATUS.md entry "modesetting M5"). What is in:

- `nv50_disp_set_mode` takes a mask of DCB outputs: TMDS entries get
  `SOR_SET_CONTROL`, ANALOG entries `DAC_SET_CONTROL` (OWNER head,
  RGB_CRT) and `DAC_SET_POLARITY` from the timing; every other OR on the
  head is detached. The supervisor runs the IED scripts and the OR clock
  for *every* IOR attached to the head (`super_ior_next`; nouveau stops at
  the first, DRM never gives a CRTC two encoders), which is what lets one
  head drive SOR0 and DAC2 at once. Verified: clone keeps the capture
  card's picture pixel for pixel, 3 stages, 0 errors.
- `nv50_dac_sense`: nouveau's load detect with the BIT A test value (497
  on this ROM, `nv50_bios_dactestval`). **It sees the owner's monitor on
  connector 1** (R, G and B), and the monitor's EDID reads on I2C 1
  (EV2436W, preferred 1920x1200 @ 193.25 MHz): both contrary to the
  2026-11-01 note under nouveau. Neither is a condition for the DAC.
- API 7: `mode_set_in.outputs` (AUTO / TMDS / DAC / CLONE),
  `mode_set_out.outputs`, `nv50_info.disp_outputs/_up/disp_dac_outp/
  disp_dac_load`. Timing: the TMDS sink's whenever it takes part (so the
  clone is at the capture card's 1080p60 and the monitor must accept
  148.5 MHz 1080p, which its EDID's range should: it is a 1920x1200
  panel); the DAC alone takes its monitor's EDID preferred mode, else the
  desktop mode's own DMT raster (`nv50_disp_timing_dmt`: 640x480 ..
  1920x1200 at 60 Hz, the monitor scales as under VBE). AUTO = TMDS when
  its sink gave an EDID (as before), else the DAC when its monitor was
  seen (EDID or load), else TMDS with the fixed timing: the VM without
  capview streaming would now light the analog monitor instead of a dark
  TMDS.
- nv50.drv: SYSTEM.INI `[display] Outputs=0..3` (0 auto, 1 TMDS, 2 DAC,
  3 clone), passed to MODE_SET as is; the driver tab writes it. Nothing
  else changes in drv16: the pitch, the base and the picture size come
  back from MODE_SET as before.
- nv50tool: `disp-probe` (DDC ack per port, EDIDs, load detect on every
  idle DAC), `disp-set --out N[,M] [--load-detect] [--mode WxH]`,
  `native-set --outputs auto|tmds|dac|clone` (the VxD's sequence).

*The owner's visual check (the "done when"; a monitor on connector 1, the
capture card on connector 0, the VM off, the card on vfio-pci):*

1. `build/nv50tool disp-probe` — expect `i2c 1 ... DDC address 0x50
   acknowledged`, the EV2436W EDID, `DAC2: ... LOAD SEEN, sense bits RGB`.
2. `build/nv50tool disp-set --out 2 --mode 1024x768 --src 1024x768 --hold 20`
   — DAC alone at DMT 1024x768@60 (65 MHz, syncs negative), the monitor
   should sync and show the colour bars with the grey ramp below, a white
   1-px border and a black line inside it, filling the screen (the
   monitor scales 1024x768 itself; its OSD should say 1024x768 60 Hz).
   The capture card shows no signal meanwhile (SOR0 detached).
3. `build/nv50tool disp-set --out 2 --hold 20` — DAC alone at the
   monitor's EDID preferred timing (1920x1200 @ 193.25 MHz): the same
   pattern 1:1, the OSD 1920x1200 60 Hz. If this one fails (no sync /
   out of range) and 2 works, the analog path is fine and the DAC timing
   policy should fall back to DMT (one-line change in native.c).
4. `build/nv50tool disp-set --out 1,2 --hold 20` — clone at the capture
   card's 1080p60: both the monitor and `python3 tools/vm/capshot.py
   out.png` show the 1920x1080 pattern. The monitor must accept CEA
   1080p60 (148.5 MHz) over VGA; if it does not, clone needs a two-head
   mode (M5's fallback plan) or a scaled 1920x1200 output on the DAC.
5. `build/nv50tool native-set --outputs clone --src 1024x768 --hold 20`
   — the VxD's path: the 1024x768 pattern pillarboxed (1440x1080) on
   both. Then `--outputs dac --src 1024x768`: 1024x768 scaled onto the
   monitor's 1920x1200 by the GPU (1600x1200 picture, black bands left
   and right); `--bpp 8` for the LUT path.
6. In the VM later: SYSTEM.INI `[display] Outputs=3`, boot with capview
   streaming: the desktop on both; `Outputs=2`: the monitor alone at its
   1920x1200. Record in STATUS.md.

Open after M5: the DAC alone when the EDID preferred timing is beyond
what the DAC-to-VGA path carries (choose DMT by a pixel-clock cap?);
clone with two heads (only if the monitor rejects the shared timing); the
driver tab's output choice (docs/history/open-points-2026-11-13.md).

*Superseded 2026-11-08 by the display policy (docs/display-policy.md,
API 9; STATUS.md "the display policy on the card"):* the outputs
(AUTO/TMDS/DAC/CLONE on one head) are gone. Ports and screens instead:
the primary screen on head 0 at its own timing (digital: the preferred,
scaled into; analog: the desktop mode's DMT timing inside the EDID's
limits), the secondary on head 1 with its own timing, both scanning the
same framebuffer (`nv50_disp_set_heads`). The one-head clone of M5
remains only for a port with no screen recognised ("blind": both of
port 1's signals at the no-EDID cap). Verified on the card from Linux;
the VM run is next.

**M6 — Scaling (Linux).** Viewport in/out and the none/centre/full/
aspect math (`N/dispnv50/head.c:127-206`, `head507d_view` 401-430);
output timing from the EDID's preferred mode, a fixed CEA 1920x1080 when
the EDID fails. *Done when:* a 640x480 request runs the head at 1080p
and capshot measures 1440 picture columns centred (aspect), 1920
(full), 640 (none/centre).
*Status 2026-11-08: done* (`core/disp/edid.c`, `nv50_disp_view_calc`,
`nv50tool disp-set --src WxH --scale none|centre|full|aspect`; STATUS.md
entry "M6"). Output timing = the EDID's first detailed timing read over
the output's I2C port (the MS2130's 1080p60), else CEA 1080p60. Measured
on the capture frame: 640x480 aspect 1440x1080 at columns 240-1679, full
1920x1080, none 640x480 at 640-1279/300-779; 1024x768 aspect 1440;
1280x1024 aspect 1350 at 285-1634; 1920x1200 aspect 1728. None and
centre are the same here (nouveau's NONE changes the output timing
instead). Finding on the way: a pure black border (OVERSCAN_COLOR 0,
nouveau's value) of certain widths leaves the MS2130 showing "no
signal"; the default border is 0x010101 now (details in STATUS.md).

**M7 — Into the VxD and nv50.drv (VM).** API v4: `mode_set_in` gains
output/scaling fields, GET_INFO the outputs and the native flag;
MODE_LIST from EDID + a fixed table, MODE_SET native, SCANOUT_BASE via
HEAD_SET_OFFSET + UPDATE (vblank-synchronous; keep `take_line` for
`hal32/flip.c`), SCANOUT_STATUS unchanged, PALETTE_SET through the
256-entry LUT (`head507d_olut`) in our VRAM. drv16 calls MODE_SET when
`NV50_COREF_NATIVE_DISP`, else the VBE path stays; RestoreDesktopMode
re-runs the native set after the VDD's text-mode return. A registry
value for the scaling mode (the future driver tab). *Done when:* the
desktop comes up at 1024x768x32 on the capture card at every boot,
ddtest/d3dtest/d3d8test pass, a full-screen DOS box round trip works
(*deferred to bare metal, 2026-11-08: the round trip works in the VM
with policy LEAVE, but the DOS VM itself crashes and the desktop's VRAM
was the VBIOS's until the fix below; the mini-VDD plan, "DOS boxes on
bare metal", is where it is finished*), 1920x1080 and 1920x1200 are in
the INF and set, and the owner sees it.

*Status 2026-11-08: code complete, unit-tested, not yet run in the VM*
(branch commits `disp: M7:`; `core/disp/native.c`, `core/disp/README.md`
has the mechanics; api.h is v4). Decisions, with what they rest on:

- **Takeover.** The VM showed (QEMU `xp` on BAR0, desktop on VBE 0118,
  2026-11-08): 0x610024 = 0x100 (INTR_1 bit 8 set), 0x6194e8 = 0x803,
  0x610010 = 1, 0x610200 = 0x48070008, 0x610b70/74 = 0x101, head 0 at
  2200x1125 (the VBIOS scales 1024x768 onto 1080p itself). So
  `nv50_disp_init`'s handover handshake (nouveau's, unchanged) runs on
  the first native set in the VxD; the init records that it did and the
  VBIOS's 0x610010 for the release. The VxD never POSTs and relies on
  the VBIOS having initialised the display (a native set after a bare
  POST completes dark, STATUS.md 2026-11-08). The probe (MODE_LIST at
  DriverInit) only reads: ROM, DCB, EDID over I2C. The engine init
  happens inside the first MODE_SET (PhysicalEnable), so if it blanks
  the VBIOS's picture the native mode follows at once.
- **Framebuffer.** Inside the scanout window `[0, bar1_ident)` (32 MiB
  since 2026-11-15, 16 MiB before; BAR1 offset 0, fb_gpu, the HAL's flip
  chains at 64 KiB steps), pitch = width * bytes rounded to 256, but *from VRAM 1 MiB*
  (`NV50_NATIVE_FB_OFFSET`, API 5, review fix 2026-11-08): the first
  256 KB are the VBIOS's VGA planes, font and its own EVO instance block
  (0x610010 = 1 at boot), and the desktop at VRAM 0 overwrote them (the
  "comb" on the return from a DOS box, STATUS.md 2026-11-08, likely the
  DOS VM crashes). Every client takes the base from the API: GET_INFO
  `fb_offset` and `mode_set_out.fb_offset` (0 on the VBE path, also
  after a release or a failed set). nv50.drv moves the screen
  selector's base (`fb_rebase`, deBitsOffset stays 0), puts the 2D
  surface at fb_gpu + offset and writes `fbFlat/fbWindow/fbOffset` into
  the DirectDraw block at every mode set (`dd_fb_changed`, also for the
  native->VBE fallback mid-session); the HAL reads `blk->fbOffset` live
  for a chain's GPU addresses and adds it to SCANOUT_BASE's offsets, and
  the VxD refuses a scanout start below the base. `nv50_disp_set_mode`'s
  rule-6 check now refuses anything below `vram_rsvd_head`. Headroom:
  1920x1200x32 (8.8 MiB) still fits; the window for chains is 15 MiB
  (three 1280x1024x32 frames exactly, two 1600x1200x32; one 1920x1200x32,
  as before: DirectDraw reports OUTOFVIDEOMEMORY); raising
  `NV50_BAR1_IDENT_DEFAULT` is a follow-up. Done 2026-11-15: the window
  is 32 MiB, 31 MiB for chains from the base (three 1920x1200x32 frames,
  `core/tests/test_native.c test_window`; the VBE path keeps 16 MiB for
  chains, `drv16/dd.c dd_fb_changed`; docs/hw/display.md "Framebuffer
  placement"). The VxD logs `MODE_SET ->
  ... at VRAM x`, nv50.drv `framebuffer at VRAM offset x: selector ...`
  and `dd: framebuffer at VRAM x` at every set, so a dark screen with the
  picture at the wrong base is read from the logs.
- **Release (review fixes 2026-11-08).** `nv50_disp_release` runs with
  every policy: an UPDATE in flight drained (100 ms), 0x61002c = 0x610028
  = 0, nothing pending, the engine marked released; from there the ISR
  acks nothing (the VBIOS polls INTR_1 bit 8 itself) and only re-clears
  the enables, the supervisor runs no stage and writes no ack, and the
  fini of a released engine is quiet (the latched-ack wedge: a stale
  stage run on the VBIOS's state and an ack without a request). The
  engine's memory (`struct nv50_disp_mem`) is allocated once and kept
  until the core's fini: the VBIOS keeps running over the instance block
  0x610010 points at. The deactivation's wait treats nouveau's unstick
  state (`(0x610200 & 0x009f0000) == 0x00020000`, what the VBIOS's
  channel reads) as finished and caps a foreign channel at 100 ms, so the
  return from a DOS box no longer freezes 2 s. The next MODE_SET after
  any release re-inits (`inits` counts up). Tests: test_native.c (the
  base in every answer, the quiet release, the re-take), test_disp.c
  `test_release_quiet`. nv50.drv clamps an out-of-range `DisplayRelease`
  to LEAVE, the default.
- **DOS boxes / Disable (the riskiest part).** `native_release` in
  nv50.drv runs before the VBIOS gets the display: in SwitchToBgnd (the
  INT 2Fh 4001 hook, before the VDD lets the DOS VM's INT 10h run) and in
  PhysicalDisable (before Disable's INT 10h mode 3). The VxD's
  MODE_RELEASE policy is a SYSTEM.INI key so the card can settle it
  without a rebuild: FULL (default: `nv50_disp_fini`, which blanks, then
  0x6194e8 bit 0 set and 0x610010 restored, ours), FINI (fini only),
  LEAVE (nothing). RestoreDesktopMode re-sets through MODE_SET, which
  initialises the engine again (the handshake again if the VBIOS raised
  bit 8). If MODE_SET fails, nv50.drv falls back to the VBE 4F02 for the
  rest of the session and says so in debugcon.
- **Supervisor.** The ISR records; a mode set polls `nv50_disp_super_poll`
  itself (interrupts on); a VxD global time-out every 20 ms runs the
  poll while the engine is ours, for requests outside a mode set and for
  the ISR's error reports (VMM time-outs run at event time, never inside
  a ring-0 ioctl, and `super_busy` guards the rest).
- **Registry.** SYSTEM.INI `[display]` (read with GetPrivateProfileInt
  like the driver's other settings; a 16-bit driver has no registry
  access worth the name): `NativeDisplay=0` forces the VBE path,
  `ScalingMode=0..3` (none, centre, full, aspect; default 3),
  `DisplayRelease=1..3` (full, leave, fini; default 1). The driver tab
  will write them.
- **GetScanLine under scaling.** SCANOUT_STATUS reports the sink's raster
  plus the desktop's rows (`pic_first/pic_lines/src_lines`); the HAL maps
  the line onto the mode's height. `take_line = active_end` (an UPDATE
  armed at the blank): later than the VBE CRTC's take point, which is the
  safe side for the HAL; to measure.
- **8 bpp.** Format I8 through a double-buffered 256-entry LUT, PALETTE_SET
  switches tables with an UPDATE (nouveau's olut). ddtest's palette runs
  exercise it.
- **A PDISPLAY interrupt with no owner** (the engine released for the
  VBIOS, which may enable interrupts for its own INT 10h) used to turn
  every PMC interrupt off for the session (intr.c's unhandled-source
  rule); it now clears the engine's enables, acks, counts
  (`disp_orphan_intr`) and warns once, so the GDI and D3D fences keep
  their interrupts across a DOS box (test_fifo.c).

*VM test plan for the main session* (logs: the VxD on COM1
`$VM_DIR/serial.log`, nv50.drv on debugcon `$VM_DIR/debugcon.log`; start
capview.sh before the VM so the dongle has an EDID):

1. Deploy nv50core.vxd, nv50.drv, nv50hal.dll (dev loop), boot. In
   serial.log expect, in order: `ioctl: MODE_LIST`, `native: probe:
   display state ...` (the registers above), `native: VBIOS ... from
   PROM`, `native: dcb 1 ... EDID HJW 2130 "HD TO USB" ... preferred
   1920x1080` (or `no EDID` and the 1080p fallback), `native: available:
   dcb 1`, then `ioctl: MODE_SET id 8 scale 3`, `disp: takeover: INTR_1
   00000100 ... handshake`, `disp: VBIOS handover done in N us`, `disp:
   core channel up`, `disp: head 0 -> dcb 1 on SOR0: 1920x1080`, three
   `disp: supervisor` lines, `disp: head 0 armed: 2200x1125`, `native:
   mode 1024x768x32 up`, `disp tick: started`. In debugcon.log:
   `native_init: 21 native modes`, `native_set: MODE_SET -> 0:
   1024x768x32 pitch 4096, picture 1440x1080 on 1920x1080`. The desktop
   should be on the capture card pillarboxed (1440 of 1920 columns);
   `capshot.py --raw`.
2. If the desktop stays dark: read serial.log for the last `disp:` line
   (a `--- PDISPLAY state` dump names the failing wait), and debugcon for
   `NATIVE SET FAILED` (the VBE fallback ran) or its absence (the set
   "succeeded" but the sink shows nothing: compare the mirror lines with
   M4's good set in STATUS.md). To get a desktop back: boot to Safe mode
   (F8), edit C:\WINDOWS\SYSTEM.INI `[display]` `NativeDisplay=0`, boot
   normally (the VBE path as before M7); or copy the previous build.
3. Mode changes: Display Properties to 800x600x32, 1280x1024x32,
   1920x1080x32, 1920x1200x32 (new in the INF), 640x480x8 and back to
   1024x768x32: each a `native_set` line with the expected picture size
   (1440x1080, 1350x1080, 1920x1080, 1728x1080, 1440x1080), `n->inits`
   stays 1 (the engine is not re-initialised: `(set N)` counts up,
   `display engine up (init 1)` appears once). Try `ScalingMode=2` (full)
   and 0 (centred 1:1) through SYSTEM.INI.
4. ddtest, d3dtest, d3d8test as in phase 5 (flips go through
   HEAD_SET_OFFSET + UPDATE now: watch ddtest's flip timing checks and
   `flips: 600 in N ms` in the HAL log for the rate; GetScanLine's range
   is the mode's height). The 8 bpp palette tests check PALETTE_SET
   through the LUT.
5. The DOS-box round trip (the open hardware question): a full-screen
   DOS box (Alt+Enter in a command prompt). debugcon: `SwitchToBgnd`,
   `native_release: reason 1 policy 1`; serial: `native: release ...`,
   `disp: core channel deactivated`, `native: EVO handed back`, `disp
   tick: stopped`. Does the DOS box show text? Then Alt+Enter / exit:
   `RestoreDesktopMode ... native`, `native_set`, `display engine up
   (init 2)` with `handshake` again if the VBIOS raised bit 8, and the
   desktop back. If the DOS box is dark with policy 1, try
   `DisplayRelease=2` (leave) and 3 (fini) in SYSTEM.INI; if the desktop
   does not return, the serial log of the second MODE_SET says where. A
   shutdown ("It is now safe...") exercises the same release from
   Disable.
6. Record the answers in STATUS.md (the handover timing, which release
   policy works, take_line if measured) and close 4a's item 6.

**DOS boxes on bare metal: the mini-VDD plan** (written 2026-11-08, not
implemented; the VM's DOS box crashes made it a bare-metal item).

*Status 2026-11-19: replaced by `docs/plans/minivdd-plan.md`, which is
built (the release in PRE_HIRES_TO_VGA; no INT 10h from ring 0, no
VGA state programmed by the driver: routes (i) and (ii) below were not
needed). The text below is kept as written.*

*Status 2026-11-14: the VM's crashes were the VM's (the VDD's blank fill
reaching the ROM shadow, the iGPU claiming 0xA0000; docs/environment.md
5.7), the failed re-takes the core init's busy wait (docs/hw/display.md
"The core channel"). With those fixed the full-screen round trip and the
windowed box work with the late release from SwitchToBgnd and no
mini-VDD function registered: questions (b) below are answered for the
VM (text shows, the DOS box survives). The plan stays for bare metal,
where nothing has shown a need for it yet.*

Today nv50core.vxd is registered as the display's mini-VDD (nv50.inf
`HKR,DEFAULT,minivdd,,nv50core.vxd`) but never calls
`VDD_Get_Mini_Dispatch_Table`, so the VDD runs with no mini-VDD hooks at
all: PRE/POST_HIRES_TO_VGA, PRE/POST_VGA_TO_HIRES, SAVE/RESTORE_REGISTERS,
SAVE_MESSAGE_MODE_STATE, DISPLAY_DRIVER_DISABLING, PRE_INT_10_MODE_SET
are all unserved. nv50.drv does the release from the INT 2Fh 4001 hook
(SwitchToBgnd), which runs late (the VM trace showed the VBIOS taking
the channel ~3 s before our release) and from the wrong side (ring 3,
16-bit, no way to run the VBIOS without INT 10h). The plan:

1. **Register the table.** At `DEVICE_INIT` (the VxD is static now) call
   `VDD_Get_Mini_Dispatch_Table` (VDD service, returns the table in EDI
   and its size in ECX) and fill the entries we serve; log the size and
   which entries were present (the Win98 VDD's table is longer than the
   Win95 DDK's). Every hook logs one line to COM1 with the VM handle.
2. **Release in PRE_HIRES_TO_VGA.** The VDD calls it before it lets the
   DOS VM's INT 10h run: `nv50_mode_release(LEAVE)` from there (the quiet
   release: interrupts off, nothing pending), the tick stopped. nv50.drv's
   SwitchToBgnd release stays as the fallback and becomes a no-op when
   the VxD has already released (state RELEASED).
3. **Re-take in POST_VGA_TO_HIRES.** The VDD calls it after the system
   VM's display is to be restored and before RestoreDesktopMode: nothing
   to do but log and arm the next MODE_SET, which RestoreDesktopMode
   issues (re-init with the handshake). If the VBIOS left no usable state
   (dark), the VxD side can re-run the init itself here later.
4. **SAVE/RESTORE_REGISTERS, SAVE_MESSAGE_MODE_STATE.** Log only at first
   (what the VDD asks, when); the VBIOS's VGA state is the VDD's business
   as long as the mode set back goes through INT 10h.
5. **DISPLAY_DRIVER_DISABLING, PRE_INT_10_MODE_SET.** Log; PRE_INT_10 is
   the hook to release in should a DOS program's INT 10h come without a
   HIRES_TO_VGA (windowed DOS box going full screen by the program).

The open question: **putting the head back into VGA mode without INT
10h**, so the VxD can hand the VBIOS a display already in the state its
mode 3 expects (today the VBIOS takes our running channel itself, and in
the VM the DOS VM then crashes). Two routes:
- *(i)* find the EVO head state the VBIOS leaves for VGA/VBE modes by
  comparing method mirrors on Linux (`nv50tool disp-state` after a VBE
  set in the VM vs after our native set; the 800x525 @ 25.18 MHz raster
  the DOS-box trace showed, SOR0, 0x610b70) and program it ourselves in
  PRE_HIRES_TO_VGA with our core channel before releasing: the VBIOS's
  INT 10h then finds its own state. Risk: the VBIOS may also depend on
  VGA CRTC/sequencer state EVO does not carry.
- *(ii)* a nested V86 INT 10h mode 3 from PRE_HIRES_TO_VGA
  (`Begin_Nest_V86_Exec`, `Exec_Int 10h` with AX = 0003h, `End_Nest_Exec`
  in the system VM's context), i.e. let the VBIOS do its own text mode
  set under our control, after our release and before the DOS VM's INT
  10h. Risk: the deadlock seen from ring 3 (an INT 10h through DPMI from
  SwitchToBgnd while a faulted DOS VM was torn down, 2026-11-08) must not
  recur from ring 0: run it only when the VDD says the switch is a normal
  one.

To verify first on bare metal (the VM's DOS VM crashes may be QEMU's
VGA I/O routing, STATUS.md 2026-11-08): (a) that the table registers and
PRE_HIRES_TO_VGA / POST_VGA_TO_HIRES arrive, with their timing against
the VBIOS's takeover (0x6194e8 bit 1, INTR_1 bit 8) in the COM1 log; (b)
whether a full-screen DOS box shows text with the quiet LEAVE release
alone (the VBIOS taking the channel itself) and whether the DOS box
survives; (c) only then route (i) or (ii). Record in STATUS.md.

**M8 — hardware cursor and gamma**: cursor PIO channel
(`N/dispnv50/curs507a.c`), LUT for GammaControl; ends the DIB
software-cursor brackets (`drv16/accel.c`). The owner made the cursor a
must (2026-11-08, STATUS.md "owner's checks").

*Status 2026-11-08: the cursor is code complete, verified on the card
through nv50tool, unit-tested, built into the VxD and nv50.drv; passed
in the VM the same day (STATUS.md "hardware cursor in the VM"; DOS boxes
deferred to bare metal like the rest of M7)* (branch commits `disp: M8:`; `core/disp/curs.c`,
`drv16/hwcur.c`, API 6; STATUS.md entry "modesetting M8"). **Gamma is
still open** (GammaControl / C1_GAMMA_RAMP through the head's LUT: the
LUT exists for 8 bpp only; 16/32 bpp would need the LUT on every mode and
a 256-entry ramp, docs/history/open-points-2026-11-13.md). Decisions, with what they rest on:

- **Composition: XOR for every shape.** Windows hands SetCursor an AND/XOR
  CURSORSHAPE whose inverting pixels (AND 1, XOR 1: the I-beam, the
  cross) alpha blending cannot express. Measured on the card, the
  engine's COMPOSITION_XOR is GDI's model exactly: alpha 0xff = opaque
  colour, any other alpha = screen XOR colour, so transparent is
  0x00000000, invert 0x00ffffff, a colour cursor's AND-1 colour 0x00rrggbb
  and opaque 0xffrrggbb. Every shape up to 64x64 is therefore a hardware
  cursor (`nv50_cursor_convert`); the planned software fallback for mixed
  shapes is not needed. Only a shape larger than 64x64, or a session whose
  cursor channel did not come up, answers NV50_CURSOR_SOFT and goes to the
  DIB engine for that shape. Colour cursors (C1_COLORCURSOR) are converted
  from the screen's depth (8 bpp through the palette the core holds, 16
  bpp 5-6-5, 32 bpp xRGB). The image is always the 64x64 layout: a
  W32_H32 cursor reads 256-byte rows on this chip (STATUS.md).
- **Position at interrupt time: the user page, no VxD call.** GET_INFO
  (API 6 `curs_lin`) maps the cursor channel's user page (BAR0 0x647000,
  ring-3 writable like BAR1's mapping) and nv50.drv keeps a DPMI selector
  over it, made at the mode set. MoveCursor, which USER calls from the
  mouse interrupt, is a bounded FREE >= 4 read, the POINT store (the
  image's top-left, signed 16-bit, the hot spot subtracted by the driver:
  the engine's hot spot stays 0 as in nouveau) and the UPDATE store:
  nothing allocated, no lock, no ring transition. The channel is
  independent of the core channel's push buffer, so a mode set's pushes
  and a move never contend; a mode set or release turns the page writes
  off first (`hwcur_mode_changing`) and a stray store into a channel being
  re-initialised can at worst raise its error interrupt, which the ISR
  records (INTR_0 bit 23, rnndb FIFO_ERR_CURSOR_0; nouveau's loop stops
  at bit 20). SetCursor goes through CURSOR_SET (a VxD call: the shape
  into the other half of a double-buffered 2 x 16 KiB image BO from our
  heap, then the head methods with an UPDATE); vmdisp9x calls its VxD
  from SetCursor too. CURSOR_MOVE exists for clients without the page.
- **Scaler and LUT.** The cursor is composed before the scaler and after
  the LUT (measured): positions are desktop pixels in every mode and
  depth and the cursor is scaled with the picture (a 64 px cursor is 90
  px on a 1024x768 -> 1440x1080 desktop); no mapping anywhere, and an 8
  bpp desktop's palette does not touch it.
- **Lifetime.** The shape is kept by the core (`nv50_native.hwcur`) and
  the head's cursor methods are part of every mode set (`nv50_disp_set_mode`
  takes the cursor), so a mode change and the re-take after a release show
  it again; a release (any policy) turns the cursor off with an UPDATE and
  deactivates the cursor channel before `nv50_disp_release`
  (`curs_park`), nouveau's chan-fini order. The image BO stays allocated
  across releases (the VBIOS uses VRAM 0..; ours is at the top). nv50.drv
  re-sends the last position after each set.
- **drv16.** While `hwcur_active`, the DIB engine has no cursor
  (DIB_SetCursorExt(NULL)), accel.c skips the CURSOREXCLUDE brackets and
  the cursor waits, and MoveCursor/CheckCursor do not wait for the GPU.
  The VBE path and a SOFT shape keep the old brackets.

*VM test plan (main session; the build in install/out/, API 6: deploy all
three of nv50core.vxd, nv50.drv, nv50hal.dll and the tools):*

1. Boot with the native desktop. serial.log: after `disp: core channel
   up`, `disp: cursor channel up: 0x610270 = 00010005 (was ...), user page
   at BAR0 647000, FREE 4`. debugcon: `hwcur: cursor page at <lin>
   (selector <sel>)` after `native_set`, then at the first SetCursor
   `hwcur: shape 32x32 hot x,y 1 bpp -> hardware (comp 2, 64x64)`;
   serial: `native: cursor 32x32 hot x,y mono xor 1 bpp: N opaque, M
   inverting, K clear -> hardware (xor, 64 x 64, image 0|1)`. The arrow
   must look like before, the I-beam (a text field) must invert, the
   hourglass, resize arrows and hand must be right; move the mouse fast:
   no lag, no flicker, no trails; park it over text being drawn and over a
   window being dragged (no cursor-shaped holes: the DIB engine draws no
   cursor and accel.c no longer waits for it).
2. `accel: BitBlt by GPU: ... (0 waited for the cursor)` in the accel log
   lines: the cursor syncs must stay 0 on the native path.
3. Cursor at the screen edges and corners (negative coordinates), 8 bpp
   desktop (Dink: the cursor's colours unchanged by the palette), a colour
   cursor if one is at hand (a theme's animated/colour pointer), mode
   changes (the cursor must be back after each `native_set`: `hwcur:
   after the mode set: hardware cursor on`), a full-screen DOS box and
   back, shutdown.
4. If the cursor is missing: debugcon `hwcur: ... -> software` names the
   reason (`CURSOR_SET -> e` or `reason N`: 1 size, 2 format, 3 no
   channel); serial `disp: cursor channel: timeout0/1` means the PIO
   channel did not come up (the engine then runs without it, the DIB
   engine draws). A cursor that does not move: `hwcur: after the mode set:
   no cursor page` (GET_INFO curs_lin 0: the VxD's mapping) or `... lost`
   counts (FREE never >= 4). An error interrupt on chid 7 is reported by
   the poll as `disp: ERROR ... of which N on the cursor channel`.
5. Record in STATUS.md and close this item; gamma stays open.

## 4. Risks and open questions

- VBIOS EVO state at takeover: the 0x610024 bit 8 handshake
  (`nv50.c:1562-1570`) and whether the VBIOS's 4F02 still works after we
  have driven EVO (DOS boxes). Settle: REG_PEEK 0x610024/0x610200 after
  a VBE set in the VM; the DOS-box round trip in M7. *2026-11-08: the
  first half is read (bit 8 set, 0x6194e8 = 0x803 with the desktop on
  VBE: the handshake runs); the second is M7's DOS-box test, with the
  release policy as a SYSTEM.INI key (M7 status above).*
- The MS2130's DDC is unreliable for us too: settle in M2 (retry
  statistics); fallback timing in M6.
- POST on an already POSTed card may wedge it (memory init): guard in
  M0; test on a fresh host boot first.
- Supervisor latency in the VxD: the IED scripts run at interrupt time
  with TIME opcodes (ms waits); the alternative is polling in MODE_SET.
  Decide in M7 after measuring in M3. *Decided: MODE_SET polls, a 20 ms
  VxD time-out polls the rest; nothing runs in the ISR.*
- GetScanLine with scaling reports output lines (0..1079): document,
  keep `take_line` from the real timing. *Done in M7: SCANOUT_STATUS
  names the desktop's rows, the HAL maps the line; take_line =
  active_end until measured.*
- VRAM: LUT, cursor, notifier and pushbuffer from our heap, never the
  first 256 KB or the last 1 MB (rule 6). *M8: the cursor images are a
  kernel BO from the heap, checked against the head/tail reservations in
  nv50_disp_set_cursor and nv50_disp_set_mode.*

## 4a. Before M7: the M3/M4 review's findings (Fable review, 2026-11-08)

Verified identical to nouveau: init incl. the VBIOS handover block, core
channel init, supervisor dispatch, SOR/head state readers, interrupt
acknowledge order, RAMHT, dmac wait/wind/kick; rule 6 holds; Open Watcom
clean. To fix (in core/disp, after M6 merges), ranked for the VxD:

1. A supervisor request left pending on a wait timeout (disp.c
   nv50_disp_wait returns with 0x610030 PENDING unacked) locks EVO up
   ("always ack a request for clock change", rnndb g80_pdisplay.xml
   219-223): on timeout run the supervisor once more, else ack 0x80000000
   and log; in M7 drive it from a timer/DPC too.
   *Done 2026-11-08 (M7 prep), with a correction from the card:* 0x610030
   bit 31 is not a request indicator (it shows an ack written with no
   request outstanding, and stays); an outstanding request shows as
   0x610200 bit 31 (channel busy). `nv50_disp_wait`'s error exits poll
   once more (`nv50_disp_super_poll`, the VxD's timer/DPC entry) and then
   `nv50_disp_super_recover` acks a request the ISR never recorded (busy,
   INTR_1 bits 4-6 clear, nothing pending) and logs the state; the fini's
   drain does the same after 2 s. Verified on the card with the
   `--skip-super 1` hook: the dropped stage-1 request was acked at the
   4 s timeout and stage 2 arrived. The periodic poll never acks by
   itself. Tests: test_disp.c test_super_lost.
2. nv50_disp_fini frees inst/RAMHT/ctxdmas (and later the push BO) while
   the channel is active: deactivate first (nouveau core_fini + intr off),
   leaving "channel off, scanout on", the state the VBIOS leaves for VBE.
   *Done 2026-11-08, with a correction from the card:* `nv50_disp_fini`
   now drains an UPDATE in flight, runs `nv50_disp_core_fini` (bits 4 and
   1:0 off, the 2 s state wait, suspend_put, the channel's error interrupt
   off), then the engine's interrupt enables, then frees everything
   including the push and sync BOs, outside os_lock (`nv50_core_fini`
   calls it before taking the lock). But "channel off, scanout on" is not
   what the hardware gives: deactivating the channel resets the head and
   SOR state (the mirror reads the placeholder 8x5 in both copies) and the
   picture goes (capshot: no signal). The VBIOS's picture under VBE is not
   an EVO channel's. For M7: the VxD never finis the engine while the
   desktop is on it; `nv50tool --keep` keeps the channel running at exit
   for the pattern to persist. Tests: test_fini_and_unwind (order by
   register write sequence, lock depth 0).
3. A failed init leaves c->disp set and 0x61002c/0x610010 live: on error
   0x61002c = 0 and nv50_disp_fini.
   *Done 2026-11-08:* `nv50_disp_init` runs `init_body` and on any error
   `nv50_disp_fini` (0x61002c/0x610028 = 0, a started channel
   deactivated, memory freed, c->disp NULL); test hook `fail_init` 1-3
   (`nv50tool --fail-init N`); the fake-card test checks each step and
   that the next init gets the same instance memory back. Not reached on
   the card (the wedge below came first).
4. Core-fini's 0x001e0000 wait timing out (0x490e0008) is logged and
   passed over, as nouveau does: log the full state (rule 7); record the
   value in docs/hw.
   *Done 2026-11-08:* `nv50_evo_core_fini` logs `nv50_disp_log_state`
   on the timeout and proceeds. On the card the wait passes in 32 ms on
   an idle channel (0x49000008) and times out only with a supervisor
   request outstanding (0xcb0d0008, 0x8f0d0008): STATUS.md.
5. The ISR dumps the method mirror over COM1 (~200 ms under cli) on an
   EVO error: record only, the waiter dumps.
   *Done 2026-11-08:* `nv50_disp_intr` acks and records (err_addr,
   err_data, errored, counts; single 32-bit fields); `nv50_disp_log_isr`
   (from the poll) decodes as nouveau's nv50_disp_intr_error and dumps
   the mirror for an UPDATE error. Nothing is logged in interrupt
   context. Tested on the fake card; the VxD wiring is M7.
6. The handover path (0x610024 bit 8 / 0x6194e8) will likely run on the
   first VxD boot (VBE set just before): peek it in the VM first; do not
   mask INTR_1 bits 8/9.
   *Prepared 2026-11-08:* the ISR acks and counts unknown INTR_1/INTR_0
   bits without masking (a storm of 1000 masks, recorded), the poll
   reports them; the handover block in init_regs is nouveau's unchanged.
   *The VM peek (2026-11-08, main session): bit 8 is set with the desktop
   on VBE, 0x6194e8 = 0x803, so the handshake runs on the first native
   init; whether it completes (bit 1 clears within 2 s) is the first
   line to read in serial.log at the M7 boot.*
7. The supervisor runs the IED scripts and VPLL under os_lock (cli) for
   up to hundreds of ms: in the VxD run it outside the lock with a busy
   flag.
   *Done 2026-11-08:* `nv50_disp_super` claims the pending bits under
   os_lock and runs the stages with it released, `super_busy` turns a
   re-entry away; the fake OS records the lock depth per register write
   (VPLL 0x614100 and the IED script's 0x61c00c at depth 0 in the ROM
   test). Measured on the card: stage 1 within 1 ms of the UPDATE, stages
   2 and 3 a few ms apart (the `[+N ms]` in the log).
8. The ctxdma ACCESS_RW comment credits nouveau, which sets no such bits
   (usernv50.c): fix the comment, use the rnndb define, note the open
   question (our card needed 0x0019003d) in docs/hw.
   *Done 2026-11-08, the finding corrected:* nouveau does set them
   (dispnv50 asks ACCESS_RDWR, usernv50.c:149-150 adds 0x00080000), so
   0x0019003d is nouveau's word too; evo.c derives it line by line and
   builds it from `NV_G80_DMAOBJ_*`; the open question (why USEVM fails
   for a display ctxdma) is in docs/open-points.md.
9. nv50_evo_wait fails silently for too many dwords.
   *Done 2026-11-08:* logged, and tested.

**Incident 2026-11-08 (M7 prep), card wedged:** the `--skip-super`
exercise left the engine busy for good after stage 2 ran with stale state
(no stage 3; deactivation, re-init and nouveau's probe time out; acks
latch): STATUS.md entry of that night, docs/open-points.md. The VBIOS
POST (the VM start or `nv50tool post --force`) is the expected cure. For
M7 this adds: the VxD's supervisor must never skip a stage, and a mode
set whose wait fails must not be retried before the channel is idle
(0x610200 bit 31 clear).

## 5. Reviewers

Fable reviews for M0 (interpreter semantics against nvbios, the POST
guard), M3 (channel, supervisor, interrupt hang paths), M7 (ABI v4,
drv16 Disable/Enable path).

## 6. Review notes (working session, 2026-11-08)

- `tools/vm/switch-gpu.sh nouveau` cannot hand the card to nouveau on
  this host: `driverctl unset-override` does nothing on kernel 7.0
  (`driverctl list-overrides`: "No overridable devices found. Kernel too
  old?"), so the card stays on vfio-pci (2026-11-07). M1 needs the
  switch through sysfs instead (driver_override, unbind, bind), which
  needs root: either the owner runs it, or host-setup.sh gains exact
  sudoers rules for those writes.
- M0's acceptance run ("after a VM session") is also its riskiest test:
  a failed POST can need a host reboot. Run the dry-run trace and the
  fake-BAR0 tests first; the first real POST on a card the VM used.
