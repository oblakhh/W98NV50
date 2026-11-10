# GPU core bring-up: what is ported, how it is checked, what to do on the card

Status: **from source, unverified on hardware** (2026-10-24; review fixes 2026-10-30). Nothing in this
note has been seen on a GTS 250. Nothing here goes into the `STATUS.md` gate
table.

The core (`core/`) brings the card up the way nouveau does, ported from
`ref/linux/drivers/gpu/drm/nouveau/nvkm/` (torvalds/linux @ 5b0764a53235)
and cited per register sequence in the sources (`NV_SRC("file:line ...")`
tags, checked against the nouveau tree, see "Golden traces"). Direction 2 of
DESIGN.md applies: nouveau's order, no tidying. Where we diverge, the code
says so at the spot and the table below lists it.

## Bring-up order (`nv50_core_init`, core/bar.c)

nouveau's `engine/device/base.c nvkm_device_init`, for what we use:

| Step | Our function | nouveau |
| --- | --- | --- |
| card check, reads only | `nv50_core_check` (gr.c) | ours: chipset 0x92 and `nv92_ctxprog_units_ok(0x1540)` before the first write; refuses with nothing written unless `force_init` (`nv50tool --force`), which still stops at PGRAPH |
| PMC reset of GR, then FIFO | `nv50_mc_reset` (intr.c) | initial `nvkm_device_fini` → `core/subdev.c nvkm_subdev_fini` → `mc/base.c nvkm_mc_reset`, masks from `mc/g84.c g84_mc_reset` (0x00201000, 0x100), reverse layout order |
| interrupts rearmed | `nv50_intr_init` | `core/intr.c nvkm_intr_rearm` → `mc/nv04.c nv04_mc_intr_rearm` (0x140 = 1) |
| PMC_ENABLE = everything | `nv50_mc_init` | `mc/nv50.c nv50_mc_init` |
| VRAM heap | `nv50_vram_init` (bo.c) | `fb/ramnv50.c nv50_ram_ctor` reservations (256 KiB head, 1 MiB tail) |
| instance memory | `nv50_instmem_init` | `instmem/nv50.c` (see divergences) |
| FB | `nv50_fb_init` | `fb/base.c nvkm_fb_init`: sysmem flush page (0x100c08), `fb/nv50.c nv50_fb_init` 0x100c90 = 0x001d07ff (`fb/g84.c`) |
| shared GPU VM | `nv50_mmu_init` | client VMM, `mmu/vmm.c nvkm_vmm_ctor` (40 bits) |
| BAR VMs | `nv50_bar_init` | `bar/nv50.c nv50_bar_oneinit`, `nv50_bar_bar2_init`, `bar/base.c nvkm_bar_init` → `nv50_bar_bar1_init`, `nv50_bar_init`; flush `bar/g84.c g84_bar_flush` |
| PFIFO | `nv50_fifo_init` | `fifo/nv50.c nv50_fifo_init` + `nv50_runl_update` |
| PGRAPH | `nv50_gr_init` | `gr/nv50.c nv50_gr_init`, `gr/ctxnv50.c nv50_grctx_init` (docs/hw/ctxprog.md) |

nouveau initialises FIFO and GR lazily (first channel, first graphics
object); we do both eagerly at the end of init. The order of the register
writes inside each step is nouveau's.

## What is ported

