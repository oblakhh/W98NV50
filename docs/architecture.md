# Architecture

Here you find what W98NV50 is made of and why: the five binaries, the
contracts between them, how a frame travels from a game to the screen,
and the decisions that shape the code. Each part has a folder with a
`README.md` (its files, how to build and test it) and a `design.md`
(its contracts in detail). This page is the overview that leads you
there. The terms are in the [glossary](README.md#glossary).

## 1. What the driver is

W98NV50 is a native display driver for Windows 98 SE on NVIDIA's
Tesla-generation graphics cards (the "NV50 family" in nouveau's terms).
The supported cards are in the root `README.md`, and what is special
about each one is in [hw/](hw/README.md). It gives Windows 98:

- an accelerated GDI desktop with native modesetting, flat-panel
  scaling, a second screen with the same picture, a hardware cursor and
  gamma ramps,
- DirectDraw and Direct3D at the DirectX 8.1 level (fixed function,
  hardware T&L, vertex shaders 1.1, pixel shaders 1.1 to 1.4), running
  directly on the hardware under the DirectX 9.0c runtime,
- an OpenGL 1.4 installable client driver,
- full-screen DOS boxes that work on both screens and come back to the
  desktop,
- a tab in Display Properties for the settings.

**Out of scope:** shader models 2.0 and 3.0 with the rest of the
DirectX 9 driver interface (a game that needs them also runs on
Windows XP), reclocking (the card stays at the clocks its VBIOS starts
it with), multi-monitor beyond clone mode, TV output, video decode and
power management.

Everything is written from public sources: nouveau (the kernel driver,
ported register sequence by register sequence), Mesa's nv50 driver (3D
state, formats, the blitter), envytools (the register database and the
shader instruction set) and the public descriptions of the Windows 9x
driver model.

## 2. The five binaries

The core runs in ring 0 and owns the graphics card. Four clients run in
ring 3. Three of them get memory and channels from the core and then
feed the GPU themselves. The fourth is the settings tab.

```
 Win32 games                          Win16/GDI applications
   |  ddraw / d3d8 (DirectX 9.0c)        |  GDI
   |  OPENGL32.DLL                       |
   v                                     v
 nv50hal.dll      nv50gl.dll          nv50.drv              nv50cpl.dll
 DirectDraw,      OpenGL 1.4          16-bit display        the driver's tabs
 Direct3D,        (one channel        driver (DIB engine    (desk.cpl)
 shader compiler  per process)        minidriver)
   |  DeviceIoControl, then direct       |  protected-mode API,       |
   |  pushbuffer writes                  |  then direct writes        |
   v                                     v                            v
 --------------------------- nv50core.vxd (ring 0) ---------------------------
   memory, channels, fences, interrupts, display engine, VBIOS interpreter,
   fan, settings, log ring, mini-VDD for DOS boxes
 ------------------------------------------------------------------------------
                                     |
                              the graphics card
```

| Binary | Role | Source | Toolchain |
| --- | --- | --- | --- |
| `nv50core.vxd` | owns the card. Loaded at boot as the display's mini-VDD | `core/`, `vxd/` | Open Watcom, 32-bit |
| `nv50.drv` | the display driver GDI draws with, forked from vmdisp9x | `drv16/` | Open Watcom, 16-bit |
| `nv50hal.dll` | the DirectDraw and Direct3D HAL with the shader compiler | `hal32/`, `shader/`, `pushbuf/` | MinGW-w64, SSE2 |
| `nv50gl.dll` | the OpenGL driver that Windows' `OPENGL32.DLL` loads | `gl/`, `gl32/`, `shader/`, `pushbuf/` | MinGW-w64, SSE2 |
| `nv50cpl.dll` | the driver's tabs in Display Properties | `tab32/` | MinGW-w64, no SSE |

The INF (`drv16/nv50.inf`) copies the five files, registers the VxD as
the mini-VDD, lists the modes, registers the tabs and names the OpenGL
driver.

**The same core on Linux.** `core/` is portable C behind a small OS
layer (`core/os/os.h`). It builds into the VxD and into `nv50tool`
(`tools/linux/`), a user-space driver that owns the card through VFIO.
Bring-up, the stress test, the display work and the shader tests run
there first: a GPU hang costs a process, not a Windows restart. The
shader compiler and the OpenGL implementation build on Linux too, with
a CPU interpreter as their test oracle. `core/` and `shader/` compile
with both GCC and Open Watcom, in the C subset
[toolchain.md](toolchain.md) describes.

## 3. The GPU core

The core brings the card up, hands out memory and channels to the
clients that draw, and serves fences, interrupts, the display, the fan,
the settings and the log. Its contracts are in `core/design.md`, the
VxD's own side in `vxd/design.md`.

- **Bring-up** follows nouveau's order: the card check, the reset,
  interrupts, the VRAM heap, instance memory, the GPU's virtual memory,
  PFIFO, PGRAPH with the context program the core's port of nouveau's
  generator makes for the card's unit mask
  ([hw/bringup.md](hw/bringup.md), [hw/ctxprog.md](hw/ctxprog.md)).
- **Memory.** BAR0 is the registers, BAR1 the CPU's window onto VRAM,
  BAR3 the window onto instance memory. The VRAM the VBIOS owns stays
  untouched (the first 256 KB and the last 1 MB). One 40-bit GPU
  address space is shared by every channel. Windows sees at most
  256 MB of video memory, and the GPU uses all of it.
- **Buffer objects** are allocations in VRAM or pinned system memory,
  mapped for the GPU and, on request, for the CPU.
- **Channels.** A channel is one stream of GPU work with its own
  pushbuffer and graphics context. A client writes commands into its
  pushbuffer and starts the GPU by writing a register in its own
  control page: a frame needs no call into ring 0. GDI has one channel,
  DirectDraw and Direct3D share one for all processes, and every
  OpenGL process owns one.
- **Fences** tell the CPU when GPU work is done. A wait that times out
  logs the state of the GPU before anything else happens.
- **Processes.** Windows 98 games crash, and a crashed process cleans
  up nothing. The VxD tracks which process owns which buffer and
  channel and frees them once the GPU is idle (`vxd/design.md`
  section 5).
- **Settings, fan, log.** The VxD is the only writer of the general
  settings in the registry (`SETTINGS.md` for users, `vxd/design.md`
  sections 6 and 7). The Games tab writes the settings for one game, and
  the two drivers read them (`hal32/design.md` section 7). It drives the fan from the VBIOS's tables and keeps a 4 MB
  log ring that `NVLOG` reads.

**The ioctl API.** `core/include/nv50core/api.h` is the ABI between
the VxD and every client, and it documents each call's arguments. Win32
clients use `DeviceIoControl` on `\\.\NV50CORE`, and the 16-bit driver
calls the VxD's protected-mode entry with the same structures. Every
client calls `GET_INFO` first and refuses to run when
`NV50CORE_API_VERSION` differs. An incompatible change bumps the
version. A new call is appended and needs no bump. The structures hold
only 32-bit and 64-bit fields with explicit padding, so four compilers
lay them out alike (`make watcom-check` compares them).

## 4. The clients

### 4.1 The display driver (nv50.drv)

A DIB-engine minidriver: Windows' DIB engine draws everything in
software into the framebuffer, and the driver takes over what is worth
it. Screen-to-screen copies, fills and pattern fills run on the GPU's
2D engine, pixel for pixel as the DIB engine draws them. Text and small
operations stay in software and go through the write-combined BAR1.
The driver sets modes through the core's display engine and falls back
to the VBIOS's VBE modes when the native path fails or
`NativeDisplay=0` is set. It also owns the palette, the gamma ramp and
the hardware cursor entry points, and it hands DirectDraw the name of
the HAL together with a small shared memory block both keep using.
Reference: `drv16/design.md`.

### 4.2 DirectDraw and Direct3D (nv50hal.dll)

One DLL in Windows 98's shared memory arena serves every process, so
it uses no C runtime and guards all entry points with one lock and a
fault frame: a crash inside the driver is logged and answered with an
error instead of hanging Windows.

- **DirectDraw**: surfaces are buffer objects, blits run on the 2D
  engine, and a flip moves the display's start at the vertical blank
  under the vsync and frame-limit settings.
- **Direct3D**: the runtime hands the driver buffers of tokens
  (`DrawPrimitives2`). State tokens update a shadow state, and each
  draw binds the render target, brings textures up to date, picks the
  shader programs, copies the vertices into a ring in VRAM and draws.
  The 3D engine renders into block-linear copies of the surfaces, and
  the 2D engine copies between the two layouts when the other side is
  needed. Every depth buffer is a 32-bit float buffer inside the card,
  apart from an older game's 16-bit one, which is a scaled 24-bit
  buffer.
- **Caps** are advertised only with a passing test behind each one
  (`hal32/d3d/init.c`).

Reference: `hal32/design.md`. What the DirectX runtime really does
with a driver is in [ddi/runtime.md](ddi/runtime.md).

### 4.3 The shader compiler

`shader/` turns Direct3D shader bytecode and fixed-function state into
the card's machine code. Fixed-function Direct3D and all of OpenGL run
as generated vertex and fragment programs, built from a key that
describes the state and kept in a cache.

```
 D3D shader tokens --> front end --+
 fixed-function key --> generator --+--> vec4 IR --> NV50 backend --> program
                                    +--> CPU interpreter (tests only)
```

The CPU interpreter defines what the IR means, and an independent
simulator of the instruction set executes the emitted code. Every test
runs on both and then on the card. Reference: `shader/README.md` and
the `design.md` files in `shader/ir/`, `shader/frontend/` and
`shader/backend/nv50/`. The hardware's rules are in
[hw/3d.md](hw/3d.md).

### 4.4 OpenGL (nv50gl.dll)

A native OpenGL 1.4, not a port of Mesa. `gl/` is the implementation
in portable C behind two narrow interfaces (`gl/gl_drv.h` towards the
Windows shell, `gl/gl_os.h` towards its host), and `gl32/` is the shell
that `OPENGL32.DLL` loads. Each process gets its own channel. The GL
state is mapped onto the same fixed-function program generators and
texture code the Direct3D driver uses, shared as source. A swap is a
copy by the 2D engine into the window. Extensions, pixel formats and
limits are advertised only with a passing test scene. Reference:
`gl/design.md`.

### 4.5 The driver's tabs (nv50cpl.dll)

A small COM server that Display Properties loads for this adapter. It
adds the pages Output, Games and GeForce. It
reads and sets the core's settings and asks the display driver to set
the mode again when a display setting changed. `NVSET.EXE` does the
same from the command line. Reference: `tab32/README.md`.

## 5. The display

The display engine in the core is a port of nouveau's NV50 display
code. It drives the screens: modes, scaling, the second screen, the
cursor, gamma and flips. Reference: `core/disp/design.md`, the policy
in [display-policy.md](display-policy.md), what the hardware showed in
[hw/display.md](hw/display.md).

- **Ports and screens.** Each of the card's ports can carry a digital
  and an analog screen. A digital screen runs at its own preferred
  timing with the desktop scaled in, an analog one at the desktop
  mode's timing. A second screen shows the same framebuffer through
  the second head.
- **Recovery.** Every wait has a timeout and logs the display's state.
  A failed mode set goes through a recovery ladder and, if that fails,
  gives the display up in a defined state so that the VBE fallback
  runs.
- **DOS boxes.** A full-screen DOS box belongs to the card's VBIOS. The
  VxD is the display's mini-VDD: it parks the display engine before
  the VBIOS's mode set, shows the DOS picture on both screens, writes
  a page-flipping game's display start in one step, stretches the
  retrace signal and makes the VBE framebuffer write-combined
  (`vxd/design.md` section 11). The way back sets the desktop mode
  again.

## 6. How a frame flows

One frame of a Direct3D 8 game in full screen, with vsync on:

1. **Recording.** The game's draw calls and state changes go into the
   runtime's command buffer. The runtime hands it to the HAL as one
   `DrawPrimitives2` call when the buffer fills or at `Present`.
2. **The token walk.** State tokens update the context's shadow state.
   Each draw token binds the render target, makes textures and programs
   current and writes methods into the DirectDraw channel's pushbuffer,
   which lives in VRAM. The vertices are copied into the vertex ring.
3. **Submission.** At the end of the call the HAL appends a fence,
   closes the segment and writes the channel's put pointer in its
   control page. No ioctl, no transition to ring 0.
4. **PFIFO** fetches the pushbuffer segment and hands the methods to
   PGRAPH.
5. **PGRAPH** executes them: the 3D engine runs the vertex and fragment
   programs and draws into the render target. When it is idle the
   fence counter advances, and the CPU sees it.
6. **Flip.** The runtime calls `Flip`. If the display has not yet taken
   the previous picture, the HAL answers "still drawing" and the
   runtime retries. Otherwise the 2D engine copies the back buffer
   into its displayable surface (a resolve under FSAA).
7. **The new start.** The HAL waits for that copy's fence and calls
   `SCANOUT_BASE` in the VxD, which arms the new start in the display
   engine.
8. **The display** switches to the new picture at the next vertical
   blank.

With vsync off a flip is not held: the latest finished frame wins.
A windowed program's "flip" is a blit onto the desktop.

GDI draws alongside on its own channel. The two channels do not wait
for each other in the GPU. Each side waits for the other's last fence
only before it touches the visible screen with the CPU.

## 7. Decisions that shape the code

The rules a change has to keep are in `CONTRIBUTING.md` "What the code
relies on". These standing decisions explain much of what you see
(dates and reasons: [history.md](history.md) "Decision log"):

- **Direct3D ends at DirectX 8.1.** Shader models 2 and 3 decode in
  the front end and are refused.
- **Boot clocks.** The driver reads the clocks and drives only the fan.
- **Every Z buffer is Z32_FLOAT**, whatever depth the application
  asked for, because the VRAM heap is untyped. The one exception is a
  pre-DX7 context's 16-bit buffer, a scaled 24-bit one
  (`hal32/design.md` 14).
- **256 MB of Windows-facing video memory**, which is what many
  Windows 98 games expect. The GPU's own copies use the rest.
- **One DirectDraw channel for all processes**, one GDI channel, one
  OpenGL channel per process.
- **OpenGL is native**, behind a narrow interface, so another
  implementation could replace it.
- **Old interfaces cost new ones nothing.** The DirectX 5 and 6 states,
  colour keying and 16-bit dither run only when a program asks.
- **No networking or remote control in the driver.** The test tool for
  that, RCAGENT, is its own repository.
- **Fresh interface headers.** The DDK structures, the VMM interface
  and the DDI headers are written from interface facts, with their
  provenance in the `SOURCES.md` files.

### Implementation directions

Small pieces of guidance that were expensive to learn. Code cites them
by number.

1. Diff first, write second. The card's full MMIO state under nouveau
   is in `ref/dumps/`, and every bring-up step is compared with it.
2. nouveau's context program generator is ported whole and its
   output used verbatim, and its `gr/nv50.c` init sequence in order.
3. Every VRAM address the VBIOS may use stays untouched (the first
   256 KB, the last 1 MB).
4. Channel control areas are 8 KB per channel in BAR0. Each client
   gets only its own page.
5. Fence timeouts are hang detection: on a timeout the PGRAPH trap and
   PFIFO status go to the log before any reset.
6. Legacy INTx only. The handler acknowledges every source completely.
7. The INF lists a superset of modes. The driver's mode validation
   rejects what the screen does not support.
8. Colour-keyed blits run on the 2D engine. Emulation only where the
   hardware's keying differs from DirectDraw's.
9. The Disable/Enable path (DOS boxes, shutdown, mode changes) is a
   full re-init: drain the channels, release the display, let the BIOS
   act, then establish the mappings again.
10. Record the DP2 token stream of a failing game. The HAL's token log
    is the fastest debugging loop.
11. Caps are a contract.
12. Direct3D's pixel-centre and fill conventions (half-pixel offset,
    top-left rule, flat-shading vertex) are matched exactly. Most
    "texture seam" and "blurry UI" bugs come from here.
