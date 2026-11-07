# NV50 Win98 Native Driver — Design

Oct 12, 2026

## Goals and scope

We build a native Windows 98 SE display driver for the GeForce GTS 250. It implements the DirectX 9 driver interface for Windows 9x, so DirectDraw and every Direct3D version from 3 through 9.0c run directly on the hardware, with no OpenGL or Wine translation layer in between. Most Windows 98 games stop at DirectX 8.1, so those paths get the most testing, but the driver is a full DirectX 9 driver.

| Item | Detail |
| --- | --- |
| GPU | GeForce GTS 250 1 GB: G92b, chipset NV92, Tesla generation (NV50 family), PCIe |
| Host | Core i3 540 (Clarkdale) on an Intel 5-series board |
| OS | Windows 98 SE with the DirectX 9.0c runtime (the last one for Windows 9x), which also serves DirectX 3 to 8.1 titles |
| Reference material | nouveau kernel driver, Mesa's nv50 Gallium driver, envytools: all MIT-licensed, so code can be reused directly |

**Goals**

1. **Accelerated desktop.** Every VBE mode the card offers at 8, 16 and 32 bpp, with GDI fills and blits on the GPU.
2. **DirectDraw 7 HAL.** Hardware blits, colour keys, stretching, flips and 8-bit palettized modes for older DirectDraw games.
3. **Direct3D fixed function.** T&L, multitexturing, DXT compression, cube maps: the DX6 and DX7 era.
4. **Shader model 1.** Vertex shader 1.1, pixel shader 1.1 to 1.4, vertex streams, volume textures, point sprites: the DX8 and DX8.1 era, where most Windows 98 games live.
5. **DirectX 9 driver interface.** Vertex declarations, shader model 2.0 and 3.0, multiple render targets, occlusion queries, scissor, instancing, sRGB and floating-point formats, exposed through `D3DCAPS9`.
6. **Proof:** 3DMark2001 SE and 3DMark03 complete, plus a target game list we choose together, including at least one DX9 title known to run on Windows 98.

