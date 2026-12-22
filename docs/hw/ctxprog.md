# PGRAPH context program (ctxprog) and default context (ctxvals)

Here you find the PGRAPH context-switch microcode and the default
context image the core uploads: how the core generates them with its
port of nouveau's generator, which hardware inputs the generator reads,
what it makes for the GTS 250 and the GeForce 8800 GT, which unit masks
are confirmed and what the core refuses, the upload and per-channel
sequences, and how the port is checked against nouveau's own generator.
You need it when you touch `core/gr.c` or `core/grctx*`, the harness in
`tools/gen/ctxprog/`, or port the driver to another Tesla chip. The
bring-up around it is in `bringup.md`.

The core runs nouveau's generator on the live chipset and 0x1540 before
its first write to the card, as nouveau runs it at init. On the GTS 250
the program is the one nouveau uploads to that card: a mmiotrace shows
nouveau writing exactly these 259 words (2026-11-01, "Verified on the
card"). The 8800 GT reads `f30f007f` and gets the program for that mask.

In this document: [What it is](#what-it-is),
[The generator in the core](#the-generator-in-the-core),
[How the harness reproduces nouveau](#how-the-harness-reproduces-nouveau),
[Hardware inputs](#hardware-inputs),
[The two G92 programs](#the-two-g92-programs),
[Result for the GTS 250 parameters](#result-for-the-gts-250-parameters),
[Upload sequence](#upload-sequence),
[Cross-checks](#cross-checks-done-offline),
[Verified on the card](#verified-on-the-card),
[Corrections to the provisional header](#corrections-to-the-provisional-header).

## What it is

On NV50-family GPUs, PGRAPH switches contexts itself by running a small
microcode program, the *ctxprog*, from a 512-instruction code RAM. The driver
must upload it, and must give every channel a context object in instance
memory initialised with default values (*ctxvals*). Without them only one
channel works and 3D locks up (comment at the top of nouveau's `ctxnv50.c`).

nouveau ships no binary for this. It generates both at runtime in
`nvkm/engine/gr/ctxnv50.c`, with the `cp_*` helpers in `ctxnv40.h`. The
core carries a port of that generator and runs it the same way. A host
harness runs nouveau's own copy offline, and its output is the test data
the port is held to:

| File | What |
| --- | --- |
| `core/grctx_nv50.c`, `core/grctx_nv40.h` | the port of `ctxnv50.c` and `ctxnv40.h`, in the driver |
| `core/grctx.c`, `core/grctx.h` | ours: the interface, the image's non-zero words, the confirmed masks, what the core refuses |
| `core/tests/ctxprog/gr_ctxprog_nv92_tpc8.[ch]`, `gr_ctxprog_nv92_tpc7.[ch]` | nouveau's programs and default contexts for the two confirmed masks, made by the harness: `nv92_tpc8_ctxprog[]`, `nv92_tpc8_ctxvals[]`, sizes, generation parameters, `nv92_tpc8_ctxprog_units_ok()`, and the same named `nv92_tpc7_*`. Test data only |
| `core/tests/ctxprog/gr_ctxprog.h` | made by the harness, what both share: `struct nv50_ctxval`, the registers, the code RAM's size |
| `core/tests/ctxprog/digests.txt` | the golden digests of nouveau's generator over every chipset it knows |
| `tools/gen/ctxprog/nouveau/ctxnv50.c`, `ctxnv40.h` | verbatim copies, and `nouveau/SOURCE` has the commit (torvalds/linux 5b0764a53235) and sha256 |
| `tools/gen/ctxprog/shim/` | the minimal kernel/nvkm stand-ins the generator needs |
| `tools/gen/ctxprog/harness.c` | runs nouveau's generator, logs every hardware access, emits the C files and the digests |
| `tools/gen/ctxprog/crosscheck.c` | the port against nouveau's `ctxnv50.c` from `ref/linux` in one process (`make ctxprog-check`) |
| `tools/gen/extract-ctxprog.sh` | holds the parameter sets and the digests' inputs, builds the harness, regenerates (`make gen-ctxprog`), `--check` (in `make test`), `--digests`, `--disasm` |
| `docs/hw/ctxprog-nv92-tpc8.txt`, `docs/hw/ctxprog-nv92-tpc7.txt` | envydis listings of the two programs, for review |

`make gen-ctxprog` (also a prerequisite of `make gen`) needs only a C
compiler (the Makefile's `$(CC)`, passed as `HOSTCC`) and `sha256sum`,
never `ref/`. It also rewrites the listing when envydis is available
(`ref/envytools/build/envydis/envydis`, or `ENVYDIS=`). Without envydis it
says whether the committed listing still matches and, if not, exactly what
to run. `make test` stays strict about the listing. The upstream repository
and commit are recorded only in `tools/gen/ctxprog/nouveau/SOURCE`. The
script passes them to the harness build. When `ref/linux` exists and its
copy of the generator differs, the script prints a non-fatal drift note
(also under `make test`).

## The generator in the core

`core/grctx_nv50.c` is nouveau's `ctxnv50.c` ported whole: every
chipset branch, with nouveau's function names, order and comments.
`core/grctx_nv40.h` is its `ctxnv40.h`. A diff against the pinned files
shows only the changes their heads list: the hardware inputs are
parameters, the products go into the caller's buffers, and nouveau's
`BUG_ON` and a value outside the image are errors the caller sees. It
touches no hardware and compiles with GCC and Open Watcom. Its
interface is `core/grctx.h`:

| Call | nouveau's | Product |
| --- | --- | --- |
| `nv50_grctx_init(dev, ucode, max, &len, &size)` | `nv50_grctx_init` from `nv50_gr_init`, the upload left out | the program in `ucode`, its length and the context size in bytes. `NV50_GRCTX_ERR_PROG` when it needs more than `max` words |
| `nv50_grctx_fill(dev, image, size)` | `nv50_grctx_fill` into each channel's zeroed context | the default values in the zeroed `image` of `size` bytes. `NV50_GRCTX_ERR_VALS` for a value outside it |

`struct nv50_grctx_dev` holds the three inputs of
[Hardware inputs](#hardware-inputs): the chipset, 0x1540 as the card
reads it, and the RAM type in nouveau's order. `core/grctx.c`, ours,
lists an image's non-zero words in ascending offset
(`nv50_grctx_vals`), the 14 chipsets `ctxnv50.c` knows, the bits of
0x1540 the generator reads (`0x03ff03ff` below 0xa0, `0x0fff03ff` from
0xa0 on), the confirmed masks and what the core refuses
(`nv50_grctx_refuse`).

`core/gr.c` runs it in `card_check`, which `nv50_core_check` calls at
the top of `nv50_core_init`, before the first write and outside the
core lock (cli in the VxD):

1. Read 0x1540, then the chipset gate: 0x92 only. `nv50_core_open`
   refused any other chipset before its first write already, so this
   check matters for `nv50_core_open_any` (`nv50tool --force`, the
   card-information tools).
2. `nv50_grctx_init` into a 2 KiB buffer: the program and the context
   size. The RAM type is not read: the generator reads it only from
   0xa0 on, past the gate.
3. The refusals of [What the core refuses](#what-the-core-refuses).
4. `nv50_grctx_fill` into a temporary image of the context's size,
   about 410 KiB, then its non-zero words into a list of
   `{ offset, value }` pairs (17856 bytes on the 8800 GT, 19704 on the
   GTS 250), and the image is freed.
5. One log line with 0x1540, the mask, the words, the context size and
   whether the mask is confirmed, for example
   `gr: 0x1540 f30f007f (mask 030f007f): context program generated, 240
   words, context 66600 bytes; the mask is confirmed on the GeForce
   8800 GT` (the size in hex, as the upload's line has it). A mask not
   confirmed logs it as a warning.

The program and the pairs stay in `c->ctxgen` until `nv50_core_close`.
A later check that reads the same mask in the generator's bits takes
them: `nv50_gr_init` checks again and uploads the program, and
`grctx_new` writes the pairs into each zeroed channel context.

The image is made once and not per channel as nouveau does, so that a
channel's context gets the writes it got from the committed table: the
non-zero words in ascending offset, no generator run under the core
lock, the same register sequence. The golden traces stay byte for byte.
A kept image would cost 410 KiB of the VxD's heap, the pairs cost 20 KB.

### Confirmed masks

A mask is confirmed when the driver ran the program generated for it
on a card that reads it. `nv50_grctx_confirmed` compares the
generator's bits. A new mask joins `confirmed[]` in `core/grctx.c` after
its run on a card, with its reference program
([The two G92 programs](#the-two-g92-programs)):

| Mask (generator's bits) | Read on | Program | Context | Non-zero words |
| --- | --- | --- | --- | --- |
| `0x030f00ff`: TPCs 0-7, 4 partitions, 2 MPs | GeForce GTS 250 (cards A and B, `f30f00ff`). The generated program ran on card A in the test PC: the driver's log, `d3dtest`, `d3d8test` and `gltest` with 0 failures, 2026-12-15 | 259 words | 0x66700 bytes | 2463 |
| `0x030f007f`: TPCs 0-6 | GeForce 8800 GT (`f30f007f`, `nv50tool peek 1540`, 2026-12-12). The generated program ran in the reference VM, 2026-12-14. GeForce 9800 GT (`f30f007f`, NV50INFO, 2026-12-22), the program ran on the test PC | 240 words | 0x66600 bytes | 2232 |

### What the core refuses

The card check refuses, and nothing is written to the card:

- a chipset other than 0x92 (the gate);
- a mask without a TPC (0x1540 bits 9:0) or without a memory partition
  (bits 23:16);
- a generator failure: a program over the code RAM's 512 words, or a
  default value outside the context;
- an empty program, a default context without a value, a context size
  outside 0x10000 to 0x100000 bytes or not in 256-byte steps.

The log names the reason, `nv50_core_init` returns `NV50_ERR_HW`, and
`nv50tool --force` goes on up to PGRAPH, whose init refuses again. A
mask that is not confirmed runs. Every input of the sweep lies inside
the bounds: programs of 91 to 382 words, contexts of 0x42700 to 0x66b00
bytes ([Cross-checks](#cross-checks-done-offline)).

## How the harness reproduces nouveau

nouveau calls the generator twice (citations: `gr/nv50.c`, `gr/ctxnv50.c`):

1. `nv50_gr_init()` → `nv50_grctx_init(device, &gr->size)`, PROG mode: builds
   the program into a 512-word buffer (`.ctxprog_max = 512`, and `cp_out()`
   hits `BUG_ON` beyond that) and uploads it with `nvkm_wr32()`. Returns the
   context size `ctxvals_pos * 4`.
2. `nv50_gr_chan_bind()` → `nvkm_gpuobj_new(device, gr->size, align, true, …)`
   (zero-filled) then `nv50_grctx_fill()`, VALS mode: writes the defaults with
   `nvkm_wo32()`.

The harness calls the same two functions of its verbatim copy against
a fake device. The program is taken from the **captured `nvkm_wr32()`
sequence**, so it is what nouveau puts on the bus. The image is a zero-filled buffer of exactly the
returned size. Any `nvkm_wo32()` outside it, any other register write during
fill, a leaked allocation or a read of any register other than 0x1540 aborts
the run.

## Hardware inputs

Every input the generator consumes (found by reading all of `ctxnv50.c` and
`ctxnv40.h`, and the harness enforces it by refusing unmodelled reads):

| Input | Where read | Value used | Effect for chipset 0x92 |
| --- | --- | --- | --- |
| `device->chipset` | ~218 comparisons | `0x92` | everything |
| `nvkm_rd32(0x1540)` | `nv50_gr_construct_mmio`, `_xfer1`, `_xfer2` (3 reads per mode, 6 total) | `0x030f00ff` (the card reads `f30f00ff`: the same in the mask) | bits `0x03ff03ff` change the output |
| `device->fb->ram->type` | `nv50_gr_construct_mmio`, 0x407d08 default, only in the `chipset >= 0xa0` branch | `gddr3` (placeholder) | none: output identical for all 14 RAM types (harness checks, and for 0xa0 it does flag a difference, so the probe works) |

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
  `0x408000 + (i << 12)`), `xfer1` strands 4–7 use bits 0–7 in pairs, and
  `xfer2` uses bits 0–7. nouveau's `gr/nv50.c` (`nv50_gr_init`,
  `nv50_gr_tp_trap`) also treats bits 0–15 as TPs.
- "ROP group" *i* present = bit 16+*i*. `construct_mmio` loops `i < 8`
  (0x407000 + (i << 8)), and `xfer1` strand 3 loops only `i < 6` below 0xa0
  (a nouveau quirk: bits 22–23 would add MMIO state but no strand-3 state.
  It is irrelevant for G92, which uses bits 16–19.) rnndb calls these
  memory partitions.
- MP *j* of every TP present = bit 24+*j*, `j < 2` below 0xa0
  (`construct_mmio`, `0x408200 + (j << 7)` per TP. The trap handler
  `nv50_gr_mp_trap` reads it the same way, looping `i < 4`.)

envytools `docs/hw/gpu.rst` lists G92 as **8 TPCs, 2 MPs/TPC, 4 PARTs**
(maximal numbers). A full G92 (128 shaders = 8 × 2 × 8) therefore reads, in
the bits the generator uses:

    TPC 0x00ff | PART 0x0f << 16 | MP 0x3 << 24  =  0x030f00ff

The card reads `f30f00ff` (`nvapeek`, 2026-11-01): the same in the
generator's bits, plus bits 28-31 (UNK28, UNK29, VDEC, UNK31) outside the
mask, which do not affect the generator. The "16 ROPs" of the retail spec
do not appear directly: the generator only sees the 4 partitions.

`nv92_tpc8_ctxprog_units_ok(live)` compares only the `0x03ff03ff` bits. A
cut-down G92 gives a different program, which the core generates for
its own mask: the 8800 GT's is the second confirmed one (next section).

## The two G92 programs

| Mask (generator's bits) | Read on | Reference files | Program | Context | Non-zero words |
| --- | --- | --- | --- | --- | --- |
| `0x030f00ff`: TPCs 0-7, 4 partitions, 2 MPs | GeForce GTS 250 | `gr_ctxprog_nv92_tpc8.[ch]` | 259 words | 0x66700 bytes | 2463 |
| `0x030f007f`: TPCs 0-6 | GeForce 8800 GT | `gr_ctxprog_nv92_tpc7.[ch]` | 240 words | 0x66600 bytes | 2232 |

A reference program is named by its chipset and by what sets its mask
apart on that chipset, which on NV92 is the TPC count: `nv92_tpc8`,
`nv92_tpc7`. The board is not in the name, because the program follows
the mask and not the board: G92b is a shrink of G92 with the same
units, and the boards of both chips differ only in the TPC field.

- The 8800 GT's program differs from the GTS 250's where TPC 7's state
  is: the 19 instructions that set TPC 7's register defaults (its MMIO
  block at 0x40f000) are left out, and the xfer areas move by one TPC's
  share (area 1 at word 0x4c0 instead of 0x500, area 2 at 0x17380
  instead of 0x173c0). The two listings show it side by side.
- The rest of `nv50_gr_init`'s register sequence follows the live
  0x1540 already: the 8800 GT gets no trap enables for TPC 7.
- When a new mask is confirmed on a card, its reference program joins
  too: a name in `PROGRAMS` and a case in `program_set`
  (`tools/gen/extract-ctxprog.sh`), `make gen-ctxprog`, and its
  `check_reference` call in `core/tests/test_ctxprog.c`.

## Result for the GTS 250 parameters

| | |
| --- | --- |
| chipset | 0x92 |
| program | 259 words of 512 (1036 bytes), last word `CP_END` 0x0060000c |
| context size | 0x66700 bytes (419584, 104896 words) |
| non-zero context words | 2463 (in 978 runs of 2.5 words on average) |
| kept form | sorted `{ byte offset, value }` pairs, 19.7 KB. Runs+data would be 21.5 KB, the full image 410 KB |

Context image layout (from the listing): words 0x00–0x3f header (word 1 is
0x400828), MMIO state from word 0x40, xfer area 1 ("main") at word 0x500
(0x2dd2 × 8 words), xfer area 2 ("mp") at word 0x173c0 (0x43e × 8 words),
then 0x400 words of padding (`ctxvals_pos += 0x400`, "no idea why you
need it").

## Upload sequence

From `gr/nv50.c nv50_gr_init()` and `gr/ctxnv50.c nv50_grctx_init()`. Order
matters, do not tidy:

1. `0x40008c = 0x00000004`. Trap enables `0x400804, 0x406800, 0x400c04,
   0x401800, 0x405018, 0x402000 = 0xc0000000`. Per present TP *i* (bits of
   0x1540, `i < 16`) `0x408900/0x408e08/0x408314 + (i << 12) = 0xc0000000`.
2. `0x400108, 0x400138, 0x400100, 0x40013c = 0xffffffff`, then
   `0x400500 = 0x00010001`.
3. **ctxprog upload**: `0x400324 = 0` (code upload index), then
   `0x400328 =` the program's word *i* for i = 0 … 258 on the GTS 250
   (data, index auto-increments). The harness verified these are the
   only writes the generator makes. nouveau's generator reads 0x1540
   three times while it builds the program: the core repeats the reads
   before the upload, so a trace lines up with nouveau's.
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
   `nvkm_memory_new(device, NVKM_MEM_TARGET_INST, size, abs(0), zero, …)`.
   The gpuobj's `addr`/`size` are `nvkm_memory_addr()`/`nvkm_memory_size()`.
4. `subdev/instmem/nv50.c nv50_instobj_new`: `page = max(order_base_2(0), 12)`
   = 12 (`order_base_2(0)` is 0 per `include/linux/log2.h`, which is not in the
   sparse ref clone, and the `max` makes it at least 12 either way), then
   `nvkm_ram_get(device, 0, 1, 12, size, contig = true, back = true)`.
   `subdev/fb/ram.c` allocates `ALIGN(size, 1 << 12)` as one contiguous,
   4 KiB-aligned VRAM block with `nvkm_mm_tail` (from the top of the VRAM
   heap). `nvkm_vram_size()` returns the rounded size:
   **`NV92_TPC8_CTXVALS_ALLOC_SIZE` = ALIGN(0x66700, 0x1000) = 0x67000 bytes.**
5. `subdev/instmem/base.c nvkm_instobj_new`: `nv50_instmem` has `.zero =
   false`, so the base code zeroes the *requested* `size` (0x66700 bytes).
   The last 0x900 bytes of the block are not written.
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
   `upper_32_bits(start)`. That is what both `g84.c` and `fifo/nv50.c` write.
   The core writes it the same way and the card accepts it (4 channels
   switching PGRAPH contexts for 2 minutes, 1138 re-creates in an hour,
   2026-11-01, `docs/hw/bringup.md` simgpu finding 1). Not compared with a
   dump of nouveau's own engine block.

The core does the same: it allocates the context's size rounded up to
4 KiB, 4 KiB-aligned and contiguous, in instance memory (rule 6: like
nouveau's VRAM heap, the carve-out excludes the VBIOS-owned tail). It
zeroes at least the context's size, reads 0x1540 three times as
`nv50_grctx_fill` does, writes each non-zero word of the generated
image at its offset, then fills the engine block as above.

Register roles per envytools `envydis/ctx.c` (header comment, G80): 0x400320
is the ctxctl CMD register, 0x400324 the code upload index, 0x400328 the code
upload data (write-only, auto-increment), 0x40032c/0x400330 current/next
channel, 0x400784 the channel used for context memory access.

## Cross-checks done (offline)

- **Disassembly**: `envydis -n -m ctx -V g80 -w` (envytools f102b82, `ctx`
  machine, `g80` = G80:G200 variant) decodes all 259 words. The only `???`
  are four flag bits envydis has no name for (0x01, 0x0b, 0x0e, 0x20 =
  nouveau `UNK01`, `UNK0B`, `XFER_SWITCH`, `UNK20`), never an opcode. Listing:
  `docs/hw/ctxprog-nv92-tpc8.txt`. The `--check` option verifies it lists the
  committed words.
- **Regeneration**: `make test` rebuilds the harness from the in-repo copy
  and compares `core/tests/ctxprog/`'s `gr_ctxprog.h`, every set's
  `gr_ctxprog_nv92_*.[ch]` and `digests.txt` byte for byte, checks the
  copy's sha256 against `nouveau/SOURCE`, and checks that other
  configurations (0x84, 0x94, NV92 with 3 partitions) and the other sets
  give different programs.
- **Unit test** `core/tests/test_ctxprog.c`: limits, branch targets
  inside the program, no unresolved labels, the errors of a program over
  its bound and an image too small, the refusals, the confirmed masks,
  and a few words derived by hand from the generator source.
  `core/tests/test_fifo.c` brings the fake card up with the GTS 250's
  and the 8800 GT's BOOT0 and 0x1540: the upload equal to the reference
  program, no TPC 7 traps on the 8800 GT, a channel's context equal to
  the reference image, the products generated once, and the refusals
  with nothing written. A G92 mask no card of ours has (`0307007f`) runs
  with the mask not confirmed.
- **Golden traces**: `core/tests/traces/nv92-tpc7/` records the bring-up
  with the 8800 GT's BOOT0 and 0x1540 (`make gen-traces`, checked by
  `make test`). Its upload, 0x400324 = 0 and 240 words to 0x400328, is
  word for word the harness's `--writes` for `0x030f007f`, and its 2232
  context writes are the harness's `--vals` (2026-12-12). The core's
  generator leaves both trace sets byte for byte as they were.
- **The core's generator** (`core/tests/test_ctxprog.c`, `make test`):
  for `0x030f00ff` and `0x030f007f` the program, the context size and
  the whole default image equal the reference programs byte for byte,
  and `nv50_grctx_vals` lists exactly their pairs. The golden digests
  `core/tests/ctxprog/digests.txt` (`extract-ctxprog.sh --digests`):
  71 inputs over the 14 chipsets, each chipset's full mask and one TPC,
  one partition and one MP less, the G92 boards' masks, from 0xa0 on
  with GDDR3 and GDDR5. Each line has the word count, the size, the
  non-zero words and the SHA-256 of program and image, and the core's
  generator matches every one. `make watcom-check` builds the same test
  with wcc386, the core's files with the VxD's optimisation, and runs
  it: it prints the digests of the GCC build.
- **The sweep** (`make ctxprog-check`, also in `make gen-check`, needs
  `ref/linux`): `tools/gen/ctxprog/crosscheck.c` runs the core's
  generator and nouveau's `ctxnv50.c` from `ref/linux` in one process.
  Per chipset it measures the bits of 0x1540 and the RAM types that
  change nouveau's output, by flipping each from the chip's full mask
  and from that mask with a TPC, a partition and an MP less: the bits
  are `nv50_grctx_units_mask`'s for all 14 chipsets, and from 0xa0 on
  GDDR5 changes the output, no other type. Then on 0x92 every value of
  those 20 bits (1048576 masks) and 20000 random 32-bit values. On
  every other chipset every TPC pattern of bits 9:0 with 11 partition
  patterns (`0x01`, `0x03` ... `0xff`, `0x55`, `0xaa`, `0x0e`) and every
  MP pattern, from 0xa0 on with GDDR3 and GDDR5, and 20000 random
  values per RAM type. 4262048 inputs: the program, the size and the
  whole image equal in every one, none refused (programs 91-382 words,
  contexts 0x42700-0x66b00 bytes), 287 s (2026-12-14). Built with
  `-fsanitize=address,undefined`, `test_ctxprog`, `test_fifo`,
  `test_trace`, the simgpu bring-up and the quick sweep (282128 inputs)
  run clean.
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

1. **PMC_BOOT_0**: chipset field 0x92 for the G92b (`092a80a2`, and nouveau
   has a single `nv92_chipset` entry for 0x92). `docs/hw/gts250.md`.
2. **0x1540** reads `f30f00ff`: `(live ^ 0x030f00ff) & 0x03ff03ff == 0`
   (`nvapeek` under nouveau, `nv50tool info` over VFIO). A card that
   differs needs a program generated for its live value (a parameter
   set in `extract-ctxprog.sh`), never a hand edit.
3. **nouveau uploads exactly `nv92_tpc8_ctxprog[]`**: in a complete mmiotrace
   (`ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz`) nouveau writes
   0x400324 = 0, then 259 words to 0x400328, identical in order and value
   to `build/ctxprog/harness --writes` (BAR0 offset and value). It does so
   when kmscube first uses PGRAPH, not at bind. Since the generator is
   deterministic in (chipset, 0x1540, RAM type), 1 and 2 already implied
   it.
4. **Context size**: nouveau has no direct readout of `gr->size`.
   Channels created by the core with a 0x66700-byte context switch PGRAPH
   contexts for 2 minutes on 4 channels and survive 1138 re-creates in
   the 1 h stress run (`docs/hw/bringup.md` "Stress results").

On the GeForce 8800 GT (2026-12-12, over VFIO): BOOT0 `092880a2`, chipset
0x92. 0x1540 reads `f30f007f`. `nv50tool init` logs "gr: ctxprog 240
words uploaded, context 66600 bytes", and `make hw-test` passes on the
card with it: every channel of the shader, OpenGL and multisampling
suites runs on that context image. nouveau's own upload on this card is
not traced (an mmiotrace needs root). It is the same generator on the
same inputs, which the golden trace's comparison with the harness covers
("Cross-checks done").

The core's generator on the 8800 GT (2026-12-14): `make hw-test` passes
in 4 min 26 s, each `nv50tool` start logging the generated program,
240 words and context 66600 bytes on a confirmed mask. In the VM the
VxD logs `gr: 0x1540 f30f007f (mask 030f007f): context program
generated, 240 words, context 66600 bytes; the mask is confirmed on the
GeForce 8800 GT` and no `[E]` line, and `d3dtest` (320 lines),
`d3d8test` (356 lines) and `gltest` (7502 checks) end with 0 failures
and no FAULT line.

Another way to read the code RAM back, untested: 0x400328 is write-only.
Per envytools `envydis/ctx.c`, with the ctxprog stopped, write the PC
(0x400310) and poke 0x400304 with bits 0 and 1 set ("reload the opcode
register from current PC, but nothing else happens"). Then 0x400308 holds
the instruction. Only with PGRAPH idle and no channel switch pending.

## Corrections to the provisional header

The hand-written `core/hw/nv50_regs.h` that preceded the generated one
had two ctxprog registers wrong. The generated header has them right
(`docs/hw/registers.md` "Corrections to the provisional hand-written
header"):

- `NV_PGRAPH_CTXPROG_IDX 0x400320` and `NV_PGRAPH_CTXPROG_DATA 0x400324`:
  nouveau `nv50_grctx_init()` writes the index to **0x400324** and the
  data to **0x400328**. In envydis, `ctx.c` agrees and names 0x400320 the
  CMD register.
- `NV_PGRAPH_CTXCTL_CUR 0x400784` as "current context": envydis describes
  0x400784 as the channel used for ctxprog memory accesses, and nouveau
  `nv50_gr_intr` reads the current channel from **0x40032c**
  (`& 0x0fffffff`).
- The code RAM is not readable back "from 0x400324", as an early
  `extract-ctxprog.sh` stub said (see above).
