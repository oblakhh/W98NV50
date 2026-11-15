# Phase 8: OpenGL

Plan, 2026-11-15 (phase 8, `docs/roadmap.md`). Target games, named by the
owner: **Quake 2, Quake III Arena, Return to Castle Wolfenstein**. Written
from the code, the documents and the games' published source, before
anything ran in the guest or on the card: nothing in this plan has been
measured for OpenGL. What is on record is cited; what is taken from the
references or the literature is marked **unverified** and collected in
section 11 with the step that settles it. No driver code exists yet.

This plan **departs from `docs/DESIGN.md`** in one point (goal 7, the
phase table, `docs/roadmap.md` row 8: "an OpenGL ICD through Mesa's nv50
driver"). It keeps the ICD and drops Mesa as the implementation. Section
3 gives the reasons; the owner decides (section 13, decision D1), and
DESIGN.md and the roadmap are changed only after that.

## 0. Summary

- **How applications reach it:** an installable client driver (ICD),
  `nv50gl.dll`, loaded by Windows 98 SE's own `OPENGL32.DLL`. nv50.drv
  answers the `OPENGL_GETINFO` escape with the driver name `NV50GL`; the
  INF registers the name under `OpenGLdrivers`. All three games load
  `opengl32` by default and need nothing set. No replacement
  `opengl32.dll`, no MCD.
- **What implements GL:** a native OpenGL 1.1 fixed-function driver in a
  new portable directory `gl/` (state, matrices, immediate mode, vertex
  arrays, textures, the draw path) over the parts the Direct3D HAL
  already uses and has proven on the card: `pushbuf/` (`pb`, `g3d`),
  the shader compiler's fixed-function generators (`shader/frontend/ffvs.c`,
  `ffps.c`, driven through `struct ff_d3d_state`), `core/msaa.h`,
  `core/settings.c`. The Windows part is `gl32/` (the `Drv*` exports,
  pixel formats, drawables, the swap).
- **Where it runs:** in the game's process, as an ordinary DLL, as its
  own client of nv50core.vxd with **its own channel** (and so its own
  PGRAPH context). It shares no memory, lock or state with nv50hal.dll.
  Source is shared at build time, not at run time.
- **Presenting:** always a copy. The back buffer is the ICD's own
  block-linear buffer; `DrvSwapBuffers` copies it with the 2D engine
  into GDI's screen inside the window's visible region, on the same
  channel as the frame, so no fence between channels is needed. Windowed
  and full screen are one path. No scanout flips in phase 8.
- **The subset:** the 84 `gl*` entry points and 11 `wgl*` calls the
  three games' renderers call (section 5), then the rest of the 336-entry
  GL 1.1 table as far as other programs need it. Every other entry is a
  generated stub that sets `GL_INVALID_OPERATION` and logs its name once.
- **Rule 1 for GL:** an extension name, a pixel format and a `GL_MAX_*`
  value are reported only with a passing test in `gltest` (section 6).
- **Order:** probe (G0) → a triangle on the card from Linux (G1) → the
  ICD shell in Windows (G2) → Quake 2 in a window (gate 8.1) → full
  screen (8.2) → Quake III Arena (8.3) → Return to Castle Wolfenstein
  (8.4) → the bare-metal PC and the soak (8.5).

## 1. What exists today

### 1.1 In the driver

- **The core serves any Win32 client.** A client opens `\\.\NV50CORE`
  with `CreateFileA` (`hal32/vxd.c:131`), calls `GET_INFO`, creates a
  channel with `CHAN_CREATE` (pushbuffer, IB ring, control page and fence
  page come back as linear addresses, `core/include/nv50core/api.h:353`)
  and then writes its pushbuffer and IB_PUT itself: no ioctl per
  submission (`docs/architecture.md` 2.4). Channel ids run to 31; a
  running system uses two (GDI, DirectDraw).
- **Several channels with 3D contexts switch correctly on this card:**
  4 channels with PGRAPH contexts switching for 2 minutes without a
  trap, 1138 channel re-creates in the 1 h stress run
  (`docs/hw/bringup.md:150`, 2026-11-01).
- **Direct3D runs on the DirectDraw channel** (`NV50_CLIENT_D3D` is
  unused, `api.h:336`), one channel for all processes, its state in the
  shared-arena DLL and in nv50.drv's shared block (`hal32/nv50dd.h`).
- **The HAL is loaded by DDHELP.EXE only**; applications reach it at
  shared-arena addresses (`docs/ddi/runtime.md` section 2, 2026-11-15).
  Its import table is patched once, so it may import only shared-arena
  DLLs, has no C runtime, and no allocation of its own outlives a call
  (`docs/architecture.md` section 5). None of that binds a DLL that
  `OPENGL32.DLL` loads into the game's own process with `LoadLibrary`.
- **The 3D method sequences are a library:** `pushbuf/g3d.h` (targets,
  depth buffer, clears, programs with linkage, constant buffers and their
  differential upload, TIC/TSC flush, multisample state), each sequence
  checked against Mesa and run on the card in phase 4. `g3d_init` leaves
  D3D's conventions (flat shading from the first vertex, z clipped to
  [0, 1], viewport transform off; `pushbuf/g3d.h:60-66`), which a
  client overrides.
- **The fixed-function generators take state, not D3D calls:**
  `struct ff_d3d_state` (`shader/frontend/keys.h:316`) is filled with
  `ff_state_set_rs`/`ff_state_set_tss` and turned into a vertex and a
  pixel key by `ff_build_keys` (`keys.h:360`; the HAL's call is
  `hal32/d3d/draw.c:1370`). The keys cover what the three games need:
  per-stage colour and alpha operations with arguments, vertex fog
  (linear, exp, exp2, range), table fog from depth, user clip planes,
  point size with distance scale, texture coordinate generation, the
  16-bpp dither (`keys.h:179-232`, `:239-277`).
- **The 3D class takes GL's own numbers** for comparison functions,
  blend factors and stencil operations (`ref/mesa/src/gallium/drivers/
  nouveau/nouveau_gldefs.h`: `SRC_ALPHA` 0x0302, `ONE_MINUS_SRC_ALPHA`
  0x0303, ...), has GL's ten primitive types including QUADS, QUAD_STRIP
  and POLYGON (`core/hw/nv50_3d.h:1380-1389`), a provoking-vertex switch
  (`:1521`), point smoothing (`:1484`) and a front-face method (`:1637`).
- **The texture path** of the HAL (`hal32/d3d/texture.c`): Mesa's
  miptree layout (`tile_mode` :130, `level_offset` :142), TIC entries
  (`tic_write` :281), sampler entries (`sampler` :547), uploads by a
  2D-engine copy from a linear staging area (`upload` :728). It is
  written against DirectDraw surfaces (`TEX`, `SURFREC`, `D3DCTX`).
- **Vsync and the frame limit** are one function,
  `nv50_flip_rule` (`core/settings.c:153`), fed by the driver tab's
  `vsync` and `fps_max`; `nv50_flip_lead` (`:204`) keeps the CPU at most
  two frames ahead. `SCANOUT_STATUS` gives the raster line and the take
  line.
- **Gamma:** on the native display path GDI's `SetDeviceGammaRamp`
  reaches `GAMMA_SET` (`docs/architecture.md` section 4, "Gamma"). The
  VBE path has no gamma.
- **Process death:** BOs handed over with `BO_OWN` are reclaimed at
  `Destroy_Process` (`core/owner.c:82`, `vxd/main.c:223`). Channels are
  never owned by a process (`docs/architecture.md` 2.4).
- **Escapes:** nv50.drv's `Control` answers `QUERYESCSUPPORT` for a
  fixed list (`drv16/control.c:48-72`); `OPENGL_GETINFO` (0x1101) is not
  in it.
- **Screen switches:** `SwitchToBgnd`/`SwitchToFgnd`
  (`drv16/scrsw.c:160`, `:183`) park and retake the display. On the VBE
  path the desktop starts at VRAM offset 0 (`api.h` `fb_offset`), inside
  the 256 KiB the VBIOS owns once the screen is in text mode (rule 6).
- **Reference sources present:** `ref/mesa` at b3dc6dc (27.0.0-devel)
  holds the nv50 Gallium driver (`src/gallium/drivers/nouveau/nv50`,
  14810 lines of C), its code generator (`.../codegen`, 40471 lines of
  C++), the WGL frontend with the ICD interface declarations
  (`src/gallium/frontends/wgl/gldrv.h`); `ref/reactos/dll/opengl/opengl32`
  holds an `OPENGL32.DLL` that loads ICDs (`icdload.c`, `icd.h`);
  `ref/vmdisp9x/control.c` answers `OPENGL_GETINFO` on Windows 9x;
  `ref/softgpu` packages a Mesa ICD for Windows 9x.

### 1.2 Not on record

No OpenGL program has run on this driver. No copy of Windows 98 SE's
`OPENGL32.DLL` is on the host; what it does is known from the references
above only (section 11). `docs/compat.md:724` lists Return to Castle
Wolfenstein as not tried.

## 2. How OpenGL reaches applications on Windows 98

### 2.1 The three ways

