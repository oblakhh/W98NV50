# simgpu: a G92 device model for hardware-free tests

`tools/simgpu/` is a software model of the GeForce GTS 250 (G92, NV92,
Tesla) as the core sees it through BAR0, BAR1 and BAR3. `core/os/sim_os.c`
implements `core/os/os.h` on top of it so that the real core code runs
unmodified against the model; `make test`'s integration tests
(`core/tests/sim/`) do that. The model is Linux-only test infrastructure
(`build/libsimgpu.a`, built by `make`); it is never built for Windows and
is not subject to the Open Watcom rules. This file is its reference: the
independence rule, the API, what is modelled and from which source, and
its tests.

Everything the model knows about the hardware is **from documentation
and source, not checked against the card**: the card's own behaviour is
in `docs/hw/`, and where the two disagree the card is right.

Contents: Why it exists, and the independence rule; Files; API as
implemented; What is modelled, and how faithfully; Not modelled; NVIDIA
class headers; Where the model follows nouveau or Mesa; Disagreements
between the sources; What the core port should expect from the model;
Tests.

## Why it exists, and the independence rule

The core encodes hardware structures the way nouveau does. The model
decodes them the way envytools' hardware documentation
(`ref/envytools/docs/hw/`) and rnndb (the committed snapshot
`core/hw/gen/rnndb/` and the generated `core/hw/nv50_*.h`) describe them.
A disagreement between the two is a bug in one of them. The model was
written without reading the project's `core/*.c`. Where the documentation
is silent, the model follows nouveau or Mesa, and the code says so at that
spot (`model follows nouveau here: <file:function>, no independent
source`). Those spots are listed below. Where the model had to choose
without any source, the comment says "model's assumption" or "model's
reading", and those are listed too.

Register offsets and fields come from the generated headers. The model
contains no hard-coded offset that has a generated name. The exceptions
are structure offsets the generated headers do not name: the G84
page-directory offset 0x200 and the PGRAPH engine-context slot 0x20
(both from `g80-vm.rst`), and the PFB `VM_FAULT_DATA` register
(rnndb names it, but the generated header does not export it, so the model
uses `NV_PFB_MMU_VM_FAULT + 4`).

## Files

| File | What |
| --- | --- |
| `simgpu.h` | the API: the functions and structures of the API note the model was written against (not in the repository), plus the additions below |
| `sg_internal.h` | state shared by the model's files |
| `simgpu.c` | create/destroy, BAR0 dispatch, PMC, PBUS, PTIMER, PFB, PROM, PMEM window, virtual time, events |
| `vm.c` | physical VRAM/sysram, DMA objects, page tables, TLBs, VM faults, BAR windows |
| `fifo.c` | PFIFO: channel table, playlist, RAMFC, USER areas, DMA pusher, puller, RAMHT, semaphores |
| `gr.c` | PGRAPH: registers, ctxprog storage, context binding check, M2MF, 2D, 3D query, notifiers |
| `tests/sgt.h` | test fixture: builds page tables, DMA objects, RAMFC, RAMHT, playlist, IB ring and pushbuffers by hand |
| `tests/test_simgpu_*.c` | the model's own tests (run by `make test`) |

## API as implemented

`simgpu.h` is the API's reference: the functions and structures of the
original API note keep their signatures. The additions:

- `SIMGPU_EV_WARN` (appended to `enum simgpu_ev`): a valid use of something
  the model does not implement, or input that falls where the sources
  disagree. It does not count as an error. `simgpu_warn_count()` returns
  the number of these events.
- `enum simgpu_err`: the `a` code of every ERROR/WARN event.
- FAULT events: `a` = `NV_G80_VM_FAULT_*` reason;
  `b` = VM engine | client << 8 | subclient << 16 | write << 24;
  `c`/`d` = logical address bits 0..31 / 32..39. Every fault is also an
  ERROR event (`SIMGPU_ERR_VM_FAULT`) and is counted.
- `simgpu_last_error()` and `simgpu_set_log()` (stderr: 0 silent,
  1 errors (the default), 2 errors and warnings).