| Area | Ported from | Notes |
| --- | --- | --- |
| instance memory (`instmem.c`) | `instmem/nv50.c` (`nv50_instobj_rd32/wr32` slow and fast path, `nv50_instmem_set_bar0_window_addr`, `nv50_instobj_new`), `instmem/base.c nvkm_instobj_new` (zeroing the requested size), `core/gpuobj.c nvkm_gpuobj_ctor/del` (children head/tail allocation, `nvkm_done` → BAR flush) | PRAMIN window moves in 1 MiB steps and only when the base changes, as nouveau |
| VM (`mmu.c`) | `mmu/vmmnv50.c` (`nv50_vmm_pde`, `nv50_vmm_pgt_pte` with contig blocks, `nv50_vmm_pgt_dma`, `nv50_vmm_pgt_unmap`, `nv50_vmm_join`, `nv50_vmm_pgd_pde`, `nv50_vmm_flush`, `nv50_vmm_valid` PTE type bits), `mmu/vmm.c` (`nvkm_vmm_ref_hwpt`: full-size zeroed PTs, PDE write and flush points; `nvkm_vmm_boot`), `mmu/g84.c` (PD at 0x200), `mmu/nv50.c nv50_mmu_kind` | 4 KiB and 64 KiB pages, VRAM (aperture 0) and host (aperture 2) |
| BAR (`bar.c`) | `bar/nv50.c`, `bar/g84.c` | BAR channel 0x20000, pad 0x200, PD object 0x4000, DMA objects 0x7fc00000; 0x1704 twice (WHICH_BAR), 0x170c, 0x1708, 0x1900..0x191c |
| PFIFO (`fifo.c`) | `fifo/nv50.c` (`nv50_fifo_init`, `nv50_runl_update/alloc/commit/wait/pending`, `nv50_chan_start/stop/unbind`, `nv50_eobj_ramht_add`), `fifo/g84.c` (`g84_chan_bind`, `g84_chan_ramfc_write`), `fifo/chan.c` (`nvkm_chan_new_` order, `nvkm_chan_del`, `nvkm_chan_error`), `fifo/uchan.c` (`nvkm_uchan_init/fini`, object init/fini), `core/ramht.c`, `dma/usernv50.c nv50_dmaobj_bind`, `nouveau_chan.c` (push/vram/gart ctxdmas, devm = BIT(0)), `nouveau_abi16.c` (notifier ctxdma) | channel ids 1..31 (`NV50_MAX_CHANNELS`) |
| PGRAPH (`gr.c`) | `gr/nv50.c` (`nv50_gr_init`, `nv50_gr_chan_bind`, `nv50_gr_object_bind`, `nv50_gr_intr`, `nv50_gr_trap_handler`, `_tp_trap`, `_mp_trap`, `_prop_trap`, all name tables), `gr/g84.c` (`g84_gr_tlb_flush`, status and vstatus tables), `fifo/g84.c g84_ectx_bind`, `fifo/chan.c nvkm_chan_cctx_bind` | refuses init unless the chipset is 0x92 and `nv92_ctxprog_units_ok(0x1540)`, before touching PGRAPH |
| interrupts (`intr.c`) | `core/intr.c nvkm_intr` (unarm, pending, BOOT0 check, handlers in list order, rearm), `fifo/nv04.c nv04_fifo_intr` + `_cache_error` + `_dma_pusher` + `nv04_fifo_swmthd` (no SW engine) + `nv_dma_state_err`, `fb/nv50.c nv50_fb_intr` and its tables, `timer/nv04.c nv04_timer_intr`, `gpio/nv50.c nv50_gpio_intr_stat` (+ masking the lines that fired, `nv50_gpio_intr_mask`), `bus/nv50.c nv50_bus_intr` | handler order GR, FB (0x0002d101), TIMER, FIFO, PNVIO (0x00200000), BUS (0x10000000) |
| hang dump (`nv50_dump_hang_state`) | the decoders above, run read-only (`nv50_gr_trap_handler(.., ack = false)`) | rule 7: everything logged before anything is written; only the VM fault record is acknowledged, after it is logged |
| fences (`fence.c`, `pushbuf/pb.c`) | Mesa `nv50_screen.c nv50_screen_fence_emit` | see "Fences" |

### Fences

The project uses one fence: Mesa's 3D-class query release (`pb_fence`:
QUERY_ADDRESS_HIGH/LOW, QUERY_SEQUENCE, QUERY_GET with SHORT), written to
word 0 of the channel's fence page. `pb_fence_m2mf` is gone. Reasons:

- Every channel the core creates has the 3D class in its RAMHT and a VM
  ctxdma for DMA_QUERY, so the 3D fence works on every channel, GDI's too.
- It is what Mesa relies on for everything, including M2MF and 2D work:
  PGRAPH executes a channel's methods in order across subchannels, and
  QUERY_GET with UNIT_CROP is issued at the end of the pipeline.
- An M2MF-copy fence needs a CPU-written source word per sequence, which
  breaks "kick without an ioctl". A PFIFO semaphore release (nouveau's
  kernel `nv84_fence.c`) needs no PGRAPH state, but it orders against
  PFIFO, not against PGRAPH completion, and nothing in the references says
  it waits for the engine to go idle.

### Channels and objects

