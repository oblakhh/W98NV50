# The GPU core: design

The technical reference for `core/`, the portable C that owns the card:
what the core holds, the bring-up order, memory, buffer objects,
channels and their teardown, fences, interrupts, and how the core is
checked without the card. It is for whoever changes `core/` or writes a
client of it. The ioctl API is `include/nv50core/api.h` and
`docs/architecture.md` section 3, the display engine is
`disp/design.md`, the VBIOS interpreter `bios/README.md`. The VxD's side
(loading, the request path, processes and reclaim, settings, the fan,
the log ring) is `vxd/design.md`, summarised in `docs/architecture.md`
2.7 to 2.10. What the card does, as measured, is `docs/hw/`:
`docs/hw/bringup.md` has what is ported from nouveau and every
divergence. The files are listed in `README.md`.

## 1. The device

One `struct nv50_core` (`core/include/nv50core/core.h`) holds the whole
device: BAR mappings, the VRAM heap, instance memory, the shared GPU VM,
the BAR VMs, 32 channel slots, the BO list, the display state and the fan.
The core's files are listed in `core/README.md`, the VxD's around it in
`vxd/README.md`.

At load the VxD reads the settings, opens the device (`nv50_core_open`:
finds the card, maps BAR0/1/3, reads BOOT0 and the VRAM size, and
refuses a chipset other than 0x92 before its first write) and starts
the fan. The engines are initialised on the first request that needs them
(BO_ALLOC, CHAN_CREATE, MODE_LIST, MODE_SET), so a failed init is logged
and readable back, and GET_INFO stays free of side effects.
The VxD's own side (loading and lifetime, the request path, interrupts,
timers, processes and reclaim, the settings and registry switches, the
log, the fan, the mini-VDD, write-combining) is described in full in
`vxd/design.md`. This document is the reference for the portable
core as the VxD hosts it. `vxd/design.md` section 5 to 2.10 summarise
the VxD's services and point there.

## 2. Bring-up order

`nv50_core_init` (`core/bar.c`) follows nouveau's `nvkm_device_init` for
what the driver uses, with nouveau's register order inside each step
(`docs/hw/bringup.md` lists every divergence):

| Step | Function | What |
| --- | --- | --- |
| card check | `nv50_core_check` (gr.c) | chipset 0x92 and the context program generated for the live 0x1540, refused when it fails a sanity check, before any write and outside the core lock |
| PMC reset | `nv50_mc_reset` (intr.c) | GR, then FIFO |
| interrupts | `nv50_intr_init` | hook the IRQ, rearm PMC |
| PMC enable | `nv50_mc_init` | every unit on |
| VRAM heap | `nv50_vram_init` (bo.c) | heap over the usable VRAM. Compression tag pool (`comptag.c`) |
| instance memory | `nv50_instmem_init` | carve-out at the top of usable VRAM |
| FB | `nv50_fb_init` (intr.c) | sysmem flush page, VM trap configuration |
| GPU VM | `nv50_mmu_init` (mmu.c) | the one VM every channel shares |
| BAR VMs | `nv50_bar_init` (bar.c) | BAR3 over instance memory, BAR1 with the scanout identity window, the BAR channel |
| PFIFO | `nv50_fifo_init` (fifo.c) | PFIFO and the run list |
| PGRAPH | `nv50_gr_init` (gr.c) | the context program the card check generated with the port of nouveau's generator (`grctx_nv50.c`), for the card's chipset and unit mask |

`vxd/ioctl.c ensure_ready` then maps the scanout window into the GPU VM
(`nv50_scanout_map`). nouveau initialises FIFO and GR lazily. The core does
both eagerly. The PMC resets touch only GR and FIFO.

### 2.1 The steps and nouveau's

nouveau's `engine/device/base.c nvkm_device_init`, for what we use:

