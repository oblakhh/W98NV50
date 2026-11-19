# Architecture

How nvlegacy is built, component by component, as the code stands. The
design and the reasons behind it are `docs/DESIGN.md`; where this page and
the code disagree, the code is right and this page is out of date.

nvlegacy is a native Windows 98 SE display driver for the GeForce GTS 250
(G92b, chipset NV92, NVIDIA's Tesla generation, "NV50 family" in nouveau's
terms). It gives Windows 98 an accelerated GDI desktop, a DirectDraw HAL,
and Direct3D at the full DirectX 8.1 feature level (fixed function,
hardware T&L, vertex shaders 1.1, pixel shaders 1.1 to 1.4) under the
DirectX 9.0c runtime, plus native modesetting with flat-panel scaling,
a second screen on its own timing, a hardware cursor, gamma ramps, forced
FSAA and a driver page in Display Properties. Shader models 2.0 and 3.0
are out of scope by the owner's decision (2026-11-07): the 9.0c runtime
runs DX9 applications on the DX8-level device.

Everything is written from public sources: nouveau (the kernel driver,
ported register sequence by register sequence), Mesa's nv50 Gallium driver
(3D state, formats, the blitter), envytools (register database, ISA
tables, bit-exact ALU models) and the public descriptions of the Windows
9x driver model.

Contents:

1. [The binaries](#1-the-binaries)
2. [The GPU core](#2-the-gpu-core-nv50corevxd)
3. [The ioctl API](#3-the-ioctl-api)
4. [The 16-bit display driver](#4-the-16-bit-display-driver-nv50drv)
5. [The DirectDraw HAL](#5-the-directdraw-hal-nv50haldll)
6. [The Direct3D HAL](#6-the-direct3d-hal)
7. [How a frame flows](#7-how-a-frame-flows)
8. [The shader compiler](#8-the-shader-compiler)
9. [The display engine](#9-the-display-engine)
10. [The driver tab](#10-the-driver-tab-nv50cpldll)
11. [The OpenGL driver](#11-the-opengl-driver-gl-phase-8)
12. [Logging and diagnostics](#12-logging-and-diagnostics)
13. [Testing hooks](#13-testing-hooks)
14. [Repository layout](#14-repository-layout)
15. [Rules and owner decisions that shape the code](#15-rules-and-owner-decisions-that-shape-the-code)

## 1. The binaries

```
 Win32 applications, games            Win16/GDI applications
   |  ddraw / d3d8 / d3d9 (9.0c)         |  GDI (gdi.exe, user.exe)
   |  DDRAW16 (16-bit half)              |
   v                                     v
 nv50hal.dll  <-- shared block -->   nv50.drv            nv50cpl.dll
 32-bit HAL,   (DPMI memory, 16 KB)   16-bit display      Display Properties
 DirectDraw + Direct3D,               driver, DIB engine  page (desk.cpl)
 shader compiler                      minidriver
   |  DeviceIoControl                    |  PM API (INT 2Fh 1684h)       |
   |  + direct pushbuffer writes         |  + direct pushbuffer writes   | DeviceIoControl
   v                                     v                               v
 ---------------------------- nv50core.vxd (ring 0) ----------------------------
   GPU core (core/): BARs, VRAM heap, GPU VM, channels, fences, interrupts,
   display engine, VBIOS interpreter, fan, settings, log ring
 ------------------------------------------------------------------------------
                                     |
                         GeForce GTS 250 (PCIe, 1 GB)
```

| Binary | What it does | Loaded by | Source | Toolchain |
| --- | --- | --- | --- | --- |
| `nv50core.vxd` | Owns the GPU: maps the BARs, brings the engines up (nouveau's order), allocates VRAM and GPU virtual memory, creates channels, serves fences, decodes interrupts and traps, drives the display engine, the fan and the settings, keeps the log ring. Every other part is its client. | VDD, at boot, as the display class's `minivdd` (`drv16/nv50.inf`); a client can also load it dynamically with `CreateFile("\\.\...\NV50CORE.VXD")` | `vxd/` + `core/` | Open Watcom `wcc386`, LE fixed by `tools/gen/w9xfix.py vxd` |
| `nv50.drv` | The display driver GDI talks to: a DIB-engine (DIBENG) minidriver forked from vmdisp9x. Sets modes (native or VBE), accelerates BitBlt and SaveScreenBitmap on the 2D engine, hands DirectDraw the HAL, owns the palette, gamma ramp and hardware cursor entry points. | GDI, as the display driver (`HKR,DEFAULT,drv,,nv50.drv`) | `drv16/` | Open Watcom `wcc` 16-bit, small model, NE, `check_ne.py` audit |
| `nv50hal.dll` | The DirectDraw HAL and the Direct3D HAL (DX5 to DX8 interfaces through the 9.0c runtime), with the shader compiler linked in. Writes its own pushbuffer and kicks the GPU without an ioctl per frame. | DirectDraw, by the name nv50.drv gives it (`DDGET32BITDRIVERNAME`); one image in the Win9x shared arena, every section shared | `hal32/` + `shader/` + `pushbuf/` | MinGW-w64 i686 GCC, `-march=pentium4 -msse2`, no CRT, imports from KERNEL32, USER32, ADVAPI32 only |
| `nv50cpl.dll` | The "GeForce" page in Display Properties > Settings > Advanced: display policy, vsync, frame limit, anisotropy, FSAA, fan. | `desk.cpl`, as a property sheet handler registered under the adapter's class key | `tab32/` | MinGW-w64 i686 GCC, x87, no CRT, imports from KERNEL32, USER32, GDI32 |
| `nv50gl.dll` | The OpenGL installable client driver (section 11): the `Drv*` exports, three pixel formats, the swap, and the GL 1.1 implementation `gl/` with the shader compiler's fixed-function generators. Its own channel per process, its own pushbuffer. | Windows 98's `OPENGL32.DLL`, into each application that uses OpenGL: nv50.drv answers `OPENGL_GETINFO` with `NV50GL`, the registry's `OpenGLDrivers` names the DLL | `gl32/` + `gl/` + `shader/` + `pushbuf/` | MinGW-w64 i686 GCC, SSE2, no CRT (`hal32/crt.c`), an ordinary DLL (private data, relocations), imports from KERNEL32, USER32, ADVAPI32 |

The INF (`drv16/nv50.inf`) copies all five into `WINDOWS\SYSTEM`
(`DestinationDirs` 11), registers the VxD as the mini-VDD, lists every
mode the card can do under `MODES` (the driver refuses what the screen
cannot take), maps 16 colours to `vga.drv`, registers the tab's COM
class and writes the OpenGL driver's name (`NV50GL` = `nv50gl.dll`
under `HKLM\Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers`). `install/` holds the update script, the bare-metal kit and the
registry snippets (`install/README.md`).

**The same core on Linux: `nv50tool`.** The core (`core/*.c`) is portable
C behind a small OS layer (`core/os/os.h`: map a BAR, PCI config space,
pinned memory, IRQ hook, one lock, time, log). It builds twice: with
`core/os/win9x_vxd.c` into the VxD, and with `core/os/linux_vfio.c` into
`nv50tool` (`tools/linux/`), a user-space driver that owns the card through
VFIO (BARs by region mmap, INTx through an eventfd, DMA through the
IOMMU). Hardware bring-up, the stress test, the native display work and
the shader tests on the card all happened there first: a GPU hang costs a
process, not a Windows reboot, and Windows 98 only receives code that has
already run on the card. The same api.h structures pass between `nv50tool`
and the in-process core, so the Linux tests exercise the real ABI.

**Toolchains per directory.**

| Directory | Compiler | Runs in | Depends on |
| --- | --- | --- | --- |
| `core/` | GCC (Linux library, tests) and Open Watcom `wcc386` (VxD) | Linux ring 3, Win98 ring 0 | `core/os/` only |
| `pushbuf/` | GCC, Open Watcom `wcc` (16-bit) and `wcc386`, MinGW | every client | `core/include`, `core/hw` |
| `vxd/` | Open Watcom `wcc386`, `wlink` | Win98 ring 0 | `core/` |
| `drv16/` | Open Watcom `wcc` 16-bit, `wasm`, `wrc` | Win98 GDI (16-bit protected mode) | `pushbuf/`, `core/include`, `hal32/nv50dd.h` |
| `hal32/` | MinGW i686 | Win98, in the shared arena | `pushbuf/`, `shader/`, `core/include`, `core/settings.c`, `core/msaa.c` |
| `shader/` | GCC (tests, interpreter, simulator), MinGW (into the HAL) | Linux and Win98 | nothing |
| `tab32/` | MinGW i686, `windres` | Win98, in desk.cpl's process | `core/include`, `core/msaa.c` |
| `gl/` | GCC (tests, `gl-gpu`), MinGW (into nv50gl.dll from G2) | Linux, Win98 in the game's process | `pushbuf/`, `shader/`, `core/include` |
| `tools/linux/` | GCC | Linux host | `core/`, `pushbuf/`, `shader/` |
| `tools/win98/` | MinGW (Win32 tools), Open Watcom (16-bit tests, `nvinput.vxd`) | Win98 | `core/include` |

`core/` and `shader/` compile with both GCC and Open Watcom, in the C99
subset `docs/toolchain.md` documents (rule 2, `make watcom-check`). SSE2
intrinsics appear only in HAL-specific headers (`hal32/d3d/idx.h`,
`vtx.h`, `zconv.h`); the VxD and nv50.drv stay x87/integer.

## 2. The GPU core (nv50core.vxd)

One `struct nv50_core` (`core/include/nv50core/core.h`) holds the whole
device: BAR mappings, the VRAM heap, instance memory, the shared GPU VM,
the BAR VMs, 32 channel slots, the BO list, the display state and the fan.
The VxD's files around it:

| File | Role |
| --- | --- |
| `vxd/main.c` | DDB (exported as ordinal 1, device id `0x4E35`), the control procedure (`DEVICE_INIT`, dynamic init/exit, `W32_DEVICEIOCONTROL`, `CREATE_PROCESS`, `DESTROY_PROCESS`), the 16-bit PM API entry, the 500 ms fan timer and the 20 ms display supervisor tick |
| `vxd/ioctl.c` | every api.h request, for DeviceIoControl and the PM API alike; `ensure_ready` brings the engines up on the first request that needs them; `vxd_ioctl_sizes` gives the PM API its struct sizes |
| `vxd/process.c` | the Win32 processes Windows announced, for BO_OWN, CHAN_OWN and reclaim |
| `vxd/registry.c` | the settings in `HKLM\Software\nvlegacy\nv50`, `LogTo`, and the refresh lists written into the display class key's `MODES` |
| `vxd/log.c` | the 4 MiB log ring, LOG_WRITE/LOG_READ, where each part logs |
| `vxd/vmm9x.c/.h` | the VMM, VPICD and registry services used, written fresh (`vxd/SOURCES.md`) |
| `core/os/win9x_vxd.c` | the OS layer: PCI mechanism 1, `_MapPhysToLinear`, `_PageAllocate`, VPICD, `pushfd; cli` lock, RDTSC time, COM1, PAT write-combining for BAR1 |

At load the VxD reads the settings, opens the device (`nv50_core_open`:
finds the card, maps BAR0/1/3, reads BOOT0 and the VRAM size) and starts
the fan. The engines are initialised on the first request that needs them
(BO_ALLOC, CHAN_CREATE, MODE_LIST, MODE_SET), so a failed init is logged
and readable back, and GET_INFO stays free of side effects.

### 2.1 Bring-up order

`nv50_core_init` (`core/bar.c`) follows nouveau's `nvkm_device_init` for
what the driver uses, with nouveau's register order inside each step
(`docs/hw/bringup.md` lists every divergence):

| Step | Function | What |
| --- | --- | --- |
| card check | `nv50_core_check` (gr.c) | chipset 0x92 and the 0x1540 unit mask the context program was generated for, before any write |
| PMC reset | `nv50_mc_reset` (intr.c) | GR, then FIFO |
| interrupts | `nv50_intr_init` | hook the IRQ, rearm PMC |
| PMC enable | `nv50_mc_init` | every unit on |
| VRAM heap | `nv50_vram_init` (bo.c) | heap over the usable VRAM; compression tag pool (`comptag.c`) |
| instance memory | `nv50_instmem_init` | carve-out at the top of usable VRAM |
| FB | `nv50_fb_init` (intr.c) | sysmem flush page, VM trap configuration |
| GPU VM | `nv50_mmu_init` (mmu.c) | the one VM every channel shares |
| BAR VMs | `nv50_bar_init` (bar.c) | BAR3 over instance memory, BAR1 with the scanout identity window, the BAR channel |
| PFIFO | `nv50_fifo_init` (fifo.c) | PFIFO and the run list |
| PGRAPH | `nv50_gr_init` (gr.c) | nouveau's generated NV92 context program (`gr_ctxprog.c`), verbatim |

`vxd/ioctl.c ensure_ready` then maps the scanout window into the GPU VM
(`nv50_scanout_map`). nouveau initialises FIFO and GR lazily; the core does
both eagerly. The PMC resets touch only GR and FIFO.

### 2.2 Memory

**The BARs.** BAR0 is 16 MiB of MMIO, BAR1 is the 256 MiB CPU window onto
VRAM, BAR3 is the 32 MiB instance-memory window (`docs/hw/STATUS.md`,
`lspci`): its lower 16 MiB the carve-out, its upper 16 MiB VRAM
[0, 16 MiB), the alias where every VBE mode's PhysBasePtr points, as in
the BARs' linear mode (`docs/hw/display.md` "Framebuffer address"). The VxD maps all three once with `_MapPhysToLinear`; VMM never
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
  instance memory and the native framebuffer stay out of both;
  `nv50_disp_set_mode` refuses a framebuffer below `vram_rsvd_head`.
- **The scanout window.** `[0, bar1_ident)` is identity-mapped in BAR1
  before `0x1708` switches BAR1 to its VM, so the CPU's view of the VBE
  framebuffer does not change when the core takes the card over
  (DESIGN.md "Take over BAR1"). `bar1_ident` is a fixed 32 MiB
  (`NV50_BAR1_IDENT_DEFAULT`): the native base (1 MiB) plus three
  1920x1200x32 frames, a triple-buffered flip chain of the largest native
  mode (`core/tests/test_native.c test_window` checks every mode). The
  window is also mapped into the GPU VM at `fb_gpu` with 64 KiB pages, so
  the 2D engine can draw on the screen. It holds the desktop (at VRAM 0 on
  the VBE path, at 1 MiB in a native mode, API 5), DirectDraw flip chains
  and nv50.drv's SaveScreenBitmap copies. On the VBE path nv50.drv hands
  the HAL only the window's first 16 MiB for chains (`drv16/dd.c
  dd_fb_changed`: a flip there moves the VGA CRTC start, untested past
  16 MiB).
- **The VRAM heap** (`core/vram.c`) is a first-fit allocator with
  free-list coalescing and 4 KiB granularity (`vram_alloc` from the head,
  `vram_alloc_tail` from the tail). It is **untyped** by owner decision: all
  of it is what nouveau calls type 0x01, "no bank swizzle". Kinds of that
  type (pitch-linear, tiled colour 0x70, the multisampled colour kinds,
  Z32_FLOAT 0x40+ms, Z32_FLOAT_S8 0x60+ms) are accepted; the bank-swizzled
  kinds Mesa uses for Z16 and Z24S8 are refused (`core/bo.c`).
- **Instance memory** (`core/instmem.c`): page tables, RAMHT, RAMFC, DMA
  objects and PGRAPH contexts live in one carve-out at the top of usable
  VRAM, VRAM/16 clamped to 8..16 MiB and to BAR3's lower 16 MiB (16 MiB
  on this card), sub-allocated tail-first like nouveau's `nvkm_mm`, and
  mapped linearly into BAR3 once; a full carve-out is an allocation
  failure. Before BAR3 is up, accesses go through the PRAMIN
  window at 0x700000 (`nv50_instobj_*_slow`).

**The 256 MiB Windows-facing cap.** Windows sees at most 256 MiB of video
memory (owner guidance: Win98 software misreads large sizes and runs out
of address space). nv50.drv writes `min(VRAM, 0x10000000)` into the
DirectDraw shared block (`drv16/dd.c dd_refresh`, `vramSize`); the HAL
reports that total less the scanout window to DirectDraw
(`hal32/surface.c vid_total`). The GPU itself uses all its VRAM through
its page tables: the HAL's GPU-only copies (texture copies, render-target
shadows, Z companions, the 3D context's buffers) have their own budget
(`vid_gpu_used` against `vid_budget_init`'s figure, about 700 MiB on the
1 GiB card). The cap is a constant in `drv16/dd.c`, not a setting.

**GPU virtual memory** (`core/mmu.c`, nouveau's `vmmnv50.c`). One 40-bit VM
is shared by every channel: there is no per-process isolation on Win98,
and one VM keeps every buffer at one address for every client. VA 0 to
512 MiB stays unmapped; 4 KiB pages live in the window 512 MiB to 256 GiB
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
0x7c, 0x7d and the 4x/8x Z32 and Z32_S8 kinds); VRAM, 64 KiB or more, never
CPU-mapped. No free cells: the BO maps uncompressed and the log says so.
The HAL compresses 4x/8x 32-bit colour shadows and 4x/8x Z buffers and
companions.

**System memory** (`NV50_BO_DOMAIN_SYSMEM`). `os_pinned_alloc` asks
`_PageAllocate(PG_SYS, PAGEFIXED | PAGECONTIG)`; the core maps only
physically contiguous system memory, at aperture 2 in the GPU VM. The HAL
uses it for the 16-bit Z buffer's staging buffer and twin.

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
channel's user page). nv50.drv puts DPMI selectors over them; the HAL uses
them as flat pointers. The VxD makes BAR1 write-combining, through
MTRR.VXD where it works and otherwise through PAT (BAR1's 4 KiB PTEs get
the PAT bit), which made the CPU drawing paths 10-29 times faster.

### 2.3 Buffer objects

`nv50_bo_alloc` (`core/bo.c`) takes a size, an alignment (default 4 KiB),
a domain, a layout and tile mode, a PTE kind (`memtype`) and flags
(`CPU_MAP`, `ZERO`, `CONTIG`, `COMPRESS`). It allocates from the heap (or
pinned memory), maps the BO into the GPU VM and, with `CPU_MAP`, into the
BAR1 VM, and returns a handle, the GPU address, the CPU address and the
VRAM offset. Handles are never reused. `BO_FREE` can defer the free to a
fence-page sequence on a channel (`pending_free_*`, reaped by
`nv50_bo_reap`); nv50.drv and the HAL wait on their own fences first and
free at once. Kernel BOs (a channel's pushbuffer, IB ring and fence page)
cannot be freed by a client. `nv50_bo_describe_va` names the BO behind a
faulting address in the trap log.

### 2.4 Channels

Channels run in indirect-buffer (IB) mode, the G84+ scheme
(`core/fifo.c`, nouveau's `fifo/nv50.c` and `g84.c`). `nv50_chan_create`
allocates three core-owned VRAM BOs (pushbuffer ring, default 256 KiB; IB
ring, default 512 entries of 8 bytes; a 4 KiB fence page), a 64 KiB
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
api.h `NV50_SUBCH_*`); the client emits the binds (`pb_nv50_hwctx`).
Each channel's control area is its 8 KiB page in BAR0 at
`0xc00000 + chid * 0x2000`; IB_PUT at +0x8c, IB_GET at +0x88, the
reference counter at +0x48. A client writes methods into its mapped
pushbuffer, appends an IB entry and writes IB_PUT itself
(`pushbuf/pb.c pb_kick`): no ioctl per submission. `SUBMIT` exists as a
debug path that checks every IB entry lies in the channel's pushbuffer.

Channel ids run from 1 to 31 (`NV50_MAX_CHANNELS`). A running system has
two:

| Channel | Owner | Client type | Pushbuffer |
| --- | --- | --- | --- |
| GDI | nv50.drv, created at Enable | `NV50_CLIENT_GDI` | 64 KiB (one 16-bit selector), 512 IB entries |
| DirectDraw | nv50hal.dll, created by the first `DriverInit` and kept in nv50.drv's shared block; **one for all processes**, and Direct3D runs on it too | `NV50_CLIENT_DDRAW` | 256 KiB, 512 IB entries |

Direct3D has no channel of its own (`NV50_CLIENT_D3D` exists in api.h but
is unused): rendering, render-target copies and DirectDraw's blits stay in
one order without fences between channels, and Win98 games run one
context at a time. Contexts share the channel's 3D state; the HAL emits
what a context needs when it draws. `nv50tool` and test tools use
`NV50_CLIENT_TOOL`. `NV50_CLIENT_GL` is nv50gl.dll's (phase 8,
`docs/plans/opengl-plan.md` 4.3; not built yet): one channel per process
that uses OpenGL, the only kind a process owns (`CHAN_OWN`, section 2.7).
The client type names the channel in the VxD's log and the hang dump.

`nv50_chan_destroy` drains the channel first (IB_GET = IB_PUT, DMA_GET =
DMA_PUT, up to 10 s with a hang dump on timeout), then follows nouveau's
teardown. A PFIFO `DMA_PUSHER` error kills only the offending channel
(`nv50_chan_kill`, nouveau's `nvkm_chan_error`): traps reset the channel,
not the machine.

### 2.5 Fences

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
subchannels. Every kick ending in `REF_CNT` drains the GPU once per kick;
`hal32/README.md` keeps the measurements and why it stays.

**Hangs are loud** (rule 7). `nv50_fence_wait` spins, then polls in
100 us steps, runs the interrupt handler itself when there is no IRQ, and
on a timeout or an errored channel calls `nv50_dump_hang_state` before
anything else. The dump (`core/intr.c`), all under the core lock and
read-only except the VM fault acknowledge:

- PMC: `INTR`, `INTR_EN`, `ENABLE`;
- PFIFO: `INTR`, `INTR_EN`, `CACHES`, `CACHE1_PUSH1` (the channel PFIFO
  holds), `PULL0`, the CACHE1 DMA get/put, IB get/put, DMA state with the
  decoded error, `DMA_PUSH`, the playlist;
- the channel: its table entry, USER IB_GET/IB_PUT and the software put,
  `ERRORED`;
- PGRAPH (`nv50_gr_dump`): `STATUS` decoded, `VSTATUS_0..2`, `INTR`
  decoded with the context, channel, trapped address/data and class, and
  the trap decoders run read-only;
- PFB: `VM_FAULT` and the decoded fault (which BO, kind, compression).

The client side keeps the same rule: nv50.drv and the HAL poll REF for
about 2 s, then issue a 50 ms `FENCE_WAIT` on the fence page for a value
that never comes, purely to make the core write the dump to the log, and
switch their acceleration off for good (`drv16/accel.c long_wait`,
`hal32/blt.c chan_wait`). `FENCE_WAIT` from a client is capped at 10 s.

### 2.6 Interrupts

Legacy INTx only (Win98 has no MSI). `os_irq_hook` virtualises the line
through VPICD as a shared IRQ; if VPICD refuses, the core polls from its
waits. `nv50_intr` (nouveau's `nvkm_intr`) unarms PMC, reads the pending
sources and runs the handlers in nouveau's order: GR (traps and errors
decoded and acknowledged), FB (VM faults), TIMER, FIFO (cache errors,
DMA pusher errors, semaphores), PNVIO (GPIO lines acked and masked), BUS,
and DISP once the display engine is ours (`nv50_disp_intr`: errors
recorded, vblanks acked, supervisor requests left pending for the
supervisor). Every source must be cleared or a level-triggered INTx
wedges; a source without a handler is logged with its unit's name and
drops the PMC master enable, after which fences and traps poll. Fence
waits do not sleep on the interrupt; they spin.

**Locking and timers.** One recursive lock (`os_lock`: `pushfd; cli` on
the single-CPU Win98, a recursive mutex on Linux) serialises the handler
and the core's entry points. The VxD runs two VMM global time-outs: the
fan curve every 500 ms (`FAN_TICK_MS`) and, while the native display is
ours, the display supervisor every 20 ms (`vxd_disp_tick_start`).

### 2.7 Process ownership and reclaim

Win98 games crash, and a crashed process gets no cleanup from DirectDraw.
`vxd/process.c` records the process ids VMM announces with
`Create_Process` (0x33) and removes them on `Destroy_Process` (0x34); EDX
carries the same value `GetCurrentProcessId` returns in ring 3. A client
hands a BO to its process with `BO_OWN`, which the VxD accepts only for a
pid it saw created and not destroyed. nv50hal.dll does so for a surface's
memory, its shadows, Z companions and texture copies; never for its
shared buffers, nv50.drv's or a channel's. On `Destroy_Process`
(`core/owner.c nv50_owner_release_all`) the process's BOs become orphans,
freed once nothing can use them: every channel fetched and drained,
PGRAPH not busy, and the display not scanning out of them. That is tried
at once for up to 200 ms, then at every later `BO_ALLOC` and `BO_STATS`.
The VxD also puts the identity gamma ramp back when a process that owned
buffers dies. A later `BO_FREE` of a reclaimed BO finds nothing (handles
are never reused). On the HAL side, a process killed inside an entry
point leaves the HAL lock owned and maybe unkicked methods in the shared
pushbuffer: the next entry from any process takes the lock over at once
and drops them (`hal_recover`: `chan_drop_unkicked`, `pb_drop_unkicked`),
then the 2D and 3D state is emitted again (section 5).

Channels take the same path (`CHAN_OWN`, phase 8: nv50gl.dll's channel,
one per process; never the GDI or the DirectDraw channel). At
`Destroy_Process` the process's channels go first, each once the GPU is
idle on it (`fifo.c nv50_chan_gpu_idle`: everything kicked fetched and out
of CACHE1, or stopped by the core after a fault, and PGRAPH not busy,
twice 2 ms apart); words written and never kicked are never run. Its BOs
follow, and wait while any channel has work. A channel still not idle
when the 200 ms are up is logged with the hang state and keeps its slot
until it drains: nothing kills it. `CHAN_CREATE` tries again before it
picks a slot (ids are reused, the lowest free one), and `CHAN_DESTROY`
refuses such a channel (its drain tears down after 10 s regardless).

### 2.8 Settings

The driver's user settings are `struct nv50_settings` (api.h, 64 bytes),
modelled in `core/settings.c` (defaults, clamps, registry form, the flip
rule). The VxD is the only writer:

- At load it reads `HKLM\Software\nvlegacy\nv50`, one DWORD per field
  (`scale1`, `vsync`, `fps_div`, `fan_mode`, `fan_fixed`, `primary`,
  `secondary`, `scale2`, `aniso`, `fsaa`, `fps_max`; a decimal string is
  read too), takes the defaults for what is absent and clamps the set.
- `SETTINGS_SET` (the tab, `nvset`) stores a clamped copy, bumps `gen` when
  a value changed, writes the values back with `_RegSetValueEx` and
  `_RegFlushKey`, and applies fan changes at once.
- Readers: nv50.drv reads the display policy (`primary`, `secondary`,
  `scale1`, `scale2`) with `SETTINGS_GET` at DriverInit and before every
  native mode set, and again on its private escape `NV50_ESC_SETTINGS`
  (0x4E3A); the HAL reads `vsync`, `fps_max`, `aniso` and `fsaa` at every
  flip chain and Direct3D context and at most every 250 ms while drawing
  or flipping (`hal_settings`); the VxD itself uses the fan fields.

Other knobs: `LogTo` in the same key (the VxD, at load; section 12);
`PsDebug` and `Profile` in the same key (the HAL, at every
`ContextCreate`); `SYSTEM.INI [display] NativeDisplay=0` (force the VBE
path) and `DisplayRelease=1..3` (the release policy) for nv50.drv. After
a successful `MODE_LIST` the VxD writes the primary screen's refresh rates
into the display class key's `MODES\bpp\w,h` values for Display
Properties (`vxd/registry.c vxd_modes_refresh`).

### 2.9 Fan and clocks

**Fan** (`core/therm.c`, nouveau's `therm/nv50.c` and `g84.c`). The VBIOS
leaves the fan at a fixed duty (73 % on this card) that nothing under
Win98 would change. The core reads the VBIOS's fan tables through PROM,
the temperature from the on-die sensor, and drives the PWM on the GPIO
line the DCB names: `AUTO` follows the VBIOS's linear curve in 3 % steps
at the VBIOS's bump and slow-down periods, `FIXED` holds a floor under the
curve (never below the VBIOS's minimum), `VBIOS` puts the power-on duty
back and stops driving. Anything unexpected (trip points, no fan table,
an unknown line, no sensor) leaves the fan alone or at maximum, and
`nv50_therm_safe` sets the maximum duty whenever the driver stops driving
it. `THERM_GET`/`THERM_SET` serve the tab's live readout.

**Clocks** (`core/clk.c`, nouveau's `clk/nv50.c` read paths). The card
runs at the clocks the VBIOS set at power-on; the driver never
reprograms a PLL (owner decision: stability first, the card is fast
enough for Win98 games). `CLOCKS_GET` decodes core, shader, memory,
vdec, host and dom6 from the PLL registers for the log and the profile.
The VBIOS's own init scripts on this card cannot compute those PLLs either
(their limit records have no input range), so nouveau never reclocks them
from the init tables.

### 2.10 The log ring

The VxD keeps a 4 MiB ring of text in locked memory (`core/logring.c`,
`vxd/log.c`; 2 KiB if the big ring cannot be allocated). Every `os_log`
line of the VxD goes in with a time stamp (seconds since the VxD loaded),
as do the lines nv50.drv and nv50hal.dll send with `LOG_WRITE`. When it is
full, whole lines at the oldest end go. `LOG_READ` returns the text from a
position and reports what was lost; `tools/win98/nvlog` writes it to
`C:\NVLOG.TXT` (also `/follow` and `/clear`). Section 11 has where each
part logs.

## 3. The ioctl API

`core/include/nv50core/api.h` is the ABI between the VxD and every
client, and it is the documentation of each call's arguments. Win32
clients open `\\.\NV50CORE` and call DeviceIoControl with the code and
the api.h structs; nv50.drv (16-bit) far-calls the VxD's protected-mode
API entry (INT 2Fh AX=1684h BX=4E35h) with the code in EAX and 16:16
pointers to the structs in ECX/EDX (`drv16/nvvxd.c`), and gets 0 or a
Win32 error code in EAX. Core statuses map to Win32 errors
(`vxd/ioctl.c win32_error`).

**Version and the bump rule.** `NV50CORE_API_VERSION` is **9**. Every
client calls `GET_INFO` first and refuses to run on a mismatch. An
incompatible change (a layout change, a changed meaning) bumps the
version (rule 3). New calls are appended, codes are never reused, and an
addition that changes no layout (a new call, a new flag bit an old VxD
ignores safely) does not bump: an older VxD answers
`ERROR_NOT_SUPPORTED`, and the clients fall back. Structures hold only
u32/u64 fields, naturally aligned with explicit padding, so the layout
is the same under Open Watcom 16-bit (`-zp2`), `wcc386`, MinGW and x86-64
GCC; `tools/gen/abi_layout.py` (`make watcom-check`) compares all four.

| Code | Call | What it does |
| --- | --- | --- |
| 0x0001 | `GET_INFO` | API version, chipset, VRAM size and usable size, BAR1 size and linear address, GPU VA range, framebuffer offset/geometry and its GPU address (`fb_gpu`, the scanout window), native display state, ports and heads, cursor page |
| 0x0010 | `BO_ALLOC` | a buffer object: size, alignment, domain, layout/tile mode, PTE kind, flags; returns handle, GPU address, CPU address, VRAM offset |
| 0x0011 | `BO_FREE` | free a BO, optionally after a channel's fence-page sequence |
| 0x0012 | `BO_OWN` | hand an unowned BO to the calling Win32 process, freed if it dies (API 9, no bump) |
| 0x0013 | `BO_STATS` | BO counts and KiB: all, owned, waiting, reclaimed, live processes, channels; reaps first |
| 0x0020 | `CHAN_CREATE` | an IB-mode channel with M2MF/2D/3D bound; returns its pushbuffer, IB ring, control page and fence page |
| 0x0021 | `CHAN_DESTROY` | drain and destroy a channel (not one of a destroyed process: the reclaim's) |
| 0x0022 | `CHAN_OWN` | hand an unowned channel (not GDI's or DirectDraw's) to the calling Win32 process, destroyed once idle if it dies (API 9, no bump) |
| 0x0030 | `FENCE_WAIT` | wait for a sequence on the channel's fence page (at most 10 s); hang dump on timeout |
| 0x0031 | `SUBMIT` | debug path: validate IB entries, then write IB_PUT |
| 0x0040 | `MODE_LIST` | the native mode table with per-mode verdicts and refresh masks for the primary screen; probes the ports on first use; `NV50_ERR_UNSUPP` without a native path |
| 0x0041 | `MODE_SET` | set a native mode with the display policy (primary, secondary, per-port scaling, refresh); reports both heads |
| 0x0042 | `SCANOUT_BASE` | move the displayed picture's start (flips); VBE: VGA CRTC start, native: `HEAD_SET_OFFSET` + UPDATE on every head up |
| 0x0043 | `SCANOUT_STATUS` | raster line, frame geometry, take line, frame time, picture rows (GetScanLine under scaling) |
| 0x0044 | `PALETTE_SET` | 8 bpp palette: the DAC mirror (VBE) or the head's LUT (native) |
| 0x0045 | `MODE_RELEASE` | park the native display for the VBIOS (DOS box, Disable) with a policy: LEAVE, FINI or FULL |
| 0x0046 | `CURSOR_SET` | convert USER's CURSORSHAPE into the hardware cursor (native only); answers HW, OFF or SOFT |
| 0x0047 | `CURSOR_MOVE` | position the hardware cursor (clients at interrupt time write the user page instead) |
| 0x0048 | `DISP_PORTS` | what is on each port (screen type, EDID name, preferred timing, current timing, scaling) and which head drives it |
| 0x0049 | `DISP_IDENTIFY` | show each port's number on its screen, or the desktop again |
| 0x004A | `GAMMA_SET` | the display's gamma ramp (768 16-bit words) into the heads' LUT (native; VBE takes the identity only) |
| 0x004B | `GAMMA_GET` | the ramp as set and the heads it is shown on |
| 0x004C | `GAMMA_LUT` | read back the armed LUT methods and the LUT table (tests) |
| 0x004D | `SCREEN_GET` | the desktop as nv50.drv reported it (size, depth, pitch, VRAM offset, `fb_gpu`), whether the display is Windows' now, whether a native mode is up, a generation (API 9, no bump) |
| 0x004E | `SCREEN_SET` | nv50.drv's report: not Windows' before every mode set, at SwitchToBgnd and Disable; Windows' with the mode after every set (API 9, no bump) |
| 0x004F | `DISP_RESCAN` | look at the ports again (not the primary's): changed, stale, the screens now |
| 0x0050 | `SETTINGS_GET` | the VxD's copy of the settings |
| 0x0051 | `SETTINGS_SET` | replace them (clamped, stored in the registry) |
| 0x0052 | `THERM_GET` | temperature, duty, target, mode, the VBIOS's range and curve |
| 0x0053 | `THERM_SET` | a fan mode now, not stored |
| 0x0054 | `CLOCKS_GET` | the clocks as the PLLs are set, and the raw registers (read only) |
| 0x0060 | `LOG_WRITE` | lines into the VxD's log ring; answers where the caller should log |
| 0x0061 | `LOG_READ` | the ring's text from a position (DeviceIoControl only) |
| 0x00F0 | `REG_PEEK` | read a BAR0 register (served read-only in every build) |
| 0x00F1 | `REG_POKE` | write a BAR0 register: reserved, not served by the VxD (`nv50tool poke` does it in-process) |

## 4. The 16-bit display driver (nv50.drv)

nv50.drv is a DIB-engine minidriver: Windows' DIB engine draws everything
in software into the framebuffer, and the driver takes over what is worth
taking. It is forked from vmdisp9x (itself from Michal Necasek's boxv9x);
`drv16/FORKED.md` lists the forked files and what changed, and the 16-bit
DDK structures are written fresh in `drv16/ddi16/`.

| File | Role |
| --- | --- |
| `init.c` | DriverInit: connect to the VxD (`nvvxd_connect`), GET_INFO, read `SYSTEM.INI` and the settings, the VBE list, the native list |
| `enable.c` | Enable/Disable, GDIINFO (with `C1_GAMMA_RAMP` on the native path), the PDevice, the framebuffer selector; `deBeginAccess` calls `accel_sync` |
| `modes.c` | mode lists and validation (`ValidateMode`, export 700), `SetDisplayMode` (native `MODE_SET`, else VBE 4F02), `FallbackMode`, `RestoreDesktopMode`, `PhysicalDisable`, `native_settings` (the settings escape) |
| `vbe.c` | VBE through DPMI's simulate-real-mode-interrupt (INT 31h 0300h) with one DOS buffer: 4F00/4F01, 4F02 with the LFB and keep-memory bits, 4F06, 4F07, 4F09, text mode |
| `accel.c` | the GDI channel: BitBlt, SaveScreenBitmap, fences, the self-test, the software cursor's waits |
| `dibcall.c`, `dibthunk.asm` | the DIB engine entry points the driver wraps (BitBlt, ExtTextOut, cursor calls) |
| `hwcur.c` | the hardware cursor (native modes) |
| `palette.c` | `SetRAMDAC` through `PALETTE_SET` (VGA DAC ports as fallback); `DDIGammaRamp` (export 32) through `GAMMA_SET`/`GAMMA_GET` |
| `dd.c` | DirectDraw hand-off and the shared block |
| `control.c` | `Control`: escapes (`NV50_ESC_ACCEL` .. `NV50_ESC_DISPSTART` 0x4E35-0x4E39 for tests, `NV50_ESC_SETTINGS` 0x4E3A), `DCICOMMAND` |
| `scrsw.c`, `sswhook.asm` | screen switches (full-screen DOS box) |
| `nvvxd.c` | the PM API call into the VxD |
| `dbgprint.c` | logging to port 0xE9 or the VxD's ring (debug build) |
| `res/`, `nv50.def`, `nv50.rc` | fonts, colour table, config resources, export ordinals |

**What runs on the GPU.** `accel_bitblt` takes every ROP3 whose source is
the screen or absent (solid and pattern fills, screen-to-screen copies,
every brush except transparent hatches), identical to the DIB engine pixel
for pixel at 8, 16 and 32 bpp (`gdibench check`). SaveScreenBitmap copies
into off-screen VRAM below the visible screen. Text, small fills,
memory-to-screen blits and stretches stay in the DIB engine, which writes
through the write-combined BAR1. GPU work is asynchronous: an operation is
kicked and the driver returns. `accel_busy` records outstanding work;
the DIB engine's `deBeginAccess`, the software cursor, mode sets, screen
switches and Disable wait for it (REF poll, then the loud wait of 2.5).
Each operation brackets itself with `CURSOREXCLUDE` while the software
cursor lives in the framebuffer.

**The flat pushbuffer writes.** The driver is 16-bit small-model code,
yet writes the GPU's methods itself with `pushbuf/pb.c`, compiled 16-bit:
each region (64 KiB pushbuffer, IB ring, control page, fence page) gets a
DPMI selector, `struct pb` holds far pointers (`PB_FAR`), and every
32-bit access to the GPU goes through `pb_rd32_16`/`pb_wr32_16`, inline
assembly that does one 32-bit load or store and preserves the upper halves
of the 32-bit registers (the code also runs at mouse-interrupt time).
Split 16-bit stores to IB_PUT once made the pusher fetch IB entries never
written; the control area takes only 32-bit accesses.

**VBE path and native modes.** DriverInit builds the VBE list (4F00,
4F01), then asks the VxD for `MODE_LIST`. When the VxD's probe found the
ROM and a screen, GDI gets the native table (640x480 to 1920x1200 at 8,
16, 32 bpp) and `SetDisplayMode` calls `MODE_SET` with the settings'
display policy and the refresh Display Properties chose; the framebuffer
then starts at VRAM 1 MiB (`fb_rebase`), with the native table's pitch (a
multiple of 256 bytes). If the VxD refuses or the set fails, the driver
logs `NATIVE SET FAILED` and uses the VBE path for the rest of the
session. On the VBE path the driver sets the mode itself through INT 10h
(the VxD has no INT 10h: `os_int10` returns -1), with the keep-memory bit
(the BIOS clear is trapped write by write under passthrough), asks 4F06
for a pitch that is a multiple of 64 bytes when the BIOS gives another
(the 2D engine needs it), and takes the BIOS's default refresh.
`NativeDisplay=0` in `SYSTEM.INI` forces the VBE path.

**Mode validation.** The INF lists a superset of modes. `ValidateMode`
and `IsModeOK` accept what the current list offers; on the native path
that is what the primary screen can take (`NV50_MODEF_FITS`, computed from
its EDID or the no-EDID cap, `native_verdicts`). `FallbackMode` starts in
640x480 at 60 Hz when the stored mode does not fit (another monitor, the
other port), and on the VBE path takes the largest offered mode inside the
requested one when the VBIOS's list shrank (it depends on what is plugged
in at POST).

**Palettes.** The 9x runtime sets the primary's palette through DDRAW16
and the display driver whatever the HAL offers, so the speed is made in
`SetRAMDAC`: one `PALETTE_SET` loads up to 256 entries (the DAC through
the display engine's mirror on the VBE path, the head's LUT natively),
instead of 768 trapped port writes; the VGA DAC ports stay the fallback.

**DOS box transitions.** `SwitchToBgnd` (a full-screen DOS box) waits for
the GPU, discards the SaveScreenBitmap copies and parks the native
display with `MODE_RELEASE` (policy LEAVE by default: the VBIOS takes the
running EVO channel itself). `SwitchToFgnd` runs `RestoreDesktopMode`,
which sets the desktop mode again (a native `MODE_SET` re-initialises the
display engine), reloads the palette at 8 bpp and re-runs the GDI
channel's self-test. `PhysicalDisable` (text mode at exit, shutdown,
driver change) releases the engine first. Around all of it nv50.drv
reports the screen to the VxD (`SCREEN_SET`, phase 8 step G4): not
Windows' first thing in `SwitchToBgnd`, in `PhysicalDisable` and before
every mode set, Windows' with the mode after every set that succeeded;
`SwitchToFgnd` itself reports nothing (its mode set does), and the core
clears the state at every native `MODE_SET` and `MODE_RELEASE`. That is
what nv50gl.dll's swap asks (`SCREEN_GET`) before it writes the desktop.
The VxD itself gives the display up first: as the display's mini-VDD it
gets the VDD's PRE_HIRES_TO_VGA call before the VBIOS's mode set
(`vxd/minivdd.c`), reports the screen lost and releases the engine
there, with a second screen's output put onto head 0 so that the VBIOS's
picture reaches both screens (the `DosSecond` switch); nv50.drv's
release, 0.1 to 0.4 s later, then finds it done. With the mini-VDD
switched off (`MiniVDD` 0), by the time the release comes
the VBIOS has taken the core channel for its own mode set: nothing is
pushed into it then, only the cursor channels go down. In a DOS VM that
has set a VBE mode the mini-VDD also traps the CRTC ports and writes the
display start's three registers as one (`DosFlip`;
`docs/plans/minivdd-plan.md`). The re-take's
core channel init waits for the engine to be idle for 500 us on end (the
unstick of the VBIOS's channel takes up to a frame and bit 31 flickers
meanwhile), and a mode set that fails is tried once more from a
re-initialised engine before the path is given up (`docs/hw/display.md`
"The core channel", "Release and DOS boxes"). The windowed DOS box is
the VDD's own work; the mini-VDD's functions take no part in it.

**The DirectDraw hand-off** (`drv16/dd.c`, `hal32/nv50dd.h`,
`docs/ddi/handoff.md`). DirectDraw talks to the display driver through
`Control(DCICOMMAND)`: `DDVERSIONINFO`; `DDNEWCALLBACKFNS` (nv50.drv keeps
DDRAW16's `SetInfo`); `DDGET32BITDRIVERNAME` (nv50.drv answers
`NV50HAL.DLL`, entry `DriverInit`, and the flat address of a 16 KiB block
it allocated once with DPMI 0501h, which lands in the shared arena, with
an LDT selector over it); `DriverInit` (the HAL builds `DDHALINFO` and its
callback tables in the block, with 16:16 pointers made from the block's
selector); `DDCREATEDRIVEROBJECT` (nv50.drv writes the current mode into
the fields the HAL pointed out and calls `SetInfo`; a mode change repeats
only this step). The block (version 4) also carries the framebuffer's
offset and window, the Windows-facing VRAM total, the GDI channel's
control page and last fence (so the HAL can wait for GDI), the
DirectDraw channel's id, control page and `struct pb` (it outlives the
DLL, which unloads whenever no program uses DirectDraw), and the flip-chain
flag that keeps SaveScreenBitmap out of the window.

**Gamma.** On the native path GDIINFO sets `C1_GAMMA_RAMP`; GDI's
`SetDeviceGammaRamp`/`GetDeviceGammaRamp` reach `DDIGammaRamp`, which
passes the WORD[3][256] ramp to `GAMMA_SET`/`GAMMA_GET`. DirectDraw's
`IDirectDrawGammaControl` and Direct3D 8's `SetGammaRamp` are expected to
end there on Win9x (`hal32/README.md` "Gamma"). The VBE path sets no gamma
capability.

**The hardware cursor** (`hwcur.c`, native modes). `SetCursor` hands
USER's CURSORSHAPE to `CURSOR_SET`; on HW the DIB engine gets a NULL shape
and draws no cursor, so the `CURSOREXCLUDE` brackets and cursor waits are
skipped. `MoveCursor` runs at mouse-interrupt time and makes no VxD call:
it writes the cursor channel's user page through a DPMI selector (wait for
`FREE >= 4`, the image's top-left, `UPDATE`). A shape the hardware cannot
show (larger than 64x64) goes to the DIB engine, for that shape only. The
VBE path keeps the software cursor throughout.

**The settings escape.** `ExtEscape(NV50_ESC_SETTINGS)` makes nv50.drv
read the settings again and, when the display policy differs from the
mode up, set the same mode again with the new one; with the same policy
it asks `DISP_RESCAN` and sets the mode again all the same when the
screens changed and the second screen is on. A new primary that
cannot take the desktop mode is stored and applies at the next start; if
the set fails otherwise, the old values go back into the VxD and are set
again (natively, or on the VBE path after an engine failure).

## 5. The DirectDraw HAL (nv50hal.dll)

The DLL is linked at image base 0xB0100000 with every section shared
(`tools/gen/w9xfix.py shared`): DirectDraw keeps one driver object with
the HAL's callback addresses for all processes, so one image serves them
all and its data (surface records, contexts, handle tables, the program
cache) is global. Consequences that shape the code:

- No C runtime: `hal32/crt.c` gives the shader compiler memory from the
  calling process's heap, `memcpy`/`memset`/`memcmp`, a heapsort and a
  `vsnprintf`. No allocation outlives the call that made it. The import
  table is in shared data and patched once, so only DLLs in the shared
  arena may be imported (KERNEL32, USER32, ADVAPI32; `check_imports.py
  --only-dlls`).
- A DeviceIoControl handle belongs to one process: `hal32/vxd.c` keeps one
  per process, keyed by process id and validated with a marker page in the
  process's private arena (`VirtualQuery`), since process ids are reused
  and `DLL_PROCESS_DETACH` does not reliably arrive.
- Nothing in a callback may take the Win16 lock (callbacks run under
  DirectDraw's and Direct3D's locks); KERNEL32 calls that thunk to 16-bit
  KERNEL are avoided.
- Every callback runs between `hal_enter` and `hal_leave`
  (`hal32/vxd.c`), which take and give back **the HAL lock**
  (`hal32/lock.h`, docs/plans/hal-lock-plan.md): one recursive lock in the
  shared data, its word the owner's thread id taken with a locked
  compare-exchange, also taken by `DriverInit` and `DllMain`. A waiter
  yields (`Sleep(0)`, then `Sleep(1)`), logs a loud line after 3 s and
  every 3 s (who waits, for whom, how long it is held, whether the owner's
  process lives, the unkicked words, whether the waiter holds the Win16
  lock), takes the lock over at once when the owner's process is gone and
  after 10 s of the same hold from a live owner. A thread that owns it and
  enters again from the same or a higher stack frame never left its last
  entry (a fault the runtime caught): the abandon rule, no wait. Every
  takeover runs `hal_recover` (unkicked words dropped, the 2D and 3D state
  emitted again, a DrawPrimitives2's per-call state and the profile's
  open categories forgotten; a table the old owner was halfway through is
  not repaired). `hal_leave_fault` is the fault handler's (item 12).
  Uncontended, the lock costs a locked compare-exchange and a few stores
  per entry: 15 ns measured alone, nothing to see in 3DMark2001 SE (lock
  on 23251, off 23262, means of three runs, 2026-11-14; docs/compat.md). The runtime serialises the callbacks too in every run on
  record (the Win16 lock and another, docs/ddi/runtime.md section 5), so
  the lock waits only after a death or a fault. Registry switches
  (`HKLM\Software\nvlegacy\nv50`): `LockOff`, `LockHoldMs`, `LockTest`,
  `LockTestPid`, `LockCensus` (vxd.c). Also there: the pending flip poll
  and the profile; and what a thread may do without the lock: `hal_log`,
  the VxD handle table (slots claimed with a compare-exchange),
  `hal_process_alive`.
- Every callback is a `HAL_ENTRY` (`hal32/hal.h`) and runs inside **a
  structured-exception frame** (`hal32/guard.c`, `hal32/seh.h`,
  docs/plans/seh-plan.md, stabilisation item 12): `hal_call` links a
  registration record at `fs:[0]` around `hal_enter`, the body and
  `hal_leave` (a 20-instruction trampoline, a top-level `__asm__`: GCC
  for 32-bit Windows has no `__try`). A fault inside reaches this frame first (it is the
  faulting thread's innermost); the handler, a stage machine that goes
  on with the next stage if one of its own stages faults: logs the fault
  before anything else (`FAULT in <entry> (pid, tid): code at eip
  (nv50hal+offset); registers; stack; lock depth; unkicked words`; 8
  full lines a process, then powers of two); writes the entry's fault
  answer (an error in the result field and HANDLED, never NOTHANDLED,
  which would send Blt and Lock to the emulation; the creations and
  DestroySurface free what the HAL holds of their surfaces, because the
  runtime never destroys them after a failure); gives back what the entry
  held (`hal_leave_fault`: `hal_recover`, the lock released, or one level
  for a nested entry); unwinds the frames below with KERNEL32's
  `RtlUnwind`; and jumps back into the trampoline, which returns the
  answer to the runtime with the caller's registers. The process is never
  terminated (that wedges DDRAW.DLL's other clients). A Direct3D context
  that faults 16 times is dead: its entries answer `D3DHAL_CONTEXT_BAD`
  without running until ContextDestroy. Windows 98 dispatches the fault
  on the faulting thread with the runtime's locks held, so before item 12
  a fault hung Windows; now the application gets an error from one call
  and goes on (docs/ddi/runtime.md section 10). Cost: 4.2 ns an entry (an empty entry 3.6 ns without the frame, 7.7 ns with it); 3DMark2001 SE 0.2 % lower with the frame in four pairs of runs (docs/compat.md). Switches:
  `SehOff` (no frame), `SehTest`, `SehTestPid`, `SehTestAfter`,
  `SehTestCount` (fault injection, `haltest fault`).

| File | Role |
| --- | --- |
| `nv50hal.c` | `DllMain` (the SSE2 check), `DriverInit` (DDHALINFO, caps, callback tables, mode list), `GetDriverInfo`, logging |
| `surface.c` | `CreateSurface`, `DestroySurface`, `Lock`, `GetAvailDriverMemory`, the two VRAM budgets |
| `blt.c` | the DirectDraw channel, `Blt` on NV50_2D, fences, the GDI ordering, `GetBltStatus` |
| `flip.c` | `Flip`, `GetFlipStatus`, `WaitForVerticalBlank`, `GetScanLine`, vsync and the frame limit |
| `vxd.c` | per-process VxD handles, `vxd_call`, `hal_enter`/`hal_leave` and the HAL lock (`hal_recover`, `hal_leave_fault`, the lock's switches, LockCensus), settings refresh |
| `lock.h` | the HAL lock itself, header-only over six hooks (host test `hal32/tests/test_lock.c`) |
| `guard.c` | the frame around every entry: `hal_call`, the trampoline, the fault handler's stages, `SehOff`, the fault injection (`SehTest`) |
| `seh.h` | the frame's portable part: the guard record, the trampoline's assembly text, the stage machine, the code filter, the log budget (host test `hal32/tests/test_seh.c`; `tools/win98/sehtest` runs it in an ordinary process) |
| `prof.c`, `prof.h` | the CPU-time profile |
| `crt.c` | the compiler's C library |
| `nv50dd.h` | the block shared with nv50.drv |
| `d3d/` | Direct3D (section 6) |
| `ddi/` | the Win9x DirectDraw/Direct3D DDI declarations, written for the project and checked against Wine, ReactOS, vmhal9x, vmdisp9x and windows-rs (`make ddi-check`, `ddi/SOURCES.md`) |

**Surfaces as buffer objects.** `CreateSurface` allocates a VRAM BO per
off-screen surface (`BO_ALLOC`, pitch-linear, `CPU_MAP`), sets `fpVidMem`
to its BAR1 address and `lPitch` to a multiple of 64 bytes (the 2D
engine's rule), and keeps the BO handle, GPU address and last fence in a
`SURFREC` that `DDRAWI_DDRAWSURFACE_GBL.dwReserved1` points to. The
primary is GDI's screen. Flip chains live in the scanout window: the front
buffer at its offset 0 (GDI's screen), the back buffers one 64 KiB-aligned
frame apart after it; one chain at a time, and a chain that does not fit
gets `DDERR_OUTOFVIDEOMEMORY`. Textures stay DirectDraw surfaces,
pitch-linear, one per mip level; Z buffers are block-linear (section 6).
Every BO a surface owns is handed to the process with `BO_OWN`.

**Pitch-linear and block-linear.** What the CPU, GDI, DirectDraw's
emulation and the display read stays pitch-linear. What the 3D engine
renders into or samples is block-linear (the G92 refuses a linear colour
target together with a Z buffer): render targets get a block-linear
shadow, textures a block-linear copy, both made and refreshed on the
DirectDraw channel by 2D-engine copies (section 6).

**Blt** on NV50_2D: solid fills, copies, stretches (following the
emulation's measured sampling rule), the SRCCOPY ROP, source colour keys
(`OPERATION_SRCCOPY_AND`; at 32 bpp the source read as BGRX8 with a
24-bit key). Other ROPs, destination keys, key ranges, mirroring and keyed
blits from surfaces with alpha are not advertised and go to DirectDraw's
emulation. System-to-video same-format copies (managed textures) are done
by the CPU. A blit that touches the primary first waits for the GDI
channel's last fence, then for its own before returning, so nothing GDI
does afterwards can be overtaken; blits between off-screen surfaces stay
asynchronous. `GetBltStatus` is a fence check. The caps follow `ddtest`'s
comparison of every case with DirectDraw's emulation.

**Flips.** `Flip` waits for the target's GPU work, then writes the new
start with `SCANOUT_BASE`: on the VBE path the VGA CRTC start address
(CR0C/CR0D/CR35, through the display engine's MMIO mirror; 4F07 would
take 32 ms), natively `HEAD_SET_OFFSET` and an UPDATE on the EVO core
channel, on both heads with the second screen on. The display takes a
start only at its take point (`SCANOUT_STATUS.take_line`: on the VBE path
the picture's height, measured 33 lines before the blank; natively the
start of vertical blank), so a flip never tears. A flip counts as done
once the line counter has passed the take point after the write, with the
time since the write as a fallback for callers that poll rarely. Lock and
Blt on the buffer leaving the screen wait until then (`flip_wait_for`).
One start is pending at a time: no true triple buffering. No
`FlipToGDISurface` callback. `WaitForVerticalBlank` and `GetScanLine` use
`SCANOUT_STATUS`; under scaling GetScanLine maps the sink's raster onto
the desktop's rows.

**Vsync, the frame limit and FLIP_LEAD.** Each Flip gets a rule from
`core/settings.c nv50_flip_rule`, combining the `vsync` setting
(application / always on / always off), `fps_max` (none, or 15 to 200 in
steps of 5) and the application's `DDFLIP_NOVSYNC`/`DDFLIP_INTERVALn`
(DX8 presentation intervals):

- `takes`: take points between two starts; a Flip is answered
  `DDERR_WASSTILLDRAWING` until the last start has been taken that often
  (the runtime's `DDFLIP_WAIT` loop retries). A frame limit that is a whole
  number of refreshes while flips wait (30 fps at 60 Hz) is counted here.
- `latest` (vsync off): a Flip is never held for the display; a start not
  taken yet is replaced by the newer target, written by the next Flip or
  the first HAL entry after the take (`flip_poll`). One start per frame
  reaches the display.
- `nowait`: Lock and Blt on the buffer on screen do not wait (tearing in
  its content, as vsync off means).
- `min_us`: a frame limit kept by time (QueryPerformanceCounter), when it
  is not a whole number of refreshes or vsync is off.

Under `latest`, a Direct3D frame whose GPU work is not done does not hold
Flip: it waits in `flip_queued` and is written by the first HAL entry that
finds the work done ("running ahead"). To keep the CPU from queueing
hundreds of frames inside one refresh (which froze and jumped the
animation), every Direct3D Flip under `latest` first waits for the GPU
work of the Flip **`FLIP_LEAD` = 2** flips before it (`flip_lead`,
`nv50_flip_lead`): at most two frames ahead, the GPU always fed. Caps:
`DDCAPS2_FLIPNOVSYNC`, `DDCAPS2_FLIPINTERVAL`, DX8 intervals IMMEDIATE and
ONE..FOUR. Vsync, GetScanLine and the frame limit follow head 0 (the
primary screen).

**Lock.** `Lock` waits for the surface to leave the screen, resolves a
render target's shadow into the linear surface, waits for the surface's
last fence, waits for the GDI channel when the memory is in the scanout
window, and lets DirectDraw compute the pointer from `fpVidMem`
(`DDHAL_DRIVER_NOTHANDLED`); there is no Unlock callback. A writable Lock
marks the linear side newer, so the next draw or texture use copies it
back. Lock always waits (no `DDLOCK_DONOTWAIT` early return). Z buffers:
section 6.

**Palettes.** The HAL has no palette callbacks; see nv50.drv.

**VRAM budgets.** Two counters (`surface.c`): `vid_used` counts the
application's surfaces against `vid_total()` (the 256 MiB-capped total
less the scanout window), which `GetAvailDriverMemory` and the caps
report; `vid_gpu_used` counts the HAL's GPU-only copies (texture copies,
shadows at every sample level, 8x intermediates, Z companions, the 3D
context's buffers) against the heap beyond the window, instance memory, a
32 MiB margin and the Windows total. A refusal is logged where it happens;
an FSAA level that does not fit falls back one level.

**Process reclaim.** Section 2.7. The HAL's own records of a dead process
(its `SURFREC`s and `vid_used`) go only with DirectDraw's cleanup; the
3D context's buffers go when the last attached process detaches or is
found gone (`nv50hal.c attached`).

**Overlays** are not offered (`DDOverlay` reports none).

## 6. The Direct3D HAL

Direct3D lives in `hal32/d3d/` of the same DLL. The 9x runtimes reach it
through `DDHALINFO` (flat pointers to the global driver data and the DX3
callback table), `GetDriverInfo` (D3DCallbacks2/3, extended caps, Z
formats, the parse-unknown-command callback, Miscellaneous2 callbacks
`CreateSurfaceEx`, `GetDriverState`, `DestroyDDLocal`, more surface caps
for cube maps) and `GetDriverInfo2`.

| File | Role |
| --- | --- |
| `init.c` | DDHALINFO's D3D part, the DX7 caps and texture/Z formats, `GetDriverInfo2` (DXVERSION, `GETD3DCAPS8`, the DX8 format list with multisample types, multisample quality levels) |
| `context.c` | `ContextCreate`/`Destroy`, the surface handle table (16384 slots keyed by DirectDraw local and handle, hash-indexed by `hidx.h`), `CreateSurfaceEx`, PsDebug and Profile |
| `dp2.c` | the DrawPrimitives2 token loop, state blocks, vertex declarations |
| `draw.c` | the draw path: keys, program cache, constants, render states, viewport, streams, indices, primitives |
| `tnl.c` | transforms, lights, material, clip planes into the fixed-function constants |
| `texture.c` | texture copies and their uploads, TIC slots, the TSC cache, bindings, conversions, colour keys |
| `texmap.h` | the Direct3D formats and sampler states as `pushbuf/g3d_tex` descriptions (header only, tested on Linux) |
| `shadow.c` | render-target shadows, multisampled shadows and resolve, Z companions, the 16-bit Z buffer's twin |
| `zpass.c` | the 16-bit Z lock's conversion pass on the card |
| `hw.c` | the 3D engine's buffers (code, local memory, stack, TIC/TSC tables, constant buffers, vertex ring) and the framebuffer binding |
| `shader.c` | DX8 vertex and pixel shader tokens, kept in a 2 MiB arena by (context, kind, handle) |
| `legacy.c`, `legacy.h` | DX5/DX6 texture render states mapped to stage 0 |
| `idx.h`, `vtx.h`, `zconv.h`, `texconv.h`, `hidx.h` | header-only helpers (SSE2 index scans, vertex copies, Z conversion, texel conversion, hash index), tested on Linux by `hal32/tests/` |

The texture layout and the TIC and TSC words are not the HAL's own:
`pushbuf/g3d_tex.c` builds them from API-neutral descriptions for the HAL
and the OpenGL driver (step G3 of phase 8, below and section 11).

**The DP2 token loop** (`dp2.c`). `DrawPrimitives2` walks every token by
its DDK payload size; tokens it does not know go to the runtime's parser,
which says where to resume. State tokens (`RENDERSTATE`,
`TEXTURESTAGESTATE`, `SETTRANSFORM`, `SETLIGHT`, `SETMATERIAL`,
`SETCLIPPLANE`, `VIEWPORTINFO`, `ZRANGE`, `SETRENDERTARGET`, shader and
constant tokens, stream and index bindings) only update the context's
shadow state and dirty bits; `CLEAR`, `TEXBLT`, `BUFFERBLT` and the draw
tokens act. `SETPALETTE`/`UPDATEPALETTE`, `VOLUMEBLT`, the patch tokens
and `SETPRIORITY`/`SETTEXLOD`/dirty rects are walked and logged but do
nothing: palettized and volume textures and patches are not offered.

**Shadow state and dirty groups.** Each context (`D3DCTX`, up to 32)
holds the render states, eight stages of texture stage states (as sent,
with DX8 filter values mapped to DX7 numbers), transforms, up to 128
lights keyed by the application's index, material, viewport, clip planes,
16 streams, the index buffer, the vertex layout and shader handles,
constants, and `struct ff_d3d_state` for the fixed-function keys. Dirty
groups (`D3DDIRTY_RS`, `_VIEWPORT`, `_VSCONST`, `_PSCONST`) mark what the
next draw emits; a render state set to the value it has, or one no
constant reads, rebuilds nothing.

**The draw path** (`draw.c`), per draw:

1. Bind the framebuffer (`d3dhw_bind`): the render target's shadow and
   the Z buffer (or companion); copy the linear side into the shadow if it
   is newer.
2. Bring the textures up to date: the block-linear copy is made at the
   first draw that samples a texture and refreshed by 2D-engine copies
   when a level was written (Lock, Blt) or rendered into; new TIC/TSC
   entries are written by the CPU only while no queued work can read them,
   then `TIC_FLUSH`/`TSC_FLUSH` and the texture cache invalidation.
3. Pick the programs: fixed-function keys from the state
   (`ff_build_keys`), or the application's shader with the state it
   depends on; look them up in the program cache, compile on a miss
   (section 8).
4. Constants: the fixed-function layout (`shader/frontend/ffconst.h`,
   computed by `tnl.c`) or the application's, with `def`s patched and
   ps 1.x values clamped; only the words that differ from the HAL's copy
   of each constant buffer go out (`g3d_cb_update`, `CB_ADDR`/`CB_DATA`).
5. Render states that are 3D-class state (depth, stencil, blend, alpha
   test, cull, fill, shade, colour mask, polygon offset, point state), the
   viewport.
6. Vertex streams: the vertices the draw uses are copied from system
   memory into the vertex ring and bound as one vertex array per
   attribute. Indices go inline.
7. The primitive.

The pushbuffer is kicked at the end of the DrawPrimitives2 call or when
the ring wraps (section 7).

**Vertex streams and the vertex ring.** The runtimes keep vertex and index
buffers in their own system memory, and the HAL is never told of their
locks (no execute-buffer callbacks), so each DrawPrimitives2 call's
vertices are copied once into a 16 MiB VRAM ring of four 4 MiB segments,
each guarded by the fence of its last use; IMM tokens copy their inline
vertices. A DX8 draw copies, per stream its layout reads, the vertex range
it uses (each stream 16-byte aligned) and binds one hardware vertex array
per attribute at its stream's copy plus the element's offset. One layout
type (`D3DVLAYOUT`) serves FVF codes and DX8 declarations (`FLOAT1-4`,
`D3DCOLOR`, `UBYTE4`, `SHORT2/4`, `SKIP`; up to 16 streams). A copy made
earlier in the same DrawPrimitives2 call is reused; a draw that would bind
what is bound binds nothing. Strides shorter than the layout are accepted;
user-memory streams copy exactly the vertices drawn.

**Indices.** Always pushed inline as `VB_ELEMENT_U16` (or `U32`) words,
rebased to the copied range, 16 bytes at a time with SSE2 (`idx.h`); DX7
indexed tokens in packets of up to 2047 words. The index range is scanned
on the CPU (an application's `MinIndex`/`NumVertices` are not trusted).
There is no GPU index fetch. 32-bit indices are supported
(`MaxVertexIndex` 0xFFFFF).

**Textures** (`texture.c`, over `texmap.h` and `pushbuf/g3d_tex.c`). Each
texture keeps its DirectDraw surfaces and
gets one block-linear copy of the whole chain in Mesa's 2D miptree layout
(per level a tile mode from its height, pitch aligned to 64 bytes, rows to
the tile height); cube maps use Mesa's layout (faces in D3D's order, each
a mip chain, the face stride aligned to level 0's tile). A texture's TIC
entry is its slot (0 to 1023); sampler states become TSC entries through
a cache of 512 (when full, the HAL waits for the channel and starts
again); the tables hold 2048 entries each. Formats: A8R8G8B8, X8R8G8B8,
R5G6B5, A1R5G5B5, A4R4G4B4, DXT1 to DXT5 (blocks copied as BGRA8 texels;
rows that are not 64-byte aligned realigned by the CPU through the vertex
ring), the bump formats V8U8, X8L8V8U8, Q8W8V8U8, V16U16, and L6V5U5,
which the G92 reads with unsigned 5-bit du/dv: its copy is X8L8V8U8,
converted by the CPU at every upload with D3D's normalisation
(`texconv.h`). Cube maps with mip levels in every format; no volume or
palettized textures. Anisotropic filtering takes `MAXANISOTROPY` up to 16;
the `aniso` setting forces a minimum level on linear minification. A lower
mip level or a cube face set on its own samples nothing (the runtimes
never hand one over). `TEXBLT` copies level by level with the CPU; managed
textures arrive as system-to-video Blts. The split since phase 8's step
G3: `g3d_tex` holds the layout (level offsets, tile modes, pitches, the
face stride, the size), the formats' hardware side (TIC word 0, block
size, the 2D engine's raw-copy format), the TIC entry and the TSC entry
from filter, wrap per axis, anisotropy, LOD bias and range, border colour
and the cube clamp as a flag; `texmap.h` maps the DirectDraw formats and
the stage's sampler states onto them (PsDebug's switches and the forced
anisotropy included); `texture.c` keeps the surfaces, the slots, the TSC
cache, the bindings and the uploads. `hal32/tests/test_texmap.c` holds
the result to what `texture.c` wrote before the move, word for word over
5.35 million cases (and `zpass.c`'s depth entries over 8836).

**Render targets and Z.** The 3D engine draws into a block-linear shadow
(kind 0x70) of each render target; the linear surface stays what
DirectDraw, GDI and the display see. Whichever side was written last is
the newer one, and the 2D engine copies on the DirectDraw channel, in
order with the 3D work: linear to shadow before drawing, shadow to linear
before a Blt from or onto the surface, a Flip to it or a Lock of it.
Shadows follow the memory, so flip chains keep theirs. **Z buffers are
always block-linear Z32_FLOAT** (kind 0x40), or Z32_FLOAT with 8-bit
stencil (kind 0x60), whatever depth the application asked for (D16,
D24X8, D24S8): the core has no typed heap for the bank-swizzled Z16 and
Z24S8 kinds, and a float depth buffer is at least as precise as 24-bit
fixed point over [0, 1]. A Z buffer bound with a target of another sample
count gets a companion at that count (the two never share contents). 4x
and 8x Z buffers and companions are compressed. Stencil is one-sided.

**The Z lock twin.** Most Z buffers cannot be locked
(`DDERR_CANTLOCKSURFACE`). A 16-bit one can, because games read depth
(Motorhead's lens flares): it has a linear R16 twin, which Lock returns,
and an R32 staging buffer in system memory. When the buffer was drawn into
since the last Lock, the depth is converted on the card (`zpass.c`): the
Z32_FLOAT buffer is bound as texture 0 (TIC/TSC entry 2047, unnormalised
coordinates, point sampling: `g3d_tex`'s `G3D_TEX_RECT` and
`G3D_TIC0_Z32F`), one quad runs the internal program
`SH_INT_ZCONV16_FP` into an R16_UNORM target, which M2MF copies into the
twin in bands of 512 KiB, each with its own fence. `round(z * 65535)` is
bit-exact against the CPU rule in `zconv.h` (checked on 1.92 million
depths on the card); the CPU conversion stays as the fallback. After a
writable Lock the CPU converts the changed bands back and M2MF writes the
depth before the next draw (`zeta_upload`).

**FSAA** (`shadow.c`, `core/msaa.h`, `docs/plans/fsaa-plan.md`). A shadow
may hold 2, 4 or 8 samples a pixel: a block-linear surface of
`(w << ms_x) x (h << ms_y)` elements (2x = 2x1, 4x = 2x2, 8x = 4x2) of a
multisampled kind, `MULTISAMPLE_MODE` with the targets, the scissors and
viewport in pixels. That happens when the application asks for a DX8
multisample type on the surface, or when the `fsaa` setting forces a
level on the flip chains Direct3D draws into. The copy to the linear
surface is then the 2D engine's bilinear resolve (Mesa's
`nv50_blit_eng2d` parameters; 8x in two box passes through a 2w x h
intermediate), the copy from it a point-sampled replication into each
pixel's block; who copies when is unchanged, so Lock and Blt of a forced
back buffer work as before. `MULTISAMPLE_ENABLE` follows
`D3DRS_MULTISAMPLEANTIALIAS`, `MULTISAMPLEMASK` goes into `MSAA_MASK`.
The DX8 format list offers types 2, 4 and 8 on X8R8G8B8, A8R8G8B8,
R5G6B5, D16, D24X8 and D24S8, each backed by `d3d8test fsaa`.

**State blocks.** On the DX8 runtime state blocks are the driver's job,
for non-pure devices too. Between `STATESET` BEGIN and END the recordable
tokens are copied raw into the block, not executed (except
`MULTIPLYTRANSFORM`, which D3D8 applies at once); EXECUTE replays them
through the normal token path; CAPTURE rewrites each recorded value from
the current state. Blocks live in a 1 MiB arena in the shared data,
compacted when full.

**Legacy DX5/DX6** (`legacy.c`). Pre-DX7 contexts (interfaces 1 and 2)
send DX5/DX6 render states, which the HAL maps to stage 0 the way Wine's
ddraw does: `TEXTUREHANDLE` binds stage 0, `TEXTUREMAPBLEND` (DECAL,
COPY, MODULATE with the texture's or the vertex's alpha, MODULATEALPHA,
DECALALPHA, ADD), `TEXTUREMAG`/`MIN` to the three filters, addressing,
border colour, LOD bias, anisotropy. The last write wins, so a runtime
that translates as well is followed. Nothing runs per draw; DX7 and later
contexts are untouched. Those interfaces have no hardware T&L, so the
runtime lights with its own DX6 rules.

**Colour keying in the shaders** (DX5 to DX7 `COLORKEYENABLE`). With the
state on and a source colour key on stage 0's texture, the pixel key's
`ckey` makes the program discard texels within the key's range in all
four channels (decoded per surface format into `c[12..13]`). Stage 0 only,
as Wine; the filtered sample is compared, so bilinear filtering leaves a
one-texel fringe. `COLORKEYBLENDENABLE` is not done.

**Fog, dither, polygon offset, point sprites.**

- Vertex fog is computed by the fixed-function vertex program, table fog
  (LINEAR, EXP, EXP2) by the pixel program from depth; behind an
  application's shaders the same stages are epilogues (section 8), with
  their constants in the aux constant space.
- `D3DRS_DITHERENABLE` into a 16-bpp target: the 3D class has no dither
  switch, so the pixel program applies a 4x4 ordered (Bayer) dither last,
  computing the ideal step and writing the middle of its 8-bit bucket so
  the ROP's rounding lands on it. 32-bpp targets ignore the state.
- `ZBIAS` (DX5-DX8) is a polygon offset toward the viewer: factor -n,
  units -n steps of the depth format the application asked for (Wine's
  legacy depth bias).
- Points: the size comes from the vertex program's point size output
  (`D3DRS_POINTSIZE` or the vertex's PSIZE, the scale factors, clamped to
  `POINTSIZE_MIN` and the smaller of `POINTSIZE_MAX` and 64); points other
  than one pixel and every sprite use `POINT_SPRITE_ENABLE` (D3D's
  square), and `D3DRS_POINTSPRITEENABLE` replaces every texture coordinate
  the pixel program reads by the point coordinate
  (`POINT_COORD_REPLACE_MAP`, origin upper left).

Pixel centres: the half-pixel offset is in the viewport translation;
XYZRHW vertices go through a pass-through program that maps screen
coordinates back to clip space. With `SCREEN_Y_CONTROL` 0 window y is
D3D's y. Lines follow the hardware's (GL) rules.

**Caps policy** (rule 1). A cap goes in only with a passing conformance
test (`tools/win98/d3dtest`, `d3d8test`, `shader/tests`); caps that need a
VM confirmation land in their own commit after it. The caps live in
`hal32/d3d/init.c` (DX7 `D3DHAL_GLOBALDRIVERDATA` and extended caps, DX8
`caps8`). The device reports hardware T&L with 8 active lights, 6 user
clip planes, 8 texture stages, 4096x4096 textures, anisotropy 16, point
size 64, 16 streams, 32-bit indices, vertex shader 1.1 with 256
constants, pixel shader 1.4 (`MaxPixelShaderValue` 8), and multisample
types 2, 4, 8. Not reported: vertex blending, volume textures, palettized
textures, W-buffering, `COLORKEYBLEND`.

**What the DX9.0c runtime does with a DX8-level device.** The HAL is a
DDI 8 driver, as vmhal9x is: `DDHALINFO_GETDRIVERINFO2` is set, and
`GetDriverInfo2` answers `DXVERSION`, `GETD3DCAPS8`, the DX8 format list
and multisample quality levels; every other query (including
`GETD3DCAPS9`) gets `DDERR_CURRENTLYNOTAVAIL`. The 9.0c runtime serves
ddraw, d3d8 and d3d9 applications through this one driver, converting
DX9 calls onto the DX8 token stream itself, so DX9 applications run with
the DX8 feature set (shader models 2 and 3 are not available).
`ContextCreate` names the application's interface: 5 for DX9, 4 for DX8
(both send DX8 filter values, mapped to the DX7 numbers), 3 for DX7, 2
for DX6 and 1 for DX5 (the legacy mapping above).

## 7. How a frame flows

A Direct3D 8 game in full screen, vsync on, single-sample:

1. **Recording.** The game's draw calls and state changes go into the
   runtime's command buffer. The runtime hands it to the HAL as one
   `DrawPrimitives2` call when the buffer fills or at `Present`.
   `hal_enter` first runs `flip_poll` (a start that waits for a take
   point is written) and refreshes the settings if 250 ms passed.
2. **The token walk** (`dp2.c`). State tokens update the context's
   shadow state. Each draw token runs the draw path of section 6: the
   render target's shadow is bound, textures and programs are made
   current, and methods are written into the DirectDraw channel's
   pushbuffer, which lives in VRAM and is written through the
   write-combined BAR1. The vertices are copied into the vertex ring.
   *Sync point:* reusing a ring segment waits for the fence of its last
   use; writing a TIC/TSC entry or resetting the program cache may wait
   for the channel.
3. **Submission.** At the end of the call (or when the ring wraps) the
   HAL appends `REF_CNT` with the next sequence (`pb_ref`), closes the
   segment into an IB entry and writes IB_PUT into the channel's control
   page in BAR0 (`pb_kick`). No ioctl, no ring-0 transition.
4. **PFIFO.** The pusher reads the new IB entry, fetches the pushbuffer
   segment through the channel's VM and hands the methods to PGRAPH by
   subchannel (M2MF, 2D, 3D) in order.
5. **PGRAPH** executes the methods with the channel's context: the 3D
   engine runs the vertex and fragment programs from the code segments
   and draws into the block-linear shadow. When the engine has gone idle
   the puller sets the reference counter: the CPU sees the sequence at
   control page +0x48.
6. **Present → Flip.** The runtime calls `Flip`. The HAL computes the rule
   (`nv50_flip_rule`); if the last start has not been taken yet, Flip
   answers `DDERR_WASSTILLDRAWING` and the runtime retries. Otherwise the
   back buffer's shadow is copied into its linear surface by the 2D
   engine on the same channel (a resolve at FSAA levels), submitted with
   its own REF.
7. **Writing the start.** *Sync point:* the HAL waits for the target's
   last fence (REF), then calls `SCANOUT_BASE` (DeviceIoControl into the
   VxD). VBE path: the core writes the VGA CRTC start through the display
   engine's mirror. Native path: the core pushes `HEAD_SET_OFFSET` for
   each head up and an UPDATE into the EVO core channel; the display arms
   it for the next vertical blank.
8. **The display** switches to the new start when its raster reaches the
   take point. The HAL counts take points from `SCANOUT_STATUS` (the next
   Flip, `GetFlipStatus`, and every Lock or Blt on the buffer that left
   the screen wait for it).

With vsync off the same steps run under the latest-wins rule: Flip is not
held, a Direct3D frame whose GPU work is not done waits in `flip_queued`
and is written by the first HAL entry that finds it done, and each Flip
waits for the GPU work of the Flip two before it (`FLIP_LEAD`). With FSAA
forced, step 6's copy is the resolve. A windowed application's "flip" is
a Blt from its back buffer onto the primary, which first waits for the
GDI channel.

**GDI alongside.** GDI's drawing reaches nv50.drv, which writes its own
pushbuffer on the GDI channel and kicks it the same way; the DIB engine's
`deBeginAccess` waits for it before the CPU touches the screen. The HAL
waits for the GDI channel's last fence (mirrored into the shared block at
every GDI kick) before it touches the primary. The two channels never
wait for each other in the GPU.

## 8. The shader compiler

`shader/` turns D3D shader bytecode and fixed-function state into NV50
machine code plus the 3D-class state the HAL programs. It builds with GCC
for the Linux tests and with MinGW into nv50hal.dll (without the IR
printer and the simulator). `shader/include/shader.h` is its only public
interface.

```
 D3D tokens --sh_parse_tokens (d3dsm.c)--> vec4 IR --+--> NV50 backend --> sh_program
 FF key ---- sh_build_ffvs/ffps ---------> vec4 IR --+    (lower, opt,     (code + sh_nv50_info)
 internal -- sh_build_internal ----------> vec4 IR --+     ra, emit, link)
                                                     +--> CPU interpreter (tests only)
```

**Front ends.**

- `frontend/d3dsm.c`: a generic D3D9 token decoder for every version
  (fixed parameter counts in 1.x, the length field from 2.0, comments,
  END), then translation of `vs_1_0`/`vs_1_1` and `ps_1_0` to `ps_1_4` into
  the IR. Every D3D modifier, the ps 1.x range clamp, co-issue, the ps 1.x
  texture-addressing ops (`texbem`, the `texm3x*` family, `texreg2*`,
  `texdepth`) and the matrix macros are made explicit there. sm2 and sm3
  decode but stop with `SH_ERR_UNSUPPORTED`; the HAL passes
  `SH_LEVEL_SM1`. The compile-time state D3D takes from outside the shader
  (texture types bound to ps 1.x stages, projection flags, the register
  range, the epilogues) is in `struct sh_parse_opts` and in the cache key.
- `frontend/ffvs.c`, `ffps.c`: the fixed-function generators, from keys
  built by `ffkeys.c ff_build_keys` (`frontend/keys.h`). The vertex key:
  XYZRHW, blending and tweening, normals, lighting with the count of each
  light type, material sources, specular and local viewer, fog mode
  (and OpenGL's eye distance, `fog_eye`, phase 8 G10),
  point size, per stage texture coordinate generation, source, dimensions,
  transform and projection (and, phase 8 G21, OpenGL's lighting rules
  `gl_light` and its generation per component `tc_glgen`, set by
  `ff_gl_vertex` for OpenGL only). The pixel key: per stage colour and alpha
  operations and arguments, the texture type, bump mapping, result
  register; specular add, fog mode (and OpenGL's |z| per fragment,
  `fog_abs`), dither and colour key. Keys are
  canonical bytes (no padding, unused fields zero), hashed for the cache.
  Constant-only state never enters a key; alpha test, cull, blend and
  depth stay hardware state. `ffconst.h` is the constant layout the HAL
  fills. `FF.md` is the contract and lists the formulas and sources.
- `frontend/internal.c`: the programs the HAL draws for itself: a
  pass-through position program and `SH_INT_ZCONV16_FP`.
- Epilogues, appended by the front end as D3D's fixed-function stages
  after a shader: the fog stage behind a ps 1.x shader (`fog.c`,
  `ps_fog`), user clip distances behind a vertex shader (`vs_clip_mask`,
  `dp4(oPos, plane)`), the point size clamp (`vs_psize_clamp`) and the
  16-bpp dither (`dither.c`, `ps_dither`). The fixed-function programs
  have the same stages built in, and the colour key's discard in the
  pixel program.

**The IR** (`shader/ir/`, contract `shader/ir/README.md`). A linear list of
vec4 instructions with swizzles, write masks, source modifiers (abs, neg,
bias, bx2, complement, x2), result shift and saturate, structured control
flow, and an I/O slot table linked by semantic. Register files: temps,
inputs, outputs, float/int/bool constants, immediates, address and loop
registers, predicates, and `BUMPENV`, the driver-side aux constants
(bump-env matrices, fog behind a shader, clip planes). Everything a D3D
shader means is explicit: the backend never sees D3D tokens or versions.
Every front end finishes with `ir_compute_usage` and `ir_validate`.

**The backend** (`shader/backend/nv50/`, contract in its `README.md`):

| Stage | File | What |
| --- | --- | --- |
| lowering | `lower.c` | IR to a scalar LIR: swizzles resolved, abs/neg on the instructions that take them, source modifiers as add/mad, shift as mul, saturate on add/mad, the ps 1.x clamp as max+min, macros (m4x4, lit, dst, expp, logp, lrp, cnd, cmp, nrm, sincos, pow, crs) expanded exactly, cube coordinates divided by the major axis, projection by `rcp(w)`, kill as a predicated discard |
| optimisation | `opt.c` | copy propagation, coalescing into register blocks, dead code removal, texture write masks packed from the first register |
| register allocation | `ra.c` | linear scan over live intervals, first fit; register blocks (texture operands and results, the fragment result registers at `$r0`) are intervals of width > 1; **texture blocks start on a multiple of 4** |
| emission | `emit.c`, `isa.h` | 64-bit long forms only (128 registers), every encoding with its envytools/Mesa source; the texture wait |
| linkage | `link.c` | the I/O layout, `sh_nv50_info` (attribute enables, result map, interpolants, FP control, register counts, constant usage), `sh_nv50_link` (Mesa's `nv50_fp_linkage_validate` without geometry programs), the constant upload contract (`sh_nv50_build_user_cb`/`_aux_cb`) |

Two constant spaces per stage: c-space 0 holds the application's (or the
fixed-function) constants, c-space 1 the aux constants. Immediates are
`mov` instructions, never constants.

**Hardware rules the backend obeys** (each measured on the card;
`shader/backend/nv50/README.md` sections 4-6, `docs/hw/STATUS.md`):

- A texture fetch's results arrive asynchronously; a read waits only if
  it reads the fetch's first destination register. The backend writes only
  the components that are read, packed from the first register, and emits
  `mov b32 # $rfirst` before an instruction that touches the results
  without reading the first register.
- The wait covers the aligned group of four registers the first register
  is in, so texture blocks start on a multiple of 4 and two fetches in
  flight never share a group (3DMark2001's Advanced Pixel Shader water).
- `ISA_FLAGS` = `MUL_ZERO_WINS`: 0 times anything, NaN and infinity
  included, is +0, D3D9's rule. The simulator runs in that mode.
- `texauto cube` needs the major axis at +-1: the card picks the face but
  does not divide the other coordinates.
- An exit flag on a predicated instruction ends the program even when the
  predicate is false; exit goes only on unpredicated instructions (or an
  `exit nop`).
- No `mul.sat` before G200; saturate folds into add/mad or an
  `add.sat x, -0.0`. G92's saturate does not flush NaN.
- `ld c[]` at or beyond the bound size reads 0. Bound sizes are multiples
  of 256 bytes, and the padding is zeroed.
- Flat shading flattens the interpolants `SEMANTIC_COLOR` names, so the
  COLOR0/COLOR1 inputs are placed first in every fragment program. It
  holds them at the provoking vertex's c / w (wrong under perspective),
  so under D3DSHADE_FLAT and GL_FLAT the pixel programs take their
  colours as flat inputs instead (`ffps_key.flat`, `ps_flat`;
  docs/hw/3d.md, 2026-11-17).
- 1D textures are sampled as 2D of height 1.
- Cube maps filter within a face. On the card that needs CLAMP_TO_EDGE
  addressing on the faces (with WRAP, linear filtering pulls in a face's
  opposite edge); the card-test runner sets it, and the HAL forces it on
  cube samplers whatever the application's address states say (since
  2026-11-15; since step G3 the flag `G3D_SAMPLER_CUBE` of
  `pushbuf/g3d_tex.h`, which `hal32/d3d/texture.c` `sampler()` sets and
  gl/ will set for its cube maps).

**The CPU interpreter** (`shader/interp/`, Linux only) executes the IR
with libm floats and a small software sampler; it is the executable
definition of the IR and the test oracle. **The ISA simulator**
(`shader/backend/nv50/sim/`) decodes the emitted code with envytools'
`g80.c` tables (independently of the backend's encoder) and computes with
envytools' bit-exact FP and SFU models; every remaining difference from
the interpreter is one of the rows the backend README tabulates (the SFU
approximations, flush-to-zero, mad rounding, `MUL_ZERO_WINS`). The same
fixtures then run on the card (`shader/tests/gpu`, `make hw-test`).

**The program cache in VRAM** (`hal32/d3d/draw.c`). Up to 160 compiled
programs, keyed by stage, the fixed-function key bytes or the application
shader's serial plus its `sh_parse_opts`, found by hash and `memcmp`. Code
is copied into the 3D context's code buffer, one 512 KiB segment per
stage (`G3D_VP_SEG`, `G3D_FP_SEG`); the program info and `def`s are copied
into the shared cache. The internal programs sit at
`D3D_CODE_INTERNAL`, 8 KiB starting 12 KiB below each segment's end (the
last 4 KiB is the prefetch pad); the cache stays below. When the table or a
segment is full the cache is reset as a whole, after waiting for the
channel (nothing may still run the old code); there is no LRU eviction.
Each program goes to a fresh place in its segment (no rewrite in place).

## 9. The display engine

Native modesetting is a port of nouveau's NV50 display code
(`nvkm/engine/disp/nv50.c` with the G84 class, and the dispnv50 side:
`core507d`, `head507d`, `sor507d`, `dac507d`). It was developed on Linux
with `nv50tool disp-*` and runs in the VxD behind the api.h display calls.
`core/disp/README.md` is the detailed account; `docs/display-policy.md` the
policy.

| Piece | File | What |
| --- | --- | --- |
| VBIOS tables | `core/bios/tables.c` | BIT, DCB outputs, connectors, I2C, GPIO, the display script table, output configs and clock compares, PLL limits and the PLL calculator, perf levels |
| init-script interpreter | `core/bios/init.c`, `devinit.c` | the 29 opcodes this card's ROM uses, as nouveau's handlers; every other opcode is traced and refused; a dry run walks scripts without a card; POST only when the card was never posted |
| I2C | `core/disp/i2c.c` | the bit-banged PNVIO ports, for scripts and EDID |
| EDID | `core/disp/edid.c` | block 0 and one extension: identity, name, input type, range limits, listed modes, detailed timings |
| EVO core channel | `core/disp/evo.c` | 64 KiB instance block with RAMHT, sync and VRAM ctxdmas, the 4 KiB VRAM push buffer, UPDATE with notifier, capabilities, the method mirror dump |
| engine | `core/disp/disp.c` | `nv50_disp_init` (the VBIOS handover, IOR power, the armed outputs), `fini`, `release`, the interrupt handler, the supervisor (stages 1.0, 2.0, 2.1 VPLL, 2.2 OnInt2 and SOR clock, 3.0 OnInt3, running the VBIOS's scripts for every output on the head), DAC load detection |
| heads and outputs | `core/disp/mode.c` | timing math, view (scaling) math, head methods, `SOR_SET_CONTROL` (single-link TMDS), `DAC_SET_CONTROL`, `nv50_disp_set_heads` (both heads in one UPDATE), DMT/GTF/1080p fallback timings, LUT writes |
| cursor | `core/disp/curs.c` | the cursor PIO channels (chid 7 head 0, chid 8 head 1, user pages at BAR0 0x647000 + head * 0x1000), cursor methods, `nv50_cursor_convert` |
| policy and API | `core/disp/native.c` | the probe, the mode table, MODE_LIST/SET/RELEASE, ports, identify, scanout base/status, palette, gamma, cursor |

**Ports and screens.** The card's two DVI-I connectors are port 1 (DCB
connector 0) and port 2 (DCB connector 1), each with an analog (DAC) and
a digital (TMDS, SOR) entry. The probe (first `MODE_LIST` or `DISP_PORTS`)
reads the ROM from PROM, the DCB, one EDID per port over DDC, and runs the
DAC load detect on a DAC no head drives; it only reads, and the VBIOS's
picture stays. A screen is digital or analog by its EDID's input byte,
analog by load detection without an EDID, else none. `DISP_RESCAN` looks
again at every port but the primary's while the path is available or up
(a screen plugged in or pulled while Windows runs; the tab calls it when
it is shown, nv50.drv on the settings escape); it touches no head, the
next mode set applies what it found, and head 0 stays on its port while
the requests name the same `primary` (`session_primary`). The primary screen
is the only one, or with two the port the `primary` setting names; head 0
drives it. A digital screen is always driven at its EDID's preferred
timing (one TMDS link, up to 165 MHz) with the desktop scaled in by the
port's scaling (centred 1:1, full, or aspect-preserving; a 0x010101 border,
because a pure black border made the capture card drop the picture); an
analog screen gets the desktop mode's own DMT timing (GTF when it declares
GTF) at the refresh the user chose, inside its range limits and the DAC's
400 MHz. Without an EDID the cap is 1024x768 at 60 Hz. The secondary
(setting on, a second screen, a timing that fits) is head 1 with its own
timing and scaler on the same framebuffer: clone on two display
controllers. Flips, the LUT and the cursor go to both heads;
`SCANOUT_STATUS` follows head 0. With no screen found, port 1 is driven
blind with both signals at the no-EDID cap.

**Mode set.** The native table is fixed: 640x480, 800x600, 1024x768,
1280x1024, 1600x1200, 1920x1080, 1920x1200 at 8/16/32 bpp (21 modes,
pitch rounded up to 256 bytes). The first `MODE_SET` (and the first after
a release) initialises the engine: the VBIOS handover, the core channel,
the cursor channels. The framebuffer starts at VRAM 1 MiB
(`NV50_NATIVE_FB_OFFSET`), inside the scanout window and above the
VBIOS's first 256 KiB. `nv50_disp_set_mode` pushes the head, view, core
surface and output methods and runs the supervisor stages inside the
UPDATE's notifier wait. The engine stays up across mode changes. A failed
set releases the engine fully and marks the native path FAILED, so
nv50.drv's VBE fallback runs against the state the VBIOS left. Every wait
has a timeout and logs the PDISPLAY state first.

**Cursor.** 64x64 A8R8G8B8 images in a 2 x 16 KiB BO, composed with
`COMPOSITION_XOR`, which matches GDI's AND/XOR model pixel for pixel
(alpha 0xff opaque, any other alpha the screen XOR the colour). The
cursor is composed before the scaler and after the LUT, so positions are
desktop pixels in every mode and depth. The shape is kept across mode
sets and releases.

**Gamma LUT.** Two 4 KiB tables in one 8 KiB BO, double-buffered: a
`PALETTE_SET` or `GAMMA_SET` writes the table not in use and points the
heads at it with an UPDATE, taken at the next vertical blank. 8 bpp: the
palette (through the gamma ramp). 16/32 bpp: the ramp with HIRES, 11 bits
per entry; the identity ramp turns the LUT off. Every mode set and release
puts the identity back.

**Release policy** (`MODE_RELEASE`, `DisplayRelease` in `SYSTEM.INI`).
Before the VBIOS gets the display back (a full-screen DOS box, Disable)
the engine is parked: interrupts off, an UPDATE in flight drained, nothing
touched until the next `MODE_SET`; head 1 is turned off first. Then LEAVE
(the default) does nothing more: the VBIOS deactivates and re-initialises
the running channel itself, and deactivating it ourselves made its INT 10h
fail to light the output at shutdown. FINI also finishes the engine as a
driver unload does; FULL then hands EVO back to the VBIOS. The next
`MODE_SET` re-initialises.

**The VBE fallback.** Without a native path (no ROM, no screen probe
result, `NativeDisplay=0`, or a failed native set) the display stays the
VBIOS's: nv50.drv sets VBE modes itself, `SCANOUT_BASE` writes the VGA
CRTC start through the display engine's mirror at 0x619400,
`SCANOUT_STATUS` reads the head the VBIOS uses, `PALETTE_SET` writes the
DAC mirror at 0x619800, the cursor is the DIB engine's, gamma is the
identity only, and `MODE_LIST`/`MODE_SET` answer `NV50_ERR_UNSUPP`
(`core/mode_vbe.c`).

## 10. The driver tab (nv50cpl.dll)

`tab32/nv50cpl.c` is an in-process COM server (`IShellExtInit` +
`IShellPropSheetExt`, vtables in C) that desk.cpl loads for this adapter
only: the INF registers it under the display class key's
`shellex\PropertySheetHandlers`. It adds its page only when the VxD
answers `GET_INFO` with the API version it was built for. The page
"GeForce" has four groups:

| Group | Controls | Mechanism |
| --- | --- | --- |
| Display | primary screen (port 1 / port 2, with each port's EDID name and signal type), second screen on/off with the reason it stays off, scaling per port, "Identify ports" | `DISP_PORTS`, `DISP_IDENTIFY` (3 s), `SETTINGS_SET`, then `ExtEscape(NV50_ESC_SETTINGS)` on the display DC so nv50.drv sets the mode again; `DISP_RESCAN` when the page is shown and every 4 s while it is (a screen plugged in later: the labels follow, and with the second screen wanted the escape is sent once); greyed when the native path is not up |
| Direct3D and DirectDraw (full screen) | vsync (application / on / off), frame limit (none, 15..200 fps; shows the refresh relation from `SCANOUT_STATUS`), anisotropic filtering (application, 2x..16x), FSAA (application, 2x/4x/8x, with the video memory the level costs at the desktop mode from `core/msaa.c` and the fallback level) | `SETTINGS_SET`; the HAL picks the values up at the next flip chain or context and within 250 ms while running; FSAA from the next game on |
| Fan | automatic (the VBIOS's curve), fixed N % (a floor), do not control; live temperature, duty and target every second | `SETTINGS_SET` (applies at once), `THERM_GET` |
| About | the VxD's API, the GPU, the display path and mode | `GET_INFO` |

Apply sends only the controls the user changed, over the VxD's current
copy. `tools/win98/nvset` sets the same values from the command line. The
DLL is an ordinary per-process DLL: x87 code, no C runtime, imports from
KERNEL32, USER32 and GDI32; comctl32 is bound at run time. It logs to
port 0xE9.

## 11. The OpenGL driver (gl/, phase 8)

Phase 8 adds a fifth binary, `nv50gl.dll`, an installable client driver
that Windows 98's own `OPENGL32.DLL` loads into a game's process
(docs/plans/opengl-plan.md sections 2 and 4). Its GL implementation is
`gl/`, which exists since G1 (2026-11-15) and runs on the card from
Linux; its Windows shell is `gl32/` (G2, 2026-11-15; below):

- **A narrow interface.** `gl/gl_drv.h` is everything a shell asks of
  gl/: open the process's GL, contexts, drawables (a back buffer and a
  depth/stencil buffer of a size and desktop format), make current, the
  336-entry dispatch table in `GLDISPATCHTABLE` order, extension
  functions by name, the copy out of a back buffer, "the channel is
  lost". `gl/gl_os.h` is everything gl/ asks of its host: memory, a log
  line, buffer objects, the channel and its fences, time, (G10) the
  driver's forced anisotropy and (G11) its forced FSAA with the VRAM
  free. gl/ has no OS
  header and no C runtime beyond memcpy/memset/memcmp; GCC builds it for
  the tests and the card runner, MinGW for the DLL (not Open Watcom).
- **Its own channel.** One channel per process, its own PGRAPH context,
  nothing shared at run time with nv50hal.dll; source is shared at build
  time: `pushbuf/` (pb, g3d, and g3d_tex for the texture layout and the
  TIC/TSC entries the HAL also uses, step G3), the shader compiler's
  fixed-function generators. Every draw runs a generated program pair: `gl/ffmap.c`
  turns GL state into the generators' `struct ff_d3d_state` and the GL
  matrices into their constants.
- **GL's conventions on the hardware** (`gl/hwstate.c`, docs/hw/3d.md
  "OpenGL's conventions"): the buffers are stored top-down like the
  screen and the viewport flips y; clip z stays in [-w, w]; the front
  face is not flipped (the hardware decides facing on the stored
  picture); flat shading from the last vertex, which the hardware applies
  by GL's table including a polygon's first vertex (to the pixel
  program's flat colour inputs: GL_FLAT is a bit of the pixel key); GL's numbers for
  comparisons, blend factors and stencil operations pass through.
- **The pieces**: `context.c` (screen, contexts, drawables, kicks and
  fences, a 16 MiB vertex ring in four fenced segments), `state.c`,
  `get.c`, `caps.c` (what is reported, each row naming the scene that
  allows it: rule 1), `matrix.c`, `imm.c` (glBegin/glEnd into a 36-byte
  layout, or the 64-byte one since G21), `draw.c` (the program cache, differential constant uploads,
  the draw), `fb.c` (buffers, cleared once before their first use since
  G10 because the Z32_FLOAT depth buffer's stale VRAM fails even window
  depth 0 under GL_LEQUAL; glClear, glReadPixels, the copy out),
  `tex.c` (textures, below; anisotropy and `glGetTexParameter`, G10;
  cube maps, G21), `light.c` and `texgen.c` (G21, below),
  `arrays.c` (vertex arrays, G8), `util.c`;
  `gl/gen/gl_entries.[ch]` generated by `tools/gen/gldispatch.py`
  from the committed table (implemented entries, generated conversions,
  stubs that log their name once) and, since G8, from `gl/gen/glext.in`:
  the extension entries (`glActiveTextureARB`, the 32
  `glMultiTexCoord*ARB`, `glLockArraysEXT`, `glDrawRangeElements(EXT)`,
  ...), which `gl_drv_get_proc` hands out only while `caps.c` reports
  their extension. Tests: `gl/tests` (host, `make test`; the fake channel
  carries out clears, 2D copies and every draw's vertex fetch) and
  `tools/linux/gl-gpu` (the card, `make hw-test`), both running the
  scenes of `gl/tests/scenes.c` that the guest's `gltest` runs through
  `OPENGL32.DLL`; `tools/linux/gl-ref` runs the same scenes on the
  host's Mesa (llvmpipe) as a check of their models.
- **Textures** (`tex.c`, G5, 2026-11-15). Objects by the application's
  names in a hash table per namespace, a default texture per context;
  contexts share a namespace through `gl_drv_share` (`DrvShareLists`).
  Level 0 allocates the whole chain in `pushbuf/g3d_tex`'s layout (kind
  0x70, every level); a texel is stored by the base internal format
  whatever resolution was asked: RGBA and RGB in four bytes
  (`G3D_TF_RGBA8`, `G3D_TF_RGBX8`), luminance, alpha and intensity in one
  and luminance-alpha in two, sampled through TIC swizzles (Mesa's
  L8/A8/I8/L8A8 rows). The CPU converts the client's pixels into rows of
  the stored format in the vertex ring; the 2D engine copies them raw into
  the level after `GRAPH_SERIALIZE`, in order with the draws, and the next
  textured draw flushes the TIC/TSC and texture caches. TIC entries are a
  cache over the table's 2048, handed out by a clock hand to entries no
  queued batch reads (each entry carries the fence of the last batch that
  bound it); TSC entries are a cache of their eight words; a chain is
  freed once the fence of its last batch has passed. Before a draw
  `gl_tex_validate` decides whether unit 0 samples (`GL_TEXTURE_2D` on
  and the texture complete) and binds its entries; `ffmap.c` turns the
  environment mode and the base format into stage 0's Direct3D
  operations (`gl_tex_env_stage`, GL 1.1 table 3.11; `GL_BLEND` as
  `LERP` with the environment colour as the stage constant), so the
  program cache needs no new key field.
- **Two texture units** (G8, 2026-11-15; `GL_ARB_multitexture`). Each
  unit has its binding, environment, `GL_TEXTURE_2D`, texture matrix
  stack and current coordinates; `glActiveTextureARB` picks the one the
  state calls act on, `glClientActiveTextureARB` the coordinate array.
  Unit u is the generators' stage u (TEXCOORDu, sampler u, its own TIC
  and TSC binding); a unit that is off before one that is on passes the
  colour on, the stages end after the last unit that is on. The
  immediate layout's second coordinates are unit 1's.
- **Vertex arrays** (`arrays.c`, G8). A draw copies the element range its
  indices span into the vertex ring and binds one hardware array per input
  of the vertex program, at the address of the range's first element:
  arrays in a format the hardware fetches (2 or 3 floats of position, 2
  to 4 of texture coordinates, 3 of a normal, RGBA bytes) byte for byte
  at the client's stride (interleaved ones in one copy), the rest
  converted on the CPU (positions divided by w, colours to bytes and
  normals to floats by table 2.6, coordinates to four floats: since G21 q
  is divided per fragment, not on the CPU); an array that is off is a constant attribute
  (`VTX_ATTR`). The indices go inline less the range's first
  (`VB_ELEMENT_U32`, pairs in `VB_ELEMENT_U16`), as the HAL sends them.
  Between `glLockArraysEXT` and `glUnlockArraysEXT` the arrays enabled at
  the lock are copied once for the locked range and reused while their
  pointer, size, type, stride and ring segment hold (a segment taken
  again bumps its generation) and until a gl*Pointer call or
  glEnable/DisableClientState names the array again, also with the same
  address (the Quake III engine's fog pass rewrites and re-specifies
  tess.svars.colors under the lock: Return to Castle Wolfenstein's
  fogged models, docs/compat.md). A draw whose copies would take more than
  3 MiB is drawn in the immediate layout, in pieces that draw the same.
- **User clip planes** (G8): `glClipPlane` keeps the plane in eye
  coordinates (through the inverse of the modelview at the call, 2.11),
  which are the generators' view space; the vertex program writes a clip
  distance per enabled plane and `g3d_programs` enables them, as for the
  HAL's planes.
- **Fog** (G10, 2026-11-16; GL 1.1 3.10). `glFog` keeps table 6.8's
  state in `state.c`; `ffmap.c` gives the generators table fog in GL's
  mode (the factor per pixel after the texture stages, rgb only) and
  `gl_ffmap_keys` turns its depth into GL's eye-space distance with the
  shared `ff_fog_distance` (shader/frontend/keys.h): the vertex program
  passes the signed eye z, the pixel program takes |z| per fragment
  (`ffps_key.fog_abs`), so the projection does not matter and a
  primitive crossing the eye plane is fogged by each fragment's own
  distance; with `GL_NV_fog_distance` also the signed z (`GL_EYE_PLANE`)
  or |eye xyz| per vertex (`GL_EYE_RADIAL_NV`, `ffvs_key.fog_eye`). The
  colour, end, 1/(end - start) and density are the pixel program's
  constants. Direct3D's keys never carry the two new fields
  (test_ffkeys' digest of what Direct3D's states compile to).
- **The combine environment** (G18, 2026-11-16;
  GL_EXT/ARB_texture_env_combine, GL_NV_texture_env_combine4). A unit in
  `GL_COMBINE` mode keeps its functions, sources, operands and scales
  (`struct gl_combine`, tex.c) and `gl_tex_combine_stage` turns them
  into its texture stage: the sources are the stage arguments (TEXTURE,
  the unit's environment colour as the stage's CONSTANT, the primary
  colour as DIFFUSE, PREVIOUS as CURRENT), the operands the COMPLEMENT
  and ALPHAREPLICATE modifiers, the functions Direct3D's operations
  (SELECTARG1, MODULATE, ADD, ADDSIGNED, SUBTRACT, LERP with GL's Arg2
  as arg0), a scale the 2X and 4X operations where Direct3D has them.
  Where it has none the pixel key has OpenGL's fields, 0 for Direct3D:
  a stage's colour and alpha shift (the result times 2 or 4 before the
  saturation), a fourth argument with two operations (combine4's
  Arg0 Arg1 + Arg2 Arg3 and its signed form) and two selectors (zero;
  another stage's texture), taken only from a stage that says it is
  OpenGL's (`ff_tss.gl`). `GL_EXT_texture_lod_bias` is the unit's bias in
  the TSC entry of whatever texture it samples; `GL_SGIS_texture_lod`'s
  base and maximum level are the TIC entry's first and last level, its
  clamps the TSC's.
- **Errors in the log** (G18): every generated entry leaves its number
  in `gl_entry_cur`, and `gl_error` logs the first GL error of each entry
  and process with the entry's name (an enumerated argument with its
  values); `draw.c` logs each new pixel program's stages. A game's log
  thus shows what it asked that gl/ refused and which environments it
  set.
  `glHint` keeps every GL 1.1 target and follows none (fog per pixel,
  perspective-correct interpolation whatever it says), logging a mode
  not followed once.
- **When a batch goes to the GPU** (G22, 2026-11-16): at the swap, at
  glFlush and glFinish, when the pushbuffer or the vertex ring needs it,
  and after the draw that brings the commands not yet handed over to
  `GL_KICK_WORDS` (4096; `gl_draw_done` in `context.c`, called at the end
  of an array draw and of a glBegin draw), so that the GPU draws while
  the program makes the rest of its frame. Without the last, a program
  that calls glFinish every frame (Unreal Tournament 2003, Quake III)
  had the GPU idle while it made the frame and waited while the GPU drew
  it. A context's end logs what it drew and the process's kicks, ring
  segments and fence waits by who asked ("context drew: ...", "the
  process so far: ...").
- **Lighting** (G21, 2026-11-16; GL 1.1 2.13, for Unreal Tournament
  2003). `light.c` keeps glLight, glLightModel, glMaterial and
  glColorMaterial's state (tables 6.9-6.11): a light's position through
  the modelview at the call, its spot direction through the matrix's
  upper-left 3x3, both in eye coordinates; the colour material's tracked
  components follow the current colour. `ffmap.c` gives the generators
  GL's lights by type (w 0 directional, a cutoff of 180 a point light,
  else a spot light) in their slot order, the material, the light
  model's ambient and the normal matrix (the inverse of the modelview's
  upper-left 3x3) as vertex constants, GL_COLOR_MATERIAL as material
  sources, a specular term only where a light and the front material
  have one; where GL's rules are not Direct3D's the shared
  `ff_gl_vertex` (shader/frontend/keys.h) sets OpenGL-only key fields
  after `ff_build_keys` (`ffvs_key.gl_light`: the viewer at +z, the spot
  rho^exponent inside the cutoff, no range, max(N.L, 0) and max(N.H,
  0)^shininess, GL 1.1's single colour with the specular term in the
  primary colour and no specular add in the pixel key). A directional
  light with a cutoff has one spot factor for every vertex, which scales
  its colours. Two-sided lighting is kept and answered, drawn one-sided.
- **Normals and the wide immediate layout** (G21): a primitive whose
  vertex program reads more than the 36-byte layout has
  (`gl_ffmap_needs`: the normal for lighting or a generation that reads
  it, a unit's r and q for a generation, its texture matrix or a cube
  map) is assembled in a 64-byte layout (the current normal, all four
  coordinates of each unit) and bound for its own draw; a q other than 1
  takes a primitive into it at its vertex. Normal arrays are fetched as
  floats or converted (table 2.6); the current normal is the constant
  where the array is off. Without lighting, generation or a q nothing
  changes for the first group's games.
- **Coordinate generation, the texture matrix, projection** (G21; 2.10.4,
  2.10.2). `texgen.c` keeps glTexGen per unit (the eye plane as p M^-1 at
  the call). For a unit that samples, `ffmap.c` passes each enabled
  component's mode to `ff_gl_vertex` (`ffvs_key.tc_glgen`, per component:
  OBJECT_LINEAR, EYE_LINEAR, SPHERE_MAP with GL's eye down -z,
  REFLECTION_MAP, NORMAL_MAP) with the planes as vertex constants
  (`FFVS_C_TEXGEN`), applies the unit's texture matrix (unapplied before
  G21) to all four coordinates where it is not the identity (Direct3D's
  COUNT4) and divides by q per fragment (PROJECTED) where q may not be 1:
  a generated q, a matrix whose last row is not (0, 0, 0, 1), a q in the
  draw's coordinates (`gl_ffmap_src`: the immediate mode's, an array of
  four components, the current coordinates). Texture coordinate arrays
  are fetched with all their components.
- **Cube maps** (G21, `GL_ARB_texture_cube_map`): each unit has
  a cube map binding beside its 2D one (a default cube map per context)
  and an enable that wins over GL_TEXTURE_2D; a cube texture object has
  six faces' images and one allocation of six chains in `g3d_tex`'s cube
  layout (each face one face stride on), a TIC entry of target CUBE and a
  sampler clamping every axis (`G3D_SAMPLER_CUBE`); an incomplete cube
  map (the extension's cube completeness, per face with G18's base and
  maximum level) leaves the unit off. `GL_TEXTURE_WRAP_R` (GL 1.2) is
  kept and answered while the extension is reported: Unreal Tournament
  2003 sets it on its cube maps.
- **`GL_EXT_rescale_normal`** (G22): the factor 1 / sqrt(m31^2 + m32^2 +
  m33^2) of the inverse modelview is multiplied into the normal matrix's
  constants (`ffmap.c` `normal_matrix`); the generated programs and
  their keys are the ones without it.
- **Anisotropic filtering** (G10, `GL_EXT_texture_filter_anisotropic`):
  `GL_TEXTURE_MAX_ANISOTROPY_EXT` per texture into the TSC entry through
  `g3d_tsc_entry`'s `max_aniso` (16 at most), on a linear minification
  only; the driver tab's forced level comes through `gl_os.aniso` (gl32:
  `SETTINGS_GET` at most every 250 ms), asked once a batch, and raises a
  linear minification to it as the HAL's `texmap_sampler` does; a
  texture's TSC entry is made again when it changes. `glGetTexParameter`
  answers every parameter `tex.c` keeps.
- **Forced FSAA** (G11, `gl/fb.c`): the driver tab's `fsaa` comes
  through `gl_os.fsaa` (gl32: `SETTINGS_GET` read afresh) when a
  drawable's buffers are made, at its creation and at every new size.
  At 2, 4 or 8 the drawable gets a colour buffer and a Z32_S8_X24
  buffer of that many samples a pixel, core/msaa.h's layout and kinds
  (4x/8x compressed, as the HAL's forced shadows and Z companions),
  drawn with MULTISAMPLE_MODE, multisample rasterization and points by
  the D3D raster rule (GL's multisample square); its single-sampled
  colour buffer stays the picture every copy out reads, written by the
  HAL's bilinear resolve (`nv50_ms_resolve_blit`, 8x through a 2w x h
  intermediate) before the swap's copy, a front present and a colour
  `glReadPixels`, when something was drawn since the last one (a flag
  set by every draw and clear). Depth reads give the mean of a pixel's
  samples, stencil reads the centremost sample. The application sees
  nothing else: no pixel format, no `GL_ARB_multisample`, one sample a
  pixel. A level falls back one at a time, logged, while the buffers
  would leave less than 128 MB of `gl_os.vram_free` (gl32: the core's
  heap less every buffer object, `BO_STATS`), exceed 8192 elements or
  are refused. Unlike Direct3D's forcing (flip chains only) it covers
  windowed programs too: GL has one path for both.
- **What waits for the card and the guest** (rule 1, `caps.c`): an
  extension or limit whose code is in but whose scenes have not passed
  on the card and in the guest is a pending row; under `GL_OPT_EXT_TEST`
  (gl-gpu, the host tests) it works as if reported, without appearing in
  `GL_EXTENSIONS`. G8's rows waited there until 2026-11-16 and are
  reported since: `GL_ARB_multitexture` (with
  `GL_MAX_TEXTURE_UNITS_ARB` 2), `GL_EXT_compiled_vertex_array`,
  `GL_EXT_texture_env_add`, `GL_EXT_bgra` (the `GL_BGR_EXT`/`GL_BGRA_EXT`
  client formats of `glTexImage2D`, `glTexSubImage2D`, `glReadPixels`),
  `GL_EXT_draw_range_elements` (`glDrawRangeElements` and its EXT name),
  `GL_MAX_CLIP_PLANES` 6. G10's waited there (their rows on the local
  branch `g10-caps`) and are reported since 2026-11-16:
  `GL_NV_fog_distance`, `GL_EXT_texture_filter_anisotropic` and
  `GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16. G21's waited there (their
  rows on the local branch `g21-caps`) and are reported since
  2026-11-16: `GL_MAX_LIGHTS` 8, `GL_ARB_texture_cube_map` and
  `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048; G22's
  `GL_EXT_rescale_normal` likewise.

**The shell, `gl32/`** (what Windows asks of an ICD; what `OPENGL32.DLL`
really does is docs/ddi/runtime.md 15a):

- **Being found.** `OPENGL32.DLL` asks the display driver with two
  escapes; nv50.drv's `Control` (`drv16/control.c`) answers
  `QUERYESCSUPPORT` for `OPENGL_GETINFO` and the escape itself with
  `{2, 1, "NV50GL"}`. The INF's `OpenGLDrivers` value turns the name
  into `nv50gl.dll`. Without the value or the DLL the system's software
  renderer serves, as before.
- **`icd.c`**: the eighteen `Drv*` exports. Three pixel formats on a
  16- or 32-bpp desktop (the desktop's colour format; depth 24 with
  stencil 8, depth 24, depth 16; one kind of buffer underneath), none
  when `GlOff` is set, on another depth or without a VxD that has
  `SCREEN_GET`: `OPENGL32.DLL` then lists only its generic formats. A
  window that got a format is remembered by its handle; its drawable is
  made at the first `DrvSetContext` in the client area's size and
  follows it at `DrvSetContext` and after each swap. The process's GL
  (`gl_drv_open`) comes up with the first context and is closed with
  the last. `DrvSetContext` returns the 336-entry table of
  `gl_drv_table`. One GL thread at a time: the current context is
  process-wide in gl/.
- **The swap** (`DrvSwapBuffers`; G6 and G7, 2026-11-16). Always a copy
  by the 2D engine on the GL channel, after the frame's 3D work. Per
  swap: the rule (`core/settings.c nv50_flip_rule` with the driver's
  vsync and frame-limit settings, read with `SETTINGS_GET` every 250 ms,
  and the drawable's interval from `WGL_EXT_swap_control`, 1 by
  default); with a wait `gl_drv_finish` (the frame's GPU work) and then
  the display's blank after the refreshes asked for, found by polling
  `SCANOUT_STATUS` (the raster outside the desktop's picture; counted by
  time from the last blank's start); a frame limit that is no whole
  number of refreshes by time; then the window's visible region
  (`GetRandomRgn(SYSRGN)`, DC-relative on Windows 98, moved by
  `GetDCOrgEx`), then `SCREEN_GET`, and one copy a rectangle to the
  desktop at `fb_gpu + fb_offset` while the display is Windows' and has
  the drawable's depth; else the frame is dropped (its drawing is still
  kicked). At most two frames ahead of the GPU (`nv50_flip_lead`). The
  drawable follows the client area after every swap. With
  `glDrawBuffer(GL_FRONT)` gl/ calls the shell at `glFlush` and
  `glFinish` (`gl_os.front`), which copies the same way without the
  rule. The log has a line for every change of the rule and of the
  screen's generation and, when a window or the GL goes, its counts
  (swaps, copies, dropped frames, blanks missed).
- **`vxd.c`**: `gl_os` over nv50core.vxd. `CHAN_CREATE` as
  `NV50_CLIENT_GL` (1 MiB pushbuffer, 2048 IB entries) with `CHAN_OWN`,
  `BO_ALLOC` with `BO_OWN` for every buffer, so a process that dies
  leaves nothing (section 2.7). Fences are the channel's reference
  counter (`pb_ref`), polled on the control page; after 2 s a
  `FENCE_WAIT` that cannot succeed makes the core write its hang dump,
  the wait fails and gl/ marks the channel lost (rule 7). The same for a
  pushbuffer that gets no room.
- **Log and faults.** Lines start `gl: ` and go where the HAL's go
  (`LOG_WRITE`'s targets: port 0xE9 in the VM, the ring on a PC). Every
  export logs its arguments, answer, thread and the Win16 lock's count:
  its first four calls, then at powers of two; all with `GlLog` = 1
  (`HKLM\Software\nvlegacy\nv50`, read when the DLL loads, as
  `GlOff` and `GlClampSpec`, which makes `GL_CLAMP` GL 1.1's clamp with
  the border colour, `gl_os.options`; by default it is clamp-to-edge,
  the plan's D3). `DrvShareLists(a, b)` gives b a's texture names
  unless b has names of its own. Each export runs inside a frame at `fs:[0]` whose handler
  logs `gl: FAULT in DrvX: code, address, nv50gl+offset, registers` and
  passes the fault on to the application; the link map
  (`build/win98/gl32/nv50gl.map`) names the function. The `gl*` entries
  have no frame.

## 12. Logging and diagnostics

| Source | Where its lines go |
| --- | --- |
| core and VxD (`os_log`, levels E/W/I/D) | always the VxD's log ring; also COM1 at 115200 8N1 (direct port I/O) under QEMU or when `LogTo` asks; Linux: stderr |
| nv50.drv (`dbg_printf`, debug build) | port 0xE9 (QEMU's debugcon) or `LOG_WRITE` into the ring, as the VxD answers |
| nv50hal.dll (`hal_log`) | port 0xE9 (`REP OUTSB`) or `LOG_WRITE` into the ring, as the VxD answers |
| nv50cpl.dll | port 0xE9 |

**`LogTo`** (`HKLM\Software\nvlegacy\nv50`, read by the VxD at load):
0 or absent is automatic: under QEMU (port 0xE9 reads back 0xE9) nv50.drv
and the HAL write port 0xE9 and the VxD writes COM1, as in the VM
(`$VM_DIR/debugcon.log`, `$VM_DIR/serial.log` on the host); on a real PC
(the port reads 0xFF) both send their lines to the ring and the VxD leaves
COM1 alone. Otherwise the sum of `NV50_LOGTO_PORT` (1), `_RING` (2) and
`_COM1` (4: the VxD copies the clients' lines to COM1 too). The clients
ask with an empty `LOG_WRITE` before their first line.
`tools/win98/nvlog` writes the ring to `C:\NVLOG.TXT` (keeping three older
files; `/follow` for a hang). `install/logcom1.reg` and `logauto.reg` set
`LogTo`.

**Hang dumps.** Section 2.5. PGRAPH traps, PFIFO errors and VM faults are
decoded into nouveau-style lines as they arrive (`fb: trapped write at
... on channel N ... reason ...`), with the BO behind the address. The
display engine logs its state (`nv50_disp_log_state`: the PDISPLAY
registers, the channel's PUT/GET, the error record, the method mirror)
before any wait gives up.

**PsDebug** (DWORD in the settings key, read at every `ContextCreate`):
bisecting aids for an application's ps 1.4 program: replace the colour
output by an intermediate while the program keeps every fetch (bits 0-3),
the old texture block placement, a wait after every fetch, LOD 0 fetches
(bits 4-6, part of the program cache key), point-sampled or clamped
samplers and D3D point raster rules (bits 8-10). The table is in
`hal32/README.md` "PsDebug".

**The profile** (DWORD `Profile`, read at every `ContextCreate`; 500 or
more is the interval in ms): RDTSC timing of every HAL entry point and
category, logged as a five-line block per interval and per context
(frames and fps, time in the HAL, waits by site such as `flip_gpu` and
`flip_lead`, counts, bytes, VxD calls, the clocks from `CLOCKS_GET`). Off,
each probe is a load and a branch. Format: `hal32/README.md` "Profile".

**Other.** The HAL logs each flip chain's rule and a summary at its end,
the first sightings of each DP2 token and state (a budget of lines), and
every refused allocation. `BO_STATS` and the `vid_used`/`vid_gpu_used`
lines show memory. On Linux, `nv50tool dump`, `peek`, `disp-state` and
`clocks` read the card; `tools/linux/nouveau-dump.sh` and
`mmiotrace-nouveau.sh` produce the nouveau reference dumps.

## 13. Testing hooks

Most of the driver is tested without the card and without Windows. The
core runs unmodified against **simgpu** (`tools/simgpu/`), an independent
G92 model of BAR0/1/3, PFIFO, PGRAPH's M2MF, 2D and fence query, and the
VM with its faults, written from
envytools' documentation without reading the core (`core/os/sim_os.c`,
`core/tests/sim/`: bring-up, channels, fills, copies, faults, stress). A
**fake OS** (`core/tests/fake_os.c`) records every register access with
the nouveau line it ports, and `core/tests/traces/` holds the golden
traces of the bring-up steps; the VBIOS interpreter, EDID parser,
display sequences, settings, log ring, MSAA model and owner tracking have
unit tests in `core/tests/`. The shader compiler is tested by the **CPU
interpreter** (the oracle), the **ISA simulator** (bit-exact ALU models),
Windows-recorded results ported from Wine's d3d8/d3d9 test suites, random
IR programs and random fixed-function states, and `make shader-hw-check`
round-trips every emitted program through envydis/envyas. Header-only HAL
helpers are tested on Linux (`hal32/tests/`: the lock, the fault
handler's stage machine, state blocks, the handle index), the DDI headers' layouts
against references (`make ddi-check`), the ABI layout under four compilers
(`make watcom-check`). On the card, `make hw-test` runs `nv50tool` and the
shader fixtures through the 3D engine (`shader/tests/gpu`); in the VM, the
Win32 test programs (`ddtest`, `d3dtest`, `d3d8test`, `gdibench`,
`gammatest`) check the HAL and nv50.drv against DirectDraw's emulation,
the reference rasterizer and computed pictures; `haltest` runs the HAL
from several processes at once and injects faults into any entry point
(`haltest fault`, the HAL's `SehTest` switches) with a victim and a
bystander process; `sehtest` checks the fault frame itself in an
ordinary process. Procedures:
`docs/testing.md`.

## 14. Repository layout

Generated files are committed with their generator and its input; `ref/`
(nouveau, Mesa, Wine, envytools, vmdisp9x, vmhal9x clones) is gitignored
except `ref/dumps/` and is never needed to build (rule 4). `build/` and
`install/out/` are build output.

```
nvlegacy/
├── README.md, LICENSE (MIT), Makefile (Linux build, tests, win98, deploy, baremetal)
├── RELEASE-NOTES.md                    the release's notes for users (the kit's RELNOTES.TXT)
├── CLAUDE.md, CONTRIBUTING.md          entry points for agents and contributors
├── docs/                               documentation (docs/README.md is the map)
│   ├── architecture.md                 this page
│   ├── DESIGN.md                       the design and its decisions
│   ├── display-policy.md               ports, screens, scaling (owner-approved)
│   ├── toolchain.md                    what is proven about Open Watcom, MinGW, Win98 binaries
│   ├── plans/                          step plans of the tracks (modeset, driver tab, FSAA, phase 6)
│   ├── hw/                             what is known about the card: STATUS.md (gate log), bringup.md,
│   │                                   ctxprog.md, registers.md, questions.md
│   └── ddi/                            what the Win9x runtime and DDI really do (hand-off, D3D handshake,
│                                       DP2 responses, headers, open questions)
├── core/                               the GPU core: portable C, GCC and Open Watcom
│   ├── include/nv50core/api.h          the ioctl ABI (rule 3)
│   ├── include/nv50core/core.h         the core's internal API and struct nv50_core
│   ├── include/nv50core/types.h        fixed-width types for every compiler
│   ├── include/nv50core/version.h      the release version, the one place it is kept (build.md "The version")
│   ├── os/os.h                         the OS layer
│   ├── os/win9x_vxd.c                  ... over VMM/VPICD (the VxD)
│   ├── os/linux_vfio.c                 ... over VFIO (nv50tool)
│   ├── os/sim_os.c                     ... over simgpu (tests)
│   ├── bar.c                           device open, bring-up order, BAR1/BAR3 VMs, GET_INFO
│   ├── vram.c, bo.c                    VRAM heap; buffer objects
│   ├── instmem.c, mmu.c, comptag.c     instance memory; GPU VM and PTEs; compression tags
│   ├── fifo.c, gr.c, gr_ctxprog.c      PFIFO, channels, RAMHT, DMA objects; PGRAPH, traps; NV92 context program (generated)
│   ├── fence.c, intr.c, owner.c        fence waits; PMC, interrupts, hang dump; process reclaim (BOs, channels)
│   ├── screen.c                        the desktop as nv50.drv reports it (SCREEN_GET/SCREEN_SET)
│   ├── therm.c, clk.c                  fan control; clock read-out
│   ├── settings.c/.h, logring.c/.h     the settings model and flip rule; the log ring
│   ├── msaa.c/.h                       the multisampling model (shared with the HAL and the tab)
│   ├── mode_vbe.c                      the api.h display calls: VBE path and dispatch to native
│   ├── bios/                           VBIOS tables, init-script interpreter, POST
│   ├── disp/                           native modesetting: EVO, heads, SOR/DAC, EDID, I2C, cursor, policy
│   ├── hw/                             register and method headers generated from envytools rnndb;
│   │   └── gen/                        gen_regs.py and the rnndb snapshot it ran on
│   └── tests/                          unit tests, fake OS, golden traces, simgpu integration tests
├── pushbuf/                            the pushbuffer writer every client shares
│   ├── pb.h, pb.c                      method headers, ring and IB management, kicks, fences
│   ├── pb_nv50.h, pb_nv50.c            channel object setup and 2D operations
│   ├── g3d.h, g3d.c                    NV84_3D sequences (HAL and the Linux shader runner)
│   ├── g3d_tex.h, g3d_tex.c            texture layout, formats, TIC and TSC entries (HAL and gl/)
│   └── nv50_classes.h                  classes, RAMHT handles, the fence query word
├── vxd/                                nv50core.vxd (Open Watcom): main.c, ioctl.c, process.c,
│                                       registry.c, log.c, vmm9x.c/.h, SOURCES.md
├── drv16/                              nv50.drv (Open Watcom 16-bit), forked from vmdisp9x (FORKED.md);
│   ├── ddi16/                          16-bit DDK structures written fresh, the DIB engine import library
│   ├── res/                            fonts, colour table, version resources
│   └── nv50.inf                        the installation INF
├── hal32/                              nv50hal.dll (MinGW): DirectDraw HAL; version.rc, the MinGW DLLs' version resource
│   ├── d3d/                            the Direct3D HAL
│   ├── ddi/                            Win9x DDI headers (dx9ddi.h and parts), SOURCES.md, layout tests
│   └── tests/                          Linux tests of the header-only helpers
├── shader/                             the shader compiler
│   ├── include/shader.h                its public interface
│   ├── ir/                             vec4 IR: build, validate, print, the compile entry points
│   ├── frontend/                       D3D token front end, fixed-function generators, keys, epilogues
│   ├── backend/nv50/                   lowering, optimisation, RA, emission, linkage; sim/ ISA simulator
│   ├── interp/                         the CPU interpreter (test oracle)
│   └── tests/                          fixtures, interpreter/simulator/FF tests; gpu/ runs them on the card
├── tab32/                              nv50cpl.dll (MinGW): the Display Properties page
├── gl32/                               nv50gl.dll (MinGW): the OpenGL ICD's Windows shell (section 11),
│                                       nv50gl.reg for a system installed before the INF had it
├── gl/                                 the OpenGL driver (GCC, MinGW; section 11): gl_drv.h, gl_os.h, the
│   ├── gen/                            GL 1.1 entry table generated from gl11.in and gl_impl.in
│   └── tests/                          host tests (fake channel), the conformance scenes shared with gl-gpu
├── install/                            the release kit: README.md (its README.TXT), BAREMETAL.md (GUIDE.TXT),
│                                       baremetal.sh; install.bat, registry snippets for LogTo and the colour depth
├── tests/                              sdk/README.md (SDK samples per phase), games.md
└── tools/
    ├── linux/                          nv50tool, the stress test, bring-up helpers, hw-test.sh, nouveau dump scripts,
    │                                   gl-gpu/ (gl/ on the card)
    ├── simgpu/                         the G92 device model for tests
    ├── gen/                            generators and checkers: fetch-refs.sh, extract-ctxprog.sh and ctxprog/,
    │                                   abi_layout.py, check_imports.py, check_ne.py, check_portable.py,
    │                                   check_headers.py, check_version.py, watcom_check.py and watcom_probes/, w9xfix.py,
    │                                   rs2c.py, d3dasm.c, mmt2trace.py, nvbios_fixture.py, rnnwalk.c, gldispatch.py
    ├── win98/                          guest tools: nvinfo, nvset, nvlog, ddtest, d3dtest, d3d8test,
    │                                   gdibench, gammatest, dispprobe, vbetest, xmmtest,
    │                                   inputtest, exports/
    ├── vm/                             the passthrough VM: run-win98.sh, vmctl.py, deploy/package scripts,
    │                                   capshot.py, fbdump.py, host-setup.sh, switch-gpu.sh, vbe-iso/
    ├── capture/                        compare.py (image diff for the planned golden images)
    └── remote/                         nvremote.py (a shim: the nvagent repository's host client), winupdate.sh
```

Directory toolchains are in the table of section 1. Build commands and
dependencies: `docs/build.md`; the host and VM setup:
`docs/environment.md`; every tool: `docs/tools.md`.

## 15. Rules and owner decisions that shape the code

**The rules of `CLAUDE.md`, and where they show:**

1. **Caps follow passing tests.** No shader version, texture format or
   multisample type is advertised without a passing conformance test
   (`hal32/d3d/init.c`, whose comments name the test behind each cap;
   cap-only commits after a VM confirmation).
2. **`core/` and `shader/` compile with both GCC and Open Watcom**, in a
   C99 subset (no VLAs, compound literals, `_Static_assert`, non-constant
   aggregate initialisers; fixed-width types from `types.h`).
   `make watcom-check` and `check_portable.py` enforce it.
3. **`api.h` is an ABI.** Version 9; incompatible changes bump it; every
   client checks it in `GET_INFO`.
4. **Generated files are committed** with the generator and its input
   (`core/hw/gen/`, `gr_ctxprog.c` from `tools/gen/ctxprog/`, the VBIOS
   script fixture); a build never needs `ref/`.
5. **Diff first, write second.** Init code is checked against nouveau's
   register dumps (`ref/dumps/`), and every ported register sequence
   carries an `NV_SRC("file:line")` tag naming the nouveau line.
6. **Never touch the VRAM the VBIOS owns**: the first 256 KiB and the last
   1 MiB (`VRAM_RSVD_HEAD/TAIL`; the native framebuffer at 1 MiB).
7. **Hangs are loud.** Every fence wait has a timeout that logs PGRAPH and
   PFIFO status before anything else; display waits log PDISPLAY first.

**Owner decisions and standing design choices the code follows:**

- **Direct3D ends at DX8.1** (2026-11-07): vs 1.1, ps 1.1-1.4, a DDI 8
  driver; sm2/sm3 decode in the front end but are refused.
- **No typed VRAM heap**: the heap is untyped, so bank-swizzled kinds are
  refused and **Z buffers are always Z32_FLOAT** (with S8 when stencil is
  asked), whatever depth the application asked for.
- **Boot clocks**: the driver reads the clocks and never reprograms them;
  it drives only the fan.
- **256 MiB Windows-facing VRAM**: what Windows and DirectDraw see is
  capped; the GPU uses all of its memory.
- **No networking or remote control in the driver.** Remote control of a
  test PC is `nvagent.exe` (a test tool) and the input injection it needs
  is `nvinput.vxd`, a separate dynamic VxD loaded on demand; both live in
  their own repository, nvagent, since 2026-11-18 (not in the driver's
  kit); nv50core.vxd and api.h have no part in it.
- **Legacy down to DX5** without cost to newer paths: the DX5/DX6 states,
  colour keying, 16-bpp dither and L6V5U5 run only when an application
  asks for them.
- **One DirectDraw channel for all processes, with Direct3D on it**; one
  GDI channel.
- **The display policy** (`docs/display-policy.md`): ports, not outputs;
  digital screens at their native timing with GPU scaling; analog screens
  at the desktop mode's timing; a secondary screen on its own timing; a
  640x480 fallback; screen limits checked at every mode set.
- **Fan modes**: AUTO (the VBIOS's curve), FIXED as a floor under it,
  VBIOS ("do not control").
- **Fresh headers**: the 16-bit DDK structures, the VMM interface and the
  DDI headers are written from interface facts with recorded provenance
  (`SOURCES.md` files, `drv16/FORKED.md`); nothing is copied from the
  DDK.