`nv50_chan_create` follows `nvkm_chan_new_` and `nvkm_uchan_init`: three
core-allocated VRAM BOs (pushbuffer, IB ring, fence page; DESIGN.md: VRAM
during bring-up), a 64 KiB instance block, VM join (2048 PDEs at +0x200),
the push ctxdma at the tail (class 0x0002, VM target), the RAMFC (eng,
pgd, cache, ramfc, RAMHT allocated in g84's order, which lands the RAMFC at
+0x4200 and the RAMHT at +0x5400 by first fit, as nouveau's `nvkm_mm`
would), channel table bind, start, run list update and wait. Then the
objects: VRAM and GART ctxdmas and the notifier ctxdma (engine 0 in RAMHT),
the PGRAPH context (0x66700 bytes zeroed in a 0x67000 block, ctxvals
written), M2MF 0x5039, 2D 0x502d, 3D 0x8297 (engine 1), and the engine block
entry at +0x20 with stop/start around it. RAMHT handles and the notifier's
place are in `pushbuf/nv50_classes.h`. `nv50_chan_destroy` reverses it as
`nvkm_uchan_object_fini_1` (context save kick via 0x32fc, entry zeroed),
`nvkm_uchan_fini` (stop, run list removal and wait, unbind) and the
destructors, after first waiting for PFIFO to consume what was submitted
(`chan_drain`, see divergences); an errored channel is neither drained nor
re-enabled by the context unbind. `nv50_chan_kill` is `nvkm_chan_error` (stop, mark errored);
the PFIFO DMA_PUSHER handler calls it (our policy, DESIGN.md: traps reset
the channel, not the machine).

## Divergences from nouveau

| What | nouveau | Here | Why |
| --- | --- | --- | --- |
| instance memory | objects anywhere in the VRAM heap (tail first), mapped into the BAR2 VM one by one with LRU eviction | one carve-out at the top of usable VRAM (VRAM/16, 8..32 MiB, ≤ BAR3), same tail placement inside, mapped linearly into BAR3 once at BAR init | simpler CPU access, no eviction; same objects and alignments |
| BAR1 | enabled with an empty VM; buffers mapped later | the VBE window (fb geometry if known, else 16 MiB) identity-mapped **before** 0x1708 switches BAR1 to the VM | DESIGN.md "Take over BAR1": the CPU view of scanout must not change |
| VRAM heap | from 256 KiB | from max(256 KiB, the identity window) | the VBE framebuffer is in use |
| VM | one VMM per client, page size chosen per allocation with page_block separation | one VM shared by every channel; fixed windows for 4 KiB (512 MiB..256 GiB) and 64 KiB pages (256 GiB..1 TiB) | DESIGN.md: no per-process isolation on Win98; windows give page_block's guarantee |
| page tables | freed with their last PTE | kept | 1 MiB per 512 MiB of small-page VA; no PDE churn |
| compression tags (`comptag.c`, 2026-11-10) | `nvkm_mm` over `rd32(0x100320) + 1` cells, tags per memory object, refcounted across mappings, typed by the caller's `comp` | a `vram_heap` of granularity 1 over the same cells (first fit like `nvkm_mm_head`); the kind decides the mode (`nv50_comptag_mode`: 0x78/0x79/0x7c/0x7d SINGLE, the rest refused); one mapping per BO, the cell run checked at map time; reading 0x100320 is the only new register access (trace 01) | docs/fsaa-compression-plan.md C1; nothing on the card yet (C2) |
| TLB flush | `nv50_vmm_flush`: engines with an engine context only (GR via `g84_gr_tlb_flush`), BAR for the BAR VMs | GR as nouveau (only while a GR context exists); also VM engine 5 (PFIFO) on every channel-VM change; and one GR flush when a GR context is created on a VM that changed while GR had none (`gr_tlb_stale`, gr.c `grctx_new`) | a freed VA reused for a new pushbuffer/IB ring/fence page was read through PFIFO's and GR's stale TLB entries in simgpu (`core/tests/sim` "VA reuse"); open question below |
| FIFO/GR init | on first use | eagerly in `nv50_core_init` | one bring-up call |
| PMC resets | every subdev with a reset mask (VP, BSP, CIPHER, MPEG too) | GR and FIFO only | we never use the others |
| PBUS, PTIMER init | `nv50_bus_init`, `nv41_timer_init` | not ported | VBIOS state kept; no PBUS/PTIMER users |
| PNVIO sources | GPIO lines acked; unsubscribed lines stay masked; no I2C handler on nv50 | GPIO as nouveau, the lines that fired masked; I2C/UNK sources that fire masked in their INTR_EN (rnndb `io/pnvio.xml`) | one stray PNVIO source must not cost the PMC master enable |
| unhandled PMC sources (DISP, VP, BSP, CIPHER, MPEG) | logged, handler "blocked" in software | logged as an error naming the unit, PMC master enable dropped, fences and traps poll | under VFIO a level-triggered source with no handler wedges INTx, and the PMC has no per-source mask |
| gr init | reads 0x1540 inside | `nv50_core_init` reads it first and refuses (chipset ≠ 0x92 or unit mask ≠ the generated one) before any write at all; `nv50_gr_init` repeats the check before any PGRAPH write | docs/hw/ctxprog.md |
| channel teardown | DRM `nouveau_abi16_chan_fini` → `nouveau_channel_idle` emits a fence and waits, unless the channel was killed | `nv50_chan_destroy` waits (10 s, hang dump on timeout) until USER IB_GET = IB_PUT, DMA_GET = DMA_PUT and, while CACHE1 holds the channel, CACHE1 DMA_GET = DMA_PUT; skipped for errored channels; interrupts serviced from the wait | the core does not own the client's pushbuffer, so it cannot emit a fence |
| locking | per-object mutexes and spinlocks | one recursive core lock (`os_lock`), taken by `nv50_intr` and the core entry points | the handler and the main path share register RMWs (0x2500, 0x2600 + id·4, 0x100c90) and `chans[]` |
| debug submit | n/a | `nv50_chan_submit` checks every IB entry lies in the channel's pushbuffer, then writes IB_PUT | api.h SUBMIT |

