# Phase 8: OpenGL

**Done for the first release (the owner, 2026-11-18)**, after gates
8.0-8.4 and 8.7 passed; the speed is enough (`docs/plans/gl-perf-plan.md`
stops after GP1). The ICD runs on the i3 too (2026-11-18). Before the
release: gate 8.5 (the bare-metal soak) and the i3 part of 8.9. Open
only because the games are not here: 8.6 (the other Quake III-engine
games) and 8.8 (Serious Sam).

Plan, 2026-11-15 (phase 8, `docs/roadmap.md`). Target games, named by the
owner: **Quake 2, Quake III Arena, Return to Castle Wolfenstein** (the
first group, gates 8.0-8.5), and, added by the owner on 2026-11-15
(section 13, D2): **Jedi Knight II, Star Trek: Elite Force, Medal of
Honor: Allied Assault, Soldier of Fortune II, American McGee's Alice**
(Quake III-engine games), **Unreal and Unreal Tournament** (their OpenGL
renderer, OpenGLDrv), **Serious Sam: The First Encounter and The Second
Encounter**, and **Unreal Tournament 2003** in OpenGL mode (gates
8.6-8.9; sections 5.3, 5.4 and the later rows of sections 7 to 11). Written
from the code, the documents and the games' published source, before
anything ran in the guest or on the card: nothing in this plan has been
measured for OpenGL. What is on record is cited; what is taken from the
references or the literature is marked **unverified** and collected in
section 11 with the step that settles it. **Status 2026-11-15:** G0 is
done (U1, U6, U7) and G1 is done: `gl/` draws on the card from Linux
(`build/gl-gpu`, 327 checks, 0 failures, in `make hw-test`), U9 is
settled (section 11); the G1 row of section 8 lists what changed against
this text. G2 is done: Windows 98's `OPENGL32.DLL` loads `nv50gl.dll`
and `gltest basic xform raster read pf` passes through it in the VM
(352 checks, 0 failures); U2 to U5 and U8 are settled (section 11,
`docs/ddi/runtime.md` 15a); the G2 row lists what changed. G3's move is made and byte-identical on
the host (`pushbuf/g3d_tex`, the G3 row of section 8) and in the VM
(gates 0 failures, 3DMark2001 SE 23432). Gate 8.0's evidence is complete
(docs/hw/STATUS.md, 2026-11-15); **gate 8.0 passed**, signed off by the
owner on 2026-11-15. G5 is
done: textures by name, glTexImage2D/glTexSubImage2D, filters, wraps,
mipmaps, completeness, the four GL 1.1 environment modes on the six base
formats, `DrvShareLists`; `gl-gpu` 395 checks and `gltest` 434 checks
(435 at 16 bpp), 0 failures, `GL_MAX_TEXTURE_SIZE` 4096 reported (the G5
row of section 8). G15's
host part is done: `tools/linux/glstrings.py` read the owner's games
directory (`docs/compat.md`, "OpenGL in the owner's games"); of the
plan's titles it holds Return to Castle Wolfenstein 1.0, Unreal
Tournament 436 and the Unreal Tournament 2003 demo, and 5.2, 5.3 and 5.4
below are corrected from them (marked "G15"). The in-guest census
(`GlCensus`) is not built yet. G6 and G7 are done (2026-11-16): the swap
copies inside the window's visible region under the shared swap rule,
`WGL_EXT_swap_control` is reported, `gltest` 589 checks (590 at 16 bpp)
and `gl-gpu` 410, 0 failures; Quake 2 3.14 from the owner's CD plays
`demo1` through nv50gl.dll in a window and full screen (the G6 and G7
rows of section 8, `docs/hw/STATUS.md`); gates 8.1 and 8.2 passed on the
owner's look (2026-11-17, docs/hw/STATUS.md). G8 is done (2026-11-16): vertex arrays with the
locked-array reuse, a second texture unit, user clip planes,
`GL_EXT_bgra`'s formats and `glDrawRangeElements`; its seven scene groups
pass on card B (`gl-gpu` 536 checks) and in the VM at 32 and 16 bpp
(`gltest` 715 checks, 716 at 16 bpp), 0 failures, and
`GL_ARB_multitexture` with `GL_MAX_TEXTURE_UNITS_ARB` 2,
`GL_EXT_texture_env_add`, `GL_EXT_compiled_vertex_array`, `GL_EXT_bgra`,
`GL_EXT_draw_range_elements` and `GL_MAX_CLIP_PLANES` 6 are reported
(the G8 row of section 8). G9 is done (2026-11-16): `glReadPixels` of
depth and stencil, `glCallList(s)` of lists that are not defined, and
Quake III's unit numbers as `glMultiTexCoordARB` targets (its
`r_primitives 3`); `gl-gpu` 598 checks, `gltest` 777 checks (778
at 16 bpp), 0 failures; Quake III 1.11 and, after the CD's 1.32 point
release, 1.32 complete every timedemo of gate 8.3 at 1024x768x32 and
q3dm0's mirror and portal look right in the screenshots (the G9 row of
section 8, `docs/compat.md`); gate 8.3 passed on the owner's look (2026-11-16, docs/hw/STATUS.md). G10
is done (2026-11-16): fog on GL's eye-space distance per pixel (a
shared-generator change for OpenGL only: `ff_fog_distance`, Direct3D's
programs unchanged by digest), `glHint`, the tab's forced anisotropy for
GL; `GL_NV_fog_distance`, `GL_EXT_texture_filter_anisotropic` and
`GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16 reported after the scene groups
`fog`, `fogdist`, `aniso` passed on card B and in the VM (`gl-gpu` 711
checks, `gltest` 881 checks, 882 at 16 bpp, 0 failures); a
drawable's new buffers are cleared once before their first use (Return
to Castle Wolfenstein's letterbox bars on a depth buffer it never
clears). Wolfenstein 1.0 plays its intro and the first level in the VM
and its multiplayer loads a map (the G10 row of section 8,
`docs/compat.md`); gate 8.4 passed on the owner's look (2026-11-17,
docs/hw/STATUS.md; the `checkpoint` timedemo dropped by the owner). G18 is done (2026-11-16), with G17's entry points in it:
`GL_EXT_texture_env_combine` and `GL_ARB_texture_env_combine` (one
implementation), `GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`
with `GL_MAX_TEXTURE_LOD_BIAS_EXT` 15, and, because Unreal Tournament's
renderer sets them without asking, `GL_SGIS_texture_lod` and
`GL_EXT_texture_edge_clamp`; the pixel generator got a stage scale, a
fourth argument and two OpenGL operations (Direct3D's programs unchanged
by digest); the scene groups `combine`, `combine4`, `lodbias`, `texlod`
and `edge` pass on card B and in the VM (`gl-gpu` 855 checks, `gltest`
1025 checks, 1026 at 16 bpp, 0 failures) and the seven rows are in
`caps.c`. Unreal Tournament 436 with its OpenGL renderer plays its intro
fly-by and a botmatch in the VM, in a window and full screen, with one
and two texture units, at 32 and 16 bpp (the G18 row of section 8,
`docs/compat.md`); gate 8.7 passed on the owner's look (2026-11-17,
docs/hw/STATUS.md; Unreal not supplied); two units stay
the limit (section 8).

G21 is done (2026-11-16) for what Unreal Tournament 2003's demo uses: GL
lighting and materials, texture coordinate generation, the texture
matrix applied with projected coordinates, and `GL_ARB_texture_cube_map`,
through OpenGL-only key fields of the shared vertex generator
(`ff_gl_vertex`: `gl_light`, `tc_glgen`), merged with G18's pixel-side
fields (`FF_KEY_VERSION` 8; Direct3D's programs unchanged by digest);
the scene groups `light`, `material`, `texgen`, `texmat`, `cube` pass on
card B and in the VM (`gl-gpu` 981 checks, `gltest` 1151, 1152 at 16
bpp, 0 failures) and `GL_MAX_LIGHTS` 8, `GL_ARB_texture_cube_map`,
`GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048 are in `caps.c`, with
`GL_EXT_rescale_normal`, which the demo's renderer enables without
asking. G22's runs in the VM are done (the G22 row of section 8,
`docs/compat.md`): the demo 2206 with its OpenGL renderer runs its
fly-by and botmatch benchmarks and a ten-minute botmatch with no entry
missing and no GL error, the picture as Direct3D's by screenshots, at
197 fps in the fly-by and 115 in the botmatch against Direct3D's 249 and
133; gate 8.9 waits for the owner's eyes and the i3. A batch now goes to
the GPU while the frame is made (`gl_draw_done`), which also moved Quake
III's `demo four` from 234 to 285-290 fps and Unreal Tournament's fly-by
from 190 to 225-227.

G11 is done (2026-11-16): the driver tab's forced FSAA reaches OpenGL.
At 2x, 4x or 8x a drawable is drawn multisampled with core/msaa.h's
layout and resolved by the HAL's own resolve before every copy out, so
Direct3D's and OpenGL's forced pictures follow one model; the
application sees no change (no pixel format, extension or limit).
`gl-gpu` runs every scene group at the three levels on card B and
`gltest fsaa:forced` in the VM, with models that cover each sample, 0
failures; Quake III 1.32 and the Unreal Tournament 2003 demo play with
smooth edges at 4x at 152 and 91 fps (287 and 198 at 1x; the G11 row of
section 8, `docs/compat.md`).

This plan departed from `docs/DESIGN.md` as it stood (goal 7: "an OpenGL
ICD through Mesa's nv50 driver"): it keeps the ICD and drops Mesa as the
implementation. Section 3 gives the reasons. **The owner decided for the
native driver on 2026-11-15** (section 13, D1); DESIGN.md and the roadmap
say so since commit 5991a79.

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
  (8.4) → the bare-metal PC and the soak (8.5) → the other Quake
  III-engine games (8.6) → Unreal and Unreal Tournament (8.7) → Serious
  Sam (8.8) → Unreal Tournament 2003 (8.9).
- **What the added games add** (5.4): little for the Quake III-engine
  group (a few entry points, `GL_EXT_texture_edge_clamp`); for the
  others `GL_EXT_texture_env_combine`, the texture matrix, more texture
  formats, `glGenTextures`, a fast depth read-back, and for Unreal
  Tournament 2003 most likely GL lighting, texture coordinate
  generation, cube maps and precompressed S3TC textures. The
  fixed-function generators already have the D3D forms of all of these
  (stage operations up to `LERP` and `DOTPRODUCT3`, eight stages,
  lights, coordinate generation and transforms, cube maps, DXT1-5 in the
  HAL); the work is the GL front and the tests. Only Jedi Knight II,
  Serious Sam (engine 1.10) and Unreal Tournament's first OpenGLDrv have
  published renderer source; the rest is **unverified** until the
  binaries are read and run (5.3). G15 read the owner's copies: Unreal
  Tournament carries the later renderer, and the Unreal Tournament 2003
  demo's renderer requires `GL_EXT_bgra` (with `glDrawRangeElements`),
  names no program extension and takes S3TC, combine3/4 and vertex
  buffers as optional (5.3).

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
| Return to Castle Wolfenstein (single player and multiplayer) | `r_glDriver`, default `opengl32` (`src/renderer/tr_init.c:942`) | the same code as Quake III; `LoadLibrary(dllname)` (`src/win32/win_qgl.c:2933`). Before it, if `Glide3X` or `Glide2X` loads, the game's own `gl/openglv5.dll` or `gl/openglv3.dll` (3dfx drivers shipped with it) becomes the driver unless `r_glIgnoreWicked3D` 1 (`src/win32/win_glimp.c:1251-1268`; in the retail 1.0 binaries too, G15) | the same |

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

DESIGN.md goal 7 said "an OpenGL ICD through Mesa's nv50 driver on the
same core" (decided for this section on 2026-11-15, D1). The ICD stays. Mesa as the implementation is dropped for
phase 8, for these reasons:

1. **The targets are fixed-function GL 1.1 with a handful of
   extensions** (section 5): no GLSL, no display lists; lighting and
   texture coordinate generation only for Unreal Tournament 2003, in the
   fixed-function forms the generators already have for Direct3D (5.4).
   Mesa's value is everything above that.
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
| `core/msaa.h` | forced FSAA on the back buffer (step G11). **Used since G11** (section 8): the kinds, sizes, sample positions and the resolve's blits, gl/fb.c and the scenes' models |
| `hal32/d3d/idx.h`, `vtx.h` (header-only, SSE2) | index scans and vertex copies |
| `hal32/seh.h` (the portable part of item 12's frame) | a logging frame around the `Drv*` entries (4.8) |
| Texture layout and entries | step G3 moves the D3D-independent parts of `hal32/d3d/texture.c` (`tile_mode`, the level offsets, the TIC entry, the TSC entry from filter/wrap/LOD values) into `pushbuf/g3d_tex.{c,h}` and makes the HAL call them. Gate for that move: `hal32/tests`, then `d3dtest`, `d3d8test` 0 failures in the VM with an unchanged 3DMark2001 SE score. If the move disturbs the HAL, G3 copies the functions into `gl/` with a provenance comment instead, and the HAL stays as it is. **Moved 2026-11-15** (section 8, G3): gl/ calls `g3d_tex_level`/`g3d_tex_size` for its chains, `g3d_tic_entry` with a `g3d_tex_fmts` row (`G3D_TF_RGBA8`, `G3D_TF_RGBX8` for GL's RGBA and RGB bytes, or its own word 0 through `G3D_TIC0`) and `g3d_tsc_entry` with a `g3d_sampler` it fills from the texture's parameters. **Used since G5** (section 8): both rows and gl/'s own L8, A8, I8, L8A8 rows sampled on the card, `G3D_WRAP_CLAMP_GL` too |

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
| `CHAN_OWN` (0x0022) | hand a channel to the calling process; at `Destroy_Process` the core destroys it once the GPU is idle on it, before the process's BOs are reaped; one that never drains keeps its slot, logged with the hang state (G4: nothing kills it, the BO reclaim's guards) | a game that crashes must not leak one of 31 channels and the buffers the channel pins |
| `SCREEN_GET` (0x004D) | a generation number, the desktop's geometry, format, `fb_offset`, whether the screen is Windows' (foreground) and whether a native mode is up | the swap must know where and whether to copy (4.6) without trusting a value read earlier |
| `SCREEN_SET` (0x004E), from nv50.drv | nv50.drv reports background first thing in `SwitchToBgnd`, in `PhysicalDisable` and before every mode set, foreground with the mode after every set that succeeded, on both paths (G4: `SwitchToFgnd`'s own mode set reports it, a failed one leaves background); the core clears foreground at every native `MODE_SET`/`MODE_RELEASE`; every report bumps the generation | on the VBE path the VxD does not learn of a full-screen DOS box otherwise |

`core/tests` get a test for channel ownership (create, own, release all,
slot free, BOs reaped); `tools/gen/abi_layout.py` covers the new structs.

### 4.5 From GL state to the hardware

| GL | Becomes |
| --- | --- |
| MODELVIEW and PROJECTION stacks (depth 32 and 2, GL 1.1's minimum; TEXTURE stack: identity only until G12; applied per unit since G21, row "Texture coordinate generation" below) | CPU matrices; they go into the fixed-function vertex constants as world·view = modelview and projection = GL's projection (row j of a GL matrix is the generators' column j). Clip z stays in [-w, w]: the hardware clips there with DEPTH_CLIP_NEGATIVE_Z 0, as Mesa does for GL (G1; this row first planned a fixed matrix mapping z to [0, w]). The viewport transform flips y (GL's origin is the lower left; the back buffer is stored top-down like the screen), and the scissor's y with it; the front-face sense is **not** flipped: the hardware decides facing on the stored picture, so GL_CCW is FRONT_FACE_CCW (Mesa's state tracker, measured in G1, U9) |
| `glBegin`/`glEnd` | vertices are assembled into one fixed layout (position 4 floats, colour 4 bytes, two 2-float texture coordinates; 36 bytes) and appended to the vertex ring; the vertex arrays for that layout stay bound, so a primitive costs the begin, a first/count pair and the end. GL's primitive types go to the hardware unchanged (`VERTEX_BEGIN_GL`), provoking vertex last; the hardware takes a polygon's first vertex by itself (G1) |
| `glVertexPointer`/`glColorPointer`/`glTexCoordPointer`/`glDrawElements`/`glArrayElement` | the index range is scanned (`idx.h`), the vertices used are copied per array into the ring, one hardware vertex array per attribute at the client's own format (3 floats, 4 unsigned bytes in RGBA order, 2 floats), indices inline. Between `glLockArraysEXT` and `glUnlockArraysEXT` the copy of an array whose pointer and stride did not change is reused across draws (Quake III's multi-pass shaders draw the same positions several times). As built in G8 (section 8): the arrays the hardware fetches as they are (2 or 3 floats of position, 2 or 3 of coordinates of which it takes 2, RGBA bytes; aligned, stride below 4 KiB) are copied byte for byte at their stride, interleaved ones in one copy, the others converted on the CPU; an array that is off is a constant attribute; only the arrays enabled at the lock are locked (Quake III enables its colours and coordinates after it and rewrites them in place), and a copy is reused only while its ring segment has not been taken again. Since 2026-11-17 a gl*Pointer call or glEnable/DisableClientState for a locked array drops its copy, also with the same address (the engine's fog pass after a single pass: `cva/respecify`) |
| Texture environment per unit (`GL_MODULATE`, `GL_REPLACE`, `GL_DECAL`, `GL_ADD`; `GL_BLEND` in G12) with the bound texture's base format | `gl/ffmap.c` writes D3D-style stage operations into `struct ff_d3d_state` following GL 1.1's table 3.11: e.g. MODULATE = `MODULATE(TEXTURE, CURRENT)` for colour and alpha; REPLACE on an RGB texture = `SELECTARG1(TEXTURE)` for colour, `SELECTARG2(CURRENT)` for alpha; DECAL = `BLENDTEXTUREALPHA` for colour, current alpha; ADD = `ADD` for colour, `MODULATE` for alpha. The pixel key and the cached program follow |
| Fog (`GL_LINEAR`, `GL_EXP`, `GL_EXP2`; colour, density, start, end) | the generators' table fog on eye depth (w), per pixel; with `GL_NV_fog_distance`'s `GL_EYE_RADIAL_NV` the vertex range fog. As built in G10 (section 8): table fog per pixel on GL's eye distance whatever the projection, not on w: the vertex program passes the signed eye z and the pixel program takes \|z\| per fragment (a new key field each, `ff_fog_distance`); `GL_EYE_RADIAL_NV` is \|eye xyz\| per vertex, interpolated, `GL_EYE_PLANE` the signed z |
| `glClipPlane` | the plane is transformed by the inverse modelview at the call, as GL defines, and goes into the generators' clip-plane constants. G8: the generators' view space is GL's eye space (world-view = modelview), so the planes go in as kept and no key bit is new |
| Lighting (`glLight`, `glMaterial`, `glLightModel`, `glColorMaterial`, normals; G21) | the generators' lights by type (GL's w 0 directional, a cutoff of 180 a point light, else a spot light), the material and the light model as vertex constants, `GL_COLOR_MATERIAL` as material sources; GL's own rules (the infinite viewer at +z, the spot rho^exponent inside its cutoff, no range, max(N.L, 0), max(N.H, 0)^shininess, GL 1.1's single colour) through OpenGL-only vertex key fields (`ff_gl_vertex`, `ffvs_key.gl_light`); a directional light with a cutoff has a constant spot factor folded into its colours; normals from a 64-byte immediate layout for the primitives that read them, or normal arrays. Two-sided lighting kept, drawn one-sided |
| Texture coordinate generation, the texture matrix, projected coordinates (G21) | per component (`ffvs_key.tc_glgen`: OBJECT_LINEAR, EYE_LINEAR with the plane kept as p M^-1, SPHERE_MAP with GL's eye down -z, the cube map extension's REFLECTION_MAP and NORMAL_MAP), then the unit's texture matrix on all four coordinates (COUNT4) where it is not the identity, and the division by q per fragment (PROJECTED) where q may not be 1 (a generated q, a projective matrix, q in the draw's coordinates) |
| Cube maps (`GL_ARB_texture_cube_map`, G21) | a binding and an enable per unit (the cube map before 2D), six faces' chains in `g3d_tex`'s cube layout, a CUBE TIC entry, a sampler clamping every axis (`G3D_SAMPLER_CUBE`); an incomplete cube map leaves the unit off |
| Alpha test, blending, depth test and mask, depth range, stencil, colour mask, culling, polygon mode, polygon offset, scissor, shade model, line width, point size | 3D-class state through new emitters in `gl/hwstate.c`, each checked against Mesa's `nv50_state.c` (rule 5). Comparison functions, blend factors and stencil operations pass GL's values through |
| `glShadeModel(GL_FLAT)` | a bit of the pixel key since 2026-11-17 (`ffps_key.flat`): the colours are flat inputs of the pixel program, the provoking vertex by PROVOKING_VERTEX_LAST. SHADE_MODEL FLAT alone held the colour at the provoking vertex's c / w, wrong under perspective (docs/hw/3d.md; scene `basic/flat-clip`) |
| Textures | `glTexImage2D` allocates the whole mip chain at level 0 (Mesa's layout) and uploads a level through the staging buffer and a 2D-engine copy; `GL_RGBA`/`GL_RGB` unsigned bytes are stored as R8G8B8A8 (RGB with alpha read as one) whatever sized internal format was asked, which GL allows; `glTexSubImage2D` the same for a rectangle. Texture names are the application's own numbers (none of the three games calls `glGenTextures`): a hash table from name to object. A texture that is not complete by GL's rules samples as if its unit were off. As built in G5 (section 8): storage by base format, luminance/alpha/intensity in one or two bytes through TIC swizzles; the staging is the vertex ring |
| `GL_CLAMP` | hardware clamp-to-edge by default: the three games use `GL_CLAMP` for sky boxes and 2D pictures and expect no border colour bleeding in (the behaviour of the drivers they were written on). GL 1.1's letter (the border colour blended in at the edge) under the registry switch `GlClampSpec` = 1. A deliberate deviation, listed for the owner (D3) |
| `glReadPixels` | kick, a 2D-engine copy of the rectangle into the linear staging buffer, wait for the fence, the CPU converts and flips (pack alignment 4 by default). Colour first; depth and stencil in G9 (an M2MF copy out of the depth/stencil buffer: the 2D engine has no format for it) |
| `glDrawBuffer(GL_FRONT)` | accepted; drawing goes to the back buffer and `glFlush`/`glFinish` present it. `GL_BACK_LEFT`/`GL_BACK_RIGHT` are the back buffer (no stereo formats are offered) |
| `GL_DITHER` (on by default in GL) | at 16 bpp the generators' ordered dither, as Direct3D's `DITHERENABLE`; nothing at 32 bpp |

The program cache, the constant upload and the TIC/TSC handling follow
`hal32/d3d/draw.c` and `texture.c` in structure (hash of the key bytes,
reset as a whole after a channel wait, differential constant upload).

### 4.6 Presenting, windows, modes, coexistence

**`DrvSwapBuffers(hdc)`:**

1. `WindowFromDC`, the client rectangle in screen coordinates, the
   visible region (`GetRandomRgn(hdc, rgn, SYSRGN)`: DC-relative on
   Windows 98, U6; the fallback is the client rectangle clipped to
   the screen while the window is the foreground window, and no copy
   otherwise). As built (G6, G7): the order is rule and waits (step 3),
   then the region, then `SCREEN_GET` for the copy (step 2), so the
   answer is taken after every wait.
2. `SCREEN_GET`. If the screen is not Windows' (a full-screen DOS box,
   the Ctrl+Alt+Del screen), or no mode is up, or the desktop's depth is
   not the drawable's: nothing is copied, the frame is dropped, the call
   succeeds. If the generation changed: the drawable's size and the
   target are taken again.