- `simgpu_set_rom()`: the PROM image. The default is 512 bytes with the
  0x55 0xaa signature, length 1 and a zero checksum.
- `simgpu_set_vbios_reserved()`: the rule-6 ranges (default 256 KiB at the
  head of VRAM and 1 MiB at the tail).
- `simgpu_time_ns()`, `simgpu_advance()`, `simgpu_set_time_step()`:
  virtual time. Each MMIO access costs 1000 ns by default, and each
  delivered method costs 32 ns.
- `simgpu_ctxprog()`: the uploaded ctxprog code RAM, so a sim_os test can
  compare it with `nv92_ctxprog[]`.
- Config defaults (any field 0): chipset 0x92, 64 MiB VRAM, HWUNITS
  0x130f00ff, BAR1 256 MiB, BAR3 16 MiB. Two notes on these:
  - HWUNITS 0x130f00ff is 0x030f00ff (the G92 maxima, from
    `docs/hw/ctxprog.md`) plus bit 28. rnndb `HWUNITS_0.UNK28` says "Not
    setting bit 28 causes the card to die". It is the only bit any source
    documents as always set.
  - BAR3 16 MiB is the documented minimum (`bars.rst`: "at least 16MB ...
    set via straps"). No source in ref/ gives the GTS 250's actual BAR3 size.

Semantics worth knowing:

- **Autorun.** With autorun on, every `simgpu_rd32`/`wr32`/`rd08`/`wr08`
  first runs pending work, then performs the access, then runs again.
  A CPU poll therefore sees progress, and a blocked semaphore acquire is
  retried.
- **`simgpu_step(budget)`** returns the number of methods it delivered,
  but at least 1 if it made any other progress (an IB entry fetched, a
  header decoded). It returns 0 when nothing can run.
- **CPU writes through the BAR windows are plain memory stores.** The
  model cannot see them, so the rule-6 check only covers GPU-side writes:
  PRAMIN, engines, and RAMFC saves.

## What is modelled, and how faithfully

| Area | Modelled | Source |
| --- | --- | --- |
| PMC | `ID` (CHIPSET field only; DEVICE_ID, STEPPING, FOUNDRY 0: no source gives the GTS 250's), `ENABLE` (disabling PFIFO/PGRAPH resets them, and while disabled their MMIO is an error), `INTR_HOST` (bits 0-30 = engine lines, bit 31 software, writable), `INTR_EN_HOST` (HARDWARE/SOFTWARE masters), `INTR_LN_HOST` (0 = line active), the INTx level | pmc.rst, rnndb pmc.xml |
| PBUS | `INTR`/`INTR_EN` (w1c), `INTR_USER0_TRIGGER` raises `INTR.USER`, `HWUNITS_0`, `HOST_MEM` PMEM/CHAN/BAR1/BAR3 | rnndb pbus.xml |
| PTIMER | 64-bit time with low 5 bits 0, `TIME_LOW`/`TIME_HIGH` readable and writable, `ALARM` interrupt when TIME_LOW passes it, `INTR`/`INTR_EN` | ptimer.rst |
| PFB | `MEM_AMOUNT` (rnndb layout), `MMU.TLB_FLUSH` (per VM engine, trigger reads back 0), `MMU.VM_FAULT`/`VM_FAULT_DATA` fault record | g80-vm.rst, rnndb g80_pfb.xml; record format from nouveau |
| PFIFO_FLUSH | `FLUSH_CTRL` completes at once | rnndb |
| PROM | read-only image at 0x300000 | rnndb nv_mmio.xml via nv50_regs_extra.h |
| PMEM | 1 MiB window at 0x700000, position and target from `HOST_MEM.PMEM`; VRAM or registered sysram; 8- and 32-bit | rnndb pbus.xml |
| VM | DMA objects (all of g80-vm.rst's fields decoded; target, base, limit, RO override applied), G84 page directory at channel + 0x200, 4 KiB pages with PT_SIZE limits, 64 KiB pages, contig blocks, VRAM/SYSRAM targets, read-only pages, the 32-bit VRAM address rule, faults with the rnndb G80_VM_FAULT reasons | g80-vm.rst, rnndb g80_vm.xml |
| TLBs | one direct-mapped 1024-entry TLB per VM engine (PGRAPH 0, PFIFO 5, BAR 6, SEMAPHORE_BG 0xc); translations are cached and stay stale until `TLB_FLUSH` for that engine (or eviction). DMA objects are latched when bound (g80-vm.rst: "Most engines cache the most recently bound DMA object") | g80-vm.rst |
| BAR windows | MODE VRAM = linear onto VRAM, pages past VRAM are PROT_NONE. MODE DMAOBJ = each 4 KiB page is mmap'ed MAP_FIXED onto the VRAM memfd at the address the BAR channel's DMA object and page tables give; unmapped pages are PROT_NONE, read-only PTEs are PROT_READ. The windows are rebuilt (only the changed runs) when `HOST_MEM.CHAN` (WHICH=BAR), `BAR1` or `BAR3` is written, or the BAR engine's TLB is flushed. Page-table edits without one of these stay invisible | bars.rst, rnndb pbus.xml, g80-vm.rst |
| PFIFO channels | `CHAN_TABLE` (G84 layout): the RAMFC is loaded on ENABLE 0→1 and saved back on ENABLE 1→0 or an address change; the playlist (`PLAYLIST`, `PLAYLIST_LEN`); round-robin scheduling of enabled, loaded playlist channels; `KICK_CHANNEL`; the CACHE1 registers that hold channel state read back and write the current channel's state (the channel PFIFO worked on last, including one that failed before making progress); other CACHE1 writes are stored with a warning | rnndb g80_pfifo.xml; playlist entry and kick from nouveau |
| RAMFC | IB_PUT/GET, DMA_PUT/GET/MGET (+HIGH), DMA_STATE, METHOD_COUNT, DCOUNT, DMA_FETCH.IB_ENABLE, SUBROUTINE, DMA_INSTANCE, DMA_LIMIT, IB_ADDRESS/IB_CONFIG.ORDER, ENGINE, PULL1, ACQUIRE_VALUE, SEMAPHORE, REF, SLI, RAMHT, SEMAPHORE_ADDRESS/SEQUENCE, CHAN_INST | rnndb G80_RAMFC |
| USER areas | channels 1..126 at 0xc00000 + 0x2000·chid: DMA_PUT (not in IB mode), DMA_GET, REF, DMA_PUT_HIGH write shadow, DMA_CGET, DMA_MGET(+HIGH read shadow), DMA_GET_HIGH, IB_GET, IB_PUT | dma-pusher.rst "Channel control area", rnndb USER_DMA |
| DMA pusher | IB mode and NV4-style DMA mode, implemented from dma-pusher.rst's pre-GF100 pseudocode: increasing, non-increasing, long non-increasing (IB), SLI conditional, old jump, jump, call, return; NON_MAIN/MGET; all six DMA_PUSHER error types | dma-pusher.rst |
| Puller | OBJECT through RAMHT, methods 0x180..0x1fc translated through RAMHT, SOFTWARE-engine subchannels → CACHE_ERROR, REF_CNT, new- and old-style semaphores (release, acquire EQUAL/GEQUAL with blocking and retry from SEMAPHORE_BG, all G80:GF100 error subtypes), NOTIFY_INTR, WRCACHE_FLUSH and YIELD (no-ops), INVALID_MTHD for 0..0xfc methods the G84 puller does not know | puller.rst |
| PGRAPH | `INTR`/`INTR_EN`/`TRAP`/`TRAP_EN` (w1c), `DATA_ERROR`, `TRAPPED_ADDR/DATA`, `STATUS` (always idle), `CTXCTL_INDEX`/`CTXCTL_DATA` code upload (512 words), `CTXCTL_CUR`, `FIFO.CONTROL.PULL`, `DEBUG_3.HW_CONTEXT_SWITCH` | rnndb pgraph.xml, envydis ctx.c |
| Context binding | on a PGRAPH channel switch: a ctxprog must have been uploaded, the DMA object at channel + 0x20 must exist, cover at least a page, and (VRAM) start outside VBIOS-owned VRAM. Automatic switching off gives `INTR.CONTEXT_SWITCH`. The ctxprog is not run | g80-vm.rst (slot 0x20), pgraph.xml |
| Objects | class = first 16 bits of the object (puller.rst); G92 classes per nouveau's g84 list; others → `ILLEGAL_CLASS` | puller.rst, nouveau |
| Common methods | NOP, NOTIFY (WRITE / WRITE_AND_AWAKEN, written after the next method; one pending NOTIFY per PGRAPH context; NOTIFY followed by NOTIFY (DOUBLE_NOTIFY), DMA_NOTIFY, an object bind or a subchannel switch is an error and drops it), DMA_NOTIFY and every 0x180..0x1fc DMA slot (classes 2/3/0x3d, NULL 0x30, others DATA_ERROR INVALID_OBJECT) | graph/intro.rst |
| M2MF 0x5039 | pitch-to-pitch copies, any pitches, lines across pages, M2MF notifier at notify + 0x10, LINE_LENGTH > PITCH data errors, faults → TRAP M2MF | rnndb nv_m2mf.xml, intro.rst; trigger from Mesa |
| 2D 0x502d | solid RECTANGLES and 1:1 (or point-sampled scaled) blits on pitch-linear BGRA8 / BGRX8 / B5G6R5 (A8R8G8B8, X8R8G8B8, R5G6B5), clip rectangle, OPERATION SRCCOPY and pattern-free ROPs, overlapping blits, faults → TRAP PROP | rnndb g80_2d.xml; NVIDIA cl502d.h (triggers, DMA_DST/DMA_SRC); exclusive second vertex: assumption |
| 3D 0x8297 | QUERY_GET writes: TYPE QUERY/COUNTER, SHORT, INTR → `INTR.QUERY`; values other than QUERY/ZERO read 0 | rnndb g80_3d.xml |
| Errors | every class in `enum simgpu_err`, each with the interrupt the hardware documents | — |

### Interrupts and halts (model choices)

- **VM faults.** A fault latches the six-word PFB record (the first fault
  only, until acknowledged) and is reported to the engine that made the
  access, as g80-vm.rst says. That engine raises its own error:
  - PFIFO: `DMA_PUSHER` MEM_FAULT, or `SEMAPHORE` MEM_FAULT;
  - PGRAPH: `TRAP` for the unit (DISPATCH, M2MF or PROP), if enabled in `TRAP_EN`.

  A fault raises no PMC line of its own; nouveau also handles PFB faults
  through the engines' interrupt bits.
- **PFIFO errors halt the channel** until the host clears the PFIFO `INTR`
  bit (`DMA_PUSHER`, `CACHE_ERROR` or `SEMAPHORE`). When it does, the model
  drops the rest of the failing pushbuffer segment (pusher errors) or the
  failing method (puller errors). That an ack alone resumes the channel is a
  model choice; a driver can instead repair state first through the CACHE1
  registers (e.g. IB_GET = IB_PUT, METHOD_COUNT = 0, DMA_STATE = 0, as
  nouveau's `nvkm/engine/fifo/nv04.c` DMA_PUSHER handler does), and the
  model applies those writes to the channel.
- **Runaway command streams.** One `simgpu_step`/autorun call stops after
  4 × budget + 4096 command-stream steps; that is a
  `SIMGPU_ERR_RUNAWAY` ERROR, and the channel that did most of the work is
  halted until it is reloaded through the channel table (rule 7: hangs
  must be loud; a pushbuffer that jumps to itself no longer spins).
- **PGRAPH errors stall PGRAPH** while `ILLEGAL_MTHD`, `ILLEGAL_CLASS`,
  `DOUBLE_NOTIFY`, `CONTEXT_SWITCH`, `DATA_ERROR` or `TRAP` is pending in
  `INTR`. The stalled method stays in the pushbuffer. `NOTIFY`, `QUERY`,
  `SYNC` and `BUFFER_NOTIFY` do not stall.
- **PFIFO runs channels only** with `CACHES.REASSIGN`,
  `CACHE1.PUSH0.ACCESS` and `CACHE1.PULL0.ACCESS` set. This is the
  model's reading of those names; nouveau's `nv50_fifo_init` sets all three.
- **PGRAPH takes methods only** with `FIFO.CONTROL.PULL` set ("Enables
  executing commands incoming through DISPATCH_CMD").
- **CHAN_TABLE.PENDING** reads 1 while the channel has unprocessed work,
  or IB_PUT was written while the channel was unloaded. This is the
  model's reading of the name.

## Not modelled

- Executing the ctxprog, context save/restore contents, and the context
  size.
- 3D rendering, compute, shaders, textures, and any QUERY counter except
  QUERY/ZERO.
- `QUERY_GET` MODE SYNC (a warning, then ignored).
- Blocklinear surfaces and blocklinear M2MF; M2MF FORMAT other than 1/1.
- 2D shapes other than rectangles, DRAW_POINT16, SIFC, patterns, colour
  keys, BLEND/SRCCOPY_AND/PREMULT operations, format conversion, and the
  bilinear filter (the model point-samples instead, with a warning).
- Storage types and compression. Data is stored linear and uncompressed.
  Every GPU access whose resolved storage type (the PTE's, or the DMA
  object's unless it is 0x7f "use VM") is not PITCH, or whose compression
  is not NONE, gives a `SIMGPU_ERR_UNMODELLED` warning; a BAR window
  rebuild that maps such pages gives one warning per rebuild.
- Supervisor-only checks, encryption, partition cycles, P2P targets.
- PEEPHOLE, VRAM_HIDE, big-endian mode, and the PFIFO endianness switch.
- BAR pages that target system memory. They stay PROT_NONE and raise
  `SIMGPU_ERR_BAR_MAP`.
- The PIO channel 0, the PFIFO CACHE (methods execute immediately),
  timeslices, acquire timeouts (`ACQUIRE_TIMEOUT` is ignored), and
  engines other than PGRAPH (their objects bind with a warning, and their
  methods are recorded only).
- PDISPLAY, VGA, I2C, GPIO and clocks. PDISPLAY is plain register storage.
- PTIMER clock programming. Time is virtual nanoseconds.
- Strict mode flags only offsets outside every modelled unit. Inside the
  PMC, PBUS, PFIFO, PTIMER, PFB, PGRAPH and PDISPLAY ranges, registers
  without behaviour are plain storage.

## NVIDIA class headers

nouveau's tree carries NVIDIA-authored class headers
(`ref/linux/drivers/gpu/drm/nouveau/include/nvhw/class/`). They are
interface definitions from NVIDIA, not nouveau driver logic, so the model
cites them as a source of their own. Methods named `SET_*` there are state;
the others are actions:

- `cl5039.h` (M2MF): BUFFER_NOTIFY is the only action besides
  NO_OPERATION, so a write to it starts the transfer. TYPE WRITE_ONLY 0 /
  WRITE_THEN_AWAKEN 1 (the model raises `INTR.BUFFER_NOTIFY` for 1).
  FORMAT IN/OUT "ONE".
- `cl502d.h` (2D): PIXELS_FROM_MEMORY_SRC_Y0_INT (0x8dc) starts a blit;
  RENDER_SOLID_PRIM_POINT_Y(j) submits a vertex; SET_DST_CONTEXT_DMA 0x184,
  SET_SRC_CONTEXT_DMA 0x188.
- `cl826f.h` (channel): SEMAPHORED_OPERATION 2:0, payload SEMAPHOREC.

## Where the model follows nouveau or Mesa (no independent source)

| Spot | What | Followed |
| --- | --- | --- |
| `vm.c:record_fault`, `simgpu.c` (VM_FAULT write) | six-word VM fault record selected by `VM_FAULT.INDEX`, its word layout, and the PENDING-write acknowledge (g80-vm.rst "VM faults" is "todo") | nouveau `nvkm/subdev/fb/nv50.c:nv50_fb_intr` |
| `fifo.c:ramht_lookup` | RAMHT hash (XOR-fold of the handle; the chid term is 0 for per-channel RAMHTs), entry format `{handle, engine << 20 \| offset >> 4}`, context 0 = empty, linear probing | nouveau `nvkm/core/ramht.c:nvkm_ramht_hash`, `nvkm_ramht_update`, `nvkm_ramht_insert` |
| `fifo.c:playlist_commit` | playlist entry = one 32-bit channel id | nouveau `nvkm/engine/fifo/nv50.c:nv50_runl_insert_chan`, `nv50_runl_commit` |
| `fifo.c:chan_table_write` | the bind (address, no enable) then start/stop (ENABLE mask) write pattern the model must accept | nouveau `fifo/g84.c:g84_chan_bind`, `fifo/nv50.c:nv50_chan_start/stop` |
| `fifo.c:sg_fifo_wr` (KICK_CHANNEL) | writing a channel descriptor unloads the engines' context; reads back the written value (nouveau waits for != 0xffffffff) | nouveau `fifo/g84.c:g84_ectx_bind` |
| `gr.c:sg_gr_bind` | the classes G92 PGRAPH accepts: 0x30, 0x502d, 0x5039, 0x50c0, 0x8297 (0x50c0 is not in the rnndb snapshot) | nouveau `engine/gr/g84.c:g84_gr` sclass |
| `gr.c:blit` | DU_DX etc. are 32.32 fixed point with INT the high word (the trigger itself is settled by cl502d.h, below) | Mesa `nv50/nv50_surface.c:nv50_blit_eng2d` |
| `vm.c:record_fault` | VM_FAULT bits 0-10 must be set for a meaningful record (warning if not) | nouveau `subdev/fb/nv50.c:nv50_fb_init`, `fb/g84.c` (0x001d07ff) |

### Spots with no source at all (model's assumption)

| Spot | Assumption |
| --- | --- |
| `gr.c:fill_rect` | DRAW_SHAPE RECTANGLES: each pair of submitted vertices spans `[x0,x1) x [y0,y1)`. That every DRAW_POINT32_Y(j) write submits a vertex is NVIDIA's cl502d.h (RENDER_SOLID_PRIM_POINT_Y is an action, POINT_SET_X state); that the second vertex is exclusive is in no source (the author's recollection of xf86-video-nouveau, not in ref/); the card agrees: `nv50tool fill-test` reads every pixel of its 256x64 buffer back with the corner (x1, y1) exclusive, 0 wrong pixels (card A, 2026-11-01). A reversed rectangle draws nothing, with a warning. Writing DRAW_SHAPE restarts the vertex count. |
| `gr.c:clip` | 2D operations are clipped to DST_WIDTH/HEIGHT as well as to the clip rectangle. |
| `gr.c:blit` | Scaled point sampling: CORNER samples at src + i·du, CENTER at src + (i + ½)·du. Source pixels outside the source surface read 0 (with a warning). |
| `gr.c:m2mf_exec` | If no DMA_NOTIFY is bound, the M2MF notifier is skipped with a warning. |
| `gr.c:sg_gr_method` | DOUBLE_NOTIFY drops the pending notifier (intro.rst: "XXX: what state is changed?"). |
| `gr.c:query_get` | Alignment checks: 4 bytes for SHORT, 16 for the full report (DATA_ERROR INVALID_ADDRESS_ALIGNMENT). |
| `gr.c:sg_gr_ready` | The engine-context checks themselves: "at least a page", start outside VBIOS VRAM; a paged context gives only a warning. |
| `simgpu.c:simgpu_create` | Boot `PMC_ENABLE` = PFIFO, PGRAPH, PTIMER, PFB, PDISPLAY. |
| `simgpu.c` PBUS | `INTR_USER0_TRIGGER` raises `INTR.USER` (read from the names). |
| `fifo.c` | CHAN_TABLE.PENDING meaning, the scheduler's enable conditions, and the halt/resume behaviour above. |
| `vm.c` | TLB size and eviction (a real TLB may evict, which also ends staleness). |

## Disagreements between the sources

| Topic | envytools docs | rnndb | nouveau (where looked) | Model |
| --- | --- | --- | --- | --- |
| IB entry SIZE / bit 63 | dma-pusher.rst prose: SIZE = word-1 bits 10-30, bit 31 (entry bit 63) NO_PREFETCH "(probably)". The same file's pseudocode uses `entry >> 42 & 0x3fffff` (22 bits incl. 63) | `IB_ENTRY` G80:GF100: SIZE 63:42; NO_PREFETCH only GF100- | `nvif/chan506f.c` sets bit 63 for no_prefetch (per docs/hw/registers.md, not re-read here) | rnndb: bit 63 is a SIZE bit; a set bit 63 gives a warning (and a huge length) |
| PTE target 1 | g80-vm.rst: "invalid, do not use" | `G80_PTE.TARGET` 1 = P2P | — | rejected: `SIMGPU_ERR_BAD_TARGET` + fault |
| DMA object limit | g80-vm.rst: fault if base+offset "larger or equal" to the limit (exclusive), but the tag limit in the same section is inclusive (`<=`) | just LIMIT | writes size - 1 (inclusive) everywhere | inclusive (the last valid byte) |
| DMA object word 3 bits 8..23 | not described (bits 0-7 base high, 24-31 limit high) | EXTRA: START_HIGH 7:0, LIMIT_HIGH 31:24 only | the engine-context entry writes `upper_32_bits(limit) << 24 \| lower_32_bits(start)` into this word (docs/hw/ctxprog.md; `fifo/g84.c:g84_ectx_bind`) | decoded as documented; a warning is raised. With nouveau's value, LIMIT_HIGH becomes start bits 24-31, so the documented limit lands far past VRAM |
| PMC_ID | pmc.rst: GPU id bits 20-27, bits 28-31 "???" | CHIPSET 28:20, FOUNDRY 31:29 | — | rnndb (same value for 0x92) |
| PLAYLIST_LEN "pending" | — | G84+: LEN 11:0, UNK8 at bit 12 | `nv50_runl_pending()` polls bit 8 (0x100), also for G84 | the update is instant; both bits read 0 (so the model cannot catch a missing wait) |
| 2D DMA_SRC/DMA_DST | graph/2d/intro.rst: 0x184 DMA_SRC, 0x188 DMA_DST, both marked [XXX] | 0x184 DMA_DST, 0x188 DMA_SRC | NVIDIA cl502d.h: SET_DST_CONTEXT_DMA 0x184, SET_SRC_CONTEXT_DMA 0x188 | rnndb (settled by cl502d.h) |
| SEMAPHORE_TRIGGER | puller.rst: operation = bits 0-2; its pseudocode tests `param == 2` and writes `param` as the release value, while its prose says the release writes semaphore_sequence | ACTION 3:0 | NVIDIA cl826f.h: SEMAPHORED_OPERATION 2:0 (ACQUIRE 1, RELEASE 2, ACQ_GEQ 4), payload SEMAPHOREC | `op = param & 7`; the release writes SEMAPHORE_SEQUENCE (settled by cl826f.h: the .rst pseudocode is a typo) |
| MEM_AMOUNT | — | bit 0 = size bit 32, 31:12 in place | `(r & 0xff) << 32 \| (r & 0xffffff00)` | rnndb (identical for real sizes; already noted in nv50_regs_extra.h) |
| RAMHT SEARCH | — | SEARCH 16/32/64/128, SEARCH_FULL | always SEARCH_FULL | probes that many entries (full table with SEARCH_FULL) |
| ctxprog size | envydis/ctx.c: "PC has 9 valid bits ... max. 512 insns" | — | `ctxprog_max = 512` | agree: 512 |

## What the core port should expect from the model

These follow from the documentation reading above. When the core trips
one of them, the core or the model is wrong, and the table above says
which source each side follows.

- PFIFO only runs with `0x2500` REASSIGN, `0x3200` PUSH0 and `0x3250` PULL0
  set. PGRAPH only takes methods with `0x400500` bit 0 and `0x40008c`
  HW_CONTEXT_SWITCH set, and after a ctxprog upload.
- RAMFC must carry CHAN_INST (0x98), DMA_INSTANCE (0x48), RAMHT (0x80),
  IB_ADDRESS/IB_CONFIG and DMA_FETCH.IB_ENABLE.
- nouveau's engine-context entry (word 3) raises a `SIMGPU_ERR_DOC_AMBIGUOUS`
  warning, not an error.
- M2MF needs `LAYOUT_IN`/`LAYOUT_OUT` = PITCH and `FORMAT` 0x101. M2MF
  writes its notifier at DMA_NOTIFY + 0x10. A DMA_NOTIFY bound to a
  whole-VA object therefore writes at VA 0x10, which faults unless VA 0
  is mapped.
- 2D needs `DST_LINEAR` (and `SRC_LINEAR`) = 1.
- BAR windows change only after `0x1704`/`0x1708`/`0x170c` writes or a
  `0x100c80` flush of engine 6.
- Engine TLBs are stale until `0x100c80` is written for that engine.

## Tests

`make test` runs four test programs. They do not use the core. Each
builds its hardware structures by hand (`tests/sgt.h`) and checks the
model's behaviour.

| Program | Covers |
| --- | --- |
| `test_simgpu_mmio` | identity registers, PROM (incl. a rejected NULL image), PTIMER determinism and the alarm interrupt, the PMC/PBUS interrupt line (hardware and software enables, `INTR_LN_HOST`), the PRAMIN window (move, bytes, sysram, rule 6, out of range), PMC_ENABLE reset, strict mode, events |
| `test_simgpu_vm` | 4K/64K pages, contig blocks, DMA object base/limit/RO, PTE RO, sysram targets, page-crossing accesses, every fault reason, the PFB fault record read the nouveau way, stale per-engine TLBs until a flush, 32M/64M/128M page-table sizes, the NO_SNOOP target, storage-type/compression and class-direction warnings, the inclusive limit byte, zero-length accesses, the VM_FAULT enable-bit warning, BAR1/BAR3: linear before configuration, page remapping with writes checked in physical VRAM, PROT_NONE/PROT_READ pages (checked by SIGSEGV in a child process), stale until the BAR TLB flush, back to linear |
| `test_simgpu_fifo` | every command form incl. SLI conditional and NON_MAIN/MGET, RAMFC save/reload, IB_PUT while unloaded, playlist and puller gating, autorun off with `simgpu_step` budgets, all pusher errors (IB_EMPTY, INVALID_CMD, INVALID_MTHD, MEM_FAULT) with halt and resume, RAMHT miss, empty subchannel, SOFTWARE-engine bind, binding all three classes, ILLEGAL_CLASS stall, semaphores (new/old release, GEQUAL/EQUAL acquire blocking and resuming, NOTIFY_INTR to the INTx line, the four error subtypes), NV4-style DMA mode with call/return/jumps, a two-channel playlist, an IB ring that wraps, method-number wrap, a driver-style recovery through CACHE1 writes, an IB fault that leaves IB_GET, CACHE1 naming a channel that failed first, the runaway bound |
| `test_simgpu_gr` | ctxprog upload and the 512-word limit, missing ctxprog, missing or misplaced engine context, nouveau's word-3 quirk, CONTEXT_SWITCH, kick, FIFO pull gating, NOTIFY/DOUBLE_NOTIFY/no notify object, NOTIFY followed by a subchannel switch or DMA_NOTIFY, a non-DMA object in a DMA slot, M2MF copies (pitches, notifier, page-crossing line, BUFFER_NOTIFY, data errors, TRAP), 2D fills (BGRA8 and B5G6R5, clipping, ROP xor, vertex pairs from any POINT32 index, a reversed rectangle), blits (1:1 and overlapping), the query fence word, full reports, alignment, TRAP, rule 6 through an engine |

All four programs run clean under ASan/UBSan, leak detection included
(2026-10-24). `ASAN_OPTIONS=handle_segv=0` is needed so that the PROT_NONE
probe child dies by the signal the VM test expects:

    F="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -std=c99 \
       -D_GNU_SOURCE -DNV50_HOST_LINUX=1 -Icore/include -Icore -Itools/simgpu"
    gcc $F tools/simgpu/*.c tools/simgpu/tests/test_simgpu_vm.c -o build/asan_simgpu_vm && \
        ASAN_OPTIONS=handle_segv=0 build/asan_simgpu_vm

Set `SGT_LOG=2` in the environment to see the model's errors and warnings
while the tests run.