| Way | What it is | Verdict |
| --- | --- | --- |
| **ICD** | The system `OPENGL32.DLL` asks the display driver for a driver name (`ExtEscape(OPENGL_GETINFO)`), looks the name up in the registry, loads that DLL into the application and calls its `Drv*` exports; `gl*` calls go through a 336-entry table the ICD returns from `DrvSetContext` | **chosen** |
| Replacement `opengl32.dll` ("standalone", "minidriver") | A DLL with the `gl*` and `wgl*` exports, put into each game's directory or named in the game's driver cvar | rejected |
| MCD | Microsoft's software GL 1.1 pipeline with a driver that only rasterises | rejected |

**ICD, the facts** (all from the references; none seen in this VM):

- Windows 98 SE ships `OPENGL32.DLL`: SoftGPU installs "OpenGL 95" only
  "for versions without `opengl32.dll`" (`ref/softgpu/README.md:23`) and
  registers its ICD for 98/Me next to the system file.
- The escape: `QUERYESCSUPPORT` (8) with `OPENGL_GETINFO` (0x1101), then
  `OPENGL_GETINFO` itself with a 532-byte output buffer; the answer is
  `{ long Version = 2; long DriverVersion = 1; char name[] }`, the name
  in single bytes on Windows 9x (`ref/vmdisp9x/control.c:66-91`: a dump
  of NVIDIA's own driver answering `RIVATNT`, and the buffer size read
  from opengl32.dll; `:94-99`, `:220-246` the answer vmdisp9x gives).
- The registry: `HKLM\Software\Microsoft\Windows\CurrentVersion\
  OpenGLdrivers`, one string value per driver name holding the DLL's
  file name (`ref/vmdisp9x/vmdisp9x.inf:209-211`, `:292-294`;
  `control.c:164-166`).
- The exports an `OPENGL32.DLL` looks up (`ref/reactos/dll/opengl/
  opengl32/icdload.c:281-326`, declarations in `ref/mesa/src/gallium/
  frontends/wgl/gldrv.h:473-506`): `DrvValidateVersion`,
  `DrvSetCallbackProcs`, `DrvCopyContext`, `DrvCreateContext`,
  `DrvCreateLayerContext`, `DrvDeleteContext`, `DrvDescribeLayerPlane`,
  `DrvDescribePixelFormat`, `DrvGetLayerPaletteEntries`,
  `DrvGetProcAddress`, `DrvReleaseContext`, `DrvRealizeLayerPalette`,
  `DrvSetContext`, `DrvSetLayerPaletteEntries`, `DrvSetPixelFormat`,
  `DrvShareLists`, `DrvSwapBuffers`, `DrvSwapLayerBuffers`.
  `DrvSetContext(hdc, ctx, setproctable)` returns a `GLCLTPROCTABLE`:
  a count (336, `OPENGL_VERSION_110_ENTRIES`, `gldrv.h:31`) and the
  function pointers in the fixed order of `GLDISPATCHTABLE`
  (`gldrv.h:33-373`). Extension functions are handed out by
  `DrvGetProcAddress` and called directly.
- GDI's `ChoosePixelFormat`, `DescribePixelFormat`, `SetPixelFormat` and
  `SwapBuffers` end in the ICD's `DrvDescribePixelFormat`,
  `DrvSetPixelFormat` and `DrvSwapBuffers`; the system DLL appends its
  own software ("generic") formats after the ICD's.

**Why not a replacement DLL.** It would work for these three games (2.2)
but it is a second public face with 345 exports, it must be installed per
game, and with a driver named `opengl32` the games call GDI's
pixel-format functions, which reach whatever module is called OPENGL32
in the process: the replacement has to implement `wglChoosePixelFormat`
and friends the way GDI32 expects them, an interface nobody documents.
Every other OpenGL program on the machine would still get Microsoft's
software renderer. The ICD is the interface the system defines, one
install serves every program, and the games' own detection treats it as
hardware (2.2). Should G0 find that Windows 98 SE's `OPENGL32.DLL` cannot
load an ICD as described, the replacement DLL is the fallback, built from
the same `gl/` and `gl32/` with a different export file; the plan below
changes in step G2 only.

**Why not MCD.** MCD keeps transformation, lighting and clipping in
Microsoft's software pipeline and offers GL 1.1 without multitexture: no
hardware T&L on a card that has it, no `GL_ARB_multitexture` for Quake
III. Its Windows 9x form is not documented in any reference in `ref/`.

### 2.2 How each game finds its driver

Sources: section 14 (`tmp/glplan/src/<name>/repo/`, paths below relative
to that).

| Game | Driver cvar and default | How it loads | What "opengl32" in the name selects |
| --- | --- | --- | --- |
| Quake 2 | `gl_driver`, default `opengl32` (`ref_gl/gl_rmain.c:1014`); the video menu's "default OpenGL" sets the same (`win32/vid_menu.c:150`) | `LoadLibrary(dllname)`, bare name (`win32/qgl_win.c:3044`), then `GetProcAddress` for all of GL 1.1 and the `wgl*` functions (`:3400-3412`) | not a minidriver (`win32/glw_imp.c:435`): GDI's `ChoosePixelFormat`, `SetPixelFormat`, `DescribePixelFormat` (`:468-478`). It refuses only a renderer string of "gdi generic" without `gl_allow_software` (`:51-55`, `:480-491`) |
| Quake III Arena | `r_glDriver`, default `opengl32` (`code/cgame/tr_types.h:219`, `code/renderer/tr_init.c:860`) | builds a path into the system directory (`code/win32/win_qgl.c:3256-3259`) but calls `LoadLibrary(dllname)` with the bare name (`:3267`) | `GLDRV_ICD` (`code/win32/win_glimp.c:1178-1180`): GDI's `DescribePixelFormat` over every format (`:130-158`), formats with `PFD_GENERIC_FORMAT` rejected unless `r_allowSoftwareGL` (`:165-176`, `:291-300`); a format with neither generic flag is "hardware acceleration found" (`:303-310`) |
| Return to Castle Wolfenstein (single player and multiplayer) | `r_glDriver`, default `opengl32` (`src/renderer/tr_init.c:942`) | the same code as Quake III; `LoadLibrary(dllname)` (`src/win32/win_qgl.c:2933`) | the same |

So all three, as installed, load the system `OPENGL32.DLL` and take
whatever ICD it finds, and all three require the chosen pixel format to
be a non-generic one: exactly what an ICD's formats are. A bare
`LoadLibrary("opengl32")` searches the game's directory first, which is
why a replacement DLL dropped there would also be found; the plan does
not rely on it.

Mode changes: all three call `ChangeDisplaySettings(&dm, CDS_FULLSCREEN)`
before they create the window's context and `ChangeDisplaySettings(0, 0)`
after deleting it (Quake 2 `win32/glw_imp.c:214-281`, Quake III
`code/win32/win_glimp.c:843-932`, `:1531`). The driver sees an ordinary
desktop mode set through nv50.drv; OpenGL adds nothing to it.

## 3. Decision: a native GL 1.1 driver, not Mesa (departure from DESIGN.md)

DESIGN.md goal 7 says "an OpenGL ICD through Mesa's nv50 driver on the
same core". The ICD stays. Mesa as the implementation is dropped for
phase 8, for these reasons:

1. **The targets are fixed-function GL 1.1 with a handful of
   extensions** (section 5): no GLSL, no lighting, no display lists, no
   texture coordinate generation. Mesa's value is everything above that.
2. **Mesa's nv50 driver does not arrive alone.** It needs Gallium's
   auxiliary library, Mesa's GL state machine, the GLSL compiler and NIR,
   the C++ code generator (40471 lines, `ref/mesa/src/gallium/drivers/
   nouveau/codegen`) with a C++ runtime, the WGL frontend, and a winsys
   that today is libdrm's nouveau interface with kernel-side relocations
   (`ref/mesa/src/gallium/winsys/nouveau/drm`). The pinned tree is
   27.0.0-devel; Mesa for Windows 9x exists up to 25.1 only as an
   out-of-tree patch set with software and virtual-GPU drivers
   (`ref/softgpu/window.c:356`, `ref/softgpu/README.md:7`). A port is a
   new winsys over api.h plus that patch set carried forward plus the
   Meson/Python build beside `make win98`: a second code base larger
   than the whole driver, none of it testable with `make test`.
3. **Mesa would reuse nothing the project has proven** above the core:
   not the shader compiler (with its interpreter, its bit-exact simulator
   and 8110 fixed-function checks on the card), not `g3d`, not the
   measured hardware rules in `shader/backend/nv50/README.md`. Two
   compilers for one card means every hardware finding is applied twice.
4. **Rule 1 cannot be kept with Mesa.** Mesa's nv50 reports OpenGL 3.3
   with its whole extension list. "Caps follow passing tests" would need
   a conformance run of GL 3.3 inside the Windows 98 guest, or a filter
   that hides most of Mesa, which gives up what Mesa was chosen for.
5. **Hangs must be loud (rule 7) and faults must be diagnosable** in a
   system without a debugger. The native driver logs through the VxD's
   ring like every other part; Mesa's diagnostics assume a console.

