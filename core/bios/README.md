# core/bios/ — VBIOS tables and init-script interpreter

Here you find a port of nouveau's `nvkm/subdev/bios` (the image, its
tables and the `init.c` script interpreter) and of the `devinit` pieces
that run the scripts, for the GTS 250's ROM. The display engine
(`core/disp/`) uses it for the DCB, the EDID ports, the PLL calculator
and the output scripts its supervisor runs, and `nv50tool` uses it for a
dry-run trace and a POST.
Facts about the ROM itself are in `docs/hw/basics.md` "The VBIOS", the
GTS 250's tables, opcodes and PLL limits in `docs/hw/gts250.md`.

## Contents

| File | What |
| --- | --- |
| `bios.h` | the API. Its header lists nouveau's source file for every part |
| `tables.c` | the image chain, BIT, version, DCB, connectors, I2C, GPIO, external devices, the display script table (output configs, clock compares), PLL limits and the PLL calculator, ramcfg, the performance table. Read-only on the ROM |
| `init.c` | the interpreter (`nv50_bios_exec`, `nv50_bios_post_scripts`) |
| `devinit.c` | what the scripts need from the card: VGA ports through the 0x601000 mirror, PLL set, GPIO reset and sense, I2C. Also the ROM from PROM and the POST with nouveau's "already POSTed" guard |

The image is a flat buffer the caller owns (64 KiB from PROM, or a
file), and nothing here allocates. The code is portable C (rule 2 of
`CONTRIBUTING.md` "What the code relies on"), so the same code runs in
nv50tool and in the VxD.

## How it works

**What runs.** The 29 opcodes the GTS 250's ROM uses (REPEAT, END_REPEAT,
COPY, NOT, IO_FLAG_CONDITION, ZM_I2C_BYTE, CR_INDEX_ADDR, CR, ZM_CR,
CONDITION_TIME, ZM_REG_SEQUENCE, SUB_DIRECT, COPY_NV_REG, COMPUTE_MEM, IO,
SUB, NV_REG, MACRO, DONE, RESUME, TIME, CONDITION, IO_CONDITION, ZM_REG,
RAM_RESTRICT_PLL, GPIO, RAM_RESTRICT_ZM_REG_GROUP, COPY_ZM_REG, INIT_XLAT)
and the two more the GeForce 8800 GT's ROM needs (IO_RESTRICT_PROG and
IO_RESTRICT_PLL2: one of a list of register values or PLL frequencies,
chosen by a strap in a CRTC register, CR88 in that ROM. `nv50tool post`
runs that ROM's whole POST with them, 360 opcodes, on the card with VBIOS
62.92.12.00.04, 2026-12-12), and ZM_MASK_ADD (a register plus a value,
some bits kept), the one opcode more that public images of other Tesla
boards use (an MSI GeForce 9600 GT's, G94: `nv50tool bios-info` walks
its 95 scripts to their DONE with it, 2026-12-14, `docs/plans/tesla.md`
section 2), execute as nouveau's handlers do. Every other
opcode, including the 37 more that nouveau implements, is traced by name
and refused:
`nv50_bios_exec` stops the script and returns `NV50_ERR_UNSUPP`. To add
one, port its nouveau handler and add a case to `core/tests/test_bios.c`.

**The script budget.** One top-level run stops with `NV50_ERR_HW`, loudly,
at 840 opcodes or 16 levels of nesting: four times the largest run any
script of the GTS 250's or the 8800 GT's ROM makes (210). nouveau has no such limit. The
budget keeps a damaged image from looping in ring 0 (`core/disp/design.md`,
"Loud waits").

**Dry run.** With `execute = 0` a script is walked exactly as nouveau's
`nvbios_post(..., false)` walks it: reads return 0, writes are dropped,
SUB_DIRECT and SUB are not followed (they need `init_exec`), REPEAT
bodies repeat, conditions are traced. The walk needs no card (`core ==
NULL`). The only register nouveau reads outside `init_exec` is the ramcfg
strap 0x101000 (the RAM_RESTRICT opcodes), which reads as 0 without one.

**POST** (`nv50_devinit_post`) follows nouveau's device init: the "adaptor
not initialised" heuristic (CR00 and CR1A both zero, nouveau's
`devinit/nv50.c:96-103`) or `force`, then CR3F = 0x57, then
`nvbios_post` with execute on (the five scripts of the init table, then
the script at table + 14), and when posted, the first display script of
every DCB output (`devinit/nv50.c:120-135`). nouveau initialises the I2C
buses before the POST (`nvkm_i2c_preinit`), so a script's I2C writes
reach the wire. With a card `init->i2c_enabled` is on (the ROM's one I2C
write does not execute: `docs/hw/gts250.md` "Init scripts and POST"). The
VxD does not POST: the VBIOS has initialised the display before Windows
starts.

