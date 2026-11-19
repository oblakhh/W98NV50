# core/ — the GPU core library

The portable C that owns the GeForce GTS 250: device open and bring-up,
memory, channels, fences, interrupts, the display engine, the fan and the
log ring. The same sources build into `nv50core.vxd` (with Open Watcom,
behind `vxd/`) and into `nv50tool` and the unit tests on Linux (with
GCC, over VFIO or a fake card). How the core is organised and how a frame
flows through it is in `docs/architecture.md` sections 2 and 3; what the
card does is in `docs/hw/`. This file is the map of the folder and how to
build and test it.

## Contents

| Path | What |
| --- | --- |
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
| `gr.c`, `gr_ctxprog.c/.h` | PGRAPH init with nouveau's NV92 context program (generated, `make gen-ctxprog`), object binding, trap decoding |
| `fence.c` | sequence fences on a per-channel fence page; every wait has a limit and dumps the hang state |
| `intr.c` | PMC, the FB fault unit, interrupt dispatch and decoding, the storm guard, hang diagnostics |
| `owner.c` | the buffers and channels of a process that died (BO_OWN, CHAN_OWN) |
| `screen.c` | the desktop as nv50.drv reports it (SCREEN_GET/SET), for the OpenGL driver's swaps |
| `settings.c/.h` | the user settings: defaults, clamps, registry form, the flip and frame-limit rules |
| `therm.c` | temperature and the PWM fan (the VBIOS's curve, a floor, or hands off) |
| `clk.c` | the clocks as the VBIOS set them, read only (CLOCKS_GET) |
| `msaa.c/.h` | the multisampling model: layouts, PTE kinds, the 3D engine's modes, the resolve |
| `logring.c/.h` | the log ring the VxD keeps in locked memory |
| `mode_vbe.c` | the api.h display calls on the VBE path (the VBIOS drives the display) and the dispatch to `disp/native.c` |
| `tests/` | unit tests on a fake card and integration tests on the simgpu model (below) |

## The API

`include/nv50core/api.h` is an ABI (CLAUDE.md rule 3). Every client
(nv50.drv, nv50hal.dll, nv50gl.dll, nv50cpl.dll, the Win98 tools) checks
`NV50CORE_API_VERSION` (9) in `GET_INFO`; an incompatible change bumps
it. New calls and
fields taken from reserved space are compatible and do not bump it. The
header is the documentation of each call's arguments and its version
history lists every compatible addition within 9, for example: BO_OWN and
BO_STATS (new calls; an older VxD answers ERROR_NOT_SUPPORTED and the
HAL leaves its BOs unowned); `NV50_BO_FLAG_COMPRESS` (1u << 3; VRAM of
64 KiB and more of a kind with a compressed form, refused with CPU_MAP
or ZERO as NV50_ERR_INVAL, mapped uncompressed and logged when the tag
cells run out; `bo.c`, `comptag.c`); and the settings `aniso`, `fsaa`
and `fps_max` in what were reserved words of `struct nv50_settings`
(`fsaa`: bit `NV50_SETTING_FSAA` (1u << 10), registry value "fsaa",
clamped to 0 or a power of two in 2..8; `settings.c`).
`docs/architecture.md` section 3 explains the call families. `make
watcom-check` compiles every api.h structure with GCC, Open Watcom (32-
and 16-bit) and MinGW and fails if a layout differs.

Win32 clients reach the VxD with `CreateFile("\\.\NV50CORE")` and
DeviceIoControl; nv50.drv (16-bit) through the VxD's protected-mode API
entry (`vxd/design.md`).

## Building

The core is built three ways:

- **Linux** (`make`): `build/libnv50core.a` (GCC, `-std=c99` with
  `-Wvla -Wpedantic` and the other warnings of the top Makefile) with
  `os/linux_vfio.c`, linked into `build/nv50tool`;
  `build/libnv50core_mmio.a`, the same objects with
  `NV50_OS_MMIO_FUNCS` (register access through functions) for the
  fake card of the unit tests; `build/libnv50core_sim.a` with
  `os/sim_os.c` for the simgpu tests.
- **The VxD** (`make win98`): `vxd/Makefile` compiles the core with
  wcc386 and links it into `nv50core.vxd`.
- **16-bit**: `make watcom-check` compiles the portable headers and
  `pushbuf/` as nv50.drv does.

Rule 2 of CLAUDE.md applies to every file here: the C99 subset both
compilers accept (no VLAs, no compound literals, no `_Static_assert`, no
non-constant initialisers for local aggregates), fixed-width types from
`types.h`, OS calls only through `os/os.h`, logging only through
`os_log` (stderr on Linux, the log ring and COM1 in the VxD).
`tools/gen/check_portable.py` (part of `make test`) and `make
watcom-check` enforce it; the full list is in `docs/toolchain.md`.

Code ported from nouveau names its source file and the pinned commit in
its header. Headers that still say "from source, unverified on hardware"
predate the bring-up; what the card confirmed is in `docs/hw/bringup.md`.

## Tests

`make test` runs, without hardware:

| Test | What it covers |
| --- | --- |
| `tests/test_vram.c`, `test_mmu.c`, `test_bar3.c` | the heap; the VM structures; BAR3's split between instance memory and the VBE framebuffer |
| `tests/test_fifo.c`, `test_chanown.c`, `test_owner.c` | instance memory, RAMHT, RAMFC, DMA objects, run list; the channels and buffers of a destroyed process |
| `tests/test_ctxprog.c`, `test_trace.c` | the generated context program; the bring-up's register sequences against the golden traces in `tests/traces/` (`make gen-traces` rewrites them; review the diff) |
| `tests/test_comptag.c`, `test_msaa.c` | the compression tag pool; the multisampling model against Mesa's nv50 driver |
| `tests/test_bios.c` | the VBIOS tables and interpreter (`bios/README.md`) |
| `tests/test_disp.c`, `test_native.c`, `test_cursor.c`, `test_edid.c`, `test_scanout.c` | the display engine (`disp/README.md`) and the VBE path's scanout calls |
| `tests/test_settings.c`, `test_therm.c`, `test_clk.c` | the settings model and flip rules; the fan control against the fake card's PROM; the clock read paths |
| `tests/test_screen.c`, `test_logring.c` | SCREEN_GET/SET; the log ring |
| `tests/sim/test_sim_*.c` | the real core against the simgpu device model: bring-up, deliberate faults, the stress run |

`tests/fake_os.c` is the fake card: a register file with write
recording, virtual time (every time limit is tested in milliseconds of
real time) and the lock depth of each write. Tests that want the card's
ROM read `$VM_DIR/gts250.rom` or `NV50_TEST_ROM` and are skipped with a
message without it (the ROM is NVIDIA's and is not committed).

`make hw-test` runs the core on the card over VFIO (`docs/testing.md`):
only on a card nothing has used since the host booted, never while the VM
runs. `nv50tool` (`docs/tools.md`) drives every part of the core by hand.