## How it is checked (no hardware)

| Check | Where | Against |
| --- | --- | --- |
| PDE/PTE fields, PT size codes, apertures, kind table | `core/tests/test_mmu.c` | rnndb `G80_PDE`/`G80_PTE` (generated `nv50_defs.h`), nouveau's kind table |
| contig blocks of a 300-page map at an odd index, 64 KiB pages, unmap, page-size mixing refused, flush engines | `test_mmu.c` | an independent decoder of envytools `memory/g80-vm.rst` |
| instance placement (tail, children head/tail), PRAMIN window moves, wo64 order | `core/tests/test_fifo.c` | nouveau `nvkm_mm`, `nv50_instobj_*_slow`, `nvkm_wo64` |
| RAMHT hash | `test_fifo.c` | nouveau's formula and hand-computed values. **envytools documents no G80 hash** (`docs/hw/fifo/g80-pfifo.rst` is a stub, `puller.rst` describes only the lookup); finding, not a disagreement |
| RAMFC, RAMHT config word, channel table, run list, DMA objects, engine block, PD in the instance block, notifier ctxdma, debug submit validation, two channels and teardown | `test_fifo.c` | rnndb `G80_RAMFC`, `PFIFO.RAMHT`, `CACHE1_IB_CONFIG`, `CACHE1_DMA_FETCH`, `CHAN_TABLE`, `G80_DMAOBJ` fields |
| ctxprog refusal on a 7-TP unit mask, before any PGRAPH write; `nv50_core_init` writes nothing on a unit or chipset mismatch; `force_init` stops at PGRAPH | `test_fifo.c` | docs/hw/ctxprog.md |
| unexpected small-PT size or page shift fails `nv50_vm_pde`; BAR1 PTEs carry the BO kind; non-zero memtype refused | `test_mmu.c` | `vmmnv50.c nv50_vmm_pde`, `nouveau_ttm_io_mem_reserve` |
| GPIO interrupt acked and its line masked with PMC interrupts still on; PBUS fault acked; DISP drops to polling; core lock balanced | `test_fifo.c` | `gpio/nv50.c`, `bus/nv50.c` |
| destroy with unconsumed IB waits the full timeout, then completes | `test_fifo.c` | rule 7 |
| VRAM heap tail/granularity | `core/tests/test_vram.c` | nouveau `core/mm.c` |
| golden MMIO traces | `core/tests/traces/*.trace`, `make test` | see below |
| integration: init, chan-test, fill-test, copy-test, three channels, VA reuse | `core/tests/sim/test_sim_bringup.c` | tools/simgpu (independent model); `simgpu_error_count() == 0`, model's ctxprog RAM = `nv92_ctxprog[]`, pixels and bytes read back through BAR1 |
| integration: CACHE_ERROR, DMA_PUSHER, M2MF VM fault decoded and acknowledged; a fence queued with the model stopped lands during destroy; a killed channel is destroyed without waiting and never re-enabled | `core/tests/sim/test_sim_faults.c` | simgpu |

### Integration result (2026-10-30, tools/simgpu @ p1-simgpu 07d2e85)