3. The swap rule (`nv50_flip_rule` with the application's swap interval
   as `app_interval`/`app_novsync`): with vsync, wait for the take line
   (`SCANOUT_STATUS`, polling with `Sleep(0)`), then copy; the copy of a
   whole 1024x768 screen is a fraction of a millisecond on this engine,
   so it ends inside the blank. Without vsync: copy at once. As built
   (G7): the frame's GPU work is waited for before the blank, and the
   blank is the raster outside the desktop's picture, not the flip's
   take line (section 8, G7).
4. The copy: for every rectangle of the visible region one 2D-engine
   blit from the back buffer (block-linear source) to the desktop
   (pitch-linear, `fb_gpu + fb_offset`), on the GL channel after the
   frame's 3D work, so they are in order without a fence. With forced
   FSAA (G11) the blit is the bilinear resolve of `hal32/d3d/shadow.c`.
   As built (G11): the resolve writes the drawable's single-sampled
   colour buffer first (once a picture, when something was drawn), and
   the copies read it as at 1x; the same resolve comes before a front
   present and a colour `glReadPixels`.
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
desktop sits at VRAM offset 0, from the moment nv50.drv's `SwitchToBgnd`
reports it. That comes after the VBIOS took the display (about 3 s on the
native path; G4 found it). Measured in G7 (VM): 0.41 s natively, 0.26 s
on the VBE path, and the program does not get to swap in that time on
either (`docs/ddi/runtime.md` 15a); the mini-VDD hook that would report
earlier was not built. The 3D work into the ICD's own buffers goes on.

**Gamma.** Quake III and Wolfenstein use GDI's `SetDeviceGammaRamp`
when `WGL_3DFX_gamma_control` is absent (`code/win32/win_gamma.c:59-75`,
`:186`), which reaches `GAMMA_SET` on the native path. The 3dfx
extension is not offered. On the VBE path the games fall back to their
own brightness scaling. The VxD already restores the identity ramp when
a process that owned buffers dies.

**Driver tab.** `vsync`, `fps_max`, `aniso` and (G11) `fsaa` apply to GL
through `SETTINGS_GET`, read at context creation and at most every
250 ms, as the HAL does. As built: `vsync` and `fps_max` in G7 (the
swap); `aniso` in G10, through the hook `gl_os.aniso` that gl/ asks once
a batch, raising a linear minification to the forced level as the
HAL's `texmap_sampler` does; `fsaa` in G11, through the hook
`gl_os.fsaa` that gl/ asks when it makes a drawable's buffers (gl32
reads the settings afresh then): a changed level applies to the next
window or size, as Direct3D's applies to the next flip chain.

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
  string stays below 512 bytes (256 until G18, whose names made it 336):
  the first group's games copy it into buffers of 1024 bytes (the
  sources' `MAX_STRING_CHARS`; the 1.32 and 1.41 sources' comment on
  enlarging it, `tr_types.h`). **Unverified** for the retail binaries.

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
  names not to report, for testing the games' fallback paths),
  `GlCensus` (5.3: what a game asks for and calls).
