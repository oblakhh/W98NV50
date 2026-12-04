# GPU core bring-up

This document describes how the core (`core/`) brings the card up and
keeps it running: the init order, what is ported from nouveau and where
the core diverges, channels, PFIFO, PGRAPH contexts, TLBs, fences,
interrupts, hang dumps, system memory and M2MF, the instance memory and
VRAM heap, the stress results, and how all of it is checked with and
without the card. It is for anyone changing `core/` or reading its
`NV_SRC` tags; the context program has its own document (`ctxprog.md`),
the card's identity and VBIOS are in `card.md`.

The core is ported from `ref/linux/drivers/gpu/drm/nouveau/nvkm/`
(torvalds/linux @ 5b0764a53235) and cites nouveau per register sequence
(`NV_SRC("file:line ...")` tags, checked against the nouveau tree, see
"Golden traces"). Direction 2 of `docs/design.md` applies: nouveau's
order, no tidying. Where the core diverges, the code says so at the spot
and "Divergences from nouveau" lists it. It runs on the card over VFIO
(`nv50tool init`, `chan-test`, `fill-test`, `copy-test`, `sysmem-test`, a
clean 1 h stress run) and under the Windows 98 VxD (2026-11-01). "(log
DATE)" points at the dated entry in `docs/hw/history.md`.

Contents: Bring-up order · What is ported · Channels and objects ·
Channel teardown · PFIFO · PGRAPH and context switching · VM, TLBs and VA reuse · Fences ·
Interrupts · Hang dumps · System memory, M2MF and notifiers · Instance
memory and the VRAM heap · Stress results · Divergences from nouveau ·
How it is checked without the card · Golden traces · Comparison with
nouveau's trace on the card · Known gaps · Missing registers · Not
understood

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
writes inside each step is nouveau's. In the VxD the bring-up runs on the
first client request (CHAN_CREATE or MODE_LIST), not at load.

### What init leaves on the card

`nv50tool init` (NV50_DEBUG=1, card POSTed by its option ROM, kernel log
clean: no DMAR, no AER), 2026-11-01; the VxD's init in the VM logs the
same values:

| Item | Value |
| --- | --- |
| instance memory | 16 MiB at `0x3ef00000` (the top 1 MiB left to the VBIOS), mapped linearly through BAR3's lower half; BAR3's upper half is the VBE alias of VRAM 0 (since 2026-11-15; until then 32 MiB at `0x3df00000`, the whole of BAR3) |
| BAR1 | a VM with an identity window over VRAM 0 (the scanout window; 32 MiB since 2026-11-15, 16 MiB before), at GPU address `0x4000000000` for clients |
| context program | 259 words uploaded |
| PGRAPH context | `0x66700` bytes (419584; nouveau's `ctxvals_pos * 4`), zeroed in a `0x67000` block. The init log prints the size in hex |
| PMC_ENABLE | ends at `dff3d113`, nouveau's value too |
| interrupts | no PNVIO/GPIO storm during `init`, `chan-test`, `fill-test`, `copy-test` |
| first channel | channel 1, instance at `0x3fbbf000`; M2MF 0x5039 / 2D 0x502d / 3D 0x8297 bound on subchannels 0/1/2; fences 1-3 written by the 3D class's QUERY_GET |

`nv50tool vram-test` (1 MiB at VRAM 0x1000000 through linear BAR1) gives
0 mismatches and no DMAR/AER lines; it was the project's first write to
the card (2026-11-01). The init over VFIO and the VxD's init in the VM
give the same results; the VxD also maps the scanout window, VRAM
[0, 32 MiB), at the GPU address above.

## What is ported

| Area | Ported from | Notes |
| --- | --- | --- |
| instance memory (`instmem.c`) | `instmem/nv50.c` (`nv50_instobj_rd32/wr32` slow and fast path, `nv50_instmem_set_bar0_window_addr`, `nv50_instobj_new`), `instmem/base.c nvkm_instobj_new` (zeroing the requested size), `core/gpuobj.c nvkm_gpuobj_ctor/del` (children head/tail allocation, `nvkm_done` → BAR flush) | PRAMIN window moves in 1 MiB steps and only when the base changes, as nouveau |
| VM (`mmu.c`) | `mmu/vmmnv50.c` (`nv50_vmm_pde`, `nv50_vmm_pgt_pte` with contig blocks, `nv50_vmm_pgt_dma`, `nv50_vmm_pgt_unmap`, `nv50_vmm_join`, `nv50_vmm_pgd_pde`, `nv50_vmm_flush`, `nv50_vmm_valid` PTE type bits), `mmu/vmm.c` (`nvkm_vmm_ref_hwpt`: full-size zeroed PTs, PDE write and flush points; `nvkm_vmm_boot`), `mmu/g84.c` (PD at 0x200), `mmu/nv50.c nv50_mmu_kind` | 4 KiB and 64 KiB pages, VRAM (aperture 0) and host (aperture 2); compression tags on 64 KiB VRAM pages (`comptag.c`) |
| BAR (`bar.c`) | `bar/nv50.c`, `bar/g84.c` | BAR channel 0x20000, pad 0x200, PD object 0x4000, DMA objects 0x7fc00000; 0x1704 twice (WHICH_BAR), 0x170c, 0x1708, 0x1900..0x191c |
| PFIFO (`fifo.c`) | `fifo/nv50.c` (`nv50_fifo_init`, `nv50_runl_update/alloc/commit/wait/pending`, `nv50_chan_start/stop/unbind`, `nv50_eobj_ramht_add`), `fifo/g84.c` (`g84_chan_bind`, `g84_chan_ramfc_write`), `fifo/chan.c` (`nvkm_chan_new_` order, `nvkm_chan_del`, `nvkm_chan_error`), `fifo/uchan.c` (`nvkm_uchan_init/fini`, object init/fini), `core/ramht.c`, `dma/usernv50.c nv50_dmaobj_bind`, `nouveau_chan.c` (push/vram/gart ctxdmas, devm = BIT(0)), `nouveau_abi16.c` (notifier ctxdma) | channel ids 1..31 (`NV50_MAX_CHANNELS`) |
| PGRAPH (`gr.c`) | `gr/nv50.c` (`nv50_gr_init`, `nv50_gr_chan_bind`, `nv50_gr_object_bind`, `nv50_gr_intr`, `nv50_gr_trap_handler`, `_tp_trap`, `_mp_trap`, `_prop_trap`, all name tables), `gr/g84.c` (`g84_gr_tlb_flush`, status and vstatus tables), `fifo/g84.c g84_ectx_bind`, `fifo/chan.c nvkm_chan_cctx_bind` | refuses init unless the chipset is 0x92 and `nv92_ctxprog_units_ok(0x1540)`, before touching PGRAPH |
| interrupts (`intr.c`) | `core/intr.c nvkm_intr` (unarm, pending, BOOT0 check, handlers in list order, rearm), `fifo/nv04.c nv04_fifo_intr` + `_cache_error` + `_dma_pusher` + `nv04_fifo_swmthd` (no SW engine) + `nv_dma_state_err`, `fb/nv50.c nv50_fb_intr` and its tables, `timer/nv04.c nv04_timer_intr`, `gpio/nv50.c nv50_gpio_intr_stat` (+ masking the lines that fired, `nv50_gpio_intr_mask`), `bus/nv50.c nv50_bus_intr` | handler order GR, FB (0x0002d101), TIMER, FIFO, PNVIO (0x00200000), BUS (0x10000000); DISP (0x04000000) once `c->disp` exists (`core/disp/`) |
| hang dump (`nv50_dump_hang_state`) | the decoders above, run read-only (`nv50_gr_trap_handler(.., ack = false)`) | rule 7: everything logged before anything is written; only the VM fault record is acknowledged, after it is logged |
| fences (`fence.c`, `pushbuf/pb.c`) | Mesa `nv50_screen.c nv50_screen_fence_emit`; nouveau's nv10/nv50 fence for REF_CNT | see "Fences" |

## Channels and objects

`nv50_chan_create` follows `nvkm_chan_new_` and `nvkm_uchan_init`: three
core-allocated VRAM BOs (pushbuffer, IB ring, fence page), a 64 KiB
instance block, VM join (2048 PDEs at +0x200), the push ctxdma at the tail
(class 0x0002, VM target), the RAMFC (eng, pgd, cache, ramfc, RAMHT
allocated in g84's order, which lands the RAMFC at +0x4200 and the RAMHT
at +0x5400 by first fit, as nouveau's `nvkm_mm` would), channel table
bind, start, run list update and wait. Then the objects: VRAM and GART
ctxdmas and the notifier ctxdma (engine 0 in RAMHT), the PGRAPH context
(0x66700 bytes zeroed in a 0x67000 block, ctxvals written), M2MF 0x5039,
2D 0x502d, 3D 0x8297 (engine 1), and the engine block entry at +0x20 with
stop/start around it. RAMHT handles and the notifier's place are in
`pushbuf/nv50_classes.h`. `nv50_chan_destroy` reverses it as
`nvkm_uchan_object_fini_1` (context save kick via 0x32fc, entry zeroed),
`nvkm_uchan_fini` (stop, run list removal and wait, unbind) and the
destructors, after first waiting for the channel's work to be done
(`chan_drain`: everything fetched and out of CACHE1 and PGRAPH not busy,
see "Channel teardown" and the divergences); an errored channel is
neither drained nor re-enabled by the context unbind. `nv50_chan_kill` is
`nvkm_chan_error` (stop, mark errored); the PFIFO DMA_PUSHER handler calls
it (the design's policy, `docs/design.md`: traps reset the channel, not
the machine).

Every channel has the 3D class in its RAMHT and a VM ctxdma for
DMA_QUERY, so the 3D fence works on every channel, GDI's and DirectDraw's
included.

### The channel control area (USER_DMA)

- **It takes 32-bit accesses only** (envytools: "Everything in the area
  should be accessed as 32-bit integers"). An IB_PUT written as two 16-bit
  stores (what Open Watcom made of a 32-bit store in 16-bit code) stops
  the channel after 6 to 33 kicks with `fifo: DMA_PUSHER ... (err:
  IB_EMPTY)`, DMA GET == PUT at the end of the last good segment (word
  counts exact): the pusher fetches an IB entry of length 0 between the
  two halves (envytools `dma-pusher.rst`: "An attempt to submit IB entry
  with length zero will raise DMA_PUSHER error of type IB_EMPTY"; the
  slots past the last entry are zero because CHAN_CREATE zeroes the
  ring). One 32-bit `mov` (`pb.h PB_WR32`) has no hang. A BAR1 read-back
  before the kick (nouveau's WRITE_PUT) or a `g84_bar_flush` (0x070000)
  before the kick do not help (nv50.drv's GDI channel, 2026-11-02;
  `docs/toolchain.md` "16-bit code that talks to the GPU").
- Ring 3 can read and write it: the VxD maps the control page (BAR0
  0xc00000 + id·0x2000) for its clients (`IsBadReadPtr/IsBadWritePtr`
  pass), so clients kick by writing IB_PUT directly, without an ioctl
  (2026-11-01).
- A channel takes a kick after every 4096 words (16 KiB of commands)
  without loss, as gl/ does (card B, 2026-11-16; `docs/hw/3d.md`
  "Bandwidth and engine throughput").
- Offsets used: DMA_MGET 0x58/0x5c and IB_GET 0x88 (the pushbuffer wrap
  waits, as nouveau's `nvif_chan_dma_wait` / `nvif_chan_gpfifo_wait`),
  IB_PUT 0x8c, REF 0x48 (the REF_CNT fence).

## Channel teardown

What a channel's destroy waits for, and what the core lock is held for
while it does (the VxD holds the lock with interrupts off), measured with
`nv50tool hold-probe` and `destroy-probe` (`docs/testing.md` 2.3; card B
under Linux, 2026-12-04).

- **A working card.** `nv50_core_init` holds the lock 36 ms, a channel's
  creation 25 ms the first time (its PGRAPH context written through
  PRAMIN, the run-list update and its wait) and 7 ms beside another, an
  idle channel's destroy 2.4 ms (the twice-2-ms idle test). The run-list
  update's wait ends at its first poll.
- **A channel stuck on a semaphore acquire** (nouveau's
  `nv84_fence_sync32` methods on a word nothing releases, 32 K words of
  NOPs behind it): the pusher stops with CACHE1 full (DMA get 0x900 of
  put 0x20100), PGRAPH idle, no interrupt. PFIFO switches away from it:
  a channel created beside it gets its fence in 0.4 ms. Its context save
  kick and its run-list removal take under 1 ms.
- **A context unbind while PGRAPH runs the channel's work** (124 M2MF
  copies of 32 MiB, 814 ms, then a 3D query release into a buffer that
  outlives the channel; destroyed 20 ms after the kick by a destroy that
  waits only for PFIFO): the pusher has fetched everything 150 ms on, the
  context save kick (0x32fc) completes 308 ms later, PGRAPH is idle 0.3
  ms after the destroy returns, and the rest of the job is dropped: its
  last write never lands. The next channel's first work traps in PGRAPH
  (`TRAP_DISPATCH`, a GRCTX read at VA 0, `DMAOBJ_LIMIT`), its fence
  never arrives, PGRAPH stays busy (DISPATCH, RMASK) and that channel's
  context save kick times out after 2 s. Only a new core init (PGRAPH's
  PMC reset) brings PGRAPH back. The same in two runs.

So the drain waits for PGRAPH too (`core/fifo.c` `chan_drain`, the
reclaim's idle test), and CHAN_DESTROY bounds its wait
(`NV50_CHAN_DESTROY_MSEC`, 200 ms, polled with the lock let go between
the polls) and then hands a busy channel to the reclaim (`core/owner.c`),
which destroys it once the GPU is idle on it and tears it down
`NV50_CHAN_MSEC` (10 s) after the handover at the latest, its context
save kick bounded to 200 ms too. Measured that way:

- the stuck channel: CHAN_DESTROY returns after 200 ms with the lock's
  longest hold 0.15 ms; the reclaim's looks every 0.5 s hold it at most
  0.23 ms and tear the channel down 10 s after the handover; the next
  channel's `chan-test` and `fill-test` pass.
- the running job: CHAN_DESTROY returns after 200 ms (the lock's
  longest hold 0.15 ms), the job runs to its end and its last write lands
  594 ms after the call returned, the reclaim destroys the channel 600
  ms after it, and the next channel's `chan-test` and `copy-test` pass.

## PFIFO

- **Run list (0x32ec).** In nouveau's trace reads of 0x32ec return the
  run-list length (0, 1, 2), consistent with rnndb's LEN 11:0; neither
  bit 8 (which nouveau's `nv50_runl_pending` polls) nor bit 12 was ever
  seen set: every commit was done by the first poll (2026-11-01). The
  core polls bit 8 as nouveau does ("Not understood").
- **The PFIFO cache array is at 0x90000 on G92** (nouveau's NV40 path,
  `NV40_PFIFO_CACHE1_METHOD/DATA` at 0x90000 + ptr·8): an injected bad
  method decodes as `CACHE_ERROR ... subc 5 mthd 0100`, the method we
  sent (`nv50tool stress`, 2026-11-01).
- **CACHE_ERROR** is acknowledged and the channel continues; **DMA_PUSHER
  INVALID_CMD** kills the channel (the fence wait returns with a hang
  dump). Both as in the simgpu model, both on the card (`stress`,
  2026-11-01).
- nouveau's own kernel channel logs CACHE_ERRORs as nouveau unbinds
  (`docs/hw/card.md`).

## PGRAPH and context switching

- **nouveau uploads exactly `nv92_ctxprog[]`** (ctxprog.md "Verified on
  the card" item 3): in a complete mmiotrace nouveau writes 0x400324 = 0, then 259
  words to 0x400328, identical in order and value to
  `build/ctxprog/harness --writes`. It does so when kmscube first uses
  PGRAPH, not at bind (the upload follows the "kmscube start" marker),
  2026-11-01.
- **Engine-context word 3 is accepted** (simgpu finding 1 below): 4
  channels with PGRAPH contexts switching for 2 minutes, no trap other
  than the injected ones; 1138 channel re-creates in the 1 h stress run
  (2026-11-01).
- **Two 3D programs draw at the same time without a fault.** `gltest
  scenes` (the OpenGL ICD on channel 3) three times in a row beside 21
  runs of `d3d8test draw` (the Direct3D HAL on channel 2), next to GDI's
  channel 1: 3 x 7040 and 21 x 280 checks, 0 failures, no FAULT line,
  no warning or error in the VxD's log, no fence timeout. Each program
  alone gives the same counts, and their log lines interleave, so the
  two drew at once (the reference VM, card B, 2026-12-01, `docs/testing.md`
  3.3).
- **A PGRAPH trap stalls PGRAPH until it is acknowledged.** Without an
  interrupt handler a 2D DATA_ERROR (0x38, `docs/hw/2d.md`) stalls
  everything until nv50.drv's 2 s wait runs out; the core's FENCE_WAIT
  then acknowledges it in its hang dump and the REF fence arrives at once
  (2026-11-02). With the VxD's interrupt handler the same kind of trap
  costs 9.8 ms in all, mostly the serial log ("Interrupts").
- Trap decodes seen on the card: `gr: DATA_ERROR 00000005 [INVALID_ENUM]
  ... class 502d mthd 02ac data 00000007` (2D OPERATION 7), DATA_ERROR
  0x12 RT_LINEAR_WITH_ZETA, DATA_ERROR 0x34 and 0x38 (2D formats),
  TRAP_TEXTURE TP0 00000009 LINEAR_MISMATCH, TRAP_PROP 00000200
  ZETA_STORAGE_TYPE_MISMATCH, TRAP_M2MF with a VM fault: what triggers
  each is in `docs/hw/2d.md` and `docs/hw/3d.md`. The channel and the
  card stay usable after each.

## VM, TLBs and VA reuse

### TLB flushes

- **GR and PFIFO TLB flushes are enough for VA reuse**: a freed VA reused
  for a new pushbuffer, IB ring or fence page reads the new memory. 76
  BO re-allocations in the 2-minute stress run, 2275 in the 1 h run, all
  verified (2026-11-01). The core flushes VM engine 5 (PFIFO) on every
  channel-VM change, which nouveau never does; whether the card needs it
  is not known ("Not understood"; harmless if not). The full flush rule
  is the "TLB flush" row of "Divergences from nouveau".

### Memory types and compression tags

- System memory through the VM works: aperture 2 PTEs, pinned host pages
  (`sysmem-test`, below).
- **The untyped VRAM heap.** nouveau types VRAM nodes by bank swizzle
  (`mmu/nv50.c nv50_mmu_kind`: 0x01 no swizzle, 0x02 swizzled; "required
  to avoid mixing the two types within a certain range") and refuses a
  kind of the other type (`vmmnv50.c nv50_vmm_valid`). Our heap is all
  type 0x01: `nv50_bo_alloc` accepts the type-0x01 kinds (0x70 and 0x74,
  Mesa's tiled colour kinds; 0x40-0x43 Z32_FLOAT; 0x60-0x63 Z32_S8_X24;
  0x78/0x79 multisampled colour) and refuses the bank-swizzled ones
  (0x18-0x1b zeta, 0x28-0x2b Z24S8) with `NV50_ERR_UNSUPP`. The heap
  stays untyped and Z stays Z32_FLOAT(_S8) (`docs/hw/3d.md`; decision of
  2026-11-10 in `docs/history.md`).
- The texture unit checks a texture's layout against its page's kind:
  block-linear on kind 0 traps (`docs/hw/3d.md`).
- **Compression tags** (`comptag.c`, 2026-11-10): a `vram_heap` of
  granularity 1 over the `rd32(0x100320) + 1` = 4032 cells (first fit as
  `nvkm_mm_head`), one cell per 64 KiB page (SINGLE); the kind decides
  the mode (`nv50_comptag_mode`: 0x78/0x79/0x7c/0x7d and 0x42/0x43/0x62/
  0x63 SINGLE, the rest refused); one mapping per BO; a CPU mapping of a
  compressed BO is refused (the CPU would see raw sectors). What the card
  showed: `docs/hw/3d.md` "Compression".

## Fences

Two fences, from the same per-channel sequence counter:

- **`pb_fence`**: Mesa's 3D-class query release (QUERY_ADDRESS_HIGH/LOW,
  QUERY_SEQUENCE, QUERY_GET `0x1000f010` with SHORT and UNIT_CROP), 5
  words, written to word 0 of the channel's fence page. PGRAPH executes a
  channel's methods in order across subchannels and the query is issued
  at the end of the pipeline, so it covers M2MF, 2D and 3D work; the ROP
  fence (QUERY_GET CROP) makes a render target readable through BAR1
  (3D smoke test, 2026-11-02). In `nvblit` each fence wait took 0 ms
  (2026-11-01).
- **`pb_ref`**: the FIFO method REF_CNT (0x50, any subchannel), 2 words.
  The puller waits for the engine to be idle and then sets the counter,
  which the control area shows at 0x48 (envytools `fifo/puller.rst`
  "Syncing with host: reference counter"; rnndb USER_DMA.REF; nouveau's
  nv10/nv50 fence). No memory write. nv50.drv uses it per GDI operation:
  replacing the 3D QUERY fence by it took a 64x64 fill from 20 to 18 us
  per call (2026-11-02, `docs/hw/2d.md`).

Why not the others: an M2MF-copy fence needs a CPU-written source word
per sequence, which breaks "kick without an ioctl"; a PFIFO semaphore
release (nouveau's kernel `nv84_fence.c`) orders against PFIFO, not
against PGRAPH completion, and nothing in the references says it waits
for the engine to go idle.

Client fence waits are capped at 10 s (since 2026-11-06); nv50.drv's
and the HAL's own waits spin and give up after 2 s with a log line, then
fall back to the core's FENCE_WAIT, which dumps PGRAPH and PFIFO first
(rule 7). That fallback is what found the IB_EMPTY hang above.

## Interrupts

- nv50core.vxd virtualizes the card's INTx (PCI 0x3C; IRQ 11 in the VM)
  with `VPICD_Virtualize_IRQ`, shareable. VPICD accepts it (vmdisp9x had
  given up on this, believing VDD owns every PCI display IRQ). The
  hardware interrupt procedure claims an interrupt only when PMC_INTR
  shows a source, lets `nv50_intr` decode and acknowledge it, then EOIs
  (2026-11-02).
- Test (`gdibench trap`, escape 0x4E38): an invalid 2D OPERATION value (7)
  makes PGRAPH trap; COM1 shows `gr: DATA_ERROR 00000005 [INVALID_ENUM]
  ... class 502d mthd 02ac data 00000007`, the REF fence after it passes,
  acceleration stays on, 9.8 ms in all (mostly the serial log); `gdibench
  check` right after: 0 pixels off (2026-11-02).
- PMC_INTR_EN (0x140) holds only the HARDWARE/SOFTWARE master enables; the
  handler reads NV_PMC_INTR_HOST. An unhandled level-triggered source
  would wedge INTx under VFIO and the PMC has no per-source mask, so the
  core drops the master enable for a source it cannot handle and falls
  back to polling; a PDISPLAY interrupt while the display engine is
  released to the VBIOS is cleared at the engine and counted instead
  (`disp_orphan_intr`), so a DOS box does not cost the GDI and D3D fences
  their interrupts.
- No PNVIO/GPIO interrupt storm was seen in any run.

## Hang dumps (rule 7)

`nv50_dump_hang_state` logs PFIFO and PGRAPH status, the trap decodes
(run read-only), the channel's IB and DMA pointers and the VM fault
record before anything is written; only the VM fault record is
acknowledged, after it is logged. On the card it decoded the injected
faults exactly as nouveau words them, e.g. `fb: trapped write at 1000 on
channel 1 [..] engine 0 [PGRAPH] client 3 [DISPATCH] subclient 5
[M2M_OUT] reason 00000000 [PT_NOT_PRESENT]` with `TRAP_M2MF`, after which
the channel continues (2026-11-01).

## System memory, M2MF and notifiers

- **`sysmem-test`** (2026-11-01): M2MF copies 200704 bytes from pinned
  host memory (IOVA 0x100001000, GPU VA 0x20002000, aperture 2) to VRAM
  and back, 0 wrong words; the GPU fetches a 23-word pushbuffer segment
  from host memory (IOVA 0x100063000) and executes it (64x32 fill and a
  fence), 0 wrong pixels; no DMAR faults.
- **`copy-test`**: 200704 bytes through M2MF in two 128 KiB chunks, 0
  wrong words (2026-11-01).
- **Notifier limit**: the M2MF notifier write (16 bytes at DMA_NOTIFY +
  0x10) ends on the last byte of the 32-byte notifier ctxdma, whose limit
  is start + size - 1 as nouveau writes it. The card raises no
  DMAOBJ_LIMIT fault, so it reads the limit as inclusive, as the model
  and nouveau do and unlike `g80-vm.rst`'s "larger or equal" (`copy-test`,
  2026-11-01; simgpu finding 8).
- M2MF notifiers cannot be turned off (envytools `graph/intro.rst`);
  every channel has the 32-byte notifier ctxdma at fence page + 0x100,
  bound to DMA_NOTIFY like Mesa.
- Transfer rates measured with M2MF, the 2D and the 3D engine
  (VRAM <-> system memory) are in `docs/hw/3d.md` "Bandwidth": M2MF
  writes system memory at 2.7-2.9 GB/s, the 2D engine at 60 MB/s, the 3D
  engine at 0.2 GB/s.

## Instance memory and the VRAM heap

- The instance-memory carve-out is VRAM/16 clamped to 8..16 MiB and to
  BAR3's instance view, at the top of usable VRAM below the VBIOS's last
  1 MiB: 16 MiB at `0x3ef00000` on this card since 2026-11-15 (32 MiB at
  `0x3df00000` before). Objects are placed tail first inside it as
  nouveau places them in its heap; the top did not move, so every object
  keeps its address. In use: 2180 KiB after `nv50tool init` (the fake
  card counts the same), 3.8 MiB in a Windows session (2026-11-15); a
  full carve-out is `NV50_ERR_NOMEM` from `nv50_gpuobj_new`
  (`core/tests/test_bar3.c test_full`: 13 objects of 1 MiB and 223 of
  4 KiB fill it with the engines up).
- BAR3 (32 MiB, `docs/hw/card.md`) is split (`NV50_BAR3_VBE_OFFSET`,
  `core/bar.c nv50_bar_init`, since 2026-11-15):

  | BAR3 | VRAM | Why |
  | --- | --- | --- |
  | [0, 16 MiB) | the carve-out, linearly | instance memory's CPU path after init |
  | [16 MiB, 32 MiB) | [0, 16 MiB) | the VBIOS's VBE alias: every VBE mode's PhysBasePtr is BAR3 + 16 MiB, VRAM 0 while the BARs are linear (`docs/hw/display.md` "Framebuffer address"); a DOS program's linear framebuffer reaches the screen with the core up |

  A BAR3 under 32 MiB keeps all of it for instance memory and has no
  alias. Checked without the card by `core/tests/test_bar3.c` and the
  simgpu phase of `core/tests/sim/test_sim_bringup.c`; on the card
  `nv50tool vbe-fb` finds BAR3 + 16 MiB + x equal to BAR1 + x in 4096 of
  4096 words at six offsets after init (card B), and a DOS program's
  linear-framebuffer mode shows on the screen (`LFBTEST`, test PC), both
  2026-11-15 (`docs/hw/display.md` "Framebuffer address").
  The alias starts at VRAM 0 because the VBE modes scan out from 0: it
  shows the VBIOS's first 256 KiB to a DOS program as the VBIOS's linear
  state does; the core writes only the PTEs, which are in the carve-out.
- Addresses seen: channel 1's instance block at `0x3fbbf000`; our run
  list at `0x3fcdf000` (nouveau's at `0x3fbdf000`); the display engine's
  instance block at `0x3fef0000` (0x610010).
- The VRAM heap runs from max(256 KiB, the BAR1 identity window) to the
  carve-out. The identity window (the scanout window) is a fixed 32 MiB
  (`NV50_BAR1_IDENT_DEFAULT`, 2026-11-15; 16 MiB before): the native
  framebuffer's base at 1 MiB plus three 1920x1200x32 frames (9024 KiB
  each in 64 KiB steps, 27.44 MiB in all), a triple-buffered flip chain
  of the largest native mode; `core/tests/test_native.c test_window`
  checks every mode of the native table against it. Its rows beyond the
  visible screen are where nv50.drv keeps SaveScreenBitmap copies and the
  HAL its flip chains (`docs/hw/2d.md`, `docs/hw/display.md`); on the VBE
  path nv50.drv hands the HAL only its first 16 MiB (`drv16/dd.c
  dd_fb_changed`). With the former 16 MiB window, VRAM 16..32 MiB was the
  bottom of the heap: the first BOs after boot (pushbuffers, the display
  engine's buffers) lived there through every DOS box round trip and VBE
  fallback without harm; rule 6's VBIOS ranges are only the first 256 KiB
  and the last 1 MiB (`docs/hw/card.md`).
- The HAL splits the rest into what Windows sees (GetAvailableVidMem and
  DDCAPS, capped at 256 MB less the window the HAL gets) and a GPU-only
  budget for its own copies, logged as `VRAM budgets: ...`
  (`hal32/surface.c vid_budget_init`). With the 32 MiB window and the
  16 MiB carve-out: 225 MB and 717 MB on the native path (`VRAM budgets:
  225 MB for Windows' surfaces, 717 MB for the GPU's own copies (heap of
  1022 MB usable, window 32 MB, instance memory 16 MB, margin 32 MB)`,
  VM, 2026-11-16); on the VBE path the arithmetic gives 240 MB and
  702 MB (the window's second 16 MiB come out of what Windows sees on
  the native path only). Earlier layouts logged 241 / 701 MB (16 MiB
  window, 32 MiB carve-out, VM, 2026-11-10) and 240 / 686 MB (32 MiB
  window, 32 MiB carve-out, VBE path, test PC, 2026-11-15).

## Stress results

`nv50tool stress` (tools/linux/stress.c, reviewed independently before the
run): fills, blits, M2MF copies and fence bursts on 3 worker channels,
each result verified against a CPU reference, plus channel re-creates, BO
re-allocations and injected faults.

| Run | Result |
| --- | --- |
| `stress 60 1 0` (no faults), 2026-11-01 | 608 rounds, ~8000 fills/blits/M2MF copies/fence bursts plus 33390 fences, 516 full verifications, 103 wraps of the 4 KiB ring, 19 channel re-creates, 38 BO re-allocations; all correct, no DMAR/AER |
| `stress 60 2 1` (faults on), 2026-11-01 | the same plus 25 injected faults, each as expected: 9 CACHE_ERROR (`subc 5 mthd 0100`), 8 DMA_PUSHER INVALID_CMD (channel killed), 8 M2MF writes to VA 0x1000 (`PT_NOT_PRESENT`, TRAP_M2MF, channel continued); workers unaffected |
| **`stress 3600 3 1`, 1 h**, 2026-11-01 | 36404 rounds, 123733 fills, 123002 blits, 122773 M2MF copies, 122803 fence bursts (2028957 fences), 30719 full verifications (1221 Mpx drawn, 3849 MB copied), 6266 wraps of the 4 KiB ring with 15154 waits for the GPU, 1138 channel re-creates, 2275 BO re-allocations, 1517 injected faults (506 CACHE_ERROR, 506 DMA_PUSHER, 505 M2MF VM faults) each handled as intended; the only error lines are those faults' own (10622 `[E]` lines); exit 0, no DMAR/AER (log kept outside the repository). The evidence of the phase 1 gate (`docs/gates.md`) |

Above the core, the GDI soak (`gdibench soak 60`, 2.87 million operations,
`docs/hw/2d.md`) and the DirectDraw and Direct3D card suites run on the
same channels.

## Divergences from nouveau

| What | nouveau | Here | Why |
| --- | --- | --- | --- |
| instance memory | objects anywhere in the VRAM heap (tail first), mapped into the BAR2 VM one by one with LRU eviction | one carve-out at the top of usable VRAM (VRAM/16, 8..16 MiB, ≤ BAR3's lower 16 MiB), same tail placement inside, mapped linearly into BAR3 once at BAR init | simpler CPU access, no eviction; same objects and alignments |
| BAR3's upper half | the BAR2 VM over the whole BAR, for instance objects | BAR3 [16 MiB, 32 MiB) maps VRAM [0, 16 MiB), the VBIOS's VBE alias | every VBE mode's PhysBasePtr is BAR3 + 16 MiB: a DOS program's linear framebuffer must reach the screen (2026-11-15) |
| BAR1 | enabled with an empty VM; buffers mapped later | the scanout window (32 MiB) identity-mapped **before** 0x1708 switches BAR1 to the VM | `docs/design.md` "Take over BAR1": the CPU view of scanout must not change |
| BAR teardown | `nvkm_bar_fini` turns BAR1/BAR3 back to linear | `nv50_core_open` also resets 0x1708/0x170c to 0 when it finds them set, so a Linux tool after a VM session does not read VRAM through the VxD's mappings | 2026-11-08, `docs/hw/card.md` |
| VRAM heap | from 256 KiB | from max(256 KiB, the identity window) | the scanout window (desktop, flip chains, SaveScreenBitmap) is in use |
| VM | one VMM per client, page size chosen per allocation with page_block separation | one VM shared by every channel; fixed windows for 4 KiB (512 MiB..256 GiB) and 64 KiB pages (256 GiB..1 TiB) | `docs/design.md`: no per-process isolation on Win98; windows give page_block's guarantee |
| page tables | freed with their last PTE | kept | 1 MiB per 512 MiB of small-page VA; no PDE churn |
| VRAM types | `nvkm_mm` with type separation | untyped (type 0x01 only) | decision of 2026-11-10 (`docs/history.md`) |
| compression tags | `nvkm_mm` over `rd32(0x100320) + 1` cells, tags per memory object, refcounted across mappings, typed by the caller's `comp` | a `vram_heap` of granularity 1 over the same cells; the kind decides the mode; one mapping per BO, the cell run checked at map time; reading 0x100320 is the only new register access (trace 01) | simpler; `hal32/design.md` (compression), `docs/history/plans/fsaa-compression-plan.md` C1 |
| TLB flush | `nv50_vmm_flush`: engines with an engine context only (GR via `g84_gr_tlb_flush`), BAR for the BAR VMs | GR as nouveau (only while a GR context exists); also VM engine 5 (PFIFO) on every channel-VM change; and one GR flush when a GR context is created on a VM that changed while GR had none (`gr_tlb_stale`, gr.c `grctx_new`) | a freed VA reused for a new pushbuffer/IB ring/fence page was read through PFIFO's and GR's stale TLB entries in simgpu (`core/tests/sim` "VA reuse"); on the card the flushes suffice |
| FIFO/GR init | on first use | eagerly in `nv50_core_init` | one bring-up call |
| PMC resets | every subdev with a reset mask (VP, BSP, CIPHER, MPEG too) | GR and FIFO only | we never use the others |
| PBUS, PTIMER init | `nv50_bus_init`, `nv41_timer_init` | not ported | VBIOS state kept; no PBUS/PTIMER users |
| PNVIO sources | GPIO lines acked; unsubscribed lines stay masked; no I2C handler on nv50 | GPIO as nouveau, the lines that fired masked; I2C/UNK sources that fire masked in their INTR_EN (rnndb `io/pnvio.xml`) | one stray PNVIO source must not cost the PMC master enable |
| unhandled PMC sources (VP, BSP, CIPHER, MPEG) | logged, handler "blocked" in software | logged as an error naming the unit, PMC master enable dropped, fences and traps poll | under VFIO a level-triggered source with no handler wedges INTx, and the PMC has no per-source mask |
| gr init | reads 0x1540 inside | `nv50_core_init` reads it first and refuses (chipset ≠ 0x92 or unit mask ≠ the generated one) before any write at all; `nv50_gr_init` repeats the check before any PGRAPH write | docs/hw/ctxprog.md |
| channel teardown | DRM `nouveau_abi16_chan_fini` → `nouveau_channel_idle` emits a fence and waits, unless the channel was killed | the destroy waits until USER IB_GET = IB_PUT, DMA_GET = DMA_PUT and, while CACHE1 holds the channel, CACHE1 DMA_GET = DMA_PUT (an errored channel: none of it), and PGRAPH not busy, twice 2 ms apart; `nv50_chan_destroy` 10 s with a hang dump on timeout and interrupts serviced from the wait (none for an errored channel), CHAN_DESTROY 200 ms with the lock let go between the polls (PGRAPH alone for an errored channel), then the reclaim ("Channel teardown") | the core does not own the client's pushbuffer, so it cannot emit a fence; a context unbind under running work traps the next channel |
| locking | per-object mutexes and spinlocks | one recursive core lock (`os_lock`), taken by `nv50_intr` and the core entry points | the handler and the main path share register RMWs (0x2500, 0x2600 + id·4, 0x100c90) and `chans[]` |
| debug submit | n/a | `nv50_chan_submit` checks every IB entry lies in the channel's pushbuffer, then writes IB_PUT | api.h SUBMIT |

## How it is checked without the card

| Check | Where | Against |
| --- | --- | --- |
| PDE/PTE fields, PT size codes, apertures, kind table | `core/tests/test_mmu.c` | rnndb `G80_PDE`/`G80_PTE` (generated `nv50_defs.h`), nouveau's kind table |
| contig blocks of a 300-page map at an odd index, 64 KiB pages, unmap, page-size mixing refused, flush engines | `test_mmu.c` | an independent decoder of envytools `memory/g80-vm.rst` |
| instance placement (tail, children head/tail), PRAMIN window moves, wo64 order | `core/tests/test_fifo.c` | nouveau `nvkm_mm`, `nv50_instobj_*_slow`, `nvkm_wo64` |
| RAMHT hash | `test_fifo.c` | nouveau's formula and hand-computed values. **envytools documents no G80 hash** (`docs/hw/fifo/g80-pfifo.rst` is a stub, `puller.rst` describes only the lookup) |
| RAMFC, RAMHT config word, channel table, run list, DMA objects, engine block, PD in the instance block, notifier ctxdma, debug submit validation, two channels and teardown | `test_fifo.c` | rnndb `G80_RAMFC`, `PFIFO.RAMHT`, `CACHE1_IB_CONFIG`, `CACHE1_DMA_FETCH`, `CHAN_TABLE`, `G80_DMAOBJ` fields |
| ctxprog refusal on a 7-TP unit mask, before any PGRAPH write; `nv50_core_init` writes nothing on a unit or chipset mismatch; `force_init` stops at PGRAPH | `test_fifo.c` | docs/hw/ctxprog.md |
| unexpected small-PT size or page shift fails `nv50_vm_pde`; BAR1 PTEs carry the BO kind; non-zero memtype refused | `test_mmu.c` | `vmmnv50.c nv50_vmm_pde`, `nouveau_ttm_io_mem_reserve` |
| GPIO interrupt acked and its line masked with PMC interrupts still on; PBUS fault acked; DISP drops to polling; core lock balanced | `test_fifo.c` | `gpio/nv50.c`, `bus/nv50.c` |
| destroy with unconsumed IB waits the full timeout, then completes | `test_fifo.c` | rule 7 |
| VRAM heap tail/granularity | `core/tests/test_vram.c` | nouveau `core/mm.c` |
| BAR3's split: every page of the BAR3 VM decoded ([0, im_size) the carve-out, BAR3 + 16 MiB + x = VRAM x for x < 16 MiB, the gap of a smaller carve-out unmapped, no alias with a 16 MiB BAR3); instance memory filled to the last page with the engines up: NOMEM, nothing handed back, a channel create refused without a leak, no CPU access through BAR3 at or past im_size | `core/tests/test_bar3.c` | rnndb `G80_PTE`, `g80-vm.rst` contig blocks, `docs/hw/display.md` "Framebuffer address" |
| golden MMIO traces | `core/tests/traces/*.trace`, `make test` | see below |
| integration: init, chan-test, fill-test, copy-test, sysmem-test, three channels, VA reuse; then with the card's 32 MiB BAR3 (512 MiB model): BAR3 + 16 MiB + x read and written as VRAM x, chan-test and fill-test | `core/tests/sim/test_sim_bringup.c` | tools/simgpu (independent model, its BAR window follows the page tables as it walks them); `simgpu_error_count() == 0`, model's ctxprog RAM = `nv92_ctxprog[]`, pixels and bytes read back through BAR1 |
| integration: CACHE_ERROR, DMA_PUSHER, M2MF VM fault decoded and acknowledged; a fence queued with the model stopped lands during destroy; a killed channel is destroyed without waiting and never re-enabled | `core/tests/sim/test_sim_faults.c` | simgpu |

The simgpu integration run (tools/simgpu @ 30868fc, 2026-10-30) passes
with 0 model errors: the fill (184x32 in a 256x64 A8R8G8B8
surface) and the copy (200704 bytes in two 128 KiB chunks) exact, fences
on 3 concurrent channels, VA reuse; the model's review-round checks
(CACHE1 writes taking effect, storage type/compression, class direction,
RAMFC CACHE_INST, RAMHT slot, VM_FAULT enable bits, 2D vertex pairs and
reversed rectangles, RUNAWAY, GR_NOTIFY, CHAN_SETUP) find nothing. It
leaves warnings of two kinds, both settled on the card (findings 1 and 8).

### simgpu warnings and how the card answered

1. **Engine-context word 3** (`SIMGPU_ERR_DOC_AMBIGUOUS`, twice per context
   bind): `fifo/g84.c g84_ectx_bind` writes
   `upper_32_bits(limit) << 24 | lower_32_bits(start)`, so bits 8..23 hold
   start bits and the documented LIMIT_HIGH (31:24) becomes start bits
   24..31: the decoded limit lands far past VRAM. Kept as nouveau writes
   it. **The card accepts it** (4 channels switching PGRAPH contexts for
   2 minutes, 1138 re-creates in an hour, no unexpected trap; 2026-11-01).
   `upper_32_bits(start)` would be the documented encoding.
2. **M2MF notifier at DMA_NOTIFY + 0x10**: every channel gets a 32-byte
   notifier ctxdma bound to DMA_NOTIFY like Mesa; no whole-VA object is
   ever bound to DMA_NOTIFY.
3. **M2MF LAYOUT/FORMAT, 2D DST_LINEAR**: the bring-up checks set
   LAYOUT_IN/OUT = PITCH, FORMAT 0x101 and DST_LINEAR = 1, as Mesa does.
4. **PFIFO/PGRAPH enables**: `nv50_fifo_init` sets 0x2500, 0x3200, 0x3250;
   `nv50_gr_init` sets 0x400500 bit 0 and 0x40008c bit 2 and uploads the
   ctxprog; `g84_gr_tlb_flush` clears 0x400500 bit 0 only around a flush.
5. **IB entry bit 63**: `pushbuf/pb.c` never sets it.
6. **Run list pending (0x32ec bit 8)**: polled as nouveau does; never
   seen set on the card ("PFIFO" above).
7. **HWUNITS**: `nv92_ctxprog_units_ok` masks 0x03ff03ff; the card's
   `f30f00ff` passes.
8. **Access ending on a DMA object's limit byte**: the limit is inclusive
   on the card ("Notifier limit" above).
9. **GR_NOTIFY rule** (NOTIFY followed by a subchannel switch or
   DMA_NOTIFY): the bring-up streams bind DMA_NOTIFY once per class at
   channel setup and never issue NOTIFY.

Model limitations: the PFIFO cache array (0x90000) is not in the model, so
its decoded method/data read 0 there (on the card they decode right); the
model sets no unit status bits in 0x406800 (an M2MF trap decodes as
`[0x40000000]` in the model).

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
`mmt2trace.py srccheck`: every tagged access cites nouveau lines that exist
and contain a register/instance access macro
(`nvkm_rd32/wr32/mask/rd08/wr08/ro32/wo32/wo64` and friends); only for a
BAR0 access cited on a **single** line holding a literal register is the
offset compared (472 of 1974 tagged lines when this was written; the tool
prints the count). It never compares values, order, or instance-memory
offsets; those rest on the line-by-line review of `make gen-traces` diffs
and on the comparison with nouveau's own mmiotrace below. Tags starting
with `ours:` name core code with no nouveau counterpart (the teardown
drain, the PNVIO I2C/UNK masks) and are only counted. After an intended
change: `make gen-traces` and review the diff line by line.

Our instance-memory addresses (carve-out, 64 MiB fake card) differ from
nouveau's, so `M`/`3` lines compare by structure, not by address.

## Comparison with nouveau's trace on the card

Done on 2026-11-01, before any of the core's init ran on the card. nouveau's
side: `ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz` (nouveau binding
the card from vfio-pci, then kmscube; complete, phase marks; a warm card,
so no VBIOS init-script execution in it). Our side: the six golden-trace
steps regenerated for this card with `NV50_TRACE_VRAM_MB=1024
NV50_TRACE_BOOT0=092a80a2 NV50_TRACE_UNITS=f30f00ff
build/core/tests/test_trace` (the committed golden traces keep the 64 MiB
defaults), so VRAM-size-dependent addresses line up. BAR0 writes only,
runs expanded, each step aligned to its best-matching window of nouveau's
trace (channel steps against kmscube's channel 2, our channel relabelled
0x2604 -> 0x2608).

| Step | Our writes | Equal to nouveau | Every remaining difference |
| --- | --- | --- | --- |
| 01 core-early | 8 | 3 | nouveau resets every engine and inits PBUS, PTIMER, display, CRYPT ("PMC resets", "PBUS, PTIMER init" rows); 0x200 = ffffffff, 0x140 = 1, 0x100c90 = 001d07ff identical; 0x100c08 is the flush page's bus address (ours: an IOVA) |
| 02 bar-init | 31 | 27 | ours flushes twice more (BAR1 identity window, instance carve-out: "BAR1" and "instance memory" rows; since 2026-11-15 once more, BAR3's VBE alias); PRAMIN window 0x3fd0/0x3fe0 and 0x1704 = 4003fee0 identical |
| 03 fifo-init | 140 | 137 | 0x200 RMW on a different start value (same bit); run list at 0x3fcdf000 vs 0x3fbdf000 and nouveau's BAR flush before it ("instance memory" row) |
| 04 gr-init | 335 | 335 | none: traps, unit loops, ctxprog upload (259 words), ctxctl, zcull identical in order and value |
| 05 chan-create | 48 | 26 | channel 1 vs 2 and a one-entry run list (nouveau's kernel channel stays in it); instance addresses; our PFIFO VM flushes (0x100c80 = 00050001) and the GR TLB flush at context creation ("TLB flush" row) |
| 06 chan-destroy | 29 | 10 | same structure (stop, g84_ectx_bind via 0x2520/0x32fc, flush, run list commit, unbind); 0x2520 is a masked RMW of the hardware value 003b003b (nouveau never writes it otherwise; the fake reads 0); nouveau resets PGRAPH after its last GR channel ("FIFO/GR init: on first use") |

No difference outside the divergence table and the fake device. Not
compared: reads/polls, instance-memory (M/3) contents beyond structure.

### Taking and comparing a nouveau trace

On the reference host's kernel (7.0.0-42-generic) **mmiotrace through
`cat trace_pipe` loses data silently**: a 1.42M-line
trace had 3701 records cut mid-line with the rest missing and no "Lost N
events" mark (first seen as a context-program upload of 142 of 259 words;
the 142 equal `nv92_ctxprog[]` at their positions, the gaps contiguous at
cut lines). `tools/linux/mmiotrace-nouveau.sh` reads the non-consuming
`trace` file once after the run instead; the kept trace has 0 overrun and
0 dropped events (2026-11-01). Decode with envytools' `demmio` (kernel
mmiotrace; `demmt` is for valgrind-mmt), convert with
`python3 -I tools/gen/mmt2trace.py convert`, compare per step with
`mmt2trace.py compare ... --writes-only --no-mem` after cutting the
section (search for `W0 0040008c`, `W0 00001704`, `W0 0000250c`).

## Known gaps

Limitations of the core as it is; the open points about them are in
`docs/open-points.md`.

- **A channel whose work never ends** is torn down 10 s after its
  CHAN_DESTROY; if PGRAPH still runs its work then, the next channel's
  work traps until a new core init ("Channel teardown"). A dead
  process's channel that never goes idle keeps its slot
  (`core/owner.c`).
- The VRAM heap is untyped (above): bank-swizzled kinds stay refused.

The pushbuffer wrap is fenced: `pb_space` and `pb_kick` wait for the GPU
from DMA_MGET and IB_GET as nouveau does; the 1 h stress run had 6266 ring
wraps and 15154 waits, all correct.

## Missing registers

Registers the generated headers lack, used with nouveau's literal and a
citation (candidates for the rnndb snapshot, `docs/hw/registers.md`):

| Offset | Use | Source |
| --- | --- | --- |
| 0x001900 + 4·i, i < 8 | `nv50_bar_init` | nouveau `bar/nv50.c` (no PBUS range there in the snapshot) |
| 0x00e050..0x00e064 (PNVIO GPIO_INTR_EN_0, GPIO_INTR_0, I2C_INTR_EN, I2C_INTR, UNK_INTR_EN, UNK_INTR) | `pnvio_intr` | rnndb `io/pnvio.xml` (PNVIO not in the generated selection); nouveau `gpio/nv50.c` for 0xe050/0xe054 |
| 0x402ca8, 0x402cc0 | zcull setup | nouveau `gr/nv50.c nv50_gr_init` |
| 0x090000 + 8·i, 0x090004 + 8·i | PFIFO cache method/data on CACHE_ERROR (confirmed on the card) | nouveau `fifo/regsnv04.h` NV40_PFIFO_CACHE1_METHOD/DATA |
| 0x406804..0x406810, 0x405004..0x40501c (some) | trap detail words printed by `nv50_gr_trap_handler` | nouveau `gr/nv50.c` |
| channel + 0x200 (PD), + 0x20 (engine context) | structure offsets | envytools `g80-vm.rst`, nouveau `mmu/g84.c`, `fifo/g84.c` |

## Not understood

- 0x32ec: which bit means "run list update pending" (nouveau's bit 8 or
  rnndb's layout with LEN 11:0 and an unknown bit 12); never seen set
  (`docs/hw/registers.md`).
- Whether the card invalidates PFIFO's TLB on a channel switch (nouveau
  never flushes VM engine 5); the core's extra flush is harmless if it
  does.
- What REF_CNT's wait for idle at every kick costs against the 3D
  QUERY_GET fence for 2D copies: not measured on the card.
- Where the fast GDI path's per-operation cost (about 18-20 us of CPU
  time per back-to-back small fill) goes: the kick, the BAR1 writes or the
  GPU (`docs/hw/2d.md`).