All checks pass: 0 model errors; fill (184×32 rectangle in a 256×64
A8R8G8B8 surface) and copy (200704 bytes in two 128 KiB M2MF chunks) exact;
fences on 3 concurrent channels; VA reuse. (Since 2026-11-01 the run also
includes `sysmem-test`: 24 warnings, the same two kinds.) 18 model warnings of two kinds,
both explained below (16 engine-context word 3, finding 1; 2 notifier
limit byte, finding 8). The model's review-round checks (CACHE1 writes
taking effect, storage type/compression, class direction, RAMFC
CACHE_INST, RAMHT slot, VM_FAULT enable bits, 2D vertex pairs and reversed
rectangles, RUNAWAY, GR_NOTIFY, CHAN_SETUP) find nothing else.
The previous run (2026-10-24, 071bac5) had the 16 word-3 warnings only. The fault tests: CACHE_ERROR is acknowledged and the channel
goes on; DMA_PUSHER INVALID_CMD is decoded and kills the channel (fence
wait returns with a hang dump); an M2MF write to VA 0x1000 gives the
nouveau-style line `fb: trapped write at 1000 on channel 1 [..] engine 0
[PGRAPH] client 3 [DISPATCH] subclient 5 [M2M_OUT] reason 00000000
[PT_NOT_PRESENT]` and `TRAP_M2MF`, is acknowledged, and the channel
continues.

### simgpu warnings and the model author's findings

1. **Engine-context word 3** (`SIMGPU_ERR_DOC_AMBIGUOUS`, twice per context
   bind, the only warnings left): `fifo/g84.c g84_ectx_bind` writes
   `upper_32_bits(limit) << 24 | lower_32_bits(start)`, so bits 8..23 hold
   start bits and the documented LIMIT_HIGH (31:24) becomes start bits
   24..31: the decoded limit lands far past VRAM. Kept as nouveau writes
   it: nouveau runs every G84+ board with this value, so the hardware does
   not reject it; `upper_32_bits(start)` would be the documented encoding.
   To check on the card: dump nouveau's engine block (instance + 0x20) and
   whether PGRAPH ever faults on context save with our value.
   `test_sim_bringup` allows exactly these two warning texts (and the
   one of finding 8).
2. **M2MF notifier at DMA_NOTIFY + 0x10**: fixed. The model warned about
   M2MF transfers without DMA_NOTIFY; envytools `graph/intro.rst` says M2MF
   notifiers cannot be turned off. Every channel now gets a 32-byte
   notifier ctxdma (fence page + 0x100, `nouveau_abi16.c
   nouveau_abi16_ioctl_notifierobj_alloc`), bound to DMA_NOTIFY like Mesa.
   No whole-VA object is ever bound to DMA_NOTIFY.
3. **M2MF LAYOUT/FORMAT, 2D DST_LINEAR**: the bring-up checks set
   LAYOUT_IN/OUT = PITCH, FORMAT 0x101 and DST_LINEAR = 1, as Mesa does; no
   warning.
4. **PFIFO/PGRAPH enables**: `nv50_fifo_init` sets 0x2500, 0x3200, 0x3250;
   `nv50_gr_init` sets 0x400500 bit 0 and 0x40008c bit 2 and uploads the
   ctxprog; `g84_gr_tlb_flush` clears 0x400500 bit 0 only around a flush.
5. **IB entry bit 63**: `pushbuf/pb.c` never sets it (no warning).
6. **Run list pending (0x32ec bit 8)**: the core polls bit 8 as nouveau
   does (`nv50_runl_pending`); the model applies updates instantly, so only
   the fake-OS unit test and the golden trace show that the poll exists.
   rnndb puts LEN in 11:0; open question (docs/hw/registers.md).
7. **HWUNITS 0x130f00ff**: accepted; `nv92_ctxprog_units_ok` masks
   0x03ff03ff, bit 28 is outside it.
8. **Access ending on a DMA object's limit byte**
   (`SIMGPU_ERR_DOC_AMBIGUOUS`, twice per bring-up run, new with 07d2e85):
   the M2MF notifier write (16 bytes at DMA_NOTIFY + 0x10) ends on the last
   byte of the 32-byte notifier ctxdma. Its limit is start + size - 1, as
   `nouveau_abi16.c nouveau_abi16_ioctl_notifierobj_alloc` writes it
   (`args.limit = offset + length - 1`) and as every ctxdma nouveau makes;
   g80-vm.rst's "larger or equal" reads the limit as exclusive, the model
   and nouveau as inclusive. Kept. The allow-list matches the text and a
   limit ending in 0x11f (fence page + 0x100 + 32 - 1) only. To check on
   the card: an M2MF copy with the notifier still completes without a
   DMAOBJ_LIMIT fault (`copy-test`).