What the native driver costs: OpenGL beyond the subset has to be written
when a program needs it (lighting, texture coordinate generation,
display lists, pixel rectangles, the other texture formats; step G12).
Programs that need GLSL or GL 2+ are out of reach; under Windows 98 that
is a small set.

What stays possible: the split in section 4 puts everything Windows asks
of an ICD (`gl32/`) on one side of a narrow interface (`gl/gl_drv.h`).
A Mesa port, if the owner ever wants full OpenGL, replaces `gl/` behind
that interface and keeps the ICD shell, the present path and the core
API additions of this plan.

Mesa remains the reference for every hardware method sequence (rule 5):
`nv50_state.c`, `nv50_state_validate.c`, `nv50_vbo.c`, `nv50_tex.c`,
`nv50_surface.c`, `nv50_formats.c`, `nouveau_gldefs.h`.

## 4. Architecture

```
 quake2.exe / quake3.exe / WolfSP.exe          (the game's process, private arena)
   |  LoadLibrary("opengl32")
   v
 OPENGL32.DLL (Windows 98 SE)  -- ExtEscape(OPENGL_GETINFO) --> nv50.drv: "NV50GL"
   |  registry OpenGLdrivers\NV50GL = nv50gl.dll
   |  Drv* exports, the 336-entry table, DrvGetProcAddress
   v
 nv50gl.dll   gl32/: ICD shell, pixel formats, drawables, swap, VxD handle
              gl/:   GL state, matrices, immediate mode, arrays, textures, draw path
              shader/ (fixed-function generators, NV50 backend), pushbuf/ (pb, g3d)
   |  DeviceIoControl (GET_INFO, BO_ALLOC, CHAN_CREATE, CHAN_OWN, SCREEN_GET, ...)
   |  + direct pushbuffer writes on its own channel
   v
 nv50core.vxd        (beside: nv50.drv's GDI channel, nv50hal.dll's DirectDraw channel)
```

### 4.1 Directories and toolchains

| Directory | Holds | Compilers | Runs in |
| --- | --- | --- | --- |
| `gl/` (new) | The GL implementation in portable C behind `gl/gl_drv.h` (create/destroy a context, bind it to a drawable description, the entry-point table, get-proc-address by name, present). No Windows header, no OS call: memory, logging, buffer objects, the channel and time come through a small hook table (`gl/gl_os.h`) | GCC (host tests, the Linux card runner), MinGW (into nv50gl.dll). 32-bit and 64-bit clean on the host. Not Open Watcom: rule 2 names `core/` and `shader/`; `gl/` follows `pushbuf/g3d.h`, which is for 32-bit flat clients only | Linux tests, Win98 ring 3 |
| `gl/tests/` | Host unit tests (`make test`) and the scene list shared by the card runner and the guest test | GCC | Linux |
| `gl32/` (new) | `nv50gl.dll`: `Drv*`, pixel formats, drawables, the swap, the hooks of `gl_os.h` over the VxD, the generated table glue, `nv50gl.def` | MinGW i686, `-march=pentium4 -msse2` like the HAL, no CRT (the HAL's `hal32/crt.c` pieces moved to a shared place or copied with a provenance line; decided in G2 by which keeps the HAL's object files unchanged) | Win98, the game's process |
| `tools/linux/` | `gl-gpu`: `gl/` linked with the in-process core over VFIO, as `shader-gpu` is | GCC | Linux, `make hw-test` |
| `tools/win98/gltest`, `glprobe` | The guest conformance test and the G0 probe | MinGW, no CRT, `common/tlog.h` | Win98 |
| `tools/gen/gldispatch.py` + `gl/gen/` | The generator of the 336-entry table in `GLDISPATCHTABLE` order, the `.def`, the stubs; its input (the ordered name and signature list, taken from `ref/mesa/.../gldrv.h` and checked against `ref/reactos/dll/opengl/opengl32/glfuncs.h`) is committed with the output (rule 4); `make gen-check` compares against `ref/` | Python | build |

nv50gl.dll is an ordinary DLL: private data per process, its own import
table per process, so it may import GDI32 and USER32 and keep heap
memory across calls. It links its own copies of `shader/` and `pushbuf/`.
Size estimate: the HAL with the compiler is the yardstick; nothing here
adds a dependency.

### 4.2 What is shared with the Direct3D HAL, and how

Shared as **source linked into both DLLs**, never as state at run time:

