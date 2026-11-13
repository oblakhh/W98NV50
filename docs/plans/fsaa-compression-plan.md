# FSAA step C: colour/Z compression for the multisampled surfaces

Status 2026-11-10, per step (card results: docs/hw/STATUS.md 2026-11-10):
- C0 done on the card: boot clocks 399.6/810.0/399.6 MHz, bus peak 25.57
  GB/s; 2D fill block-linear 23.3 GB/s; 3D quads uncompressed 1x 5835,
  2x 2890, 4x 1430, 8x 702 Mpixel/s (22.5-23.3 GB/s each: bus-bound).
- C1 done (core/comptag.c, PTE bits, `NV50_BO_FLAG_COMPRESS`, no API
  bump); the pool is 4032 cells = 252 MiB of compressible VRAM.
- C2 passed on the card: `comp render|write2d|exhaust|stale`, 0 checks
  failed each (compressed 4x/8x byte-identical to uncompressed through
  2D, M2MF and the resolve; blocks stored compressed; COMP_ENABLE gates
  it; exhaustion falls back and recovers; stale cells harmless after a
  full write). In `make hw-test`.
- C3 passed (`shader-gpu bw`, compressed rows): 4x kind 78 5052 Mpixel/s
  (3.5x the uncompressed 1430; blended 2180 vs 639), 8x kind 79 3503 (5x
  702; blended 1704 vs 325); 1x/2x on kind 78: no change (5901 / 2896).
  Far above the 1.5x go threshold.
- C4 passed on the card (`shader-gpu comp zeta`, `bw z`): Z32 0x42/0x43
  SINGLE and DOUBLE, Z32_S8_X24 0x62/0x63 SINGLE byte-identical (colour,
  resolve, Z, stencil), stored compressed, ZETA_COMP_ENABLE gates it;
  Z32_S8_X24 DOUBLE traps ZETA_STORAGE_TYPE_MISMATCH. Depth quads at 4x
  1.9-3.2x (Z32 write 556 -> 1222, reject 1250 -> 4047 Mpixel/s), 8x
  2.25-3.7x; DOUBLE no faster than SINGLE. The table gives the 4x/8x Z
  kinds SINGLE; the HAL's 4x/8x Z companions request COMPRESS (written,
  not yet in the VM). In `make hw-test` (`comp zeta single`).
- C5 written and in the VM: the 4x/8x 32-bpp colour shadows are
  allocated compressed (`kind 78 compressed` in the HAL log), retried
  uncompressed before a level drop; the first use uploads the whole
  surface, no separate fill. `d3d8test fsaa` and `d3dtest fsaa` 0
  failures.

Follows docs/plans/fsaa-plan.md
(T10 done: forced 2x/4x/8x correct, 3DMark2001 SE 9259 at 4x against
~23000 at 1x). Read-only research on ref/ and the code; every claim
below carries its evidence, anything without is marked **unverified**.

## 0. Is compression the cause? Partly; the memory clock is the other half

- The fill test is memory-bound today, at 1x as much as at 4x: 2969 MT/s x
  8 B (read + write of a 32-bit pixel) = 23.7 GB/s, and 742.5 MT/s x 4
  samples x 8 B = 23.7 GB/s. The card's memory runs at the VBIOS boot
  clock, 399.6 MHz on a 256-bit GDDR3 bus = 25.6 GB/s (STATUS.md
  2026-11-09 "the clocks"); the 3D level is 1150 MHz (70 GB/s). So
  both numbers sit at the bus limit of the boot clock.
- Compression does not move that limit; it cuts the bytes a block costs
  when the block's contents are regular (g80-vram.rst:38-48: "a memory
  block stored in a more efficient manner, eg. using 2 sectors instead of
  the normal 8 ... only meant to save memory bandwidth, not capacity").
  For a multisampled surface that is exactly the interior pixel whose N
  samples are equal; at 4x a fully covered quad then costs about what 1x
  costs. Edges, and every 1x pixel of a textured scene, do not compress.
  Expected: the fill tests return to near their 1x values at 4x, the game
  scenes gain less (Lobby/Nature draw many edges and small triangles).
- Reclocking the memory to the 3D level is a bigger lever (2.75x at every
  level) and is the owner's separate decision (STATUS.md 2026-11-09);
  nouveau does not reclock a G92 (`g84_clk_new` from 0x94). Not in this
  plan; C0 below measures the bus so the two levers are not confused.

