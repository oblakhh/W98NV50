# core/ — the GPU core library

Here you find the portable C that owns the GeForce GTS 250: device open
and bring-up, memory, channels, fences, interrupts, the display engine,
the fan and the log ring. The same sources build into `nv50core.vxd` (with Open Watcom,
behind `vxd/`) and into `nv50tool` and the unit tests on Linux (with
GCC, over VFIO or a fake card). The core's design is `design.md`, the
ioctl API and how a frame flows are in `docs/architecture.md` sections 3
and 7, and what the card does is in `docs/hw/`. Below are the folder's
files and how you build and test them.

## Contents

| Path | What |
| --- | --- |
| `design.md` | the core's technical reference: the device, bring-up, memory, buffer objects, channels and their teardown, fences, interrupts, the checks without the card, the golden traces |
| `include/nv50core/api.h` | the ABI between the VxD and every client: ioctl codes, structures, flags (below, "The API") |
| `include/nv50core/core.h` | the core's internal API: `struct nv50_core`, one per device, and the functions the VxD and nv50tool call |
| `include/nv50core/types.h` | fixed-width types for code shared between GCC and Open Watcom (`u32` is `unsigned long` under wcc386) |
| `include/nv50core/version.h` | the release version and the project's public name, the one place they are kept |
| `os/` | the OS layer: `os.h` (the interface), `linux_vfio.c` (user space over VFIO), `win9x_vxd.c` (ring 0 in the VxD: PCI, `_MapPhysToLinear`, `_PageAllocate`, VPICD, the `pushfd; cli` lock, TSC time, COM1, PAT write-combining), `sim_os.c` (over the simgpu model, tests only) |
| `hw/` | register and method headers generated from envytools' rnndb (`hw/README.md`) |
| `bios/` | the VBIOS's tables and nouveau's init-script interpreter (`bios/README.md`) |
| `disp/` | the display engine: native modesetting, scaling, two heads, cursor, LUT, recovery (`disp/README.md`, `disp/design.md`) |
| `bar.c` | device open, the bring-up order (`nv50_core_init`), the BAR1 and BAR3 VMs, quiesce at shutdown |
| `vram.c` | the first-fit heap with coalescing used for VRAM, instance memory and the GPU and BAR1 address spaces |
| `instmem.c` | instance memory: the carve-out for page tables, RAMHT, RAMFC, DMA and context objects |
| `mmu.c` | the GPU's virtual memory (nouveau's `vmmnv50.c`): page tables, mapping, TLB flush |
| `bo.c` | buffer objects in VRAM or pinned system memory, BAR1 mappings, the scanout window |
| `comptag.c` | the compression tag pool for compressed render targets and Z |
| `fifo.c` | PFIFO, the run list, IB-mode channels, RAMHT and DMA objects, channel drain and idle tests |
| `gr.c` | the card check (chipset 0x92, the context program generated for the live 0x1540 and what is refused), PGRAPH init with that program, each channel's default context, object binding, trap decoding |
| `grctx_nv50.c`, `grctx_nv40.h`, `grctx.c`, `grctx.h` | the PGRAPH context program generator: nouveau's `ctxnv50.c` and `ctxnv40.h` ported whole, every chipset, with no hardware access, and what the core makes of its products: the image's non-zero words, the confirmed unit masks, what it refuses (`docs/hw/ctxprog.md` "The generator in the core") |
| `fence.c` | sequence fences on a per-channel fence page. Every wait has a limit and dumps the hang state |
| `intr.c` | PMC, the FB fault unit, interrupt dispatch and decoding, the storm guard, hang diagnostics |
| `owner.c` | the buffers and channels of a process that died (BO_OWN, CHAN_OWN) and the channels CHAN_DESTROY hands over, and the gamma rule: a ramp kept across mode sets while its process holds them (`disp/design.md` 10) |
| `screen.c` | the desktop as nv50.drv reports it (SCREEN_GET/SET), for the OpenGL driver's swaps |
| `settings.c/.h` | the user settings: defaults, clamps, registry form, the flip and frame-limit rules |
| `profile.c/.h` | settings for one game: the registry names, comparing two paths, a game's values over the general ones |
| `therm.c` | temperature and the PWM fan (the VBIOS's curve, a floor, or hands off) |
| `adt7473.c/.h` | the ADT7473 fan controller of the GeForce 8800 GT's board, read only: its registers over I2C and their decode (nv50tool's `fanctl`, not linked into the VxD) |
| `clk.c` | the clocks as the VBIOS set them, read only (CLOCKS_GET) |
| `msaa.c/.h` | the multisampling model: layouts, PTE kinds, the 3D engine's modes, the resolve |
| `logring.c/.h` | the log ring the VxD keeps in locked memory |
| `shadowfb.c/.h` | the shadow framebuffer's bookkeeping: which pages of a DOS program's linear framebuffer point at ordinary memory, and when each is copied to the card (`docs/history/plans/shadowfb-plan.md`). The driver does not call it yet |
| `mode_vbe.c` | the api.h display calls on the VBE path (the VBIOS drives the display) and the dispatch to `disp/native.c` |
| `tests/` | unit tests on a fake card and integration tests on the simgpu model (below) |
| `LICENSE.nouveau` | the copyright and permission notices of the nouveau files the ports in core/ come from (`bar.c`, `bios/`, `clk.c`, `disp/`, `fifo.c`, `gr.c`, `instmem.c`, `intr.c`, `mmu.c`, `therm.c`), `NOUVEAU.TXT` in the kit |