**The write window** (ours, `bios.h`). A run with `wr_hi` set lets only
the writes inside `wr_lo`-`wr_hi` reach the card, in sub-scripts too: a
VGA port counts as 0x601000 + port, a PLL program as its PLL's register,
the GPIO reset as 0xe100-0xe28c, an I2C write as its bus's register.
Reads, conditions and waits run as they do without a window (a CR read
still selects its index). The others are traced and counted. nv50tool's `post --part ...
--regs LO-HI` runs a chosen part of the scripts that way. Without a
window every write runs, as in nouveau.

**A DCB nouveau repairs.** nouveau replaces the DCB entries of a few
boards it knows by PCI device and subsystem (`nouveau_bios.c`
`apply_dcb_encoder_quirks`). Of those for the NV50 family the one for
an ID the driver offers is ported: the XFX GeForce GTS 250 with
subsystem 1682:2605 (`dcb_fixes` in `tables.c`). `nv50_bios_set_board`
gives the table the board's IDs after the parse (`nv50_bios_load_prom`
takes them from the core, which reads config dwords 0 and 0x2c at the
open), logs one line when a fixup applies, and from then on
`nv50_dcb_outp_parse` returns the repaired entries to every caller. The
board and the effect: `docs/hw/display.md` "Outputs and connectors".

**External devices.** `nv50_bios_extdev_parse` and `nv50_bios_extdev_find`
read the DCB's external-device table (nouveau's `bios/extdev.c`): the
chips beside the GPU on its I2C ports. The GeForce 8800 GT's ROM names an
ADT7473 fan controller there, and one of its init scripts programs it
(`docs/hw/8800gt.md` "The 8800 GT's fan controller").

**Hotplug pins.** `nv50_conn_hpd_func` gives the GPIO function a
connector's hpd bits name (nouveau's `engine/disp/conn.c`), the GPIO
table its line, `nv50_gpio_sense` the line's level and `nv50_gpio_get`
the entry's logic state (`gpio/nv50.c`, `gpio/base.c`). The lines of
this card's connectors: `docs/hw/display.md` "Outputs and connectors".

**PLLs.** Only the VPLLs (4-14 MHz input) compute. The ROM's limit records
for MEMORY, CORE, SHADER, VDEC and 0xe818 have no input range, so
nouveau's `nv04_pll_calc` finds no coefficients and the POST's four
RAM_RESTRICT_PLL opcodes only warn, in nouveau and here: neither
reprograms those PLLs (`docs/hw/basics.md` "Init scripts and POST").

## Tests

`core/tests/test_bios.c` (`make test`):

- a synthetic BIT ROM that exercises every ported opcode on the fake card,
  each write checked, the refusal path, the budget (a script that jumps
  to itself through REPEAT or a sub-script stops at it),
- the write window on the same ROM (inside sub-scripts, on the PLL, GPIO
  and I2C paths), a connector's hotplug function and the GPIO lines'
  levels on the fake card.
- the DCB fixup: the ROM with the XFX board's DCB, read through PROM on
  the fake card with that board's IDs in configuration space, gives
  nouveau's entries, and without the subsystem the ROM's,
- the PLL calculator against the VPLL coefficients nouveau programmed on
  the card (`ref/dumps`, 0x614104/0x614108 at 65000 kHz),
- the synthetic ROM's scripts dry-run against their committed nvbios
  listing `core/tests/bios/synthetic-scripts.txt` (`make gen-bios`
  rewrites it, needs nvbios from `ref/envytools`. By rule 4 of
  `CONTRIBUTING.md` "What the code relies on" the generator and its
  input, the ROM builder in `test_bios.c`, are committed),
- with the card's ROM (`$VM_DIR/gts250.rom`, or `NV50_TEST_ROM`, skipped
  with a message without it): the tables, the whole POST executed on the
  fake card, the POST's dry run in nvbios's order and, when nvbios is
  built, every script, subroutine and display script dry-run against
  nvbios's listing of that ROM, made at test time by
  `tools/gen/nvbios_fixture.py` (neither the ROM nor its listing is
  committed: the ROM is NVIDIA's).

## Tools

    nv50tool bios-trace [--rom file]    # dry run of the POST, trace on stderr
    nv50tool post [--force]             # the POST on the card (Linux, VFIO)
    nv50tool post --part P,... [--regs LO-HI]   # a chosen part of the scripts, a write window
    nv50tool hpd-state [--rom file]     # the connectors' hotplug lines and their levels