9. **GR_NOTIFY rule** (NOTIFY followed by a subchannel switch or
   DMA_NOTIFY): the bring-up streams bind DMA_NOTIFY once per class at
   channel setup and never issue NOTIFY, so nothing to change.

Two further model limitations the fault tests met: the PFIFO cache array
nouveau reads on CACHE_ERROR (0x90000 + ptr·8, `NV40_PFIFO_CACHE1_METHOD`
for card_type ≥ NV_40) is in neither the rnndb snapshot nor the model, so
the decoded method/data read 0; and the model sets no unit status bits in
0x406800 (M2MF trap decodes as `[0x40000000]`, the enable bit nouveau's
`& 0x7fffffff` leaves).

## Golden traces

`core/tests/test_trace.c` runs each bring-up step against the fake OS layer
(`core/tests/fake_os.c`: array-backed BAR0, polls complete at once; not a
device model) and records every BAR0 access, every PRAMIN and BAR3
instance-memory access, with the `NV_SRC` tag that was current.
`tools/gen/mmt2trace.py` normalises them; `make test` fails if they differ
from `core/tests/traces/`:

| File | Step |
| --- | --- |
| `01-core-early.trace` | PMC resets, intr rearm, PMC_ENABLE, FB init |
| `02-bar-init.trace` | `nv50_bar_init` |
| `03-fifo-init.trace` | `nv50_fifo_init` |
| `04-gr-init.trace` | `nv50_gr_init` (ctxprog upload is 259 `W0 00400328` lines) |
| `05-chan-create.trace` | `nv50_chan_create` incl. objects and context |
| `06-chan-destroy.trace` | `nv50_chan_destroy` |

Format (docstring of `mmt2trace.py`): `W0/R0` BAR0, `WM/RM` VRAM through
PRAMIN (address = VRAM address), `W1`, `W3` BAR windows; `xN` runs of
equal writes, `pN` runs of (low, high) pairs (PTEs, PDEs); `# file:line`
the nouveau line. When `ref/linux` exists, `make test` also runs
`mmt2trace.py srccheck`. What it checks, exactly: every tagged access cites
nouveau lines that exist and contain a register/instance access macro
(`nvkm_rd32/wr32/mask/rd08/wr08/ro32/wo32/wo64` and friends). Only for a
BAR0 access cited on a **single** line holding a literal register is the
offset compared (472 of 1974 tagged lines today; the tool prints the
count). It never compares values, order, or instance-memory offsets; those
rest on the line-by-line review of `make gen-traces` diffs and, later, the
comparison with nouveau's own mmiotrace. Tags starting with `ours:` name
core code with no nouveau counterpart (the teardown drain, the PNVIO I2C/UNK
masks) and are only counted. After an intended change: `make gen-traces`
and review the diff line by line.

Our instance-memory addresses (carve-out, 64 MiB fake card) differ from
nouveau's, so compare `M`/`3` lines by structure, not by address.

## On the day the card arrives

Order matters: dumps and traces of nouveau first (rule 5), our code second.

1. **nouveau reference** (card bound to nouveau, `docs/SETUP.md`):
   - register dumps into `ref/dumps/` as the phase-0 gate asks;
   - an mmiotrace of nouveau loading, as root:

         echo mmiotrace > /sys/kernel/tracing/current_tracer
         cat /sys/kernel/tracing/trace_pipe > nouveau.mmiotrace &
         modprobe nouveau
         # wait for the console, then run one GL program (glxgears) for a channel and 3D
         echo nop > /sys/kernel/tracing/current_tracer

     Decode with envytools' `demmio` (built in `ref/envytools/build/rnn/`):
     `RNN_PATH=ref/envytools/rnndb:ref/envytools/build/rnndb-generated
     ref/envytools/build/rnn/demmio -f nouveau.mmiotrace > nouveau.demmio`
     (it takes the chipset from the PMC_ID read; `-a G92` forces it). (demmt is for
     user-space valgrind-mmt traces; kernel mmiotrace goes through demmio.)
   - `python3 -I tools/gen/mmt2trace.py convert nouveau.demmio > nouveau.trace`
     (the raw mmiotrace works too: BAR bases come from its PCIDEV line).
   - Compare per step with `mmt2trace.py compare core/tests/traces/04-gr-init.trace nouveau.trace --writes-only --no-mem`
     after cutting `nouveau.trace` to the matching section (search for
     `W0 0040008c`, `W0 00001704`, `W0 0000250c`). Expect identical BAR0
     write sequences except the divergences above; record every difference
     in `docs/hw/` with the date.
   - Read 0x1540 and record it (docs/hw/ctxprog.md step 2).