13. The software device decides arithmetic, not speed. Captures of the
    real thing decide what "correct" looks like.
14. The CPU interpreter comes before the NV50 backend. Every test case
    runs on both, and the difference is the test oracle.
15. Pixel shader 1.x semantics are the risky part: fixed-point ranges,
    `_bx2` and friends, texture-addressing operations.
16. `envydis` on every emitted program during tests catches encoding
    errors that happen to run.
17. The 32-bit binaries' imports are audited against Windows 98's
    export lists. Static libgcc, no C++ exceptions, no TLS callbacks,
    no msvcrt in the shared-arena HAL.
18. The VxD's serial logging writes COM1's ports directly, so COM1 is
    disabled in Device Manager inside the VM.
19. The 16-bit driver and the VxD build with Open Watcom.

## 8. Logging and tests

Every part logs through the VxD: into its log ring on a real PC, to
QEMU's debug port and COM1 in the VM (`vxd/design.md` section 8).
PGRAPH traps, PFIFO errors and memory faults are decoded into readable
lines as they arrive.

Most of the driver is tested without the card and without Windows:
the core against a simulated GPU (`tools/simgpu/`), the shader compiler
against its interpreter and simulator, the OpenGL implementation
against a fake channel. The same tests then run on the card over VFIO,
and test programs run in Windows 98. [testing.md](testing.md) has all
of it.

