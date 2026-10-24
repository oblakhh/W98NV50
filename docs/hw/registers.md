# Register and method definitions

Everything in this note is **from source, unverified on hardware** (2026-10-24).
It records where the core's register knowledge comes from, not what the card
has been seen to do; findings from the card go in `STATUS.md`.

## Where the definitions come from

| File | What | How it is made |
| --- | --- | --- |
| `core/hw/nv50_regs.h` | G92 MMIO registers (BAR0 offsets): PMC, PBUS, PPEEPHOLE, PTIMER, PFB, PFIFO, PFIFO_FLUSH, USER_DMA, PGRAPH (incl. TPC/MP), PDISPLAY interrupt registers | generated |
| `core/hw/nv50_2d.h`, `nv50_3d.h`, `nv50_m2mf.h` | methods of classes 0x502d, 0x8297, 0x5039 | generated |
| `core/hw/nv50_defs.h` | shared enums and bitsets (surface/zeta formats, storage types, VM enums, clock gating), the IB entry layout, RAMFC, DMA object, PDE/PTE, query report | generated |
| `core/hw/nv50_regs_extra.h` | PROM and PMEM windows, the Tesla chipset test, nouveau's VRAM size decoding | hand-written, every entry cited |
| `pushbuf/nv50_classes.h` | class ids (aliases of the generated ones), RAMHT handles, the fence `QUERY_GET` word | hand-written on top of the generated headers |

The generator is `core/hw/gen/gen_regs.py`, a self-contained Python 3
re-implementation of the part of envytools' `rnn.c` + `headergen.c` these
files use. Its input is `core/hw/gen/rnndb/`: verbatim copies of the 23
envytools rnndb files the outputs need (the `<import>` closure of
`ROOT_FILES` in the generator), envytools' build-generated `nvchipsets.xml`,
and envytools' `COPYING`. `core/hw/gen/rnndb/SNAPSHOT` names the commit
(f102b82381f3f11cee113d16374c87091db039d9) and the sha256 of every file. The
rnndb licence and author list (`copyright.xml`, MIT) is repeated in every
generated header.

Variant selection: chipset `G92` everywhere; for the class headers also
obj-class `G80_2D`, `G84_3D` (0x8297) and `G80_M2MF`. G92 uses 0x8297 and
not 0x5097: nouveau `nvkm/engine/device/base.c` `nv92_chipset` uses
`g84_gr_new`, whose class list (`nvkm/engine/gr/g84.c` `g84_gr`) offers
`G82_TESLA` 0x8297 (`include/nvif/class.h`); `NV50_TESLA` 0x5097 is only in
`gr/nv50.c` (chipset 0x50).

### Naming

Every macro is `<P>_<rnndb path>` with the path's names joined by `_`;
rnndb's own variant prefix is dropped because each header holds one variant.
`<P>` is `NV` for `nv50_regs.h`/`nv50_defs.h` and `NV50_2D`, `NV50_3D`,
`NV50_M2MF` for the class headers (the method prefixes Mesa uses, so method
names mostly read the same as in Mesa). Suffixes as in envytools' headergen:
`(i0, ...)` indexed, `__ESIZE`, `__LEN`, `__MASK`, `__SHIFT`, `__SHR`,
`_<VALUE>` already shifted into position, single-bit fields as their mask.
Examples: rnndb `PFIFO.CACHE1.IB_PUT` is `NV_PFIFO_CACHE1_IB_PUT`;
`USER_DMA[i].IB_PUT` is `NV_USER_DMA_IB_PUT(i)`; the 3D method `QUERY_GET`
is `NV50_3D_QUERY_GET`; the common subchannel method `SUBCHAN.OBJECT` is
`NV50_2D_SUBCHAN_OBJECT` (and the same under the other class prefixes).

## Regenerating

    make gen            # rewrite core/hw/nv50_*.h from the snapshot

To move to a newer envytools: copy the same paths from the new checkout's
`rnndb/` (and `build/rnndb-generated/nvchipsets.xml`, produced by
`python3 -m ssot.gen_rnndb_nvchipsets <file>` in the envytools tree) into
`core/hw/gen/rnndb/`, update the commit and hashes in `SNAPSHOT`
(`sha256sum`), run `make gen`, then `make gen-check` against a `ref/envytools`
at the same commit. If a new import appears, the generator says which file
is missing from the snapshot.

## Checking

`make test` (no `ref/` needed) runs `core/hw/gen/test_gen_regs.py` (variant
range semantics, emission of arrays/stripes/groups/fields, and that
unknown tags, attributes, types, variants, missing groups, conflicting
macros and unmatched selections are errors) and then regenerates into
`build/gen/` and fails if `core/hw` differs. `pushbuf/tests/test_pb.c`
checks the method offsets, the fence word, the IB entry encoding and that
`api.h`'s `NV50_CHAN_IB_PUT/GET` equal the generated `USER_DMA` offsets.

`make gen-check` (needs `ref/`) runs `tools/gen/check_headers.py`. Result
on 2026-10-24:

| Check | Result |
| --- | --- |
| snapshot | 25 files byte-identical to ref/envytools at the SNAPSHOT commit |
| Mesa (`nv50_3d.xml.h`, `nv50_2d.xml.h`, `nv_m2mf.xml.h`, `nv_object.xml.h`, `g80_defs.xml.h`, `nv50_3ddefs.xml.h`) | 1870 macros compared by value, 0 mismatches; 17 methods and 11 fields/values renamed in rnndb since Mesa's 2014 copy, paired by offset/mask/value; 321 macros of later variants (NVA0/NVA3/NVC0/GK104) correctly absent; 24 explained residuals (below); 157 macros of unrelated classes not applicable |
| nouveau | 86/86 constants agree with the nouveau line that uses them |
| envytools `lookup -a G92` | 966 registers/methods resolve to the generated name; 1224 bitfields decode at the generated position with no unknown bits; with all bits set no register shows a field our header lacks |
| extra | PROM/PMEM window bounds agree with rnndb `nv_mmio.xml` |
| compile | headers build with Open Watcom `wcc -ml`, `wcc386` and MinGW at `-w4 -we` / `-Werror` |

Mesa residuals (Mesa macro without a counterpart, each verified in the
snapshot): `NV50_3D_UNK0DCC` (G80_3D only); `MULTISAMPLE_MODE` values 4, 5
(GT215+), 6 and 0xb (GF100+); `NV50_2D_UNK258` (G94+); `G80_VSTATUS_UNK2`,
`_FAULTED` (GF100+); `G80_ZETA_FORMAT_Z16_UNORM` (G200+; Mesa also rejects
Z16 below NVA0_3D_CLASS in `nv50_screen_is_format_supported()`, which
matters for D3DFMT_D16 in phase 4); `G80_TIC_SOURCE_*`/`G80_TIC_TYPE_*`
(no texture header generated yet); `NV01_SUBCHAN__SIZE` (bare domain size).