**Non-goals for now:** an OpenGL ICD (possible later by putting Mesa's nv50 driver on the same core), shader model 4 and anything past DirectX 9.0c (there is no Windows 9x runtime for it), multi-monitor, TV-out, video decode and power management. Chip-specific code stays isolated so other G8x/G9x cards could follow.

## Architecture

The driver is three binaries in the places Windows 98 expects them: a 16-bit display driver for GDI, a 32-bit HAL DLL for DirectDraw and Direct3D, and one ring-0 VxD that owns the GPU.

_Diagram (see the live design doc): applications → GDI / DirectX runtime / (optional) OpenGL runtime → nv50.drv / nv50hal.dll / (optional) Mesa nv50 ICD → nv50core.vxd → GeForce GTS 250. The HAL also writes pushbuffers and kicks the GPU directly, bypassing the VxD per frame._

GDI calls reach the hardware through nv50.drv, DirectX calls through nv50hal.dll. Both get memory and channels from the core, but the HAL then writes pushbuffers and starts the GPU itself, so a frame needs no ioctl. The dashed path is the optional OpenGL route on the same core.

## Shared GPU core (nv50core.vxd)

One ring-0 VxD owns the hardware: memory, channels, fences and interrupts. Every other component is a client through a small ioctl API, so a future OpenGL driver can reuse it unchanged.

**Hardware bring-up, following nouveau**

1. **Map the BARs.** BAR0 is MMIO, BAR1 is the CPU window into VRAM, BAR3 the instance-memory window. The G92 BAR1 is 256 MB, so not all 1 GB of VRAM is CPU-visible at once.
2. **GPU virtual memory.** Build one NV50 page directory with 4 KB and 64 KB pages. The page table entry carries the memory type, which decides pitch-linear versus block-linear (tiled) layout. Colour and depth compression stay off at first.
3. **Take over BAR1 without losing the framebuffer.** On NV50 the CPU windows BAR1 and BAR3 go through their own GPU page tables once the driver programs them (nouveau's `bar/nv50.c`). Scanout is unaffected, since the display engine reads VRAM directly, but the CPU's and the VBIOS's view of the framebuffer through BAR1 changes. So the driver identity-maps the VESA framebuffer at the same BAR1 offset, and reserves the VRAM regions the VBIOS uses: the first 256 KB and the last 1 MB, where the BIOS keeps its display-engine structures (the `rsvd_head` and `rsvd_tail` values in nouveau's RAM code). Instance memory and the VRAM heap stay out of both.
4. **PFIFO.** Create channels in indirect-buffer (IB) mode, the scheme G84 and later use. Each channel gets a pushbuffer ring and an IB ring, plus the per-channel objects the engines need: a RAMHT hash table and `DMA_IN_MEMORY` objects covering the GPU virtual address space (what Mesa's nv50 screen creates as its framebuffer, GART and notifier DMA objects) for the 2D, 3D and M2MF classes to bind.
5. **PGRAPH.** Initialise it with the context program nouveau generates for NV92, then bind the engine classes: NV50\_2D, NV84\_3D and M2MF (memory copy).
6. **Fences.** Each submission ends with a semaphore release that writes a sequence number to a fence page. Clients poll it; a wait only sleeps on an interrupt after a short spin.
7. **Interrupts and traps.** Hook the PCI IRQ through VPICD. PGRAPH and PFIFO traps are logged with the faulting method and channel, then the channel is reset rather than the machine.

**Memory placement**

- **What Windows 98 sees of VRAM (owner guidance 2026-11-01):** at most 256 MB. Win98 has known trouble with large video memory (address-space exhaustion, software that misreads large sizes; R. Loew documented such issues), and 256 MB is plenty there. Two separate limits: the CPU mappings are BAR0 (16 MB), BAR1 (256 MB, the hardware's CPU window onto VRAM) and BAR3 (32 MB), whatever the card's VRAM size; the video memory reported to DirectDraw/Direct3D (and any other Windows-facing total) is capped at 256 MB, configurable. The GPU itself keeps using all of its VRAM through its own page tables (render targets, textures, the core's heaps), so the chip is not slowed by the cap.
- Everything lives in VRAM during bring-up, pushbuffers included. That removes DMA to system memory from the first milestones.
- Later, a pinned system-memory ring (locked pages, physical addresses entered into the GPU page table) holds streamed vertex data and upload staging.
- Ring-3 access needs no special mapping on Win9x: pages the VxD maps with `_MapPhysToLinear` or allocates with `_PageAllocate` live in the system arena, which is readable and writable from ring 3 in every process (this is how Win9x DirectDraw hands out framebuffer pointers). The core only has to hand the linear address to the client.
  - Ownership. Every buffer and channel records the owning process. The VxD hooks thread and process termination and frees what a crashed game left behind, since on Win98 that happens often.

**Submission path.** Ring-3 clients write methods straight into their mapped pushbuffer and kick the channel by writing the IB put pointer in the mapped channel control area. No ioctl per frame. A debug build routes kicks through an ioctl that validates the stream first.

**Core API (DeviceIoControl)**

| Call | In | Out | Notes |
| --- | --- | --- | --- |
| `GET_INFO` | none | chipset, VRAM size, BAR1 size, VA layout, API version | first call of every client |
| `BO_ALLOC` | size, alignment, domain (VRAM or SYSMEM), layout (pitch or block-linear + tile mode), CPU-map flag | handle, GPU address, shared-arena pointer | VRAM heap is a simple first-fit allocator with free-list coalescing |
| `BO_FREE` | handle, fence sequence | none | freed only after that fence passes |
| `CHAN_CREATE` | client type | channel id, pushbuffer and IB pointers, control-area pointer, fence-page pointer | one channel per D3D context, one shared by GDI and DirectDraw |
| `CHAN_DESTROY` | channel id | none | waits for idle |
| `FENCE_WAIT` | channel, sequence, timeout | done or timeout | timeout triggers hang diagnostics |
| `SUBMIT` | channel, IB range | fence sequence | debug path only |
| `MODE_LIST` / `MODE_SET` | mode | framebuffer offset, pitch | VBE-backed at first, see the 2D section |
| `SCANOUT_BASE` | VRAM offset, wait-for-vblank flag | none | for page flips |
| `REG_PEEK` / `REG_POKE` | offset, value | value | debug builds only |

**Portability rule.** All core code is plain C behind a small OS layer: map physical range, allocate pinned pages, IRQ hook, sleep, log. The same sources build as the Win98 VxD and as a Linux user-space tool, which is how we bring it up (see Development).

## 2D: display driver and DirectDraw HAL

The first 2D driver leaves modesetting to the card's VESA BIOS and gets its speed from the NV50\_2D engine. That postpones the hardest display work (the NV50 display engine, "EVO") until everything else runs.

**Display driver (nv50.drv, 16-bit)**

- Forked from vmdisp9x (itself based on Michal Necasek's boxv9x) and built on the Win9x DIB engine (DIBENG), which draws everything in software by default.
- We accelerate the calls that matter for speed: solid and pattern fills, screen-to-screen blits, then text and stretched blits.
- Synchronisation: before DIBENG touches the framebuffer in software, the driver waits for outstanding GPU work. A flag tracks whether any is pending, so idle desktops pay nothing.
- Modes come from VBE (functions 4F00 and 4F01). The 16-bit driver sets them with an INT 10h call through the DPMI real-mode interrupt service, the way VBEMP does; the VxD route (`Exec_Int` in the System VM) is the fallback. NVIDIA's VBIOS implements VBE 3.0, so refresh rates can be requested with a CRTC info block on function 4F02 instead of accepting the BIOS default.
  - Gamma ramps (DirectDraw `GammaControl`, `SetGammaRamp`) need the display LUT, which the VBIOS does not expose in direct-colour modes. Test early whether writes to the VGA DAC ports (0x3C8 and 0x3C9) still reach the LUT in a VBE 32-bit mode; if not, brightness sliders in games stay dead until native modesetting.

**Native modesetting, as a parallel Linux-side track.** Porting nouveau's NV50 display code (`engine/disp`, the EVO channels) unlocks gamma ramps, a hardware cursor, tear-free flips, mode timings and possibly overlay planes. Since the card is fully owned through VFIO on Linux, this can be developed and tested there from phase 1 onwards, independently of the Windows work, and folded in once stable, ideally before Direct3D. Until then the cursor stays a DIBENG software cursor and gamma depends on the DAC test above.

**DirectDraw HAL (nv50hal.dll, 32-bit, ring 3)**

Structured like vmhal9x. The 16-bit driver hands DirectDraw the HAL's entry points; the 32-bit DLL is loaded into every process that uses DirectDraw and talks to the core through its own channel. The 16-bit driver writes the GDI channel's pushbuffer itself through a flat 32-bit selector rather than calling the VxD per operation.

| Callback | Implementation |
| --- | --- |
| `CreateSurface` / `DestroySurface` | Driver-allocated through `BO_ALLOC`. Primary = VBE framebuffer. Plain offscreen surfaces pitch-linear; render targets, depth buffers and mipmapped textures block-linear. |
| `Blt` | NV50\_2D copies, fills and filtered stretches. Colour-keyed blits use the 2D engine if it supports keying, otherwise a 3D quad that discards key-coloured pixels. |
| `Flip` | Swap scanout base. VBE phase: VBE display-start (4F07) when both buffers share one allocation, else a blit-flip. |
| `Lock` / `Unlock` | Pitch-linear: direct BAR1 pointer after a fence wait. Block-linear: copy to a linear staging buffer on lock and back on unlock. `DONOTWAIT` honoured. |
| `GetBltStatus` / `GetFlipStatus` | Fence check, never blocks. |
| `WaitForVerticalBlank` / `GetScanLine` | Display status registers; VGA input status as a fallback in the VBE phase. |
| `SetPalette` (8-bit modes) | VBE 4F09 or the VGA DAC. 2D blits work in 8 bpp; Direct3D is not offered in 8-bit modes. |
| `UpdateOverlay` | Deferred. The NV50 display has an overlay layer, but whether it scales YUV the way DirectDraw overlays expect is open; fallback is a scaled blit into the primary. |

The HAL also answers `GetDriverInfo`, which is where Direct3D plugs in (next section).

## Direct3D HAL

Direct3D lives in the same DLL and translates the DrawPrimitives2 (DP2) token stream into NV84\_3D methods. Tokens only update a shadow copy of the state; real hardware state is emitted lazily, per dirty group, when a draw arrives.

**DDI surface we expose**

- **DX7 level:** context create and destroy, `DrawPrimitives2`, `ValidateTextureStageState`, `Clear2`, the extended caps and the texture format list.
- **DX8 additions** through `GetDriverInfo2`: `D3DCAPS8`, the DX8 format list and the extra DP2 tokens for streams, index buffers, shaders and volume textures.
- **DX9 additions**, also through `GetDriverInfo2`: `D3DCAPS9`, vertex declarations separate from shader functions, boolean and integer constants, shader model 2 and 3 functions, `SETSTREAMSOURCEFREQ` for instancing, scissor rectangles, `SETRENDERTARGET2` and `SETDEPTHSTENCIL` for multiple render targets, `CREATEQUERY`, `ISSUEQUERY` and `RESPONSEQUERY` for occlusion queries, surface `BLT`, `COLORFILL` and `GENERATEMIPSUBLEVELS`.
- One HAL serves all runtimes: the DirectX 9.0c runtime on Windows 9x drives ddraw, d3d8 and d3d9 interfaces through this same driver, with older interfaces mapped onto the newer tokens by the runtime. DX8-era paths therefore get exercised by every game, whichever interface it uses.

**Per-context state.** Render states, eight texture stages, transforms, lights, material, viewport, clip planes, streams, indices, shader handles and constants. Each group has a dirty bit.

**Draw path**

1. If fixed-function is active, compute the vertex and pixel shader keys from the current state.
2. Look the shaders up in the cache; compile on a miss (see Shader pipeline).
3. Emit dirty state groups, then vertex array bindings.
4. Emit the draw: index buffer in memory for buffered draws, inline indices for user-pointer draws.

**Token mapping (main cases)**

| DP2 token | Hardware action |
| --- | --- |
| `RENDERSTATE` | Depth, stencil, blend, alpha test, cull, fill mode and colour mask map to NV84\_3D state directly. Fog, lighting and specular go into the shader key. Flat shading sets the provoking vertex to first, as D3D expects. |
| `TEXTURESTAGESTATE` | Filtering, addressing, border, LOD bias and anisotropy build a sampler (TSC) entry. Colour/alpha ops and texcoord routing go into the shader keys. |
| `SETTRANSFORM`, `SETLIGHT`, `SETMATERIAL` | Written into the fixed-function constant buffer. |
| `VIEWPORTINFO`, `ZRANGE` | Viewport scale/translate and depth range, plus D3D's pixel-centre convention (a hardware setting if available, else a half-pixel viewport offset). |
| `SETRENDERTARGET` | Colour and depth target addresses and formats. |
| `CLEAR` | Hardware clear, with scissor rectangles for partial clears. |
| `TEXBLT`, `VOLUMEBLT`, `BUFFERBLT` | M2MF or 2D copies; the runtime uses these to upload managed resources. |
| `DRAWPRIMITIVE`, `DRAWINDEXEDPRIMITIVE` and the `_IMM` variants | Draws. Pre-transformed (XYZRHW) vertices use a pass-through vertex shader that maps screen coordinates back to clip space. |
| `SETSTREAMSOURCE`, `SETSTREAMSOURCEUM`, `SETINDICES` | Vertex array and index bindings. User-memory streams are copied into the system-memory ring first. |
| Shader create, set and constant tokens | Compile and bind; constants go into constant buffers. |
| `SETPALETTE`, `UPDATEPALETTE` | Palettized textures are expanded to A8R8G8B8 on upload and re-expanded when the palette changes. |
| `STATESET` | Record token ranges and replay them. |

**Resources**

- **Textures.** Mipmapped and render-target textures are block-linear. Dynamic textures stay pitch-linear, so the frequent locks of old games stay cheap. Each texture gets a TIC (texture image control) entry and each sampler state a TSC entry in the tables the 3D class reads from memory. Formats: 16- and 32-bit RGB variants, DXT1 to DXT5, L8, A8L8, A8, V8U8, and for DX9 the sRGB variants and 16- and 32-bit float formats, checked against Mesa's nv50 format tables.
  - **Multisampling.** Deferred: `D3DCAPS9` reports no multisample types at first. The G92 supports 2x, 4x and 8x with block-linear multisampled surfaces and a resolve pass on flip or `StretchRect`; Mesa's nv50 blitter is the reference. Add once the DX9 feature set is otherwise complete.
- **Vertex and index buffers.** The DX8 runtime creates them as surfaces. Static ones go to VRAM. A lock with `DISCARD` hands back a fresh slice instead of waiting for the GPU (buffer renaming).
- **Depth.** D16, D24S8 and D24X8, block-linear.

**Caps reported at first:** D3DCAPS9 with 8 texture stages, vertex shader 1.1 with 256 constants and pixel shader 1.4. The shader versions in the caps move to 2.0 and then 3.0 as the compiler passes conformance at each level, so a half-finished level is never advertised to games.

## Shader pipeline

One compiler serves fixed-function and every shader model from 1.1 to 3.0. Everything becomes a vec4 intermediate form, which is lowered to scalar operations and emitted as NV50 machine code. The G92 has no fixed-function hardware, so this compiler sits under every single draw. It is built in three levels that match the plan: shader model 1 first (straight-line code, a handful of registers), then 2.0 (more registers, swizzles everywhere, static flow control, floating-point everywhere), then 3.0 (dynamic branching and loops, predication, vertex texture fetch, indexable inputs and outputs). The G92 handles all of this natively; the growth is in the front end and in register allocation, not in the hardware mapping.

**Stages**

1. **Front ends.** A token parser for vs\_1\_1 to vs\_3\_0 and ps\_1\_1 to ps\_3\_0, and a fixed-function generator that builds the same intermediate form from a state key. The parser handles the full D3D9 token format; which versions are accepted is gated by the caps.
2. **Intermediate form.** A linear list of vec4 instructions with swizzles, write masks and structured control flow (if, else, loop, rep, call). D3D modifiers are made explicit here: bias, sign-scale, x2/x4/d2, saturate, negate, complement, the ps 1.x range clamp and ps 2.0 partial precision (ignored, the hardware is fp32). The two phases of ps\_1\_4 become one program.
3. **Lowering.** Scalarise. Expand macro instructions (m4x4, m3x3, lit, dst, expp, logp, lrp, cnd, cmp, nrm, sincos, pow) and the ps 1.x texture-addressing ops (texbem, texm3x3 family, texreg2ar and friends). texkill becomes a discard. Relative addressing uses NV50 address registers; sm3 predication maps to NV50 predicate registers; structured flow becomes NV50 branches with join points.
4. **Register allocation.** Linear scan over scalar temporaries, with live ranges across control flow for sm2 and sm3. Copy propagation and dead-code removal at first; more optimisation only where a benchmark shows it matters.
5. **Emission.** Instruction encodings taken from envytools and Mesa's nv50 emitter. Long 64-bit forms only at first; short forms later for size.
6. **Linkage.** Vertex outputs are matched to pixel inputs through the result map and interpolation setup, including the sm3 semantic-based linkage and centroid and flat interpolation modifiers.

**Fallback option.** Mesa's `nv50_ir` is a complete optimising compiler for this hardware with a TGSI front end. If the in-house backend stalls at sm3, the vec4 intermediate form can be translated to TGSI and handed to a port of nv50\_ir instead. The choice is isolated behind the intermediate form, so it can be made at phase 7 without touching the HAL.

**Fixed-function keys**

- **Vertex key:** vertex blending, normals and normalisation, lighting on/off, type of each of up to 8 lights, colour-material sources, specular, local viewer, fog mode, texcoord generation and texture-transform mode per stage, point size.
- **Pixel key:** colour and alpha operation plus arguments per stage, texture type (2D, cube, volume), bump mapping, specular add, table fog mode.
- Alpha test, culling, blending and depth stay in hardware and never enter a key.

**Caching.** Compiled programs are keyed by a hash of the key bytes or shader tokens. They live in a VRAM code heap that the 3D engine addresses by offset; the least recently used ones are evicted when it fills.

**Emulated D3D features**

| Feature | Plan |
| --- | --- |
| Vertex and table fog | Computed in the generated shaders |
| Palettized textures | Expanded to 32-bit on upload |
| W-buffering | Not reported in caps at first |
| User clip planes | Clip-distance outputs from the vertex shader |
| D3DCOLOR vertex data | BGRA swizzle in vertex fetch, or in the shader if fetch can't |
| Point sprites and point size | Hardware point sprites plus a point-size output |
| ps 1.x value range | Explicit clamps to the reported range |

**Testing hook.** A CPU interpreter for the intermediate form runs every test shader too. Results from the GPU must match it closely, which isolates compiler bugs from state bugs.

## Development environment and testing

Hardware bring-up happens in Linux user space, and Windows 98 testing in a VM that owns the GTS 250 through GPU passthrough. A hard lock then costs a VM restart instead of a reboot, and Windows 98 only receives code that already works on Linux.

| Machine | Role | Notes |
| --- | --- | --- |
| Gigabyte Z77M-D3H, i5-3470 | Main rig: Linux host, Win98 in a QEMU VM with the GTS 250 passed through | VT-d on CPU and chipset; host display on the HD 2500 integrated graphics |
| Core i3 540 retro PC | Bare-metal Win98 check at every phase gate; Linux bring-up works here too | No VT-d, so no passthrough |

**Setup**

- **Bring-up on Linux through VFIO.** With the card bound to vfio-pci, the core's portable C runs as a command-line tool against `/dev/vfio/<group>`: BAR mappings, interrupts as eventfds, and IOMMU-backed DMA mappings. The system-memory paths can therefore be tested on Linux as well, and the core's OS layer maps almost one to one onto the VxD.
- **Console on the integrated GPU.** The host always runs on integrated graphics (HD 2500 on the Z77 rig, the Clarkdale graphics on the i3 if its board has outputs), so the GTS 250 stays free for tests.
- **Known-good references.** Dump register state from nouveau on the same card. For anything nouveau doesn't do, trace NVIDIA's legacy Linux driver with mmiotrace. Decode both with envytools' register database.
- **Windows 98 debugging.** The VxD writes log lines straight to COM1. In the VM, QEMU sends that port to a file on the host; on bare metal, a null-modem cable to another machine records it.
- **Fast deploy.** Linux writes builds straight onto the Win98 FAT32 partition. A script swaps driver files and registry entries; VBEMP stays installed as the safe-mode fallback.
- **Toolchains.** Fully open source, see the Toolchain section.
- **Passthrough rig.** Enable VT-d in the Z77 BIOS (update it if the option is missing) and check that the GTS 250 sits alone in its IOMMU group. Hand it to QEMU as the VM's primary VGA (vfio-pci with x-vga=on) so Win98 sees the card's VESA BIOS. Snapshots restore a known state; QEMU's monitor and tracing help debugging. Known snags: the G92 has no function-level reset, so a crashed VM may need a bus reset or host reboot, and Win98 under KVM may need JHRobotics' patcher9x.

**Test levels**

| Level | Runs on | What | Pass criterion |
| --- | --- | --- | --- |
| Core | Linux | Fills, blits, memory copies, fence stress, map/unmap, deliberately broken pushbuffers | 1 hour of stress without a hang; traps reset only the channel |
| Compiler | Linux | Every shader 1.x instruction and modifier, plus sampled fixed-function keys | GPU output matches the CPU interpreter within tolerance |
| 2D | Win98 | Desktop use, mode switches, DirectDraw SDK samples | No corruption, no hang |
| Direct3D | Win98 | DX7, DX8.1 and DX9 SDK samples, matched to the shader level the caps advertise | Screenshots match golden images within a diff threshold |
| Workloads | Win98 | 3DMark2000, 3DMark2001 SE, the game list | Completes and looks right |

**Golden images.** The same card runs Windows XP with NVIDIA's official driver. Capturing the same test scenes there gives reference screenshots from identical hardware, which are a better baseline than the D3D reference rasterizer alone.

## Toolchain

The whole build and debug chain is open source. The only proprietary pieces are Windows 98, the DirectX runtime and the test workloads, none of which the build depends on.

| Piece | Tool | Open source |
| --- | --- | --- |
| 16-bit display driver and VxD | [Open Watcom 2](https://github.com/open-watcom/open-watcom-v2), the compiler vmdisp9x uses | Yes |
| 32-bit HAL DLL | MinGW-w64 i686 GCC, no SSE, only Win98-era imports | Yes |
| Core library and shader compiler | GCC or Clang on Linux, same sources as the VxD | Yes |
| Resources and INF | Open Watcom wrc or windres; INF is plain text | Yes |
| DDI headers (ddrawi.h, d3dhal.h) | Wine and ReactOS carry DX7-level copies; vmhal9x ships what it needs | Yes, DX8 extensions to verify |
| Hardware reference and tools | nouveau, Mesa nv50, envytools (nvbios, nva, envydis, demmt) | Yes |
| Kernel debugging | Serial log to a host file; QEMU gdbstub attached to the VM instead of WDEB386 | Yes |
| Conformance tests | Wine's ddraw and d3d8 test suites, built to run natively on Win98 | Yes |
| OS and runtime | Windows 98 SE, DirectX 9.0c (the last runtime for 9x) | No, unavoidable |
| DDK documentation and sample drivers | Win98 DDK, DirectX 9.0 DDK, free downloads | No, used for reading only |
| Workloads | 3DMark2000, 3DMark2001 SE, the game list | No, test material only |

## Repository layout

One repository, `nvlegacy`, holds everything. The split follows the three binaries plus the two pieces they share: the GPU core, which is compiled into both the VxD and the Linux tool, and the shader compiler, which is compiled into both the HAL and the Linux test harness. Each top-level directory builds with exactly one toolchain.

```
nvlegacy/
├── CLAUDE.md                 agent entry point: build and test commands, conventions, where to look
├── README.md
├── LICENSE                   MIT, so nouveau and Mesa code can be carried over unchanged
├── Makefile                  top level: linux, tests, win98, deploy targets
├── docs/
│   ├── DESIGN.md             export of this tab
│   ├── SETUP.md              export of the setup tab
│   ├── hw/                   findings made during bring-up: register notes, quirks, dump diffs
│   └── ddi/                  notes on Win9x DDI behaviour that the DDK leaves unclear
├── core/                     portable C, no OS headers; becomes nv50core.vxd and nv50tool
│   ├── include/nv50core/
│   │   ├── api.h             the ioctl ABI shared with every ring-3 client; versioned
│   │   └── core.h            internal API: bo, channel, fence, mmu
│   ├── os/
│   │   ├── os.h              the OS layer: map_phys, alloc_pinned, irq_hook, sleep, log
│   │   ├── linux_vfio.c      implementation over /dev/vfio
│   │   └── win9x_vxd.c       implementation over VMM services
│   ├── hw/
│   │   ├── nv50_regs.h       MMIO registers, generated from envytools rnndb
│   │   ├── nv50_2d.h, nv50_3d.h, nv50_m2mf.h   class methods, generated
│   │   └── gen/              the generator script and the rnndb snapshot it ran on
│   ├── bar.c  mmu.c  vram.c  instmem.c
│   ├── fifo.c  gr.c  gr_ctxprog.c (generated context program for NV92)
│   ├── fence.c  intr.c  timer.c  owner.c
│   ├── mode_vbe.c            VBE mode-list parsing; the INT 10h call itself lives in the OS layer
│   ├── disp/                 native modesetting track, ported from nouveau's engine/disp
│   └── tests/                Linux unit and stress tests
├── pushbuf/                  pushbuffer writer shared by every client: method macros, fences
│   ├── pb.h
│   ├── ops_2d.c  ops_m2mf.c  helpers for fills, blits, copies
│   └── nv50_classes.h        class handles and subchannel assignments
├── drv16/                    nv50.drv, 16-bit, Open Watcom
│   ├── init.c  enable.c      driver entry, Enable/Disable, DOS-box transitions
│   ├── modes.c               mode validation, VBE 3.0 CRTC requests, palette, gamma
│   ├── dib.c                 DIBENG hooks and the software fallback decision
│   ├── accel.c               GDI fills and blits through the GDI channel
│   ├── ddhal16.c             hands DirectDraw the 32-bit HAL entry points
│   ├── flat.asm  vxdcall.asm flat selector access, VxD entry thunks
│   ├── nv50.def  nv50.rc
│   └── makefile              wmake, modelled on vmdisp9x
├── vxd/                      nv50core.vxd, Open Watcom
│   ├── ddb.asm               device descriptor block, control dispatch
│   ├── ioctl.c               DeviceIoControl table, argument validation
│   ├── pci.c  irq.c          configuration space, VPICD hook
│   ├── v86int10.c            real-mode INT 10h via Exec_Int (fallback path)
│   ├── serial.c              COM1 logging
│   └── makefile
├── hal32/                    nv50hal.dll, 32-bit, MinGW
│   ├── dllmain.c  client.c   process attach, core handle, channel per context
│   ├── ddi/                  ddrawi.h, d3dhal.h and friends: open-source copies plus DX9 additions
│   ├── ddraw/
│   │   ├── caps.c  surface.c  blt.c  flip.c  lock.c  palette.c  overlay.c
│   ├── d3d/
│   │   ├── context.c         context create and destroy, per-context state
│   │   ├── dp2.c             the DrawPrimitives2 token loop
│   │   ├── state.c           shadow state and dirty groups, emission to NV84_3D
│   │   ├── texture.c         TIC and TSC tables, uploads, palettized expansion
│   │   ├── vertex.c          declarations, streams, index buffers, renaming
│   │   ├── shaders.c         bridge to the compiler and the program cache
│   │   ├── query.c  stateset.c  formats.c  caps9.c
│   └── Makefile
├── shader/                   compiler, builds on Linux and into hal32
│   ├── include/shader.h      the one public entry point: compile(key or tokens) to a program
│   ├── ir/                   vec4 intermediate form: build, lower, optimise, print
│   ├── frontend/
│   │   ├── d3dsm.c           token parser, vs_1_1 to vs_3_0 and ps_1_1 to ps_3_0
│   │   ├── ffvs.c  ffps.c    fixed-function vertex and pixel generators
│   │   └── keys.h            the fixed-function key structures
│   ├── backend/nv50/
│   │   ├── isa.h  emit.c  ra.c  link.c
│   ├── interp/               the CPU interpreter, the test oracle
│   └── tests/                shader fixtures, expected results, conformance runner
├── tools/
│   ├── linux/                nv50tool: dump, 2D test, stress, dp2 replay, disp bring-up
│   ├── win98/                fbdump.exe, dp2rec (DP2 stream recorder), install.bat
│   ├── vm/                   run-win98.sh, switch-gpu.sh, smb.conf, make-transfer.sh
│   ├── capture/              grab.sh over the capture dongle, compare.py image diff
│   └── gen/                  rnndb header generator, ctxprog extraction
├── install/                  nv50.inf, version resources, the release package layout
├── tests/
│   ├── golden/               reference screenshots from Windows XP on this card
│   ├── sdk/                  the list of SDK samples per phase and how each is judged
│   └── games.md              the target game list with status
└── ref/                      gitignored clones: linux, mesa, wine, reactos, envytools, vmdisp9x, vmhal9x
    └── dumps/                committed: MMIO dumps under nouveau, the VBIOS image
```

**Where each directory runs and builds**

| Directory | Toolchain | Runs on | Depends on |
| --- | --- | --- | --- |
| `core/` | GCC (Linux tool), Open Watcom (VxD) | Linux ring 3, Win98 ring 0 | nothing but `os/` |
| `pushbuf/` | header and small C, both compilers | every client | `core/include` |
| `drv16/` | Open Watcom 16-bit | Win98 GDI | `pushbuf/`, `core/include` |
| `vxd/` | Open Watcom | Win98 ring 0 | `core/` |
| `hal32/` | MinGW i686 | Win98, inside each process | `pushbuf/`, `shader/`, `core/include` |
| `shader/` | GCC (tests), MinGW (HAL) | Linux and Win98 | nothing |
| `tools/linux/` | GCC | Linux host | `core/`, `pushbuf/`, `shader/` |
| `tools/win98/` | MinGW | Win98 | `core/include` |

**Conventions**

- `core/` and `shader/` are written in the C99 subset that Open Watcom 2 and GCC both accept: no variable-length arrays, no designated initialisers in Watcom-compiled files, fixed-width types from a local `types.h`, no `inline` keyword games. If a file cannot be built by both, it does not belong in these directories.
- `core/include/nv50core/api.h` is the ABI. It carries a version number that `GET_INFO` returns; every ring-3 client checks it before any other call, and incompatible changes bump it.
- Generated files (`hw/*.h`, `gr_ctxprog.c`) are committed along with the script and input snapshot that produced them, so a build never depends on `ref/`.
- Every directory with code has a `tests/` or a test target; `make test` on Linux runs the core, shader and tools tests, and `make win98` produces `install/` ready for the deploy script.
- `CLAUDE.md` stays short: the build and test commands, the phase currently in progress, the rule that caps follow passing tests, and pointers into `docs/`.

## Phased plan

The plan reaches a full DirectX 9 driver in eight phases, each gated by a test it must pass. The DX9 driver interface is in place from phase 5 on; what grows afterwards is shader support, level by level, so the shader model 1 milestone that covers most Windows 98 games arrives before the sm2 and sm3 work starts. Every phase leaves something usable even if the project stops there.

_Diagram (see the live design doc). Phases and exit criteria:_

| Phase | Work | Exit criterion |
| --- | --- | --- |
| 0 | Setup and reconnaissance: passthrough rig, serial log, nouveau dumps | VBE modes and register dumps captured |
| 1 | GPU core in Linux user space via VFIO: page tables, channels, PGRAPH init, fences | 2D blits on screen, 1 h stress clean |
| 2 | Win98 desktop on the core: VxD + nv50.drv with GPU fills and blits | Stable accelerated desktop, all modes |
| 3 | DirectDraw HAL: blits, colour keys, flips, 8-bit palettes | SDK samples and a DirectDraw game run |
| 4 | Shader compiler, sm1 level, on Linux (parallel with 2 and 3) | All tests match the CPU interpreter |
| 5 | Direct3D: DX9 DDI, fixed function | DX7 SDK samples, 3DMark2000 |
| 6 | Shader model 1: the DX8.1 era | 3DMark2001 SE, most of the game list |
| 7 | Full DirectX 9: sm 2.0 and 3.0, MRT, queries, instancing | 3DMark03 and a DX9 game complete |
| 8 | Optional: OpenGL ICD via Mesa nv50 on the same core | — |

_Native modesetting is a third track on Linux that starts after phase 1 and lands when stable._

**Scope decision by the owner, 2026-11-07:** Direct3D ends at the full
DirectX 8.1 feature level (fixed function, T&L, vertex shaders 1.1 and
pixel shaders 1.1-1.4: phase 6). Phase 7 (sm 2.0/3.0) is dropped: real
DirectX 9 gaming is a Windows XP affair, and no game needs DX9 that does
not also run on XP. The driver still serves the DX9.0c runtime (DX9
applications run on the DX8-level device). After phase 6, in this order:
native modesetting (flat-panel scaling, clone mode so VGA and the capture
card run in parallel), the driver tab (vsync, fan mode, an fps limiter at
fractions of the refresh rate, scaling), stabilisation and compatibility,
then OpenGL (phase 8, now wanted).

The shader compiler runs on Linux, so it can be built in parallel with the Windows 98 2D work; both are needed before Direct3D starts. Native modesetting is a third track: Linux-side display work that can start after phase 1 and is folded in when stable. OpenGL waits until the DirectX 9 goal is met.

## Implementation directions

Concrete guidance for whoever builds this, collected from the review passes. Each item is small on its own and expensive to discover the hard way.

**GPU core**

1. Diff first, write second. Before any init code, dump the full MMIO state of the card under nouveau (after modeset, after a 3D test) with envytools and keep the dumps in the repo. Every bring-up step compares against them.
2. Use nouveau's generated NV92 context program verbatim and its `gr/nv50.c` init sequence in order; do not reorder for tidiness until everything works.
3. Keep every VRAM address the VBIOS may use untouched (first 256 KB, last 1 MB) and verify after each INT 10h mode set that the BIOS left the page tables and `0x1700` window as the driver set them, or restore them.
4. Channel control areas are 8 KB per channel in BAR0 (`0xc00000 + chid * 0x2000` on this generation): hand each client only its own page.
5. Implement fence timeouts as hang detection from day one: on timeout, log PGRAPH trap and PFIFO status to the serial port before attempting a reset. A silent hang on Win98 is a reboot.
6. Legacy INTx only. Win98 has no MSI; under VFIO INTx is masked until the handler clears the source, so the handler must ack `PMC_INTR` sources completely.

**2D and DirectDraw**

7. List a superset of modes in the INF and reject unsupported ones in the driver's mode validation, since VBE mode lists differ per BIOS.
8. Colour-keyed blits on the 2D engine first; the 3D quad fallback only where the hardware keying semantics differ from DirectDraw's.
9. The Disable/Enable path (DOS boxes, shutdown, mode changes) is a full re-init: drain channels, release the framebuffer mapping, call the BIOS, then re-establish BAR1 mappings and re-verify the fence page.

**Direct3D**

10. Record the DP2 token stream of every failing game to the transfer disk; a replay tool on Linux that feeds recorded streams through the HAL against the real card is the fastest D3D debugging loop.
11. Caps are a contract: never advertise a shader version, format, or multisample type that lacks a passing conformance test. Games pick code paths from caps and fail in confusing ways otherwise.
12. Match D3D's pixel-centre and fill conventions exactly (half-pixel offset, top-left rule, flat-shading provoking vertex) before any game testing; most 'texture seam' and 'blurry UI' bugs come from this.
13. Compare against the DX9 reference rasterizer on the same machine only for arithmetic, not for speed; golden images from Windows XP on this card decide what 'correct' looks like.

**Shader compiler**

14. Build the CPU interpreter for the intermediate form before the NV50 backend; every test case runs on both and the diff is the test oracle.
15. ps 1.x semantics are the risky part, not sm3: fixed-point ranges, `_bx2` and friends, texture-addressing ops that read earlier results. Port the Wine d3d8 shader tests early.
16. Use `envydis` on every emitted program during tests to catch encoding errors that happen to run.

**Windows 98 binaries**

17. Audit the 32-bit HAL's imports with `objdump -p` against Win98's export lists of kernel32, user32, gdi32 and msvcrt; link with `-march=i686 -mno-sse -mfpmath=387`, static libgcc, no C++ exceptions, no TLS callbacks.
18. The VxD's serial logging writes COM1's ports directly, so disable COM1 in Device Manager inside the VM (or claim it in the VxD) to keep VCOMM off the port.
19. Win98's 16-bit driver and VxD build with Open Watcom; keep `wmake` files next to vmdisp9x's as the template and build vmdisp9x unchanged once as the toolchain check.

## Risks, open questions and references

The biggest technical risk is taking over GPU memory mapping from the VESA BIOS without losing the picture. The biggest practical risk is scope, so every phase must leave something usable behind.

| Risk | Effect | Mitigation |
| --- | --- | --- |
| BAR1 takeover breaks the BIOS-set scanout, or later INT 10h mode changes | Black screen, mode switches fail | Remap the framebuffer at identical offsets; Restore BIOS-expected state around every VBE call; keep the VBIOS's reserved VRAM untouched; native modesetting as the lasting fix |
| PGRAPH init or context errors on NV92 | 3D hangs | Use nouveau's generated context program unchanged; diff register dumps against nouveau |
| A GPU hang locks Windows 98 completely | Slow debugging | Linux bring-up first, Win98 testing in the passthrough VM, trap handler, watchdog in fence waits |
| Shared-arena and RAM limits of Win98 | Allocation failures | Map the BAR1 window once; budget arena use; cap the VM at 512 MB RAM; existing Win98 memory patches |
| Old games lock surfaces every frame | Slow on block-linear memory | Pitch-linear dynamic surfaces; cached staging buffers |
| DDI behaviour only loosely documented | Game-specific bugs | DDK sample drivers as reference; log DP2 streams of failing games |
| Card stays at its boot clocks and fan curve | Heat or lower speed | Watch temperatures from phase 1; port nouveau's fan and clock code only if needed |
| One-person scope | Project stalls | Each phase ships on its own; rough budget well over a year of evenings, phases 5 to 7 the longest, with the sm1 milestone usable long before sm3 is done |
| VGA mode switches for full-screen DOS boxes and shutdown | Hangs or garbage after returning from a DOS session | Disable/Enable path drains all channels, re-maps the framebuffer and re-inits after the BIOS reprograms the display; tested in phase 2 |
| PGRAPH context switching between the GDI channel and D3D channels | Corruption once a game runs beside the desktop | Multi-channel save/restore stress test in phase 1, not only single-channel init |
| Fixed-function shader keys explode combinatorially | Cache thrash and stutter in state-heavy games | Bounded cache with LRU eviction; test with a game that changes state every draw |
| DX8 and DX9 DDI structures missing from open-source headers | Build depends on the Microsoft DDK | Check Wine, ReactOS (its d3dhal.h is the XP-DDK version with the DX9 tokens) and vmhal9x headers in phase 0; write the missing definitions from the DDK documentation |
| Shader model 2 and 3 compiler grows far beyond the sm1 one | Phase 7 stalls | Caps advertise only the passing level, so sm1 games are never affected; the intermediate form allows switching the backend to a port of Mesa's nv50\_ir |

**Open questions**

- [ ] Does the board have a COM header and working on-board video outputs?
- [ ] Which VBE modes does the GTS 250 BIOS list, especially 320x240, 512x384 and 8 bpp?
- [ ] Which DX9 titles are confirmed to run on Windows 98 SE, for the phase 7 exit test? Confirmed: 3DMark03 officially listed Windows 98/SE/ME and runs natively on 98 SE (Vogons users have scores from 98 SE with GeForce 7800 GTX and Radeon X800 cards). 3DMark05 requires Windows 2000/XP and is out, since KernelEx is not an option here. Still to check: Far Cry (1.3x patch, sm2 and sm3 paths) and early Half-Life 2 builds, both of which listed 98 SE at release.
- [ ] NV50\_2D has `COLOR_KEY_ENABLE`, `COLOR_KEY_FORMAT` and `COLOR_KEY` methods: confirm they cover DirectDraw's source keying, and whether destination keying needs the 3D fallback.
  - [ ] Do VGA DAC writes change the LUT in VBE direct-colour modes (gamma in the VBE phase)?
  - [ ] What does the VBIOS leave as boot clocks and fan duty on this card, and how hot does it run under a 3D load without driver fan control?
- [ ] Can the NV50 display overlay layer scale YUV for DirectDraw overlays?
- [ ] Which games form the target list?

**References**

- [nouveau kernel driver](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau): `nvkm/engine/fifo`, `nvkm/engine/gr` (nv50.c, ctxnv50.c), `nvkm/subdev/mmu`, `nvkm/subdev/bar`, `nvkm/engine/disp`
- [Mesa nouveau Gallium drivers](https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers/nouveau): `nv50/` for state, formats and 2D; `codegen/` for the NV50 instruction emitter
- [envytools](https://github.com/envytools/envytools) and its [documentation](https://envytools.readthedocs.io): register database, mmiotrace decoding, Tesla ISA notes
- [vmdisp9x](https://github.com/JHRobotics/vmdisp9x), [vmhal9x](https://github.com/JHRobotics/vmhal9x), [SoftGPU](https://github.com/JHRobotics/softgpu): Win9x driver skeleton, DirectDraw HAL structure
- [Michal Necasek's Win9x minidriver notes](http://www.os2museum.com/wp/windows-9x-video-minidriver-hd/): origin of the boxv9x driver
- Windows 98 DDK and DirectX 9.0 DDK: DDI headers, documentation and sample drivers; the DX9 DDK still documents the Windows 9x driver model (offline)