| Step | Our function | nouveau |
| --- | --- | --- |
| card check, reads only | `nv50_core_check` (gr.c) | ours: chipset 0x92, then `nv50_grctx_init` and `nv50_grctx_fill` (`gr/ctxnv50.c`, ported) on the live 0x1540 before the first write, where nouveau runs them in `nv50_gr_init` and at each channel (`docs/hw/ctxprog.md` "The generator in the core"). Refuses with nothing written unless `force_init` (`nv50tool --force`), which still stops at PGRAPH |
| PMC reset of GR, then FIFO | `nv50_mc_reset` (intr.c) | initial `nvkm_device_fini` → `core/subdev.c nvkm_subdev_fini` → `mc/base.c nvkm_mc_reset`, masks from `mc/g84.c g84_mc_reset` (0x00201000, 0x100), reverse layout order |
| interrupts rearmed | `nv50_intr_init` | `core/intr.c nvkm_intr_rearm` → `mc/nv04.c nv04_mc_intr_rearm` (0x140 = 1) |
| PMC_ENABLE = everything | `nv50_mc_init` | `mc/nv50.c nv50_mc_init` |
| VRAM heap | `nv50_vram_init` (bo.c) | `fb/ramnv50.c nv50_ram_ctor` reservations (256 KiB head, 1 MiB tail) |
| instance memory | `nv50_instmem_init` | `instmem/nv50.c` (see divergences) |
| FB | `nv50_fb_init` | `fb/base.c nvkm_fb_init`: sysmem flush page (0x100c08), `fb/nv50.c nv50_fb_init` 0x100c90 = 0x001d07ff (`fb/g84.c`) |
| shared GPU VM | `nv50_mmu_init` | client VMM, `mmu/vmm.c nvkm_vmm_ctor` (40 bits) |
| BAR VMs | `nv50_bar_init` | `bar/nv50.c nv50_bar_oneinit`, `nv50_bar_bar2_init`, `bar/base.c nvkm_bar_init` → `nv50_bar_bar1_init`, `nv50_bar_init`. Flush `bar/g84.c g84_bar_flush` |
| PFIFO | `nv50_fifo_init` | `fifo/nv50.c nv50_fifo_init` + `nv50_runl_update` |
| PGRAPH | `nv50_gr_init` | `gr/nv50.c nv50_gr_init`, `gr/ctxnv50.c nv50_grctx_init` (docs/hw/ctxprog.md) |

nouveau initialises FIFO and GR lazily (first channel, first graphics
object). We do both eagerly at the end of init. The order of the register
writes inside each step is nouveau's. In the VxD the bring-up runs on the
first client request (CHAN_CREATE or MODE_LIST), not at load.

## 3. Memory

**The BARs.** BAR0 is 16 MiB of MMIO, BAR1 is the 256 MiB CPU window onto
VRAM, BAR3 is the 32 MiB instance-memory window (`docs/hw/basics.md`,
`lspci`): its lower 16 MiB the carve-out, its upper 16 MiB VRAM
[0, 16 MiB), the alias where every VBE mode's PhysBasePtr points, as in
the BARs' linear mode (`docs/hw/display.md` "Framebuffer address"). The VxD maps all three once with `_MapPhysToLinear`. VMM never
unmaps them. BAR1 and BAR3 run through their own GPU page tables once
`nv50_bar_init` programs them, as nouveau's `bar/nv50.c` does.

**VRAM layout** (1 GiB card, `core/bo.c nv50_vram_init`, `core/instmem.c`):

```
 0          256 KiB    1 MiB                32 MiB                       991 MiB  1023 MiB  1 GiB
 |  VBIOS   |          | native desktop ... |  VRAM heap (first fit,      | instance | VBIOS |
 | (rule 6) |          | flip chains,       |  untyped): every BO         | memory   | tail  |
 |          |          | off-screen GDI     |                             | 32 MiB   | 1 MiB |
 |<------ scanout window: BAR1 [0, 32 MiB) identity, GPU VA fb_gpu ----->|
 VBE desktop starts at 0
```