rnndb itself overlaps registers at five places for this variant (lookup
names the first, both are in our header as rnndb has them):
`GP_RESULT_MAP` (33 entries from 0x17fc) covers `POLYGON_OFFSET_CLAMP`
0x187c (Mesa's header has the same); the 64-bit `PGRAPH.TPC.MP.PM_COUNTER[4]`
covers `PM_FUNC`, `REG_ALLOC` and `PM_SIG_UNIT0`; the 64-bit
`TPC.MPC.MPC_SMALL_DATA[2]` covers `MPC_LARGE_SELECT`. Two registers have
duplicate field names in rnndb (`PFB.MEM_TIMINGS_0.RC`,
`PFIFO.CACHE1.ENGINE` fields all named `0`); the first is emitted and the
rest are listed in a comment.

## Corrections to the provisional hand-written header

| Old (provisional `nv50_regs.h` / code) | Now | Source |
| --- | --- | --- |
| `NV_PGRAPH_CTXPROG_IDX` 0x400320, `NV_PGRAPH_CTXPROG_DATA` 0x400324 | `NV_PGRAPH_CTXCTL_INDEX` **0x400324**, `NV_PGRAPH_CTXCTL_DATA` **0x400328** (0x400320 is `CTXCTL_CMD`) | nouveau `engine/gr/ctxnv50.c` `nv50_grctx_init()`; rnndb `graph/g80_pgraph/pgraph.xml` |
| `NV_PBUS_BAR3_CFG` 0x1708, `NV_PBUS_BAR1_CFG` 0x170c (swapped) | `NV_PBUS_HOST_MEM_BAR1` **0x1708**, `NV_PBUS_HOST_MEM_BAR3` **0x170c**, value `MODE_DMAOBJ` 0x80000000 \| dmaobj >> 4 | nouveau `subdev/bar/nv50.c` `nv50_bar_bar1_init()`, `nv50_bar_bar2_init()` ("bar2" = PCI BAR3); rnndb `bus/pbus.xml` |
| `NV_PBUS_BAR_CFG` 0x1704 "instance of the BAR1 VM channel"; `bar.c` plan "inst >> 12 \| 0x80000000" | `NV_PBUS_HOST_MEM_CHAN` 0x1704, the BAR channel for both BARs: inst >> 12, then again with `WHICH_BAR` **0x40000000** | nouveau `subdev/bar/nv50.c` `nv50_bar_bar2_init()` |
| `NV_PGRAPH_CTXCTL_CUR` 0x400784 "current context" (used in the hang dump) | `NV_PGRAPH_CTXCTL_CUR` **0x40032c**; 0x400784 is `CTXCTL_SWAP` | nouveau `engine/gr/nv50.c` `nv50_gr_intr()`; rnndb `pgraph.xml` |
| `intr.c`: `stat = INTR_0 & INTR_EN_0`, unhandled sources masked in `INTR_EN_0` | 0x140 (`NV_PMC_INTR_EN_HOST`) holds only the HARDWARE/SOFTWARE master enables, so that AND hid every engine bit; the handler now reads `NV_PMC_INTR_HOST` and drops the master enable for sources it cannot handle yet | rnndb `bus/pmc.xml`; nouveau `subdev/mc/nv04.c` (`0x000140 + leaf*4` = 1 / 0) |
| `NV_BOOT0_ARCH()` Tesla test accepted 0x80/0x90/0xa0 | `NV_CHIPSET_IS_TESLA()` also accepts 0x50 (G80) | nouveau `engine/device/base.c` `nvkm_device_ctor()` |
| `NV50_3D_QUERY_GET_FENCE` 0x0000f010 | `NV50_FENCE_QUERY_GET` **0x1000f010** (`SHORT` was missing: without it the release writes the 16-byte query report instead of one word) | Mesa `nv50/nv50_screen.c` `nv50_screen_fence_emit()`; rnndb `graph/g80_3d.xml` SHORT doc |
| `pb.h`: IB entry "no prefetch bit 41" | bit 41 is `NON_MAIN`; `pb.c` builds entries from `NV_IB_ENTRY_*` | rnndb `fifo/g80_pfifo.xml` `IB_ENTRY`; nouveau `nvif/chan506f.c` |
| `NV_PFB_TRAP` 0x100c90 | same offset, `NV_PFB_MMU_VM_FAULT`; hang dump also prints `VM_FAULT_DATA` 0x100c94 | nouveau `subdev/fb/nv50.c`; rnndb `memory/g80_pfb.xml` |
| `NV_PFB_VRAM_SIZE` 0x10020c, decode `(r & 0xffffff00) \| (r & 0xff) << 32` | offset and decode unchanged (`NV_PFB_MEM_AMOUNT`); rnndb only defines bit 0 as size bit 32 and 31:12, identical for real sizes; nouveau's form kept | nouveau `subdev/fb/ramnv50.c` `nv50_ram_ctor()` |
| `NV_PFB_VRAM_RBLOCK_0/1` 0x100250/0x100254 | dropped (no users); 0x100250 is `PFB.BANKCFG` in rnndb, 0x100254 is not in rnndb | rnndb `memory/g80_pfb.xml` |
| `NV_PBUS_RAMIN_WINDOW` 0x1700, `NV_PRAMIN_BASE/SIZE` 0x700000/1 MB | value unchanged: `NV_PBUS_HOST_MEM_PMEM` (offset >> 16, TARGET 25:24), `NV_PMEM`/`NV_PMEM__LEN` | nouveau `subdev/instmem/nv50.c`; rnndb `bus/pbus.xml`, `nv_mmio.xml` |
| `NV_PROM_BASE/SIZE` 0x300000/64 KB | `NV_PROM` 0x300000, `NV_PROM__LEN` 1 MB (the window); `nv50tool rom` still dumps 64 KB | rnndb `nv_mmio.xml`; nouveau `subdev/bios/shadowrom.c` |
| `NV_PRMVIO_BASE` 0x0c0000 | dropped (no users) | — |
| `NV_PFIFO_USER_BASE/STRIDE/IB_GET/IB_PUT` 0xc00000/0x2000/0x88/0x8c | verified, now `NV_USER_DMA(i)`, `NV_USER_DMA_IB_GET(i)`/`_IB_PUT(i)`; `api.h` unchanged | nouveau `engine/fifo/nv50.c` `nv50_chan_userd`, `nvif/chan506f.c`; rnndb `USER_DMA` |
| PMC interrupt bits PFIFO 8, PGRAPH 12, PTIMER 20, PDISPLAY 26, SW 31; enable bits 8/12/20/30 | verified, now `NV_PMC_INTR_HOST_*` / `NV_PMC_ENABLE_*` | nouveau `subdev/mc/g84.c`; rnndb `bus/pmc.xml` |
| Other provisional names (`NV_PMC_BOOT_0`, `NV_PMC_INTR_0`, `NV_PTIMER_TIME_0/1`, `NV_PTIMER_INTR_0`, `NV01_OBJECT`, ...) | renamed to the rnndb path: `NV_PMC_ID`, `NV_PMC_INTR_HOST`, `NV_PTIMER_TIME_LOW/HIGH`, `NV_PTIMER_INTR`, `NV50_*_SUBCHAN_OBJECT`; values unchanged | — |

## Open questions found on the way

- `PFIFO.CACHE1.PLAYLIST_LEN` (0x32ec): rnndb says LEN is bits 11:0 on G84+
  with an unknown bit 12, but nouveau's `nv50_runl_pending()` (also used for
  G84 via `g84_fifo`'s `nv50_runl`) polls bit 8 (0x100) as "update pending".
  The FIFO rewrite should follow nouveau and confirm on the card.
- nouveau routes VM faults through the engine interrupt bits
  (`g84_mc_intrs` gives `NVKM_SUBDEV_FB` the mask 0x0002d101); there is no
  dedicated PMC bit for PFB on G84-class chips.
- rnndb's `IB_ENTRY` on G80 has `SIZE` at 63:42 and no no-prefetch bit,
  while nouveau's `nvif_chan506f_gpfifo_push()` sets bit 63 for
  "no_prefetch" on the 0x506f/0x826f channel classes too. `pb.c` never sets
  it.
