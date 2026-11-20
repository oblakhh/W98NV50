# core/bios/ — VBIOS tables and init-script interpreter

A port of nouveau's `nvkm/subdev/bios` (the image, its tables and the
`init.c` script interpreter) and of the `devinit` pieces that run the
scripts, for the GTS 250's ROM. The display engine (`core/disp/`) uses it
for the DCB, the EDID ports, the PLL calculator and the output scripts
its supervisor runs; `nv50tool` uses it for a dry-run trace and a POST.
Facts about the ROM itself (its tables, opcodes, PLL limits) are in
`docs/hw/card.md`.

## Contents

| File | What |
| --- | --- |
| `bios.h` | the API; its header lists nouveau's source file for every part |
| `tables.c` | the image chain, BIT, version, DCB, connectors, I2C, GPIO, the display script table (output configs, clock compares), PLL limits and the PLL calculator, ramcfg, the performance table; read-only on the ROM |
| `init.c` | the interpreter (`nv50_bios_exec`, `nv50_bios_post_scripts`) |
| `devinit.c` | what the scripts need from the card: VGA ports through the 0x601000 mirror, PLL set, GPIO reset, I2C; the ROM from PROM; the POST with nouveau's "already POSTed" guard |

The image is a flat buffer the caller owns (64 KiB from PROM, or a file);
nothing here allocates. Portable C (CLAUDE.md rule 2): the same code runs
in nv50tool and in the VxD.

## How it works

**What runs.** The 29 opcodes this card's ROM uses (REPEAT, END_REPEAT,
COPY, NOT, IO_FLAG_CONDITION, ZM_I2C_BYTE, CR_INDEX_ADDR, CR, ZM_CR,
CONDITION_TIME, ZM_REG_SEQUENCE, SUB_DIRECT, COPY_NV_REG, COMPUTE_MEM, IO,
SUB, NV_REG, MACRO, DONE, RESUME, TIME, CONDITION, IO_CONDITION, ZM_REG,
RAM_RESTRICT_PLL, GPIO, RAM_RESTRICT_ZM_REG_GROUP, COPY_ZM_REG, INIT_XLAT)
execute as nouveau's handlers do. Every other opcode, including the 41
more that nouveau implements, is traced by name and refused:
`nv50_bios_exec` stops the script and returns `NV50_ERR_UNSUPP`. To add
one, port its nouveau handler and add a case to `core/tests/test_bios.c`.

**The script budget.** One top-level run stops with `NV50_ERR_HW`, loudly,
at 840 opcodes or 16 levels of nesting: four times the largest run any
script of either card's ROM makes (210). nouveau has no such limit; it
keeps a damaged image from looping in ring 0 (`core/disp/design.md`,
"Loud waits").

**Dry run.** With `execute = 0` a script is walked exactly as nouveau's
`nvbios_post(..., false)` walks it: reads return 0, writes are dropped,
SUB_DIRECT and SUB are not followed (they need `init_exec`), REPEAT
bodies repeat, conditions are traced. The walk needs no card (`core ==
NULL`); the only register nouveau reads outside `init_exec` is the ramcfg
strap 0x101000 (the RAM_RESTRICT opcodes), which reads as 0 without one.

**POST** (`nv50_devinit_post`) follows nouveau's device init: the "adaptor
not initialised" heuristic (CR00 and CR1A both zero, nouveau's
`devinit/nv50.c:96-103`) or `force`; CR3F = 0x57; `nvbios_post` with
execute on (the five scripts of the init table, then the script at table
+ 14); when posted, the first display script of every DCB output
(`devinit/nv50.c:120-135`). nouveau initialises the I2C buses before the
POST (`nvkm_i2c_preinit`), so a script's I2C writes reach the wire; with a
card `init->i2c_enabled` is on (the ROM's one I2C write never executes:
`docs/hw/card.md` "Init scripts and POST"). The VxD never POSTs: the
VBIOS has initialised the display before Windows starts.

**PLLs.** Only the VPLLs (4-14 MHz input) compute. The ROM's limit records
for MEMORY, CORE, SHADER, VDEC and 0xe818 have no input range, so
nouveau's `nv04_pll_calc` finds no coefficients and the POST's four
RAM_RESTRICT_PLL opcodes only warn, in nouveau and here: neither
reprograms those PLLs (`docs/hw/card.md` "Init scripts and POST").

## Tests

`core/tests/test_bios.c` (`make test`):

- a synthetic BIT ROM that exercises every ported opcode on the fake card,
  each write checked; the refusal path; the budget (a script that jumps to
  itself through REPEAT or a sub-script stops at it);
- the PLL calculator against the VPLL coefficients nouveau programmed on
  the card (`ref/dumps`, 0x614104/0x614108 at 65000 kHz);
- the synthetic ROM's scripts dry-run against their committed nvbios
  listing `core/tests/bios/synthetic-scripts.txt` (`make gen-bios`
  rewrites it, needs nvbios from `ref/envytools`; CLAUDE.md rule 4: the
  generator and its input, the ROM builder in `test_bios.c`, are
  committed);
- with the card's ROM (`$VM_DIR/gts250.rom`, or `NV50_TEST_ROM`; skipped
  with a message without it): the tables, the whole POST executed on the
  fake card, the POST's dry run in nvbios's order and, when nvbios is
  built, every script, subroutine and display script dry-run against
  nvbios's listing of that ROM, made at test time by
  `tools/gen/nvbios_fixture.py` (neither the ROM nor its listing is
  committed: the ROM is NVIDIA's).

## Tools

    nv50tool bios-trace [--rom file]    # dry run of the POST, trace on stderr
    nv50tool post [--force]             # the POST on the card (Linux, VFIO)
