# NV92 PGRAPH context program (ctxprog) and initial context (ctxvals)

This document describes the PGRAPH context-switch microcode and the
default context image the core uploads for the G92b: how nouveau's
generator is run offline and committed, which hardware inputs it reads,
what it produces for this card, the upload and per-channel sequences, and
how the result is checked. It is for anyone touching `core/gr.c`, the
generator in `tools/gen/ctxprog/`, or a port to another Tesla chip. The
bring-up around it is in `bringup.md`.

Contents: What it is · How the harness reproduces nouveau · Hardware
inputs · Result for the GTS 250 parameters · Upload sequence · Cross-checks
done (offline) · Verified on the card · Corrections to the provisional
header

The committed program is the one nouveau uploads to this card, and PGRAPH
runs with it: the unit mask 0x1540 reads `f30f00ff` and matches the
generator's input, and a mmiotrace shows nouveau writing exactly
`nv92_ctxprog[]` (2026-11-01; "Verified on the card").

## What it is

On NV50-family GPUs, PGRAPH switches contexts itself by running a small
microcode program, the *ctxprog*, from a 512-instruction code RAM. The driver
must upload it, and must give every channel a context object in instance
memory initialised with default values (*ctxvals*). Without them only one
channel works and 3D locks up (comment at the top of nouveau's `ctxnv50.c`).

nouveau ships no binary for this. It generates both at runtime in
`nvkm/engine/gr/ctxnv50.c`, with the `cp_*` helpers in `ctxnv40.h`. We run
that generator offline and commit its output:

| File | What |
| --- | --- |
| `core/gr_ctxprog.h`, `core/gr_ctxprog.c` | generated: `nv92_ctxprog[]`, `nv92_ctxvals[]`, sizes, generation parameters, `nv92_ctxprog_units_ok()` |
| `tools/gen/ctxprog/nouveau/ctxnv50.c`, `ctxnv40.h` | verbatim copies; `nouveau/SOURCE` has the commit (torvalds/linux 5b0764a53235) and sha256 |
| `tools/gen/ctxprog/shim/` | the minimal kernel/nvkm stand-ins the generator needs |
| `tools/gen/ctxprog/harness.c` | runs the generator, logs every hardware access, emits the C files |
| `tools/gen/extract-ctxprog.sh` | builds the harness, regenerates (`make gen-ctxprog`), `--check` (in `make test`), `--disasm` |
| `docs/hw/ctxprog-nv92.txt` | envydis listing of the program, for review |

`make gen-ctxprog` (also a prerequisite of `make gen`) needs only a C
compiler (the Makefile's `$(CC)`, passed as `HOSTCC`) and `sha256sum`,
never `ref/`. It also rewrites the listing when envydis is available
(`ref/envytools/build/envydis/envydis`, or `ENVYDIS=`); without envydis it
says whether the committed listing still matches and, if not, exactly what
to run. `make test` stays strict about the listing. The upstream repository
and commit are recorded only in `tools/gen/ctxprog/nouveau/SOURCE`; the
script passes them to the harness build. When `ref/linux` exists and its
copy of the generator differs, the script prints a non-fatal drift note
(also under `make test`).

## How the harness reproduces nouveau

nouveau calls the generator twice (citations: `gr/nv50.c`, `gr/ctxnv50.c`):

1. `nv50_gr_init()` → `nv50_grctx_init(device, &gr->size)`, PROG mode: builds
   the program into a 512-word buffer (`.ctxprog_max = 512`; `cp_out()` hits
   `BUG_ON` beyond that) and uploads it with `nvkm_wr32()`. Returns the
   context size `ctxvals_pos * 4`.
2. `nv50_gr_chan_bind()` → `nvkm_gpuobj_new(device, gr->size, align, true, …)`
   (zero-filled) then `nv50_grctx_fill()`, VALS mode: writes the defaults with
   `nvkm_wo32()`.

The harness calls the same two functions against a fake device. The
program is taken from the **captured `nvkm_wr32()` sequence**, so it is what
nouveau puts on the bus. The image is a zero-filled buffer of exactly the
returned size; any `nvkm_wo32()` outside it, any other register write during
fill, a leaked allocation or a read of any register other than 0x1540 aborts
the run.

## Hardware inputs

Every input the generator consumes (found by reading all of `ctxnv50.c` and
`ctxnv40.h`; the harness enforces it by refusing unmodelled reads):

| Input | Where read | Value used | Effect for chipset 0x92 |
| --- | --- | --- | --- |
| `device->chipset` | ~218 comparisons | `0x92` | everything |
| `nvkm_rd32(0x1540)` | `nv50_gr_construct_mmio`, `_xfer1`, `_xfer2` (3 reads per mode, 6 total) | `0x030f00ff` (the card reads `f30f00ff`: the same in the mask) | bits `0x03ff03ff` change the output |
| `device->fb->ram->type` | `nv50_gr_construct_mmio`, 0x407d08 default, only in the `chipset >= 0xa0` branch | `gddr3` (placeholder) | none: output identical for all 14 RAM types (harness checks; for 0xa0 it does flag a difference, so the probe works) |

The "bits that change the output" mask is measured, not reasoned: the
harness flips each of the 32 bits of the 0x1540 value and compares
program, size and image.

### 0x1540 bit layout and the GTS 250's value

0x1540 is PBUS `HWUNITS_0` (envytools `rnndb/bus/pbus.xml`, variant
G80:GF100): bits 0–15 `TPC_MASK`, 16–23 `PART_MASK` (memory partitions),
24–27 `MP_MASK` (MPs inside each TPC), bit 28 `UNK28` ("not setting bit 28
causes the card to die"), 29 `UNK29`, 30 `VDEC`, 31 `UNK31`.

`ctxnv50.c` decodes it the same way for chipsets below 0xa0:

- TP *i* present = bit *i*. `construct_mmio` loops `i < 10` (per-TP MMIO at
  `0x408000 + (i << 12)`); `xfer1` strands 4–7 use bits 0–7 in pairs;
  `xfer2` uses bits 0–7. nouveau's `gr/nv50.c` (`nv50_gr_init`,
  `nv50_gr_tp_trap`) also treats bits 0–15 as TPs.
- "ROP group" *i* present = bit 16+*i*. `construct_mmio` loops `i < 8`
  (0x407000 + (i << 8)); `xfer1` strand 3 loops only `i < 6` below 0xa0
  (a nouveau quirk: bits 22–23 would add MMIO state but no strand-3 state;
  irrelevant for G92, which uses bits 16–19). rnndb calls these memory
  partitions.
- MP *j* of every TP present = bit 24+*j*, `j < 2` below 0xa0
  (`construct_mmio`, `0x408200 + (j << 7)` per TP; `nv50_gr_mp_trap` reads it
  the same way, looping `i < 4`).

envytools `docs/hw/gpu.rst` lists G92 as **8 TPCs, 2 MPs/TPC, 4 PARTs**
(maximal numbers). A full G92 (128 shaders = 8 × 2 × 8) therefore reads, in
the bits the generator uses:

    TPC 0x00ff | PART 0x0f << 16 | MP 0x3 << 24  =  0x030f00ff

The card reads `f30f00ff` (`nvapeek`, 2026-11-01): the same in the
generator's bits, plus bits 28-31 (UNK28, UNK29, VDEC, UNK31) outside the
mask, which do not affect the generator. The "16 ROPs" of the retail spec
do not appear directly: the generator only sees the 4 partitions.

`nv92_ctxprog_units_ok(live)` compares only the `0x03ff03ff` bits. The core
calls it with the live 0x1540 before uploading and refuses (log and fail
`nv50_gr_init`) on mismatch (`nv50_core_check`, `docs/hw/bringup.md`). A cut-down G92 (e.g. 7 TPs, `0x030f007f`) gives
a different program (240 words) and must be regenerated, not patched.

## Result for the GTS 250 parameters

| | |
| --- | --- |
| chipset | 0x92 |
| program | 259 words of 512 (1036 bytes), last word `CP_END` 0x0060000c |
| context size | 0x66700 bytes (419584, 104896 words) |
| non-zero context words | 2463 (in 978 runs of 2.5 words on average) |
| committed form | sorted `{ byte offset, value }` pairs, 19.7 KB; runs+data would be 21.5 KB, the full image 410 KB |

Context image layout (from the listing): words 0x00–0x3f header (word 1 is
0x400828), MMIO state from word 0x40, xfer area 1 ("main") at word 0x500,
0x2dd2 × 8 words; xfer area 2 ("mp") at word 0x173c0, 0x43e × 8 words; then
0x400 words of padding (`ctxvals_pos += 0x400`, "no idea why you need it").

## Upload sequence

From `gr/nv50.c nv50_gr_init()` and `gr/ctxnv50.c nv50_grctx_init()`; order
matters, do not tidy:

1. `0x40008c = 0x00000004`; trap enables `0x400804, 0x406800, 0x400c04,
   0x401800, 0x405018, 0x402000 = 0xc0000000`; per present TP *i* (bits of
   0x1540, `i < 16`) `0x408900/0x408e08/0x408314 + (i << 12) = 0xc0000000`.
2. `0x400108, 0x400138, 0x400100, 0x40013c = 0xffffffff`; `0x400500 = 0x00010001`.
3. **ctxprog upload**: `0x400324 = 0` (code upload index), then
   `0x400328 = nv92_ctxprog[i]` for i = 0 … 258 (data, index auto-increments).
   The harness verified these are the only writes the generator makes.
4. `0x400824, 0x400828, 0x40082c, 0x400830, 0x40032c, 0x400330 = 0`.
5. zcull: `0x402ca8 = 0x00000800` (chipset & 0xf0 == 0x90), then
   `0x402c20 + i*0x10 … 0x402c2c + i*0x10 = 0` for i < 8.

### Per channel

What nouveau does for NV92 (`device/base.c nv92_chipset`: `fifo =
g84_fifo_new`, `gr = g84_gr_new`, whose channel object is `nv50_gr_chan`),
checked against ref/linux 5b0764a53235:

1. `engine/fifo/cgrp.c nvkm_cgrp_vctx_get` (line 163): `g84_engn` has `.bind`
   and no `.ctor2`, so it calls `nvkm_object_bind(vctx->ectx->object, NULL, 0,
   &vctx->inst)`: no parent object, align 0.
2. `engine/gr/nv50.c nv50_gr_chan_bind`: `nvkm_gpuobj_new(device, gr->size, 0,
   true, NULL, …)`, then `nv50_grctx_fill()`.
3. `core/gpuobj.c nvkm_gpuobj_ctor` (line 201), no parent:
   `nvkm_memory_new(device, NVKM_MEM_TARGET_INST, size, abs(0), zero, …)`;
   the gpuobj's `addr`/`size` are `nvkm_memory_addr()`/`nvkm_memory_size()`.
4. `subdev/instmem/nv50.c nv50_instobj_new`: `page = max(order_base_2(0), 12)`
   = 12 (`order_base_2(0)` is 0 per `include/linux/log2.h`, which is not in the
   sparse ref clone; the `max` makes it at least 12 either way), then
   `nvkm_ram_get(device, 0, 1, 12, size, contig = true, back = true)`.
   `subdev/fb/ram.c` allocates `ALIGN(size, 1 << 12)` as one contiguous,
   4 KiB-aligned VRAM block with `nvkm_mm_tail` (from the top of the VRAM
   heap). `nvkm_vram_size()` returns the rounded size:
   **`NV92_CTXVALS_ALLOC_SIZE` = ALIGN(0x66700, 0x1000) = 0x67000 bytes.**
5. `subdev/instmem/base.c nvkm_instobj_new`: `nv50_instmem` has `.zero =
   false`, so the base code zeroes the *requested* `size` (0x66700 bytes);
   the last 0x900 bytes of the block are not written.
6. `engine/fifo/g84.c g84_ectx_bind`, GR → `ptr0 = 0x20`, writes the channel's
   engine block `chan->eng`:

   | offset | value |
   | --- | --- |
   | 0x20 | `0x00190000` (flags) |
   | 0x24 | `lower_32_bits(limit)` |
   | 0x28 | `lower_32_bits(start)` |
   | 0x2c | `upper_32_bits(limit) << 24 \| lower_32_bits(start)` |
   | 0x30, 0x34 | 0 |

   with `start = vctx->inst->addr` (VRAM address of the block) and `limit =
   start + vctx->inst->size - 1`, i.e. with the **rounded** size
   (start + 0x66fff). Note that +0x2c ORs in `lower_32_bits(start)`, not
   `upper_32_bits(start)`; that is what both `g84.c` and `fifo/nv50.c` write.
   The core writes it the same way and the card accepts it (4 channels
   switching PGRAPH contexts for 2 minutes, 1138 re-creates in an hour,
   2026-11-01; `docs/hw/bringup.md` simgpu finding 1). Not compared with a
   dump of nouveau's own engine block.

The core does the same: it allocates `NV92_CTXVALS_ALLOC_SIZE` bytes,
4 KiB-aligned and contiguous, in instance memory (rule 6: like nouveau's
VRAM heap, the carve-out excludes the VBIOS-owned tail); zeroes at least
the first `NV92_CTXVALS_SIZE` bytes; writes each `nv92_ctxvals[k].val` at
`nv92_ctxvals[k].off`; then fills the engine block as above. The same text
is in the header comment of `core/gr_ctxprog.c`.

Register roles per envytools `envydis/ctx.c` (header comment, G80): 0x400320
is the ctxctl CMD register, 0x400324 the code upload index, 0x400328 the code
upload data (write-only, auto-increment), 0x40032c/0x400330 current/next
channel, 0x400784 the channel used for context memory access.

## Cross-checks done (offline)

- **Disassembly**: `envydis -n -m ctx -V g80 -w` (envytools f102b82; `ctx`
  machine, `g80` = G80:G200 variant) decodes all 259 words; the only `???`
  are four flag bits envydis has no name for (0x01, 0x0b, 0x0e, 0x20 =
  nouveau `UNK01`, `UNK0B`, `XFER_SWITCH`, `UNK20`), never an opcode. Listing:
  `docs/hw/ctxprog-nv92.txt`; `--check` verifies it lists the committed words.
- **Regeneration**: `make test` rebuilds the harness from the in-repo copy
  and compares `core/gr_ctxprog.[ch]` byte for byte, checks the copy's
  sha256 against `nouveau/SOURCE`, and checks that other configurations
  (0x84, 0x94, NV92 with 7 TPs) give different programs.
- **Unit test** `core/tests/test_ctxprog.c`: limits, parameters, branch
  targets inside the program, no unresolved labels, sorted unique pairs,
  and a few words derived by hand from the generator source.
- **Other chipsets** (harness, unit masks from envytools `gpu.rst` maxima):

| chipset | 0x1540 | program words | context bytes | non-zero words | mask that matters | RAM type matters |
| --- | --- | --- | --- | --- | --- | --- |
| 0x50 G80 | 0x033f00ff | 260 | 0x57400 | 2664 | 0x03ff03ff | no |
| 0x84 G84 | 0x03030003 | 137 | 0x5c600 | 941 | 0x03ff03ff | no |
| 0x86 G86 | 0x03030001 | 118 | 0x5c500 | 726 | 0x03ff03ff | no |
| **0x92 G92** | **0x030f00ff** | **259** | **0x66700** | **2463** | **0x03ff03ff** | **no** |
| 0x92, 7 TPs | 0x030f007f | 240 | 0x66600 | 2232 | | |
| 0x92, 3 partitions | 0x030700ff | 255 | 0x66700 | 2399 | | |
| 0x94 G94 | 0x030f000f | 183 | 0x66100 | 1519 | 0x03ff03ff | no |
| 0x96 G96 | 0x03030003 | 137 | 0x65e00 | 939 | 0x03ff03ff | no |
| 0x98 G98 | 0x01010001 | 112 | 0x5c000 | 639 | 0x03ff03ff | no |
| 0xa0 G200 | 0x07ff03ff | 350 | 0x60200 | 3667 | 0x0fff03ff | yes |

  The chipset matters on its own too: 0x94 with the G92 mask differs from
  0x92 (e.g. word 0x22 `li $ra 0xcb` vs `0xcc`: the length of the 0x405400
  block built by `nv50_gr_construct_mmio_ddata`, which has `chipset >= 0x94`
  extras).

## Verified on the card

Each check was planned before the card was available and done on it on
2026-11-01:

1. **PMC_BOOT_0**: chipset field 0x92 for the G92b (`092a80a2`; nouveau
   has a single `nv92_chipset` entry for 0x92). `docs/hw/card.md`.
2. **0x1540** reads `f30f00ff`: `(live ^ 0x030f00ff) & 0x03ff03ff == 0`
   (`nvapeek` under nouveau, `nv50tool info` over VFIO). A card that
   differs needs a regeneration with its live value (`UNITS=` in
   `extract-ctxprog.sh`), never a hand edit.
3. **nouveau uploads exactly `nv92_ctxprog[]`**: in a complete mmiotrace
   (`ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz`) nouveau writes
   0x400324 = 0, then 259 words to 0x400328, identical in order and value
   to `build/ctxprog/harness --writes` (BAR0 offset and value). It does so
   when kmscube first uses PGRAPH, not at bind. Since the generator is
   deterministic in (chipset, 0x1540, RAM type), 1 and 2 already implied
   it.
4. **Context size**: nouveau has no direct readout of `gr->size`;
   channels created by the core with a 0x66700-byte context switch PGRAPH
   contexts for 2 minutes on 4 channels and survive 1138 re-creates in
   the 1 h stress run (`docs/hw/bringup.md` "Stress results").

Another way to read the code RAM back, untested: 0x400328 is write-only;
per envytools `envydis/ctx.c`, with the ctxprog stopped, write the PC
(0x400310) and poke 0x400304 with bits 0 and 1 set ("reload the opcode
register from current PC, but nothing else happens"); 0x400308 then holds
the instruction. Only with PGRAPH idle and no channel switch pending.

## Corrections to the provisional header

The hand-written `core/hw/nv50_regs.h` that preceded the generated one
had two ctxprog registers wrong; the generated header has them right
(`docs/hw/registers.md` "Corrections to the provisional hand-written
header"):

- `NV_PGRAPH_CTXPROG_IDX 0x400320` and `NV_PGRAPH_CTXPROG_DATA 0x400324`:
  nouveau `nv50_grctx_init()` writes the index to **0x400324** and the
  data to **0x400328**; envydis `ctx.c` agrees and names 0x400320 the CMD
  register.
- `NV_PGRAPH_CTXCTL_CUR 0x400784` as "current context": envydis describes
  0x400784 as the channel used for ctxprog memory accesses, and nouveau
  `nv50_gr_intr` reads the current channel from **0x40032c**
  (`& 0x0fffffff`).
- The code RAM is not readable back "from 0x400324", as an early
  `extract-ctxprog.sh` stub said (see above).