## The API

`include/nv50core/api.h` is an ABI (rule 3 of `CONTRIBUTING.md` "What
the code relies on"). Every client
(nv50.drv, nv50hal.dll, nv50gl.dll, nv50cpl.dll, the Win98 tools) checks
`NV50CORE_API_VERSION` (10) in `GET_INFO`. An incompatible change bumps
it. New calls and
fields taken from reserved space are compatible and do not bump it. The
header is the documentation of each call's arguments, and its version
history lists every compatible addition within 9 (the version before,
new calls such as
BO_OWN and BO_STATS, which an older VxD answers with
ERROR_NOT_SUPPORTED, new flags such as `NV50_BO_FLAG_COMPRESS`, the
settings `aniso`, `fsaa` (clamped to 0, 2, 4 or 8), `fps_max` and the
switches of `flags` (`NV50_FLAG_TAA`) in what were reserved words of
`struct nv50_settings`).
`docs/architecture.md` section 3 explains the call families. `make
watcom-check` compiles every api.h structure with GCC, Open Watcom (32-
and 16-bit) and MinGW and fails if a layout differs.

Win32 clients reach the VxD with `CreateFile("\\.\NV50CORE")` and
DeviceIoControl. nv50.drv (16-bit) through the VxD's protected-mode API
entry (`vxd/design.md`).

## Building

The core is built three ways:

- **Linux** (`make`): `build/libnv50core.a` (GCC, `-std=c99` with
  `-Wvla -Wpedantic` and the other warnings of the top Makefile) with
  `os/linux_vfio.c`, linked into `build/nv50tool`.
  `build/libnv50core_mmio.a`, the same objects with
  `NV50_OS_MMIO_FUNCS` (register access through functions) for the
  fake card of the unit tests. `build/libnv50core_sim.a` with
  `os/sim_os.c` for the simgpu tests.
- **The VxD** (`make win98`): `vxd/Makefile` compiles the core with
  wcc386 and links it into `nv50core.vxd`.
- **16-bit**: `make watcom-check` compiles the portable headers and
  `pushbuf/` as nv50.drv does.

Rule 2 of `CONTRIBUTING.md` "What the code relies on" applies to every
file here, since GCC builds them for Linux and Open Watcom for the VxD:
the C99 subset both compilers accept (no VLAs, no compound literals, no `_Static_assert`, no
non-constant initialisers for local aggregates), fixed-width types from
`types.h`, OS calls only through `os/os.h`, logging only through
`os_log` (stderr on Linux, the log ring and COM1 in the VxD).
`tools/gen/check_portable.py` (part of `make test`) and `make
watcom-check` enforce it. The full list is in `docs/toolchain.md`.

Code ported from nouveau names its source file and the pinned commit in
its header. Headers that still say "from source, unverified on hardware"
predate the bring-up. What the card confirmed is in `docs/hw/bringup.md`.

## Tests

`make test` runs, without hardware:

| Test | What it covers |
| --- | --- |
| `tests/test_vram.c`, `test_mmu.c`, `test_bar3.c` | the heap. The VM structures. BAR3's split between instance memory and the VBE framebuffer |
| `tests/test_fifo.c`, `test_chanown.c`, `test_owner.c` | instance memory, RAMHT, RAMFC, DMA objects, run list, CHAN_DESTROY's bounded wait. The channels and buffers of a destroyed process |
| `tests/test_ctxprog.c`, `tests/ctxprog/`, `test_trace.c` | the context program generator against nouveau's: the reference programs of the two confirmed masks byte for byte and the golden digests, both made by nouveau's generator (`tests/ctxprog/`, `make gen-ctxprog`, test data only), also built with Open Watcom. The bring-up's register sequences against the golden traces in `tests/traces/`, and with the 8800 GT's BOOT0 and unit mask in `tests/traces/nv92-tpc7/` (`make gen-traces` rewrites both, review the diff) |
| `tests/test_comptag.c`, `test_msaa.c` | the compression tag pool. The multisampling model against Mesa's nv50 driver |
| `tests/test_bios.c` | the VBIOS tables and interpreter (`bios/README.md`) |
| `tests/test_disp.c`, `test_native.c`, `test_cursor.c`, `test_edid.c`, `test_scanout.c` | the display engine (`disp/README.md`) and the VBE path's scanout calls |
| `tests/test_settings.c`, `test_profile.c`, `test_therm.c`, `test_clk.c` | the settings model and flip rules. A game's own settings. The fan control and PTHERM's thermal input against the fake card's PROM and the ROM images in `$VM_DIR`. The clock read paths |
| `tests/test_adt7473.c` | the ADT7473 decode on the registers read from the 8800 GT's chip |
| `tests/test_screen.c`, `test_logring.c` | SCREEN_GET/SET. The log ring |
| `tests/test_shadowfb.c` | the shadow framebuffer's rules one by one, then a random walk against a model, also built with Open Watcom |
| `tests/sim/test_sim_*.c` | the real core against the simgpu device model: bring-up, deliberate faults, the stress run |

**The tests one by one.**

- **core** (`core/tests/`, the MMIO-function core over the fake OS
  layer `fake_os.c`): `test_bios` (the VBIOS tables and init-script
  interpreter against a synthetic ROM and its committed nvbios
  listing, a card ROM's part when the ROM and nvbios are there),
  `test_bar3` (BAR3's split: the instance-memory carve-out and the
  VBIOS's VBE alias), `test_clk` (clock read paths, the VBIOS
  performance table of every image in `$VM_DIR`), `test_comptag`
  (compression tags), `test_ctxprog` (the context program generator
  against nouveau's references and golden digests),
  `test_cursor` (hardware cursor image conversion), `test_disp` (the
  display engine's push buffer and head timing maths), `test_edid`,
  `test_fifo` (instance memory, RAMHT, RAMFC, DMA objects, channel
  table, run list, decoded with rnndb, CHAN_DESTROY's bounded wait
  and the reclaim's teardown, the lock's holds on the fake's clock),
  `test_logring` (the VxD's log
  ring), `test_mmu` (page tables against rnndb's fields), `test_msaa`
  (the multisampling model against Mesa), `test_native` (the native
  display path behind the api.h calls), `test_owner` (buffers of a
  destroyed process), `test_chanown` (its channels: CHAN_OWN, the
  reclaim once the GPU is idle on them, a live owner's left alone),
  `test_screen` (SCREEN_GET/SCREEN_SET: what a valid report is, when
  the display stops being Windows'), `test_scanout` (the CRTC start
  writes of the VBE modes), `test_settings`, `test_shadowfb` (the
  shadow framebuffer's bookkeeping over a simulated window),
  `test_therm` (fan
  control, PTHERM's thermal input 1), `test_trace` (records the core's register sequences for
  the golden traces), `test_vram` (the first-fit heap).
- **integration** (`core/tests/sim/`, the real core over the simgpu
  device model, which was written from envytools' documentation
  without reading the core): `test_sim_bringup` (nv50tool's bring-up
  checks), `test_sim_faults` (deliberate errors through the interrupt
  paths), `test_sim_stress` (`nv50tool stress`, round-limited, prints
  its pushbuffer wraps).

`tests/fake_os.c` is the fake card: a register file with write
recording, virtual time (every time limit is tested in milliseconds of
real time) and the lock depth of each write. Tests that want the card's
ROM read `$VM_DIR/gts250.rom` or `NV50_TEST_ROM` and are skipped with a
message without it (the ROM is NVIDIA's and is not committed).

`make hw-test` runs the core on the card over VFIO (`docs/testing.md`).
It needs a card nothing has used since the host booted, and the VM off. `nv50tool` (`docs/tools.md`) drives every part of the core by hand.
