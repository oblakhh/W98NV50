# NV50 Win98 Native Driver: Design

The design of nvlegacy: what it is for, how it is structured and why.
How the code is built in detail is `docs/architecture.md`; where the
project stands is `docs/roadmap.md`. This file is the source of truth; the
live copy on claude.ai is a snapshot of it (see "Where this document
lives" at the end).

## Goals and scope

nvlegacy is a native Windows 98 SE display driver for the GeForce GTS 250.
It implements the Windows 9x DirectX driver interface up to the DirectX
8.1 feature level, so DirectDraw and every Direct3D version from 3 through
8.1 run directly on the hardware, with no OpenGL or Wine translation layer
in between. Most Windows 98 games stop at DirectX 8.1, and so does the
driver (owner's decision, 2026-11-07); DirectX 9 applications still run,
through the 9.0c runtime on the DX8-level device.

| Item | Detail |
| --- | --- |
| GPU | GeForce GTS 250 1 GB: G92b, chipset NV92, Tesla generation (NV50 family), PCIe |
| Host | Core i3 540 (Clarkdale) retro PC for bare metal; a Z77 rig (i5-3470) with the card passed through to a VM for development |
| OS | Windows 98 SE with the DirectX 9.0c runtime (the last one for Windows 9x), which also serves DirectX 3 to 8.1 titles |
| Reference material | nouveau kernel driver, Mesa's nv50 Gallium driver, envytools: all MIT-licensed, so code can be reused directly |

**Goals**

1. **Accelerated desktop.** Every mode the card offers at 8, 16 and 32 bpp,
   with GDI fills and blits on the GPU.
2. **DirectDraw 7 HAL.** Hardware blits, colour keys, stretching, flips and
   8-bit palettized modes for older DirectDraw games.
3. **Direct3D fixed function.** T&L, multitexturing, DXT compression, cube
   maps: the DX6 and DX7 era, and the DX5 interfaces before them.
4. **Shader model 1.** Vertex shader 1.1, pixel shader 1.1 to 1.4, vertex
   streams, volume textures, point sprites: the DX8 and DX8.1 era, where
   most Windows 98 games live.
5. **Native display.** Modesetting through the display engine, with
   flat-panel scaling, clone mode, gamma ramps and a hardware cursor, and a
   driver tab in Display Properties (vsync, frame limit, FSAA, scaling, fan).
6. **Proof:** 3DMark2000 and 3DMark2001 SE complete, plus a target game list
   chosen with the owner.
7. **OpenGL.** An OpenGL ICD (`nv50gl.dll`, loaded by Windows 98's own
   OPENGL32.DLL) on the same core, after stabilisation (phase 8): a native
   fixed-function GL 1.1 subset for Quake 2, Quake III Arena and Return to
   Castle Wolfenstein, sharing the HAL's pushbuffer, 3D state and
   fixed-function program generators by source; not Mesa (owner,
   2026-11-15; docs/plans/opengl-plan.md section 3). The ICD's shell sits
   behind a narrow interface, so Mesa could still replace the GL part.

**Non-goals:** shader model 2.0 and above with the rest of the DirectX 9
driver interface (the former phase 7, dropped 2026-11-07: real DirectX 9
gaming is a Windows XP affair, and no game needs DX9 that does not also
run on XP), reclocking (the card stays at its VBIOS boot clocks),
multi-monitor beyond clone mode, TV-out, video decode and power
management. Chip-specific code stays isolated so other G8x/G9x cards could
follow.

## Architecture

The driver is three binaries in the places Windows 98 expects them, plus a
small property-sheet DLL: a 16-bit display driver for GDI (`nv50.drv`), a
32-bit HAL DLL for DirectDraw and Direct3D (`nv50hal.dll`), one ring-0 VxD
that owns the GPU (`nv50core.vxd`), and the "GeForce" page in Display
Properties (`nv50cpl.dll`).

Applications reach the hardware through GDI (nv50.drv) or the DirectX
runtime (nv50hal.dll). Both get memory and channels from the core through
a small ioctl API, but then write pushbuffers and start the GPU
themselves, so a frame needs no ioctl. A future OpenGL ICD (nv50gl.dll,
docs/plans/opengl-plan.md) is a further client of the same core API. Test tooling that
injects input into the guest is a separate VxD (`nvinput.vxd`): the
graphics driver contains no networking or remote-control code.

## Shared GPU core (nv50core.vxd)

One ring-0 VxD owns the hardware: memory, channels, fences, interrupts,
the display engine, the fan, the settings and the log. Every other
component is a client through the ioctl API, so another driver can reuse
it unchanged. The same C sources build as a Linux user-space tool
(`nv50tool`) over VFIO, which is how the hardware was brought up and how
card-level tests run.

**Hardware bring-up, following nouveau** (`core/bar.c` `nv50_core_init`;
the measured facts are in `docs/hw/bringup.md`):

1. **Map the BARs.** BAR0 is MMIO (16 MB), BAR1 the CPU window into VRAM
   (256 MB), BAR3 the instance-memory window (32 MB). Not all 1 GB of VRAM
   is CPU-visible at once.
2. **GPU virtual memory.** One NV50 page directory with 4 KB and 64 KB
   pages. The page table entry carries the memory type, which decides
   pitch-linear versus block-linear (tiled) layout, and the compression
   tags for multisampled surfaces.
3. **Take over BAR1 without losing the framebuffer.** On NV50 the CPU
   windows BAR1 and BAR3 go through their own GPU page tables once the
   driver programs them. Scanout is unaffected, but the CPU's and the
   VBIOS's view of the framebuffer through BAR1 changes, so the driver
   identity-maps the framebuffer at the same BAR1 offset and never hands
   out the VRAM the VBIOS uses: the first 256 KB and the last 1 MB (rule
   6; nouveau's `rsvd_head` and `rsvd_tail`). Instance memory and the heap
   stay out of both. The display engine's own buffers (LUT, cursor,
   notifier, pushbuffer) come from the heap too.
4. **PFIFO.** Channels in indirect-buffer (IB) mode, the scheme G84 and
   later use: a pushbuffer ring and an IB ring per channel, a RAMHT, and
   `DMA_IN_MEMORY` objects covering the GPU virtual address space for the
   2D, 3D and M2MF classes.
5. **PGRAPH.** Initialised with the context program nouveau generates for
   NV92 (`core/gr_ctxprog.c`, committed with its generator), then the
   engine classes NV50_2D, NV84_3D and M2MF are bound.
6. **Fences.** Every kick ends with a reference-count write (`REF_CNT`,
   read back from the channel's control page); the 3D engine's QUERY_GET
   semaphore into a fence page is the second form, used by `nv50tool` and
   the tests. Clients poll; `FENCE_WAIT` spins in short steps and never
   sleeps. Every wait has a timeout that dumps PGRAPH and PFIFO state
   first (rule 7).
7. **Interrupts and traps.** The PCI IRQ through VPICD, legacy INTx only
   (Win98 has no MSI). PGRAPH and PFIFO traps are logged with the faulting
   method and channel; the trapped channel is marked errored and its
   clients switch acceleration off, rather than the machine hanging.

**Memory placement**

- **What Windows 98 sees of VRAM:** at most 256 MB (owner guidance,
  2026-11-01). Win98 has known trouble with large video memory
  (address-space exhaustion, software that misreads large sizes), and
  256 MB is plenty there. The cap is the video memory reported to
  DirectDraw and Direct3D (`drv16/dd.c`); the GPU itself uses all of its
  VRAM through its own page tables (render targets, texture copies, the
  HAL's shadows and the core's heaps), so the chip is not slowed by it.
  The HAL keeps two budgets: what the application asked for against the
  Windows-facing total, and the GPU-only copies against the rest of the
  heap (about 700 MB on the 1 GB card).
- **The VRAM heap is untyped** (owner decision, 2026-11-10): a first-fit
  allocator with free-list coalescing, no bank-swizzled kinds. Z buffers
  are therefore always Z32_FLOAT (with an 8-bit stencil when asked), also
  for D16 and D24: more depth precision than asked and less flicker in old
  games, and the 4x/8x Z compression works on that format.
- Pushbuffers, surfaces and the HAL's 16 MB vertex ring live in VRAM;
  vertex and index data arrive from the runtime's system memory and are
  copied into the ring per DP2 call. Pinned, physically contiguous system
  memory (entered into the GPU page table) is used only where the CPU
  must read what the GPU wrote: the 16-bit Z lock's twin.
- Ring-3 access needs no special mapping on Win9x: pages the VxD maps with
  `_MapPhysToLinear` or allocates with `_PageAllocate` live in the system
  arena, readable and writable from ring 3 in every process. The core
  hands the linear address to the client.
- **Ownership.** A client marks its buffers as a process's (`BO_OWN`);
  the OpenGL ICD, which runs in the game's own process, also marks its
  channel (`CHAN_OWN`, since 2026-11-15, docs/plans/opengl-plan.md); the
  GDI and DirectDraw channels are never owned. The VxD hooks process
  termination and frees what a crashed game left behind, the channel
  first and only once the GPU is idle on it, the buffers once the display
  no longer shows them.

**Submission path.** Ring-3 clients write methods straight into their
mapped pushbuffer and kick the channel by writing the IB put pointer in
the mapped channel control area (8 KB per channel in BAR0; each client
gets only its own page). No ioctl per frame. A debug build routes kicks
through an ioctl that validates the stream first.

**Core API (DeviceIoControl, `core/include/nv50core/api.h`, API version
9).** The ABI carries a version number that `GET_INFO` returns; every
client checks it before any other call, and incompatible changes bump it
(rule 3). `docs/architecture.md` lists every call; the groups are:

| Group | Calls | Notes |
| --- | --- | --- |
| Information | `GET_INFO` | chipset, VRAM, BAR sizes, VA layout, display ports, API version; first call of every client |
| Buffer objects | `BO_ALLOC`, `BO_FREE`, `BO_OWN`, `BO_STATS` | VRAM or pinned system memory, pitch or block-linear, CPU-mapped on request; freed only after a fence passes; owned by a process |
| Channels | `CHAN_CREATE`, `CHAN_DESTROY`, `FENCE_WAIT`, `SUBMIT` | one channel for GDI, one DirectDraw channel shared by every process, on which Direct3D runs too; `SUBMIT` validates and kicks a stream from the VxD side |
| Display | `MODE_LIST`, `MODE_SET`, `MODE_RELEASE`, `SCANOUT_BASE`, `SCANOUT_STATUS`, `PALETTE_SET`, `CURSOR_SET`, `CURSOR_MOVE`, `DISP_PORTS`, `DISP_IDENTIFY`, `GAMMA_SET/GET/LUT` | native modesetting only (the VBE path is set by nv50.drv through DPMI); `MODE_RELEASE` parks the display for the VBIOS (DOS boxes) |
| Settings and sensors | `SETTINGS_GET/SET`, `THERM_GET/SET`, `CLOCKS_GET` | the driver tab's settings (registry-backed), the fan, the clocks (read only) |
| Log | `LOG_WRITE`, `LOG_READ` | the VxD's log ring, the log on a real PC |
| Debug | `REG_PEEK`, `REG_POKE` | `REG_PEEK` is served read-only in every build; `REG_POKE` is defined but not served by the VxD |

**Portability rule.** All core code is plain C behind a small OS layer:
map a physical range, allocate pinned pages, hook an IRQ, sleep, log. The
same sources build as the Win98 VxD, as the Linux tool, and against a
device model (`tools/simgpu`) for hardware-free tests.

## 2D: display driver and DirectDraw HAL

**Display driver (nv50.drv, 16-bit).** Forked from vmdisp9x (itself based
on Michal Necasek's boxv9x) and built on the Win9x DIB engine (DIBENG),
which draws everything in software by default. The driver accelerates
fills, blits with any ROP3 and brush, screen-to-screen copies and
SaveScreenBitmap through its own GDI channel, writing the pushbuffer
through 16-bit selectors over the mapped regions with 32-bit inline
assembly rather than calling the VxD per operation.
Before DIBENG touches the framebuffer in software, the driver waits for
outstanding GPU work; a flag tracks whether any is pending, so idle
desktops pay nothing.

Modes come from the display engine (native path) with the VBE BIOS as the
fallback (`NativeDisplay` in SYSTEM.INI): VBE functions 4F00/4F01 list the
modes, an INT 10h call through DPMI sets them at the BIOS default
refresh, the way VBEMP does. The native path owns the refresh choice, the
LUT (gamma ramps at every depth), the hardware cursor and the scaling
policy; the VBE path has none of these and lets the VBIOS stretch. Full-screen DOS boxes and shutdown release the display to the
VBIOS (`MODE_RELEASE`) and re-initialise it on return.

**Native modesetting** is a port of nouveau's NV50 display code (`engine/disp`,
the EVO channels) in `core/disp/`, developed on Linux through VFIO with
the capture card as the display and folded into the VxD once stable. The
VBIOS's own init scripts are run through an interpreter in `core/bios/`
so a card can be brought to a known display state without a POST.

**Display policy** (`docs/display-policy.md`): ports and screens, the
primary's limits, a second screen on head 1 for clone mode, per-port
scaling on digital screens (none, centre, full, aspect; aspect is the
default), the refresh default for analog screens.

**DirectDraw HAL (nv50hal.dll, 32-bit, ring 3).** Structured like vmhal9x.
The 16-bit driver hands DirectDraw the HAL's entry points; the 32-bit DLL
is loaded into every process that uses DirectDraw and talks to the core
through its own channel.

| Callback | Implementation |
| --- | --- |
| `CreateSurface` / `DestroySurface` | Driver-allocated through `BO_ALLOC`. Every application surface is pitch-linear (that is what Lock hands out); render targets and depth buffers get a block-linear shadow the GPU draws into, textures a block-linear GPU copy. |
| `Blt` | NV50_2D copies, fills, source colour keys and filtered stretches; ROPs other than SRCCOPY, destination keys, mirroring stay with DirectDraw's emulation. |
| `Flip` | Native path: a new scanout base through the display engine; VBE path: the VGA CRTC start address. Three vsync modes from the tab (application / on / off), a frame limit at fractions of the refresh, and a pacing rule that keeps the CPU at most two frames ahead (`FLIP_LEAD`). |
| `Lock` | A direct pointer after a wait for the GPU (`DDLOCK_DONOTWAIT` is not honoured; there is no Unlock callback). A render target's shadow is resolved into the linear surface on Lock, and the next draw re-reads it. A 16-bit Z buffer's lock converts the Z32 depth to R16 on the GPU into a system-memory twin and writes changes back. |
| `GetBltStatus` / `GetFlipStatus` | Fence check, never blocks. |
| `WaitForVerticalBlank` / `GetScanLine` | The head's line counter (`SCANOUT_STATUS`). |
| Palettes (8-bit modes) | nv50.drv loads the DAC through the VxD (`PALETTE_SET`); the HAL has no palette callbacks. 2D blits work in 8 bpp; Direct3D is not offered in 8-bit modes. |
| `UpdateOverlay` | Not offered. Whether the NV50 overlay scales YUV the way DirectDraw expects is open. |
| Gamma | `SetDeviceGammaRamp`, `IDirectDrawGammaControl` and D3D8 `SetGammaRamp` all end in nv50.drv's `DDIGammaRamp`, which hands the ramp to the head's LUT. |

The HAL also answers `GetDriverInfo`, which is where Direct3D plugs in.

## Direct3D HAL

Direct3D lives in the same DLL and translates the DrawPrimitives2 (DP2)
token stream into NV84_3D methods. Tokens only update a shadow copy of the
state; real hardware state is emitted lazily, per dirty group, when a
draw arrives.

**DDI surface exposed.** The DX7 level (context create and destroy,
`DrawPrimitives2`, `ValidateTextureStageState`, `Clear2`, the extended
caps and the texture format list), the DX8 additions through
`GetDriverInfo2` (`D3DCAPS8`, the DX8 format list with the multisample
types, the DP2 tokens for streams, index buffers, shaders, state blocks and
volume textures), and the DX5/DX6 render states of the older interfaces,
mapped onto stage 0. One HAL serves all runtimes: the DirectX 9.0c runtime
on Windows 9x drives ddraw, d3d8 and d3d9 interfaces through this same
driver, with older interfaces mapped onto the newer tokens by the runtime.
DX9 applications run on the DX8-level caps.

**Per-context state.** Render states, eight texture stages, transforms,
lights, material, viewport, clip planes, streams, indices, shader handles
and constants. Each group has a dirty bit.

**Draw path**

1. If fixed function is active, compute the vertex and pixel shader keys
   from the current state.
2. Look the shaders up in the cache; compile on a miss.
3. Emit dirty state groups, then vertex array bindings.
4. Emit the draw: index buffer in memory for buffered draws, inline indices
   for user-pointer draws, each DP2 draw record reading exactly its own
   vertices.

**Token mapping (main cases)**

| DP2 token | Hardware action |
| --- | --- |
| `RENDERSTATE` | Depth, stencil, blend, alpha test, cull, fill mode and colour mask map to NV84_3D state directly; ZBIAS is a polygon offset in measured units; MULTISAMPLEMASK is `MSAA_MASK`. Fog, lighting, specular, colour keying and dither go into the shader key. Flat shading sets the provoking vertex to first, as D3D expects. |
| `TEXTURESTAGESTATE` | Filtering, addressing, border, LOD bias and anisotropy build a sampler (TSC) entry. Colour/alpha ops and texcoord routing go into the shader keys. |
| `SETTRANSFORM`, `SETLIGHT`, `SETMATERIAL` | Written into the fixed-function constant buffer. |
| `VIEWPORTINFO`, `ZRANGE` | Viewport scale/translate and depth range, plus D3D's pixel-centre convention. |
| `SETRENDERTARGET` | Colour and depth target addresses and formats; render targets get a block-linear shadow of the application's surface. |
| `CLEAR` | Hardware clear, with scissor rectangles for partial clears. |
| `TEXBLT` | The runtime's upload of managed textures: a CPU copy into the surface, then the GPU copy is refreshed. `VOLUMEBLT` is only logged (volume textures are not advertised). |
| `DRAWPRIMITIVE`, `DRAWINDEXEDPRIMITIVE` and the `_IMM` variants | Draws. Indices are always pushed inline; pre-transformed (XYZRHW) vertices use a pass-through vertex shader that maps screen coordinates back to clip space. |
| `SETSTREAMSOURCE`, `SETSTREAMSOURCEUM`, `SETINDICES` | Vertex array and index bindings. Vertex data, from user memory or from the runtime's buffers, is copied into the VRAM vertex ring per call, each draw record reading exactly its own vertices. |
| Shader create, set and constant tokens | Compile and bind; constants go into constant buffers bound once and updated in place. |
| `SETPALETTE`, `UPDATEPALETTE` | Logged; palettized textures are not advertised. |
| `STATESET` | Record token ranges and replay them; `MULTIPLYTRANSFORM` executes at once, as the runtime does. |

**Resources**

- **Textures.** Every texture is the application's pitch-linear surface
  (locks stay cheap) with a block-linear GPU copy refreshed after a lock
  or a TEXBLT. Each texture gets a TIC entry and each sampler state a TSC
  entry in the tables the 3D class reads from memory. Formats: 16- and
  32-bit RGB variants, DXT1 to DXT5, L8, A8L8, A8, V8U8, X8L8V8U8, L6V5U5
  (converted on the CPU: the G92 reads its 5-bit components unsigned),
  cube maps, checked against Mesa's nv50 format tables. Volume and
  palettized textures are not advertised.
- **Multisampling.** 2x, 4x and 8x, forced from the driver tab or asked for
  by DX8 applications, with colour and Z compression: block-linear
  multisampled shadows and a resolve pass on flip or blit; Mesa's nv50
  blitter is the reference. The DX8 multisample types are advertised only
  after the conformance scenes passed (rule 1).
- **Vertex and index buffers.** The DX8 runtime keeps them in system
  memory; each draw copies what it needs into the 16 MB VRAM vertex ring
  and pushes its indices inline. There is no GPU-side index fetch and no
  buffer renaming yet (`docs/open-points.md`).
- **Depth.** Always Z32_FLOAT, with S8 when asked (above); D16 and D24
  locks are served through conversion.

**Caps reported:** D3DCAPS8 (and the DX7 caps) with 8 texture stages,
vertex shader 1.1 with 256 constants and pixel shader 1.4; 4096x4096
textures, anisotropy 16, the multisample types, dither and the legacy
blend caps, each behind its passing test. Every cap waits for a passing
conformance test, so nothing half-finished is advertised to games.

## Shader pipeline

One compiler serves fixed function and shader models 1.1 to 1.4.
Everything becomes a vec4 intermediate form, which is lowered to scalar
operations and emitted as NV50 machine code. The G92 has no fixed-function
hardware, so this compiler sits under every single draw.

**Stages**

1. **Front ends.** A token parser for vs_1_1 and ps_1_1 to ps_1_4, and a
   fixed-function generator that builds the same intermediate form from a
   state key. The parser handles the D3D token format; which versions are
   accepted is gated by the caps.
2. **Intermediate form.** A linear list of vec4 instructions with swizzles,
   write masks and structured control flow. D3D modifiers are made
   explicit here: bias, sign-scale, x2/x4/d2, saturate, negate, complement,
   the ps 1.x range clamp. The two phases of ps_1_4 become one program.
3. **Lowering.** Scalarise. Expand macro instructions (m4x4, m3x3, lit,
   dst, expp, logp, lrp, cnd, cmp, nrm, sincos, pow) and the ps 1.x
   texture-addressing ops (texbem, the texm3x3 family, texreg2ar and
   friends). texkill becomes a discard. Relative addressing uses NV50
   address registers.
4. **Epilogues.** Fog (vertex and table, w-fog), user clip planes, 16-bpp
   dither, colour keying and the point-size clamp are generated into the
   program behind the application's code.
5. **Register allocation.** First-fit linear scan over scalar temporaries,
   with texture result blocks on a multiple of four registers (the G92
   waits for a fetch only through the group of its first destination
   register).
6. **Emission.** Straight-line code in the long 64-bit instruction forms,
   encodings taken from envytools and Mesa's nv50 emitter; every emitted
   program round-trips through envydis in the tests. sm2 and sm3 tokens
   are decoded and refused.
7. **Linkage.** Vertex outputs are matched to pixel inputs through the
   result map and interpolation setup.

**Fixed-function keys**

- **Vertex key:** normals and normalisation, lighting on/off, the type of
  each of up to 8 lights, colour-material sources, specular, local viewer,
  fog mode, texcoord generation and texture-transform mode per stage,
  point size.
- **Pixel key:** colour and alpha operation plus arguments per stage,
  texture type (2D, cube, volume), bump mapping, specular add, table fog
  mode, colour key, dither.
- Alpha test, culling, blending and depth stay in hardware and never enter
  a key.

**Caching.** Compiled programs are keyed by a hash of the key bytes or
shader tokens. They live in a VRAM code heap (160 programs in 512 KB
segments per stage) that the 3D engine addresses by offset; when the
cache is full it is reset as a whole after the channel idles, not evicted
one by one.

**Emulated D3D features**

| Feature | How |
| --- | --- |
| Vertex and table fog | Computed in the generated shaders |
| Palettized textures | Not advertised; `SETPALETTE` and `UPDATEPALETTE` are logged |
| W-buffering | Not reported in caps |
| User clip planes | Clip-distance outputs from the vertex shader |
| D3DCOLOR vertex data | BGRA swizzle in vertex fetch |
| Point sprites and point size | Hardware point sprites plus a point-size output |
| ps 1.x value range | Explicit clamps to the reported range |
| Colour keying in Direct3D | The pixel program discards stage 0's keyed texels |
| 16-bpp dither | A 4x4 ordered dither in the pixel program, written for the ROP's measured rounding |

**Testing hook.** A CPU interpreter for the intermediate form runs every
test shader too, and an ISA simulator with envytools' bit-exact float
models runs the emitted code. Results from the GPU must match the
interpreter (bit for bit for the fixtures), which isolates compiler bugs
from state bugs.

## Driver tab

`tab32/nv50cpl.dll` is a property-sheet extension registered under the
display class's `shellex\PropertySheetHandlers`. Its "GeForce" page sets
scaling and outputs, vsync (application / on / off), the frame limit, the
fan mode and the FSAA level. Settings live in
`HKLM\Software\nvlegacy\nv50`; the VxD reads and writes them
(`SETTINGS_GET/SET`), nv50.drv re-sets the mode through an escape when the
display settings change, and the HAL reads them per process. The fan has
three modes (auto, a fixed floor, VBIOS); no mode may go below the VBIOS's
minimum duty.

## Development environment and testing

Hardware bring-up happens in Linux user space, and Windows 98 testing in a
VM that owns the GTS 250 through GPU passthrough. A hard lock then costs a
VM restart instead of a reboot, and Windows 98 only receives code that
already works on Linux. `docs/environment.md` is the runbook,
`docs/testing.md` the procedures.

| Machine | Role |
| --- | --- |
| Gigabyte Z77M-D3H, i5-3470 | Main rig: Linux host (Ubuntu 26.04 LTS), Win98 in a QEMU VM with the GTS 250 passed through; host display on the integrated graphics; the capture card on the GTS 250's DVI is the card's display |
| Core i3 540 retro PC | Bare-metal Win98 check (its own Win98 SSD; card A since 2026-11-14) |

**Test levels**

| Level | Runs on | What | Pass criterion |
| --- | --- | --- | --- |
| Core | Linux | Fills, blits, memory copies, fence stress, map/unmap, deliberately broken pushbuffers | 1 hour of stress without a hang; traps reset only the channel |
| Compiler | Linux | Every shader 1.x instruction and modifier, plus sampled fixed-function keys | GPU output matches the CPU interpreter |
| 2D | Win98 | Desktop use, mode switches, DirectDraw SDK samples, `gdibench`, `ddtest` | No corruption, no hang, 0 failures |
| Direct3D | Win98 | DX7 and DX8.1 SDK samples, `d3dtest`, `d3d8test` against the RGB device, software T&L or CPU-exact expectations | 0 failures; pictures right on the capture |
| Workloads | Win98 | 3DMark2000, 3DMark2001 SE, the game list | Completes and looks right |

**Golden images.** Reference screenshots from Windows XP with NVIDIA's
driver on the same card were planned; so far pictures are judged against
the software device, the runtime's emulation and photographs or captures
of the real thing, which has been enough.

## Toolchain

The whole build and debug chain is open source. The only proprietary
pieces are Windows 98, the DirectX runtime and the test workloads, none of
which the build depends on. `docs/toolchain.md` holds the evidence.

| Piece | Tool |
| --- | --- |
| 16-bit display driver and VxD | Open Watcom 2, the compiler vmdisp9x uses |
| 32-bit HAL DLL and the tab | MinGW-w64 i686 GCC, the HAL built `-march=pentium4 -msse2 -mfpmath=sse` (measured faster; the VM runs with SSE2), only Win98-era imports (kernel32, user32, gdi32, advapi32, ddraw) |
| Core library and shader compiler | GCC on Linux, same sources as the VxD |
| Resources and INF | Open Watcom wrc or windres; the INF is plain text |
| DDI headers | Written fresh from interface facts, checked mechanically against Wine, ReactOS, vmhal9x and windows-rs (`hal32/ddi/SOURCES.md`) |
| Hardware reference and tools | nouveau, Mesa nv50, envytools (nvbios, nva, envydis, demmt) |
| Kernel debugging | Serial log to a host file, port 0xE9, the VxD's log ring; QEMU's gdbstub instead of WDEB386 |
| OS and runtime | Windows 98 SE, DirectX 9.0c |
| DDK documentation | Win98 DDK, DirectX 9.0 DDK: read, never copied |

## Repository layout

One repository holds everything. The split follows the binaries plus the
two pieces they share: the GPU core (compiled into the VxD and the Linux
tool) and the shader compiler (compiled into the HAL and the Linux test
harness). Each top-level directory builds with exactly one toolchain.
The tree with per-directory responsibilities is in `docs/architecture.md`.

| Directory | Toolchain | Runs on | Depends on |
| --- | --- | --- | --- |
| `core/` | GCC (Linux tool), Open Watcom (VxD) | Linux ring 3, Win98 ring 0 | nothing but `os/` |
| `pushbuf/` | header and small C, both compilers | every client | `core/include` |
| `drv16/` | Open Watcom 16-bit | Win98 GDI | `pushbuf/`, `core/include` |
| `vxd/` | Open Watcom | Win98 ring 0 | `core/` |
| `hal32/` | MinGW i686 | Win98, inside each process | `pushbuf/`, `shader/`, `core/include` |
| `tab32/` | MinGW i686 | Win98, Display Properties | `core/include` |
| `shader/` | GCC (tests), MinGW (HAL) | Linux and Win98 | nothing |
| `tools/linux/` | GCC | Linux host | `core/`, `pushbuf/`, `shader/` |
| `tools/win98/` | MinGW, Open Watcom (the Win16 tools) | Win98 | `core/include` |

**Conventions**

- `core/` and `shader/` are written in the C99 subset that Open Watcom 2
  and GCC both accept: no variable-length arrays, no compound literals, no
  `_Static_assert`, no non-constant initialisers for local structs and
  arrays (designated initialisers and `//` comments are fine in Open Watcom
  2), fixed-width types from a local `types.h`. If a file cannot be built
  by both, it does not belong in these directories.
- `core/include/nv50core/api.h` is the ABI (rule 3).
- Generated files (`hw/*.h`, `gr_ctxprog.c`) are committed along with the
  script and input snapshot that produced them (rule 4).
- Every directory with code has a `tests/` or a test target; `make test`
  runs the Linux-side tests, `make win98` produces `install/out/` ready
  for the deploy script.
- `CLAUDE.md` stays short: the build and test commands, the phase in
  progress, the rules, and pointers into `docs/`.

## Phased plan

Eight phases, each gated by a test it must pass; phases 0 to 6 are passed,
phase 7 is dropped, phase 8 follows stabilisation. The table with the
dates and the evidence is `docs/roadmap.md`; the gate log is
`docs/hw/STATUS.md`.

| Phase | Work | Exit criterion |
| --- | --- | --- |
| 0 | Setup and reconnaissance: passthrough rig, serial log, nouveau dumps | VBE modes and register dumps captured |
| 1 | GPU core in Linux user space via VFIO: page tables, channels, PGRAPH init, fences | 2D blits verified, 1 h stress clean |
| 2 | Win98 desktop on the core: VxD + nv50.drv with GPU fills and blits | Stable accelerated desktop, all modes |
| 3 | DirectDraw HAL: blits, colour keys, flips, 8-bit palettes | SDK samples and a DirectDraw game run |
| 4 | Shader compiler, sm1 level, on Linux (parallel with 2 and 3) | All tests match the CPU interpreter |
| 5 | Direct3D: the DP2 DDI, fixed function | DX7 SDK samples, 3DMark2000 |
| 6 | Shader model 1: the DX8.1 era | 3DMark2001 SE, most of the game list |
| 7 | Full DirectX 9: sm 2.0 and 3.0, MRT, queries, instancing | dropped 2026-11-07 |
| 8 | OpenGL ICD (native GL 1.1 subset for Quake 2, Quake III, RTCW) on the same core | after stabilisation |

Native modesetting was a third track on Linux that started after phase 1
and landed when stable; the driver tab followed it; stabilisation and
compatibility is the current track.

## Implementation directions

Concrete guidance collected from the review passes, each item small on
its own and expensive to discover the hard way. All of them hold.

**GPU core**

1. Diff first, write second. The full MMIO state of the card under nouveau
   (after modeset, after a 3D test) is in `ref/dumps/`; every bring-up step
   compares against it.
2. nouveau's generated NV92 context program is used verbatim and its
   `gr/nv50.c` init sequence in order.
3. Every VRAM address the VBIOS may use stays untouched (first 256 KB, last
   1 MB); after each INT 10h mode set the BAR page tables and the `0x1700`
   window are verified or restored.
4. Channel control areas are 8 KB per channel in BAR0 (`0xc00000 + chid *
   0x2000`); each client gets only its own page.
5. Fence timeouts are hang detection: on timeout, PGRAPH trap and PFIFO
   status go to the log before any reset. A silent hang on Win98 is a
   reboot.
6. Legacy INTx only. Under VFIO INTx is masked until the handler clears the
   source, so the handler acks `PMC_INTR` sources completely.

**2D and DirectDraw**

7. The INF lists a superset of modes; the driver's mode validation rejects
   what the display does not support.
8. Colour-keyed blits on the 2D engine; emulation only where the hardware
   keying semantics differ from DirectDraw's.
9. The Disable/Enable path (DOS boxes, shutdown, mode changes) is a full
   re-init: drain channels, release the display, call the BIOS, then
   re-establish the mappings and re-verify the fence page.

**Direct3D**

10. Record the DP2 token stream of a failing game; the HAL's token log and
    PsDebug are the fastest debugging loop.
11. Caps are a contract (rule 1).
12. D3D's pixel-centre and fill conventions (half-pixel offset, top-left
    rule, flat-shading provoking vertex) are matched exactly before any game
    testing; most "texture seam" and "blurry UI" bugs come from this.
13. The software device decides arithmetic, not speed; photographs and
    captures of the real thing decide what "correct" looks like.

**Shader compiler**

14. The CPU interpreter came before the NV50 backend; every test case runs
    on both and the diff is the test oracle.
15. ps 1.x semantics are the risky part: fixed-point ranges, `_bx2` and
    friends, texture-addressing ops that read earlier results. Wine's d3d8
    shader tests were ported early.
16. `envydis` on every emitted program during tests catches encoding errors
    that happen to run.

**Windows 98 binaries**

17. The 32-bit HAL's imports are audited with `objdump -p` against Win98's
    export lists of kernel32, user32, gdi32, advapi32, msvcrt and ddraw;
    static libgcc, no C++ exceptions, no TLS callbacks; msvcrt is not
    imported by the shared-arena HAL (its imports hung Windows when a
    second Direct3D process started). Guest-side test tools stay at
    `-march=i686 -mno-sse`; the HAL uses SSE2.
18. The VxD's serial logging writes COM1's ports directly, so COM1 is
    disabled in Device Manager inside the VM to keep VCOMM off the port.
19. The 16-bit driver and VxD build with Open Watcom; vmdisp9x builds
    unchanged as the toolchain check.

## Risks

The biggest technical risk was taking over GPU memory mapping from the
VESA BIOS without losing the picture; it is behind us. The biggest
practical risk is scope, so every phase leaves something usable behind.

| Risk | Effect | Mitigation, and what happened |
| --- | --- | --- |
| BAR1 takeover breaks the BIOS-set scanout, or later INT 10h mode changes | Black screen, mode switches fail | Framebuffer remapped at identical offsets; VBIOS VRAM untouched; native modesetting is the lasting fix. Worked from the first run. |
| PGRAPH init or context errors on NV92 | 3D hangs | nouveau's generated context program unchanged; register dumps diffed against nouveau. No context error on the card. |
| A GPU hang locks Windows 98 completely | Slow debugging | Linux bring-up first, Win98 testing in the passthrough VM, trap handler, watchdog in fence waits. |
| Shared-arena and RAM limits of Win98 | Allocation failures | BAR1 window mapped once; arena budgeted; VM at 512 MB RAM; VRAM capped at 256 MB for Windows. |
| Old games lock surfaces every frame | Slow on block-linear memory | Pitch-linear dynamic surfaces; linear shadows; the Z-lock conversion on the GPU (Motorhead). |
| DDI behaviour only loosely documented | Game-specific bugs | The HAL's token log; findings in `docs/ddi/runtime.md`. |
| Card stays at its boot clocks and fan curve | Heat or lower speed | Fan control from the VBIOS's linear mode (41-48 C under 3DMark2000); clocks stay at boot by decision. |
| One-person scope | Project stalls | Each phase ships on its own. |
| VGA mode switches for full-screen DOS boxes and shutdown | Hangs or garbage after returning from a DOS session | The Disable/Enable path drains all channels, releases the display and re-inits; the windowed DOS box after full screen still shows stale text (mini-VDD, open). |
| PGRAPH context switching between the GDI channel and D3D channels | Corruption once a game runs beside the desktop | Multi-channel stress in phase 1; no corruption seen. |
| Fixed-function shader keys explode combinatorially | Cache thrash and stutter in state-heavy games | Bounded cache; the program cache and token arena under shader-heavy games are still to measure. |
| DX8 DDI structures missing from open-source headers | Build depends on the Microsoft DDK | Headers written fresh from interface facts and checked against Wine, ReactOS, vmhal9x and windows-rs. |
| A fault inside a HAL callback hangs Windows | Debugging a crash costs a VM restart | Every HAL entry point runs inside a structured-exception frame (stabilisation item 12, 2026-11-14, `docs/plans/seh-plan.md`): a fault is logged and answered with an error, the lock given back. Not covered: a fault in ring 0, a hang without a fault. |

## References

- [nouveau kernel driver](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau): `nvkm/engine/fifo`, `nvkm/engine/gr` (nv50.c, ctxnv50.c), `nvkm/subdev/mmu`, `nvkm/subdev/bar`, `nvkm/engine/disp`, `nvkm/subdev/therm`
- [Mesa nouveau Gallium drivers](https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers/nouveau): `nv50/` for state, formats and 2D; `codegen/` for the NV50 instruction emitter
- [envytools](https://github.com/envytools/envytools) and its [documentation](https://envytools.readthedocs.io): register database, mmiotrace decoding, Tesla ISA notes, G80 surface formats
- [vmdisp9x](https://github.com/JHRobotics/vmdisp9x), [vmhal9x](https://github.com/JHRobotics/vmhal9x), [SoftGPU](https://github.com/JHRobotics/softgpu): Win9x driver skeleton, DirectDraw HAL structure
- [Michal Necasek's Win9x minidriver notes](http://www.os2museum.com/wp/windows-9x-video-minidriver-hd/): origin of the boxv9x driver
- Windows 98 DDK and DirectX 9.0 DDK: DDI documentation (offline, read only)

## Where this document lives

This file is the source of truth. It began as an export of a Claude Docs
document ("NV50 Win98 Native Driver: Design", with an "Environment setup"
tab); the two drifted apart as decisions were taken in sessions on the
card and recorded in the repository first. Since 2026-11-13 the direction
is reversed: changes are made here, in commits reviewed like code, and the
live document is a snapshot of this file refreshed at milestones (its
"Environment setup" tab is superseded by `docs/environment.md`). The owner
may retire the live copy altogether; nothing in the repository depends on
it. Reasons: a public repository needs one authoritative design document
next to the code; dated amendments in a living document cannot be
reviewed against the code; and the repository already holds the evidence
every design statement rests on.
