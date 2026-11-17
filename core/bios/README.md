# core/bios — VBIOS tables and init-script interpreter (modesetting M0)

Port of nouveau's `nvkm/subdev/bios` (tables, `init.c` interpreter) and the
`devinit` pieces that run the scripts, for the GTS 250's ROM. `bios.h` is
the API and documents the file layout; the design notes are here.

**What runs.** The 29 opcodes this card's ROM uses (REPEAT, END_REPEAT,
COPY, NOT, IO_FLAG_CONDITION, ZM_I2C_BYTE, CR_INDEX_ADDR, CR, ZM_CR,
CONDITION_TIME, ZM_REG_SEQUENCE, SUB_DIRECT, COPY_NV_REG, COMPUTE_MEM, IO,
SUB, NV_REG, MACRO, DONE, RESUME, TIME, CONDITION, IO_CONDITION, ZM_REG,
RAM_RESTRICT_PLL, GPIO, RAM_RESTRICT_ZM_REG_GROUP, COPY_ZM_REG, INIT_XLAT)
execute as nouveau's handlers do. Every other opcode, including the 41
nouveau implements, is traced by name and refused: `nv50_bios_exec` stops
the script and returns `NV50_ERR_UNSUPP`. Add an opcode with its nouveau
handler and a case in `core/tests/test_bios.c`.

**Dry run.** `execute = 0` walks a script exactly as nouveau's
`nvbios_post(..., false)` does: reads return 0, writes are dropped,
SUB_DIRECT/SUB are not followed (they need `init_exec`), REPEAT bodies
repeat, conditions are traced. The walk needs no card (`core == NULL`); the
only register nouveau reads outside `init_exec` is the ramcfg strap
0x101000 (RAM_RESTRICT opcodes), which reads as 0 without a card.

**POST** (`nv50_devinit_post`) follows nouveau's device init order: the
"adaptor not initialised" heuristic (CR00 and CR1A both zero,
`devinit/nv50.c:96-103`) or `force`; CR3F = 0x57; `nvbios_post` with
execute = post (the 5 scripts of the init table, then the script at table
+ 14); when posted, the first display script of every DCB output
(`devinit/nv50.c:120-135`). nouveau initialises the I2C buses before
the POST (`nvkm_i2c_preinit`), so script I2C writes reach the wire; with
a card `init->i2c_enabled` is on. This ROM's one ZM_I2C_BYTE never
executes (IO_CONDITION 4 false after CR8F = 0).

**Tests** (`core/tests/test_bios.c`, `make test`): a synthetic BIT ROM
exercising every ported opcode on the fake BAR0 with each write checked;
the refusal path; the PLL calculator against the VPLL coefficients nouveau
programmed on the card (ref/dumps 0x614104/0x614108 at 65000 kHz). With the
card's ROM (`$VM_DIR/gts250.rom`, not committed; `NV50_TEST_ROM` to point
elsewhere; skipped with a message when absent): the tables, the whole
POST executed on the fake card and, when nvbios is built (`ref/envytools`),
every script, subroutine and display script dry-run against nvbios's
listing of the ROM, made at test time by `tools/gen/nvbios_fixture.py`
(the ROM is NVIDIA's: neither it nor its listing is committed); the POST
dry run in nvbios's order. The same comparison runs always on the
synthetic ROM, against its committed listing
`core/tests/bios/synthetic-scripts.txt` (`make gen-bios`; CLAUDE.md rule 4:
the generator and its input, the ROM builder in `test_bios.c`, committed).

**Findings from the ROM** (2026-11-08, from `nvbios -p pll` and the port;
docs/hw/STATUS.md): the PLL limit records for MEMORY (0x4008), CORE
(0x4028), SHADER (0x4020), VDEC (0x4030) and 0xe818 have
`vco1.max_inputfreq = 0`, so nouveau's `nv04_pll_calc` finds no
coefficients and the four RAM_RESTRICT_PLL opcodes of the POST only warn:
nouveau never reprograms those PLLs from the init tables on this card, and
neither does this port. Only the VPLLs (4-14 MHz input) compute.

Tools: `nv50tool bios-trace [--rom file]` (dry run, trace on stderr),
`nv50tool post [--force]`.
