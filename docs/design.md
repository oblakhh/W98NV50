# W98NV50: design

Here you find what W98NV50, a native Windows 98 SE driver for the
GeForce GTS 250, is meant to be, how its parts fit together and why they
are built that way. It goes from the goals and the big picture (a ring-0
core that owns the card, a display driver, the DirectX and OpenGL
drivers on top) down to the phases, the implementation directions and
the risks. How each part is built in detail is in
[architecture.md](architecture.md) and in each code folder's
`design.md`. Where the project goes next is [roadmap.md](roadmap.md),
and how the design got here, with the decisions' dates and the
overturned ideas, is [history.md](history.md). If you only want to use
the driver, the root README is the better start. The terms are
explained in the [glossary](README.md#glossary).

Code comments cite this file by its headings, its bold titles and the
numbers of the implementation directions, so those stay, and new
sections go at the end. When this document and the code disagree, it
is decided case by case: a stale sentence here is fixed, a bug in the
code is fixed, and something undocumented that works is examined and
then written down as a finding (`docs/README.md` "When a document and
the code disagree").

## Goals and scope

W98NV50 is a native Windows 98 SE display driver for the GeForce GTS
250. It implements the Windows 9x DirectX driver interface up to the
DirectX 8.1 feature level, so DirectDraw and every Direct3D version from
3 through 8.1 run directly on the hardware, with no OpenGL or Wine
translation layer in between, and it adds an OpenGL ICD for the OpenGL
games of the era. Most Windows 98 games stop at DirectX 8.1, and so does
the driver. DirectX 9 applications that need no more are expected to run
through the 9.0c runtime on the DX8-level device (untested).

| Item | Detail |
| --- | --- |
| GPU | GeForce GTS 250 1 GB: G92b, chipset NV92, Tesla generation (NV50 family), PCIe |
| Test machines | A Linux host with the card passed through to a Windows 98 VM for development, and a bare-metal Windows 98 PC. The reference setup is `docs/reference-setup.md`, how to build one `docs/environment.md` |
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
   streams, point sprites: the DX8 and DX8.1 era, where
   most Windows 98 games live.
5. **Native display.** Modesetting through the display engine, with
   flat-panel scaling, clone mode, gamma ramps and a hardware cursor, and a
   driver tab in Display Properties (vsync, frame limit, anisotropy, FSAA,
   scaling, fan).
6. **Proof:** 3DMark2000 and 3DMark2001 SE complete, plus a target game
   list (`tests/games.md`, `docs/compat.md`).
7. **OpenGL.** An OpenGL ICD (`nv50gl.dll`, loaded by Windows 98's own
   OPENGL32.DLL) on the same core: a native fixed-function OpenGL,
   first the GL 1.1 subset that Quake 2, Quake III Arena, Return to
   Castle Wolfenstein and the later target games call, then all of
   OpenGL 1.1 to 1.4 with the exceptions `gl/design.md` section 12
   lists. It shares the HAL's pushbuffer, 3D state and fixed-function
   program generators by source and is not Mesa (the reasons are in
   `gl/design.md` and `docs/history.md`). The ICD's shell sits behind a
   narrow interface, so another GL implementation could still replace the
   GL part.
8. **DOS programs.** Full-screen DOS boxes, including VBE games, work on
   both screens and come back to the desktop. The display start and the
   retrace signal behave as DOS games expect, and the VBE linear
   framebuffer is write-combined.

**Non-goals:** shader model 2.0 and above with the rest of the DirectX 9
driver interface (real DirectX 9 gaming is a Windows XP affair, and no
game needs DX9 that does not also run on XP), reclocking (the card stays
at its VBIOS boot clocks), multi-monitor beyond clone mode, TV-out, video
decode and power management. Chip-specific code stays isolated so other
G8x/G9x cards could follow (`docs/roadmap.md`, the GeForce 8800 GT).

## Architecture

The driver is four binaries in the places Windows 98 expects them, plus a
small property-sheet DLL: a 16-bit display driver for GDI (`nv50.drv`), a
32-bit HAL DLL for DirectDraw and Direct3D (`nv50hal.dll`), an OpenGL ICD
(`nv50gl.dll`), one ring-0 VxD that owns the GPU (`nv50core.vxd`), and the
"GeForce" page in Display Properties (`nv50cpl.dll`).

Applications reach the hardware through GDI (nv50.drv), the DirectX
runtime (nv50hal.dll) or OPENGL32.DLL (nv50gl.dll). All of them get memory
and channels from the core through a small ioctl API, but then write
pushbuffers and start the GPU themselves, so a frame needs no ioctl. The
VxD is also the display's mini-VDD, which is how it sees full-screen DOS
boxes. The graphics driver contains no networking or remote-control code.
The remote-control test tool and its input-injection VxD are RCAGENT, a
separate repository (`docs/environment.md` 5.17).

## Shared GPU core (nv50core.vxd)

One ring-0 VxD owns the hardware: memory, channels, fences, interrupts,
the display engine, the fan, the settings and the log. Every other
component is a client through the ioctl API, so another driver can reuse
it unchanged. The same C sources build as a Linux user-space tool
(`nv50tool`) over VFIO, which is how the hardware was brought up and how
card-level tests run.

**Hardware bring-up, following nouveau** (`core/bar.c` `nv50_core_init`,
the measured facts are in `docs/hw/bringup.md`):

1. **Map the BARs.** BAR0 is MMIO (16 MB), BAR1 the CPU window into VRAM
   (256 MB), BAR3 the instance-memory window (32 MB). Not all 1 GB of VRAM
   is CPU-visible at once.
2. **GPU virtual memory.** One NV50 page directory with 4 KB and 64 KB
   pages. The page table entry carries the memory type, which decides
   pitch-linear versus block-linear (tiled) layout, and the compression
   tags for multisampled surfaces. One VM is shared by every channel and
   every client: Windows 98 has no per-process isolation of video memory
   to preserve (every process sees the shared arena anyway), and one VM
   keeps a buffer object's GPU address the same for all of them.
3. **Take over BAR1 without losing the framebuffer.** On NV50 the CPU
   windows BAR1 and BAR3 go through their own GPU page tables once the
   driver programs them. Scanout is unaffected, but the CPU's and the
   VBIOS's view of the framebuffer through BAR1 changes, so the driver
   identity-maps the framebuffer at the same BAR1 offset and keeps the
   VRAM the VBIOS uses out of every allocation: the first 256 KB and the
   last 1 MB (rule 6, nouveau's `rsvd_head` and `rsvd_tail`). Instance
   memory and the heap stay out of both. The display engine's own
   buffers (LUT, cursor, notifier, pushbuffer) come from the heap too.
4. **PFIFO.** Channels in indirect-buffer (IB) mode, the scheme G84 and
   later use: a pushbuffer ring and an IB ring per channel, a RAMHT, and
   `DMA_IN_MEMORY` objects covering the GPU virtual address space for the
   2D, 3D and M2MF classes.
5. **PGRAPH.** Initialised with the context program nouveau generates for
   NV92 (`core/gr_ctxprog.c`, committed with its generator), then the
   engine classes NV50_2D, NV84_3D and M2MF are bound.
6. **Fences.** Every kick ends with a reference-count write (`REF_CNT`,
   read back from the channel's control page). The 3D engine's QUERY_GET
   semaphore into a fence page is the second form, used by `nv50tool`
   and the tests. Clients poll. `FENCE_WAIT` spins in short steps and
   does not sleep. Every wait has a timeout that dumps PGRAPH and PFIFO
   state first (rule 7).
7. **Interrupts and traps.** The PCI IRQ through VPICD, legacy INTx only
   (Win98 has no MSI). PGRAPH and PFIFO traps are logged with the faulting
   method and channel. The trapped channel is marked errored and its
   clients switch acceleration off, rather than the machine hanging.

**Memory placement**

- **What Windows 98 sees of VRAM:** at most 256 MB. Win98 has known
  trouble with large video memory (address-space exhaustion, software that
  misreads large sizes), and 256 MB is plenty there. The cap is the video
  memory reported to DirectDraw and Direct3D (`drv16/dd.c`). The GPU
  itself uses all of its VRAM through its own page tables (render targets,
  texture copies, the HAL's shadows and the core's heaps), so the chip is
  not slowed by it. The HAL keeps two budgets: what the application asked
  for against the Windows-facing total, and the GPU-only copies against
  the rest of the heap (about 700 MB on the 1 GB card).
- **The VRAM heap is untyped:** a first-fit allocator with free-list
  coalescing, no bank-swizzled kinds. Every Z buffer is therefore
  Z32_FLOAT (with an 8-bit stencil when asked), also for D16 and D24:
  more depth precision than asked and less flicker in old games, and the
  4x/8x Z compression works on that format.
- Pushbuffers, surfaces and the HAL's 16 MB vertex ring live in VRAM.
  Vertex and index data arrive from the runtime's system memory and are
  copied into the ring per DP2 call. Pinned, physically contiguous
  system memory (entered into the GPU page table) is used only where the
  CPU needs what the GPU wrote in system memory: the 16-bit Z lock's
  twin and the OpenGL ICD's read-back buffer (`core/design.md` section
  3).
- Ring-3 access needs no special mapping on Win9x: pages the VxD maps with
  `_MapPhysToLinear` or allocates with `_PageAllocate` live in the system
  arena, readable and writable from ring 3 in every process. The core
  hands the linear address to the client. BAR1 is write-combining for the
  CPU (MTRR.VXD where it works, otherwise PAT).
- **Ownership.** A client marks its buffers as a process's (`BO_OWN`).
  The OpenGL ICD, which runs in the game's own process, also marks its
  channel (`CHAN_OWN`). The GDI and DirectDraw channels belong to no
  process.
  The VxD hooks process termination and frees what a crashed game left
  behind, the channel first and only once the GPU is idle on it, the
  buffers once the display has stopped showing them.

**Submission path.** Ring-3 clients write methods straight into their
mapped pushbuffer and kick the channel by writing the IB put pointer in
the mapped channel control area (8 KB per channel in BAR0, each client
gets only its own page). No ioctl per frame. `SUBMIT` exists as a debug path that
validates a stream first. No client uses it.

**Core API (DeviceIoControl, `core/include/nv50core/api.h`, API version
9).** The ABI carries a version number that `GET_INFO` returns. Every
client checks it before any other call, and incompatible changes bump it
(rule 3). `docs/architecture.md` section 3 lists every call. The groups
are:

| Group | Calls | Notes |
| --- | --- | --- |
| Information | `GET_INFO` | chipset, VRAM, BAR sizes, VA layout, display ports, API version. First call of every client |
| Buffer objects | `BO_ALLOC`, `BO_FREE`, `BO_OWN`, `BO_STATS` | VRAM or pinned system memory, pitch or block-linear, CPU-mapped on request. Freed only after a fence passes. Owned by a process |
| Channels | `CHAN_CREATE`, `CHAN_DESTROY`, `CHAN_OWN`, `FENCE_WAIT`, `SUBMIT` | one channel for GDI, one DirectDraw channel shared by every process, on which Direct3D runs too, one OpenGL channel per process. `SUBMIT` validates and kicks a stream from the VxD side |
| Display | `MODE_LIST`, `MODE_SET`, `MODE_RELEASE`, `SCANOUT_BASE`, `SCANOUT_STATUS`, `PALETTE_SET`, `CURSOR_SET`, `CURSOR_MOVE`, `DISP_PORTS`, `DISP_IDENTIFY`, `DISP_RESCAN`, `GAMMA_SET/GET/LUT`, `SCREEN_GET/SET` | `MODE_LIST` and `MODE_SET` are native modesetting only (the VBE path is set by nv50.drv through DPMI). `MODE_RELEASE` parks the display for the VBIOS (DOS boxes). `SCREEN_GET/SET` tell the OpenGL swap whether the desktop is Windows' |
| Settings and sensors | `SETTINGS_GET/SET`, `THERM_GET/SET`, `CLOCKS_GET` | the driver tab's settings (registry-backed), the fan, the clocks (read only) |
| Log | `LOG_WRITE`, `LOG_READ` | the VxD's log ring, the log on a real PC |
| Debug | `REG_PEEK`, `REG_POKE` | `REG_PEEK` is served read-only in every build. `REG_POKE` is defined but not served by the VxD |

**Portability rule.** All core code is plain C behind a small OS layer:
map a physical range, allocate pinned pages, hook an IRQ, sleep, log. The
same sources build as the Win98 VxD, as the Linux tool, and against a
device model (`tools/simgpu`) for hardware-free tests.

## 2D: display driver and DirectDraw HAL

Two parts draw in 2D: the 16-bit display driver, which GDI calls for
the desktop, and the DirectDraw HAL. Both write their own pushbuffers.
The display itself is set natively through the display engine, with the
VBIOS's VBE modes as the fallback.

**Display driver (nv50.drv, 16-bit).** Forked from vmdisp9x (itself based
on Michal Necasek's boxv9x) and built on the Win9x DIB engine (DIBENG),
which draws everything in software by default. The driver accelerates
fills, blits with any ROP3 and brush, screen-to-screen copies and
SaveScreenBitmap through its own GDI channel, writing the pushbuffer
through 16-bit selectors over the mapped regions with 32-bit inline
assembly rather than calling the VxD per operation. Before DIBENG touches
the framebuffer in software, the driver waits for outstanding GPU work. A
flag tracks whether any is pending, so idle desktops pay nothing.

Modes come from the display engine (native path) with the VBE BIOS as the
fallback (`NativeDisplay` in SYSTEM.INI): VBE functions 4F00/4F01 list the
modes, an INT 10h call through DPMI sets them at the BIOS default
refresh, the way VBEMP does. The native path owns the refresh choice, the
LUT (gamma ramps at every depth), the hardware cursor and the scaling
policy. The VBE path has none of these and lets the VBIOS stretch.
Full-screen DOS boxes and shutdown release the display to the VBIOS
(`MODE_RELEASE`) and re-initialise it on return.

**Native modesetting** is a port of nouveau's NV50 display code
(`engine/disp`, the EVO channels) in `core/disp/`, developed on Linux
through VFIO and folded into the VxD. The VBIOS's own init scripts are
run through an interpreter in `core/bios/` so a card can be brought to a
known display state without a POST. `core/disp/design.md` is the detailed
account.

**Display policy** (`docs/display-policy.md`): ports and screens, the
primary's limits, a second screen on head 1 for clone mode, per-port
scaling on digital screens (centre, the default, full, aspect), the refresh default for analog screens.

**Screens plugged in while Windows runs** are found by a rescan, not by
an interrupt: `DISP_RESCAN` looks again at every port but the primary's
(EDID over DDC, the DAC load test on a free DAC) and touches no head.
The next mode set applies what it found. The driver tab rescans when its
page is shown and every 4 s while it is, nv50.drv on the settings
escape, and nv50.drv sets the mode again when the screens changed. A
screen found with an EDID is gone once its DDC lines answer nothing in
two rescans in a row. The rescan leaves the primary's port out, so
pulling the primary's screen changes nothing.

**DirectDraw HAL (nv50hal.dll, 32-bit, ring 3).** Structured like vmhal9x.
The 16-bit driver hands DirectDraw the HAL's entry points. The 32-bit DLL
is loaded into every process that uses DirectDraw and talks to the core
through its own channel.

| Callback | Implementation |
| --- | --- |
| `CreateSurface` / `DestroySurface` | Driver-allocated through `BO_ALLOC`. Every application surface is pitch-linear (that is what Lock hands out). Render targets and depth buffers get a block-linear shadow the GPU draws into, textures a block-linear GPU copy. |
| `Blt` | NV50_2D copies, fills, source colour keys and filtered stretches. ROPs other than SRCCOPY, destination keys, mirroring stay with DirectDraw's emulation. |
| `Flip` | Native path: a new scanout base through the display engine. VBE path: the VGA CRTC start address. Three vsync modes from the tab (application / on / off), a frame limit in frames per second (`fps_max`), and a pacing rule that keeps the CPU at most two frames ahead (`FLIP_LEAD`). |
| `Lock` | A direct pointer after a wait for the GPU (`DDLOCK_DONOTWAIT` is not honoured, there is no Unlock callback). A render target's shadow is resolved into the linear surface on Lock, and the next draw re-reads it. A 16-bit Z buffer's lock converts the Z32 depth to R16 on the GPU into a system-memory twin and writes changes back. |
| `GetBltStatus` / `GetFlipStatus` | A fence check that does not block. |
| `WaitForVerticalBlank` / `GetScanLine` | The head's line counter (`SCANOUT_STATUS`). |
| Palettes (8-bit modes) | nv50.drv loads the DAC through the VxD (`PALETTE_SET`). The HAL has no palette callbacks. 2D blits work in 8 bpp. Direct3D is not offered in 8-bit modes. |
| `UpdateOverlay` | Not offered (whether the NV50 overlay scales YUV the way DirectDraw expects is in `docs/open-points.md`). |
| Gamma | `SetDeviceGammaRamp`, `IDirectDrawGammaControl` and D3D8 `SetGammaRamp` all end in nv50.drv's `DDIGammaRamp`, which hands the ramp to the head's LUT. |

The HAL also answers `GetDriverInfo`, which is where Direct3D plugs in.

## Direct3D HAL

Direct3D lives in the same DLL and translates the DrawPrimitives2 (DP2)
token stream into NV84_3D methods. Tokens only update a shadow copy of the
state. Real hardware state is emitted lazily, per dirty group, when a
draw arrives. `hal32/design.md` is the detailed account.

**DDI surface exposed.** The DX7 level (context create and destroy,
`DrawPrimitives2`, `ValidateTextureStageState`, `Clear2`, the extended
caps and the texture format list), the DX8 additions through
`GetDriverInfo2` (`D3DCAPS8`, the DX8 format list with the multisample
types, the DP2 tokens for streams, index buffers, shaders and state blocks), and the DX5/DX6 render states of the older interfaces,
mapped onto stage 0. One HAL serves all runtimes: the DirectX 9.0c runtime
on Windows 9x drives ddraw, d3d8 and d3d9 interfaces through this same
driver, with older interfaces mapped onto the newer tokens by the runtime.
DX9 applications get the DX8-level caps (untested: `docs/ddi/runtime.md`
section 8). Legacy support reaches down to
DirectX 5 without costing the newer paths: the DX5/DX6 states, colour
keying, 16-bpp dither and L6V5U5 run only when an application asks for
them.

**Per-context state.** Render states, eight texture stages, transforms,
lights, material, viewport, clip planes, streams, indices, shader handles
and constants. Each group has a dirty bit.

**Draw path**

1. If fixed function is active, compute the vertex and pixel shader keys
   from the current state.
2. Look the shaders up in the cache. Compile on a miss.
3. Emit dirty state groups, then vertex array bindings.
4. Emit the draw: indices pushed inline, each DP2 draw record reading
   exactly its own vertices.

**Token mapping (main cases)**

| DP2 token | Hardware action |
| --- | --- |
| `RENDERSTATE` | Depth, stencil, blend, alpha test, cull, fill mode and colour mask map to NV84_3D state directly. ZBIAS is a polygon offset in measured units. MULTISAMPLEMASK is `MSAA_MASK`. Fog, lighting, specular, colour keying and dither go into the shader key. Flat shading sets the provoking vertex to first, as D3D expects. |
| `TEXTURESTAGESTATE` | Filtering, addressing, border, LOD bias and anisotropy build a sampler (TSC) entry. Colour/alpha ops and texcoord routing go into the shader keys. |
| `SETTRANSFORM`, `SETLIGHT`, `SETMATERIAL` | Written into the fixed-function constant buffer. |
| `VIEWPORTINFO`, `ZRANGE` | Viewport scale/translate and depth range, plus D3D's pixel-centre convention. |
| `SETRENDERTARGET` | Colour and depth target addresses and formats. Render targets get a block-linear shadow of the application's surface. |
| `CLEAR` | Hardware clear, with scissor rectangles for partial clears. |
| `TEXBLT` | The runtime's upload of managed textures: a CPU copy into the surface, then the GPU copy is refreshed. `VOLUMEBLT` is only logged (volume textures are not advertised). |
| `DRAWPRIMITIVE`, `DRAWINDEXEDPRIMITIVE` and the `_IMM` variants | Draws. Indices are pushed inline (no GPU-side index fetch). Pre-transformed (XYZRHW) vertices use a pass-through vertex shader that maps screen coordinates back to clip space. |
| `SETSTREAMSOURCE`, `SETSTREAMSOURCEUM`, `SETINDICES` | Vertex array and index bindings. Vertex data, from user memory or from the runtime's buffers, is copied into the VRAM vertex ring per call, each draw record reading exactly its own vertices. |
| Shader create, set and constant tokens | Compile and bind. Constants go into constant buffers bound once and updated in place. |
| `SETPALETTE`, `UPDATEPALETTE` | Logged. Palettized textures are not advertised. |
| `STATESET` | Record token ranges and replay them. `MULTIPLYTRANSFORM` executes at once, as the runtime does. |

**Resources**

- **Textures.** Every texture is the application's pitch-linear surface
  (locks stay cheap) with a block-linear GPU copy refreshed after a lock
  or a TEXBLT. Each texture gets a TIC entry and each sampler state a TSC
  entry in the tables the 3D class reads from memory. Formats: 16- and
  32-bit RGB variants, DXT1 to DXT5, the bump formats V8U8, X8L8V8U8,
  Q8W8V8U8, V16U16 and L6V5U5 (converted on the CPU: the G92 reads its
  5-bit components unsigned), cube maps, checked against Mesa's nv50
  format tables (`hal32/design.md` section 18 has the list). Volume and
  palettized textures are not advertised.
- **Multisampling.** 2x, 4x and 8x, forced from the driver tab or asked for
  by DX8 applications, with colour and Z compression: block-linear
  multisampled shadows and a resolve pass on flip or blit. Mesa's nv50
  blitter is the reference. The DX8 multisample types are advertised only
  after the conformance scenes passed (rule 1).
- **Vertex and index buffers.** The DX8 runtime keeps them in system
  memory. Each draw copies what it needs into the 16 MB VRAM vertex ring
  and pushes its indices inline. There is no GPU-side index fetch and no
  buffer renaming.
- **Depth.** Every Z buffer is Z32_FLOAT, with S8 when asked (above).
  D16 and D24 locks are served through conversion.

**Caps reported:** D3DCAPS8 (and the DX7 caps) with 8 texture stages,
vertex shader 1.1 with 256 constants and pixel shader 1.4. 4096x4096
textures, anisotropy 16, the multisample types, dither and the legacy
blend caps, each behind its passing test. Every cap waits for a passing
conformance test, so nothing half-finished is advertised to games.

## Shader pipeline

One compiler serves fixed function and shader models 1.1 to 1.4, for
Direct3D and, through the same fixed-function generators, for OpenGL.
Everything becomes a vec4 intermediate form, which is lowered to scalar
operations and emitted as NV50 machine code. The G92 has no
fixed-function hardware, so this compiler sits under every single draw.
`shader/ir/design.md`, `shader/frontend/design.md` and
`shader/backend/nv50/design.md` are the detailed accounts.

**Stages**

1. **Front ends.** A token parser for vs_1_1 and ps_1_1 to ps_1_4, and a
   fixed-function generator that builds the same intermediate form from a
   state key. The parser handles the D3D token format. Which versions are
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
   encodings taken from envytools and Mesa's nv50 emitter. Every emitted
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
  mode, colour key, dither, flat colour inputs.
- Alpha test, culling, blending and depth stay in hardware and stay out
  of the keys.

**Caching.** Compiled programs are keyed by a hash of the key bytes or
shader tokens. They live in a VRAM code heap (160 programs in 512 KB
segments per stage) that the 3D engine addresses by offset. When the
cache is full it is reset as a whole after the channel idles, not evicted
one by one.

**Emulated D3D features**

| Feature | How |
| --- | --- |
| Vertex and table fog | Computed in the generated shaders |
| Palettized textures | Not advertised. `SETPALETTE` and `UPDATEPALETTE` are logged |
| W-buffering | Not reported in caps |
| User clip planes | Clip-distance outputs from the vertex shader |
| D3DCOLOR vertex data | BGRA swizzle in vertex fetch |
| Point sprites and point size | Hardware point sprites plus a point-size output |
| ps 1.x value range | Explicit clamps to the reported range |
| Colour keying in Direct3D | The pixel program discards stage 0's keyed texels |
| 16-bpp dither | A 4x4 ordered dither in the pixel program, written for the ROP's measured rounding |

**Testing hook.** A CPU interpreter for the intermediate form runs every
test shader too, and an ISA simulator with envytools' bit-exact float
models runs the emitted code. A test fails when the GPU's results
differ from the interpreter's (in any bit, for the fixtures), which
isolates compiler bugs from state bugs.

## OpenGL ICD

`nv50gl.dll` is an installable client driver that Windows 98's own
OPENGL32.DLL loads into a game's process: nv50.drv answers the
`OPENGL_GETINFO` escape with `NV50GL`, and the INF's `OpenGLDrivers` value
names the DLL. Without either, the system's software renderer serves as
before. `gl/design.md` is the detailed account. `docs/ddi/runtime.md`
records what OPENGL32.DLL really does.

- **A native GL, not Mesa.** The design starts from the subset the
  target games call, read from their published sources and binaries:
  fixed-function GL 1.1 with vertex arrays, two texture units, fog,
  lighting, texture coordinate generation, cube maps and the combine
  environments. The ICD implements OpenGL 1.4.0 on that base
  (`gl/README.md` "What it implements"). What is not implemented is a
  logged stub, not a silent no-op.
- **Two halves behind a narrow interface.** `gl/` is the GL
  implementation (portable C, GCC for the tests and the card runner,
  MinGW for the DLL). `gl32/` is the Windows shell (the `Drv*` exports,
  pixel formats, the swap). `gl/gl_drv.h` is everything the shell asks of
  gl/, `gl/gl_os.h` everything gl/ asks of its host.
- **Its own channel per process** (owned with `CHAN_OWN`, reclaimed with
  the process), its own pushbuffer and PGRAPH context. Nothing is shared
  with nv50hal.dll at run time. Source is shared at build time: the
  pushbuffer writer and the 3D and texture sequences (`pushbuf/g3d`,
  `pushbuf/g3d_tex`) and the shader compiler's fixed-function generators,
  so every GL draw runs a generated program pair like a Direct3D
  fixed-function draw.
- **Pixel formats and the swap.** Three plain pixel formats on a 16- or
  32-bpp desktop (depth 24 with stencil 8, depth 24, depth 16) and their
  twins with 2, 4 and 8 samples. The swap is always a copy by the 2D
  engine on the GL channel into the window's visible region, under the
  same rule as Direct3D's flips (the tab's vsync and frame limit,
  and `WGL_EXT_swap_control`). While the display is not Windows' (a
  full-screen DOS box) or has another depth, frames are dropped. The
  tab's forced FSAA (2x, 4x, 8x) and anisotropy reach OpenGL too, with
  Direct3D's sample positions and resolve.
- **Caps follow passing tests** (rule 1): every extension, pixel format
  and `GL_MAX_*` value in `gl/caps.c` names the `gl-gpu` scene and the
  `gltest` case that allow it. The extensions and limits reported are
  listed in `gl/README.md` "What it implements".

## Driver tab

`tab32/nv50cpl.dll` is a property-sheet extension registered under the
display class's `shellex\PropertySheetHandlers`. Its "GeForce" page sets
the primary screen and the second screen, scaling per port, vsync
(application / on / off), the frame limit, anisotropic filtering, the
FSAA level and the fan mode. Settings live in
`HKLM\Software\W98NV50\nv50`. The VxD reads and writes them
(`SETTINGS_GET/SET`), nv50.drv re-sets the mode through an escape when
the display settings change, and the HAL and the ICD read them per
process. The fan has three modes (auto, a fixed floor, do not control),
and none goes below the VBIOS's minimum duty. The card stays at its
VBIOS boot clocks: the driver reads the clocks and does not reprogram
them.

## Stabilisation: locks, faults and recovery

Windows 98 has no protection between a display driver's parts and the
rest of the system, so the driver protects itself.

- **The HAL lock.** Every HAL callback runs between `hal_enter` and
  `hal_leave`, which take one recursive lock in the HAL's shared data,
  across processes. A waiter logs a loud line after 3 s and every 3 s, and
  takes the lock over when the holder's process is gone or after 10 s of
  the same hold. Every takeover re-emits the 2D and 3D state. Uncontended
  it costs a locked compare-exchange and a few stores per entry.
- **SEH crash protection.** Every HAL entry point runs inside a
  structured-exception frame. A fault inside a callback is logged first
  (entry, code address, registers, stack), answered with an error (not
  NOTHANDLED, unless the call's data pointer itself is bad), what the
  entry held is given back, and the application
  goes on. The driver does not terminate the process. A Direct3D context
  that faults 16 times is dead. Not covered: a fault in ring 0, a hang
  without a fault. `hal32/design.md` has both mechanisms.
- **Process reclaim.** Buffers and owned channels of a process that died
  are freed by the VxD (above, "Ownership").
- **Loud display waits and a recovery ladder.** Every register wait on
  the display path has a time limit and logs the PDISPLAY state first.
  One mode-set attempt has one time budget. An interrupt source that
  stays asserted is switched off by a storm guard. A native mode set
  that fails goes through a ladder: rung 0 the set, rung 1 a re-init of
  an idle core channel, rung 2 a drain of a busy one, each once, then
  the safe set (head 0 alone, no cursor channel, no second screen). Then
  a give-up in a defined state. After a give-up the VBIOS's VBE fallback
  may refuse the mode, and the next DOS box's return or settings change
  tries the native path again. **Rung 3, a PDISPLAY reset, is off:** it
  frees a channel busy for good, but a native set after it shows no
  picture until the VBIOS's display scripts run again
  (`docs/hw/display.md` "Recovering a wedged engine").
  `core/disp/design.md` has the ladder.
- **Quiet shutdown.** The VxD quiesces the card's interrupts when Windows
  goes down, so the next boot does not start with an interrupt storm.

## DOS boxes

A DOS game in a full-screen DOS box gets the display from the VBIOS,
and the desktop gets it back afterwards. The VxD is the display's
mini-VDD (`HKR,DEFAULT,minivdd` in the INF): Windows' VDD calls it
around every switch of the display to and from a DOS VM.
`vxd/design.md` is the detailed account. `docs/ddi/runtime.md` section
13 records the VDD's calls.

- **The release before the VBIOS.** On PRE_HIRES_TO_VGA the VxD reports
  the screen lost (OpenGL's swaps stop) and releases the engine before
  the VBIOS's mode set, instead of nv50.drv's release 0.1 to 0.4 s after
  it. The way back is nv50.drv's ordinary mode set. The windowed DOS box
  is the VDD's own work.
- **The second screen** (`DosSecond`, on by default): its output is put
  onto head 0 before the VBIOS's mode set, so both screens show the DOS
  program (0: the second screen goes dark).
- **The display start as one** (`DosFlip`, on by default): in a DOS VM
  that has set a VBE mode, the CRTC ports are trapped. CR0C and CR0D are
  held and written with CR35 as one, through the display engine's mirror
  of the CRTC, not across the line on which the display takes the start.
  The VBIOS's three byte writes otherwise show a frame from a mixed
  address now and then.
- **A longer retrace bit** (`DosRetrace`, on by default, needs
  `DosFlip`): the VGA CRTC's CR11 is set so port 3DAh's retrace bit lasts
  15 lines. A program that polls it does not miss a whole pulse while
  Windows has its VM off the CPU. Nothing is trapped for it.
- **A write-combined VBE framebuffer** (`LfbWC`, on by default): the VBE
  modes' linear framebuffer (BAR3's upper 16 MiB, an alias of VRAM from
  0) is made write-combining through MTRR.VXD, or, where that refuses,
  through PAT on the VxD's own mapping, which is also the DOS program's.

Each switch is a DWORD in `HKLM\Software\W98NV50\nv50` (`MiniVDD` 0
registers nothing). The release kit carries `.REG` files for them.

## Development environment and testing

Hardware bring-up happens in Linux user space, and Windows 98 testing in a
VM that owns the GTS 250 through GPU passthrough. A hard lock then costs a
VM restart instead of a reboot, and Windows 98 only receives code that
already works on Linux. A bare-metal PC confirms what the VM cannot show.
`docs/environment.md` is the setup guide, `docs/reference-setup.md` the
machines this project runs on, `docs/testing.md` the procedures.

**Test levels**

| Level | Runs on | What | Pass criterion |
| --- | --- | --- | --- |
| Core | Linux | Fills, blits, memory copies, fence stress, map/unmap, deliberately broken pushbuffers | 1 hour of stress without a hang. Traps reset only the channel |
| Compiler | Linux | Every shader 1.x instruction and modifier, plus sampled fixed-function keys | GPU output matches the CPU interpreter |
| 2D | Win98 | Desktop use, mode switches, DirectDraw SDK samples, `gdibench`, `ddtest` | No corruption, no hang, 0 failures |
| Direct3D | Win98 | DX7 and DX8.1 SDK samples, `d3dtest`, `d3d8test` against the RGB device, software T&L or CPU-exact expectations | 0 failures. Pictures right on the capture |
| OpenGL | Linux and Win98 | The conformance scenes through gl/ on the card (`gl-gpu`) and through OPENGL32.DLL in the guest (`gltest`) | 0 failures. The same scenes on the host's Mesa as a check of their models |
| Workloads | Win98 | 3DMark2000, 3DMark2001 SE, the game list | Completes and looks right |

**Golden images.** Pictures are judged against the software device, the
runtime's emulation and photographs or captures of the real thing.
Reference screenshots from Windows XP with NVIDIA's driver on the same
card were planned and have not been needed.

## Toolchain

The whole build and debug chain is open source. The only proprietary
pieces are Windows 98, the DirectX runtime and the test workloads, none of
which the build depends on. `docs/toolchain.md` holds the evidence.

| Piece | Tool |
| --- | --- |
| 16-bit display driver and VxD | Open Watcom 2, the compiler vmdisp9x uses |
| 32-bit HAL DLL, the ICD and the tab | MinGW-w64 i686 GCC, the HAL and the ICD built `-march=pentium4 -msse2 -mfpmath=sse` (measured faster), only Win98-era imports (KERNEL32, USER32, ADVAPI32, and GDI32 for the ICD and the tab) |
| Core library and shader compiler | GCC on Linux, same sources as the VxD |
| Resources and INF | Open Watcom wrc or windres. The INF is plain text |
| DDI headers | Written fresh from interface facts, checked mechanically against Wine, ReactOS, vmhal9x and windows-rs (`hal32/ddi/SOURCES.md`) |
| Hardware reference and tools | nouveau, Mesa nv50, envytools (nvbios, nva, envydis, demmt) |
| Kernel debugging | Serial log to a host file, port 0xE9, the VxD's log ring. QEMU's gdbstub instead of WDEB386 |
| OS and runtime | Windows 98 SE, DirectX 9.0c |
| DDK documentation | Win98 DDK, DirectX 9.0 DDK: read, not copied |

## Repository layout

One repository holds everything. The split follows the binaries plus the
pieces they share: the GPU core (compiled into the VxD and the Linux
tool), the pushbuffer writer, and the shader compiler (compiled into the
HAL, the ICD and the Linux test harness). Each top-level directory builds
with exactly one toolchain per target. The tree with per-directory
responsibilities is in `docs/architecture.md` section 14.

| Directory | Toolchain | Runs on | Depends on |
| --- | --- | --- | --- |
| `core/` | GCC (Linux tool), Open Watcom (VxD) | Linux ring 3, Win98 ring 0 | nothing but `os/` |
| `pushbuf/` | header and small C, every compiler | every client | `core/include` |
| `drv16/` | Open Watcom 16-bit | Win98 GDI | `pushbuf/`, `core/include` |
| `vxd/` | Open Watcom | Win98 ring 0 | `core/` |
| `hal32/` | MinGW i686 | Win98, inside each process | `pushbuf/`, `shader/`, `core/include` |
| `gl/` | GCC (tests, card runner), MinGW (ICD) | Linux and Win98, in the game's process | `pushbuf/`, `shader/`, `core/include` |
| `gl32/` | MinGW i686 | Win98, in the game's process | `gl/`, `core/include` |
| `tab32/` | MinGW i686 | Win98, Display Properties | `core/include` |
| `shader/` | GCC (tests), MinGW (HAL, ICD) | Linux and Win98 | nothing |
| `tools/linux/` | GCC | Linux host | `core/`, `pushbuf/`, `shader/`, `gl/` |
| `tools/win98/` | MinGW, Open Watcom (the Win16 tools) | Win98 | `core/include` |

**Conventions**

- `core/` and `shader/` are written in the C99 subset that Open Watcom 2
  and GCC both accept: no variable-length arrays, no compound literals, no
  `_Static_assert`, no non-constant initialisers for local structs and
  arrays (designated initialisers and `//` comments are fine in Open Watcom
  2), fixed-width types from a local `types.h`. If a file cannot be built
  by both, it does not belong in these directories.
- `core/include/nv50core/api.h` is the ABI (rule 3).
- Generated files (`hw/*.h`, `gr_ctxprog.c`, `gl/gen/gl_entries.[ch]`) are
  committed along with the script and input snapshot that produced them
  (rule 4).
- Every directory with code has a `tests/` or a test target. `make test`
  runs the Linux-side tests, `make win98` produces `install/out/` ready
  for the deploy script.
- `CLAUDE.md` stays short: the build and test commands, the state, the
  rules, and pointers into `docs/`.

## Phases and gates

The work went in phases, each gated by a test it had to pass, and in
tracks beside them. The dates and the evidence of each passed gate are
`docs/gates.md`. Why the order and the scope are what they are is
`docs/history.md`. Phase 7 (the full DirectX 9 interface) was dropped
(`docs/history.md`, "Overturned and parked").

| Phase or track | Work | Exit criterion |
| --- | --- | --- |
| 0 | Setup and reconnaissance: passthrough rig, serial log, nouveau dumps | VBE mode list and MMIO dumps under nouveau in `ref/dumps/`. `nv50tool info` reads BOOT0 over VFIO |
| 1 | GPU core in Linux user space via VFIO: page tables, channels, PGRAPH init, fences | 2D blits verified pixel-exact by read-back. 1 h stress clean |
| 2 | Win98 desktop on the core: VxD + nv50.drv with GPU fills and blits | Stable accelerated desktop, all modes |
| 3 | DirectDraw HAL: blits, colour keys, flips, 8-bit palettes | SDK samples and a DirectDraw game run |
| 4 | Shader compiler, sm1 level, on Linux | All tests match the CPU interpreter, on the card |
| 5 | Direct3D: the DP2 DDI, fixed function | DX7 SDK samples and 3DMark2000 complete |
| 6 | Shader model 1: the DX8.1 era | 3DMark2001 SE and most of the game list |
| 8 | OpenGL ICD (native GL 1.1 subset) on the same core | Gates 8.0-8.9 below |
| Native modesetting and clone | `core/bios`, `core/disp`: init scripts, EVO, TMDS, DAC, scaling, the second head, the hardware cursor, gamma | Every mode on a digital and an analog screen and clone mode, on the card from Linux and in the VM |
| Driver tab | `tab32/`: the GeForce page, the settings, vsync, frame limit, fan, anisotropy, FSAA | Each setting reaches the HAL, the display and the fan, in the VM |
| Stabilisation | The HAL lock, SEH crash protection, process reclaim, the display recovery ladder, the smaller open points | A fault in a callback answered and logged, a crashed process reclaimed, a failed mode set ending in a desktop, the regression gates green |
| Mini-VDD (DOS boxes) | `vxd/minivdd.c`: the release, the second screen, the display start, the retrace bit, the write-combined VBE framebuffer | DOS round trips with and without a second screen in the VM, and a VBE game on the test PC with no frame from a wrong start |

**OpenGL gates**

Each gate runs its games with their default settings and then with each
offered extension switched off through the game's own cvar. Both paths
complete, and the log holds no `gl: ... not implemented` line, no
`FAULT` and no fence timeout. Every gate ends with a look at the picture
against a reference (the game on Microsoft's software renderer with
`GlOff`, or the game's Direct3D renderer).

| Gate | Work | Exit criterion | State |
| --- | --- | --- | --- |
| 8.0 Foundations | the probe, gl/ on the card from Linux, the ICD shell, the core API additions | `gltest basic xform raster read pf` 0 failures in the guest. `gl-gpu` the same scenes on the card. `d3dtest`, `d3d8test`, `ddtest` unchanged. A crashed `gltest crash` leaves no channel and no buffer object behind | passed |
| 8.1 Quake 2 in a window | immediate mode, textures, single texturing | Quake 2 with `vid_fullscreen 0`, no extension reported, plays `demo1` to the end with `timedemo 1` at 640x480 and 1024x768 on a 32-bpp and a 16-bpp desktop. The window can be moved, covered and uncovered. `gltest tex` 0 failures. A look at the picture | passed |
| 8.2 Full screen | mode changes, swap control, gamma, Alt+Tab, DOS box | Quake 2 full screen at every mode of its menu the display offers, in and out ten times. `gl_swapinterval` 0 and 1 give uncapped and refresh-rate frame rates. Alt+Tab and back. A full-screen DOS box during a game window drops frames and comes back. `gltest swap` 0 failures | passed |
| 8.3 Quake III Arena | arrays, multitexture, stencil, clip planes, depth read-back | `timedemo 1; demo four` completes at 1024x768x32 with default settings, again with `r_ext_multitexture 0`, `r_ext_compiled_vertex_array 0`, `r_primitives 1` and `3`, `cg_shadows 2`, `r_flares 1`. A map with a portal and a mirror (q3dm0) looks right. `gltest arrays mtex envadd cva clip` 0 failures | passed |
| 8.4 Return to Castle Wolfenstein | fog, anisotropy, fog distance | the single-player game starts, plays the intro and the first level. `gltest fog aniso fogdist` 0 failures (the multiplayer `checkpoint` timedemo was dropped: its patch is not supplied) | passed |
| 8.5 Bare metal and soak | the kit with nv50gl.dll | the three timedemos on the test PC. 30 minutes of each game without a log line of the kinds above. 3DMark2001 SE within its run-to-run spread of the score before phase 8 | passed |
| 8.6 Quake III-engine games | Jedi Knight II, Elite Force, Soldier of Fortune II, Alice, Allied Assault | each game starts with its default settings, loads its first level or a multiplayer map and is played for ten minutes. Where the game replays demos a timedemo at 1024x768x32 completes (Alice and Allied Assault: a fixed scene with the game's frame counter, three readings). Each extension the game uses off once. `gltest edge drawarrays` and, if reported, `points` 0 failures. Signed game by game | passed on the games' demos (`docs/gates.md`) |
| 8.7 Unreal and Unreal Tournament | their OpenGLDrv as shipped | Unreal: the castle fly-by with `timedemo 1` at 1024x768x32. Unreal Tournament: the intro fly-by with `timedemo 1` and a botmatch on one map, at 16 and 32 bits, windowed and full screen, mode changes from the game's menu, multitexture on and off in the `.ini`. Detail textures and one-pass fog only with `combine` passing | passed on Unreal Tournament (Unreal not supplied) |
| 8.8 Serious Sam | The First and The Second Encounter | each game's demo with its benchmark report at 1024x768x32 in the "normal" and "quality" presets. Lens flares visible and occluded correctly. `gltest get lum texmat combine lodbias pixelstore` (and `query` if reported) 0 failures. With `combine` unreported the games complete the same demo single-textured | passed on the games' demos (`docs/gates.md`) |
| 8.9 Unreal Tournament 2003 | OpenGL mode (lighting, coordinate generation, cube maps, combine) | the game's own benchmark (fly-by and botmatch) completes at 1024x768x32 with default detail. A botmatch of ten minutes. The same fly-by on this driver's Direct3D renderer as the reference picture and number. `gltest light texgen cube` (and `mtex4`, `s3tc`, `dot3` if reported) 0 failures | passed (on the demo 2206) |

## Implementation directions

Here is the concrete guidance collected from the review passes: each
item is small on its own and expensive to discover the hard way. All of
them hold. Code cites them by number, so the numbers stay.

**GPU core**

1. Diff first, write second. The full MMIO state of the card under nouveau
   (after modeset, after a 3D test) is in `ref/dumps/`. Every bring-up step
   compares against it.
2. nouveau's generated NV92 context program is used verbatim and its
   `gr/nv50.c` init sequence in order.
3. Every VRAM address the VBIOS may use stays untouched (first 256 KB, last
   1 MB). Around each INT 10h mode set the BAR page tables and the `0x1700`
   window are logged (`drv16/modes.c`).
4. Channel control areas are 8 KB per channel in BAR0 (`0xc00000 + chid *
   0x2000`). Each client gets only its own page.
5. Fence timeouts are hang detection: on timeout, PGRAPH trap and PFIFO
   status go to the log before any reset. A silent hang on Win98 is a
   reboot.
6. Legacy INTx only. Under VFIO INTx is masked until the handler clears the
   source, so the handler acks `PMC_INTR` sources completely.

**2D and DirectDraw**

7. The INF lists a superset of modes. The driver's mode validation rejects
   what the display does not support.
8. Colour-keyed blits on the 2D engine. Emulation only where the hardware
   keying semantics differ from DirectDraw's.
9. The Disable/Enable path (DOS boxes, shutdown, mode changes) is a full
   re-init: drain channels, release the display, call the BIOS, then
   re-establish the mappings and re-verify the fence page.

**Direct3D**

10. Record the DP2 token stream of a failing game. The HAL's token log and
    PsDebug are the fastest debugging loop.
11. Caps are a contract (rule 1).
12. D3D's pixel-centre and fill conventions (half-pixel offset, top-left
    rule, flat-shading provoking vertex) are matched exactly before any game
    testing. Most "texture seam" and "blurry UI" bugs come from this.
13. The software device decides arithmetic, not speed. Photographs and
    captures of the real thing decide what "correct" looks like.

**Shader compiler**

14. The CPU interpreter comes before the NV50 backend. Every test case runs
    on both and the diff is the test oracle.
15. ps 1.x semantics are the risky part: fixed-point ranges, `_bx2` and
    friends, texture-addressing ops that read earlier results. Wine's d3d8
    shader tests are ported.
16. `envydis` on every emitted program during tests catches encoding errors
    that happen to run.

**Windows 98 binaries**

17. The 32-bit HAL's imports are audited with `objdump -p` against Win98's
    export lists of kernel32, user32, gdi32, advapi32, msvcrt and ddraw.
    Static libgcc, no C++ exceptions, no TLS callbacks. msvcrt is not
    imported by the shared-arena HAL (its imports hung Windows when a
    second Direct3D process started). Guest-side test tools stay at
    `-march=i686 -mno-sse`. The HAL uses SSE2.
18. The VxD's serial logging writes COM1's ports directly, so COM1 is
    disabled in Device Manager inside the VM to keep VCOMM off the port.
19. The 16-bit driver and VxD build with Open Watcom. vmdisp9x builds
    unchanged as the toolchain check.

## Risks

The biggest technical risk was taking over GPU memory mapping from the
VESA BIOS without losing the picture. It did not materialise. The biggest
practical risk is scope, so every phase leaves something usable behind.

| Risk | Effect | Mitigation and outcome |
| --- | --- | --- |
| BAR1 takeover breaks the BIOS-set scanout, or later INT 10h mode changes | Black screen, mode switches fail | Framebuffer remapped at identical offsets. VBIOS VRAM untouched. Native modesetting is the lasting fix. The remap has worked in every run. |
| PGRAPH init or context errors on NV92 | 3D hangs | nouveau's generated context program unchanged. Register dumps diffed against nouveau. No context error on the card. |
| A GPU hang locks Windows 98 completely | Slow debugging | Linux bring-up first, Win98 testing in the passthrough VM, trap handler, watchdog in fence waits, loud display waits. |
| Shared-arena and RAM limits of Win98 | Allocation failures | BAR1 window mapped once. Arena budgeted. VM at 512 MB RAM. VRAM capped at 256 MB for Windows. |
| Old games lock surfaces every frame | Slow on block-linear memory | Pitch-linear dynamic surfaces. Linear shadows. The Z-lock conversion on the GPU. |
| DDI behaviour only loosely documented | Game-specific bugs | The HAL's token log. Findings in `docs/ddi/runtime.md`. |
| Card stays at its boot clocks and fan curve | Heat or lower speed | Fan control from the VBIOS's linear mode (41-48 C under 3DMark2000). Clocks stay at boot. |
| One-person scope | Project stalls | Each phase ships on its own. |
| VGA mode switches for full-screen DOS boxes and shutdown | Hangs or garbage after returning from a DOS session | The mini-VDD releases the display before the VBIOS's mode set. The release leaves the core channel in the state the VBIOS takes over. The recovery ladder. The windowed DOS box shows what the full-screen session wrote. |
| PGRAPH context switching between the GDI channel, the DirectDraw channel and OpenGL channels | Corruption once a game runs beside the desktop | Multi-channel stress in phase 1. No corruption seen. |
| Fixed-function shader keys explode combinatorially | Cache thrash and stutter in state-heavy games | Bounded cache, reset as a whole. Under the UT2003 demo the shader arena did not fill, and the program cache reset once after 160 programs (`docs/compat.md`). |
| DX8 DDI structures missing from open-source headers | Build depends on the Microsoft DDK | Headers written fresh from interface facts and checked against Wine, ReactOS, vmhal9x and windows-rs. |
| A fault inside a HAL callback hangs Windows | Debugging a crash costs a VM restart | Every HAL entry point runs inside a structured-exception frame: a fault is logged and answered with an error, the lock given back (`hal32/design.md`). Not covered: a fault in ring 0, a hang without a fault. |

## References

These are the outside sources the design and the code build on.

- [nouveau kernel driver](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau): `nvkm/engine/fifo`, `nvkm/engine/gr` (nv50.c, ctxnv50.c), `nvkm/subdev/mmu`, `nvkm/subdev/bar`, `nvkm/engine/disp`, `nvkm/subdev/therm`
- [Mesa nouveau Gallium drivers](https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers/nouveau): `nv50/` for state, formats and 2D, `codegen/` for the NV50 instruction emitter
- [envytools](https://github.com/envytools/envytools) and its [documentation](https://envytools.readthedocs.io): register database, mmiotrace decoding, Tesla ISA notes, G80 surface formats
- [vmdisp9x](https://github.com/JHRobotics/vmdisp9x), [vmhal9x](https://github.com/JHRobotics/vmhal9x), [SoftGPU](https://github.com/JHRobotics/softgpu): Win9x driver skeleton, DirectDraw HAL structure
- [Michal Necasek's Win9x minidriver notes](http://www.os2museum.com/wp/windows-9x-video-minidriver-hd/): origin of the boxv9x driver
- Windows 98 DDK and DirectX 9.0 DDK: DDI documentation (offline, read only)