- **What the VBIOS owns** (rule 6): the first 256 KiB (VGA planes, font,
  the VBIOS's EVO instance block) and the last 1 MiB, nouveau's
  `rsvd_head`/`rsvd_tail` (`core/bar.c VRAM_RSVD_HEAD/TAIL`). The heap,
  instance memory and the native framebuffer stay out of both.
  `nv50_disp_set_mode` refuses a framebuffer below `vram_rsvd_head`.
- **The scanout window.** `[0, bar1_ident)` is identity-mapped in BAR1
  before `0x1708` switches BAR1 to its VM, so the CPU's view of the VBE
  framebuffer does not change when the core takes the card over.
  `bar1_ident` is a fixed 32 MiB
  (`NV50_BAR1_IDENT_DEFAULT`): the native base (1 MiB) plus three
  1920x1200x32 frames, a triple-buffered flip chain of the largest native
  mode (`core/tests/test_native.c test_window` checks every mode). The
  window is also mapped into the GPU VM at `fb_gpu` with 64 KiB pages, so
  the 2D engine can draw on the screen. It holds the desktop (at VRAM 0 on
  the VBE path, at 1 MiB in a native mode, API 5), DirectDraw flip chains
  and nv50.drv's SaveScreenBitmap copies. On the VBE path nv50.drv hands
  the HAL only the window's first 16 MiB for chains (`drv16/dd.c
  dd_fb_changed`: a flip there moves the VGA CRTC start, untested past
  16 MiB, `docs/open-points.md` "DirectDraw and Direct3D").
- **The VRAM heap** (`core/vram.c`) is a first-fit allocator with
  free-list coalescing and 4 KiB granularity (`vram_alloc` from the head,
  `vram_alloc_tail` from the tail). It is **untyped** by design: all
  of it is what nouveau calls type 0x01, "no bank swizzle". Kinds of that
  type (pitch-linear, tiled colour 0x70, the multisampled colour kinds,
  Z32_FLOAT 0x40+ms, Z32_FLOAT_S8 0x60+ms, Z24_S8 0x20+ms) are accepted. The bank-swizzled
  kinds Mesa uses for Z16 and Z24S8 are refused (`core/bo.c`).
- **Instance memory** (`core/instmem.c`): page tables, RAMHT, RAMFC, DMA
  objects and PGRAPH contexts live in one carve-out at the top of usable
  VRAM, VRAM/16 clamped to 8..16 MiB and to BAR3's lower 16 MiB (16 MiB
  on this card), sub-allocated tail-first like nouveau's `nvkm_mm`, and
  mapped linearly into BAR3 once. A full carve-out is an allocation
  failure. Before BAR3 is up, accesses go through the PRAMIN
  window at 0x700000 (`nv50_instobj_*_slow`).

**The 256 MiB Windows-facing cap.** Windows sees at most 256 MiB of video
memory (Win98 software misreads large sizes and runs out of address
space). nv50.drv writes `min(VRAM, 0x10000000)` into the
DirectDraw shared block (`drv16/dd.c dd_refresh`, `vramSize`). The HAL
reports that total less the scanout window to DirectDraw
(`hal32/surface.c vid_total`). The GPU itself uses all its VRAM through
its page tables: the HAL's GPU-only copies (texture copies, render-target
shadows, Z companions, the 3D context's buffers) have their own budget
(`vid_gpu_used` against `vid_budget_init`'s figure, about 700 MiB on the
1 GiB card). The cap is a constant in `drv16/dd.c`, not a setting.

**GPU virtual memory** (`core/mmu.c`, nouveau's `vmmnv50.c`). One 40-bit VM
is shared by every channel: there is no per-process isolation on Win98,
and one VM keeps every buffer at one address for every client. VA 0 to
512 MiB stays unmapped. 4 KiB pages live in the window 512 MiB to 256 GiB
(`NV50_VM_SMALL_BASE`), 64 KiB pages from 256 GiB to 1 TiB
(`NV50_VM_LARGE_BASE`), so the two sizes never share a page-directory
block. VRAM BOs of 64 KiB or more get 64 KiB pages and 64 KiB alignment,
everything else 4 KiB pages. The PTE carries the aperture (0 VRAM, 2 host
snooped), the kind (storage type: pitch-linear or block-linear, sample
layout) and, for compressed BOs, the compression mode and the first tag
cell. Page tables are allocated full-size and kept once made. The TLB
flush covers GR (while a context exists) and PFIFO on every channel-VM
change (`nv50_vm_flush`).

**Compression** (`core/comptag.c`). The tag pool is
`NV_PFB_COMP_MAX_TAG + 1` cells. A BO allocated with
`NV50_BO_FLAG_COMPRESS` gets `(size >> 16) * comp` cells in one run and
compressed PTEs, when its kind has a compressed form
(`nv50_comptag_mode`: the 4x/8x multisampled colour kinds 0x78, 0x79,
0x7c, 0x7d and the 4x/8x Z32 and Z32_S8 kinds). VRAM, 64 KiB or more, never
CPU-mapped. No free cells: the BO maps uncompressed and the log says so.
The HAL compresses 4x/8x 32-bit colour shadows and 4x/8x Z buffers and
companions.

**System memory** (`NV50_BO_DOMAIN_SYSMEM`). `os_pinned_alloc` asks
`_PageAllocate(PG_SYS, PAGEFIXED | PAGECONTIG)`. The core maps only
physically contiguous system memory, at aperture 2 in the GPU VM. The HAL
uses it for the 16-bit Z buffer's staging buffer and twin, the OpenGL ICD
for its read-back buffer (`gl/design.md` section 3).

**How ring 3 gets pointers.** On Win9x, what a VxD maps with
`_MapPhysToLinear` or allocates with `_PageAllocate(PG_SYS)` lies in the
system arena, readable and writable from ring 3 in every process. The core
hands clients linear addresses in the `*_lin` fields of api.h: `bar1_lin`
(the BAR1 mapping), `cpu_lin = bar1_lin + bar1_off` for a CPU-mapped BO
(BAR1 VM: the 224 MiB above the identity window are a VA heap for
`NV50_BO_FLAG_CPU_MAP` BOs, so CPU access is not limited to the first
256 MiB of VRAM), `pb_lin`/`ib_lin`/`fence_lin` (the channel's buffers,
core-owned VRAM BOs mapped the same way), `ctrl_lin` (the channel's
control page inside the BAR0 mapping) and `curs_lin` (the cursor
channel's user page). nv50.drv puts DPMI selectors over them. The HAL uses
them as flat pointers. The VxD makes BAR1 write-combining
(`vxd/design.md` section 12).

## 4. Buffer objects

`nv50_bo_alloc` (`core/bo.c`) takes a size, an alignment (default 4 KiB),
a domain, a layout and tile mode, a PTE kind (`memtype`) and flags
(`CPU_MAP`, `ZERO`, `CONTIG`, `COMPRESS`). It allocates from the heap (or
pinned memory), maps the BO into the GPU VM and, with `CPU_MAP`, into the
BAR1 VM, and returns a handle, the GPU address, the CPU address and the
VRAM offset. Handles are never reused. `BO_FREE` can defer the free to a
fence-page sequence on a channel (`pending_free_*`, reaped by
`nv50_bo_reap`). nv50.drv and the HAL wait on their own fences first and
free at once. Kernel BOs (a channel's pushbuffer, IB ring and fence page)
cannot be freed by a client. `nv50_bo_describe_va` names the BO behind a
faulting address in the trap log.

## 5. Channels

Channels run in indirect-buffer (IB) mode, the G84+ scheme
(`core/fifo.c`, nouveau's `fifo/nv50.c` and `g84.c`). `nv50_chan_create`
allocates three core-owned VRAM BOs (pushbuffer ring, default 256 KiB, IB
ring, default 512 entries of 8 bytes, a 4 KiB fence page), a 64 KiB
instance block that joins the shared VM, the RAMFC and RAMHT, binds the
channel, starts it and updates the run list. Then it adds the objects
every client gets:

| RAMHT handle | Object |
| --- | --- |
| `0xbeef0010` `DMA_VRAM`, `0xbeef0011` `DMA_GART` | `DMA_IN_MEMORY` (class 0x3d) objects over the whole GPU VA, what Mesa's screen binds to its framebuffer/GART slots |
| `0xbeef0012` `NOTIFY` | a 32-byte notifier ctxdma at fence page + 0x100 (M2MF notifiers cannot be turned off) |
| `0xbeef0000` M2MF | class 0x5039, subchannel 0 |
| `0xbeef0001` 2D | class 0x502d (NV50_2D), subchannel 1 |
| `0xbeef0002` 3D | class 0x8297 (G84_3D, "NV84_3D"), subchannel 2, with its PGRAPH context |

Handles and subchannels are shared by every client (`pushbuf/nv50_classes.h`,
api.h `NV50_SUBCH_*`). The client emits the binds (`pb_nv50_hwctx`).
Each channel's control area is its 8 KiB page in BAR0 at
`0xc00000 + chid * 0x2000`. IB_PUT at +0x8c, IB_GET at +0x88, the
reference counter at +0x48. A client writes methods into its mapped
pushbuffer, appends an IB entry and writes IB_PUT itself
(`pushbuf/pb.c pb_kick`): no ioctl per submission. `SUBMIT` exists as a
debug path that checks every IB entry lies in the channel's pushbuffer.

Channel ids run from 1 to 31 (`NV50_MAX_CHANNELS`). A running system has
two:

| Channel | Owner | Client type | Pushbuffer |
| --- | --- | --- | --- |
| GDI | nv50.drv, created at Enable | `NV50_CLIENT_GDI` | 64 KiB (one 16-bit selector), 512 IB entries |
| DirectDraw | nv50hal.dll, created by the first `DriverInit` and kept in nv50.drv's shared block. **one for all processes**, and Direct3D runs on it too | `NV50_CLIENT_DDRAW` | 256 KiB, 512 IB entries |

Direct3D has no channel of its own (`NV50_CLIENT_D3D` exists in api.h but
is unused): rendering, render-target copies and DirectDraw's blits stay in
one order without fences between channels, and Win98 games run one
context at a time. Contexts share the channel's 3D state. The HAL emits
what a context needs when it draws. `nv50tool` and test tools use
`NV50_CLIENT_TOOL`. `NV50_CLIENT_GL` is nv50gl.dll's (`docs/architecture.md` section 4.4,
`gl/design.md`): one channel per process
that uses OpenGL, the only kind a process owns (`CHAN_OWN`, `vxd/design.md` section 5).
The client type names the channel in the VxD's log and the hang dump.

`nv50_chan_destroy` drains the channel first (IB_GET = IB_PUT, DMA_GET =
DMA_PUT, up to 10 s with a hang dump on timeout), then follows nouveau's
teardown. A PFIFO `DMA_PUSHER` error kills only the offending channel
(`nv50_chan_kill`, nouveau's `nvkm_chan_error`): traps reset the channel,
not the machine.

## 6. Channel teardown

What a channel's destroy waits for, and what the core lock is held for
while it does (the VxD holds the lock with interrupts off), measured with
`nv50tool hold-probe` and `destroy-probe` (`docs/testing.md` 2.3, card B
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
  outlives the channel, destroyed 20 ms after the kick by a destroy that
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
  longest hold 0.15 ms. The reclaim's looks every 0.5 s hold it at most
  0.23 ms and tear the channel down 10 s after the handover. The next
  channel's `chan-test` and `fill-test` pass.
- the running job: CHAN_DESTROY returns after 200 ms (the lock's
  longest hold 0.15 ms), the job runs to its end and its last write lands
  594 ms after the call returned, the reclaim destroys the channel 600
  ms after it, and the next channel's `chan-test` and `copy-test` pass.

## 7. Fences

The pushbuffer library offers two fences (`pushbuf/pb.h`), both counting
from the same per-channel sequence:

- **`pb_ref`**, the FIFO's reference counter: the `REF_CNT` method makes
  the puller wait until the engine is idle and then sets the counter,
  which the control page shows at +0x48. Two words, no memory write, no 3D
  query. **nv50.drv and nv50hal.dll end every kick with it** and poll the
  control page (`pb_ref_passed`, an uncached read of about 1.3 us).
- **`pb_fence`**, Mesa's screen fence: the 3D class's
  `QUERY_ADDRESS`/`QUERY_SEQUENCE`/`QUERY_GET` with `SHORT`
  (`NV50_FENCE_QUERY_GET` = 0x1000f010) writes the sequence to word 0 of
  the channel's fence page at the end of the pipeline. `nv50tool`, the
  stress test and the Linux test runners use it, and the core's
  `FENCE_WAIT` reads that page (`core/fence.c`).

Both rest on PGRAPH executing a channel's methods in order across
subchannels. Every kick ending in `REF_CNT` drains the GPU once per kick.
`hal32/design.md` section 27 "Costs that stay, and why" keeps the
measurements and why it stays.

**Hangs are loud** (rule 7). `nv50_fence_wait` spins, then polls in
100 us steps, runs the interrupt handler itself when there is no IRQ, and
on a timeout or an errored channel calls `nv50_dump_hang_state` before
anything else. The dump (`core/intr.c`), all under the core lock and
read-only except the VM fault acknowledge:

- PMC: `INTR`, `INTR_EN`, `ENABLE`
- PFIFO: `INTR`, `INTR_EN`, `CACHES`, `CACHE1_PUSH1` (the channel PFIFO
  holds), `PULL0`, the CACHE1 DMA get/put, IB get/put, DMA state with the
  decoded error, `DMA_PUSH`, the playlist.
- the channel: its table entry, USER IB_GET/IB_PUT and the software put,
  `ERRORED`.
- PGRAPH (`nv50_gr_dump`): `STATUS` decoded, `VSTATUS_0..2`, `INTR`
  decoded with the context, channel, trapped address/data and class, and
  the trap decoders run read-only.
- PFB: `VM_FAULT` and the decoded fault (which BO, kind, compression).

The client side keeps the same rule: nv50.drv and the HAL poll REF for
about 2 s, then issue a 50 ms `FENCE_WAIT` on the fence page for a value
that never comes, purely to make the core write the dump to the log, and
switch their acceleration off for good (`drv16/accel.c long_wait`,
`hal32/blt.c chan_wait`). `FENCE_WAIT` from a client is capped at 10 s.

## 8. Interrupts

Legacy INTx only (Win98 has no MSI). `os_irq_hook` virtualises the line
through VPICD as a shared IRQ. If VPICD refuses, the core polls from its
waits. `nv50_intr` (nouveau's `nvkm_intr`) unarms PMC, reads the pending
sources and runs the handlers in nouveau's order: GR (traps and errors
decoded and acknowledged), FB (VM faults), TIMER, FIFO (cache errors,
DMA pusher errors, semaphores), PNVIO (GPIO lines acked and masked), BUS,
and DISP once the display engine is ours (`nv50_disp_intr`: errors
recorded, vblanks acked, supervisor requests left pending for the
supervisor). Every source must be cleared or a level-triggered INTx
wedges. A source without a handler is logged with its unit's name and
drops the PMC master enable, after which fences and traps poll. Fence
waits do not sleep on the interrupt. They spin.

**Locking and timers.** One recursive lock (`os_lock`: `pushfd; cli` on
the single-CPU Win98, a recursive mutex on Linux) serialises the handler
and the core's entry points. The VxD runs two VMM global time-outs: the
fan curve every 500 ms (`FAN_TICK_MS`) and, while the native display is
ours, the display supervisor every 20 ms (`vxd_disp_tick_start`).

## 9. How it is checked without the card

| Check | Where | Against |
| --- | --- | --- |
| PDE/PTE fields, PT size codes, apertures, kind table | `core/tests/test_mmu.c` | rnndb `G80_PDE`/`G80_PTE` (generated `nv50_defs.h`), nouveau's kind table |
| contig blocks of a 300-page map at an odd index, 64 KiB pages, unmap, page-size mixing refused, flush engines | `test_mmu.c` | an independent decoder of envytools `memory/g80-vm.rst` |
| instance placement (tail, children head/tail), PRAMIN window moves, wo64 order | `core/tests/test_fifo.c` | nouveau `nvkm_mm`, `nv50_instobj_*_slow`, `nvkm_wo64` |
| RAMHT hash | `test_fifo.c` | nouveau's formula and hand-computed values. **envytools documents no G80 hash** (`docs/hw/fifo/g80-pfifo.rst` is a stub, `puller.rst` describes only the lookup) |
| RAMFC, RAMHT config word, channel table, run list, DMA objects, engine block, PD in the instance block, notifier ctxdma, debug submit validation, two channels and teardown | `test_fifo.c` | rnndb `G80_RAMFC`, `PFIFO.RAMHT`, `CACHE1_IB_CONFIG`, `CACHE1_DMA_FETCH`, `CHAN_TABLE`, `G80_DMAOBJ` fields |
| the generated program uploaded and a channel's context written as nouveau's for both confirmed masks, generated once per mask. A mask no card has runs unconfirmed. Refusal of a mask without a TPC or a partition before any PGRAPH write. `nv50_core_init` writes nothing on a refused mask or chipset. `force_init` stops at PGRAPH | `test_fifo.c` | the reference programs of `core/tests/ctxprog/`, docs/hw/ctxprog.md |
| unexpected small-PT size or page shift fails `nv50_vm_pde`. BAR1 PTEs carry the BO kind. Non-zero memtype refused | `test_mmu.c` | `vmmnv50.c nv50_vmm_pde`, `nouveau_ttm_io_mem_reserve` |
| GPIO interrupt acked and its line masked with PMC interrupts still on. PBUS fault acked. DISP drops to polling. Core lock balanced | `test_fifo.c` | `gpio/nv50.c`, `bus/nv50.c` |
| destroy with unconsumed IB waits the full timeout, then completes | `test_fifo.c` | rule 7 |
| VRAM heap tail/granularity | `core/tests/test_vram.c` | nouveau `core/mm.c` |
| BAR3's split: every page of the BAR3 VM decoded ([0, im_size) the carve-out, BAR3 + 16 MiB + x = VRAM x for x < 16 MiB, the gap of a smaller carve-out unmapped, no alias with a 16 MiB BAR3). Instance memory filled to the last page with the engines up: NOMEM, nothing handed back, a channel create refused without a leak, no CPU access through BAR3 at or past im_size | `core/tests/test_bar3.c` | rnndb `G80_PTE`, `g80-vm.rst` contig blocks, `docs/hw/display.md` "Framebuffer address" |
| golden MMIO traces | `core/tests/traces/*.trace`, `make test` | section 10 |
| integration: init, chan-test, fill-test, copy-test, sysmem-test, three channels, VA reuse. Then with the card's 32 MiB BAR3 (512 MiB model): BAR3 + 16 MiB + x read and written as VRAM x, chan-test and fill-test | `core/tests/sim/test_sim_bringup.c` | tools/simgpu (independent model, its BAR window follows the page tables as it walks them). `simgpu_error_count() == 0`, model's ctxprog RAM = `nv92_tpc8_ctxprog[]`, pixels and bytes read back through BAR1 |
| integration: CACHE_ERROR, DMA_PUSHER, M2MF VM fault decoded and acknowledged. A fence queued with the model stopped lands during destroy. A killed channel is destroyed without waiting and never re-enabled | `core/tests/sim/test_sim_faults.c` | simgpu |

The simgpu integration run (tools/simgpu, 2026-10-30) passes
with 0 model errors: the fill (184x32 in a 256x64 A8R8G8B8
surface) and the copy (200704 bytes in two 128 KiB chunks) exact, fences
on 3 concurrent channels, VA reuse. The model's review-round checks
(CACHE1 writes taking effect, storage type/compression, class direction,
RAMFC CACHE_INST, RAMHT slot, VM_FAULT enable bits, 2D vertex pairs and
reversed rectangles, RUNAWAY, GR_NOTIFY, CHAN_SETUP) find nothing. It
leaves warnings of two kinds, both settled on the card (findings 1 and 8).

## 10. Golden traces

`core/tests/test_trace.c` runs each bring-up step against the fake OS layer
(`core/tests/fake_os.c`: array-backed BAR0, polls complete at once, not a
device model) and records every BAR0 access, every PRAMIN and BAR3
instance-memory access, with the `NV_SRC` tag that was current.
`tools/gen/mmt2trace.py` normalises them. `make test` fails if they differ
from `core/tests/traces/`:

| File | Step |
| --- | --- |
| `01-core-early.trace` | PMC resets, intr rearm, PMC_ENABLE, FB init |
| `02-bar-init.trace` | `nv50_bar_init` |
| `03-fifo-init.trace` | `nv50_fifo_init` |
| `04-gr-init.trace` | `nv50_gr_init` (ctxprog upload is 259 `W0 00400328` lines) |
| `05-chan-create.trace` | `nv50_chan_create` incl. objects and context |
| `06-chan-destroy.trace` | `nv50_chan_destroy` |

`core/tests/traces/nv92-tpc7/` holds the same six steps with the GeForce 8800
GT's BOOT0 (`092880a2`) and 0x1540 (`f30f007f`): the TPC 7 trap enables
are absent, the upload is 240 `W0 00400328` lines and the context
image is that program's (`docs/hw/ctxprog.md` "Confirmed masks"). The
two sets together pin the sequences of both confirmed masks: a change
for one mask shows in its own set only.

Format (docstring of `mmt2trace.py`): `W0/R0` BAR0, `WM/RM` VRAM through
PRAMIN (address = VRAM address), `W1`, `W3` BAR windows. `xN` runs of
equal writes, `pN` runs of (low, high) pairs (PTEs, PDEs). `# file:line`
the nouveau line. When `ref/linux` exists, `make test` also runs
`mmt2trace.py srccheck`: every tagged access cites nouveau lines that exist
and contain a register/instance access macro
(`nvkm_rd32/wr32/mask/rd08/wr08/ro32/wo32/wo64` and friends). Only for a
BAR0 access cited on a **single** line holding a literal register is the
offset compared (472 of 1974 tagged lines when this was written, the tool
prints the count). It never compares values, order, or instance-memory
offsets. Those rest on the line-by-line review of `make gen-traces` diffs
and on the comparison with nouveau's own mmiotrace below. Tags starting
with `ours:` name core code with no nouveau counterpart (the teardown
drain, the PNVIO I2C/UNK masks) and are only counted. After an intended
change: `make gen-traces` and review the diff line by line.

Our instance-memory addresses (carve-out, 64 MiB fake card) differ from
nouveau's, so `M`/`3` lines compare by structure, not by address.