| Shared | Use in GL |
| --- | --- |
| `pushbuf/pb.c`, `pb_nv50.c` | the channel's pushbuffer, `pb_kick`, the `REF_CNT` fence at every kick (`pushbuf/pb.h:201`) |
| `pushbuf/g3d.c` | init, targets, depth buffer, clears, programs and linkage, constant buffers (`g3d_cb_update`), TIC/TSC flush, multisample state |
| `shader/` (`sh_build_ffvs`/`ffps`, the NV50 backend, `ffconst.h`) | every GL draw runs a generated fixed-function program pair; GL state is translated into `struct ff_d3d_state` by one file, `gl/ffmap.c` (4.5) |
| `core/settings.c` (`nv50_flip_rule`, `nv50_flip_lead`) | swap interval, the tab's vsync and frame limit, frames ahead |
| `core/msaa.h` | forced FSAA on the back buffer (step G11) |
| `hal32/d3d/idx.h`, `vtx.h` (header-only, SSE2) | index scans and vertex copies |
| `hal32/seh.h` (the portable part of item 12's frame) | a logging frame around the `Drv*` entries (4.8) |
| Texture layout and entries | step G3 moves the D3D-independent parts of `hal32/d3d/texture.c` (`tile_mode`, the level offsets, the TIC entry, the TSC entry from filter/wrap/LOD values) into `pushbuf/g3d_tex.{c,h}` and makes the HAL call them. Gate for that move: `hal32/tests`, then `d3dtest`, `d3d8test` 0 failures in the VM with an unchanged 3DMark2001 SE score. If the move disturbs the HAL, G3 copies the functions into `gl/` with a provenance comment instead, and the HAL stays as it is |

**Not shared:** `hal32/d3d/draw.c`, `dp2.c`, `tnl.c`, `shadow.c`,
`hw.c`, `surface.c`, `flip.c`. They are written against DirectDraw
surfaces, the DP2 token stream and the shared-arena rules; GL's
equivalents in `gl/` are smaller because GL has no linear twin of every
surface, no Lock, no handle tables across processes.

**The HAL lock (item 11) is not used.** It protects the shared-arena
state and the one DirectDraw channel. The ICD has neither: its channel,
buffers and state belong to one process. Inside a process one critical
section serialises the threads that use GL (4.7).

**The fault frame (item 12) is not needed for survival.** A fault in a
HAL callback used to hang Windows because the runtime's locks were held.
A fault inside nv50gl.dll happens in the game's own thread with no
cross-process lock held: the game gets Windows' own fault dialog and
dies, the VxD reclaims its buffers and channel (4.6). Whether
`OPENGL32.DLL` calls the ICD with the Win16 lock held is **unverified**
(G2 logs it with the HAL lock's census method, `_ConfirmWin16Lock`,
`docs/plans/hal-lock-plan.md` step 8);
if it does, a fault is still confined to the process, but the ICD must
not block for long inside an entry.

### 4.3 The channel, the buffers, the 3D context

- One channel per process that uses GL, created at the first
  `DrvCreateContext`: `CHAN_CREATE` with a new client type
  `NV50_CLIENT_GL` (5), a 1 MiB pushbuffer and 2048 IB entries. All GL
  contexts of the process draw on it; a context switch marks all state
  dirty (as the HAL's contexts share the DirectDraw channel).
- The context's fixed buffers as `struct g3d_bufs` wants them (code, TLS,
  stack, TIC/TSC, constant buffers), a vertex ring (16 MiB in four
  segments, each guarded by the fence of its last use, the HAL's scheme),
  a linear staging buffer for texture uploads and read-backs.
- Per drawable (a window with a pixel format): a block-linear colour
  buffer in the desktop's format (X8R8G8B8 or A8R8G8B8 at 32 bpp,
  R5G6B5 at 16 bpp) and a block-linear Z32_FLOAT buffer with 8-bit
  stencil (kind 0x60; the owner's rule that Z is always float,
  `docs/roadmap.md`). Both are sized to the client area and reallocated
  when it changes. There is no front buffer of the ICD's own.
- Every BO is handed to the process with `BO_OWN`.
- Fences: `pb_ref` at every kick; waits poll the control page for 2 s,
  then issue the 50 ms `FENCE_WAIT` that makes the core write its hang
  dump, log, and mark the context lost: every later entry returns at
  once, `DrvSwapBuffers` fails (rule 7; the HAL's `chan_wait`).
- Kicks: at `DrvSwapBuffers`, `glFinish`, `glFlush`, `glReadPixels`,
  when the pushbuffer or a ring segment fills.

### 4.4 Core API additions (rule 3)

All are appended calls or values; no layout changes, so
`NV50CORE_API_VERSION` stays 9 and an older VxD answers
`ERROR_NOT_SUPPORTED`. The ICD requires all of them and offers no pixel
format without them (the system then falls back to its software
renderer).

| Addition | What | Why |
| --- | --- | --- |
| `NV50_CLIENT_GL = 5` | client type for the log and the hang dump | which channel hung |
| `CHAN_OWN` (0x0022) | hand a channel to the calling process; at `Destroy_Process` the core kills and destroys it before the process's BOs are reaped | a game that crashes must not leak one of 31 channels and the buffers the channel pins |
| `SCREEN_GET` (0x004D) | a generation number, the desktop's geometry, format, `fb_offset`, whether the screen is Windows' (foreground) and whether a native mode is up | the swap must know where and whether to copy (4.6) without trusting a value read earlier |
| `SCREEN_SET` (0x004E), from nv50.drv | nv50.drv reports foreground/background at `SwitchToFgnd`/`SwitchToBgnd` and after every mode set on the VBE path; bumps the generation | on the VBE path the VxD does not learn of a full-screen DOS box otherwise |

`core/tests` get a test for channel ownership (create, own, release all,
slot free, BOs reaped); `tools/gen/abi_layout.py` covers the new structs.

### 4.5 From GL state to the hardware

| GL | Becomes |
| --- | --- |
| MODELVIEW and PROJECTION stacks (depth 32 and 2, GL 1.1's minimum; TEXTURE stack: identity only until G12) | CPU matrices; the product goes into the fixed-function vertex constants as world·view = modelview, projection = a fixed matrix that maps GL's clip z in [-w, w] to [0, w] times the projection. The viewport transform flips y (GL's origin is the lower left; the back buffer is stored top-down like the screen), so the front-face sense and the scissor's y are flipped with it |
| `glBegin`/`glEnd` | vertices are assembled into one fixed layout (position 4 floats, colour 4 bytes, two 2-float texture coordinates; 36 bytes) and appended to the vertex ring; the vertex arrays for that layout stay bound, so a primitive costs the begin, a first/count pair and the end. GL's primitive types go to the hardware unchanged (`VERTEX_BEGIN_GL`), provoking vertex last |
| `glVertexPointer`/`glColorPointer`/`glTexCoordPointer`/`glDrawElements`/`glArrayElement` | the index range is scanned (`idx.h`), the vertices used are copied per array into the ring, one hardware vertex array per attribute at the client's own format (3 floats, 4 unsigned bytes in RGBA order, 2 floats), indices inline. Between `glLockArraysEXT` and `glUnlockArraysEXT` the copy of an array whose pointer and stride did not change is reused across draws (Quake III's multi-pass shaders draw the same positions several times) |
| Texture environment per unit (`GL_MODULATE`, `GL_REPLACE`, `GL_DECAL`, `GL_ADD`; `GL_BLEND` in G12) with the bound texture's base format | `gl/ffmap.c` writes D3D-style stage operations into `struct ff_d3d_state` following GL 1.1's table 3.11: e.g. MODULATE = `MODULATE(TEXTURE, CURRENT)` for colour and alpha; REPLACE on an RGB texture = `SELECTARG1(TEXTURE)` for colour, `SELECTARG2(CURRENT)` for alpha; DECAL = `BLENDTEXTUREALPHA` for colour, current alpha; ADD = `ADD` for colour, `MODULATE` for alpha. The pixel key and the cached program follow |
| Fog (`GL_LINEAR`, `GL_EXP`, `GL_EXP2`; colour, density, start, end) | the generators' table fog on eye depth (w), per pixel; with `GL_NV_fog_distance`'s `GL_EYE_RADIAL_NV` the vertex range fog |
| `glClipPlane` | the plane is transformed by the inverse modelview at the call, as GL defines, and goes into the generators' clip-plane constants |
| Alpha test, blending, depth test and mask, depth range, stencil, colour mask, culling, polygon mode, polygon offset, scissor, shade model, line width, point size | 3D-class state through new emitters in `gl/hwstate.c`, each checked against Mesa's `nv50_state.c` (rule 5). Comparison functions, blend factors and stencil operations pass GL's values through |
| Textures | `glTexImage2D` allocates the whole mip chain at level 0 (Mesa's layout) and uploads a level through the staging buffer and a 2D-engine copy; `GL_RGBA`/`GL_RGB` unsigned bytes are stored as R8G8B8A8 (RGB with alpha read as one) whatever sized internal format was asked, which GL allows; `glTexSubImage2D` the same for a rectangle. Texture names are the application's own numbers (none of the three games calls `glGenTextures`): a hash table from name to object. A texture that is not complete by GL's rules samples as if its unit were off |
| `GL_CLAMP` | hardware clamp-to-edge by default: the three games use `GL_CLAMP` for sky boxes and 2D pictures and expect no border colour bleeding in (the behaviour of the drivers they were written on). GL 1.1's letter (the border colour blended in at the edge) under the registry switch `GlClampSpec` = 1. A deliberate deviation, listed for the owner (D3) |
| `glReadPixels` | kick, a 2D-engine copy of the rectangle into the linear staging buffer, wait for the fence, the CPU converts and flips (pack alignment 4 by default). Colour first; depth and stencil in G9 |
| `glDrawBuffer(GL_FRONT)` | accepted; drawing goes to the back buffer and `glFlush`/`glFinish` present it. `GL_BACK_LEFT`/`GL_BACK_RIGHT` are the back buffer (no stereo formats are offered) |
| `GL_DITHER` (on by default in GL) | at 16 bpp the generators' ordered dither, as Direct3D's `DITHERENABLE`; nothing at 32 bpp |

The program cache, the constant upload and the TIC/TSC handling follow
`hal32/d3d/draw.c` and `texture.c` in structure (hash of the key bytes,
reset as a whole after a channel wait, differential constant upload).

### 4.6 Presenting, windows, modes, coexistence

**`DrvSwapBuffers(hdc)`:**

1. `WindowFromDC`, the client rectangle in screen coordinates, the
   visible region (`GetRandomRgn(hdc, rgn, SYSRGN)`; which coordinates
   Windows 98 returns and whether the call is usable there is
   **unverified**, G0; the fallback is the client rectangle clipped to
   the screen while the window is the foreground window, and no copy
   otherwise).
2. `SCREEN_GET`. If the screen is not Windows' (a full-screen DOS box,
   the Ctrl+Alt+Del screen), or no mode is up, or the desktop's depth is
   not the drawable's: nothing is copied, the frame is dropped, the call
   succeeds. If the generation changed: the drawable's size and the
   target are taken again.
3. The swap rule (`nv50_flip_rule` with the application's swap interval
   as `app_interval`/`app_novsync`): with vsync, wait for the take line
   (`SCANOUT_STATUS`, polling with `Sleep(0)`), then copy; the copy of a
   whole 1024x768 screen is a fraction of a millisecond on this engine,
   so it ends inside the blank. Without vsync: copy at once.
4. The copy: for every rectangle of the visible region one 2D-engine
   blit from the back buffer (block-linear source) to the desktop
   (pitch-linear, `fb_gpu + fb_offset`), on the GL channel after the
   frame's 3D work, so they are in order without a fence. With forced
   FSAA (G11) the blit is the bilinear resolve of `hal32/d3d/shadow.c`.
5. Kick with `REF_CNT`; then wait for the fence of the swap two before
   this one (`nv50_flip_lead`): at most two frames ahead.

Why a copy and not a flip: flips need the back buffer inside the scanout
window, which the HAL's flip chains own ("one chain at a time"), and a
way back to GDI's surface when the game loses the screen; windowed GL
needs the copy anyway. One path for both keeps phase 8 small. A copy of
3 MiB a frame is far below what limits these games. Flips are an
optimisation for after gate 8.5, if a measurement asks for it.

**GDI alongside.** The ICD writes only inside its window's visible
region; GDI writes outside it (or into it, e.g. an erase, which the next
frame covers). The two channels need no order between them. The DIB
engine's CPU access waits for the GDI channel only; a GL copy still in
flight under a CPU read of the same pixels is a stale read of a game
window, harmless. On the VBE path the mouse cursor is drawn into the
framebuffer by the DIB engine and a swap over it erases it until it
moves: accepted (games hide or capture the cursor; the native path has
the hardware cursor).

**Mode changes.** `ChangeDisplaySettings` is nv50.drv's ordinary mode
set. The games create their window and context after it; a drawable that
outlives a mode set notices the new generation at its next swap or
`DrvSetContext`. A depth change under a live drawable drops its frames
(logged once) until the context is made anew.

**DirectDraw and Direct3D alongside.** Separate channels, separate
PGRAPH contexts; PFIFO switches between them (1.1). A full-screen
DirectDraw flip chain shows a buffer other than GDI's surface; a GL swap
then writes into GDI's surface, invisible until DirectDraw flips back.
Both VRAM users allocate from the same heap; the HAL's budgets count
only its own.

**DOS boxes.** Windowed: nothing changes. Full screen: step 2 above
drops the frames; this is what keeps rule 6 on the VBE path, where the
desktop sits at VRAM offset 0. The 3D work into the ICD's own buffers
goes on.

**Gamma.** Quake III and Wolfenstein use GDI's `SetDeviceGammaRamp`
when `WGL_3DFX_gamma_control` is absent (`code/win32/win_gamma.c:59-75`,
`:186`), which reaches `GAMMA_SET` on the native path. The 3dfx
extension is not offered. On the VBE path the games fall back to their
own brightness scaling. The VxD already restores the identity ramp when
a process that owned buffers dies.

**Driver tab.** `vsync`, `fps_max`, `aniso` and (G11) `fsaa` apply to GL
through `SETTINGS_GET`, read at context creation and at most every
250 ms, as the HAL does.

### 4.7 Contexts, threads, the entry points

- `DrvCreateContext` makes a `gl` context; `DrvSetContext` binds it to
  the drawable of the DC's window and returns the table;
  `DrvReleaseContext` kicks and unbinds; `DrvShareLists` joins two
  contexts' texture name tables; `DrvCopyContext` and the layer-plane
  exports answer failure (no overlay planes).
- The current context: a process-wide pointer while only one thread has
  ever made a context current, a TLS slot otherwise. The generator emits
  both sets of entry points; `DrvSetContext` returns the second table
  from the moment a second thread appears. The three games render from
  one thread (`r_smp` defaults to 0 on one processor).
- One critical section per process around channel use when more than one
  thread draws.
- Every one of the 336 table entries exists. Entries outside the
  implemented set are generated stubs: `GL_INVALID_OPERATION`, and one
  log line per entry and process (`gl: glLightfv not implemented`), so a
  program that needs more says so in `NVLOG.TXT` (hangs and gaps must be
  loud).
- `glGetString`: `GL_VENDOR` "nvlegacy", `GL_RENDERER` "nvlegacy GeForce
  GTS 250 (NV92)", `GL_VERSION` "1.1.0" followed by the driver's build
  id. None of the games' renderer-name checks matches (Quake 2
  `ref_gl/gl_rmain.c:1168-1190`, Quake III `code/win32/win_glimp.c:
  1398-1457`), which is the generic path in all three. The extension
  string stays below 256 bytes.

### 4.8 Faults and logging

- Logging through the VxD's `LOG_WRITE` like the tools
  (`tools/win98/common/tlog.h`): prefix `gl:`.
- The `Drv*` entries run inside the logging frame of `hal32/seh.h`: a
  fault is logged (entry, pid, EIP as `nv50gl+offset`, registers) and
  then **passed on** to the game's own handling; nothing is answered or
  unwound. The link map (`-Wl,-Map`) turns the offset into a function.
- The `gl*` entries have no frame in release builds (a frame costs
  about 4 ns an entry, `docs/plans/seh-plan.md`; `glVertex3f` runs
  hundreds of thousands of times a frame in Quake 2). A build switch
  `GLSEH=1` generates framed entries for hunting a fault.
- Registry switches under `HKLM\Software\nvlegacy\nv50`, read at the
  first context: `GlOff` (offer no pixel formats: the system's software
  renderer takes over, the A/B for "is it our driver"), `GlLog` (state
  dumps per frame), `GlClampSpec`, `GlExtOff` (a string of extension
  names not to report, for testing the games' fallback paths).

## 5. The GL subset, from the games' sources

Method: every `qgl*`/`qwgl*` call in the renderer and the Windows glue of
each game (`grep` for calls, then the uses through function pointers by
hand); the lists are in `tmp/glplan/work/*.calls`. Quake III and
Wolfenstein fill a table of all GL 1.1 functions with `GetProcAddress`
and call only these.

### 5.1 Entry points

**All three games (46):** AlphaFunc, Begin, BindTexture, BlendFunc,
Clear, ClearColor, Color3f, Color4f, Color4ubv, ColorPointer, CullFace,
DeleteTextures, DepthFunc, DepthMask, DepthRange, Disable, DrawBuffer,
Enable, EnableClientState, End, Finish, GetError, GetString,
LoadIdentity, LoadMatrixf, LockArraysEXT, MatrixMode, Ortho,
PolygonMode, PopMatrix, PushMatrix, ReadPixels, Scissor, ShadeModel,
TexCoord2f, TexEnvf, TexImage2D, TexParameterf, TexSubImage2D,
Translatef, UnlockArraysEXT, Vertex2f, Vertex3f, Vertex3fv,
VertexPointer, Viewport.

**Quake 2 adds (13):** ArrayElement, Color3fv, Color4fv, Frustum,
GetFloatv (`GL_MODELVIEW_MATRIX`), PointSize, Rotatef, Scalef; with
extensions ColorTableEXT, MTexCoord2fSGIS, SelectTextureSGIS,
PointParameterfEXT, PointParameterfvEXT.

**Quake III adds (20):** ActiveTextureARB, ClientActiveTextureARB,
MultiTexCoord2fARB, ArrayElement (through a pointer,
`code/renderer/tr_shade.c:187`), CallList (a surface type no map uses,
`tr_surface.c:1196`), ClearDepth, ClearStencil, ClipPlane, ColorMask,
DisableClientState, DrawElements (`GL_UNSIGNED_INT` indices),
GetIntegerv (`GL_MAX_TEXTURE_SIZE`, `GL_MAX_ACTIVE_TEXTURES_ARB`),
LineWidth, PolygonOffset, StencilFunc, StencilMask, StencilOp,
TexCoord2fv, TexCoordPointer, TexParameterfv
(`GL_TEXTURE_BORDER_COLOR`).

**Wolfenstein adds to Quake III (8):** Fogf, Fogfv, Fogi, Hint
(`GL_FOG_HINT`), Color3fv, GetFloatv, NormalPointer and
PNTrianglesiATI (both only with `GL_ATI_pn_triangles`, single player).

**WGL, through OPENGL32.DLL and GDI32:** CreateContext, DeleteContext,
MakeCurrent, GetProcAddress, SwapBuffers; ChoosePixelFormat,
DescribePixelFormat, SetPixelFormat (GDI's for a driver named
`opengl32`); `wglSwapIntervalEXT`; `wglGet/SetDeviceGammaRamp3DFX` only
with the 3dfx extension.

**Values used.** Enables: ALPHA_TEST, BLEND, CULL_FACE, DEPTH_TEST,
SCISSOR_TEST, TEXTURE_2D (all three); POINT_SMOOTH (Quake 2);
CLIP_PLANE0, POLYGON_OFFSET_FILL, STENCIL_TEST (Quake III, Wolfenstein);
FOG (Wolfenstein). Primitives: POINTS, LINES, LINE_STRIP, TRIANGLES,
TRIANGLE_STRIP, TRIANGLE_FAN, QUADS, POLYGON. Texture environment:
MODULATE, REPLACE (all), DECAL, ADD (Quake III, Wolfenstein). Blend
factors: ZERO, ONE, SRC_COLOR, ONE_MINUS_SRC_COLOR, SRC_ALPHA,
ONE_MINUS_SRC_ALPHA, DST_COLOR, ONE_MINUS_DST_COLOR, DST_ALPHA,
ONE_MINUS_DST_ALPHA, SRC_ALPHA_SATURATE. Filters: all six; wrap REPEAT
and CLAMP. Texture data: `GL_RGBA`/`GL_UNSIGNED_BYTE` (and `GL_RGB` for
read-back); internal formats 3, 4, RGB, RGBA, RGB5, RGB8, RGBA4, RGBA8,
RGB5_A1, RGB4, RGBA2, R3_G3_B2 (Quake 2's `gl_texture*mode` choices),
and with their extensions `GL_RGB4_S3TC`,
`GL_COMPRESSED_RGBA_S3TC_DXT5_EXT`, `GL_COLOR_INDEX8_EXT`; Quake 2's
`gl_monolightmap` (off by default) uses ALPHA, LUMINANCE8, INTENSITY8.
Stencil: KEEP, INCR, DECR with ALWAYS, EQUAL, NOTEQUAL. Read-back:
`GL_RGB`/`GL_RGBA` bytes (screenshots), `GL_DEPTH_COMPONENT` floats one
pixel at a time (Quake III's flares, `r_flares` 0 by default),
`GL_STENCIL_INDEX` (`r_measureOverdraw`, a developer cvar).

**Not called by any of them:** lighting and materials, normals outside
the ATI extension, texture coordinate generation, the texture matrix,
display list creation, `glGenTextures`, pixel store and transfer state,
`glDrawPixels`/`glCopyPixels`/`glBitmap`, the accumulation buffer,
evaluators, selection and feedback, attribute stacks, edge flags,
colour-index mode, 1D textures, `glDrawArrays`.

### 5.2 Extensions each game looks for

| Extension | Game (where) | What it changes | Without it | Plan |
| --- | --- | --- | --- | --- |
| `GL_ARB_multitexture` | Quake III (`code/win32/win_glimp.c:1027-1059`), Wolfenstein (`src/win32/win_glimp.c:958`) | lightmapped surfaces and two-texture shader stages drawn in one pass with unit 1's environment (MODULATE, ADD or DECAL); needs at least 2 units | every stage its own pass | offer, 2 units, at gate 8.3 |
| `GL_EXT_compiled_vertex_array` | all three (Quake 2 `ref_gl/gl_rmain.c:1247`; Quake III `:1065`; Wolfenstein `:987`) | Quake III/Wolfenstein: `glDrawElements` instead of strips built with `glArrayElement` (`tr_shade.c:166-178`); Quake 2: only with `gl_vertex_arrays` 1 (off) | Quake III draws strips through `glArrayElement` | offer at 8.3; not reported at 8.1 |
| `GL_EXT_texture_env_add` | Quake III (`:993`), Wolfenstein (`:933`) | `GL_ADD` as unit 1's environment for additive two-texture stages | two passes | offer at 8.3 |
| `WGL_EXT_swap_control` | Quake 2 looks in `GL_EXTENSIONS` (`gl_rmain.c:1259`); Quake III and Wolfenstein ask `wglGetProcAddress("wglSwapIntervalEXT")` (`:1012`, `:948`) | `gl_swapinterval`/`r_swapInterval` reach the driver | the tab's vsync setting alone decides | offer at 8.2 (in the GL string and by address) |
| `GL_SGIS_multitexture` | Quake 2 (`gl_rmain.c:1305-1311`) | world surfaces with their lightmap in one pass (`glSelectTextureSGIS`, `glMTexCoord2fSGIS`, `GL_TEXTURE0_SGIS`) | two passes, dynamic lightmaps uploaded in a batch | optional, after 8.3, as aliases of the ARB implementation where `SelectTexture` sets both the server and the client unit |
| `GL_EXT_point_parameters` | Quake 2 (`gl_rmain.c:1269`, used at `:469`) | particles as attenuated, smoothed `GL_POINTS` | particles as textured triangles (the classic look) | optional, after 8.3; maps to the generators' point scale |
| `GL_EXT_texture_filter_anisotropic` | Wolfenstein single player (`:1055`; cvar default 0) | `GL_TEXTURE_MAX_ANISOTROPY_EXT` per texture | the tab's `aniso` setting | offer at 8.4 |
| `GL_NV_fog_distance` | Wolfenstein (`:1078`; cvar default 1; used `src/renderer/tr_main.c:144`) | fog by radial eye distance instead of depth | fog by depth (thinner at the screen's edges) | offer at 8.4 if range fog passes its test, else leave out |
| `GL_EXT_texture_compression_s3tc`, `GL_S3_s3tc` | Wolfenstein (`:902`, `:913`; cvar default 1), Quake III (`:973`; cvar default 0) | the game passes **uncompressed** texels with a compressed internal format: the driver has to encode DXT | uncompressed textures | **not offered**: an encoder in the driver slows level loads and lowers quality for memory this card has to spare. Reconsidered only on a measured need |
| `GL_EXT_paletted_texture` + `GL_EXT_shared_texture_palette` | Quake 2 (`:1287`) | 8-bit textures with one palette | RGBA textures | not offered (no palettized textures in the hardware path) |
| `GL_ATI_pn_triangles` | Wolfenstein single player (`:1033`; cvar default 0) | curved-surface tessellation | none | not offered |
| `WGL_3DFX_gamma_control` | Quake III (`:1090`), Wolfenstein (`:1006`) | gamma through the GL driver | GDI's `SetDeviceGammaRamp` (4.6) | not offered |

## 6. Rule 1 for OpenGL

**The rule.** `nv50gl.dll` reports an extension name (in `GL_EXTENSIONS`
or through `DrvGetProcAddress`), a pixel format, and a limit
(`GL_MAX_TEXTURE_SIZE`, `GL_MAX_ACTIVE_TEXTURES_ARB`, the maximum
anisotropy, the point size range) only when a named `gltest` case passes
on the card. The tables that carry them live in one file,
`gl/caps.c`, as the D3D caps live in `hal32/d3d/init.c`; each row names
its test. A row that needs a confirmation in the guest lands in its own
commit after it. GL 1.1's core cannot be hidden behind a cap: what is
not implemented is a stub that logs (4.7), listed in
`docs/open-points.md`, and the version string stays "1.1.0".

**Pixel formats.** Offered only at 16 and 32 bpp desktops (at 8 bpp the
ICD offers none and the system's software renderer serves the DC). All
are `PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER`, RGBA,
no generic flag, colour bits of the desktop:

| # | Colour | Alpha | Depth | Stencil | Needed by | Test |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | desktop | 8 at 32 bpp, 0 at 16 | 24 | 8 | Quake III and Wolfenstein at 32 bpp (`r_stencilbits` 8), Quake 2 (asks 24/32/0, takes the nearest) | `gltest pf`: depth test, stencil counting, destination alpha blending |
| 2 | desktop | as 1 | 24 | 0 | games asking for no stencil | `gltest pf` |
| 3 | desktop | as 1 | 16 | 0 | Quake III at 16 bpp (`r_depthbits` 0 gives 16) | `gltest pf` |

All three are the same buffers underneath (Z32_FLOAT with stencil); the
descriptors differ so that GDI's `ChoosePixelFormat` and Quake III's own
scoring find an exact match. Which format GDI's chooser picks for
Quake 2's request is checked in G0/G2, not assumed.

**The tests.**

| Test | Where | What |
| --- | --- | --- |
| `gl/tests/test_*.c` (`make test`) | host | matrix stacks and the clip-z and y-flip matrices; the state tracker and its dirty groups; `ffmap`: every environment mode times every base format against a reference function written from GL 1.1's table, independent of `ffmap`; immediate-mode assembly for all ten primitive types; index range scans; texel conversion and pack/unpack alignment; texture completeness; the name hash; the generated table's order against the committed input; the extension string built from `caps.c` |
| `gl/tests/scenes.c` | shared | the conformance scenes, written against the GL API only, each drawing a small picture and probing pixels against values computed by the scene |
| `gl-gpu` (`make hw-test`) | Linux, the card | `scenes.c` through `gl/` and the in-process core, read back with `glReadPixels`. Windows 98 receives only code that passed here |
| `gltest` (`tools/win98`) | the guest | `scenes.c` through the real path (GDI, `OPENGL32.DLL`, the ICD) in a window, plus the WGL cases: the pixel format list and `ChoosePixelFormat`'s picks, two contexts, share lists, a second thread, resize, a swap under a covering window, a mode change under a live context, swap interval timing, `GlOff`. Output per `docs/testing.md` 3.1: `gltest: ok/FAIL <what>`, last line `gltest: done: N failure(s)` |

Scene groups, each a `gltest` subcommand and the test a `caps.c` row
names: `basic` (clear, viewport, scissor, the ten primitives, winding
and culling after the y flip, flat shading's provoking vertex, colour
formats), `xform` (frustum, ortho, the stacks, depth range, polygon
offset), `raster` (alpha test, every blend factor pair the games use,
depth functions, colour mask, stencil), `tex` (formats, the six filters,
mip levels, REPEAT and CLAMP, sub-image updates, incomplete textures,
environment modes by base format, texture names without `glGenTextures`,
sizes up to the reported maximum), `arrays` (the array formats,
`glDrawElements`, `glArrayElement`), `read` (colour read-back, alignment,
the y flip), `mtex` (`GL_ARB_multitexture` with 2 units, every
environment pair), `envadd`, `cva` (results equal with and without the
lock; arrays changed under the lock that the extension allows to
change), `fog` (three modes against the formula at several depths),
`clip` (a user clip plane under a rotated modelview), `points`,
`aniso`, `fogdist`, `sgismtex`, `pf`, `swap`.

**The games as gates.** Each game runs its timedemo with its default
configuration, then with each offered extension switched off through the
game's own cvar (`gl_ext_*`, `r_ext_*`): both paths must complete, and
the owner compares the picture with the reference (below). The log must
hold no `gl: ... not implemented`, no `FAULT`, no fence timeout.
References for the eye: the same demo with `GlOff` = 1 on Microsoft's
software renderer where the game allows it (`gl_allow_software`,
`r_allowSoftwareGL`), and screenshots from a known-good machine if the
owner has one.

## 7. Phases and gates (for `docs/roadmap.md`, phase 8)

Phase 8 starts when the stabilisation track's remaining items are done
(owner, 2026-11-14; `docs/open-points.md` section 2). Each gate is
recorded in `docs/hw/STATUS.md` with its evidence and signed off by the
owner; work on a gate's steps does not start before the previous gate is
recorded.

| Gate | Work | Exit criterion | Evidence |
| --- | --- | --- | --- |
| **8.0** Foundations | G0-G4: the probe, the Linux triangle, the ICD shell, the core additions | `gltest basic xform raster read pf` 0 failures in the VM; `gl-gpu` the same scenes on the card; `d3dtest`, `d3d8test`, `ddtest` unchanged; a crashed `gltest crash` leaves no channel and no BO behind (`BO_STATS`, channel count in the log) | the tests' logs, the `glprobe` log |
| **8.1** Quake 2 in a window | G5, G6: immediate mode, textures, single texturing | Quake 2 with `vid_fullscreen 0`, no extension reported, plays `demo1` to the end with `timedemo 1` at 640x480 and 1024x768 on a 32-bpp and a 16-bpp desktop; the window can be moved, covered and uncovered; `gltest tex` 0 failures; the owner's eyes on the picture | console output (fps), screenshots (`capshot`), the log |
| **8.2** Full screen | G7: mode changes, swap control, gamma, Alt+Tab, DOS box | Quake 2 full screen at every mode in its menu the display offers, in and out ten times; `gl_swapinterval` 0 and 1 give uncapped and refresh-rate frame rates; Alt+Tab and back; a full-screen DOS box during a game window drops frames and comes back; `gltest swap` 0 failures | as 8.1, plus the frame rates |
| **8.3** Quake III Arena | G8, G9: arrays, multitexture, stencil, clip planes, depth read-back | `timedemo 1; demo four` (the full game; `demo001` in the demo version) completes at 1024x768x32 with default settings, again with `r_ext_multitexture 0`, `r_ext_compiled_vertex_array 0`, `r_primitives 1` and `3`, `cg_shadows 2`, `r_flares 1`; a map with a portal and a mirror (q3dm0) looks right; `gltest arrays mtex envadd cva clip` 0 failures | console fps for each run, screenshots, the log |
| **8.4** Return to Castle Wolfenstein | G10: fog, anisotropy, the fog-distance decision | the single-player game starts, plays the intro and the first level; the multiplayer `timedemo 1; demo checkpoint` completes at 1024x768x32; `gltest fog aniso` (and `fogdist` if offered) 0 failures | as 8.3 |
| **8.5** Bare metal and soak | G13 | the three timedemos on the i3 540 PC; 30 minutes of each game without a log line of the kinds above; 3DMark2001 SE within its run-to-run spread of the score before phase 8 (the HAL is unchanged or its move in G3 is free) | the i3's log, the scores |

Optional steps between 8.4 and 8.5, each with its own small gate and no
effect on the phase's exit: G11 forced FSAA, G12 the rest of GL 1.1 as
programs ask for it, `GL_SGIS_multitexture` and
`GL_EXT_point_parameters` for Quake 2.

## 8. Steps

Each step is one or a few commits (`p8: gl: ...`), each with its check.
G0 and G1 decide: if either fails, stop and write what was seen into
this plan before going on.

| # | Step | Check |
| --- | --- | --- |
| G0 | `tools/win98/glprobe`: a read-only tool that needs no driver change. It reports `OPENGL32.DLL`'s version resource and whether it holds the strings `OpenGLdrivers` and `DrvSetContext`; calls `ExtEscape(QUERYESCSUPPORT, 0x1101)` (expected 0 today); lists the pixel formats GDI describes for a window DC with their flags; creates a context on the generic format and prints the three strings; calls `GetRandomRgn(hdc, rgn, 4)` on a half-covered window and prints the rectangles; times `GetClientRect`+`ClientToScreen` and one `GET_INFO`; reads `SYSTEM.INI`/registry for an existing `OpenGLdrivers` key. Run by the lead in the VM | the log answers U1, U2, U6, U7 of section 11. No `OPENGL32.DLL`, or no ICD strings in it: stop, take the replacement-DLL fallback of 2.1 to the owner |
| G1 | `gl/` skeleton behind `gl_drv.h` and `gl_os.h`; `tools/gen/gldispatch.py` and its committed input and output; the state tracker, matrix stacks, clear, viewport, scissor, immediate mode, the hardware state emitters, `ffmap` for untextured drawing; `gl/tests`; `gl-gpu` with the `basic`, `xform`, `raster`, `read` scenes | `make test`; `make gen-check`; on the card (the lead, `make hw-test`): `gl-gpu` 0 failures. Winding, the provoking vertex and the fill rule after the y flip are settled here (U9) |
| G2 | `drv16/control.c`: `OPENGL_GETINFO` and its `QUERYESCSUPPORT` answer; `drv16/nv50.inf`: copy `nv50gl.dll`, the `OpenGLdrivers` value; `gl32/`: every `Drv*` export, three pixel formats, a drawable, a first swap (whole client rectangle, no clipping, no vsync), the VxD hooks; `tools/win98/gltest` with the G1 scenes; `tools/vm/package.sh`, `install/` | in the VM: `gltest basic xform raster read pf` 0 failures through the system DLL; `GlOff` 1 gives "GDI Generic". U3, U4, U5 are settled by the ICD's own log of which exports are called, in what order, on which thread, with or without the Win16 lock |
| G3 | The texture layout and TIC/TSC entry functions into `pushbuf/g3d_tex` (or the copy, 4.2) | `hal32/tests`; in the VM `d3dtest`, `d3d8test` 0 failures, 3DMark2001 SE inside its spread |
| G4 | api.h: `NV50_CLIENT_GL`, `CHAN_OWN`, `SCREEN_GET`, `SCREEN_SET`; `core/owner.c` and `vxd/process.c` for channels; `drv16/scrsw.c` and the VBE mode set report the screen; `core/tests` | `make test`, `make watcom-check`; `gltest crash` (a child that dies inside a frame, then with a half-written pushbuffer): the channel slot and every BO come back, the next `gltest` passes. **Gate 8.0** |
| G5 | Textures: objects by name, `glTexImage2D`/`glTexSubImage2D`, the staging upload, filters and wraps, completeness, the environment modes through `ffmap`; the program and sampler caches | `make test`; `gl-gpu tex`; `gltest tex` |
| G6 | The swap for a window: the visible region, `SCREEN_GET`, the generation, resize; `glDrawBuffer(GL_FRONT)` presenting at `glFinish` | `gltest swap` (covered window, resize, move); Quake 2 in a window. **Gate 8.1** |
| G7 | The swap rule (`nv50_flip_rule`, the take-line wait, frames ahead), `WGL_EXT_swap_control`, mode-change handling, background screens | `gltest swap` timing cases; **gate 8.2** |
| G8 | Vertex arrays, `glDrawElements`, `glArrayElement`, the locked-array reuse; a second texture unit, `GL_ARB_multitexture`, `GL_EXT_texture_env_add`; stencil, colour mask, polygon offset, clip planes | `make test`; `gl-gpu` and `gltest arrays mtex envadd cva clip`; each extension's `caps.c` row in its own commit after the guest run |
| G9 | `glReadPixels` for depth and stencil; `glCallList` as an accepted no-op for an undefined list; Quake III | **gate 8.3** |
| G10 | Fog; `GL_EXT_texture_filter_anisotropic`; `GL_NV_fog_distance` if its scene passes; `glHint`; Wolfenstein | `gltest fog aniso fogdist`; **gate 8.4** |
| G11 (optional) | Forced FSAA from the tab: a multisampled back buffer and the resolving copy | `gltest basic` at 2x, 4x, 8x; edge samples against `core/msaa.h`'s model |
| G12 (optional, by demand) | The rest of GL 1.1, in the order programs ask: lighting and materials (GL's model differs from D3D's in the specular term and the spotlight: new key bits and formulas in `shader/frontend/ffvs.c`, tested against the interpreter like every other), texture coordinate generation and the texture matrix, `GL_BLEND` environment, alpha/luminance/intensity textures, display lists, `glDrawPixels`/`glCopyPixels`/`glBitmap`, attribute stacks, `glDrawArrays`, `glGenTextures`, 1D textures | each with its scenes; `docs/open-points.md` holds what is still a stub |
| G13 | The bare-metal kit (`make baremetal`) with nv50gl.dll; the i3 runs; the soak | **gate 8.5** |
| G14 | Documents (section 12) | |

## 9. Performance: what to expect

Nothing is measured. The reasoning:

- The GL path uses the same engine methods, the same vertex ring and
  inline indices, the same fence per kick as the Direct3D HAL, without
  the runtime's token stream in between. Per draw and per vertex it
  should cost what the HAL costs or less.
- The yardstick on record is 3DMark2001 SE at 1024x768x32: about 23300
  in the VM, 20400 on the i3 PC (a ratio of 0.88); its low-detail game
  tests run at 323 (Car Chase), 330 (Dragothic) and 335 (Lobby) frames
  a second in the VM (`docs/compat.md`, 2026-11-14). The three targets
  are older and lighter than those scenes.
- So the expectation is that every timedemo at 1024x768x32 is limited
  by the game's own CPU work and the driver's per-call overhead, not by
  the card: **several hundred frames a second for Quake 2 and Quake III,
  above 150 for Wolfenstein's checkpoint demo in the VM, and about 0.88
  of each on the i3.** The gates ask for less, so that a pass does not
  depend on a guess: **at least 120 frames a second (twice a 60 Hz
  refresh) in each timedemo with vsync off**, in the VM and on the i3.
- Where it could fall short, in the order to look: Quake 2's immediate
  mode (thousands of `glBegin`/`glEnd` pairs and about a hundred
  thousand `glVertex` calls a frame: the entry path must stay a few
  instructions); dynamic lightmap uploads (`glTexSubImage2D` every frame:
  the staging copy must not wait for the channel); Quake III's
  multi-pass shaders without the locked-array reuse; one `SCREEN_GET`
  and the USER calls per swap (G0 times them; if they cost more than
  1 % at 500 frames a second, the screen state moves into a page the
  ICD reads without an ioctl).
- Measurements follow `docs/testing.md` 4.3: a quiet host, builds
  compared back to back, three runs each.

## 10. Risks

| Risk | Consequence | Mitigation |
| --- | --- | --- |
| Windows 98 SE's `OPENGL32.DLL` loads ICDs differently from the references (the escape's buffer, the registry form, exports it insists on, a version check) | G2 does not load | G0 reads the DLL before any code; vmdisp9x's working answer is the model; the fallback is the replacement DLL from the same sources |
| The visible region is not available as assumed on Windows 98 | windowed swaps paint over other windows | G0 measures; fallback: copy only while the window is the foreground window and unobscured by topmost windows, else drop; full screen is unaffected |
| GL semantics that differ from D3D's where the generators were written for D3D: flat shading's vertex, the fill rule under the y flip, fog on eye depth, `0 * x`, pixel centres | wrong pixels at edges, wrong fog | each has a scene in G1/G10 on the card before the guest sees it; new key bits where a constant cannot express the difference |
| Moving texture code out of the HAL (G3) breaks Direct3D | a regression in a passed phase | the move is gated by the HAL's own tests and 3DMark; the copy is the fallback |
| A second PGRAPH context beside the HAL's with real 3D load on both (a GL game beside a Direct3D program) | traps or hangs at context switches | on record only with test loads (1.1); `gltest` beside `d3d8test` in G4; realistic use is one game at a time |
| The games' retail binaries differ from the published sources (Quake 2 3.05-3.20 against the 3.21 source, the demo versions) | an entry point or extension the lists miss | every unimplemented entry logs its name; `GlLog` dumps the calls of a frame; the gates run the binaries the owner actually has |
| Process death in the middle of a frame leaves the channel mid-method | the next GL program starts on a dirty engine | channels are per process and destroyed at `Destroy_Process` (G4); `gltest crash` |
| Scope creep: "an ICD" invites every OpenGL program | open-ended work | the phase's exit is the three games; G12 is by demand and outside the gates; stubs make every gap visible |
| Float depth with GL's polygon offset units and `glDepthRange` tricks (Quake 2's weapon depth hack, `gl_ztrick`) | z-fighting or decals through walls | `gltest xform` covers offsets and ranges; the HAL's ZBIAS experience (units in steps of the asked format) applies |
| No S3TC | Wolfenstein and Quake III load uncompressed textures: more VRAM, longer uploads | 1 GiB card; measured at 8.4; an encoder can follow if the owner wants the extension |
| The CPU cost of the ICD's entry path under Windows 98's `OPENGL32.DLL` dispatch | lower frame rates than expected | section 9's order of suspects; the profile (`hal32/prof.c`'s method) can be linked into the ICD |

## 11. Unverified, and what settles each

| # | Assumption | Source | Settled by |
| --- | --- | --- | --- |
| U1 | Windows 98 SE's `OPENGL32.DLL` is present in the VM and on the i3 and loads ICDs through `OPENGL_GETINFO` and `OpenGLdrivers` | `ref/vmdisp9x/control.c`, `ref/softgpu` | G0 (strings in the DLL), G2 (it loads ours) |
| U2 | The escape's answer is `{2, 1, name in single bytes}` in a 532-byte buffer | `ref/vmdisp9x/control.c:66-91` | G2; if the name must be wide, the log shows the lookup failing and the form is switched |
| U3 | The `Drv*` set, signatures and call order match ReactOS's loader and Mesa's `gldrv.h` (written for NT) on Windows 9x; `DrvSetContext`'s table has 336 entries in that order | `ref/reactos/.../icdload.c`, `ref/mesa/.../gldrv.h` | G2: the ICD logs every export call with its arguments; `gltest basic` exercises entries from the table's start, middle and end |
| U4 | GDI's pixel-format functions and `SwapBuffers` reach the ICD; the system appends its generic formats after ours | literature | G2: `gltest pf` lists what GDI describes |
| U5 | Whether the ICD is entered with the Win16 lock held, and on which thread | - | G2: the HAL lock's census method in the ICD's log |
| U6 | `GetRandomRgn(hdc, rgn, SYSRGN)` works on Windows 98 and in which coordinates | Microsoft's documentation | G0 |
| U7 | USER's rectangle calls and one ioctl per swap cost little | - | G0 timing |
| U8 | The linear addresses the VxD returns (pushbuffer, control page, BAR1) are writable from an ordinary process's ring 3, as they are for the HAL in the shared arena and for the tools | the HAL and `tools/win98` use them | G2's first kick |
| U9 | Winding, the provoking vertex (`PROVOKING_VERTEX_LAST`) and the 2D engine reading a block-linear source for the swap behave as Mesa's code implies | `ref/mesa/.../nv50_state.c`, `nv50_surface.c`; `shader-gpu rtcopy` covers the copy direction the HAL uses | G1 on the card |
| U10 | Which timedemos the owner's copies hold (`demo1.dm2`, `four.dm_68` or `demo001`, `checkpoint`) and that Wolfenstein's single player can replay a demo | the games' sources and common use | the owner's copies at each gate; where no demo exists the gate is the level played by the owner |
| U11 | The published sources match what the retail executables call | section 14 | the stubs' log lines in the gate runs |

## 12. Documents when done (and at the decision)

- At decision D1: `docs/DESIGN.md` goal 7, the architecture paragraph
  ("A future OpenGL ICD (Mesa's nv50 driver)") and the phase table;
  `docs/roadmap.md` scope, row 8 with gates 8.0-8.5, the OpenGL track;
  `CLAUDE.md` "Current phase" when phase 8 starts.
- As steps land: `docs/architecture.md` (the fifth binary, a section
  "The OpenGL ICD", the api.h table, the repository layout);
  `docs/ddi/runtime.md` a section "OpenGL: OPENGL32.DLL and the ICD"
  with what G0 and G2 measured; `docs/compat.md` the three games with
  their settings and numbers; `docs/testing.md` (`gltest`, `gl-gpu`,
  `glprobe`), `docs/tools.md`, `docs/build.md`; `docs/hw/3d.md` for any
  engine finding; `docs/hw/STATUS.md` the gates; `docs/open-points.md`
  the stubs and the optional steps; rule 1's wording in `CLAUDE.md`
  extended to `gl/caps.c` and `gltest`.

## 13. For the owner

**Decisions.**

- **D1.** Native GL 1.1 driver instead of Mesa's nv50 for phase 8
  (section 3). This changes DESIGN.md.
- **D2.** The phase's exit is the three games (gates 8.1-8.5); OpenGL
  beyond them is by demand (G12), not part of the phase.
- **D3.** `GL_CLAMP` behaves as clamp-to-edge by default (4.5).
- **D4.** No S3TC extension in phase 8 (5.2).
- **D5.** Whether G0 (a read-only probe in the VM) may run before the
  stabilisation track's last items are closed, so that the plan's
  unverified points are settled early.

**To provide.**

- The games, on the games disk (`tools/vm/make-games.sh`, `~/Games`) and
  later on the i3: Quake 2, Quake III Arena, Return to Castle
  Wolfenstein, as full copies or as the free demo versions (the Quake 2
  demo, the Quake III Arena demo, the Wolfenstein single-player and
  multiplayer demos). The demos need no CD key. Which versions and patch
  levels they are goes into `docs/compat.md`; the full games give the
  standard timedemos (`demo1`, `four`, `checkpoint`), which is what
  published numbers refer to.
- The eye sign-off at each gate (picture against a reference), as for
  the Direct3D gates.
- If available, screenshots or a recording of the same demos on a
  machine with a vendor driver, as the reference picture.

Nothing to buy; no root access beyond what the VM tools already have.

## 14. Sources read for this plan

Downloaded 2026-11-15 as shallow git clones into their own directories
under the gitignored `tmp/glplan/src/`; only read, never built or run.
The lists derived from them are in `tmp/glplan/work/`.

| Directory | From | Commit | What |
| --- | --- | --- | --- |
| `Quake-2/repo` | `https://github.com/id-Software/Quake-2.git` | 372afde46e7defc9dd2d719a1732b8ace1fa096e | Quake 2 3.21, GPL: `ref_gl/`, `win32/glw_imp.c`, `win32/qgl_win.c` |
| `Quake-III-Arena/repo` | `https://github.com/id-Software/Quake-III-Arena.git` | dbe4ddb10315479fc00086f08e25d968b4b43c49 | Quake III Arena 1.32b, GPL: `code/renderer/`, `code/win32/win_glimp.c`, `win_qgl.c`, `win_gamma.c` |
| `RTCW-SP/repo` | `https://github.com/id-Software/RTCW-SP.git` | 70951bc71b730efe6bcb07db7ae76ef0c4ae7c14 | Return to Castle Wolfenstein single player, GPL: `src/renderer/`, `src/win32/` |
| `RTCW-MP/repo` | `https://github.com/id-Software/RTCW-MP.git` | 937b209a3c14857bea09a692545c59ac1a241275 | the multiplayer source; its extension list is the single player's without the ATI and anisotropy checks |

id Software's own releases were read rather than ioquake3 and iortcw:
they are the code of the Windows executables that run on Windows 98,
while the community ports have replaced the Windows glue with SDL and
added renderer paths the retail games do not have.

In the repository's `ref/` (pinned by `tools/gen/fetch-refs.sh`, not
modified): Mesa b3dc6dc (`src/gallium/drivers/nouveau`,
`src/gallium/frontends/wgl/gldrv.h`), ReactOS (`dll/opengl/opengl32`),
vmdisp9x (`control.c`, `vmdisp9x.inf`), SoftGPU.