2. **Our core over VFIO** (`docs/SETUP.md`, card on vfio-pci), one command
   at a time, `NV50_DEBUG=1`, watching the host's dmesg for AER errors:
   `nv50tool info`, `vram-test`, `init`, `chan-test`, `fill-test`,
   `copy-test`. `init` refuses, having written nothing, if the chipset is
   not 0x92 or 0x1540 is not the unit mask the context program was
   generated for; `--force` brings up everything but PGRAPH anyway (for
   MMU/BAR/PFIFO work on another G9x; record why it was needed). Stop at
   the first failure; `nv50_dump_hang_state` logs PFIFO
   and PGRAPH before anything is touched.
3. **Compare our own trace on the card**: run `nv50tool init` under
   mmiotrace as well (VFIO user space is not traced by mmiotrace; instead
   build nv50tool with `-DNV50_OS_MMIO_FUNCS` over a logging variant of
   linux_vfio, or compare register dumps after each step with `nv50tool
   dump`).

## Comparison with nouveau's trace on the card (2026-11-01)

HANDOVER.md §5.1, done before any of our init ran on the card. nouveau's
side: `ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz` (nouveau binding the
card from vfio-pci, then kmscube; complete, phase marks). Our side: the six
golden-trace steps regenerated for this card with
`NV50_TRACE_VRAM_MB=1024 NV50_TRACE_BOOT0=092a80a2 NV50_TRACE_UNITS=f30f00ff
build/core/tests/test_trace` (core/tests/test_trace.c; the committed golden
traces keep the 64 MiB defaults), so VRAM-size-dependent addresses line up.
BAR0 writes only, runs expanded, each step aligned to its best-matching
window of nouveau's trace (channel steps against kmscube's channel 2, our
channel relabelled 0x2604 -> 0x2608).