- G8: `gl_os.options`' `GL_OPT_EXT_TEST` makes `caps.c`'s pending rows
  (implemented, not reported yet) work as if reported, except in
  `GL_EXTENSIONS`; gl-gpu and the host tests set it. It is not a registry
  switch of gl32 (G8 left `gl32/` to G6/G7): in the guest a row's `gltest`
  case runs on a build that carries the row's commit (section 6).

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
pixel at a time (Quake III's flares, `r_flares` 0 by default; G9: the
retail 1.11 and 1.32 binaries never make it, their flare code is
disabled), `GL_STENCIL_INDEX` (`r_measureOverdraw`, a developer cvar).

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
| `GL_EXT_texture_filter_anisotropic` | Wolfenstein single player (`:1055`; cvar default 0) | `GL_TEXTURE_MAX_ANISOTROPY_EXT` per texture. G10: the 1.41 source finds the name and ignores it either way ("always ignored. unsupported.", `win_glimp.c:1054-1073`; the `glTexParameterf` call is commented out in `tr_init.c:819`); it only asks the maximum | the tab's `aniso` setting | offered since G10 (2026-11-16); the retail 1.0 single player says "...ignoring" whatever `r_ext_texture_filter_anisotropic` is (run in the VM), so only the tab's forced level reaches it |
| `GL_NV_fog_distance` | Wolfenstein (`:1078`; cvar default 1; used `src/renderer/tr_main.c:144`); the retail 1.0 binaries: the single player only (G15) | fog by radial eye distance instead of depth (`r_nv_fogdist_mode`, default `GL_EYE_RADIAL_NV`; `GL_EYE_PLANE` and `GL_EYE_PLANE_ABSOLUTE_NV` too, `tr_cmds.c:456-467`) | fog by depth (thinner at the screen's edges) | offered since G10 (2026-11-16, `fogdist` passed on the card and in the VM); the retail 1.0 single player uses it with `r_ext_NV_fog_dist 1` ("Fog Mode: GL_EYE_RADIAL_NV"); the owner's config has the cvar at 0 |
| `GL_EXT_texture_compression_s3tc`, `GL_S3_s3tc` | Wolfenstein (`:902`, `:913`; cvar default 1; the retail 1.0 binaries name only the EXT extension, and the owner's config has the cvar at 0, G15), Quake III (`:973`; cvar default 0) | the game passes **uncompressed** texels with a compressed internal format: the driver has to encode DXT | uncompressed textures | **not offered**: an encoder in the driver slows level loads and lowers quality for memory this card has to spare. Reconsidered only on a measured need |
| `GL_EXT_paletted_texture` + `GL_EXT_shared_texture_palette` | Quake 2 (`:1287`) | 8-bit textures with one palette | RGBA textures | not offered (no palettized textures in the hardware path) |
| `GL_ATI_pn_triangles` | Wolfenstein single player (`:1033`; cvar default 0) | curved-surface tessellation | none | not offered |
| `WGL_3DFX_gamma_control` | Quake III (`:1090`), Wolfenstein (`:1006`) | gamma through the GL driver | GDI's `SetDeviceGammaRamp` (4.6) | not offered |

### 5.3 The games added on 2026-11-15

Three have published renderer source (section 14); the lists are in
`tmp/glplan/work/` (`jk2.set`, `ss.set`, `ut432/`). For the others
nothing below is from their code: it is what the engine family and
common knowledge suggest, marked **unverified**, and settled by step G15
(reading the owner's binaries on the host) and by the ICD's own log when
the game runs (below). **G15, 2026-11-15**: the owner's directory holds,
of these, Unreal Tournament 436 and the Unreal Tournament 2003 demo
(and Deus Ex, whose renderer is Unreal Tournament's family); what their
binaries settle is marked "G15" below, with the evidence in
`docs/compat.md` ("OpenGL in the owner's games"). Jedi Knight II, Elite
Force, Soldier of Fortune II, Alice, Allied Assault, Unreal and Serious
Sam are not in the directory: their paragraphs stay as they are.

**How the real binaries settle it (G15, and at every gate).**

1. `tools/linux/glstrings.py` (new, host only, read-only on the owner's
   copies): the extension names (`GL_`/`WGL_` followed by a vendor
   prefix) and `gl*`/`wgl*` function names found as strings in each
   game's executables and renderer DLLs, and the OpenGL imports of each
   PE file. All these engines bind GL through `GetProcAddress` by name
   and look extensions up by name, so both lists are in the files as
   text. The output goes into `docs/compat.md` per game.
2. In the guest, with the registry switch `GlCensus` = 1: the ICD logs
   every name asked of `DrvGetProcAddress` (found or not), every table
   entry at its first call, every enum value it does not know at
   `glEnable`, `glTexEnv*`, `glTexParameter*`, `glTexImage2D` (internal
   format, format, type), `glGet*` and `glHint`, the pixel format the
   game set, and at `DrvDeleteContext` a count per table entry. Together
   with the stubs' "not implemented" lines (4.7) one run of a game gives
   its real subset.
3. `GlExtOff` (4.8) hides extensions one at a time to see each fallback
   path of the binary.

**Jedi Knight II: Jedi Outcast** (source: Raven's GPL release of 2013,
`Jedi-Outcast/repo/code/`; the renderer is Quake III's, C++).

- Driver: `r_glDriver` default `opengl32` (`renderer/tr_types.h:216`),
  `LoadLibrary(dllname)` (`win32/win_qgl.cpp:3184`), GDI's pixel-format
  functions, generic formats rejected (`win32/win_glimp.cpp:133`,
  `:259`); `r_stencilbits` default 8 (`renderer/tr_init.cpp:979`).
  Gamma through `SetDeviceGammaRamp` only (`win32/win_gamma.cpp:121`).
- Entry points beyond Quake III and Wolfenstein: `glColor4ub`,
  `glDrawArrays` (`GL_QUADS`, `renderer/tr_quicksprite.cpp:76`),
  `glFrustum`, `glNormal3fv` (`tr_shade.cpp:50`), `glPointSize`,
  `glRotatef`; with its extension `glPointParameterfEXT`/`fvEXT`
  (weather effects, `tr_worldeffects.cpp:1744-1750`).
- Extensions: `GL_ARB_multitexture` (`win_glimp.cpp:1135`),
  `GL_EXT_compiled_vertex_array` (`:1173`), `GL_EXT_texture_env_add`
  (`:1070`), `GL_EXT_texture_filter_anisotropic` (`:1090`, default on),
  `WGL_EXT_swap_control` (`:1120`), `GL_EXT_texture_edge_clamp`
  (`:1113`: `GL_CLAMP` becomes `GL_CLAMP_TO_EDGE`,
  `renderer/tr_image.cpp:976`), `GL_EXT_point_parameters` (`:1196`),
  `GL_ARB_texture_compression` with `GL_EXT_texture_compression_s3tc`,
  or `GL_S3_s3tc` (`:948-1043`, default on; the game passes uncompressed
  texels, `tr_image.cpp:605-640`). All optional.

**Star Trek: Voyager - Elite Force, Soldier of Fortune II, American
McGee's Alice, Medal of Honor: Allied Assault** (no engine source; the
published SDKs hold game code only). **Unverified**, from the engine
family:

- All four are Quake III-engine games and are expected to load
  `opengl32` through the same `r_glDriver` code, pick pixel formats the
  same way and use the Quake III entry points.
- Elite Force (2000) is close to Quake III 1.17-1.2x: expected to need
  nothing beyond gate 8.3.
- Soldier of Fortune II (2002) is Raven's engine of the same generation
  as Jedi Knight II: the Jedi Knight II list is the working assumption
  (edge clamp, point parameters, S3TC by default, anisotropy).
- Alice (2000, Ritual's FAKK2 branch of Quake III) and Allied Assault
  (2002, a later branch of the same code): renderer changes by Ritual
  and 2015 that no published source shows (terrain, their own model and
  shader code). Whether they use anything beyond multitexture, compiled
  vertex arrays, `texture_env_add`/`texture_env_combine` and S3TC is not
  known here.

**Unreal Tournament and Unreal** (source: Epic's public source release
of Unreal Tournament 432, the file `OpenGLDrv/Src/OpenGL.cpp` of commit
2f3027c in `surreal/repo`, copied to `tmp/glplan/work/ut432/`; 1400
lines).

- Driver: `LoadLibraryA("OpenGL32.dll")` (`OpenGL.cpp:27`, `:555`), all
  functions by `GetProcAddress`; GDI's `ChoosePixelFormat` with 16 bits
  colour, 16 depth, no stencil for 16-bit modes and 24 colour, 32 depth,
  8 stencil otherwise (`:739-759`), `SetPixelFormat`, `SwapBuffers`
  (`:1029`); `wglCreateContext`, `wglMakeCurrent`, `wglDeleteContext`,
  `wglShareLists` between its viewports (`:768`), `wglGetProcAddress`;
  `ChangeDisplaySettings` (`:704-734`).
- Entry points (45): immediate mode only, every polygon a
  `GL_TRIANGLE_FAN` (`:1085-1365`), lines; beyond the first group's
  list: `glGenTextures`, `glTexParameteri`, `glMultMatrixf`, `glFlush`,
  and for the editor's hit testing `glRenderMode(GL_SELECT)`,
  `glSelectBuffer`, `glInitNames`, `glPushName`, `glPopName` (`:981`).
  Textures `GL_RGBA8` from RGBA bytes, or 8-bit paletted.
- Extensions it looks for (`OpenGlFuncs.h:387-468`): `GL_ARB_multitexture`
  (optional, `UseMultiTexture`, `OpenGL.cpp:820`),
  `GL_EXT_paletted_texture` (optional, `:822`), `GL_EXT_bgra`,
  `GL_S3_s3tc`, `GL_EXT_compiled_vertex_array`, `WGL_EXT_swap_control`,
  `GL_WIN_swap_hint`, `GL_SGIS_multitexture`, `GL_EXT_clip_volume_hint`,
  `EXT_point_parameters`, `SGI_cull_vertex`. It runs with none.
- Which OpenGLDrv the owner's copies hold was **unverified**. The 432
  source is the first renderer; the retail patches 436 and the Game of
  the Year edition carry a rewritten one (the revision list at the head
  of the later file in the same repository names vertex arrays, one-pass
  fog, detail textures, gamma, S3TC textures from the second CD), which
  by that later source uses `glDrawArrays`/`glDrawElements`,
  `glColorPointer`, `glTexCoordPointer`, `glFog*`, `glPolygonOffset`,
  `GL_EXT_texture_env_combine`, `GL_EXT_secondary_color`,
  `GL_EXT_texture_lod_bias` and **precompressed** S3TC through
  `glCompressedTexImage2DARB`. That later file (commit 5f5dab3) is a
  community continuation and is an upper bound, not the retail code.
  Unreal (226/227) ships an older OpenGLDrv of the same origin; no
  source read.
- **Settled by G15 for Unreal Tournament** (2026-11-15): the owner's
  `System/OpenGlDrv.dll` (linked 2002-09-07, Daniel Vogel's build
  string; the engine is 436) is the later renderer, not 432's, so the
  432 lists above describe no binary the owner has. It loads
  `OpenGL32.dll`, binds all 336 GL 1.1 entries, GDI's five pixel-format
  functions and nine `wgl*` calls by name (`wglShareLists` among them,
  no `wglSwapIntervalEXT`), and looks for 13 extensions, all optional:
  `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`,
  `GL_EXT_texture_env_combine`, `GL_ARB_texture_env_combine`,
  `GL_NV_texture_env_combine4`, `GL_EXT_secondary_color`,
  `GL_EXT_texture_lod_bias`, `GL_SGIS_texture_lod`,
  `GL_EXT_texture_filter_anisotropic`, `GL_ARB_texture_compression` with
  `GL_EXT_texture_compression_s3tc` (`glCompressedTexImage2DARB`),
  `GL_EXT_bgra`, `GL_EXT_paletted_texture`. Of the upper bound it has
  neither the vertex programs nor `GL_ATI_texture_env_combine3` nor
  `GL_EXT_multi_draw_arrays`. Which GL 1.1 entries it calls is the
  census's to show. Its game `.ini` selects Direct3D; OpenGL never ran
  there. Unreal is not in the owner's directory.
- **Settled by G18's run** (2026-11-16, `docs/compat.md` "Unreal
  Tournament 436 with its OpenGL renderer in the VM"): with the owner's
  ini (none of the renderer's own keys) every switch is off and it draws
  with one unit; with `UseMultiTexture=True` the lightmap is on unit 1
  under `GL_COMBINE` (`GL_MODULATE`, `GL_RGB_SCALE` 2); detail textures
  use `GL_INTERPOLATE` by the previous alpha. It sets
  `GL_TEXTURE_MAX_LEVEL` and `GL_CLAMP_TO_EDGE` (GL 1.2) without asking
  for an extension, and nothing else outside what it found. It creates
  one context at a time (no `wglShareLists` in the game), calls no
  selection-mode entry and no entry gl/ lacks. Combine4 and a third
  unit were not used with two units reported.

**Serious Sam: The First Encounter and The Second Encounter** (source:
Croteam's GPL release of Serious Engine 1.10, `Serious-Engine/repo/
Sources/Engine/Graphics/`). **Unverified:** that the retail engines
(1.00-1.07) call what 1.10 calls; the source is later than both games.

- Driver: `LoadLibraryA("OPENGL32.DLL")` (`Gfx_OpenGL.cpp:763-773`); the
  `wgl*` exports of the system DLL for pixel formats
  (`wglChoosePixelFormat`, `wglSetPixelFormat`, `:203-212`, `:348-355`):
  colour 16 or 32, depth and stencil by `gap_iDepthBits`/
  `gap_iStencilBits` (default 0 = as colour, no stencil;
  `GfxLibrary.cpp:187-188`); a generic format is reported as software
  (`Gfx_OpenGL.cpp:363-364`). `WGL_ARB_extensions_string` and
  `WGL_ARB_pixel_format` are asked for by address and used only for
  multisampling (`:233-286`). Gamma through `SetDeviceGammaRamp`
  (`GfxLibrary.cpp:1878`).
- Entry points beyond the first group's list: `glDrawArrays`,
  `glFrontFace`, `glGenTextures`, `glGetTexEnviv`,
  `glGetTexLevelParameteriv` (the internal format a texture really got,
  its component sizes, whether it is compressed; `Gfx_wrapper.cpp:448`),
  `glIsEnabled`, `glMultMatrixf`, `glPixelStorei` (pack and unpack
  alignment), `glTexEnvi`, `glTexParameteri`, and the **texture matrix**
  (`glMatrixMode(GL_TEXTURE)`, `Gfx_wrapper_OpenGL.cpp:834`). State
  read-backs with `glGetIntegerv`/`glGetFloatv` for its state cache
  (blend factors, depth function and mask, cull mode, front face).
  `glPolygonMode` with `GL_POINT` and `GL_LINE`; polygon offset for
  fill, line and point. Texture formats `GL_RGB5`, `GL_RGB5_A1`,
  `GL_RGBA4`, `GL_RGB4`, `GL_RGB8`, `GL_RGBA8`, `GL_LUMINANCE8`,
  `GL_LUMINANCE8_ALPHA8`.
- **Depth read-back in the frame:** lens flares test visibility with
  `glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT)` per flare
  point (`DepthCheck.cpp:77`) unless `GL_NV_occlusion_query` is there
  (`Gfx_OpenGL.cpp:670-679`).
- Extensions: `GL_ARB_multitexture` **together with**
  `GL_EXT_texture_env_combine` or neither (`:556-560`): the combine mode
  is used for 2x modulation (`GL_COMBINE_RGB_EXT` = `GL_MODULATE`,
  `GL_RGB_SCALE_EXT` 2, `Gfx_wrapper_OpenGL.cpp:986-988`);
  `GL_EXT_texture_lod_bias` (`:588`), `GL_EXT_texture_filter_anisotropic`
  (`:600`), `GL_EXT_compiled_vertex_array` (`:611`),
  `WGL_EXT_swap_control` with `wglGetSwapIntervalEXT` (`:621-624`),
  `GL_EXT_texture_edge_clamp` (`:657`), `GL_EXT_clip_volume_hint`
  (`:660`), `GL_ARB_texture_compression` with S3TC, FXT1 or `GL_S3_s3tc`
  (`:571-574`; uncompressed texels in), `GL_ATI_pn_triangles`,
  `GL_3DFX_multisample`, `GL_NV_occlusion_query`. All optional.

**Unreal Tournament 2003** (OpenGL mode; no source). **Unverified**
throughout; what is commonly known of Unreal Engine 2's OpenGLDrv:

- It is selected in `UT2003.ini` (`RenderDevice=OpenGLDrv.
  OpenGLRenderDevice`); the default on Windows is Direct3D, which this
  driver's HAL serves.
- The engine is built around the Direct3D 7/8 fixed-function pipeline
  and its OpenGL renderer mirrors it: vertex arrays (with a vertex-buffer
  extension where one exists: `GL_ARB_vertex_buffer_object` in the later
  patches, `GL_NV_vertex_array_range` or `GL_ATI_vertex_array_object`
  before), hardware lighting (`glLight*`, `glMaterial*`, normals),
  texture coordinate generation and texture matrices (environment maps,
  projectors), `GL_ARB_multitexture` with `GL_EXT/ARB_texture_env_combine`
  (and possibly `GL_ARB_texture_env_dot3`), cube maps
  (`GL_ARB_texture_cube_map`), fog, stencil, and textures stored as
  DXT1/3/5 on disk and uploaded precompressed
  (`GL_ARB_texture_compression` + `GL_EXT_texture_compression_s3tc`).
  Whether it runs at all without S3TC, and whether it needs a vertex
  program extension, is not known here.
- **G15, from the demo 2206's `System/OpenGLDrv.dll`** (linked
  2003-02-17; read in the installer, 2026-11-15): `RenderDevice` is
  D3DDrv in the shipped `.ini`, the OpenGL line commented out; the
  renderer's section sets `MaxTextureUnits=8`, `VARSize=32`,
  `UseCompressedLightmaps=True`, `UseStencil=False`. It binds all of GL
  1.1, GDI's pixel-format functions and the `wgl*` calls by name, and
  `glDrawRangeElements`. **Required**: `GL_EXT_bgra` ("GL_EXT_bgra not
  supported - bailing out."), and by the order of its strings
  `glDrawRangeElements` is bound in that extension's group, so a NULL
  from `wglGetProcAddress` for it ends the same way (an inference for the
  census to confirm). **Optional, with a warning**: S3TC ("relies on
  DXTC/S3TC support for good performance"), `GL_NV_texture_env_combine4`
  and `GL_ATI_texture_env_combine3` ("not all blend modes supported"),
  `GL_NV_vertex_array_range` (and ATI's and Apple's vertex buffers;
  plain vertex arrays have their own path). Also looked for:
  `GL_ARB_multitexture`, `GL_ARB_texture_env_combine` (not the EXT name),
  `GL_ARB_texture_env_crossbar`, `GL_ARB_texture_cube_map`,
  `GL_EXT_texture_lod_bias`. Its method names show GL lighting
  (`EnableLighting`, `SetLight`, `CommitLights`), fog, projectors,
  coordinate generation ("Unknown TexCoordSource") and cube maps.
  **Not named**: any vertex or fragment program extension,
  `GL_ARB_vertex_buffer_object`, `texture_env_dot3`, compiled vertex
  arrays, anisotropy, swap control. Still **unverified**: that it runs
  under Windows 98 SE in OpenGL mode, what it calls, and whether the full
  game's renderer (not in the owner's directory) differs.

### 5.4 What the added games add to the subset, and what already covers it

| Addition | Needed by | In the hardware and the existing code | New work |
| --- | --- | --- | --- |
| `glColor4ub`, `glNormal3fv`, `glDrawArrays`, `glFrustum`, `glRotatef`, `glPointSize`, `glMultMatrixf`, `glFlush`, `glTexEnvi`, `glTexParameteri`, `glGenTextures`, `glIsEnabled`, `glFrontFace`, `glPixelStorei` | Jedi Knight II, Unreal Tournament, Serious Sam | nothing new below `gl/` | small entry points; `glPixelStorei` extends the texel and read-back conversion (alignment, row length) |
| `GL_EXT_texture_edge_clamp` | Jedi Knight II, Serious Sam (Soldier of Fortune II expected) | the sampler's clamp-to-edge, already what `GL_CLAMP` maps to (D3) | one enum and a `tex` scene |
| State read-back (`glGetIntegerv`/`glGetFloatv`/`glGetTexEnviv`/`glIsEnabled` for current state) | Serious Sam | the state tracker | a table-driven `glGet` over the tracker, tested on the host |
| `glGetTexLevelParameteriv` | Serious Sam | - | answers from the texture object: width, height, the internal format as asked, component sizes of what is stored, `GL_TEXTURE_COMPRESSED_ARB` 0 |
| Texture formats `GL_LUMINANCE8`, `GL_LUMINANCE8_ALPHA8` (and alpha, intensity) | Serious Sam; Quake 2's mono lightmaps | the HAL's texture path has no luminance format today; Mesa's `nv50_formats.c` lists L8 and L8A8 for the sampler | TIC formats or swizzles for them, checked against Mesa and on the card; `ffmap` rows for those base formats |
| The texture matrix | Serious Sam, Unreal Tournament 2003 | the generators' texture transform (`tc_xform`, `tc_proj`, `keys.h:235-236`) | the third matrix stack per unit, `ffmap`, scenes |
| `GL_EXT_bgra` (the `GL_BGR_EXT`/`GL_BGRA_EXT` formats in texture uploads and read-back) with `glDrawRangeElements` from `DrvGetProcAddress` (GL 1.2's indexed draw with a range) | **required** by Unreal Tournament 2003's renderer (G15); looked for by Unreal Tournament's and Deus Ex's | `GL_BGRA_EXT` bytes are the byte order of Direct3D's A8R8G8B8, which `g3d_tex` and the HAL already sample; `glDrawRangeElements` is `glDrawElements` with a hint | the format in the texel and read-back conversion, one entry point, `gltest bgra`; the first item of G21 |
| `GL_EXT_texture_env_combine` (REPLACE, MODULATE, ADD, ADD_SIGNED, INTERPOLATE; sources texture, constant, primary colour, previous; colour and alpha operands; RGB and alpha scale 1, 2, 4) | Serious Sam (required for its multitexture path), the later Unreal Tournament renderer (both names, G15), Unreal Tournament 2003 (the ARB name only, with `GL_ARB_texture_env_crossbar` and the NV/ATI combine3/4 extensions as optional extras, G15) | the pixel key's stage operations: `MODULATE`, `MODULATE2X`, `MODULATE4X`, `ADD`, `ADDSIGNED`, `ADDSIGNED2X`, `SUBTRACT`, `LERP`, `DOTPRODUCT3`, arguments with complement and alpha-replicate, a per-stage `CONSTANT` argument (`keys.h:98-135`), all run on the card in the fixed-function suite | `ffmap` from combine state to stage operations; where D3D has no form (a scale of 2 or 4 on ADD or INTERPOLATE, an alpha operand as a colour source in a position D3D cannot express) a new key field with its interpreter test; whether the per-stage constant is implemented in `ffps.c` or only numbered is checked first |
| `GL_ARB_texture_env_dot3` | Unreal Tournament 2003 (possibly); **not named** by the demo's renderer (G15) | `DOTPRODUCT3` | with the combine work, only if a binary names it |
| More than two texture units | Unreal Tournament 2003, the later Unreal Tournament renderer (detail textures, fog in one pass) | eight stages in the keys, eight on the HAL | the immediate-mode layout and array binding per unit; `GL_MAX_TEXTURE_UNITS_ARB` follows the `mtex` scenes (2, then 4) |
| GL lighting and materials, normals, `glColorMaterial` | Unreal Tournament 2003 (expected; the demo's renderer has `EnableLighting`, `SetLight`, `CommitLights`, G15) | the vertex generator's lights (directional, point, spot; 8), material sources, local viewer (`keys.h:210-224`), in D3D's formulas | GL's differences: the spotlight's exponent, the specular half-vector and shininess rule, attenuation and the global ambient with the two-sided and separate-specular switches. New key bits and formulas in `ffvs.c`, each against the interpreter and a reference written from the GL specification |
| Texture coordinate generation (object linear, eye linear, sphere map; reflection and normal map with cube maps) | Unreal Tournament 2003 (expected) | the generator's camera-space normal, position, reflection vector and sphere map (`keys.h:165-169`) | object-linear and eye-linear planes are a matrix on the position: expressed through the transform; scenes |
| Cube maps (`GL_ARB_texture_cube_map`) | Unreal Tournament 2003 (the demo's renderer looks for it, G15) | cube textures with mip levels in the HAL (`d3d8test`), Mesa's cube layout, the measured rule that faces need clamp-to-edge | the GL texture target, six-face completeness, scenes |
| Precompressed S3TC (`glCompressedTexImage2DARB`, `GL_ARB_texture_compression` + `GL_EXT_texture_compression_s3tc`) | Unreal Tournament 2003 (optional in the demo: a warning without it, G15), the later Unreal Tournament renderer with the second CD's textures (its `UseS3TC`) | DXT1-5 textures in the HAL (blocks copied as they are) | the upload of ready blocks is the HAL's path. The extension also obliges the driver to **compress** when a game passes plain texels with an S3TC internal format (Quake III, Wolfenstein, Jedi Knight II, Serious Sam do that when they see it): that needs an encoder. Decision D6 (section 13) |
| A vertex-buffer extension (`GL_ARB_vertex_buffer_object` or a vendor one) | Unreal Tournament 2003: the demo names `GL_NV_vertex_array_range` (with `wglAllocateMemoryNV`), ATI's and Apple's, not the ARB one; all optional (G15) | buffer objects in VRAM, the vertex ring | not offered: plain vertex arrays are every engine's fallback. Offered only if the binary refuses to run without one |
| Fog, polygon offset, stencil, clip planes, anisotropy, point parameters, LOD bias (`GL_EXT_texture_lod_bias`) | several | gates 8.3/8.4; the sampler's LOD bias as Direct3D's `MIPMAPLODBIAS` | LOD bias: one sampler field and a scene |
| A fast depth read-back of single pixels inside the frame | Serious Sam (every frame with lens flares); not Quake III (G9: its retail binaries add no flare, `r_flares 1` counts "flare adds:0 tests:0") | `glReadPixels` of G9 kicks and waits for the whole frame so far | 5 to 20 synchronous waits a frame cap the frame rate. Options, measured at G19: the read as it is; `GL_NV_occlusion_query` (the 3D class counts samples: `SAMPLECNT_ENABLE`, `QUERY_GET`, `core/hw/nv50_3d.h:1197`, `:1903`; Mesa `nv50_query_hw.c`) offered after a `query` scene passes, which moves the game to its asynchronous path |
| Selection mode (`glRenderMode(GL_SELECT)` and the name stack) | Unreal Tournament's editor only | - | `glRenderMode` answers 0 hits; the name-stack calls are accepted. The editor is outside the gates |
| `wglShareLists` across windows | Unreal Tournament | planned in 4.7 | `gltest` share case |
| `WGL_ARB_extensions_string`, `WGL_ARB_pixel_format`, `wglGetSwapIntervalEXT` | Serious Sam (optional) | - | `wglGetSwapIntervalEXT` with swap control; the ARB pair not offered (forced FSAA comes from the tab) |

Not offered for any game: paletted textures, `GL_ATI_pn_triangles`,
`GL_3DFX_*`, `GL_WIN_swap_hint`, `GL_SGI_cull_vertex`, FXT1,
`GL_EXT_clip_volume_hint` (a hint; may be added with an empty
implementation and a trivial scene if a binary insists). Looked for by
the owner's Unreal-engine renderers and optional there (G15), not
planned unless a gate needs one: `GL_NV_texture_env_combine4`,
`GL_ATI_texture_env_combine3`, `GL_ARB_texture_env_crossbar`,
`GL_SGIS_texture_lod`, `GL_EXT_secondary_color`, `GL_EXT_fog_coord`
(Deus Ex) and the vendor vertex buffers.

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

**Pending rows (G8).** A row whose code is in waits in `caps.c`'s
`pending[]`/`pending_limits[]`: under `GL_OPT_EXT_TEST` (gl-gpu, the host
tests) it works as if reported but is not in `GL_EXTENSIONS`. Its commit
into `exts[]`/`limits[]` is prepared apart (G8: the local branch
`g8-caps`) and applied for the guest's run, since `wglGetProcAddress`
gives only reported entries there; it stays only when both runs pass.
G8's six rows passed both and are in `exts[]`/`limits[]` since
2026-11-16 (their guest runs on one build carrying all six; each row a
commit of `caps.c` alone after them). G10's three went the same way
(the local branch `g10-caps`) and are in since 2026-11-16 (9338f36,
0ef1a0a, fac12ce): `GL_NV_fog_distance` (`fogdist`),
`GL_EXT_texture_filter_anisotropic` (`aniso`),
`GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16 (`aniso/max`). GL fog is GL 1.1
and has no row: its scenes `fog` gate it as the core's are gated. G18's
seven went the same way (their rows applied to the working tree for the
guest's runs, no branch) and are in since 2026-11-16:
`GL_EXT_texture_env_combine` and `GL_ARB_texture_env_combine`
(`combine`), `GL_NV_texture_env_combine4` (`combine4`),
`GL_EXT_texture_lod_bias` (`lodbias`), `GL_MAX_TEXTURE_LOD_BIAS_EXT` 15
(`lodbias/max`), `GL_SGIS_texture_lod` (`texlod`),
`GL_EXT_texture_edge_clamp` (`edge`).
G21's three went the same way (prepared on the local branch `g21-caps`,
re-done onto the merged `caps.c`) and are in since 2026-11-16 (d2560b2,
ae502d5, c9b078a): `GL_MAX_LIGHTS` 8 (`light/eight`),
`GL_ARB_texture_cube_map` (`cube`), `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB`
2048 (`cube/max-size`); lighting, coordinate generation and the texture
matrix are GL 1.1 and gated by `light`, `material`, `texgen`, `texmat`.
G22's one after them: `GL_EXT_rescale_normal` (`light/rescale`).
`GL_TEXTURE_WRAP_R` has no row: it is taken while the cube map row is
there (`cube/wrap-r`).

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
`aniso`, `fogdist`, `sgismtex`, `pf`, `swap`. G8 added `stencil`
(Quake III's shadow volumes, clears, masks) and `bgra`, and named the
scenes the rows cite: `mtex/units` (`GL_MAX_TEXTURE_UNITS_ARB`),
`clip/six` (`GL_MAX_CLIP_PLANES`), `arrays/range`
(`GL_EXT_draw_range_elements`). G18 added `combine` (`functions`,
`sources`, `units`, `fog`, `state`), `combine4` (`add`, `state`),
`lodbias` (`max`, `levels`, `units`, `state`), `texlod` (`max-level`,
`base-level`, `clamp`, `state`) and `edge` (`clamp`).

**The games as gates.** Each game runs its timedemo with its default
configuration, then with each offered extension switched off through the
game's own cvar (`gl_ext_*`, `r_ext_*`): both paths must complete, and
the owner compares the picture with the reference (below). The log must
hold no `gl: ... not implemented`, no `FAULT`, no fence timeout.
References for the eye: the same demo with `GlOff` = 1 on Microsoft's
software renderer where the game allows it (`gl_allow_software`,
`r_allowSoftwareGL`), and screenshots from a known-good machine if the
owner has one.

**The added games under rule 1.** Scene groups added with their steps:
`edge`, `get` (state and texture-level read-back), `lum`, `texmat`,
`combine` (every operation, source, operand and scale the games use,
against a reference written from the extension's text), `dot3`, `mtex4`,
`light` (GL's lighting against a reference from the specification),
`texgen`, `cube`, `s3tc` (ready blocks; with an encoder, its error bound),
`query`, `lodbias`, `drawarrays`, `pixelstore`.

What stays unreported when its scene does not pass or the feature is not
built, and the path the game then takes (from the sources where there
are any; **unverified** for the binaries without source):

| Not reported | Game | Its fallback |
| --- | --- | --- |
| S3TC (both forms), until D6 | Quake III, Wolfenstein, Jedi Knight II, Serious Sam (and by expectation Elite Force, Soldier of Fortune II, Alice, Allied Assault) | uncompressed textures: more VRAM, same picture |
| | Unreal Tournament (later renderer) | the standard textures instead of the second CD's S3TC set |
| | Unreal Tournament 2003 | unknown: it may convert on the CPU or refuse. This is the one case where a missing extension may stop a game (risk, section 10) |
| `GL_EXT_texture_env_combine` | Serious Sam | single texturing, every layer its own pass (`Gfx_OpenGL.cpp:556-560` drops multitexture too) |
| | Unreal Tournament (later renderer) | no detail textures, 1x blending |
| | Unreal Tournament 2003 | unknown; expected to be required |
| `GL_NV_occlusion_query` | Serious Sam | lens flares through `glReadPixels` of the depth buffer |
| `GL_EXT_point_parameters` | Jedi Knight II (Quake 2) | weather points without attenuation (Quake 2: triangles) |
| `GL_EXT_paletted_texture` | Unreal, Unreal Tournament | RGBA8 textures |
| A vertex-buffer extension | Unreal Tournament 2003 | plain vertex arrays |
| `GL_ATI_pn_triangles`, `GL_3DFX_*`, `WGL_ARB_pixel_format` | Serious Sam, Wolfenstein | none needed |
| GL lighting not passing `light` | Unreal Tournament 2003 | none: lighting is GL 1.1 core and cannot be hidden. Gate 8.9 does not pass without it |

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
| **8.4** Return to Castle Wolfenstein | G10: fog, anisotropy, the fog-distance decision | the single-player game starts, plays the intro and the first level; `gltest fog aniso` (and `fogdist` if offered) 0 failures. The multiplayer `timedemo 1; demo checkpoint` was dropped by the owner on 2026-11-16 ("single player is enough"): its patch is not on the owner's disc | as 8.3 |
| **8.5** Bare metal and soak | G13 | the three timedemos on the i3 540 PC; 30 minutes of each game without a log line of the kinds above; 3DMark2001 SE within its run-to-run spread of the score before phase 8 (the HAL is unchanged or its move in G3 is free) | the i3's log, the scores |

Optional steps between 8.4 and 8.5, each with its own small gate and no
effect on the gates: G11 forced FSAA, `GL_SGIS_multitexture` and
`GL_EXT_point_parameters` for Quake 2.

**The added games (owner, 2026-11-15).** Gates 8.0-8.5 stand as they
are. The phase's exit is gate 8.9. Each gate below runs in the VM and
then on the i3 PC, with the same log rule as section 6 (no "not
implemented" line, no `FAULT`, no fence timeout), the `GlCensus` list of
the game in `docs/compat.md`, and the owner's eyes on the picture.
Before each group's work starts, G15 has read that group's binaries.

| Gate | Work | Exit criterion | Evidence |
| --- | --- | --- | --- |
| **8.6** Quake III-engine games | G15, G16: Jedi Knight II, Elite Force, Soldier of Fortune II, Alice, Allied Assault | each game starts with its default settings, loads its first level (single player) or a multiplayer map and is played for ten minutes by the owner; where the game replays demos, a timedemo at 1024x768x32 completes (Jedi Knight II and Soldier of Fortune II multiplayer and Elite Force's Holomatch take Quake III's `timedemo 1; demo <name>`; Alice and Allied Assault: a fixed scene with the game's frame counter, three readings); each extension the game uses off once through its own cvar; `gltest edge drawarrays` and, if reported, `points` 0 failures. A game whose binary needs something this plan does not list gets its own step before its row is signed; the other games' rows do not wait for it | per game: console or counter fps, screenshots, the census |
| **8.7** Unreal and Unreal Tournament | G17, G18: OpenGLDrv as shipped with the owner's copies, set in the game's `.ini` | Unreal: the opening castle fly-by with `timedemo 1` at 1024x768x32. Unreal Tournament: the intro fly-by with `timedemo 1` and a botmatch on one fixed map, at 16 and 32 bits; windowed and full screen, mode changes from the game's menu; multitexture on and off in the `.ini`; a second viewport's context sharing textures does not fail. If the copy carries the later renderer: its detail textures and one-pass fog switched on only with `combine` passing | fps lines from the log, screenshots, the census |
| **8.8** Serious Sam | G19, G20: The First Encounter and The Second Encounter | each game's own demo with its benchmark report at 1024x768x32 (the engine's demo profile, `dem_bProfile`; the menu's demo otherwise), in the "normal" and the "quality" rendering presets; lens flares visible and occluded correctly; `gltest get lum texmat combine lodbias pixelstore` 0 failures (and `query` if reported); with `combine` unreported the games complete the same demo single-textured | the engine's benchmark report, screenshots, the census |
| **8.9** Unreal Tournament 2003 | G21, G22: OpenGL mode | the game's own benchmark (its Benchmark folder's fly-by and botmatch runs) completes at 1024x768x32 with default detail; a botmatch of ten minutes; the same fly-by on the Direct3D renderer of this driver as the reference picture and number; `gltest light texgen cube mtex4` (and `s3tc`, `dot3` if reported) 0 failures | benchmark results for OpenGL and Direct3D side by side, screenshots, the census |

## 8. Steps

Each step is one or a few commits (`p8: gl: ...`), each with its check.
G0 and G1 decide: if either fails, stop and write what was seen into
this plan before going on.

| # | Step | Check |
| --- | --- | --- |
| G0 | `tools/win98/glprobe`: a read-only tool that needs no driver change. It reports `OPENGL32.DLL`'s version resource and whether it holds the strings `OpenGLdrivers` and `DrvSetContext`; calls `ExtEscape(QUERYESCSUPPORT, 0x1101)` (expected 0 today); lists the pixel formats GDI describes for a window DC with their flags; creates a context on the generic format and prints the three strings; calls `GetRandomRgn(hdc, rgn, 4)` on a half-covered window and prints the rectangles; times `GetClientRect`+`ClientToScreen` and one `GET_INFO`; reads `SYSTEM.INI`/registry for an existing `OpenGLdrivers` key. Run by the lead in the VM | the log answers U1, U2, U6, U7 of section 11. No `OPENGL32.DLL`, or no ICD strings in it: stop, take the replacement-DLL fallback of 2.1 to the owner |
| G1 | `gl/` skeleton behind `gl_drv.h` and `gl_os.h`; `tools/gen/gldispatch.py` and its committed input and output; the state tracker, matrix stacks, clear, viewport, scissor, immediate mode, the hardware state emitters, `ffmap` for untextured drawing; `gl/tests`; `gl-gpu` with the `basic`, `xform`, `raster`, `read` scenes | `make test`; `make gen-check`; on the card (the lead, `make hw-test`): `gl-gpu` 0 failures. Winding, the provoking vertex and the fill rule after the y flip are settled here (U9). **Done 2026-11-15** (commits 66883a6..e638e6d): 31 scenes in the four groups, `gl-gpu` 327 checks 0 failures on card B in three configurations plus the copy out, in `make hw-test`; 7 host tests (`make test`); `gen-check` compares the table with Mesa's `gldrv.h` and ReactOS's `glfuncs.h`, the enums with Mesa's `GL/gl.h`. Different from the text above: clip z and the front face (4.5's first row); `gl-gpu` lives in `tools/linux/gl-gpu/` (nv50tool links `tools/linux/*.c`); the generator emits one set of entry points (the process-wide current context) and no `.def` yet, both with `gl32/` in G2; `glVertex4` with w != 1 is divided on the CPU (the generators take the input w as 1, Direct3D's rule; a key bit is open, none of the games calls it); `glReadPixels` reads through VRAM staging mapped by BAR1 (uncached reads; a system-memory staging copy as the HAL's `shadow.c` is for G9's per-frame reads); caps.c reports only the stack depths, the viewport limit, point size and line width 1 and 4 subpixel bits, no extension. For G2: the shell's `gl_os` is the VxD's (BO_ALLOC/BO_OWN, CHAN_CREATE, pb_init, REF_CNT fences polled on the control page then FENCE_WAIT, `LOG_WRITE`); gl/ needs no C runtime beyond memcpy/memset/memcmp (its own formatter and float maths) |
| G2 | `drv16/control.c`: `OPENGL_GETINFO` and its `QUERYESCSUPPORT` answer; `drv16/nv50.inf`: copy `nv50gl.dll`, the `OpenGLdrivers` value; `gl32/`: every `Drv*` export, three pixel formats, a drawable, a first swap (whole client rectangle, no clipping, no vsync), the VxD hooks; `tools/win98/gltest` with the G1 scenes; `tools/vm/package.sh`, `install/` | in the VM: `gltest basic xform raster read pf` 0 failures through the system DLL; `GlOff` 1 gives "GDI Generic". U3, U4, U5 are settled by the ICD's own log of which exports are called, in what order, on which thread, with or without the Win16 lock. **Done 2026-11-15**: in the VM (card B) through `C:\WINDOWS\SYSTEM\OPENGL32.DLL`, `gltest basic xform raster read pf` 352 checks, 0 failures on the 32-bpp desktop (the three configurations of gl-gpu plus the raster scenes on format 2), `gltest bpp=16` 362 checks, 0 failures on R5G6B5 (with `swap`: the copy lands on the screen, read back through GDI); `GlOff` = 1 and an 8-bpp desktop give 24 generic formats and "GDI Generic" (`gltest generic`); `gltest crash` (two children that kill themselves inside a frame): the channel and 9 buffer objects back within 53 ms. The loader was read from the DLL's code first; it does what the references say (U2). Different from the text above and from section 4: the fault frame around the `Drv*` entries is a small one of its own in `gl32/icd.c` (a log line, then the fault passes on), not `hal32/seh.h`'s answer-and-resume machine; `hal32/crt.c` is compiled into nv50gl.dll and gltest as it is (nothing moved, the HAL's objects unchanged); one set of entry points and a process-wide current context stay (4.7's second table for a second GL thread is not built: a `DrvSetContext` from a second thread while another thread's context is current is refused and logged; `docs/open-points.md` section 6); `DrvShareLists` answers FALSE until G5 has texture objects; the GL comes up with the first context and is closed with the last one (the channel is destroyed and created again when a program deletes its only context and makes a new one); `gl/gl_drv.h` got `gl_drv_wait` for the swap's two-frames-ahead limit, which the first swap already has; the drawable follows the client area's size at `DrvSetContext` and after every swap. For G5: `wglGetProcAddress` reaches `DrvGetProcAddress` for every name, GL 1.1's too. For G6/G7: section 11's U4 and U5 rows |
| G3 | The texture layout and TIC/TSC entry functions into `pushbuf/g3d_tex` (or the copy, 4.2) | `hal32/tests`; in the VM `d3dtest`, `d3d8test` 0 failures, 3DMark2001 SE inside its spread. **Moved 2026-11-15** (commits d57540e..58abce5), not the copy: `pushbuf/g3d_tex.{c,h}` holds the layout (level offsets, tile modes, pitches, face stride, size), the formats' hardware side (TIC word 0, block size, the 2D engine's raw-copy format; 14 HAL rows and GL's `RGBA8`/`RGBX8` for G5, not sampled on the card yet), the TIC entry (2D, cube, rect) and the TSC entry from a `g3d_sampler` (mag/min/mip filter, wrap per axis, anisotropy, LOD bias/min/max, border colour, the cube clamp as the flag `G3D_SAMPLER_CUBE`; the texture environment is not in it, nor the forced anisotropy, which is each driver's policy). The HAL keeps the D3D side in `hal32/d3d/texmap.h` (formats, `texmap_sampler`) and its caches and bookkeeping in `texture.c`; `zpass.c`'s depth entries use the same functions. Host evidence: `hal32/tests/test_texmap` runs texture.c's old code (`tex_old.h`) beside the new over 17 formats, 650250 layouts, 2601000 TIC and 2100676 TSC cases (every address mode and filter value, valid and not, anisotropy and its forcing, LOD bias with NaN and infinities, MAXMIPLEVEL, borders, PsDebug, cubes, 2 million random combinations) and zpass's 8836: identical word for word, and equal to the digests recorded from the old code first; `pushbuf/tests/test_g3d_tex` checks the shared code against Mesa's nv50 restated (118864 chains, 65280 TIC, 7548 TSC entries) and GL's six minification filters with `GL_REPEAT`, `GL_CLAMP` (edge, or `G3D_WRAP_CLAMP_GL` under `GlClampSpec`) and `GL_CLAMP_TO_EDGE`. Not D3D-independent after all: the forced-anisotropy rule (it reads D3D's filter numbers, and invalid MINFILTER values are linear but not forced) and PsDebug's switches, both in `texmap.h`; the BO's 4 KB rounding stays with the client. One log line changed (V16U16 textures logged at creation like the other signed formats). The VM check is the lead's |
| G4 | api.h: `NV50_CLIENT_GL`, `CHAN_OWN`, `SCREEN_GET`, `SCREEN_SET`; `core/owner.c` and `vxd/process.c` for channels; `drv16/scrsw.c` and the VBE mode set report the screen; `core/tests` | `make test`, `make watcom-check`; `gltest crash` (a child that dies inside a frame, then with a half-written pushbuffer): the channel slot and every BO come back, the next `gltest` passes. **Gate 8.0** |
| G5 | Textures: objects by name, `glTexImage2D`/`glTexSubImage2D`, the staging upload, filters and wraps, completeness, the environment modes through `ffmap`; the program and sampler caches | `make test`; `gl-gpu tex`; `gltest tex`. **Done 2026-11-15** (commits bcd977b..8efb27a): `gl/tex.c`. Objects by the application's names in a hash table per namespace (`glGenTextures` reserves names, an object exists from its first bind, `glIsTexture`, `glDeleteTextures` of a bound texture binds the default one); a default texture per context, not shared; `DrvShareLists(a, b)` gives b a's namespace unless b has names of its own (`gl_drv_share`). Level 0 allocates the whole chain in `g3d_tex`'s layout; texels are stored by **base** format: RGBA as `G3D_TF_RGBA8`, RGB as `G3D_TF_RGBX8`, and, cheap after all, luminance, alpha and intensity as one byte and luminance-alpha as two, through gl/'s own `G3D_TIC0` rows with Mesa's swizzles (L8 `R R R 1`, A8 `0 0 0 R`, I8 `R R R R`, L8A8 `R R R G`), every GL 1.1 colour format and type converted by the CPU with the unpack alignment. The staging is the vertex ring, not the 2 MiB staging buffer (which stays glReadPixels'): bands of up to 1 MiB, copied raw by the 2D engine (R8_UNORM, B5G6R5 and BGRA8 copies of the stored bytes) after `GRAPH_SERIALIZE`, so a draw queued before a `glTexSubImage2D` samples the old texels; the next textured draw sends `g3d_tex_flush`. TIC entries are a clock-hand cache over the table's 2048 (an entry is taken again once the fence of the last batch that bound it has passed), TSC entries a cache of their words reset after an idle wait when full; chains are freed after their last batch's fence. `GL_CLAMP` is clamp-to-edge (D3), `CLAMP_OGL` under `GlClampSpec` (read by gl32, `gl_os.options`); `GL_CLAMP_TO_EDGE` and `GL_ADD` are refused until their extensions are reported. Completeness by 3.8.9 (same base and storage on every level, rather than the same asked internal format); an incomplete texture leaves stage 0 off. The environment: `gl_tex_env_stage` maps table 3.11 onto D3D stage operations (`SELECTARG1/2`, `MODULATE`, `BLENDTEXTUREALPHA` for DECAL, `LERP(TEXTURE, CONSTANT, CURRENT)` for BLEND with `GL_TEXTURE_ENV_COLOR` as the stage constant, `ADD`), no new key field. Different from the plan: `GL_BLEND` and the luminance/alpha/intensity formats are in G5, not G12; `GL_ADD` is mapped but refused until G8 reports `GL_EXT_texture_env_add`; a level that does not follow level 0's chain is recorded but not stored, and level 0 re-specified at another size drops the other levels from the chain (logged once a texture; GL would keep them, incomplete); `glTexCoord4`'s q is divided out on the CPU like glVertex4's w; borders, 1D textures, proxies, colour-index images and `glCopyTex*`/`glGetTex*` are refused or stubs (`docs/open-points.md` 6). Host: `test_gl_tex` (6563 checks: every storage from every client format and type laid out as `g3d_tex` says through the fake's block-linear 2D model; the environment through the generated pixel program in the interpreter against table 3.11 for five modes on six bases). Card B: `gl-gpu tex` 68 checks in the three configurations and a `GlClampSpec` run of `tex/wrap`, the whole `gl-gpu` 395 checks, 0 failures. VM through `OPENGL32.DLL`: `gltest tex share` 76 checks, `bpp=16` 77, the whole `gltest` 434 (435 on a 16-bpp desktop), 0 failures; `gates.sh` green (its first run, with builds running on the host beside it, failed 16 ddtest and 3 d3d8test vsync timing checks; both programs 0 failures again on the quiet host, the HAL untouched). `caps.c`: `GL_MAX_TEXTURE_SIZE` 4096 (`tex/max-size`), in its own commit after the guest run. For G6/G7: nothing in the swap changed; a texture upload is a 2D copy on the GL channel, in order with the swap's copy. For G8: one unit (`GL_TEX_UNITS`), its enable the context's `GLC_TEXTURE_2D`; the units' arrays, the per-stage constant, `bound_tic/tsc` and `ffmap`'s stage loop are written for more; `GL_ADD` waits only for its caps row |
| G6 | The swap for a window: the visible region, `SCREEN_GET`, the generation, resize; `glDrawBuffer(GL_FRONT)` presenting at `glFinish` | `gltest swap` (covered window, resize, move); Quake 2 in a window. **Gate 8.1**. **Done 2026-11-16** (commits baeab53..79ee2a6). `gl32/icd.c` `win_region`: `GetRandomRgn(hdc, rgn, SYSRGN)` on the DC of the swap, `GetRegionData`, the rectangles moved from the DC's origin (`GetDCOrgEx`) to the drawable's; one 2D copy a rectangle (`gl_drv_present`, unchanged); an empty region copies nothing; without a region (not seen) the client rectangle while the window is the foreground one. `SCREEN_GET` is asked twice a swap: first for the rule, and last, after the waits and after USER and GDI, for the copy (4.6); a new generation is logged with the window's counts. The drawable follows the client area after every swap (the frame in flight at a resize is drawn at the old size). `glDrawBuffer(GL_FRONT)` (and `FRONT_LEFT`, `LEFT`, `FRONT_AND_BACK`): `glFlush` and `glFinish` call the shell through the new hook `gl_os.front` when the pushbuffer moved since the last time, the shell copies as a swap does without the rule (`gl/fb.c gl_fb_front`, `icd_front`). Host: `test_gl_swap`. VM: `gltest swap`'s cases `first`, `covered` (21 checks), `move` (13), `resize` (46), `front` (9), `mode`, `dropped` at 32 and 16 bpp, 0 failures; with the region query off `covered` fails 7 of 21. `gldemo` (a new visible program) checks its own picture in a window and at all 14 modes of 16 and 32 bpp the display lists. Quake 2 3.14 (the owner's CD, in the VM since 2026-11-16) with `vid_fullscreen 0`: `timedemo` `demo1` (689 frames) at 640x480 276.8 fps and at 1024x768 215.7 fps on the 32-bpp desktop, no stub called, the window covered by Notepad shows its visible part. Not run: Quake 2 in a window on a 16-bpp desktop (full screen at 16 bpp ran, G7); moving Quake 2's window by the mouse (it holds the mouse; `gltest swap:move` moves a window) |
| G7 | The swap rule (`nv50_flip_rule`, the take-line wait, frames ahead), `WGL_EXT_swap_control`, mode-change handling, background screens | `gltest swap` timing cases; **gate 8.2**. **Done 2026-11-16** (commits baeab53 to the documents' one). The rule: `nv50_flip_rule` (core/settings.c linked into nv50gl.dll) with the driver's settings (`SETTINGS_GET` at the first context and every 250 ms) and the drawable's interval; with a wait the frame's GPU work is waited for first (`gl_drv_finish`), then the display's blank after `takes` refreshes since the blank of the last copy, then the copy is queued; a limit that is no whole number of refreshes holds the swap by time; `nv50_flip_lead` keeps two frames ahead. **The blank for a copy is not the flip's take line**: natively the lines outside the desktop's picture (`pic_first`, `pic_lines`; 35 of 1235 lines with 1024x768 scaled to 1600x1200), on the VBE path `[take_line, total)`; blanks are counted by time from the last one's start, taken again from the line counter at every copy; the poll yields (`Sleep(0)`) only while half a frame is left. `WGL_EXT_swap_control`: `wglSwapIntervalEXT`/`wglGetSwapIntervalEXT` in `gl/fb.c`, the interval per drawable (kept by the shell across a drawable made anew), default 1; a negative interval fails without `SetLastError` (gl/ has none); reported in `GL_EXTENSIONS` after `swap/interval` passed on the card and in the guest (commit 226de8f; there is no `wglGetExtensionsString` yet). Measured at 59.95 Hz (`gltest swap:interval`, 32 and 16 bpp): interval 1 59.95, 2 29.97, 3 19.98 frames a second, 0 above 30000; settings on with interval 0 59.95, off with interval 1 above 30000; on with a 30 fps limit 29.97 (every second refresh), off with 45 fps 44.98, off with 200 fps 199.3. Mode changes: nothing to build, the swap takes the screen's geometry at every copy; a depth change under a drawable drops its frames until the depth is back (`swap:mode`). Gamma: `SetDeviceGammaRamp` from a GL window reaches `GAMMA_SET` on the native path (`swap:gamma`), nothing to build. Background screens: frames dropped while `SCREEN_GET` shows no `FOREGROUND` (`swap:dropped` by a report of its own; `tools/vm/gl-dosbox.sh`: gldemo through two and three round trips of a full-screen DOS box, 50000 to 60000 frames dropped each, the copies back each time). **The VBE path's gap** (4.6): measured, 260 ms from the VBIOS's first write to nv50.drv's report, and no swap of the program in it (`docs/ddi/runtime.md` 15a); no mini-VDD hook was built, the swap asks `SCREEN_GET` last instead. Quake 2 3.14: full screen `demo1` at 640x480 277.7, 800x600 254.3, 1024x768 150.9, 1600x1200 143.7 fps and 640x480 at 16 bpp 283.9; `gl_swapinterval` 1 60.1 fps and 0 281.8 with the setting "application"; `vid_fullscreen` 0/1 ten times (22 mode sets, all 0) with the same timedemo after; Alt+Tab to Notepad and back three times; a full-screen DOS box twice beside its window (9711 frames dropped) and the timedemo after it. Different from the plan: the interval's default is the extension's 1 (so under the setting "application" a program that never asks is held to the refresh rate); `SCREEN_GET` twice a swap; `gl_os.front`, `gl_drv_finish`, `gl_drv_swap_interval` are new in gl/'s interface. Open (`docs/open-points.md` 6): blanks missed by the poll under host load, the VBE path's way back from a DOS box in the VM, the owner's look at tearing |
| G8 | Vertex arrays, `glDrawElements`, `glArrayElement`, the locked-array reuse; a second texture unit, `GL_ARB_multitexture`, `GL_EXT_texture_env_add`; stencil, colour mask, polygon offset, clip planes | `make test`; `gl-gpu` and `gltest arrays mtex envadd cva clip`; each extension's `caps.c` row in its own commit after the guest run. **Done 2026-11-16** (the host part 2026-11-15, merged in 842c742; the card and the guest 2026-11-16, below): `gl/arrays.c` (the client arrays and their queries, `glInterleavedArrays`, `glArrayElement`, `glDrawArrays`, `glDrawElements` of the three index types, `glDrawRangeElements` and its EXT name, `glLockArraysEXT`/`glUnlockArraysEXT`); a draw copies the element range it reads into the ring (raw where the hardware fetches the client's format, else converted; interleaved arrays once), one hardware array per program input, constants for arrays that are off, indices inline less the range's first; the arrays enabled at the lock are copied once and reused while pointer, size, type, stride and their ring segment hold. Two texture units: per-unit binding, environment, `GL_TEXTURE_2D`, texture matrix stack and coordinates, `glActiveTextureARB`, `glClientActiveTextureARB`, `glMultiTexCoord*ARB` (32 forms derived from one), unit u as stage u. User clip planes: `glClipPlane`/`glGetClipPlane` in eye coordinates into the generators' clip distances. `GL_BGR_EXT`/`GL_BGRA_EXT` in `glTexImage2D`, `glTexSubImage2D`, `glReadPixels`. Stencil, colour mask and polygon offset were G1's; G8 tests them as Quake III uses them. The generator takes `gl/gen/glext.in` (38 extension entries, checked against Mesa's `glext.h`). Rule 1: the host part left its rows (`GL_ARB_multitexture` with `GL_MAX_TEXTURE_UNITS_ARB` 2, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`, `GL_EXT_bgra`, `GL_EXT_draw_range_elements`, `GL_MAX_CLIP_PLANES` 6) pending, working under `GL_OPT_EXT_TEST` only, each row's commit prepared on the local branch `g8-caps`. Host: `test_gl_arrays` 1636 checks (a vertex-fetch model in `fake.c`: every array format and type, five ways of drawing, the lock), `test_gl_mtex` 10677 (2028 two-unit pixel programs in the interpreter against table 3.11 applied twice; clip distances against plane . eye position), BGRA in `test_gl_tex`/`test_gl_read`; scene groups `arrays`, `cva`, `mtex`, `envadd`, `clip`, `stencil`, `bgra` (26 scenes), every one through gl/ in `test_gl_scenes` without a GL error and with its model checked on the host's Mesa: `build/gl-ref` (llvmpipe, 348 checks, 0 failures, the 34 checks about gl/'s own limits known). No shared-generator change (no new key bit). Different from the text above: the scenes' names; `glDrawRangeElements` belongs to `GL_EXT_draw_range_elements`' row, not `GL_EXT_bgra`'s (5.4); a glClear under a partial stencil mask still clears every bit (logged); `GL_OPT_EXT_TEST` is no gl32 registry switch (4.8), so `gltest`'s G8 groups run on a build with the rows. **The card and the guest (2026-11-16)**: merged into p0-hw-bringup (842c742; `caps.c` keeps G7's `procs` for WGL rows beside `glext.in` for GL rows; `basic/errors` takes `WGL_` names). Card B: `gl-gpu arrays cva mtex envadd clip stencil bgra` 126 checks in the three configurations, 0 failures at the first run and at a second, nothing changed in gl/ (the first card use of the per-attribute arrays at client strides, the 8_8_8_8 colour fetch, constants through `VTX_ATTR`, U16 index pairs, sampler 1, clip distances under GL's viewport: `docs/hw/3d.md`); `make hw-test` passed, the whole `gl-gpu` 536 checks. The VM through `OPENGL32.DLL`, on a build with the six rows: `gltest arrays cva mtex envadd clip stencil bgra` 129 checks at 32 bpp and 130 at 16 bpp, 0 failures; the rows are in `caps.c`, one commit each (0ce4bec..e247330), `GL_EXTENSIONS` 132 bytes. The whole `gltest` 715 checks (716 at 16 bpp), 0 failures; `gates.sh` green on a quiet host (ddtest 272 lines, d3dtest 296, legacy 109, d3d8test 352, fsaa 144, gammatest 175, 0 failures). Quake 2 3.14 (`timedemo 1`, `demo1`, the driver's vsync off) reads the six new names in `GL_EXTENSIONS` and uses none (it looks for `GL_SGIS_multitexture`, not the ARB name, and for no CVA), so its path is G7's: in a window at 640x480 281.0 fps (G6: 276.8), full screen at 1024x768 214.4 and 214.9 (G7's one run: 150.9; G6's window at 1024x768: 215.7), no stub, `FAULT` or `[E]` line, no frame dropped (`docs/compat.md`). For G9: `glReadPixels` of depth and stencil; the census of Quake III with these extensions reported |
| G9 | `glReadPixels` for depth and stencil; `glCallList` as an accepted no-op for an undefined list; Quake III | **gate 8.3**. **Done 2026-11-16** (commits bf29300..220183b and the documents' one): `glReadPixels(GL_DEPTH_COMPONENT)` and `(GL_STENCIL_INDEX)` copy rows of the Z32_S8_X24_FLOAT buffer out by M2MF (`pushbuf` `pb_nv50_m2mf_out`, after GRAPH_SERIALIZE) into the staging buffer, the CPU converts: depths clamped and by table 4.7 into the seven element types, stencil indices masked to the type or as floats, pack alignment, y flip, clipping; no depth (stencil) bits in the pixel format: GL_INVALID_OPERATION; stencil as GL_BITMAP refused and logged. On the card the element is the depth float in bytes 0-3 and the stencil in byte 4 (`docs/hw/3d.md`). `glCallList`/`glCallLists` accept every list as one that is not defined (no list ever is: `glNewList` stays a stub), between `glBegin`/`glEnd` too, logged once; `glIsList` FALSE, `glDeleteLists` a no-op. Host: `test_gl_read` (710 checks: the fake channel clears depth and stencil and carries out M2MF copies), `test_gl_state` (the lists), `test_pb_nv50`. Scenes `read/depth`, `read/stencil`, `lists/undefined`, `compat/unit-numbers` (models on the host's Mesa: `gl-ref`, one known difference); card B: `make hw-test` with `gl-gpu` 598 checks, 0 failures; the VM: `gltest` 777 checks, `bpp=16` 778, 0 failures; `gates.sh` green (ddtest 273 lines, d3dtest 296, legacy 109, d3d8test 352, fsaa 144, gammatest 175, 0 failures; `pushbuf/` gained a function the HAL links but does not call). **Quake III** (the owner's CD; `docs/compat.md` has the runs): 1.11 and, after the CD's 1.32 point release (installed in the guest on C:, its files put on the games disk from the host: environment.md's rule for E:), 1.32 complete `timedemo 1` of `demo001` and `demo four` at 1024x768x32 with the defaults (236 and 234 fps) and with `r_ext_multitexture 0`, `r_ext_compiled_vertex_array 0`, `r_primitives 1` and `3`, `cg_shadows 2`, `r_flares 1`; no stub called, no `FAULT`, no frame dropped; q3dm0's mirror and portal right in the screenshots. Different from the plan: neither version reads depth for its flares (the code is disabled in the binaries; `r_flares 1` adds no flare), and nothing reaches `glCallList`; the one fault Quake III showed was `r_primitives 3`'s dark multitextured world, the game passing unit numbers 0 and 1 to `glMultiTexCoord2fARB`, now taken as the units as Mesa does (logged once; a new scene group `compat` holds what a game needs beyond GL). Whole-buffer read-backs are slow in the VM (the staging buffer is read through BAR1: `r_measureOverdraw` about 2 frames a second; `docs/open-points.md` 6). Not done: the owner's look (gate 8.3), the i3 |
| G10 | Fog; `GL_EXT_texture_filter_anisotropic`; `GL_NV_fog_distance` if its scene passes; `glHint`; Wolfenstein | `gltest fog aniso fogdist`; **gate 8.4**. **Done 2026-11-16** (the host part: commits 1a6efcc..7c53348, on p0-hw-bringup's 7ab31a2): `glFog{f,fv,i,iv}` with table 6.8's state, queries and errors (`state.c`, `get.c`); `GL_FOG` drawn as the generators' table fog in GL's mode, the factor per pixel after the texture stages, on GL's eye-space distance: GL's semantics needed a shared-generator change, made for OpenGL only. `ff_fog_distance` (shader/frontend/ffkeys.c), applied by `gl_ffmap_keys` after `ff_build_keys`, sets two key fields in the keys' former pad bytes (`FF_KEY_VERSION` 5): `ffvs_key.fog_eye` (the vertex program writes the signed eye z, or \|eye xyz\| for `GL_EYE_RADIAL_NV`) and `ffps_key.fog_abs` (the pixel program takes \|FOG0\| per fragment for `GL_EYE_PLANE_ABSOLUTE_NV`, GL's default: an absolute value per vertex fogs a primitive that crosses the eye plane by the interpolation of \|z\|, Mesa's issue 15407); `ff_d3d_state` is unchanged and the HAL never calls the function. Evidence that Direct3D is untouched: a digest of what 4200 Direct3D states compile to (`test_ffkeys`, recorded before the change, 1db68e48) is the same after it, and `hal32/tests`' output is unchanged; `test_ff` and `test_ff_nv50` (interpreter, NV50 simulator) check OpenGL's fog against a reference from the specifications at 108 vertices and 90 fragments across the eye plane. The fog colour, end, 1/(end - start) and density are the pixel constants (start == end fogs everything, as Mesa). `glHint`: the five GL 1.1 targets kept, none followed, a mode not followed logged once a target. `GL_NV_fog_distance` (glFog/glGet of `GL_FOG_DISTANCE_MODE_NV`, default `GL_EYE_PLANE_ABSOLUTE_NV`) and `GL_EXT_texture_filter_anisotropic` (`GL_TEXTURE_MAX_ANISOTROPY_EXT` per texture into the TSC's anisotropy, 16 at most, on a linear minification only; `GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16) pending in `caps.c`, each row's commit on the local branch `g10-caps`; the tab's forced anisotropy through the new hook `gl_os.aniso` (gl32: `glv_settings`, at most every 250 ms), asked once a batch, as the HAL's rule; `glGetTexParameterfv/iv`. Host: `test_gl_fog` 81 checks (810 fragments in the interpreter against GL 1.1 3.10 per pixel: a floor and a wall under a frustum, across the eye plane under glOrtho, two texture units then fog, start == end, density 0, the three distance modes), `test_gl_aniso` 45 (the TSC field for 1 to 16 and a point minification, the forced levels), `test_gl_state` 134 (the hint's log). Scene groups `fog` (7 scenes), `fogdist` (3), `aniso` (4, `forced` judged only when the driver forces), in `test_gl_scenes` without a GL error and on the host's Mesa: `build/gl-ref` 412 checks, 0 failures, 36 known, every G10 scene but `fog/across` (Mesa 26.0.8 takes \|z\| per vertex; ref/mesa's 27.0-devel per fragment, as gl/). gl-gpu runs `aniso` once more under a forced 16; gltest gives the scenes the tab's anisotropy and has `aniso:forced`. Different from the text above: the fog's depth is GL's eye distance through new key fields, not w; the 1.41 Wolfenstein source never uses anisotropy (5.2); `glGetTexParameter` came with the extension (it was G19's). **The card, the guest and Wolfenstein (2026-11-16)**: merged into p0-hw-bringup (773ba4f; the conflicts with G9: the generated table, regenerated; the scene tables; G10's fog quad helper renamed `ezquad` beside G9's `zquad`; the tools' comments; the documents); `make test` with test_ffkeys' digest 1db68e48 as recorded, `hal32/tests`' output unchanged, gen-check, gl-ref-check, shader-hw-check and `make win98` green. Card B: `gl-gpu fog fogdist aniso` 102 checks in the three configurations and the forced 16, 0 failures at the first run and at a second, nothing changed in gl/: the fog's absolute value per fragment runs on the card as in the simulator; the mip level under anisotropy is the extension's (a 16:1 footprint at 1, 2, 4, 16 samples level 4, 3, 2, 0; 4:1 at 16 level 0; 4:4 level 2; llvmpipe the same; `docs/hw/3d.md`). The VM through OPENGL32.DLL on a build with the three rows: `gltest fog fogdist aniso` 96 checks (97 at 16 bpp), `gltest aniso:forced` 31 (32), 0 failures, the tab's anisotropy put back; the rows in `caps.c`, one commit each (9338f36, 0ef1a0a, fac12ce). **Return to Castle Wolfenstein 1.0** (`docs/compat.md`): the single player takes pixel format 1, uses `GL_ARB_multitexture`, `GL_EXT_compiled_vertex_array`, `GL_EXT_texture_env_add`, `WGL_EXT_swap_control` and ignores anisotropy and fog distance by the owner's config (with their cvars on, radial fog is used and anisotropy still ignored by the binary); its intro, menus, `cutscene1`, escape1 up to the guard's Luger, village1's fog; 142 to 160 fps at escape1's first view (`cg_drawFPS`, `com_maxfps 0`); the multiplayer loads mp_beach; no stub called, no `FAULT`, no frame dropped. **Fixed**: the intro's letterbox bars showed noise: the game draws them at window depth 0 under `GL_LEQUAL` on a depth buffer it never cleared, and the Z32_FLOAT buffer's stale VRAM holds depths below 0 and NaNs; gl/ clears a drawable's new buffers once (colour 0, depth 1, stencil 0; 6b4c945 with `test_gl_read`; scene `basic/fresh`, 73de7b8: on card B without the fix 5 and 688 pixels wrong, with it none). Then `make hw-test` with `gl-gpu` 711 checks; the whole `gltest` 881 checks, 882 at 16 bpp, 0 failures; `gates.sh` green (ddtest 272 lines, d3dtest 296, legacy 109, d3d8test 352, fsaa 144, gammatest 176, 0 failures, no FAULT line; nothing built while it ran); Quake III 1.32 `demo four` 229.0 and 234.5 fps with the defaults in two runs (G9: 232.6 to 234.9). Different from the text above: no game of the three sets a texture's anisotropy (Wolfenstein's 1.0 ignores the extension, 5.2); fog distance only in the single player and only with its cvar on; the new buffers' clear. Open: the multiplayer patch for `checkpoint` (gate 8.4; not on the owner's disc, not downloaded), the owner's look, the i3 |
| G11 (optional) | Forced FSAA from the tab: a multisampled back buffer and the resolving copy | `gltest basic` at 2x, 4x, 8x; edge samples against `core/msaa.h`'s model. **Done 2026-11-16** (commits 53331a4, c53fa6f, 07b4289, 1b188b4, 07b1abf): the tab's `fsaa` (2, 4, 8: the levels Direct3D forces and the card passed in F1; 3 is 2 as `nv50_ms_level` makes it) through the new hook `gl_os.fsaa`, asked when a drawable's buffers are made (gl32 reads the settings afresh); the drawable gets a colour buffer and a Z32_S8_X24 buffer at the level, core/msaa.h's kinds (0x70/0x78/0x79, 0x61/0x62/0x63; 4x/8x compressed as the HAL's forced shadows and Z companions), bound in elements with MULTISAMPLE_MODE, multisample rasterization on, the sample mask every sample, and points by the D3D raster rule (the OGL rule covers an uneven cross of samples, the D3D one GL 1.3's multisample square: measured, docs/hw/3d.md); its single-sampled colour buffer stays and is what the swap, a front present and a colour `glReadPixels` copy, written first by the HAL's own resolve (`nv50_ms_resolve_blit` at `NV50_MS_RESOLVE_PHASE16`, the 2D engine's bilinear box mean, 8x through a 2w x h intermediate: the same filter, origin and sample positions as Direct3D's, so the two pictures are one model's) when something was drawn since the last one. `glReadPixels` of depth gives the mean of the pixel's samples (on a plane the depth at its centre, the 1x answer), of stencil the centremost sample (2x, 4x sample 0, 8x sample 3); ARB_multisample allows any function and recommends the centremost. No pixel format, extension or limit changes (rule 1: nothing new is reported). Memory: a level falls back one at a time, logged, while the drawable's buffers would leave less than 128 MB of what `gl_os.vram_free` reports (gl32: the core's heap less every buffer object, `BO_STATS`), exceed 8192 elements across or down, or BO_ALLOC refuses them (1600x1200x32 at 8x takes 198 MB and fits the 1 GB card: `gldemo full=1600x1200x32` at the tab's 8x in the VM got its 202500 KB with 920 MB free, 122 fps, its corner checks passed; the fallback itself ran on the host only). Host: `test_gl_fsaa` 357 checks over the fake channel, which now clears every sample and carries out bilinear blits. Card B: the scenes' models cover each sample (`gls.ms`) and a group `fsaa` judges a triangle's edges against `nv50_ms_tri_cover` (plain and blended), the depth mean and the centremost stencil; every group at 2x, 4x and 8x in BGRA8 and B5G6R5, `gl-gpu` 2954 checks in `make hw-test`, 0 failures. The VM through OPENGL32.DLL: `gltest fsaa:forced` (the tab set to each level, every group on the three windows, put back) 2959 checks, `bpp=16` 2960, `swap` at 4x 167, the whole `gltest` 1168 (1169 at 16 bpp, the new group `fsaa` at 1x among them), 0 failures; `gates.sh` green on the final build (ddtest 272 lines, d3dtest 296, legacy 109, d3d8test 352, fsaa 144, gammatest 176, 0 failures, no FAULT line; nothing built while it ran). Games at 1024x768x32 in the VM (docs/compat.md "Forced FSAA in the OpenGL games"): Quake III 1.32 `demo four` 281-287 fps at 1x, 200.8 at 2x, 152.1 and 152.4 at 4x, 110.8 at 8x; the Unreal Tournament 2003 demo's OpenGL fly-by 197.4 to 198.3 at 1x, 124.4 at 2x, 90.8 and 90.9 at 4x, 62.5 at 8x (Direct3D's forced 4x: 129.0 against 249.3); the zoomed screenshots show smooth edges and textures as at 1x; no stub, `FAULT`, fence timeout or dropped frame; the owner's game files as before. On card B the resolve takes 0.45, 0.71 and 1.86 ms at 1024x768 at 2x, 4x and 8x and the copy to the screen 0.37 ms (docs/hw/3d.md). Fixed on the way: points by the OGL raster rule under multisampling (an uneven cross of samples), and compression asked for buffers below 64 KiB (the VxD refused them with an `[E]` line each). Different from the plan: the resolve writes the drawable's single-sampled buffer and the copies read it, rather than the resolve being the swap's copy (4.6); forcing covers windowed programs too (Direct3D's only full-screen flip chains). Not done (docs/open-points.md 6): an application's own multisampling (no pixel format with samples, no `GL_ARB_multisample`), a resolve straight into the window, the i3, the owner's look |
| G12 (by demand; parts of it are pulled into G16-G21 by the added games) | The rest of GL 1.1, in the order programs ask: lighting and materials (GL's model differs from D3D's in the specular term and the spotlight: new key bits and formulas in `shader/frontend/ffvs.c`, tested against the interpreter like every other), texture coordinate generation and the texture matrix, `GL_BLEND` environment, alpha/luminance/intensity textures, display lists, `glDrawPixels`/`glCopyPixels`/`glBitmap`, attribute stacks, `glDrawArrays`, `glGenTextures`, 1D textures | each with its scenes; `docs/open-points.md` holds what is still a stub. **Lighting and materials, coordinate generation and the texture matrix done on the host 2026-11-16 with G21** (its row below): the rest (`GL_BLEND` and the luminance formats since G5, `glDrawArrays` and `glGenTextures` since G8; display lists, pixel rectangles, attribute stacks, 1D textures) waits for a program that asks |
| G13 | The bare-metal kit (`make baremetal`) with nv50gl.dll; the i3 runs; the soak | **gate 8.5** |
| G14 | Documents (section 12) for the first group | |
| G15 | `tools/linux/glstrings.py` and the `GlCensus` switch (5.3); the tool run over every added game's files from the owner's games directory; a first census run of each game on whatever the driver has by then (it may fail early: the log still names what was asked) | `make test` (the tool on a fixture PE file); per game a table in `docs/compat.md`: driver name, pixel format request, extensions looked for, entry points bound and called. The unverified rows of 5.3 are rewritten from it, and this plan's 5.4 corrected before G16. **Host part done 2026-11-15**: the tool and its test (`tools/linux/tests/test_glstrings.py`, in `make test`: PE32/PE32+ fixtures built byte by byte, a MinGW DLL, imports compared with `check_imports.py`), run over `$GAMES_SRC` with installers read in memory or inflated into `tmp/` (the Wolfenstein ISO's Wise payload); `docs/compat.md` "OpenGL in the owner's games"; 2.2, 5.2-5.4 corrected. Different from the text above: strings give the entry points bound, not called (Wolfenstein and the Unreal renderers bind all of GL 1.1), so "called" waits for the census; of the added titles only Unreal Tournament and the Unreal Tournament 2003 demo are in the directory (Deus Ex's renderer is read too). Open: `GlCensus` in the ICD and the census runs; the other titles once the owner supplies them (`docs/open-points.md` section 1) |
| G16 | The Quake III-engine group: `glColor4ub`, `glNormal3fv` (accepted, unused without lighting), `glDrawArrays`, `glFrustum`, `glRotatef`, `glPointSize`, `GL_EXT_texture_edge_clamp`; `GL_EXT_point_parameters` if its scene passes; whatever G15 found for Alice and Allied Assault, each as its own commit and scene | `gltest edge drawarrays points`; **gate 8.6** game by game |
| G17 | For the first Unreal renderer: `glGenTextures`, `glTexParameteri`, `glMultMatrixf`, `glFlush`, `wglShareLists` across windows, the select-mode calls accepted; pixel format selection for its 24/32/8 and 16/16/0 requests checked with `gltest pf` | Unreal and Unreal Tournament with the 432-level renderer. G15: the owner's Unreal Tournament carries the later renderer and Unreal is not supplied, so no owner's binary runs the 432 renderer: the step's entry points go into G18's run of the later one. **Done with G18 (2026-11-16)**: the later renderer's intro and botmatch log no stub line, so every entry it calls is implemented (`glGenTextures`, `glTexParameteri`, `glMultMatrixf` and `glFlush` are since G5-G9; which of them it calls waits for the census) and the selection-mode entries are not called outside the editor; it creates one context at a time, so `wglShareLists` across windows is not reached by the game (`gltest share` covers `DrvShareLists`); its 24/32/8 and 16/16/0 requests get formats 1 and 3 |
| G18 | `GL_EXT_texture_env_combine` (and `GL_ARB_texture_env_combine` under the same test): `ffmap` from combine state, new key fields where D3D has no form, units 3 and 4, `GL_EXT_texture_lod_bias`, fog with multitexture, `GL_EXT_secondary_color` only if G15 shows the shipped renderer needs it (G15: the owner's renderer looks for it, behind `UseVertexSpecular`, optional) | `make test` (interpreter), `gl-gpu` and `gltest combine mtex4 lodbias`; **gate 8.7**. **Done 2026-11-16** (commits ccf496a to 7f772c2). The mapping (`gl/tex.c` `gl_tex_combine_stage`): sources TEXTURE, CONSTANT (the unit's environment colour), PRIMARY_COLOR, PREVIOUS are the stage arguments TEXTURE, CONSTANT, DIFFUSE, CURRENT, the operands their COMPLEMENT and ALPHAREPLICATE modifiers; REPLACE, MODULATE, ADD, ADD_SIGNED, SUBTRACT, INTERPOLATE are SELECTARG1, MODULATE, ADD, ADDSIGNED, SUBTRACT, LERP (Arg2 as arg0); scale 2 and 4 of MODULATE and scale 2 of ADD_SIGNED are MODULATE2X, MODULATE4X, ADDSIGNED2X. **New key fields where Direct3D has no form** (`ffps_stage`, `FF_KEY_VERSION` 6, all 0 for Direct3D, test_ffkeys' digest 1db68e48 unchanged): `cshift`/`ashift` (the result times 2 or 4 before the saturation: every other function's scale), `carg3`/`aarg3` with the operations `FF_TOP_GL_ADD4` and `FF_TOP_GL_ADD4SIGNED` (combine4's sums of two products) and the selectors `FF_TA_GL_ZERO` and `FF_TA_GL_TEX0 + n` (combine4's GL_ZERO and GL_TEXTUREn_ARB), taken only from a stage marked `ff_tss.gl`. U16: the per-stage constant, LERP's operand order and the shift before the saturation behave as the extension needs in the interpreter, in the NV50 code and on the card. Tests: `test_ff` (1125 scaled and 88 OpenGL operation cases against the reference; `test_ff_nv50`; `shader-gpu ff` on the card, 72289 checks), `test_gl_combine` (26494 random two-unit environments against a reference from the extensions' text), `test_gl_texlod`; `gl-gpu combine combine4 lodbias texlod edge` 144 checks on card B, the whole `gl-gpu` 855; `gltest` 1025 checks (1026 at 16 bpp) with the seven rows reported; `gl-ref` 560 checks; 0 failures. **Different from the text**: no `mtex4`: two units stay (Unreal Tournament runs with two; a third and fourth change the immediate layout and the array binding, which the lighting and coordinate-generation work of G12/G21 is changing at the same time: after it, with one-pass fog as the reason). `GL_EXT_secondary_color` is not offered: the renderer runs without it (`UseVertexSpecular` falls back). Added beyond the text: `GL_SGIS_texture_lod` and `GL_EXT_texture_edge_clamp` (the renderer sets `GL_TEXTURE_MAX_LEVEL` and `GL_CLAMP_TO_EDGE` unasked), `glGetTexEnv`, a log line for the first GL error of each entry and for each new pixel program's stages. Unreal Tournament: `docs/compat.md`; gate 8.7's evidence in `docs/hw/STATUS.md` |
| G19 | For Serious Sam: table-driven `glGet*`, `glIsEnabled`, `glGetTexEnviv`, `glGetTexLevelParameteriv`, `glPixelStorei`, `glFrontFace`, `glTexEnvi`, luminance and luminance-alpha textures, the texture matrix, polygon mode point and line with their offsets, `wglGetSwapIntervalEXT` | `gltest get lum texmat pixelstore` |
| G20 | The depth read-back inside a frame: measured with the demo; then either left, or `GL_NV_occlusion_query` over the 3D class's sample counter (checked against Mesa's `nv50_query_hw.c`, first on the card) | `gl-gpu query`, `gltest query`; **gate 8.8** |
| G21 | For Unreal Tournament 2003, in the order G15's census gives: GL lighting and materials in `ffvs.c` (new key bits, the interpreter, the card), texture coordinate generation, cube maps, `GL_ARB_texture_env_dot3`, precompressed S3TC and the encoder per D6, a vertex-buffer extension only if the game refuses without. G15's strings put first `GL_EXT_bgra` with `glDrawRangeElements` (without them the renderer does not start), then the ARB combine (G18), cube maps, lighting, coordinate generation and the texture matrix; dot3 and a buffer extension are not needed by the demo, S3TC is optional | each with its scenes on the host, the card and in the guest: `light texgen cube dot3 s3tc`. **Host part of lighting, coordinate generation, the texture matrix and cube maps done 2026-11-16** (commits 2c9e8f4..5d429c5 and the documents, on p0-hw-bringup's 5b1e647; the combine is G18's, worked on apart). The shared vertex generator takes OpenGL's rules through new key fields Direct3D's keys never have, set by `ff_gl_vertex` (shader/frontend/ffkeys.c) after `ff_build_keys`, as G10's `ff_fog_distance`: `ffvs_key.gl_light` (`FFVS_GLL_MODEL`: the infinite viewer at (0, 0, 1), the spot rho^exponent where rho > cos(cutoff), no range, the diffuse term max(N.L, 0) not clamped at 1, the specular term max(N.H, 0)^shininess where N.L > 0; `FFVS_GLL_SUMSPEC`: GL 1.1's single colour, the specular term in COLOR0 before the clamp, COLOR1 0, the pixel key's `specular_add` cleared), `gl_pad[3]`, `tc_glgen[8][4]` (the mode of each of s, t, r, q: OBJECT, EYE, SPHERE with GL's eye down -z, REFLECTION, NORMAL; the planes at `FFVS_C_TEXGEN(i)`, WV(1)..WV(4)'s slots, which only Direct3D's blending reads); `FF_KEY_VERSION` 7; no pixel key field is new. Direct3D unchanged: test_ffkeys' digest of 4200 Direct3D states compiled to NV50 code stays 1db68e48, `hal32/tests`' output is unchanged. `test_ff`/`test_ff_nv50` check 88 lit vertices against 2.13.1 and 72 vertices' generated coordinates against 2.10.4 on the interpreter and the NV50 simulator (148630 and 260144 checks). gl/: `light.c` (glLight, glLightModel, glMaterial, glColorMaterial, tables 6.9-6.11, the colour material tracking the current colour), `texgen.c` (glTexGen per unit), `ffmap.c` (GL's lights by type in the generators' slot order, the material, the normal matrix, the planes, the texture matrix as COUNT4 and PROJECTED where q may not be 1), normals drawn (a 64-byte immediate layout for the primitives that read more than the 36-byte one, normal arrays), projected coordinates exact (a q other than 1 widens an immediate primitive at its vertex; arrays of four components; before, s and t were divided on the CPU), cube maps in `tex.c` (bindings, faces, completeness, `g3d_tex`'s cube layout, a CUBE TIC entry, `G3D_SAMPLER_CUBE`). Host: `test_gl_light` 285 checks (336 lit vertices), `test_gl_texgen` 108 (288 vertices, 60 projected fragments), `test_gl_cube` 109 (320 cube samples), `test_gl_util`'s `gl_powf`. Scene groups `light` (8 scenes), `material` (5), `texgen` (5), `texmat` (5), `cube` (7), on the host's Mesa: `build/gl-ref` 534 checks, 0 failures, 42 known (the two new: `cube/incomplete-2d`, Mesa takes the next enabled complete target). `GL_MAX_LIGHTS` 8, `GL_ARB_texture_cube_map`, `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048 pending in `caps.c`, each row's commit on the local branch `g21-caps`. Different from the text above: GL's diffuse term needed its own rule too (found by the host test's random normals); the texture matrix and q needed a wider immediate layout; two-sided lighting is kept, not drawn; the cube map size limit is 2048, not the 2D 4096 (a 2048 cube map is 128 MiB with its levels). **Merged, the card and the guest 2026-11-16** (the merge 18f0a81): G18 had changed the pixel side of the same keys (`FF_KEY_VERSION` 6), this step the vertex side (6 and 7); the structs merged field by field (`ffvs_key` 104 bytes, `ffps_key` 136) under `FF_KEY_VERSION` 8, cube completeness in `tex.c` taken per face with G18's base and maximum level; test_ffkeys' digest stays 1db68e48. Card B: `make hw-test` passed at the first run, `gl-gpu` 960 checks with `light` 30, `material` 18, `texgen` 15, `texmat` 18, `cube` 24 in the three configurations (the paths never run before: the 64-byte layout's fetch, normal arrays, PROJECTED per fragment, the CUBE TIC entry and `g3d_tex`'s face layout, a 2048 cube map; docs/hw/3d.md). The VM on a build with the three rows: `gltest light material texgen texmat cube` 108 checks at 32 bpp, 109 at 16 bpp, 0 failures; the rows committed one by one (d2560b2, ae502d5, c9b078a). Open: a mipmapped cube map on the card, two-sided lighting, the separate specular colour (docs/open-points.md); dot3, S3TC and the vertex buffers stay as the census decides |
| G22 | Unreal Tournament 2003's runs, the comparison with the Direct3D renderer, the i3 | **gate 8.9**; documents. **The VM's runs done 2026-11-16** (docs/compat.md "Unreal Tournament 2003 demo 2206 with its OpenGL renderer in the VM"): the demo, already installed on C:, with `-ini=`/`-userini=` copies of the owner's files and `RenderDevice=OpenGLDrv.OpenGLRenderDevice`. It picks pixel format 1 and finds `GL_EXT_bgra`, `GL_ARB_texture_cube_map`, `GL_ARB_texture_env_combine`, `GL_NV_texture_env_combine4`, `GL_EXT_texture_lod_bias`, `GL_ARB_multitexture`; draws with `glDrawRangeElements` from client arrays on two units. Two things it sets without asking were missing and are built, each with a host test and a scene: `glEnable(GL_RESCALE_NORMAL)` (`GL_EXT_rescale_normal`, 7055b41, reported after card B and the VM: 9912f22) and `GL_TEXTURE_WRAP_R` on cube maps (kept and answered, 55d0f6d). After them no GL error and no stub line. Its fly-by first ran at 134 fps against Direct3D's 249: a profile of the guest (`tools/vm/eipsample.py`) found 48 % of the CPU's time in the fence wait of the `glFinish` it calls every frame, the frame's commands having left only there; `gl_draw_done` now kicks a batch after the draw that fills 4096 words (ee120a1): fly-by 197 to 199 fps (Direct3D 249 to 250), botmatch 115 (Direct3D 131 to 136; the 241.7 on record for it was measured with the game's timer miscalibrated). A ten-minute botmatch ran. Regression on the final build: `make hw-test` (`gl-gpu` 981), `gates.sh` green, `gltest` 1151 and 1152 (16 bpp), Quake III 1.32 `demo four` 285.2 and 290.5 fps (233 to 235 before the kick), Unreal Tournament's fly-by with two units 224.7 and 227.5 (189 to 191 before). Not done: the owner's look, the i3, the vertex copies (`GL_NV_vertex_array_range`), a played match and the menus |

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

**The added games** (expectations, nothing measured):

- The Quake III-engine group draws like Quake III with heavier scenes
  (Jedi Knight II, Soldier of Fortune II and Allied Assault are 2002
  games): expected well above 100 frames a second at 1024x768x32; the
  gate asks for a completed run and at least 60.
- Unreal and Unreal Tournament's first renderer is immediate mode, one
  triangle fan per polygon, with a texture bind per surface: its speed is
  the cost of `glBegin`/`glVertex`/`glEnd` and of state changes, the same
  path as Quake 2. Expected above 100 in the fly-bys; gate 60.
- Serious Sam is built to scale and reads its own state cache and the
  depth buffer: with synchronous depth reads each flare costs a full
  drain of the frame so far, and scenes with many flares can fall to a
  few tens of frames a second until G20. Gate: 60 on the demo's average
  after G20; the number before G20 is recorded as the reason for it.
- Unreal Tournament 2003 has the same content on this driver's Direct3D
  path, which is the yardstick: **the OpenGL fly-by and botmatch within
  20 % of the Direct3D results on the same build**, both recorded. A
  larger gap is looked into with the profile before the gate is signed.
  Without a vertex-buffer extension the game's static meshes are copied
  into the vertex ring every frame; if that is the gap, a buffer
  extension becomes G21's last item.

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
| No S3TC | Wolfenstein and Quake III load uncompressed textures: more VRAM, longer uploads | 1 GiB card; an encoder can follow if the owner wants the extension. At 8.4 (2026-11-16, the VM): the owner's config has Wolfenstein's compressed textures off anyway; its cgame loads took 3.9 s (escape1) and 6.7 s (village1) |
| Five of the eleven added titles have no published renderer source (Elite Force, Soldier of Fortune II, Alice, Allied Assault, Unreal Tournament 2003), Unreal's is unread, and the two with source differ from the retail builds (Serious Engine 1.10 against 1.00-1.07, Unreal Tournament 432 against 436) | the lists in 5.3 are wrong or incomplete; work appears at the gate | G15 before each group; `GlCensus` and the stubs in every run; gate 8.6 is signed game by game |
| Unreal Tournament 2003 needs GL lighting, coordinate generation, cube maps and combine at once, and perhaps S3TC or a vertex-buffer extension to start at all | gate 8.9 is the largest single piece of the phase and its size is not known until G15 | it is last; everything it needs is built and tested under earlier gates or as separate scenes first; the game's Direct3D renderer already runs on this driver, which gives a reference picture and a number, and is the answer if the owner stops the OpenGL mode short |
| GL lighting differs from Direct3D's in formulas the generators implement for D3D | wrong shading in Unreal Tournament 2003; or a change that disturbs the D3D path | new key bits, never a changed meaning of an existing one; the fixed-function suite (8110 checks) and `d3dtest` stay the regression gate for every `ffvs.c` change |
| S3TC: reporting it obliges compression of plain texels, which five games would then use by default | slow level loads or visible artefacts across games that ran well without it | D6; if an encoder is built, `GlExtOff` and a tab or registry default decide per installation; the earlier gates are re-run with S3TC on before it is reported by default |
| Synchronous depth reads in Serious Sam | low frame rates in flare-heavy scenes | G20: measure, then the occlusion query |
| Many games, each with its own driver-name checks, hardware tables and workarounds keyed on `GL_VENDOR`/`GL_RENDERER` (Serious Sam and Unreal read them) | a path chosen for a card that is not ours | the strings are fixed in 4.7; G15 lists each binary's vendor strings (Wolfenstein compares the lower-cased renderer string with a table of chips, of which "nvlegacy GeForce GTS 250 (NV92)" matches only "geforce"; Unreal Tournament's `OpenGlDrv.ini` has sections per vendor and renderer, none ours); a per-application override of the reported strings is added only on evidence |
| Texture memory with eleven games and no compression | VRAM pressure at high detail | the heap is about 975 MiB; `BO_STATS` in the gate logs; the ICD answers `GL_OUT_OF_MEMORY` and logs, never hangs |
| The CPU cost of the ICD's entry path under Windows 98's `OPENGL32.DLL` dispatch | lower frame rates than expected | section 9's order of suspects; the profile (`hal32/prof.c`'s method) can be linked into the ICD |

## 11. Unverified, and what settles each

| # | Assumption | Source | Settled by |
| --- | --- | --- | --- |
| U1 | Windows 98 SE's `OPENGL32.DLL` is present in the VM and on the i3 and loads ICDs through `OPENGL_GETINFO` and `OpenGLdrivers` | `ref/vmdisp9x/control.c`, `ref/softgpu` | G0 (strings in the DLL), G2 (it loads ours). **G0, 2026-11-15** (VM and i3 alike): OPENGL32.DLL is NT 4's, version 4.0.1381.4 (753808 bytes, 1999-04-24); it holds `Software\Microsoft\Windows\CurrentVersion\OpenGLDrivers` (capital D, single-byte; the NT key as UTF-16 too), all 18 `Drv*` names including `DrvValidateVersion` and `DrvSetCallbackProcs`, `MCD32.DLL` and `DCIMAN32.dll`. No OpenGLDrivers key exists yet. GDI32's `ExtEscape(QUERYESCSUPPORT)` for 0x1100-0x1102 answers -1 with error 87 while the same call for nv50.drv's own escapes (0x0C03, 0x4E3A) reaches the driver: GDI may filter the OpenGL escapes; G2 sees whether `OPENGL_GETINFO` itself reaches nv50.drv |
| U2 | The escape's answer is `{2, 1, name in single bytes}` in a 532-byte buffer | `ref/vmdisp9x/control.c:66-91` | G2; if the name must be wide, the log shows the lookup failing and the form is switched. **Settled 2026-11-15** (the loader's code at 0x78AB021C/0x78AB0086 of the VM's OPENGL32.DLL, then nv50gl.dll loading): GDI does pass `QUERYESCSUPPORT` for 0x1101 and `OPENGL_GETINFO` to nv50.drv's `Control` (G0's -1 was nv50.drv's own answer for an unknown code); the call is `ExtEscape(hdc, 0x1101, 4, &zero, 0x214, buf)`, the answer `long version` (must be 2), `long driver_version` (handed to `DrvValidateVersion`), the name in single bytes on Windows 9x; then `RegQueryValueExA` of that name under `OpenGLDrivers` (`REG_SZ`), `LoadLibraryA`. The pair of escapes is repeated before every pixel-format call on a window without an ICD format (`docs/ddi/runtime.md` 15a) |
| U3 | The `Drv*` set, signatures and call order match ReactOS's loader and Mesa's `gldrv.h` (written for NT) on Windows 9x; `DrvSetContext`'s table has 336 entries in that order | `ref/reactos/.../icdload.c`, `ref/mesa/.../gldrv.h` | G2: the ICD logs every export call with its arguments; `gltest basic` exercises entries from the table's start, middle and end. **Settled 2026-11-15**: they match. Required exports: `DrvCreateContext` or `DrvCreateLayerContext`, `DrvDeleteContext`, `DrvSetContext`, `DrvReleaseContext`, `DrvDescribePixelFormat`, `DrvSetPixelFormat`, `DrvSwapBuffers`, `DrvValidateVersion`. Order seen: `DrvValidateVersion(1)`, `DrvSetCallbackProcs(3, table)`, `DrvDescribePixelFormat(dc, 1, 0, NULL)` and `(dc, i, 40, pfd)`, `DrvSetPixelFormat(dc, i)`, **`DrvCreateLayerContext(dc, 0)` for `wglCreateContext`** (`DrvCreateContext` only when the layer export is missing), `DrvSetContext(dc, ctx, callback)`, the table's entries, `DrvSwapBuffers(dc)`, `DrvReleaseContext(ctx)`, `DrvDeleteContext(ctx)`; `DrvGetProcAddress(name)` and `DrvShareLists(a, b)` from their `wgl` calls. 336 entries in `GLDISPATCHTABLE` order, used from entry 7 to 319 by the scenes (`docs/ddi/runtime.md` 15a has the table) |
| U4 | GDI's pixel-format functions and `SwapBuffers` reach the ICD; the system appends its generic formats after ours | literature | G2: `gltest pf` lists what GDI describes. **Settled 2026-11-15**: they do; formats 1-3 are the ICD's, 4-27 the 24 generic ones, at 32 and 16 bpp. An ICD answering 0 formats is skipped (generic only): the `GlOff` and 8-bpp behaviour. `ChoosePixelFormat` picks format 1 (24/8) for (32, 24, 8), for Quake 2's (24, 32, 0), for (32, 24, 0) and for Unreal Tournament's (24, 32, 8), format 3 (16/0) for (16, 16, 0): a request without stencil still gets the stencil format, format 2 is reached only by a program that scores the formats itself (Quake III does) |
| U5 | Whether the ICD is entered with the Win16 lock held, and on which thread | - | G2: the HAL lock's census method in the ICD's log. **Settled 2026-11-15**: on the calling application thread, never with the Win16 lock (`_ConfirmWin16Lock` 0 in every export's line: load, pixel formats, contexts, the swap). The ICD may wait for the GPU and call USER inside an export (G7's vsync wait) |
| U6 | `GetRandomRgn(hdc, rgn, SYSRGN)` works on Windows 98 and in which coordinates | Microsoft's documentation | G0. **Settled 2026-11-15**: it works (GDI32 exports it, at bff24ea2) and returns the visible region in the DC's coordinates, not the screen's as on NT: a window whose client starts at 104,123 and whose right half is covered gives 0,0-156,213; a quarter covered gives two rectangles; GetWindowDC's region is relative to the window's corner |
| U7 | USER's rectangle calls and one ioctl per swap cost little | - | G0 timing. **Settled 2026-11-15** (the i3): GetClientRect + ClientToScreen 45 ns, GetRandomRgn + GetRegionData 109 ns, one GET_INFO DeviceIoControl 595 ns (VM 890 ns): a swap's bookkeeping costs about a microsecond |
| U8 | The linear addresses the VxD returns (pushbuffer, control page, BAR1) are writable from an ordinary process's ring 3, as they are for the HAL in the shared arena and for the tools | the HAL and `tools/win98` use them | G2's first kick. **Settled 2026-11-15**: they are (pushbuffer 0x82054000, control page 0xE3F65000 in gltest's process): the first kick's fence passes, the vertex ring, the program code and the read-back staging through BAR1 work; 714 checks read back through them |
| U9 | Winding, the provoking vertex (`PROVOKING_VERTEX_LAST`) and the 2D engine reading a block-linear source for the swap behave as Mesa's code implies | `ref/mesa/.../nv50_state.c`, `nv50_surface.c`; `shader-gpu rtcopy` covers the copy direction the HAL uses | G1 on the card. **Settled 2026-11-15** (card B, `build/gl-gpu`, `docs/hw/3d.md` "OpenGL's conventions"): with the y-flipped viewport GL_CCW is FRONT_FACE_CCW (the hardware decides facing on the stored picture; Mesa keeps front_ccw for window-system framebuffers), not the flipped sense 4.5 first assumed; PROVOKING_VERTEX_LAST 1 gives table 2.2 for all ten primitive types, GL_POLYGON's first vertex included; pixel centres land as GL's rule says and shared edges through centres are drawn exactly once, the left and top edges kept (the stored picture's top-left rule); lines by the diamond-exit rule; the 2D engine copies the block-linear back buffer to a pitch-linear surface exactly. Winding, provoking vertex and pixel centres each set wrong once fail their scenes |
| U10 | Which timedemos the owner's copies hold (`demo1.dm2`, `four.dm_68` or `demo001`, `checkpoint`) and that Wolfenstein's single player can replay a demo | the games' sources and common use | the owner's copies at each gate; where no demo exists the gate is the level played by the owner. **G15, 2026-11-15**: the owner's Wolfenstein 1.0 holds no demo (none in its six pk3 files): `checkpoint` comes with the multiplayer patch |
| U11 | The published sources match what the retail executables call | section 14 | the stubs' log lines in the gate runs. **G15** for Wolfenstein 1.0 against the 1.41 source: the retail binaries look for fewer extensions (no `GL_S3_s3tc`; the multiplayer no `GL_NV_fog_distance`) |
| U12 | Elite Force, Soldier of Fortune II, Alice and Allied Assault load `opengl32` and choose pixel formats as Quake III does, and use the entry points and extensions 5.3 assumes | the engine family | G15 (strings and imports), the census at gate 8.6 |
| U13 | Which OpenGLDrv the owner's Unreal and Unreal Tournament copies carry, and what the later one calls | the 432 source; the community continuation's file as an upper bound | G15, the census at gate 8.7. **G15, 2026-11-15**: Unreal Tournament carries the later renderer (linked 2002-09-07), its 13 extensions in 5.3; what it calls is the census's; Unreal is not supplied. **G18, 2026-11-16**: it runs; what it sets beyond what it finds: `GL_TEXTURE_MAX_LEVEL`, `GL_CLAMP_TO_EDGE` (5.3) |
| U14 | Serious Sam's retail engines call what Serious Engine 1.10 calls | the 1.10 source | G15, the census at gate 8.8 |
| U15 | Unreal Tournament 2003's OpenGL renderer: what it requires (S3TC, combine, a vertex-buffer or program extension), that it runs under Windows 98 SE in OpenGL mode, and that its benchmark runs with it | common knowledge only | G15; a first census run early, on the driver of gate 8.4, so that G21's order is known long before it starts. **G15, 2026-11-15, for the demo 2206**: it requires `GL_EXT_bgra` (and, by its strings' order, `glDrawRangeElements`); S3TC, combine3/4 and vertex buffers are optional; it names no program extension (5.3). Running under Windows 98 SE and the census are open |
| U16 | The per-stage constant argument, `LERP` and `DOTPRODUCT3` of the pixel key behave as GL's combine needs (operand order, the bias and scale of DOT3) | `shader/frontend/keys.h`, `FF.md` | G18's host tests against the extension's text, then the card. **Settled 2026-11-16**: they do (the G18 row of section 8); DOTPRODUCT3 is not used yet (no game names `GL_ARB_texture_env_dot3`) |
| U17 | The 3D class's sample counter gives exact counts on this card with the HAL's and the ICD's contexts switching | Mesa `nv50_query_hw.c` | `gl-gpu query` |
| U18 | Which demos and benchmarks the added games' copies hold | common use | the owner's copies at each gate; a fixed scene with the frame counter otherwise |

## 12. Documents when done (and at the decision)

- At decision D1 (done by the lead, commit 5991a79; the roadmap's row 8
  still needs gates 8.6-8.9 and the extended game list): `docs/DESIGN.md` goal 7, the architecture paragraph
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

**Decisions taken (2026-11-15).**

- **D1, decided:** a native GL driver, not Mesa's nv50 (section 3).
  DESIGN.md and the roadmap are updated (commit 5991a79).
- **D2, decided and extended:** the phase covers Quake 2, Quake III
  Arena and Return to Castle Wolfenstein (gates 8.0-8.5) **and** Jedi
  Knight II, Star Trek: Elite Force, Medal of Honor: Allied Assault,
  Soldier of Fortune II, American McGee's Alice (8.6), Unreal and Unreal
  Tournament with OpenGLDrv (8.7), Serious Sam: The First Encounter and
  The Second Encounter (8.8) and Unreal Tournament 2003 in OpenGL mode
  (8.9). The phase's exit is gate 8.9. OpenGL beyond these games stays
  by demand (G12).
- **D3, decided:** `GL_CLAMP` behaves as clamp-to-edge by default (4.5).
- **D4, decided:** no S3TC extension in the first group's gates (5.2).
- **D5, decided:** G0, the read-only probe, may run now
  (`tools/win98/glprobe` is being written).

**Decisions still open.**

- **D6. S3TC for the later gates.** Unreal Tournament 2003 is expected
  to want its DXT textures uploaded as they are, and the later Unreal
  Tournament renderer uses the second CD's S3TC textures. Reporting the
  extension also makes Quake III-engine games and Serious Sam ask the
  driver to compress their textures. Options: (a) stay without S3TC and
  see at G15 whether Unreal Tournament 2003 runs so; (b) report it with
  ready-block upload and a simple encoder in the driver, after the
  earlier gates are re-run with it; (c) as (b) but off by default, on
  through the tab or the registry. The plan assumes (a) until G15's
  census of Unreal Tournament 2003, then proposes (b) or (c) with
  numbers. G15's strings (2026-11-15): the demo's renderer runs without
  S3TC with a warning about performance, so (a) does not stop it; the
  owner's Wolfenstein config has `r_ext_compressed_textures` 0.
- **D7. How far gate 8.9 goes** if Unreal Tournament 2003's OpenGL mode
  turns out to need a vertex or fragment program extension: stop at the
  Direct3D renderer for that game, or extend the plan. Asked only if G15
  finds it. G15 (2026-11-15): the demo's renderer names no vertex or
  fragment program extension; the full game is not in the owner's
  directory.

**To provide.**

- The games on the games disk (`tools/vm/make-games.sh`, `$GAMES_SRC`) and
  later on the i3, as full copies or free demo versions; demos need no
  CD key. The version and patch level of each goes into
  `docs/compat.md`. Full copies give the standard timedemos and
  benchmarks that published numbers refer to.

  | Game | Free demo that would do for a first run | What only the full game gives |
  | --- | --- | --- |
  | Quake 2 | the Quake 2 demo | `demo1`/`demo2` of the full game |
  | Quake III Arena | the Quake III Arena demo | `demo four` (point release 1.32) |
  | Return to Castle Wolfenstein | the single-player and multiplayer demos | `checkpoint` (multiplayer patch) |
  | Jedi Knight II | its demo | the multiplayer demo playback |
  | Star Trek: Elite Force | its demos (single player, Holomatch) | - |
  | Soldier of Fortune II | its demos | - |
  | American McGee's Alice | its demo | - |
  | Medal of Honor: Allied Assault | its demos | - |
  | Unreal | none known | the castle fly-by |
  | Unreal Tournament | its demo | the Game of the Year edition's second CD (S3TC textures), patch 436 |
  | Serious Sam, both Encounters | their demos / the public test | the full demos and benchmark |
  | Unreal Tournament 2003 | its demo | the Benchmark folder's full set of maps |

  Which of these demos exist for download and run under Windows 98 SE is
  not checked here; the owner's own copies are what counts.
- For G15, the installed game directories readable on the host (the
  tool only reads them).
- The eye sign-off at each gate, as for the Direct3D gates; for Unreal
  Tournament 2003 the comparison with its Direct3D renderer on this
  driver.
- If available, screenshots or a recording of the same scenes on a
  machine with a vendor driver, as the reference picture.

Nothing to buy beyond games the owner does not have; no root access
beyond what the VM tools already have.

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

Added for the games of 2026-11-15 (same rules, same day):

| Directory | From | Commit | What |
| --- | --- | --- | --- |
| `Jedi-Outcast/repo` | `https://github.com/grayj/Jedi-Outcast.git` (a mirror of Raven's GPL release of 2013) | 85f58467344d3ccbc6e2501a9af573ff4488a898 | Jedi Knight II: `code/renderer/`, `code/win32/win_glimp.cpp`, `win_qgl.cpp`, `win_gamma.cpp` (some files are not UTF-8: `grep -a`) |
| `Serious-Engine/repo` | `https://github.com/Croteam-official/Serious-Engine.git` | b408e88a16fd01aa1cfd0e0a999c86c2c1437c9e | Serious Engine 1.10, GPL: `Sources/Engine/Graphics/Gfx_OpenGL.cpp`, `Gfx_wrapper_OpenGL.cpp`, `Gfx_OpenGL_Textures.cpp`, `DepthCheck.cpp`, `GfxLibrary.cpp` |
| `surreal/repo` (full history) | `https://github.com/stephank/surreal.git` | de288ffe9dd96abe9218630098cb6de8fe2b436c; the file read is `OpenGLDrv/Src/OpenGL.cpp` at commit 2f3027c ("Import Unreal Tournament 432 public source code"), extracted to `tmp/glplan/work/ut432/` | Epic's public source of Unreal Tournament 432 with the first OpenGLDrv. The repository's head holds a community continuation of the renderer (commit 5f5dab3 onwards), used only as an upper bound for the later retail renderer. Epic's release is a partial, source-available release, not GPL: read for facts, nothing is copied from it |

Not found as published renderer source, so nothing was downloaded:
Star Trek: Elite Force, Soldier of Fortune II, American McGee's Alice,
Medal of Honor: Allied Assault (game-code SDKs only), Unreal, Unreal
Tournament 436's renderer, Unreal Tournament 2003. Community
re-implementations of some of these exist on the ioquake3 base; they
are not the retail code and were not read.

id Software's own releases were read rather than ioquake3 and iortcw:
they are the code of the Windows executables that run on Windows 98,
while the community ports have replaced the Windows glue with SDL and
added renderer paths the retail games do not have.

In the repository's `ref/` (pinned by `tools/gen/fetch-refs.sh`, not
modified): Mesa b3dc6dc (`src/gallium/drivers/nouveau`,
`src/gallium/frontends/wgl/gldrv.h`), ReactOS (`dll/opengl/opengl32`),
vmdisp9x (`control.c`, `vmdisp9x.inf`), SoftGPU.