## 9. Repository layout

| Path | What |
| --- | --- |
| `core/` | the GPU core in portable C, with the register headers (`core/hw/`), the VBIOS parser (`core/bios/`) and the display engine (`core/disp/`) |
| `vxd/`, `drv16/` | `nv50core.vxd` and `nv50.drv` |
| `hal32/`, `shader/`, `pushbuf/` | the DirectDraw and Direct3D HAL, the shader compiler, the pushbuffer encoder |
| `gl/`, `gl32/` | the OpenGL implementation and its Windows shell |
| `tab32/` | the driver's tabs |
| `install/` | the kit's script, its batch and registry files |
| `tests/`, `tools/` | the game and sample lists, the Linux, VM, Windows 98 and DOS tools |
| `docs/` | the documentation ([README.md](README.md) is its map) |
| `ref/` | reference sources and register dumps, fetched by `tools/gen/fetch-refs.sh` and not needed for a build |

## 10. References

- [nouveau](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/nouveau):
  `nvkm/engine/fifo`, `nvkm/engine/gr`, `nvkm/subdev/mmu`,
  `nvkm/engine/disp`, `nvkm/subdev/therm`
- [Mesa's nouveau drivers](https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers/nouveau):
  `nv50/` for state, formats and 2D, `codegen/` for the instruction
  emitter
- [envytools](https://github.com/envytools/envytools) and its
  [documentation](https://envytools.readthedocs.io): the register
  database, the Tesla instruction set, surface formats
- [vmdisp9x](https://github.com/JHRobotics/vmdisp9x): the Windows 9x
  display driver skeleton
- The Windows 98 DDK and the DirectX DDK documentation (not in the
  repository)