## 1. How G80 compression works (evidence)

**Tag RAM.** A hidden memory in the memory controller, addressed in
"cells" of 0x200 tag bits (g80-vm.rst:40-41, 61-65). It is not VRAM:
compressed blocks still own all their sectors (g80-vram.rst:43-46), so
rule 6 (the VBIOS's first 256 KB and last 1 MB) is untouched by tags.
Size: `NV_PFB_COMP_MAX_TAG` (0x100320, rnndb g80_pfb.xml:200,
core/hw/nv50_regs.h:1203) holds the highest cell index; nouveau reads
`tags = rd32(0x100320) + 1` and never writes it (fb/nv20.c:81-85
`nv20_fb_tags`, used by G92's `g84_fb` fb/g84.c:28-32, device/base.c:949),
then makes a plain allocator of that many cells (fb/base.c:125-134
`nvkm_mm_init(&fb->tags.mm, 0, 0, tags, 1)`). Our dumps show
`100320 00000fbf` both after our init and under nouveau
(ref/dumps/2026-11-01-after-3d.txt, 2026-11-10-nouveau-fan.txt): **4032
cells**, set by the hardware/VBIOS, nothing for the driver to set up.
No tag clear exists for nv50 in nouveau: `nvkm_memory_tags_get` takes a
`clr` callback and nv50 passes NULL (mmu/vmmnv50.c:300-301; gf100 passes
the LTC clear, vmmgf100.c:290-300). A cell's bits are written by the ROP
with every block it writes (g80-vm.rst:56-59 "mark the tile as compressed
in the hidden tag memory"), so stale bits last until the first full
write (section 2).

**Assignment, per PTE.** `G80_PTE` (rnndb g80_vm.xml:236-256,
core/hw/nv50_defs.h:295-300): bits 40-46 `STORAGE_TYPE` (the kind), bits
47-48 `COMPRESSION` (0 NONE, 1 SINGLE, 2 DOUBLE; 3 USEVM only in DMA
objects), bits 49-60 `TAG` (12 bits = the 4032 cells). SINGLE uses 1
cell per 64 KiB page, DOUBLE 2 (g80-vm.rst:63-65, g80-surface.rst
975-980). nouveau: `tags = (size >> 16) * comp` cells per BO
(vmmnv50.c:293), the first PTE gets `tags->mn->offset + (offset >> 16)`
at bit 49 and `comp` at bit 47 (vmmnv50.c:307-313), and every following
64 KiB PTE gets the next cell: `map->ctag = comp << 49`, `map->next |=
ctag` (vmmnv50.c:310-313, 39, 55-56). Compression is allowed only on
64 KiB pages and VRAM: page 16 is `NVKM_VMM_PAGE_xVxC`, page 12
`xVHx` (vmmnv50.c:35-36, vmm.h:132-143), `nv50_vmm_valid` returns
-EINVAL for `aper != 0 || !(page->type & COMP)` (vmmnv50.c:294-297).
Our PTE writer has no comp/tag field (core/mmu.c:104-112 `nv50_vm_pte`,
core/include/nv50core/core.h:113-118 `struct nv50_vm_map`); our BOs of
64 KiB and more already use 64 KiB pages (core/bo.c:91). The channel's
DMA objects are USEVM for both the kind and the compression field
(core/fifo.c:238-243: `3 << 29 | 0x7f << 22`), so the PTE decides.

**Which kinds compress.** envytools g80-surface.rst:1030-1142 (the
only table in ref/; its zeta section is a TODO):

| kind | name | compression | multisample modes |
| --- | --- | --- | --- |
| 0x70 | BLOCKLINEAR (our 1x/2x colour, 16 bpp at every count) | NONE only | any |
| 0x78 | BLOCKLINEAR_32_MS4 (our 4x colour) | NONE, SINGLE | MS1, MS2*, MS4* |
| 0x79 | BLOCKLINEAR_32_MS8 (our 8x colour) | NONE, SINGLE | MS8* |
| 0x7c/0x7d | BLOCKLINEAR_64_MS4/MS8 | NONE, SINGLE | as 0x78/0x79 |
| 0x40-0x43 | Z32_MS1..MS8 (our Z) | not documented | |
| 0x60-0x63 | Z32_S8_X24_MS1..MS8 (our Z with stencil) | not documented | |
| 0x28-0x2b | Z24_S8_MS1..MS8_LSR | DOUBLE in Mesa | bank-swizzled, refused by our heap |

Mesa (nv50_miptree.c:67-158 `nv50_mt_choose_storage_type`): 32-bit colour
at ms 2/3 = 0xf8/0xf9, 64-bit 0xfc/0xfd, 1x and 2x 0x70; Z24S8 family
0x128 + ms; Z32F 0x40 + ms and Z32F_S8 0x60 + ms with **no** compression
bits; `tile_flags &= ~0x180` when the kernel lacks compression
(line 155-156). The bits travel to the kernel as kind = bits 8-14 and
comp = bits 16-17 of `tile_flags` (nouveau_bo.c:256-258); the memtype ->
tile_flags conversion is libdrm's `abi16_bo_init` (not in ref/;
from memory `(memtype & 0x7f) << 8 | (memtype & 0x180) << 9`, i.e. bit 7 =
SINGLE, bit 8 = DOUBLE: **unverified here**, consistent with 0xf8 ->
0x78 SINGLE and 0x128 -> 0x28 DOUBLE and with the envytools table).
So for us: **4x/8x 32-bit colour: kind unchanged (0x78/0x79), PTE
COMPRESSION = SINGLE, one cell per 64 KiB.** 1x/2x colour: envytools lists
0x78 as valid at MS1 and MS2 with SINGLE (the `*` is unexplained); Mesa
never does it; **unverified**, C3 measures it. Z32F / Z32F_S8: no reference
compresses them; **unverified**, C4 tries SINGLE and DOUBLE and stops at
the first fault. The compressed Z the references do use (Z24S8 DOUBLE at
every sample count) needs the typed VRAM heap (docs/history/open-points-2026-11-13.md section 5,
docs/hw/bringup.md:305-317); that is the fallback if C4 fails and Z turns
out to matter.

**The 3D engine's side.** Mesa sets `ZETA_COMP_ENABLE` (0x19cc) and
`RT_COMP_ENABLE(0..7)` (0x19e0 + 4i) to 1 whenever the kernel supports
compression, independent of the bound surface (nv50_screen.c:464-469);
nothing per surface in nv50_state_validate.c. Ours are 0
(pushbuf/g3d.c:35-37 "no compressed kinds"). What they do exactly is
**unverified** (hypothesis: the ROP's compressed write path; with them 0
the ROP writes plain blocks and the tags say so); C2 runs both values.

**1x colour/Z compression for the non-FSAA case.** Exists on paper
(0x78 at MS1); the gain is bounded by how regular 1x blocks are: clears
and flat fills, not textured pixels, so the 1x fill test (23.7 GB/s at the
bus limit, textured) is not expected to move. C3 measures it; C5 enables
it only on a measured win.

## 2. Clearing, CPU access, the 2D engine, free

- **Tags are not cleared by anyone on nv50** (section 1). A freshly
  allocated compressed BO carries the previous owner's tag bits over its
  cells: a read before a full write decodes garbage (no fault expected:
  **unverified**, C2 documents it). Rule: every compressed BO is fully
  written by the GPU through its compressed mapping before it is read:
  the HAL's shadows and Z companions are either cleared by the
  application's first Clear (every game) or filled whole by the linear ->
  shadow upload (hal32/d3d/shadow.c:147-163 replicates every pixel) and
  the Z companion by the first depth clear; C5 adds a 2D fill of the whole
  surface at allocation to make it unconditional (cheap, once).
- **BAR1 / CPU access.** nouveau maps BAR1 with 4 KiB pages
  (mmu/memnv50.c:60 `nvkm_vmm_get(bar, 12, ...)`, vmm.c:1536-1541), and
  4 KiB pages cannot carry compression (vmmnv50.c:294-297): **nouveau nv50
  never CPU-maps a compressed BO**; Mesa never maps a miptree directly
  (staging copies). The memory controller decompresses reads only for
  accesses whose PTE carries the comp mode and tag (g80-vm.rst:56-60); a
  mapping without them (our BAR1 PTEs, core/bar.c:315-327, also 4 KiB)
  sees the raw sectors. So: the core refuses `CPU_MAP` together with
  compression (NV50_ERR_INVAL), the HAL's shadows and Z companions are
  GPU-only already (shadow.c:46-60 sets no CPU_MAP), the application's
  own Z buffer (hal32/surface.c:154-166, CPU_MAP for Lock) stays
  uncompressed, and shader-gpu's read-back of a compressed target goes
  through a 2D copy into a linear BO first (its `bo_kind` reads the
  target through BAR1 today, shader/tests/gpu/gpu3d.c:86-105).
- **The 2D engine and M2MF** read and write through the VM like any
  client; the storage type is "enforced" only by the texture units and
  the ROPs, the rest "have storage type handling done by the common memory
  controller logic" (g80-surface.rst:1013-1017), and decompression is a
  memory-controller step of the address translation (g80-vram.rst:83-87).
  Mesa blits from 0xf8 surfaces with the 2D engine for same-sample-count
  copies (nv50_surface.c:1765 `nv50_blit_eng2d`; its MS resolve moved to
  the 3D path for other reasons, lines 1746-1749). Our resolve is the 2D
  bilinear blit (core/msaa.c `nv50_ms_resolve_blit`): that it reads
  decompressed is the expectation, C2 proves it.
- **Free.** Nothing to flush: the cells return to the pool
  (`nvkm_memory_tags_put` on the memory's destructor), the PTEs are
  zeroed and the VM flushed as today (core/mmu.c:353-367). No eviction or
  migration exists in our driver; nouveau drops `comp` when a BO moves to
  a domain without it (nouveau_mem.c:103-108), nothing for us.

## 3. ZCULL: separate, and not ready

No driver in ref/ programs ZCULL on nv50: Mesa sets `ZCULL_REGION` to
0x3f = none (nv50_screen.c:497-498; ours pushbuf/g3d.c:46), the kernel
writes the "zcull magic" 0x402ca8 = 0x800 and zeroes the eight region
registers 0x402c20 + i*0x10 (gr/nv50.c:730-760; ours core/gr.c:160-166,
docs/hw/ctxprog.md:138). The methods `ZCULL_VALIDATE/INVALIDATE/UNK0DBC/
UNK0DD8` are named but unexplained (core/hw/nv50_3d.h:532-551,
1704-1708). It would be pure experimentation on an undocumented block
with hang potential. If Z bandwidth turns out to be the remaining cost
after C3/C4, open it as its own optional step (docs/history/open-points-2026-11-13.md section 6)
with the same harness; not part of this plan.

## 4. Steps

Each step is done when its test passes on the card (Linux, card on
vfio-pci, VM off, docs/environment.md) and the result is in docs/hw/STATUS.md.
Commits `p6: comp: ...`.

**C0: the bus baseline (no driver change).** `build/shader-gpu bw`, a new
subcommand in shader/tests/gpu/: (a) `os_time_us` around a 2D fill and a
2D copy of 64 MB equivalents (pb_nv50_2d_fill / blit, fenced,
`gpu3d_finish`) -> GB/s; (b) a 3D fill benchmark: 64 full-screen quads at
1024x768 BGRA8, no blend and alpha blend, at 1x, 2x, 4x, 8x on today's
kinds, uncompressed -> Mpixel/s and GB/s (samples x bytes). Expect (a)
about 25 GB/s and (b) at the same bus number at every level; prints the
clocks (`nv50_clk_read`) next to them. These are the reference numbers
for every later step and the first thing the card session measures.
Done when the numbers are in STATUS.md with the clocks.

**C1: core: tag allocator, PTE bits, BO flag.** Linux-testable without
the card except the final smoke.
- `core/comptag.c` (new, portable): at `nv50_vram_init` read
  `NV_PFB_COMP_MAX_TAG`, `ntags = v ? v + 1 : 0` (fb/nv20.c:83-84), a
  small first-fit allocator over cells (a 4032-bit bitmap; alignment 1
  like nouveau's `nvkm_mm_head(..., nr, nr, 1, ...)` core/memory.c:77).
- `struct nv50_vm_map` gains `comp` (0..2) and `tag` (first cell);
  `nv50_vm_pte` ORs `comp << 47 | tag << 49`; `pgt_pte` advances the tag
  by `comp` per 64 KiB page, i.e. nouveau's `map->next |= comp << 49`
  (vmmnv50.c:39, 55, 313); `nv50_mmu_map` refuses `comp` with `shift != 16`
  or a non-VRAM domain (vmmnv50.c:294-297).
- `nv50_bo_alloc`: new `NV50_BO_FLAG_COMPRESS (1u << 3)` in the existing
  `flags` word of `struct nv50_bo_alloc_in` (api.h:240-252). Comp mode
  from a table in comptag.c keyed by kind: 0x78/0x79/0x7c/0x7d -> SINGLE
  (C3/C4 may add 1x/2x colour and the Z kinds); any other kind ->
  NV50_ERR_INVAL. `COMPRESS` with `CPU_MAP` or `ZERO` -> NV50_ERR_INVAL
  (section 2). Cells = `(size >> 16) * comp`; none free -> **uncompressed
  map, logged** (`os_warn("bo %u: %u tag cells wanted, %u free: uncompressed")`,
  nouveau's rule core/memory.c:80-91). `struct nv50_bo` gains `comp`,
  `tag`, `ntags`; free returns the cells. `nv50_bo_alloc_out` unchanged;
  the HAL learns whether it got compression from the log only (a field in
  `out` would change the layout).
- **api.h: no bump.** A flag bit in an existing word, no layout change,
  like API 5 and 8 (api.h:44-46, 57-62); the comment block documents the
  bit under version 9. `vxd_ioctl_sizes` unchanged.
- `pushbuf/g3d.c:35-37`: `ZETA_COMP_ENABLE` and `RT_COMP_ENABLE(i)` = 1
  (Mesa's values; C2 shows whether they matter).
- Tests: `core/tests/test_comptag.c` (allocation, exhaustion, free and
  reuse, the per-BO cell count against `(size >> 16) * comp`);
  `test_mmu`: the PTE words of a 3-page compressed map against the
  nouveau formula (cells n, n+1, n+2 at bit 49, comp at 47); the refusals
  (4 KiB page, sysmem, CPU_MAP, unknown kind). `make watcom-check`.

**C2: correctness on the card** (`build/shader-gpu comp`, extends
msaa_gpu.c; targets allocated without CPU_MAP, every read-back through a
2D copy or `nv50_m2mf_copy_linear` into a linear BO):
1. A 4x BGRA8 target, kind 0x78 SINGLE: clear, the F1 triangle
   (`MULTISAMPLE_MODE 2X2`, `MULTISAMPLE_ENABLE`), then a same-size 2D
   blit (point sampled, kind 0x78 -> linear 0x00) of the raw elements:
   byte-identical to the same run on an uncompressed 0x78 target. Same
   with M2MF as the reader. Then the 2D bilinear resolve
   (`nv50_ms_resolve_blit`) into a linear picture: identical to the
   uncompressed resolve. Repeat at 8x (0x79, two passes).
2. The same with `RT_COMP_ENABLE` 0: records whether the method matters.
3. Stale tags: free the target, allocate again (same cells), read the
   raw elements without a clear and print whether they are the old
   picture, garbage, or a fault; then clear and read: correct. Documents
   the "full write first" rule.
4. Aliasing: map the same VRAM a second time without comp (a kernel
   test path, `nv50_mmu_map` with comp 0) and read through it: shows the
   raw sectors differ from the decoded picture when blocks compressed
   (the tag effect is visible) and proves why BAR1 must not.
5. Exhaustion: allocate compressed BOs until the pool is empty: the
   last ones are logged uncompressed and render correctly; free all,
   allocate again: compressed again.
Done when 1 and 5 pass with 0 wrong bytes and 3, 4 are documented in
STATUS.md and docs/hw/.

**C3: the benchmark on the card** (`shader-gpu bw`, C0's (b) with
`COMPRESS`): 4x and 8x compressed against C0; then 1x and 2x on kind
0x78 SINGLE (envytools' MS1/MS2) against 0x70. Go/no-go: 4x compressed
at the full-screen quads should approach the 1x number; if it is below
1.5x the 4x uncompressed number, compression is not the lever at this
memory clock: stop, write it up, the clock decision goes to the owner.
Also report the textured fill (one texture, the single-texturing case)
to show the uncompressible case.

**C4: Z (experiment, strict exit).** Kinds 0x41-0x43 and 0x61-0x63 with
SINGLE, then DOUBLE: the F1 depth scene (depth test on) read back through
M2MF and compared with the uncompressed run; any VM fault or PGRAPH trap
(decoded by core/intr.c `nv50_fb_intr`, `nv50_gr_intr`) ends the
experiment for that mode. Benchmark the passing mode with C0's quads and
depth writes. If none passes, Z stays uncompressed and the typed heap +
Z24S8 DOUBLE (Mesa's path) is noted in OPENPOINTS as the alternative.

**C5: the HAL.** `hal32/d3d/shadow.c` `bo_alloc` passes
`NV50_BO_FLAG_COMPRESS` for the multisampled shadows (and the 8x
intermediate stays uncompressed: it is read once) and for the Z companion
when C4 passed; a whole-surface 2D fill right after allocation on the
DirectDraw channel (section 2). 1x shadows only if C3 showed a win. The
application's Z buffer (surface.c) unchanged. Cost line (`nv50_fsaa_cost`,
the tab) unchanged: compression costs no VRAM. VM block: `make deploy`,
`nvset fsaa 4`, `d3d8test fsaa`, `d3dtest fsaa` (0 failures as T10),
`fsaa app` suites unchanged, then 3DMark2001 SE at 4x on a quiet host
(capview --no-window, back to back with 1x): the fill-rate pair and Lobby
are the numbers to compare with 742.5/4409.1 and 104.6; Lobby capture
(tools/vm/capshot.py) edges unchanged against T10's shot.

**C6: docs.** STATUS.md entries per step, docs/hw/ a line for the tag
count and every finding of C2-C4, fsaa-plan.md status, OPENPOINTS
(ZCULL, the Z alternative, the clock), this file's status.

## 5. Risks and how each is loud (rule 7)

- **Wrong PTE bits -> VM fault or garbage.** A fault is decoded by
  `nv50_fb_intr` (core/intr.c:149-200, reasons incl. `WRONG_MEMTYPE`);
  C1 adds to its log the BO the faulting VA falls in with its kind,
  comp and tag so a compression fault reads as one. Garbage without a
  fault is what C2.1 catches (byte compare) before any HAL use.
- **ROP or 2D engine hang on an unsupported combination** (the Z kinds
  of C4, 0x78 at MS1): every wait has a timeout and `nv50_dump_hang_state`
  prints PGRAPH and PFIFO (core/fence.c:41-45, `gpu3d_finish`); the
  watchdog (`WATCHDOG_TIMER 0x18`, g3d.c:34). Each C4 mode runs in its own
  process invocation so a hang leaves the previous result on disk.
- **VBIOS VRAM (rule 6).** Compression never writes outside the page it
  maps; the tag RAM is separate (section 1); comp PTEs are only produced
  by `nv50_mmu_map` for heap pages ([rsvd_head, size - rsvd_tail),
  core/bo.c:19-36). No DMA object with `COMP_VRAM_START` / `TAG_START`
  is created (fifo.c:243 USEVM). Nothing new touches the first 256 KB or
  the last 1 MB.
- **Two BOs sharing a cell = cross-corruption.** The allocator test
  (C1) and a debug check in `nv50_mmu_map` that the cell range is inside
  `[0, ntags)` and owned by this BO (an `os_err` and INVAL, never a silent
  map). The nouveau rule "refuse a different tag count on a second
  mapping" (core/memory.c:61-64) does not apply: we map each BO once.
- **Tag exhaustion.** 4032 cells = 252 MiB of SINGLE surfaces. A
  1024x768 chain at 4x: 2 colour shadows of 12 MiB = 192 cells each and a
  Z32_S8 companion of 24 MiB = 384 (768 at DOUBLE): 768-1152 cells. At
  1600x1200 8x: 938 per colour shadow, 1875 for Z32_S8 SINGLE: 3751 of
  4032. So exhaustion is real at the top levels and with several chains:
  the fallback is the uncompressed map, logged once per BO (C1), never a
  failure; the HAL log line shows the kind and the tag count so a slow
  run is explainable. C2.5 exercises it.
- **Stale tags after reuse -> one garbage frame.** The GPU-fill at
  allocation (C5) and the application's clear; C2.3 shows what it looks
  like so a report is recognisable.
- **CPU alias through BAR1.** Refused in the core (INVAL), so a HAL
  mistake fails loudly at BO_ALLOC rather than reading sectors.
- **Unverified reference points** (keep an eye on each on the card):
  libdrm's bit 7/8 -> SINGLE/DOUBLE mapping; 0x78 at MS1/MS2; the Z32
  kinds; what `RT_COMP_ENABLE`/`ZETA_COMP_ENABLE` do; that reads through
  an uncompressed alias and before a clear do not fault; that the 2D
  bilinear resolve reads decompressed.