| Step | Our writes | Equal to nouveau | Every remaining difference |
| --- | --- | --- | --- |
| 01 core-early | 8 | 3 | nouveau resets every engine and inits PBUS, PTIMER, display, CRYPT ("PMC resets", "PBUS, PTIMER init" rows); 0x200 = ffffffff, 0x140 = 1, 0x100c90 = 001d07ff identical; 0x100c08 is the flush page's bus address (ours: an IOVA) |
| 02 bar-init | 31 | 27 | ours flushes twice more (BAR1 identity window, instance carve-out: "BAR1" and "instance memory" rows); PRAMIN window 0x3fd0/0x3fe0 and 0x1704 = 4003fee0 identical |
| 03 fifo-init | 140 | 137 | 0x200 RMW on a different start value (same bit); run list at 0x3fcdf000 vs 0x3fbdf000 and nouveau's BAR flush before it ("instance memory" row) |
| 04 gr-init | 335 | 335 | none: traps, unit loops, ctxprog upload (259 words), ctxctl, zcull identical in order and value |
| 05 chan-create | 48 | 26 | channel 1 vs 2 and a one-entry run list (nouveau's kernel channel stays in it); instance addresses; our PFIFO VM flushes (0x100c80 = 00050001) and the GR TLB flush at context creation ("TLB flush" row) |
| 06 chan-destroy | 29 | 10 | same structure (stop, g84_ectx_bind via 0x2520/0x32fc, flush, run list commit, unbind); 0x2520 is a masked RMW of the hardware value 003b003b (nouveau never writes it otherwise; the fake reads 0); nouveau resets PGRAPH after its last GR channel ("FIFO/GR init: on first use") |

No difference outside the divergence table and the fake device. Not
compared: reads/polls, instance-memory (M/3) contents beyond structure.

## Known gaps

- **VRAM heap has no bank-swizzle type separation.** nouveau gives every
  VRAM node a type from `mmu/nv50.c nv50_mmu_kind` (0x01 no bank swizzle,
  0x02 swizzled; comment at lines 32-38: the two "are required to avoid
  mixing the two types within a certain range"), allocates them through
  `nvkm_mm` with the rblock granularity from `fb/ramnv50.c nv50_ram_ctor`
  (lines 578-581, `nv50_fb_vram_rblock`), and `mmu/vmmnv50.c
  nv50_vmm_valid` refuses a kind whose type differs from the memory's
  (line 286). Our `vram.c` heap is untyped, i.e. all of type 0x01 (what
  memtype 0 is), so `nv50_bo_alloc` accepts kinds of type 0x01 (0x70 and
  0x74, Mesa's tiled colour kinds, among them; 2026-11-03, for block-linear
  textures, which the texture unit refuses on memtype 0 with
  TRAP_TEXTURE LINEAR_MISMATCH) and refuses bank-swizzled kinds (type 0x02,
  e.g. the zeta kinds 0x18..0x1b) with `NV50_ERR_UNSUPP` until it is typed.
- ~~Pushbuffer wrap is not fenced.~~ Closed 2026-11-01: `pb_space` and
  `pb_kick` wait for the GPU as nouveau's `nvif_chan_dma_wait` /
  `nvif_chan_gpfifo_wait` do, from DMA_MGET (0x58/0x5c) and IB_GET (0x88) in
  the control page, with client wait/submit callbacks (pushbuf/pb.h); tested
  in `test_pb` and, with wraps and IB-full waits, in `test_sim_stress`;
  independently reviewed before the card run.
- **Teardown drain stops at PFIFO.** `chan_drain` waits for the IB and
  pushbuffer to be fetched and CACHE1's DMA pointers to meet; methods still
  queued in CACHE1 (0x3210/0x3270, not compared: simgpu keeps them as plain
  storage) and work PGRAPH is still executing are left to the
  context-save kick that follows. A fence emitted by the client before
  destroy is the reliable wait.

## Open questions for the card

- 0x32ec bit 8 vs rnndb's LEN 11:0 / bit 12 (docs/hw/registers.md).
- Does the card invalidate PFIFO's TLB on a channel switch (nouveau never
  flushes VM engine 5)? Our extra flush is harmless if it does.
- ~~The engine-context word 3 (finding 1).~~ Accepted by the card:
  `nv50tool stress`, 4 channels with PGRAPH contexts, no unexpected trap
  (STATUS.md 2026-11-01).
- ~~The 2D rectangle protocol~~: answered on the card 2026-11-01
  (`fill-test`, every pixel of the surface checked): a DRAW_POINT32 pair
  spans the rectangle and (x1, y1) is exclusive (STATUS.md).
- ~~Is the PFIFO cache array really at 0x90000 on G80?~~ Yes: on the card
  the CACHE_ERROR decode shows the injected method (`subc 5 mthd 0100`),
  2026-11-01 (STATUS.md).
- ~~The GTS 250's BAR3 size~~: 32 MiB (lspci, STATUS.md); the carve-out
  is 32 MiB on this card.
- ~~`rsvd_head`/`rsvd_tail`~~: nouveau hardcodes 256 KiB / 1 MiB
  (ramnv50.c:546-547), as we do (STATUS.md).
- Which VBE framebuffer size to keep identity-mapped when the geometry is
  unknown (16 MiB default).

## Registers the generated headers lack

Used with nouveau's literal and a citation; for the rnndb snapshot owner:

| Offset | Use | Source |
| --- | --- | --- |
| 0x001900 + 4·i, i < 8 | `nv50_bar_init` | nouveau `bar/nv50.c` (no PBUS range there in the snapshot) |
| 0x00e050..0x00e064 (PNVIO GPIO_INTR_EN_0, GPIO_INTR_0, I2C_INTR_EN, I2C_INTR, UNK_INTR_EN, UNK_INTR) | `pnvio_intr` | rnndb `io/pnvio.xml` (PNVIO not in the generated selection); nouveau `gpio/nv50.c` for 0xe050/0xe054 |
| 0x402ca8, 0x402cc0 | zcull setup | nouveau `gr/nv50.c nv50_gr_init` |
| 0x090000 + 8·i, 0x090004 + 8·i | PFIFO cache method/data on CACHE_ERROR | nouveau `fifo/regsnv04.h` NV40_PFIFO_CACHE1_METHOD/DATA |
| 0x406804..0x406810, 0x405004..0x40501c (some) | trap detail words printed by `nv50_gr_trap_handler` | nouveau `gr/nv50.c` |
| channel + 0x200 (PD), + 0x20 (engine context) | structure offsets | envytools `g80-vm.rst`, nouveau `mmu/g84.c`, `fifo/g84.c` |
