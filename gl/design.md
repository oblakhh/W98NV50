# The OpenGL driver: design

W98NV50's OpenGL is an installable client driver (ICD), `nv50gl.dll`,
that Windows 98's own `OPENGL32.DLL` loads into a program's process. It
implements OpenGL 1.4 natively, fixed function, with the exceptions of
section 12 and the extensions the target games use (`README.md` "What
it implements"), over the same building blocks the Direct3D HAL
uses: the pushbuffer library, the 3D-engine sequences and the shader
compiler's fixed-function generators. This document describes how it is
built and why, for whoever changes `gl/` or `gl32/`: the split between
the portable GL and the Windows shell, the channel and buffers, how GL
state becomes hardware state and generated programs, the swap, the
rules for what is reported, and the measured facts the design rests on.
The current feature set, the file table and how to build and test are
in `README.md` beside it. The shell is `gl32/README.md`, what
`OPENGL32.DLL` really does is `docs/ddi/runtime.md` section 15a, and how the
games use it is `docs/software.md`. The plan this was built from, with
its step-by-step record, is archived as
`docs/history/plans/opengl-plan.md` (its sections are cited by code).

## 1. Why a native GL 1.1 driver

OpenGL reaches applications on Windows 98 three ways: an ICD loaded by
the system's `OPENGL32.DLL`, a replacement `opengl32.dll` in each
program's directory, or an MCD under Microsoft's software pipeline. The
ICD is the interface the system defines: one install serves every
program, the games' own detection treats its pixel formats as hardware
(a format without `PFD_GENERIC_FORMAT`), and nothing has to be copied
into game directories. A replacement DLL would have to implement GDI's
undocumented pixel-format calls. An MCD keeps transformation and lighting
in software and has no multitexture.

The GL behind the ICD is this project's own, not Mesa's nv50 driver:

1. The targets are fixed-function GL 1.1 with a handful of extensions:
   no GLSL, and lighting and texture coordinate generation in the forms the
   fixed-function generators already have for Direct3D.
2. Mesa's nv50 driver needs Gallium, Mesa's GL state machine, the GLSL
   compiler, its C++ code generator (40471 lines) with a C++ runtime, a
   WGL frontend and a winsys over libdrm. Mesa for Windows 9x exists only
   as an out-of-tree patch set up to 25.1. A port is a second code base
   larger than the whole driver, none of it testable with `make test`.
3. The native driver reuses what is proven on the card: the shader
   compiler with its interpreter, simulator and card tests, `pushbuf/`'s
   3D sequences, the measured rules of `shader/backend/nv50/design.md`.
   Two compilers for one card would mean applying every finding twice.
4. Rule 1 (caps follow passing tests) cannot be kept with Mesa, which
   reports OpenGL 3.3 and its whole extension list.
5. Faults and hangs log through the VxD like every other part (rule 7).

The cost: OpenGL beyond the subset is written when a program needs it,
and programs that need GL 2 or GLSL are out of reach. The split of
section 2 keeps a Mesa port possible: it would replace `gl/` behind
`gl/gl_drv.h` and keep the shell, the swap and the core API. Mesa stays
the reference for every hardware method sequence (rule 5):
`nv50_state.c`, `nv50_state_validate.c`, `nv50_vbo.c`, `nv50_tex.c`,
`nv50_surface.c`, `nv50_formats.c`, `nouveau_gldefs.h`.

## 2. Structure

```
 game.exe                                   (the game's process, private arena)
   |  LoadLibrary("opengl32")
   v
 OPENGL32.DLL (Windows 98 SE) -- ExtEscape(OPENGL_GETINFO) --> nv50.drv: "NV50GL"
   |  registry OpenGLDrivers\NV50GL = nv50gl.dll
   |  Drv* exports, the 336-entry table, DrvGetProcAddress
   v
 nv50gl.dll   gl32/: ICD shell, pixel formats, windows and drawables, the swap, gl_os over the VxD
              gl/:   GL state, matrices, immediate mode, arrays, textures, lighting, the draw path
              shader/ (fixed-function generators, NV50 backend), pushbuf/ (pb, g3d, g3d_tex)
   |  DeviceIoControl (GET_INFO, BO_ALLOC, CHAN_CREATE, CHAN_OWN, SCREEN_GET, ...)
   |  + direct pushbuffer writes on its own channel
   v
 nv50core.vxd        (beside it: nv50.drv's GDI channel, nv50hal.dll's DirectDraw channel)
```

**Two interfaces.** `gl/gl_drv.h` is everything a shell asks of gl/:
open the process's GL, contexts, drawables (a back buffer and a
depth/stencil buffer of a size and a desktop format), make current, the
336-entry dispatch table in `GLDISPATCHTABLE` order, extension functions
by name, the copy of a back buffer to a surface (`gl_drv_present`), the
wait for it, `gl_drv_finish`, the swap interval, and whether the channel
is lost. `gl/gl_os.h` is everything gl/ asks of its host: memory, a log
line, buffer objects, the channel with its kicks and fences, time, the
front-buffer present, and the driver tab's forced anisotropy and FSAA
with the VRAM still free. gl/ has no OS header and no C runtime beyond
`memcpy`/`memset`/`memcmp` (it formats its own log lines and has its
own float maths, `util.c`). Three hosts fill `gl_os`: `gl32/` over
nv50core.vxd, `tools/linux/gl-gpu` over the in-process core (VFIO), and
`gl/tests/fake.c`, a fake channel that carries out clears, 2D copies and
every draw's vertex fetch.

| Directory | Holds | Compilers | Runs in |
| --- | --- | --- | --- |
| `gl/` | the GL implementation in portable C behind `gl_drv.h` (`build/libgl.a` on Linux, linked into the tests and gl-gpu, and compiled into nv50gl.dll) | GCC (host tests, card runner, 32- and 64-bit clean), MinGW (nv50gl.dll). Not Open Watcom: rule 2 names `core/` and `shader/`, and gl/ follows `pushbuf/g3d.h`, which is for 32-bit flat clients | Linux tests, Windows 98 ring 3 |
| `gl/gen/` | the generated dispatch table and its committed inputs | `tools/gen/gldispatch.py` (rule 4) | build |
| `gl/tests/` | host tests and the scenes shared by the card runner and the guest test | GCC | Linux |
| `gl32/` | nv50gl.dll: the `Drv*` exports, pixel formats, drawables, the swap, `gl_os` over the VxD | MinGW i686, `-march=pentium4 -msse2`, no C runtime (`hal32/crt.c` compiled in as it is) | Windows 98, the game's process |
| `tools/linux/gl-gpu`, `gl-ref` | gl/ on the card over VFIO, the scenes on the host's Mesa | GCC | Linux |
| `tools/win98/gltest`, `gldemo`, `glprobe` | the guest tests and probes | MinGW | Windows 98 |

nv50gl.dll is an ordinary DLL: private data per process, its own import
table, heap memory across calls, imports from KERNEL32, USER32, GDI32 and
ADVAPI32 only. None of the shared-arena rules of nv50hal.dll applies
(`hal32/`).

**Shared with the Direct3D HAL as source, never as state at run time:**

| Shared | Use in GL |
| --- | --- |
| `pushbuf/pb.c`, `pb_nv50.c` | the channel's pushbuffer, `pb_kick`, the `REF_CNT` fence at every kick, the M2MF copy out of the depth buffer |
| `pushbuf/g3d.c` | 3D-engine init, targets, depth buffer, clears, programs and linkage, constant buffers (`g3d_cb_update`'s differential upload), TIC/TSC flush, multisample state |
| `pushbuf/g3d_tex.c` | the miptree and cube layouts, the formats' hardware side, the TIC entry, the TSC entry from a `g3d_sampler` (moved out of the HAL's `texture.c` for both. The HAL's output is identical word for word, `hal32/tests/test_texmap`, 2026-11-15) |
| `shader/` | every GL draw runs a generated fixed-function program pair. GL state becomes `struct ff_d3d_state` in one file, `gl/ffmap.c` |
| `core/settings.c` | `nv50_flip_rule`, `nv50_flip_lead`: the swap's vsync, frame limit and frames ahead |
| `core/msaa.h`, `core/msaa.c` | the forced FSAA's kinds, sizes, sample positions and resolve |
| `hal32/d3d/idx.h` | the index range scan (SSE2) |
| `hal32/crt.c` | the few C library functions the shader compiler and GCC need |

Not shared: the HAL's `draw.c`, `dp2.c`, `tnl.c`, `shadow.c`, `hw.c`,
`surface.c`, `flip.c`, written against DirectDraw surfaces, the DP2
token stream and the shared-arena rules. The equivalents in gl/ are smaller
(no linear twin of every surface, no Lock, no handle tables across
processes). `gl/draw.c` and `gl/tex.c` follow the HAL's structure
(program cache by key hash, differential constant upload, TIC/TSC
caches).

**One file per family, and the hooks between them.** Every GL 1.1
entry has its `gli_` function in the file of the family that implements
it (`README.md`'s file table). One that is not built yet is a skeleton
with the stub behaviour (section 7). The files meet through hooks
declared in `gl_int.h`:

- *State queries.* `get.c`'s `query()` answers from its own switch (the
  pixel store from `c->pack`/`c->unpack` among it), then
  `gl_array_query`, then `caps.c`'s limits, then asks the files' getters
  in turn: `gl_list_get`, `gl_attrib_get`, `gl_pixel_get`,
  `gl_rpos_get`, `gl_raster_get` (`state.c`: the stipples, the logic
  operation, the edge flag), `gl_teximage_get`, `gl_eval_get`,
  `gl_select_get`, `gl_index_get`, `gl_accum_get`, and last the enables
  (`gl_cap_index`). A getter answers only its own file's state: it
  returns 1 with `struct gl_val` filled by `gl_set1`/`gl_set4` (kinds
  `GL_K_INT` rounded, `GL_K_COLOR` [-1, 1] onto the integer range,
  `GL_K_ENUM` exact) or 0. It never answers a `GL_MAX_*` or a range:
  limits are `caps.c`'s (rule 1, section 9) and are asked first.
  `glGetIntegerv` converts a colour-type value by GL 1.1's table 2.6
  exactly (1 to 2^31 - 1, -1 to -2^31, 0.5 to 1073741823) and rounds the
  other floats and the matrices' entries (6.1.2). `gl/tests/gettab.h`
  lists every `glGet` and `glIsEnabled` name of GL 1.1's state tables
  6.5-6.21 (238 names, 66 of them enables) and those 1.2.1's tables
  6.5-6.27 add and 1.3's tables 6.5-6.29 after them (255 names at 1.2, 275 at 1.3), each with its count, conversion,
  initial value, the file that answers it and the version it belongs to
  (`GT_ROWVER`, section 10). A name of a later version is answered only
  while that version is in force (section 9).
- *Versions.* `gl_drv_core()` (`gl_drv.h`) is the highest GL version in
  force. The features that 1.2 or 1.3 make core are gated by their row
  or their version (`gl_int.h`): `gl_has_bgra`, `gl_has_edge_clamp`,
  `gl_has_texlod`, `gl_has_rescale`, `gl_has_range`, `gl_has_tex3d` and
  `gl_has_sepspec` at 1.2, `gl_has_mtex`, `gl_has_cube`, `gl_has_envadd`
  and `gl_has_combine` at 1.3.
- *Context memory.* `gl_list_context_init` runs after every other init
  (non-zero: the context is not made). At destroy
  `gl_eval_context_fini`, `gl_attrib_context_fini`,
  `gl_pixel_context_fini` and `gl_list_context_fini` run before the
  textures go.
- *Sharing and copying.* `gl_drv_share(a, b)` (`DrvShareLists`)
  refuses when b has lists of its own (`gl_list_count`), then joins the
  texture namespaces (`gl_tex_share`), then the list namespaces
  (`gl_list_share`), and `gl_drv_copy` (`attrib.c`, declared in `gl_drv.h`)
  is `DrvCopyContext`'s.
- *Selection and feedback.* While `c->render_mode` is not `GL_RENDER`,
  `gl_draw_vertices` hands each primitive to `gl_select_draw` (`glBegin`
  takes a wide vertex layout in these modes, so an immediate primitive
  arrives with its normal and every unit's s, t, r, q), the array draws
  hand theirs to `gl_select_arrays` before any other step, and nothing
  reaches the channel. The hook `gl_select_pixels` is for `glBitmap`,
  `glDrawPixels` and `glCopyPixels` in these modes, `gl_select_rpos`
  for `glRasterPos` (`rpos.c`), `gl_select_pointer` for `glGetPointerv`
  (section 5, "Selection and feedback").
- *Elements on the CPU.* `gl_arr_element` (`arrays.c`) gives element i
  of the enabled arrays as floats (the position with its w, the colour
  normalised by table 2.6 and not clamped, the normal, index, edge flag,
  every unit's s, t, r, q) without touching the current values. The CPU
  vertex pipeline (section 5) takes it as input.

**The HAL lock and the HAL's fault frame are not used.** The lock
protects the shared arena and the one DirectDraw channel. The ICD has
neither: its channel, buffers and state belong to one process. A fault
inside nv50gl.dll happens on the game's own thread without a
cross-process lock held (the ICD is never entered with the Win16 lock,
section 7): the game gets Windows' fault dialog and dies, and the VxD
reclaims its channel and buffers (section 4).

## 3. The channel, the buffers, kicks and fences

- **One channel per process** that uses GL, created at the first context
  (`gl_drv_open`): `CHAN_CREATE` as `NV50_CLIENT_GL` with a 1 MiB
  pushbuffer and 2048 IB entries, handed to the process with
  `CHAN_OWN`. Its own PGRAPH context. All GL contexts of the process
  draw on it, and a context switch marks all state dirty
  (`gl_scr.owner`). The GL is closed with the last context. A program
  that deletes its only context and makes a new one gets a new channel.
- **Fixed buffers** as `pushbuf/g3d.h` wants them (code, TLS, stack,
  TIC/TSC, the four constant buffers bound once by `g3d_init`), sized as
  the HAL sizes them.
- **The vertex ring**: 16 MiB in four segments, each guarded by the
  fence of its last use. Taking a segment that the batch not yet kicked
  uses kicks first (the HAL's scheme). It is also the staging area of
  texture uploads (bands of up to 1 MiB).
- **The staging buffer**: 2 MiB of VRAM, the 2D engine's pitch-linear
  destination when a read-back copies the colour buffer or a texture
  level out in bands (and the CPU's source through BAR1 when there is no
  read-back buffer).
- **The read-back buffer**: 2 MiB of system memory (`GL_BO_SYSMEM`:
  pinned, snooped, contiguous for the GPU: physically in the guest, in
  IOVA space on the VFIO host), cached for the CPU, where
  M2MF writes every band the CPU reads back: the depth/stencil rows
  straight from the buffer, a colour or texel band from the staging
  buffer after `GRAPH_SERIALIZE` (`gl_staging_fetch`: the 2D engine
  writes system memory at only 60 MB/s, M2MF at 2.9 GB/s,
  `docs/hw/3d.md` "Bandwidth"). Depth and stencil writes (`gl_fb_write_zs`)
  merge their rows there and M2MF copies them back. The CPU reads VRAM through BAR1 one bus
  read at a time (`docs/hw/basics.md` "MMIO quirks"), system memory at
  the memory's speed (section 11). Without one (no contiguous pages:
  the open logs it) the CPU reads the staging buffer through BAR1. A
  context closed after the channel is lost keeps the buffer: the VxD
  frees it with the process once the GPU is idle.
- **Per drawable** (a window with a pixel format): a block-linear colour
  buffer (kind 0x70) in the desktop's format (`BGRA8_UNORM` at 32 bpp,
  `B5G6R5_UNORM` at 16 bpp) and a Z32_FLOAT depth buffer with 8 bits of
  stencil (`Z32_S8_X24_FLOAT`, kind 0x60) whatever depth the pixel
  format names: depth is always float. Both are sized to the client area
  and made anew when it changes. New buffers are cleared once before
  their first use (colour 0, depth 1, stencil 0): GL leaves them
  undefined, but stale VRAM in a float depth buffer holds negative
  depths and NaNs that fail even a fragment at window depth 0 under
  `GL_LEQUAL`, where the integer depth buffers of the drivers the games
  were written on always pass it (Return to Castle Wolfenstein's
  letterbox bars, scene `basic/fresh`: 5 and 688 wrong pixels on the
  card without the clear, none with it, 2026-11-16). There is no front
  buffer of the ICD's own.
- **Ownership**: every buffer object is handed to the process with
  `BO_OWN`, and the channel is the process's by `CHAN_OWN`. A program that
  dies inside a frame leaves nothing behind (`gltest crash`: two
  children killed inside a frame. The reclaim and its timing:
  `vxd/design.md` section 5, `docs/ddi/runtime.md` 15a).
- **Fences**: `pb_ref` (the channel's reference counter) at every kick.
  A wait polls the control page, and after 2 s a `FENCE_WAIT` that
  cannot succeed makes the core write its PGRAPH/PFIFO hang dump. The
  wait fails and gl/ marks the channel lost: every later entry returns
  at once and the swap fails (rule 7). The same for a pushbuffer that
  gets no room.
- **Kicks**: at the swap, `glFlush`, `glFinish`, `glReadPixels`, when the
  pushbuffer or a ring segment fills, and after the draw that brings the
  commands not yet handed over to `GL_KICK_WORDS` (4096,
  `gl_draw_done`), so the GPU draws while the program makes the rest of
  its frame. Without the last, a program that calls `glFinish` every
  frame left the GPU idle while it built the frame (Unreal Tournament
  2003's fly-by: 134 fps before, 197-199 after, section 11).
- **Statistics**: a context's end logs what it drew and the process's
  kicks, ring segments, bytes copied, command words and fence waits by
  who asked ("context drew: ...", "the process so far: ...",
  `gl/tests/test_gl_stat.c`).

## 4. Core API additions

The ICD needs four additions to `core/include/nv50core/api.h`, all
appended calls or values (no layout change, so `NV50CORE_API_VERSION`
stays 9 and an older VxD answers `ERROR_NOT_SUPPORTED`, in which case
the ICD offers no pixel format and the system's software renderer serves):

| Addition | What | Why |
| --- | --- | --- |
| `NV50_CLIENT_GL` = 5 | client type for the log and the hang dump | which channel hung |
| `CHAN_OWN` (0x0022) | hand a channel to the calling process, destroyed once idle when the process dies (`vxd/design.md` section 5) | a crashed game must not leak one of 31 channels and the buffers it pins |
| `SCREEN_GET` (0x004D) | the desktop as reported, whether the display is Windows', a generation (`vxd/design.md` section 10) | the swap must know where and whether to copy without trusting a value read earlier |
| `SCREEN_SET` (0x004E), from nv50.drv | nv50.drv's reports around mode sets and DOS boxes (`drv16/design.md` section 8) | on the VBE path the VxD does not otherwise learn of a full-screen DOS box |

`core/tests` cover channel ownership (create, own, release, slot free,
buffers reaped), and `tools/gen/abi_layout.py` covers the structures.

## 5. From GL state to the hardware

Every draw runs a generated program pair: `gl/ffmap.c` turns GL state
into the generators' `struct ff_d3d_state` and their constants
(`shader/frontend/ffconst.h`), `ff_build_keys` makes the keys, and where
GL's rules are not Direct3D's, two OpenGL-only steps set key fields
Direct3D never has: `ff_fog_distance` (fog on GL's eye distance) and
`ff_gl_vertex` (GL's lighting and texture coordinate generation)
(`shader/frontend/design.md`). Direct3D's programs are unchanged by
them: `test_ffkeys`' digest of what 4200 Direct3D states compile to
stays `1db68e48`. Fixed-function state that is hardware state in both
APIs (blending, depth, stencil, culling, ...) goes to the 3D class
directly (`gl/hwstate.c`).

| GL | Becomes |
| --- | --- |
| MODELVIEW, PROJECTION and per-unit TEXTURE stacks (depth 32, 2, 2: GL 1.1's minimums, a stack each of the four units) | CPU matrices (`matrix.c`), column-major as GL gives them. They go into the vertex constants as world-view = modelview and projection = GL's projection (row j of a GL matrix is the generators' column j). GL 1.3's transposes (2.10.2): `glLoadTransposeMatrix`/`glMultTransposeMatrix` (f and d) and `GL_TRANSPOSE_MODELVIEW/PROJECTION/TEXTURE_MATRIX`, compiled into lists as themselves, while `GL_TRANSPOSE_COLOR_MATRIX` is the imaging subset's (X1, `GL_INVALID_ENUM`) |
| Window coordinates | the buffers are stored top-down like the screen and GL's origin is the lower left: the viewport transform flips y and the scissor's rows flip with it (Mesa's state tracker for a window-system framebuffer). Clip z stays in [-w, w]: the hardware clips there with `DEPTH_CLIP_NEGATIVE_Z` 0, as Mesa does for GL. The front-face sense is not flipped: the hardware decides facing on the stored picture, so `GL_CCW` is `FRONT_FACE_CCW` (card B, `gl-gpu`, 2026-11-15, `docs/hw/3d.md` "OpenGL's conventions") |
| `glBegin`/`glEnd` (`imm.c`) | the vertices are assembled into a fixed layout (position 4 floats, colour 4 bytes, units 0 and 1's s and t as 2 floats each: 36 bytes), or a wide one when the program reads more. The rest is below the table |
| Vertex arrays (`arrays.c`) | a draw copies the element range its indices span into the ring and binds one hardware array per input of the vertex program at the range's first element. The rest is below the table |
| `glLockArraysEXT`/`glUnlockArraysEXT` | the arrays enabled at the lock are copied once for the locked range and reused while their pointer, size, type, stride and ring segment hold, and until a `gl*Pointer` call or `glEnable/DisableClientState` names the array again, even with the same address (the Quake III engine's fog pass rewrites and re-specifies its colours under the lock, scene `cva/respecify`). Arrays enabled after the lock are not locked: the extension allows no more |
| Texture environment (`GL_MODULATE`, `GL_REPLACE`, `GL_DECAL`, `GL_BLEND`, `GL_ADD`) by the bound texture's base format | `gl_tex_env_stage` writes Direct3D stage operations following GL 1.1's table 3.11: MODULATE = `MODULATE(TEXTURE, CURRENT)`. REPLACE = `SELECTARG1(TEXTURE)` (alpha `SELECTARG2(CURRENT)` on an RGB texture). DECAL = `BLENDTEXTUREALPHA`, current alpha. BLEND = `LERP(TEXTURE, CONSTANT, CURRENT)` with `GL_TEXTURE_ENV_COLOR` as the stage constant. ADD = `ADD` (alpha `MODULATE`). No key field is new |
| Texture units (`GL_ARB_multitexture`, four, docs/history/plans/gl14-plan.md WP9) | `GL_TEX_UNITS` (4) of everything a unit has: unit u is the generators' stage u (TEXCOORDu, sampler u, its own TIC and TSC binding). The rest is below the table |
| The combine environment (`GL_EXT/ARB_texture_env_combine`, `GL_NV_texture_env_combine4`) | `gl_tex_combine_stage`: sources TEXTURE, CONSTANT (the unit's environment colour), PRIMARY_COLOR, PREVIOUS are the stage arguments TEXTURE, CONSTANT, DIFFUSE, CURRENT. The rest is below the table |
| Fog (`glFog`, GL 1.1 3.10, `GL_NV_fog_distance`) | the generators' table fog in GL's mode, the factor per pixel after the texture stages, on GL's eye-space distance whatever the projection: the vertex program passes the signed eye z and the pixel program takes \|z\| per fragment (`ffps_key.fog_abs`, `GL_EYE_PLANE_ABSOLUTE_NV`, the default), so a primitive that crosses the eye plane is fogged by each fragment's own distance (Mesa's issue 15407). The mode `GL_EYE_PLANE` passes the signed z, `GL_EYE_RADIAL_NV` \|eye xyz\| per vertex, interpolated (`ffvs_key.fog_eye`). GL 1.4's `GL_FOG_COORDINATE_SOURCE` `GL_FOG_COORDINATE` (3.10, `gl_has_fogcoord`): the vertex program passes the vertex's fog coordinate (`fog_eye` COORD: the array, the wide layout's or the current value) and the pixel program fogs by its interpolation as it is, no absolute value. Both glRasterPos and glWindowPos keep the current coordinate as the raster distance, which bitmaps and pixel rectangles are fogged by. The colour, end, 1/(end - start) and density are pixel constants, and start == end fogs everything. Fog is per pixel whatever `GL_FOG_HINT` says |
| GL 1.4's secondary colour (2.7, 2.8, 2.13.1, 3.9, `gl_has_scolor`) | Direct3D's specular colour to the generators (docs/history/plans/gl14-plan.md D4): without lighting the current secondary colour (in bytes, clamped) or its array is the declaration's `COLOR1` and the pixel program adds its RGB after the stages and before fog (`specular_add`) while `GL_COLOR_SUM` is on. The rest is below the table |
| `glClipPlane` | the plane goes through the inverse of the modelview at the call (2.11) and is kept in eye coordinates, which are the generators' view space. The vertex program writes a clip distance per enabled plane (6 reported) |
| Lighting (`light.c`, GL 1.1 2.13) | GL's lights by type (w 0 directional, a cutoff of 180 a point light, else a spot light) in the generators' slot order, the material, the light model's ambient and the normal matrix (the inverse of the modelview's upper-left 3x3) as vertex constants, `GL_COLOR_MATERIAL` as material sources, and `ffvs_key.gl_light` gives GL's rules: the infinite viewer at +z, the spot rho^exponent inside the cutoff, no range, max(N.L, 0) not clamped at 1, max(N.H, 0)^shininess where N.L > 0, and GL 1.1's single colour (the specular term in the primary colour before the clamp, no specular add). GL 1.2's `GL_LIGHT_MODEL_COLOR_CONTROL` (also through
`GL_EXT_separate_specular_color`'s row, `gl_has_sepspec`):
`GL_SEPARATE_SPECULAR_COLOR` drops `FFVS_GLL_SUMSPEC`, so the vertex
program writes the specular term into `COLOR1` (`BCOLOR1`) and the pixel
program adds it after the texture stages and before fog, clamped
(`specular_add`, also when only the back face has a term). Without
lighting the secondary colour is GL 1.4's vertex secondary colour, added
under `GL_COLOR_SUM` only (below). It is kept in `GL_LIGHTING_BIT`,
lists and `glGet`. Under `GL_LIGHT_MODEL_TWO_SIDE` the key's `FFVS_GLL_TWOSIDE` lights the back face too, with the back material as constants and the colour material by its face (`gl_back`). The linkage of such a pair is two-sided and the draw sends `VERTEX_TWO_SIDE_ENABLE` with it (`docs/hw/3d.md` "Two-sided colours"). The lights, the local viewer and the reflection vector take the eye position divided by its w, and the specular power is kept finite before the N.L gate (`shader/frontend/design.md` section 5). `GL_NORMALIZE` normalises the normal whatever reads it, also with lighting off (`gl_ffmap_state`). A light's position goes through the modelview at the `glLight` call and its spot direction through the upper-left 3x3. A directional light with a cutoff has one spot factor, folded into its colours. Light and material colours are kept as given. `GL_EXT_rescale_normal` multiplies the factor 1/sqrt(m31^2 + m32^2 + m33^2) of the inverse modelview into the normal matrix's constants. The programs are the ones without it |
| Texture coordinate generation, the texture matrix, projection (`texgen.c`, 2.10.4, 2.10.2) | per component (`ffvs_key.tc_glgen`): OBJECT_LINEAR, EYE_LINEAR (the plane kept as p M^-1 at the `glTexGen` call, as GL defines it), SPHERE_MAP with GL's eye down -z, REFLECTION_MAP and NORMAL_MAP. The planes as vertex constants (`FFVS_C_TEXGEN`). Then the unit's texture matrix on all four coordinates (Direct3D's COUNT4) where it is not the identity, and the division by q per fragment (PROJECTED) where q may not be 1 (a generated q, a matrix whose last row is not (0, 0, 0, 1), a q in the draw's coordinates) |
| Cube maps (`GL_ARB_texture_cube_map`) | a cube binding beside the 2D one per unit (a default cube map per context) and an enable that wins over `GL_TEXTURE_2D`. The rest is below the table |
| Alpha test, blending, depth test and mask, depth range, stencil, colour mask, culling, polygon mode, polygon offset, scissor, line width, point size, line and polygon stipple, logic operation, point, line and polygon smoothing (`hwstate.c`) | 3D-class state, each sequence checked against Mesa's `nv50_state.c` and `nv50_state_validate.c` (rule 5). Comparison functions, blend factors and stencil operations pass GL's own numbers (the 3D class takes them, `nouveau_gldefs.h`) |
| Stipples, logic operation (`state.c` and `hwstate.c`, GL 1.1 3.4.2, 3.5.2, 4.1.9) | `LINE_STIPPLE` = pattern << 8 \| (factor - 1). `POLYGON_STIPPLE_PATTERN` with the rows byte-swapped and hardware row i taking GL's row (h - 1 - i) mod 32, sent again with `glPolygonStipple`, a pop of the pattern's group and a new drawable (`GL_D_STIPPLE`). The entries `glPolygonStipple`/`glGetPolygonStipple` unpack and pack the 32 x 32 `GL_BITMAP` with the pixel store. `LOGIC_OP_ENABLE` and `LOGIC_OP` with GL's numbers, blending off while it is on (`docs/hw/3d.md` "Stipples, logic operations, edge flags, wide and smooth primitives") |
| Edge flags (`glEdgeFlag`, the edge-flag array, 2.6.2) | a primitive keeps a flag a vertex from its first `GL_FALSE` flag on. Separate triangles, quadrilaterals and polygons under a polygon mode other than `GL_FILL` are sent as `VB_ELEMENT_U32` index runs with `EDGEFLAG` between them inside one begin/end (Mesa's former `nv50_push.c`), from immediate mode, `glDrawArrays`/`glDrawElements` (the array or the current flag) and the expanded draws. The entry `glArrayElement` sets the current flag (2.8) |
| Wide and smooth points and lines, `GL_POLYGON_SMOOTH` | `LINE_WIDTH` and `POINT_SIZE` up to 10 and 64, the smooth enables. Under forced FSAA point and line smoothing are off (as Mesa's state tracker does with multisampling) |
| GL 1.4's blending (4.1.7, table 4.1, the `GL_EXT_blend_*` and `GL_NV_blend_square` rows) | `glBlendColor` (clamped), `glBlendEquation` (`GL_FUNC_ADD`, and `GL_MIN`, `GL_MAX` and the two subtractions by their rows or the version), `glBlendFuncSeparate` and `glBlendFunc` over table 4.1 (the constant factors, the squaring factors, `GL_SRC_ALPHA_SATURATE` as a source only). The file `hwstate.c` sends the equation, the four factors and `BLEND_COLOR` as Mesa's `nv50_blend_state_create`, ONE/ONE under MIN/MAX as Mesa's state tracker does (the card ignores them there: `docs/hw/3d.md` "ROP: writing colour"). The imaging subset's other parts stay out (`GL_ARB_imaging` not reported) |
| GL 1.4's stencil wrap (`GL_EXT_stencil_wrap`) | `GL_INCR_WRAP`, `GL_DECR_WRAP` passed as GL's numbers (`docs/hw/3d.md` "Depth and stencil") |
| GL 1.4's window position (2.12, `GL_ARB_window_pos`) | `glWindowPos3f` and the forms derived from it: window x, y and z by the depth range, w 1, valid, the current colours clamped, the index, the texture coordinates, the raster distance by the fog source. A hit in selection |
| GL 1.4's multiple draws (2.8, `GL_EXT_multi_draw_arrays`) | `glMultiDrawArrays` and `glMultiDrawElements` as loops over the single draws (a negative count `GL_INVALID_VALUE`), compiled into lists as those |
| GL 1.4's point parameters (3.3, `GL_ARB_point_parameters`, `GL_EXT_point_parameters`) | `glPointParameterf(v)` and the i, ARB and EXT forms: `GL_POINT_SIZE_MIN`, `_MAX` (each clamped to the point range), `GL_POINT_FADE_THRESHOLD_SIZE` (kept, checked, answered and without effect: the plan's D2), `GL_POINT_DISTANCE_ATTENUATION` from the v forms only. The rest is below the table |
| `glClear` under a partial stencil write mask | `CLEAR_BUFFERS` writes every stencil bit, so the stencil part is a quad through `meta.c` with `GL_REPLACE` under the mask (`clear.c`). The colour and depth parts stay the hardware's clear |
| `glShadeModel(GL_FLAT)` | a bit of the pixel key (`ffps_key.flat`): the colours are flat inputs of the pixel program, from the provoking vertex by `PROVOKING_VERTEX_LAST`. The hardware's `SHADE_MODEL` FLAT alone holds the colour at the provoking vertex's c / w, wrong under perspective (`docs/hw/3d.md`, scene `basic/flat-clip`, 2026-11-17) |
| `GL_DITHER` (on by default) | at 16 bpp the generators' ordered dither, as Direct3D's `DITHERENABLE`. Nothing at 32 bpp |
| `glDrawBuffer(GL_FRONT)` (and `FRONT_LEFT`, `LEFT`, `FRONT_AND_BACK`) | drawing goes to the back buffer and `glFlush`/`glFinish` present it through `gl_os.front` when something was sent since the last time. `GL_BACK_LEFT`/`GL_BACK_RIGHT` are the back buffer (no stereo formats) |
| `glReadPixels` | colour: kick, a 2D-engine copy of the rectangle into the staging buffer and M2MF's into the read-back buffer (section 3), wait, the CPU converts, applies the transfer operations and packs it by the pack state (the pixel core, below). The rest is below the table |
| Display lists (`glNewList` ... `glCallList`) | no hardware form: a list records the commands and replays them through the same `gli_` functions (section 7) |
| `glHint` | the five GL 1.1 targets are kept and none is followed (fog per pixel, perspective-correct interpolation). A mode not followed is logged once a target |

**The rows in detail** (the rows above that say so):

- **`glBegin`/`glEnd` (`imm.c`)**: 72 bytes (position, colour, the normal
  at 20, GL 1.4's secondary colour as four bytes at 32 and fog coordinate
  as a float at 36, units 0 and 1's s, t, r, q at 40 and 56) for the
  normal under lighting or a generation that reads it, a unit's r and q
  for a generation, its texture matrix, a cube map, a 3D texture or a
  depth compare, a q other than 1 on unit 0 or 1, the secondary colour
  under the colour sum without lighting and the fog coordinate under fog
  by it, and 104 bytes (wide4: the same with units 2 and 3's s, t, r, q at 72
  and 88) when unit 2 or 3 may sample (`gl_ffmap_needs` `GL_NEED_UNITS4`,
  `gl_layout_of`, docs/history/plans/gl14-plan.md WP9), so draws on units
  0 and 1 keep the 36 and 72 bytes they had. Decided at `glBegin`. A q
  other than 1 on unit 0 or 1 widens a compact primitive at its vertex. A
  wide vertex is assembled whole (`struct gl_vtxw`, every unit's
  coordinates) and the draw copies the layout's part into the vertex ring,
  drawn at `glEnd`. GL's primitive types go to the hardware unchanged
  (`VERTEX_BEGIN_GL`), the provoking vertex last. The hardware takes a
  polygon's first vertex itself, by GL's table 2.2 for all ten types. The
  other `glVertex`/`glColor`/`glTexCoord`/`glNormal`/`glRect` forms are
  generated conversions. `glVertex4`'s w is sent as given, 0 too, and the
  vertex program takes it (`ffvs_key.gl_pos_w`)
- **Vertex arrays (`arrays.c`)**: Arrays the hardware fetches as they are
  (2 or 3 floats of position, 2 to 4 of texture coordinates, 3 of a
  normal, RGBA bytes, all 4-byte aligned, stride below 4 KiB) byte for byte at
  the client's stride, interleaved ones in one copy, the rest converted on
  the CPU (4-float positions fetched as they are (`FMT_F4`), converted
  positions as 16 bytes with their w, colours to bytes and normals to
  floats by table 2.6, coordinates to four floats). An array that is off
  is a constant attribute (`VTX_ATTR`). Indices go inline less the range's
  first (`VB_ELEMENT_U32`, pairs in `VB_ELEMENT_U16`), as the HAL sends
  them, and `glDrawRangeElements` trusts its range. A draw whose copies would
  exceed 3 MiB is drawn in the immediate layout in pieces
- **Texture units (`GL_ARB_multitexture`, four,
  docs/history/plans/gl14-plan.md WP9)**: Each unit has its binding,
  environment, enables, texture matrix stack, coordinate generation,
  client array and current coordinates. GL takes `gl_units()` of them
  (`GL_MAX_TEXTURE_UNITS`: `caps.c`'s row, 2 reported, 4 pending under
  `tex4/units`, at most `GlTexUnits`, section 8): `GL_TEXTUREi` from that
  count on is `GL_INVALID_ENUM` for `glActiveTexture`,
  `glClientActiveTexture`, `glMultiTexCoord` and the crossbar's sources,
  and the units beyond keep their initial state. A unit that is off before
  one that is on passes the colour on. The stages end after the last unit
  that is on. The generators have Direct3D's eight stages (keys,
  `FFVS_C_TEXMAT(u)`, `FFVS_C_TEXGEN(u)`, `FFPS_C_TSSCONST(u)`), so units
  2 and 3 needed no key change and a draw on units 0 and 1 has the
  programs it had. Unit numbers below the count are taken as
  `glMultiTexCoordARB` targets as Mesa does (Quake III's `r_primitives 3`
  passes 0 and 1, and GL 1.4 2.7 leaves another target undefined)
- **The combine environment (`GL_EXT/ARB_texture_env_combine`,
  `GL_NV_texture_env_combine4`)**: Operands are the COMPLEMENT and
  ALPHAREPLICATE modifiers. REPLACE, MODULATE, ADD, ADD_SIGNED, SUBTRACT,
  INTERPOLATE are SELECTARG1, MODULATE, ADD, ADDSIGNED, SUBTRACT, LERP
  (GL's Arg2 as arg0). Scales 2 and 4 of MODULATE and 2 of ADD_SIGNED are
  the 2X/4X operations. Where Direct3D has no form the pixel key has
  OpenGL's fields, 0 for Direct3D: `cshift`/`ashift` (the result times 2
  or 4 before the saturation), `carg3`/`aarg3` with `FF_TOP_GL_ADD4` and
  `FF_TOP_GL_ADD4SIGNED` (combine4's sums of two products), the selectors
  `FF_TA_GL_ZERO` and `FF_TA_GL_TEX0 + n`, taken only from a stage marked
  `ff_tss.gl`. The ARB extension's operand set is accepted under both
  names. GL 1.3's `GL_DOT3_RGB` and `GL_DOT3_RGBA` (table 3.24, also
  through `GL_ARB_texture_env_dot3`'s row, `gl_has_dot3`) are
  `GL_COMBINE_RGB` functions only (`GL_INVALID_ENUM` as
  `GL_COMBINE_ALPHA`): `GL_DOT3_RGB` is `FF_TOP_GL_DOT3RGB` with
  `GL_RGB_SCALE` as the stage's shift and the alpha by its own function,
  while `GL_DOT3_RGBA` is `DOTPRODUCT3` with the alpha the dot product at
  `GL_ALPHA_SCALE`, the alpha function ignored
  (`shader/frontend/design.md` section 5)
- **GL 1.4's secondary colour (2.7, 2.8, 2.13.1, 3.9, `gl_has_scolor`)**:
  With lighting the lit secondary colour above, the vertex's not read.
  `glSecondaryColorPointer` takes a size of 4 beyond table 2.4's 3 (Mesa's
  and the later versions' rule, its RGB used), so a program passing 4
  keeps a valid pointer. Flat shading takes it flat with the primary
  colour. glRasterPos keeps the lit or current one, glWindowPos the
  current one clamped, and a bitmap's fragments take it (3.7: `meta.c`
  turns `GL_COLOR_SUM` on where lighting was on under the separate
  specular colour). Pixel rectangles have none (3.6.4). Its alpha is kept,
  1, and unused
- **Cube maps (`GL_ARB_texture_cube_map`)**: Six faces' chains in
  `g3d_tex`'s cube layout (each face one face stride on), a TIC entry of
  target CUBE and a sampler of its own: s and t BORDER under
  `GL_CLAMP_TO_BORDER`, the face's edge under every other wrap, r at the
  edge (the card filters within a face and pulls in the opposite edge
  under WRAP, while `G3D_SAMPLER_CUBE`, which clamps every axis, is the Direct3D
  HAL's). An incomplete cube map (completeness per face, with the base and
  maximum level) leaves the unit off. `GL_TEXTURE_WRAP_R` (GL 1.2, a 3D
  texture's r) is also kept and answered on cube maps and 2D textures
  while the cube-map extension is reported, where nothing wraps along r
  (Unreal Tournament 2003 sets it without asking for 1.2)
- **GL 1.4's point parameters (3.3, `GL_ARB_point_parameters`,
  `GL_EXT_point_parameters`)**: A draw that makes points (`GL_POINTS`,
  polygon mode `GL_POINT`) while the attenuation is not (1, 0, 0) takes
  the generators' point size with scale (Direct3D's formula with a
  viewport-height constant 1, at the eye point / w, clamped to [min, max],
  and the program's PSIZE reaches the card through `SEMANTIC_PTSZ`). Otherwise
  the CPU sends the clamped size as `POINT_SIZE`. The card rounds a
  per-vertex size as `POINT_SIZE`'s (`docs/hw/3d.md` "Point sprites"), so
  the program does not round
- **`glReadPixels`**: Depth and stencil: rows of the Z32_S8_X24 buffer
  copied out by M2MF into the read-back buffer after `GRAPH_SERIALIZE`
  (the 2D engine has no format for it, and on the card the depth float is in
  bytes 0-3 and the stencil in byte 4), depths scaled, biased, clamped and
  converted by table 4.7, stencil indices shifted, offset, mapped and
  masked, also packed as `GL_BITMAP`

**Textures** (`tex.c`, `teximage.c` and `tex_int.h`, GL 1.1 3.8, 6.1.3 and 6.1.4):

- Objects by the application's names in a hash table per namespace (the
  first games never call `glGenTextures`: it reserves names, an object
  exists from its first bind). A default texture per context, also when
  contexts share their names. `DrvShareLists` joins namespaces
  (`gl_drv_share`). An object lives while its name or a unit holds it.
- `glTexImage2D` of level 0 allocates the whole chain in `g3d_tex`'s
  layout (kind 0x70). Later levels go into it at their offsets. A level
  that does not follow level 0's chain is recorded but not stored, and
  level 0 re-specified at another size drops the other levels.
- Texels are stored by the base internal format, whatever resolution was
  asked (GL allows it): RGBA and RGB in four bytes (`G3D_TF_RGBA8`,
  `G3D_TF_RGBX8`), luminance, alpha and intensity in one byte and
  luminance-alpha in two through TIC swizzles (Mesa's rows: L8
  `R R R 1`, A8 `0 0 0 R`, I8 `R R R R`, L8A8 `R R R G`). Every GL 1.1
  colour format and type, and `GL_BGR_EXT`/`GL_BGRA_EXT`, is converted by
  the CPU through the pixel core (above) under the whole unpack store and
  the transfer operations. `GL_COLOR_INDEX` images of every type and
  `GL_BITMAP` become colours through the I_TO_R/G/B/A maps. Unsigned
  bytes under an identity transfer take a direct conversion. A border
  and a sub-image's part on it are skipped like the unpack skips. GL
  1.4's depth textures are 32-bit floats (below).
- 1D textures: a binding a unit and a default object for
  `GL_TEXTURE_1D`, stored as a 2D chain of height 1 and sampled as 2D
  with t clamped to the edge. The entries `glTexImage1D` and `glTexSubImage1D` are
  the 2D calls with one row. The enables go cube map, 3D, 2D, 1D.
- 3D textures (GL 1.2 3.8.1-3.8.10, also through `GL_EXT_texture3D`'s
  row, `gl_has_tex3d`): a binding a unit, a default object and the
  enable for `GL_TEXTURE_3D`, `GL_PROXY_TEXTURE_3D` (zeroed beyond
  `GL_3D_MAX` 512 or a chain of 256 MiB). One chain in Mesa's 3D layout
  (`pushbuf/g3d_tex.c`), sampled through a THREE_D TIC with
  `GL_TEXTURE_WRAP_R` as the sampler's r (`docs/hw/3d.md` "3D
  textures"). The entries `glTexImage3D`/`glTexSubImage3D` upload each
  slice into the 2D engine's destination at its offset, under the unpack
  store's image height and skip images. The entry `glCopyTexSubImage3D`
  writes one slice by the read-back path only, and `glGetTexImage` reads
  slice by slice under the pack's image fields. `GL_TEXTURE_DEPTH` is
  answered (1 for a 1D or 2D level, 0 for one not defined). The 3D stage
  takes four coordinates (generation, the texture matrix, projection).
  `GL_TEXTURE_BIT` and lists keep the 3D state and images. A target's
  levels are its own: 0-9 for 3D, 0-11 for a cube map's faces, 0-12 for
  1D and 2D. A level beyond is `GL_INVALID_VALUE` in every image command.
  A 3D texture is filtered
  isotropically: neither the application's anisotropy nor the tab's
  forced level applies (none is measured on THREE_D textures). On the
  card the `tex3d` group passes at 1.2, 180 checks in the three base
  configurations (2026-11-22).
- `glCopyTexImage1D/2D`, `glCopyTexSubImage1D/2D` (3.8.2): after the
  forced-FSAA resolve and `GRAPH_SERIALIZE`. The read-back path, for any
  base format and with the transfer operations: the rectangle copied by
  the 2D engine into the staging buffer in bands and by M2MF into the
  read-back buffer, made RGBA as `glReadPixels` does, written into the
  level as an upload's rows. The
  blit path, for RGB and RGBA storage under an identity transfer from a
  32-bpp drawable: one 2D blit from the colour buffer into the level with
  `DV_DY` -1 from the top row, `ORIGIN_CENTER`, the destination
  `RGBA8_UNORM` or `RGBX8_UNORM`. It gives exactly the read-back path's
  texels (`docs/hw/3d.md` "OpenGL's conventions"). From B5G6R5 the engine
  expands components by bit replication, not by 4.3.2's rounding, so
  16-bpp drawables take the read-back path. Pixels outside the drawable
  leave their texels as they were. A depth level copies the depth buffer
  (below).
- `glGetTexImage` (6.1.4): the level copied raw by the 2D engine into the
  staging buffer in bands (and by M2MF into the read-back buffer), made RGBA by table 6.1 (a luminance is the
  group's R, as Mesa reads 6.1.4) and packed under the pack state,
  without pixel transfer (6.1.4 applies none). A depth level is read as
  depths (below). `glGetTexLevelParameter`
  (6.1.3, table 6.18): width and height with the border, the internal
  format as given (1 for a level not defined), the border, 8 bits for
  each component the base format has (a depth level: none, and GL 1.4's
  `GL_TEXTURE_DEPTH_SIZE` 32).
- Proxies (`GL_PROXY_TEXTURE_1D`/`2D`) record a level the chain could
  hold or zero it. The entry `glPrioritizeTextures` keeps the values and
  `glAreTexturesResident` answers `GL_TRUE` (VRAM only).
- On the card: every group, under every forced FSAA level, 8012 checks,
  0 failures (`gl-gpu`, card B, 2026-11-21).
- Uploads: the converted rows go into the vertex ring, and the 2D engine
  copies them raw into the level (R8_UNORM, B5G6R5 and BGRA8 copies of
  the stored bytes) after `GRAPH_SERIALIZE`, in order with the draws: a
  draw queued before a `glTexSubImage2D` samples the old texels. The next
  textured draw flushes the TIC/TSC and texture caches.
- TIC entries are a cache over the table's 2048, handed out by a clock
  hand to entries no queued batch reads (each carries the fence of the
  last batch that bound it). TSC entries are a cache of their eight
  words, reset after an idle wait when full. A chain is freed once the
  fence of its last batch has passed.
- Completeness by 3.8.9 (the same base and storage on every level). An
  incomplete texture leaves its unit off.
- `GL_CLAMP` is the hardware's clamp-to-edge: the games use it for sky
  boxes and 2D pictures and expect no border colour bleeding in, the
  behaviour of the drivers they were written on. GL 1.1's letter (the
  border colour blended in at the edge, `G3D_WRAP_CLAMP_GL`) under the
  switch `GlClampSpec` = 1 (`gl_os.options` bit `GL_OPT_CLAMP_SPEC`,
  `gl/gl_os.h`). The hardware's address modes are in `docs/hw/3d.md`.
- GL 1.4's `GL_MIRRORED_REPEAT` on s, t and r (`GL_ARB_texture_mirrored_repeat`,
  `gl_has_mirror`): the sampler's MIRROR (Mesa's `nv50_tsc_wrap_mode`,
  `docs/hw/3d.md` "Coordinates"), a cube map's faces at the edge as for
  every wrap but the border, a 1D texture's t at the edge. The object's
  `GL_TEXTURE_LOD_BIAS` (GL 1.4, by version only) is summed with the
  unit's and the sum clamped to 15 before the TSC's field, as Mesa's
  state tracker sums them. GL 1.4's crossbar (`GL_ARB_texture_env_crossbar`):
  `GL_TEXTUREn` as `GL_COMBINE`'s sources by combine4's mapping
  (`FF_TA_GL_TEX0 + n`), the unit read sampling at its own coordinates,
  a unit that is off read as (0, 0, 0, 1) (the plan's D14, while Mesa reads
  (0, 0, 0, 0)).
- GL 1.3's `GL_CLAMP_TO_BORDER` (3.8.4, 3.8.5, 3.8.7, also through
  `GL_ARB_texture_border_clamp`'s row, `gl_has_border_clamp`): a wrap of
  s, t and r on 1D, 2D, 3D textures and cube maps, kept and answered.
  It is the sampler's BORDER on s, t and a 3D texture's r (a 1D texture's one
  row stays at the edge in t). The TSC's border colour is
  `GL_TEXTURE_BORDER_COLOR` as the base format makes it (`border_hw`,
  tables 3.15 and 3.21: alpha (0, 0, 0, A), luminance (R, R, R, 1),
  intensity (R, R, R, R), luminance-alpha (R, R, R, A), RGB (R, G, B, 1),
  and Mesa's state tracker sends nv50 the same), also for `GL_CLAMP` under
  `GlClampSpec`. The card gives the same picture for the colour as given
  (`docs/hw/3d.md` "Border colour"). A storage change of level 0 makes
  the TSC entry again.
- `GL_TEXTURE_MAX_ANISOTROPY_EXT` goes into the TSC's anisotropy (16 at
  most) on a linear minification only. The driver tab's forced level
  comes through `gl_os.aniso`, asked once a batch, and raises a linear
  minification to it as the HAL's `texmap_sampler` does. On the card the
  level sampled under anisotropy is the extension's (a 16:1 footprint at
  1, 2, 4, 16 samples level 4, 3, 2, 0, `docs/hw/3d.md` "Level of detail", 2026-11-16).
- `GL_EXT_texture_lod_bias` is the unit's bias in the TSC entry of
  whatever texture it samples (13 bits, 8 of them the fraction: -16 to
  15 255/256). `GL_SGIS_texture_lod`'s base and maximum level are the
  TIC entry's first and last level, its LOD clamps the TSC's.

**Pixels** (`pixel.c`, `rpos.c`, `drawpix.c`, `meta.c` and `fb.c`, GL
1.1 3.6, 3.7 and 4.3).

- *The pixel core* (`pixel.c`): the whole pixel store in both
  directions (row length, skip rows and pixels, alignment, swap bytes,
  LSB first: 3.6.3 table 3.1, 4.3.2 table 4.5), `glPixelTransfer`,
  `glPixelMap`/`glGetPixelMap` (sizes 1 to `GL_PIXEL_MAP_MAX` 256, the
  I_TO_x, I_TO_I and S_TO_S maps powers of two, colour maps floats
  clamped to [0, 1], index maps integers). The row functions unpack a
  row of client groups to RGBA floats or bytes, indices or depths and
  pack them back, with tables 3.4 and 4.7's conversions (luminance into
  R, G, B and out as R + G + B) and, when asked, the transfer
  operations. RGBA: scale, bias and `GL_MAP_COLOR`. Index: shift and
  offset, an index that becomes a colour through I_TO_R/G/B/A (every
  pixel format is RGBA), one that stays an index through I_TO_I.
  Stencil: shift, offset and `GL_MAP_STENCIL`. Depth: scale and bias. A row that
  needs no conversion is copied. GL 1.2's twelve packed types (1.2.1
  3.6.4, tables 3.8-3.12, 4.7), while 1.2 is in force: a group is one
  element of 1, 2 or 4 bytes whose bit fields are the components, the
  first in the most significant bits (in the least under a `_REV` type),
  blue first under `GL_BGRA`. `SWAP_BYTES` swaps the element before the
  fields are taken. A field f of N bits reads f / (2^N - 1) and writes
  (2^N - 1) c to the nearest. The four three-field types pair with
  `GL_RGB`, the eight four-field ones with `GL_RGBA` and `GL_BGRA`. Any
  other format is `GL_INVALID_OPERATION` in every image command, and a
  packed type before 1.2 `GL_INVALID_ENUM` (`gl_px_type_ok`).
  `GL_UNSIGNED_INT_8_8_8_8(_REV)` with RGBA8 storage are byte copies
  under an identity transfer. The pixel store's
  `GL_PACK`/`UNPACK_SKIP_IMAGES` and `_IMAGE_HEIGHT` (1.2.1 3.8.1, 4.3.2)
  are kept, answered and pushed with the client stack, read only by the
  three-dimensional images (`gl_px_row3`) and not compiled into lists.
  `glPixelStoref` and `glPixelTransferf` round an integer parameter to
  the nearest (`gl_round_param`), and `glPixelStoref` makes a boolean
  one `GL_TRUE` for any value but 0.
- *The raster position* (`rpos.c`, 2.12): `glRasterPos4f` (the 23 other
  forms derive from it) is a vertex through the CPU vertex pipeline from
  the current values (`gl_tnl_in_current`, `gl_tnl_vertex`). It is valid
  when its clip mask is 0 (inside the view volume and every enabled clip
  plane). Then the window coordinates with the clip w, the colour (the
  lit one under lighting), every unit's coordinates and the eye distance
  are kept. An invalid position leaves the other values as they were.
- *Window-coordinate quads* (`meta.c`): `gl_meta_begin` saves what the
  transform and rasterisation of a quad depend on and sets the modelview
  and texture matrices to the identity, a projection onto the drawable's
  window coordinates, the whole drawable as viewport and both ends of the
  depth range to the raster z, so a quad lands at that window depth
  exactly. The vertices' z is minus the eye distance, so fog reads it
  (the fog distance mode as |z_eye| meanwhile). Lighting, generation,
  clip planes, culling, polygon modes and offset, stipple and smoothing
  are off. With `GL_META_TEX` unit 0 samples a given texture with
  `GL_REPLACE` and the other units are off. `gl_meta_vertex`,
  `gl_meta_quads`, `gl_meta_rect` draw, and `gl_meta_end` puts everything
  back. The tests, blending, masks, fog and the logic operation stay the
  program's.
- *`glBitmap`* (3.7): no texture of its own. The bitmap is unpacked
  under the unpack state without transfer. Its lower left corner is
  floor(x_rp + 0.0001 - x_orig) (and the same in y, as Mesa). Each run of
  set bits of a row is one quad of the raster colour, textured by the
  program's units at the raster texture coordinates and fogged at the
  raster distance. Then the position moves by (xmove, ymove).
- *`glDrawPixels`* of colours, luminance and colour indices (3.6.4): the
  CPU unpacks and transfers the rows into the context's scratch texture
  (RGBA8, a power of two from 64 to 2048 a side, grown on demand, and a
  larger image is drawn in tiles), and one quad through `meta.c` draws
  it as unit 0 under `GL_NEAREST`. Group (n, m) covers the fragments
  whose centres lie in [x_rp + zx n, x_rp + zx (n + 1)) x [y_rp + zy m,
  y_rp + zy (m + 1)) (`glPixelZoom`, negative factors mirroring), so
  every sample of a pixel takes its group under forced FSAA. Exception
  D1: the fragments are not textured by the program's units (logged
  once a context when one is on).
- *`glCopyPixels`* of `GL_COLOR` (4.3.3): the source rectangle's part
  inside the drawable is read as `glReadPixels` reads it (after the
  resolve under forced FSAA), transferred by the CPU and drawn as above.
- *Depth and stencil rectangles* (`glDrawPixels` and `glCopyPixels` of
  `GL_DEPTH_COMPONENT` and `GL_STENCIL_INDEX`, exception D2, `fb.c`
  `gl_fb_write_zs`): the generated pixel programs have no depth output,
  so the buffer's elements are copied out by M2MF, merged by the CPU and
  copied back, a band at a time, every sample of a pixel under forced
  FSAA. Depths obey the scissor, the depth test with its function and
  the depth mask (without the test nothing is written). Stencil indices obey
  the scissor and the stencil write mask. No colour fragment is made,
  and the stencil and alpha tests do not apply.
- On the card the pixel groups (`pixstore`, `rpos`, `bitmap`,
  `drawpix`, `copypix`, `zsrect`, the `read` additions) pass in every
  configuration, forced FSAA 2x, 4x, 8x and B5G6R5 among them: 1812
  checks, 0 failures (`gl-gpu`, card B, 2026-11-21).

**S3TC** (`GL_EXT_texture_compression_s3tc`, `GL_S3_s3tc` and
`GL_ARB_texture_compression`, `dxtc.c`, `texcomp.c`, `tex.c` and
`teximage.c`):

- *The codec* (`dxtc.c`). The decoder (`gl_dxt_decode`, `_row`) is the
  card's (`docs/hw/3d.md` "Formats"): DXT1 by NVIDIA's interpolation,
  three colours when c0 <= c1 with index 3 opaque black in RGB DXT1 and
  transparent in RGBA DXT1. DXT3's alpha is a * 17, DXT5's alpha goes by the
  card's steps, and DXT3/5 colour blocks always have four colours. The encoder
  (`gl_dxt_encode`, `_row`) is own integer-only code, the same bytes on
  every compiler, after the common methods (single-colour tables, the
  principal axis by integer power iteration, two least-squares refits, a
  three-colour candidate for DXT1 with black for RGB DXT1's dark texels,
  DXT5's eight- and six-value modes), every error measured through the
  card's decode, red, green and blue weighted 3:4:2. RGBA DXT1 makes a
  texel with alpha below 128 transparent (index 3). DXT3 and DXT5 colour
  blocks are written with c0 > c1 (or equal with every index 0). DXT3
  takes the nearest nibble, and DXT5's alpha error stays within (max -
  min) / 13 + 1. A partial block repeats the level's texels (x mod w',
  y mod h') and reads nothing outside. `gl_dxt_init` makes the tables
  once a process (at `gl_drv_open`). Quality and speed against Mesa's
  libtxc_dxtn: `docs/build.md` "Cross-checks" (`make dxtc-check`). The
  encoder takes 1.7 to 2.2 times Mesa's time on the host.
- *Storage.* Four block storages (`GL_TH_DXT1_RGB`, `_DXT1`, `_DXT3`,
  `_DXT5`, and `G3D_TF_DXT1_RGB` is TIC DXT1 with alpha one), the chain in
  Mesa's layout counted in blocks (`docs/hw/3d.md` "Formats"). A row of
  `texcomp.c`'s table is in force while its `caps.c` row is: the four EXT
  formats (RGBA DXT1 not "general", so not listed in
  `GL_COMPRESSED_TEXTURE_FORMATS`, and `GL_NUM_COMPRESSED_TEXTURE_FORMATS`
  3 while the EXT row is in force) and the four `GL_S3_s3tc` names. Each
  format is taken on `GL_TEXTURE_2D`, the cube faces and both 2D proxies.
- *The raw path.* `glCompressedTexImage2D` defines the level as
  `glTexImage2D` does (sizes, square faces, the chain, proxies), border
  0 (else `GL_INVALID_OPERATION`), `imageSize` ceil(w/4) ceil(h/4) blocks
  (else `GL_INVALID_VALUE`, and the log line names the size expected), the
  blocks copied raw by the 2D engine (`gl_tex_put_blocks`: a block as 2
  or 4 RAW32 pixels). `glCompressedTexSubImage2D`, in Mesa's order: the
  level of that very format (`GL_INVALID_OPERATION`), inside it
  (`GL_INVALID_VALUE`), the extension's block rule
  (`GL_INVALID_OPERATION`), the rectangle's size (`GL_INVALID_VALUE`).
  The 1D and 3D compressed commands with an S3TC format are
  `GL_INVALID_ENUM`. `glGetCompressedTexImage` reads the level's blocks
  tightly packed (`gl_tex_get_rows`), and `glGetTexImage` decodes them by the
  card's rule before the pack. `GL_TEXTURE_COMPRESSED` is true on a level
  of blocks, `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` its bytes, the component
  sizes 4 (Mesa's answer). Chains are reused by layout (bytes and
  block), and `border_hw` gives RGB DXT1 alpha one.
- *Images into S3TC levels* (`gl_tc_put_rgba`): `glTexImage2D`,
  `glTexSubImage2D`, `glCopyTexImage2D` and `glCopyTexSubImage2D` into
  an S3TC format compress the image: the pixel core makes RGBA rows
  (unpack state, transfer), the encoder writes a row of blocks into
  process memory, and the row is copied into the vertex ring whole (the
  ring is write-combined: encoding into it took DXT3 ten times longer in
  the guest, 65 against 6 ms for a 256 x 256 image). Copies read the
  colour buffer back after the forced-FSAA resolve, whole blocks, pixels
  outside the drawable (0, 0, 0, 0). The sub-image calls follow the
  extension's block rule to the letter, its exception for a rectangle
  at (0, 0) of any size included (Mesa refuses that one). While the EXT
  row is in force `GL_COMPRESSED_RGB` becomes RGB DXT1 and
  `GL_COMPRESSED_RGBA` DXT5 (D2, Mesa's choice). The other four generic
  formats keep their base formats uncompressed. `GL_S3_s3tc`'s names
  store RGB DXT1 (`GL_RGB_S3TC`, `GL_RGB4_S3TC`) and DXT3
  (`GL_RGBA_S3TC`, `GL_RGBA4_S3TC`), answered as given (D3).
  `GL_TEXTURE_COMPRESSION_HINT` is kept and not followed (D5). A context
  counts what it encoded (`c->stat.tc_*`) and logs it at its end. The
  first large image a texture encodes is logged with its time.

**Mipmap generation** (GL 1.4 3.8.4, 3.8.8 and 5.6, `GL_SGIS_generate_mipmap`'s
row and `gl_has_genmip`, `genmip.c`, docs/history/plans/gl14-plan.md WP6 and D12):

- `GL_GENERATE_MIPMAP` per object (a boolean: a value that rounds to an
  integer other than 0 is `GL_TRUE`, Mesa's reading), answered by
  `glGetTexParameter`, in `GL_TEXTURE_BIT`. `GL_GENERATE_MIPMAP_HINT`
  is kept, answered, in `GL_HINT_BIT`, and chooses nothing (both paths are
  2 x 2 box filters, 3.8.8's recommendation).
- *When*: after `glTexImage1D/2D/3D`, `glTexSubImage1D/2D/3D`,
  `glCopyTexImage1D/2D`, `glCopyTexSubImage1D/2D/3D`,
  `glCompressedTexImage2D` and `glCompressedTexSubImage2D` of the base
  level (`GL_TEXTURE_BASE_LEVEL`) while it is below the maximum level
  (Mesa's `check_gen_mipmap`), a cube map's changed face only, never for
  a proxy. *What*: levels base + 1 to min(p, `GL_TEXTURE_MAX_LEVEL`), p
  the base level plus log2 of its largest size, defined with the base
  level's internal format, border and storage in the chain. An image
  without pixels defines them only (their texels are undefined). A base
  level that has no place in the chain generates nothing (`tex.c` logs
  such a level once a texture).
- *The 2D engine* for RGBA8, RGBX8, the one-byte storages of 1D, 2D
  and cube textures and the depth storage: level l + 1 from level l by
  one bilinear blit (`ORIGIN_CORNER`, DU = DV = 2, 1 along a dimension
  already 1, the origin half a step in) on the levels' block-linear
  surfaces as `RGBA8_UNORM`, `RGBX8_UNORM` (its X byte written 0, and the TIC
  reads alpha one), `R8_UNORM` and `R32_FLOAT`, after `GRAPH_SERIALIZE`,
  in order on the channel: no wait. Each texel within half a step of the
  box mean, a depth within 2.98e-8 of it (H8, `docs/hw/2d.md` "Stretched
  blits"). The fake reduces by the card's measured rounding, a float to
  the mean rounded (`gl/tests/fake.c`).
- *The CPU* for 3D textures (2 x 2 x 2), luminance-alpha (the engine
  refuses `RG8_UNORM`) and the S3TC storages: the base level from the
  command's client image (`glTexImage*`, as the upload made it, or
  `glCompressedTexImage2D`'s blocks decoded by the card's rule) or else
  read back (`gl_tex_get_rows`, a GPU wait), each level the rounded box
  mean of the one before in process memory, uploaded as an image's rows
  (S3TC levels encoded again by `gl_tc_put_rgba`). `gl_genmip_path` 1
  takes the CPU always (host tests, where a depth level's floats are the mean
  in doubles rounded to a float).
- *The footprint* (`cpu_rect`): a face keeps a record of its last whole
  CPU chain from a base level of 16384 texels or more
  (`gl_genmip_fp_min`): the base and last levels, the storage, the base
  level's size, and in process memory its levels of 1024 texels or fewer
  (`gl_genmip_keep_max`) as made before any encoding (at most 8 KiB a
  face, 5.5 KiB for a square level). A chain from an S3TC `glTexImage2D`'s RGBA (not the
  decoded blocks a read-back gives) keeps no record. After a sub-image
  (`glTexSubImage1D/2D/3D`, `glCopyTexSubImage*`,
  `glCompressedTexSubImage2D`, `gl_tex_genmip_rect`) into the base level
  of a face with a record of the same chain, only the texels that change
  are made again: D[0] the sub-image's box (out to whole 4 x 4 blocks in
  S3TC), D[j] the texels of level j whose box in level j - 1 meets
  D[j - 1], B[j] D[j] out to whole blocks in S3TC (each such block
  encoded again whole, the encoder deterministic). A kept level is made
  over D[j] in its image, which holds the rest. A larger level is made in
  a box R[j] holding B[j] and every texel the level below reads, from
  R[j - 1]. R[0] is read back from the base level (`gl_tex_get_rect`, one
  GPU wait). Each texel comes out of the same `reduce` from the same
  texels as in the whole chain, so every level is the same bytes (host
  tests compare both on every storage, 1 x N, N x 1, 3D, bordered and
  cube levels, and `gl-gpu genmip/footprint` judges such chains on the card). The
  whole chain runs instead when R[0] is more than half of the base level,
  the record is for another chain (another base or last level, storage or
  size), or anything fails. Every image of the base level drops the
  record (one without pixels while the flag is off writes nothing a hook
  would see), and every write into a
  level of the face but the base level's of a command that generates after
  it drops the record (`gl_tex_genmip_wrote`: `gl_tex_put_rows` and the
  copies' blits), and so do a chain on the 2D engine, a base level
  without texels, a failed image or sub-image and the chain's end
  (`obj_drop_chain`). The first sub-image after an S3TC `glTexImage2D`
  therefore makes the whole chain, the next ones their footprint. A 16 x
  16 sub-image into a 1024 x 1024 base level takes 117 us in LA8 (9.9 ms
  with the whole chain), 241 us in DXT5 and 233 us in RGB DXT1 (70.3 and
  60.5 ms for the first after the `glTexImage2D`, the whole chain),
  against 16, 52 and 49 us without the generation (`gl-gpu gmtime`,
  reference host, card B, 2026-11-30). The 2D engine's RGBA8 chain after
  the same sub-image takes 389 us.
- A context counts its chains on each path, the CPU's time, the
  read-backs and the footprints, and logs them at its end. The first
  whole CPU chain of a base level of 64 K texels or more is logged with
  its time. The 2D engine
  reduces a 2048 x 2048 RGBA8 chain in 1.4 ms of GPU time (`gl-gpu
  ggenmip time`, card B, 2026-11-27).

**Depth textures and the compare** (GL 1.4 3.8.1, 3.8.2, 3.8.5, 3.8.7,
3.8.13, 3.8.14, 6.1.3 and 6.1.4, the rows of `GL_ARB_depth_texture` and
`GL_SGIX_depth_texture` (`gl_has_depth_tex`), `GL_ARB_shadow`
(`gl_has_shadow`) and `GL_SGIX_shadow` (`gl_has_sgix_shadow`), `tex.c`,
`teximage.c` and `ffmap.c`, docs/history/plans/gl14-plan.md WP7 and D7-D11):

- *Formats and targets*: `GL_DEPTH_COMPONENT` and its 16, 24 and 32 (the
  SGIX names are the same values) are the base format
  `GL_DEPTH_COMPONENT` on 1D and 2D textures and their proxies. On a
  cube map face, a 3D texture or their proxies they are `GL_INVALID_OPERATION`
  (3.8.1). A depth texture takes `GL_DEPTH_COMPONENT` data and the other
  base formats colour data, `GL_INVALID_OPERATION` both ways, in
  `glTexImage` and `glTexSubImage` alike (`GL_BITMAP` is
  `GL_INVALID_ENUM`, a packed type `GL_INVALID_OPERATION`). Never
  compressed.
- *Storage* (D7): 32-bit floats whatever resolution is asked
  (`GL_TH_Z32F`: pushbuf's `G3D_TF_Z32F`, an R32_FLOAT TIC in kind 0x70,
  four bytes a texel copied raw, and the ZF32 TIC traps on that kind,
  `docs/hw/3d.md` "Depth compare"). `GL_TEXTURE_DEPTH_SIZE` is 32, the
  colour sizes 0. A depth image goes through the pixel core's depth
  unpack: table 2.6's conversion of each type, `GL_DEPTH_SCALE` and
  `GL_DEPTH_BIAS`, clamped to [0, 1] (3.8.1 "processed exactly as for
  DrawPixels"), the unpack store as for any image.
- *Copies* (3.8.2): `glCopyTexImage1D/2D` of a depth format and
  `glCopyTexSubImage1D/2D` into a depth level take the depth buffer as
  `glCopyPixels(GL_DEPTH)` reads it, `GL_INVALID_OPERATION` while the
  pixel format has no depth buffer. On a single-sampled drawable under
  the identity depth transfer one 2D-engine blit copies the Z32_S8_X24
  buffer (kind 0x60, tile mode 0) taken as RG32_FLOAT into the level as
  R32_FLOAT, the rows reversed as the colour blit's (DV_DY -1 from the
  top row, `ORIGIN_CENTER`): the floats bit for bit, no wait (H5,
  `docs/hw/2d.md` "Formats and conversions"). Otherwise (forced FSAA or
  a format's samples, a depth transfer) the read-back: the rows as
  `glReadPixels` reads them (the mean of a pixel's samples), scaled,
  biased, clamped and uploaded (`gl_tex_copy_path` 1 takes it always).
- *Queries*: `glGetTexImage` follows `GL_ARB_depth_texture`'s 6.1.4
  (D9, at 1.3 and 1.4 alike): `GL_DEPTH_COMPONENT` reads a depth level's
  floats raw (`gl_tex_get_rows`) and packs them under the pack state
  without transfer (the pixel core's depth pack, every type).
  `GL_DEPTH_COMPONENT` of a colour level and a colour format of a depth
  level are `GL_INVALID_OPERATION`, and colour and stencil indices stay
  `GL_INVALID_ENUM`. 1.4's own 6.1.4 still calls `GL_DEPTH_COMPONENT` an
  error, 1.3's sentence carried over unamended when the extension was
  promoted. Mesa (`texgetimage.c`) and the later versions follow the
  extension.
- *Parameters*: `GL_DEPTH_TEXTURE_MODE` (`GL_LUMINANCE`, `GL_INTENSITY`,
  `GL_ALPHA`), `GL_TEXTURE_COMPARE_MODE` (`GL_NONE`,
  `GL_COMPARE_R_TO_TEXTURE`) and `GL_TEXTURE_COMPARE_FUNC` (`GL_LEQUAL`,
  `GL_GEQUAL` only, D8: the other six are `GL_INVALID_ENUM`) on every
  target, kept, answered, in `GL_TEXTURE_BIT` and lists. They take effect
  on a depth texture alone. `GL_SGIX_shadow`'s `GL_TEXTURE_COMPARE_SGIX`
  (a boolean: the compare mode) and `GL_TEXTURE_COMPARE_OPERATOR_SGIX`
  (`GL_TEXTURE_LEQUAL_R_SGIX` is `GL_LEQUAL`, "r <= texture" as
  `GL_ARB_shadow`'s issue 2 reads the hardware, `_GEQUAL_R_SGIX` is
  `GL_GEQUAL`, and another value is `GL_INVALID_OPERATION`, the extension's
  Errors) set and answer the same two fields.
- *Sampling*: the depth mode is the TIC's swizzle (Mesa's L32_FLOAT,
  I32_FLOAT, A32_FLOAT: R R R ONE, R R R R, ZERO ZERO ZERO R, and a change
  writes the entry again), and the environment takes the texture as one
  of the mode's base format (`unit_base`, tables 3.22 and 3.23), the
  depth or the compare's result alike (3.8.14). `GL_LINEAR` filters the
  floats. `GL_TEXTURE_BORDER_COLOR`'s R is the border depth (3.8.7), in
  all four components of the TSC's border (the card takes the component
  at the first channel that reads R).
- *The compare* (3.8.14, D10, D11): a unit whose complete depth texture
  is under `GL_COMPARE_R_TO_TEXTURE` compares (`unit_shadow`): the TSC
  has the function (`g3d_sampler.compare`) and the stage is an OpenGL
  one with `ff_tss.shadow`, so its lookup carries the reference
  (`ffps_stage.shadow`: (s / q, t / q, sat(r / q)) where it projects,
  else (s, t, sat(r)): the program clamps R, the card does not), both
  from the same predicate (a reference without a compare, or a compare
  without one, is undefined: pushbuf/g3d_tex.h). The unit's coordinates
  have four components so r reaches the program (`gl_ffmap_needs` asks
  the wide immediate layout for them before the draw,
  `gl_tex_unit_compares`). Under `GL_NEAREST` the compare is exact.
  Under `GL_LINEAR` the card compares each of the four texels and weighs
  the 0s and 1s with its 8-bit bilinear weights, 3.8.14's "more than one
  depth texture value" (`docs/hw/3d.md` "Depth compare"). On any other
  texture the compare is bypassed.
- *Mipmaps*: given level by level as any chain, or generated (above, on
  the 2D engine as R32_FLOAT).

**Paletted textures** (`pal.c`, `GL_EXT_paletted_texture` and
`GL_EXT_shared_texture_palette`, the points G1-G12 of
`docs/history/plans/paletted.md`). The card samples no index format, so a
colour index image keeps its indices and the chain holds them looked
up:

- *Tables*: every texture object has one (NULL while it is the initial
  one, a single white RGBA entry), each proxy target one without
  entries, and the context the shared one. `glColorTableEXT` takes a
  power of two up to 256 entries, unpacked as a 1D image's pixels with
  the transfer operations, kept as R, G, B, A bytes with the base
  format of its internal format. A proxy's table is resized without
  data, and one wider than 256 reads width 0. Every change gives the
  table a new stamp (`gl_screen.pal_stamp`).
- *Images*: `GL_COLOR_INDEX1_EXT` to `GL_COLOR_INDEX16_EXT` are the base
  `GL_BASE_INDEX`. Such a level keeps one byte a texel in process
  memory (`gl_tex_image.idx`, `GL_TEXTURE_INDEX_SIZE_EXT` 8 for all six
  formats), unpacked from `GL_COLOR_INDEX` data of an integer type with
  the index shift, offset and I_TO_I map. Its place in the chain is
  `GL_TH_RGBA8` whatever the table, so a table of another base format
  needs no new chain.
- *Conversion*: the table in force is the shared one while
  `GL_SHARED_TEXTURE_PALETTE_EXT` is on, else the texture's own. An
  entry becomes a texel by table 3.15 (luminance (L, L, L, 1), alpha
  (0, 0, 0, A), intensity (I, I, I, I)), an index beyond the table reads
  entry index & (width - 1), and the environment takes the texture as
  one of the table's base format (`unit_base`, as a depth texture's
  mode). A chain records the stamp it was converted with (`pal_conv`).
  `gl_tex_validate` converts every level of a texture a unit samples
  when the stamps differ: `g3d_pal_row` (`pushbuf/g3d_pal.c`) writes the
  rows into the vertex ring and the 2D engine copies them in
  (`gl_tex_put_rows`). A table that changes while nothing samples the
  texture costs nothing, and a shared table changed every frame
  converts each texture drawn after the change once: `gltest palspeed`,
  16 of 64 textures of 256x256 drawn a frame, 300 frames, converts 4816
  chains (none of the 48 not drawn) and adds 1.9 to 2.1 ms a frame with
  the shared table or the textures' own tables changed every frame (the
  VM, the 8800 GT, 2026-12-21). A sub-image of a
  chain that is current converts its rectangle at once. The context's
  log line at its end counts the conversions at draws.
- *Not offered*: `glCopyTexImage` into an index format
  (`GL_INVALID_VALUE`) and `glCopyTexSubImage` into an index level
  (`GL_INVALID_OPERATION`), `GL_GENERATE_MIPMAP` below an index image
  (no levels, one log line a context). The tables are in no attribute
  group, the shared enable is in `GL_TEXTURE_BIT` and `GL_ENABLE_BIT`.

**The program cache, constants, bindings** (`draw.c`): fixed-function
keys hashed, looked up in a table of 512 programs and compiled by the
shader compiler. A full cache drops the programs used longest ago, as the
HAL's does (`pushbuf/pcache.h`, `hal32/design.md` section 22). Constants are uploaded as differences against
a shadow (`g3d_cb_update`). The units' TIC/TSC entries are bound before
the programs, whose keys follow what the units sample.
`VERTEX_ARRAY_FLUSH` comes after every copy (the vertex fetch keeps data across draws,
`docs/hw/3d.md` "Vertex fetch"). A copy into the ring needs no read-back: the kick's
barrier (`PB_WMB`, a locked instruction, then a read through BAR1 before
`IB_PUT`) makes the writes land, as for the HAL's vertex copies (section
11).

**The CPU vertex pipeline** (`swtnl.c`, GL 1.1 2.10 to 2.13). What
never reaches the channel (the raster position, selection, feedback)
goes through a second implementation of the vertex stage on the CPU. It
computes what the generated vertex program computes with `ffmap.c`'s
keys and constants (`shader/frontend/ffvs.c`), in single floats, with
the program's operations in the program's order: dot products summed
from the left, the reciprocal square root of max(x, 1e-30), the lights
in the generators' order (directional, point, spot), a light's terms
summed before the material multiplies them.

- `gl_tnl_vertex(c, in, out)` takes `struct gl_tnl_in` (the object
  position with its w, the colour, the normal, every unit's coordinates),
  filled by `gl_tnl_in_current` from the current values, by
  `gl_tnl_in_elem` from `gl_arr_element`'s element, by `gl_tnl_in_imm`
  from an immediate vertex of any layout (the compact one's units 2 and
  3 the current coordinates), and gives `struct
  gl_tnl_out`:
  - the eye and clip position
  - `clipmask`, the planes the vertex is outside of (bits 0-5 the view
    volume's -w <= x, x <= w, -w <= y, y <= w, -w <= z, z <= w, and bits
    6-11 the enabled clip planes)
  - `win`, window x and y (origin lower left), the depth in the depth
    range and the clip w
  - the front and the back colour, clamped (under
    `GL_LIGHT_MODEL_TWO_SIDE` the back one lit with the back material and
    the reversed normal, else the front one)
  - every unit's coordinates after generation and the texture matrix, all
    four components, also for a unit that samples nothing (the raster
    position has them, 2.12)
  - `dist`, the fog distance by `GL_FOG_DISTANCE_MODE_NV` (|z_eye| by
    default)
  - `edge` 1
- `gl_tnl_position` is the position alone (eye, clip, `clipmask`,
  `win`), which is all selection reads.
- `gl_tnl_clip_line` and `gl_tnl_clip_poly` clip against the view volume
  and the enabled planes (2.11). A point is clipped by its `clipmask`.
  Every attribute of a new vertex is interpolated in clip space, the
  edge flags are kept and the new edges along a plane are boundary edges
  (2.13.8). Their last parameter `flat` is NULL, or under `GL_FLAT` the
  provoking vertex (2.13.7: the second of a line, the last of a triangle
  or quadrilateral, the first of a `GL_POLYGON`), whose two colours every
  vertex left then gets. A primitive with a position or a crossing
  parameter that is not a number is dropped. The polygon's arrays have
  room for `cap` vertices: n + `GL_TNL_CLIP_PLANES` is enough for a
  convex polygon, and vertices beyond `cap` are dropped.
- `gl_tnl_front` decides facing from the window area (2.13.1's equation
  2.6) by `glFrontFace`. A polygon without area is back facing.
- As the generated program: the position's w is used (eye and clip
  coordinates, an `GL_OBJECT_LINEAR` plane's fourth term). The lights,
  the local viewer and the reflection vector of the sphere and reflection
  maps take the eye position times 1/w where w is not 0 (2.13.1,
  2.10.4), while `GL_EYE_LINEAR`, the clip planes, the fog distance and
  `eye` keep the eye coordinates as they are. Both faces are lit, each
  with its secondary colour under the separate specular colour (clipped
  and flat-shaded with the primary ones, while feedback and the raster
  colour take the primary colour). The specular power is limited to 1e18
  before the N.L gate. A spot light's edge is rho > cos(cutoff) (section
  12). Unlike an immediate draw, a
  tracked material is the float colour (the draw has it in bytes).
  Powers and the constant square roots come from `util.c`, within a few
  units in the last place of the interpreter's.
- Each `gl_tnl_vertex` call derives the lights and the normal matrix
  from the state again (`setup()`, `struct tnl_setup`).

`gl/tests/test_gl_swtnl.c` runs the pipeline and the generated vertex
program in the shader interpreter over random states (modelview,
projection, lights of every type, both faces' materials, colour
material, the viewer, normalisation, generation and texture matrices of
the four units, clip planes, the fog distance, GL 1.4's secondary colour
and fog coordinate) and compares clip position, lit colour, the back
colour (the program's `BCOLOR0`), coordinates, fog distance and the clip
planes' sides, at positions of any w. By default 1500 states of 16
vertices, 811808 values, none differs by more than 1e-4 x (1 + the
larger magnitude). With 60000 states, 32505324 values, none differs.
No program needs `GL_NORMALIZE` added (host test, 2026-11-27).
Where the draw path has nothing to compare with (hand-worked w = 2 and
w = -2 cases with a point light and a reflection map, window
coordinates, lighting cases worked by hand, the inputs), the test
follows GL's text. The clipping of lines
and convex polygons is judged by sampling each primitive in doubles (a
point is inside the volume if and only if it is in what is left), with
the attributes' interpolation, flat colours, NaN positions, the edge
flags and facing.

**Selection and feedback** (`select.c`, GL 1.1 5.2 and 5.3). While the
render mode is not `GL_RENDER` every draw hands its vertices over
(section 2) and nothing reaches the channel. The vertices go through the
CPU vertex pipeline (the position alone for selection, the whole vertex
for feedback). The primitives of all ten types, immediate and from
arrays, are assembled as 2.6.1 names them, clipped against the view
volume and the clip planes (2.11), and polygons are culled by facing
(3.5.1). An array draw whose vertices do not fit in memory is
`GL_OUT_OF_MEMORY`. `glClear` clears nothing in these modes (`clear.c`
returns after its error checks: Mesa's behaviour, and GL 1.1 names
no effect).

- `glRenderMode` returns the hit count (selection), the value count
  (feedback) or -1 after an overflow. Entering a mode without its buffer
  is `GL_INVALID_OPERATION` and the mode stays. The name stack is 64 deep
  (`GL_NAME_DEPTH`), with GL's errors, and is emptied on leaving
  selection.
- Selection: a point, line or polygon of which something is left after
  clipping, and a valid raster position, is a hit. Its clipped vertices'
  window depths widen the pending record's minimum and maximum. A culled
  polygon is no hit, and the polygon mode plays no part. The record (the
  number of names, both depths scaled to 2^32 - 1, the names from the
  bottom) is written at the next name-stack change or `glRenderMode`. A
  record that does not fit is written as far as it fits. `glBitmap`,
  `glDrawPixels` and `glCopyPixels` are not hits (5.2 names only
  `glRasterPos`, and Mesa agrees).
- Feedback: what would be rasterised, after clipping, culling and the
  polygon mode, in the five formats of table 5.2. The fourth position
  component is the clip w. The colour is the lit one, a back-facing
  polygon's back colour under two-sided lighting, the provoking vertex's
  under `GL_FLAT` by table 2.9. Unit 0's four coordinates are taken after
  generation and the texture matrix, not divided by q.
  `GL_LINE_RESET_TOKEN` marks where the line stipple starts again: the
  first segment after `glBegin`, every `GL_LINES` segment and a polygon's
  first edge under `GL_LINE`. One `GL_POLYGON_TOKEN` a clipped polygon
  (nothing is split into triangles). Under `GL_LINE` and `GL_POINT` a
  polygon's boundary edges by the edge flags (immediate and arrays, and the
  edges the clipping adds are boundary edges), each face by its own
  polygon mode. The pixel commands write their token with the raster
  position, and `glPassThrough` its token and value. Values past the
  buffer's end are counted and dropped.
- `gl/tests/test_gl_select.c` (host). The `select` (13) and
  `feedback` (18) scenes are judged from the buffers, also by
  `test_gl_scenes` on the host (all but `feedback/render`). On the card
  the whole `gl-gpu` run passes: 10063 checks, 0 failures (card B,
  2026-11-21).

**Evaluators** (`eval.c`, GL 1.1 5.1) run on the CPU over immediate
mode. `glMap1`/`glMap2` (f and d) take the nine targets each with orders
1 to 30 (`GL_EVAL_ORDER`). The control points are copied tightly (a 2D
map's u index fastest). A map is evaluated by Horner's scheme in the
Bernstein form, in doubles, after the domain mapping u' = (u - u1) /
(u2 - u1). `glEvalCoord` evaluates every enabled map of its dimension
and issues the results through `imm.c`'s `gli_` setters, the vertex
last, then puts the current colour, normal and texture coordinates back
(5.1). Without an enabled vertex map nothing is issued. Which map wins:
`VERTEX_4` over `VERTEX_3` (as `glVertex4`). Of the texture-coordinate
maps the one with the most coordinates wins (a missing t or r is 0, q
1, and the coordinates are unit 0's). In two dimensions `GL_AUTO_NORMAL` with a vertex map
gives the normalised dp/du x dp/dv (the domain's sign included, by the
quotient rule for `VERTEX_4`, and scaled before its square root, so very
small and very large patches give a unit normal) and wins over the
normal map. The
colour-index maps are kept and answered and evaluate to nothing
(exception E1). `glMapGrid`, `glEvalPoint` and `glEvalMesh1/2` in
`GL_POINT`, `GL_LINE` and (2D) `GL_FILL`, drawn as one quad strip a row,
hit the grid's ends exactly. A mesh is `glBegin`/`glEnd` around
`glEvalCoord`, so lists, selection and feedback see ordinary immediate
primitives. `glGetMap` d, f and i answer `GL_COEFF`, `GL_ORDER` and
`GL_DOMAIN`, a 2D map's coefficients u fastest (the reference page's
order). `GL_AUTO_NORMAL` and the map enables are drawn caps
(`GLC_DRAWN_MASK`, section 7). Checked by `test_gl_eval` against de
Casteljau's construction on random maps (17757 checks, host test,
2026-11-21) and on the card: `gl-gpu eval basic light material` 512
checks and `gl-gpu fsaa eval basic` under forced FSAA 2x, 4x, 8x 1417
checks, 0 failures (card B, 2026-11-21).

## 6. Presenting: the swap

`DrvSwapBuffers` is always a copy: the back buffer is the ICD's own,
and the 2D engine copies it into GDI's screen inside the window's visible
region, on the GL channel after the frame's 3D work, so no fence between
channels is needed. Windowed and full screen are one path. Per swap
(`gl32/icd.c`):

1. **The rule**: `nv50_flip_rule` (`core/settings.c`, linked into
   nv50gl.dll) with the driver tab's vsync and frame limit (read with
   `SETTINGS_GET` at the first context and at most every 250 ms) and the
   drawable's interval from `WGL_EXT_swap_control` (1 by default, the
   extension's, kept by the shell across a drawable made anew). With a
   wait, the frame's GPU work is waited for first (`gl_drv_finish`), then
   the display's blank after the refreshes asked for, and the copy is
   queued in it. A frame limit that is no whole number of refreshes holds
   the swap by time. Without a wait the copy goes at once.
2. **The blank** is the raster outside the desktop's picture, not the
   flip's take line: natively the lines outside the scaled picture (35 of
   1235 lines with 1024x768 scaled to 1600x1200, 0.47 ms), on the VBE
   path `[take_line, total)`. It is found by polling `SCANOUT_STATUS`.
   Blanks are counted by time from the last one's start and taken again
   from the line counter at every copy, and the poll yields (`Sleep(0)`) only
   while half a frame is left. A 1024x768 copy is short against the
   blank (0.37 ms on card B, `docs/hw/3d.md`). A poll that steps over
   the blank it was due for (the raster back up within a refresh between
   two reads) or comes just after it, and finds the raster within the
   first sixteenth of the frame's lines past the blank, copies at once:
   the copy, about 45 times faster than the raster, can tear only that
   top sixteenth of the picture for one refresh, where waiting would show
   the old frame a whole refresh more. Inside a game a read of the line
   counter can lose the processor for longer than the blank: in the
   Serious Sam TSE demo at 1024x768 with vsync, gaps of 0.06 to 2.7 ms
   between two reads on the way back from the VxD made 67 of 14293 swaps
   (0.47 %) step over their blank and show their frame for two refreshes.
   With the late copy 6 of 16565 did, and 54 copied 0 to 57 lines
   (median 8) after the blank. The test program `gldemo` alone misses none in 3599 (card
   B, the reference VM, a profiling build, 2026-11-25, `docs/software.md`
   "The Serious Sam demos: the revolver's flash and the dips"). The
   window's count line gives these copies beside the missed blanks. On the
   test PC windows of up to 410 waits had 0 or 1 missed blanks and 0 to 3
   late copies, and 1105 waits of Unreal Tournament had none
   (2026-12-22).
3. **The visible region**: `GetRandomRgn(hdc, rgn, SYSRGN)` and
   `GetRegionData`, which Windows 98 answers in the DC's coordinates
   (`docs/ddi/runtime.md` 15a), moved by `GetDCOrgEx` to the drawable's.
   A covered, partly off-screen, minimised or hidden window gets exactly
   its visible pixels. An empty region copies nothing. Where
   `GetRandomRgn` gives no region (not seen on Windows 98, logged once),
   the whole client rectangle is copied while the window's top-level
   window is the foreground one and not minimised, nothing otherwise.
4. **`SCREEN_GET`**, last, after the waits and after USER and GDI: if the
   display is not Windows' (a full-screen DOS box, a native mode not up)
   or its depth is not the drawable's, nothing is copied, the frame is
   dropped and the call succeeds (its drawing is still kicked). A new
   generation is logged with the window's counts.
5. **The copy**: one 2D-engine blit a rectangle from the block-linear
   back buffer (or, with forced FSAA, its resolved single-sampled
   buffer) to the desktop at `fb_gpu + fb_offset`, then a kick with
   `REF_CNT`, then a wait for the fence of the swap two before this one
   (`nv50_flip_lead`): at most two frames ahead. The drawable follows the
   client area's size after every swap. Nothing tells the ICD of a
   resize earlier, so one frame is drawn at the old size.

Measured in the reference VM at 59.95 Hz (`gltest swap:interval`, 32 and 16 bpp,
2026-11-16): interval 1 59.95 frames a second, 2 29.97, 3 19.98, 0 above
30000. The tab's vsync on with interval 0 gives 59.95, off with interval
1 above 30000. A 30 fps limit gives 29.97, 45 fps 44.98, 200 fps 199.3.

**Tearing.** V-sync follows the primary screen. A second screen runs on
its own clock and can show tearing. `gldemo`'s bar in full screen, recorded
from the primary screen of the test PC with the capture card (the 8800 GT,
2027-01-01): no torn frame in 844 with V-sync on, 140 torn of 211 with it
off.

**Why a copy and not a flip.** Flips need the back buffer inside the
scanout window, which the HAL's flip chains own, and a way back to GDI's
surface when the game loses the screen. Windowed GL needs the copy
anyway. A 3 MiB copy a frame is far below what limits these games.

**Beside GDI, DirectDraw and DOS boxes.** The ICD writes only inside its
window's visible region. GDI writes outside it, and the two channels
need no order between them (a GL copy in flight under a CPU read of the
same pixels is a stale read of a game window). On the VBE path the
mouse cursor is drawn into the framebuffer and a swap over it erases it
until it moves. DirectDraw and Direct3D run on their own channel and
PGRAPH context. A full-screen DirectDraw flip chain shows another
buffer, and a GL swap then writes into GDI's surface, invisible until
DirectDraw flips back. Both allocate from the core's one VRAM heap. The
HAL's budgets count only the HAL's own buffers, not the ICD's. A
full-screen DOS box drops the frames from the moment the screen is
reported not Windows': by the mini-VDD before the VBIOS's mode set, or,
without it, by nv50.drv's `SwitchToBgnd` after the VBIOS took the
display, a time in which a program does not get to swap
(`vxd/design.md` section 10, and for the timing `docs/ddi/runtime.md` 15a).
This keeps rule 6 on the VBE
path, where the desktop sits at VRAM offset 0. The 3D work into the
ICD's own buffers goes on. `tools/vm/gl-dosbox.sh` ran gldemo through
two and three round trips of a full-screen DOS box (50000 to 60000
frames dropped each, the copies back each time, in the reference VM, 2026-11-16),
and with the mini-VDD's report through two more on the native path
(2026-12-03). On the VBE path the return's mode set fails in the VM
(`docs/hw/display.md` "Mode sets").

**Mode changes and gamma.** `ChangeDisplaySettings` is nv50.drv's
ordinary mode set. The swap takes the screen's geometry at every copy,
and a depth change under a drawable drops its frames until the depth is
back (`gltest swap:mode`). `SetDeviceGammaRamp` from a GL window reaches
`GAMMA_SET` on the native path (`gltest swap:gamma`).
`WGL_3DFX_gamma_control` is not offered, and the Quake III-engine games
then use GDI's ramp.

**A minimised full-screen window.** A swap with nothing visible copies
nothing, with one exception. When the window's top-level window is
minimised, is the foreground window, has no caption, and its restored
size covers the whole screen, the swap restores it (`ShowWindow` with
`SW_RESTORE` after the swap, outside the exports' lock, at most once a
second a window, logged, `win_restore_due`). The next frame is drawn at
the minimised size and the one after it shows. GLQuake 0.97 is in this
state at every start. It minimises its own window when the window loses
the focus while it is full screen. Right after it made its full-screen
window the foreground one, it shows its "Creating 15 bit inverse
palette" progress dialog, which takes the foreground. With the
shareware data the palette it writes to `id1\glquake\15to8.pal` is not
read back, so the dialog comes at every start. When the dialog goes, the
window is the foreground window again, still minimised, and GLQuake
draws and swaps as if it were shown. Without the restore you see the
desktop in GLQuake's 640x480 until Alt+Tab, and the taskbar stays
outside that screen (the reference VM on the 8800 GT with a WinEvent
trace of the start, the test PC with the 8800 GT and card A, 2026-12-13).
A program the user minimised is not the foreground window, and a
windowed one keeps its caption or a smaller size, so neither is
restored. `gltest swap:iconic` builds the state and its counterpart.

**Forced FSAA** (the driver tab's `fsaa`, `gl/fb.c`): `gl_os.fsaa` is
asked when a drawable's buffers are made (created or resized, and the shell
reads the settings afresh), so a changed level applies to the next
window or size. At 2, 4 or 8 the drawable gets a colour buffer and a
Z32_S8_X24 buffer of that many samples a pixel in `core/msaa.h`'s layout
and kinds (0x70/0x78/0x79 and 0x61/0x62/0x63, 4x and 8x compressed, as
the HAL's forced buffers), drawn with `MULTISAMPLE_MODE`, multisample
rasterization, the sample mask every sample, and points by the D3D
raster rule (GL 1.3's multisample square, while the OGL rule covers an uneven
cross of samples, `docs/hw/3d.md` "In OpenGL"). Its single-sampled colour buffer
stays the picture every copy out reads, written by the HAL's bilinear
resolve (`nv50_ms_resolve_blit` at `NV50_MS_RESOLVE_PHASE16`, 8x through
a 2w x h intermediate: the same filter, origin and sample positions as
Direct3D's) before the swap's copy, a front present and a colour
`glReadPixels`, when something was drawn since the last one. A depth read
gives the mean of a pixel's samples, a stencil read the centremost
sample (2x, 4x sample 0, 8x sample 3). The application sees nothing else:
no pixel format, no `GL_ARB_multisample`. A level falls back one at a
time, logged, while the buffers would leave less than 128 MB of
`gl_os.vram_free` (gl32: the core's heap less every buffer object,
`BO_STATS`), exceed 8192 elements across or down, or are refused.
Unlike Direct3D's forcing (flip chains only) it covers windowed
programs too. On card B the resolve takes 0.45, 0.71 and 1.86 ms at
1024x768 at 2x, 4x and 8x (`docs/hw/3d.md` "Multisampling", 2026-11-16).

**A pixel format's samples** (formats 4-12, section 9): the drawable's
buffers are made at that level through the same code, the tab's level
not asked (the application's format wins, Direct3D's rule). A level that
does not fit falls back one at a time, logged once a drawable
("msaa Nx of its pixel format", "fewer fit"). GL sees these samples:
`GL_SAMPLE_BUFFERS` 1 and `GL_SAMPLES` the level got (0 and 0 at one
sample and under the tab's forced FSAA: forced FSAA stays invisible to
GL). Resolves, reads and pixel writes are forced FSAA's (box-mean
colour, mean depth, centremost stencil, every sample written, and GL 1.3 4.3
leaves the combination to the implementation). The multisample state
is `hwstate.c`'s group `GL_D_MS` (as Mesa's nv50 and `st_atom_msaa.c`):
`MULTISAMPLE_ENABLE` while drawing by samples (forced, or a format's
samples with `GL_MULTISAMPLE` on). `MULTISAMPLE_CTRL`'s alpha to
coverage and alpha to one (`g3d_ms_ctrl`) while 4.1.3's operations are in
effect. `MSAA_MASK` the lowest floor(v N) samples of
`glSampleCoverage`'s value, inverted on request (the same samples at
every pixel). `POINT_RASTER_RULES` D3D while drawing by samples, OGL
otherwise. No point, line or polygon smoothing while drawing by samples
(GL's with `GL_MULTISAMPLE` off). The group is marked by the four
enables, `glSampleCoverage`, a pop of `GL_MULTISAMPLE_BIT` or
`GL_ENABLE_BIT` and a bind. `glClear` writes every sample (4.2.3: the
mask 0xffff around `CLEAR_BUFFERS`, the masked stencil clear's quad
without the coverage). The card's answers are `docs/hw/3d.md` "In
OpenGL".

**Transparency antialiasing** (the driver tab's switch, `flags`
`NV50_FLAG_TAA`, `docs/history/plans/transparency-aa-plan.md`): `gl_os.taa` is
asked once a batch and again after every `gl_drv_make_current`. A change
marks the context's `GL_D_ZSA` and `GL_D_MS`. `gl_hw_taa` makes the
decision with `core/msaa.h` `nv50_taa`, the rule the Direct3D HAL takes:
with the switch on, an alpha-tested draw with `GL_GREATER` or
`GL_GEQUAL`, a reference in 0.25..0.75, blending off (or `GL_ONE`,
`GL_ZERO` with `GL_FUNC_ADD` on colour and alpha), none of 4.1.3's
operations of the application's, into a drawable rasterized by samples
(forced FSAA, or a format's samples with `GL_MULTISAMPLE`) gets alpha
to coverage at 4x and 8x (not 2x) instead of the alpha test, of an alpha
the pixel program sharpens first with its width from the alpha's
derivatives (`gl_os.taa_variant`, gl32's `TaaVariant`, section 8, gives
the plain alpha or a constant width for comparison). For the sharpened alpha `gl_validate` asks
`gl_hw_taa_sharp` before it picks the programs: its width and the
smallest 8-bit alpha the test passes, kept in `c->taa_sharp`, a change
marking `GL_D_PROG`, go through `gl_ffmap_state` into the pixel key's
`a2c` fields (`shader/frontend/a2c.c`). `zsa()` takes `ALPHA_TEST_ENABLE` from the
decision and `ms()` adds its alpha to coverage to the application's, and
while the switch is on `gl_hw_emit` emits both groups whenever one of
`GL_D_ZSA`, `GL_D_BLEND`, `GL_D_FB` or `GL_D_MS` is marked, so the two
methods never disagree. `meta.c`'s quads (`glBitmap`, `glDrawPixels`,
`glCopyPixels`, the stencil clear) are passes of the driver's own
(`c->meta`): the application's test, no alpha to coverage. GL reports
the application's state (`glIsEnabled`, `glGet`, the extension string
unchanged). Each context logs its first decision and each new
combination of function, reference, blending and samples, at most 16
lines (`gl: taa: alpha test GEQUAL 0.500, blend off, 4x: alpha to
coverage of the sharpened alpha, the test replaced`).

## 7. Contexts, threads and entry points

- `OPENGL32.DLL` calls `DrvCreateLayerContext(dc, 0)` for
  `wglCreateContext` whenever the export exists. `DrvSetContext` binds
  the context to the drawable of the DC's window and returns the
  336-entry table. `DrvReleaseContext` kicks and unbinds.
  `DrvShareLists(a, b)` gives b a's texture names and display lists,
  both or neither: it is refused when b has lists or texture names of its
  own (`gl_drv_share`, section 2). `DrvCopyContext` (`wglCopyContext`)
  is `gl_drv_copy` and answers TRUE unless that refuses. The layer-plane
  exports answer failure (no overlay planes). Every export arrives on the calling application
  thread, never with the Win16 lock held (`docs/ddi/runtime.md` 15a), so
  the ICD may wait for the GPU and call USER inside an export.
- **One GL thread at a time**: the current context is a process-wide
  pointer in gl/ and the generator emits one set of entry points. A
  `DrvSetContext` from a second thread while another thread's context is
  current is refused and logged. The target games render from one
  thread.
- **The dispatch table** (`gl/gen/gl_entries.[ch]`) is generated by
  `tools/gen/gldispatch.py` from committed inputs (rule 4): `gl11.in` (the
  336 entries in `GLDISPATCHTABLE` order, from Mesa's `gldrv.h`, checked
  against ReactOS's `glfuncs.h` by `make gen-check`), `gl_impl.in` (the
  entries with a `gli_` function, listed under their file, while the other
  forms are derived conversions: the vertex, colour, coordinate, normal
  and rectangle forms, the d forms of the matrix calls, `glPixelStoref`
  to `glPixelStorei` (a boolean GL_TRUE for any value but 0, an integer
  rounded to the nearest: `gl_px_store_param`, 1.2.1 3.6.1),
  `glRasterPos{2,3,4}{s,i,f,d}(v)` to `glRasterPos4f` with z 0 and w 1,
  `glIndex{d,f,i,s,ub}(v)` to `glIndexf` without normalisation,
  `glEvalCoord{1,2}{d,f}(v)` to `glEvalCoord1f`/`2f`, `glMapGrid1d`/`2d`
  to the f forms, `glPixelTransferi` to `glPixelTransferf`,
  `glEdgeFlagv` to `glEdgeFlag`) and `glext.in` (the extension entries,
  checked against Mesa's `glext.h`, and the 32 `glMultiTexCoord*ARB` forms
  derive from `glMultiTexCoord4fARB`, `glDrawRangeElementsEXT` from
  `glDrawRangeElements`). A parameter named `c` (`glIndex*`,
  `glClearIndex`) is `c_` in the generated code, where `c` is the
  context. `glext.in` also holds the core entries of GL 1.2 and 1.3
  beyond the 336 (51 lines: `glTexImage3D`, `glTexSubImage3D`,
  `glCopyTexSubImage3D` and `GL_EXT_texture3D`'s `glTexImage3DEXT` and
  `glTexSubImage3DEXT`, then `glActiveTexture`, `glClientActiveTexture`, the
  32 `glMultiTexCoord` forms, the four transposes, `glSampleCoverage`,
  the seven compressed ones), each under the names it belongs to:
  `GL_VERSION_1_2`, `GL_VERSION_1_3`, an extension, or several joined by
  `|` (`glDrawRangeElements` is `GL_EXT_draw_range_elements|GL_VERSION_1_2`).
  The core multitexture names derive from the ARB functions (so they
  compile into lists as those do), the `EXT` 3D names from the core
  ones, the d transposes from the f ones through a float copy. There is
  no `glCopyTexSubImage3DEXT`: Mesa's `glext.h` has it in
  `GL_EXT_copy_texture`, not in `GL_EXT_texture3D`.
  `gl_drv_get_proc` hands out an entry while any name of its column is in
  force (`gl_caps_has_ext`: a reported extension, a version reported).
  `DrvGetProcAddress` reaches it for GL 1.1 names too, and it answers
  the five WGL functions of `gl32/wgl.c` first (`wglGetExtensionsStringARB`
  and `EXT`, `wglGetPixelFormatAttribivARB`/`fvARB`,
  `wglChoosePixelFormatARB`) while their rows are in force
  (`gl_drv_has_ext`), also with gl/ down. Since `OPENGL32.DLL`'s
  `wglGetProcAddress` reaches the ICD only with a context current
  (`docs/ddi/runtime.md` 15a), a program takes the pointers under a
  context and calls them after it is gone: they need no context and use
  only static tables and the VxD (the desktop's colour from
  `SCREEN_GET`, and another device's DC has no formats). Errors go by
  `SetLastError` (`ERROR_DC_NOT_FOUND`, `ERROR_INVALID_PIXEL_FORMAT`,
  `ERROR_INVALID_DATA`). The WGL string (`gl_caps_wgl_string`) is the
  reported rows whose string is `X_WGL` or `X_BOTH`, in byte order, one
  space between names (Mesa's form), whatever the DC. `GL_EXTENSIONS`
  has only `WGL_EXT_swap_control` of them (`X_BOTH`: Quake 2 and the
  Serious Engine look for it there). `gl_stub_hit`
  logs an extension entry not built under the name called, as it does a
  GL 1.1 one.
- **Every one of the 336 entries exists and is implemented.** An entry
  not built would be a skeleton: a `gli_` function in the file of its
  family (section 2) that calls `gl_stub_hit(gl_entry_cur)`, which sets
  `GL_INVALID_OPERATION` and logs `gl: glXxx not implemented` once a
  process under the name the program called (a derived form under its
  own). None is left (`grep -h 'gl_stub_hit(gl_entry_cur)' gl/*.c` finds
  nothing), and `gl_entry_implemented[]` is 1 for every entry. `glEnable`
  of a capability that is not drawn is recorded and logged once: the caps
  from `GLC_FIRST_UNIMPL` on that are not in `GLC_DRAWN_MASK`
  (`gl_int.h`, `GLC_UNDRAWN`). A family that draws one adds it to the
  mask. The evaluator map enables never log. GL's core is a cap by
  version (section 9): a core entry beyond the 336 (`glext.in`'s
  `GL_VERSION_1_2`/`GL_VERSION_1_3` lines) is handed out while its version
  is in force.
- **Display lists** (`list.c`, GL 1.1 5.4). `OPENGL32.DLL` copies the
  table at `DrvSetContext`, so the table cannot be swapped for a
  compiling one. Instead each generated entry of a command that goes
  into lists calls `l_<Name>`, which tests `c->list.compiling` (one
  predictable branch on the context the entry has loaded) and calls the
  saver `gl_ls_<Name>`: it appends a node and returns 1 under
  `GL_COMPILE` (the entry returns) or 0 under `GL_COMPILE_AND_EXECUTE`
  (the entry goes on to `gli_<Name>`). Only the canonical forms are
  saved. The derived entries convert first. `gl/gen/gl_list.in` classes
  every name of `gl_impl.in`: `fixed` (119: scalars and arrays of a known
  count, and the generator writes saver and replay into `gl/gen/gl_list.c`,
  `gl_list.h` has the opcodes `GL_LO_<Name>`), `custom` (19, written in
  `list.c`) or `now` (60, never compiled: the commands 5.4 executes at
  once, those that return values or take client state and the list
  commands). The custom ones: images (`glTexImage1D/2D`,
  `glTexSubImage1D/2D`, `glDrawPixels`, `glBitmap`, `glPolygonStipple`)
  copied at compile time under the unpack state of the moment into rows
  without gaps, swap-bytes and LSB-first recorded with them. The
  `glPixelMap*` values are copied, the `glMap1/2` control points repacked
  as floats (the d forms saved as f). The names of `glCallLists` are kept
  as u32 offsets, `glListBase` applied when the list runs. The draws
  `glArrayElement`, `glDrawArrays`, `glDrawElements` and
  `glDrawRangeElements` are compiled to a begin, per element the enabled
  arrays' values (`gl_arr_element`), an end (2.8). GL 1.3's compressed
  images are saved as `imageSize` bytes. A proxy
  (`glTexImage1D/2D/3D` of a `GL_PROXY_TEXTURE_*` target) is executed
  at once only with its own command (1D, 2D or cube map, 3D, as 5.4
  says). Any other pairing is compiled and raises `GL_INVALID_ENUM` when
  the list runs. Replay is a switch calling `gli_<Name>` with the node's
  values, so a list behaves as the same calls made again: state is read
  when it runs, textures are bound by name, errors are raised by the
  commands as they run.
  - *Encoding*: a list is a chain of chunks of u32 words, the first of
    64 words, each further one four times the last up to 64 KiB. A node
    is one word, `op | words << 16` (0xffff: the count is the next
    word), and its argument words. A node never spans chunks (a larger
    one gets a chunk of its own) and holds no pointers.
  - *Names*: a namespace (`struct gl_listns`) is a hash of 256 buckets,
    reference-counted by its contexts. The entry `glGenLists` finds a contiguous
    free range, and a name it gave is an empty list (`glIsList` TRUE). A
    list's body is reference-counted (its name holds one reference, every
    run another), so a list deleted or redefined while it runs ends that
    run intact. Calls nest 64 deep (`GL_LIST_NESTING`). A deeper call is
    ignored and logged once a context. `glNewList` inside a list or
    inside `glBegin` is `GL_INVALID_OPERATION`, while `glCallList` is allowed
    inside `glBegin`. `gl_list_get` answers `GL_LIST_BASE`,
    `GL_LIST_INDEX`, `GL_LIST_MODE`.
  - *Memory*: a failed allocation or a node beyond 2^26 words marks the
    build. Then `glEndList` raises `GL_OUT_OF_MEMORY` and the name keeps
    its old definition. A namespace holds at most 2^20 names
    (`glGenLists` beyond: `GL_OUT_OF_MEMORY`), and one image node at most
    256 MiB.
- **Attribute stacks** (`attrib.c` and `attrib.h`, GL 1.1 6.1.14). Each
  stack has 16 entries (`GL_ATTRIB_DEPTH`, `GL_CATTRIB_DEPTH`),
  allocated at the first push. A push beyond is `GL_STACK_OVERFLOW`, a
  pop of an empty stack `GL_STACK_UNDERFLOW`, without another effect, and
  the server pair is `GL_INVALID_OPERATION` between `glBegin` and
  `glEnd`. An entry holds its mask and a copy of what a group can
  restore. A pop restores only its mask's groups by the Attribute column
  of tables 6.5-6.33:
  - the state block by the field table `gl_attrib_fields` (`attrib.h`):
    every field of `struct gl_state` has exactly one group, except the
    enable words, restored bit by bit (an enable belongs to
    `GL_ENABLE_BIT` and to its own group: `GL_FOG` to `GL_FOG_BIT` too,
    the units' texture enables to `GL_TEXTURE_BIT`, the map enables to
    `GL_EVAL_BIT`). The test `test_gl_attrib` fails on a field without a
    row.
  - `GL_CURRENT_BIT`: the colour, every unit's coordinates, the normal,
    the index, the edge flag and the raster position with its valid bit.
  - `GL_TRANSFORM_BIT`: the matrix mode and the clip planes as kept, in
    eye coordinates.
  - `GL_LIST_BIT`: the list base.
  - `GL_TEXTURE_BIT`: the active unit, each unit's environment, combine
    state and LOD bias, its 1D, 2D, 3D and cube bindings, and the
    parameters of the objects bound at the push, every one of the four
    units (6.1.14: popped from the last unit down to unit 0). As in Mesa a binding comes back by
    its name (a name deleted since is bound anew as an empty object) and
    the saved parameters go in through `glTexParameter` for each one that
    differs.
  After a pop the dirty groups of every popped group are marked, and
  `GL_COLOR_MATERIAL` follows its rule: an enable that goes off keeps the
  colour it tracked, one that is on after the pop gives the tracked
  material the current colour (2.13.3). The client stack keeps both
  pixel stores (`GL_CLIENT_PIXEL_STORE_BIT`) and the arrays, the client
  unit and the lock range (`GL_CLIENT_VERTEX_ARRAY_BIT`). GL 1.3's
  `GL_MULTISAMPLE_BIT` keeps the four multisample enables and the sample
  coverage. The client stack's pop drops
  the locked copies as a `gl*Pointer` call does. `gl_drv_copy(src, dst,
  mask)` is a push on src and a pop on dst through the same functions,
  texture bindings as names in dst's namespace. It answers 0 for src ==
  dst and refuses a NULL context or a dst inside `glBegin`, logged once
  (`GL_LOG_COPYCTX`). On the card: `gl-gpu attrib` 611 checks, and 407
  under each forced FSAA level, 0 failures (card B, 2026-11-21).
- **Errors**: each generated entry leaves its number in `gl_entry_cur`,
  and `gl_error` logs the first GL error of each entry and process with
  the entry's name and, for an enumerated argument, its value.
  The function `gl_error_why` adds what the rule refused where the error alone does
  not say it: a call between `glBegin` and `glEnd`, `glLockArraysEXT`'s
  first and count (or the lock held), an unlock without a lock,
  `glOrtho`'s and `glFrustum`'s six values, the matrix stack's mode and
  depth at an overflow or underflow. Errors
  follow the specification: an enum outside the accepted set is
  `GL_INVALID_ENUM`, a negative size `GL_INVALID_VALUE`, any of these
  between `glBegin` and `glEnd` `GL_INVALID_OPERATION`, with no other
  effect. A texture chain that finds no VRAM, also after a second try
  once the GPU is idle and freed chains are reaped, and a draw that gets
  no ring space are logged and answer `GL_OUT_OF_MEMORY`. Nothing
  blocks. Each new pixel program's stages are logged, which shows a
  game's texture environments.
- **Strings**: `GL_VENDOR` "W98NV50", `GL_RENDERER` "W98NV50 <the
  card> (NV92)", the card named by the PCI device ID the shell passes
  from GET_INFO (`gl_os` `pci_id`, `core/board.c`): "W98NV50 GeForce
  GTS 250 (NV92)" for 0 and 0615, "W98NV50 GeForce 8800 GT (NV92)" for
  0611, `GL_VERSION` "1.4.0" followed by the release
  (`nv50core/version.h`, the version reported, section 9). None of the
  target games' renderer-name checks matches it, which is their generic
  path, and none of them compares the version (`docs/software.md`). The
  extension string stays below 1024 bytes (`ext_string[1024]`, 984 bytes
  and 43 names): the smallest copy a target game makes is 1024 bytes
  (Quake III 1.11 and Wolfenstein's multiplayer, the others' in
  `docs/software.md` "S3TC in the OpenGL programs"), and new names are
  appended, so a game that cut the string would lose only them. The
  bound in force is 999 bytes: Unreal Tournament 436 and Deus Ex
  1.112fm fault at start-up on a string of 1000 to 1023 bytes (their
  launcher's log line overflows: `docs/software.md` "The `GL_EXTENSIONS`
  bound of the Unreal engine"). Every name
  added must keep the string at 999 bytes or less: 15 bytes are left,
  and `GL_IBM_texture_mirrored_repeat` (the ARB name's code, 31 bytes
  with its space) stays pending. The two paletted textures' names (54
  bytes, `PalTextures`, section 8) take the place of three that give
  way while either is named (`GL_EXT_SW_GIVE` in `caps.c`):
  `GL_NV_blend_square`, `GL_ARB_window_pos` and `GL_SGIS_texture_lod`
  (57 bytes, the string then 981). These are the three names no game or
  engine of 1996 to 2004 whose code could be read looks for, and each
  is a core feature (GL 1.4, 1.4 and 1.2), so their features stay in
  force and a program that reads `GL_VERSION` uses them. The next to
  give way would be `GL_ARB_texture_mirrored_repeat`,
  `GL_EXT_blend_func_separate` and `GL_EXT_draw_range_elements`. The
  SGIX pair stays named, because Paul's Projects' shadow-map demo
  (`docs/software.md` "The GL 1.4 tech demos") takes its 24-bit path
  only with it. `GL_ARB_texture_compression`'s
  seven `ARB` entry names derive from the core compressed commands and
  are handed out by that row.

## 8. Faults, logging and switches

- Log lines start `gl: ` and go where the other parts write theirs
  (`LOG_WRITE`'s targets: port 0xE9 in a VM, the VxD's ring on a PC).
  In the VM a line costs the program about 2 ms (a line of 105
  characters inside `glTexImage2D`, the Serious Sam TSE demo, a
  profiling build, 2026-11-25), so a line a game can cause again and
  again is said once a context: the one of a texture's level 0 given at
  another size (section 12) was said once a texture, and the Serious
  Engine, which deletes and makes its shadow maps' textures as it goes,
  had it 27 times in four minutes of play.
- Every export logs its arguments, its answer, the thread and the Win16
  lock's count (`_ConfirmWin16Lock`): its first four calls, then at powers of
  two, all with `GlLog` = 1. The swap logs every change of the rule
  and of the screen's generation and, when a window or the GL goes, its
  counts (swaps, copies, dropped frames, blanks missed, copies just after
  a blank the poll stepped over).
- Each export runs inside a small frame at `fs:[0]` whose handler logs
  `gl: FAULT in DrvX: code, address, nv50gl+offset, registers` and passes
  the fault on to the application: nothing is answered or unwound (it is
  not the HAL's answer-and-resume frame). The link map
  (`build/win98/gl32/nv50gl.map`) names the function. The `gl*` entries
  have no frame: one costs about 4 ns an entry, and `glVertex3f` runs
  hundreds of thousands of times a frame in Quake 2.
- Registry switches under `HKLM\Software\W98NV50\nv50`, read when the
  DLL loads:
  - `GlOff` (offer no pixel formats: the system's software renderer
    takes over, the A/B for "is it our driver")
  - `GlLog` (every export call logged)
  - `GlClampSpec` (`GL_CLAMP` by GL 1.1's letter, `gl_os.options`)
  - `GlMsFormats` (default 1, while 0 offers the three plain pixel
    formats only)
  - `GlTexUnits` (`gl_os.tex_units`, for an A/B run of a program on
    fewer units, docs/history/plans/gl14-plan.md WP9): 2, 3 or 4 is at
    most that many texture units, `GL_MAX_TEXTURE_UNITS` too, and 0 or
    absent the limit row's
  - `PalTextures` (`GL_OPT_PAL`, read as nv50hal.dll reads it): 1 or
    absent puts the rows of `GL_EXT_paletted_texture` and
    `GL_EXT_shared_texture_palette` in force, 0 leaves them out
    (`SETTINGS.md` "Paletted textures")
  - `TaaVariant` (transparency antialiasing's
    variant, `gl_os.taa_variant`, read as nv50hal.dll reads it: absent and
    every value not named the default, the alpha sharpened by its
    derivatives, 2 the plain alpha, 3 the sharpened alpha with its width
    in bits 8-15, hal32/README.md "Registry switches" and section 6)
- `GL_OPT_EXT_TEST` (`gl_os.options`, not a registry switch): the rows of
  `caps.c` that are implemented but not reported yet work as if
  reported, except in `GL_EXTENSIONS`. Both gl-gpu and the host tests set it
  (section 9). `GL_OPT_CORE_ONLY` (test only) turns every extension row
  off (`GL_EXTENSIONS` empty, no row's entries or enums), so a scene can
  show that a version's features are taken by the version alone.

## 9. What is reported (rule 1)

nv50gl.dll reports an extension (in `GL_EXTENSIONS` or through
`DrvGetProcAddress`), a pixel format and a limit (`GL_MAX_*`, the point
size and line width ranges, subpixel bits) only when a named scene
passes on the card (`gl-gpu`, `make hw-test`) and in the guest
(`gltest`). The tables live in one file, `gl/caps.c`, as the Direct3D
caps live in `hal32/d3d/init.c`. Each row names its scene
(`group/name` of the scenes, section 10). **GL's core is a cap by
version**: `GL_VERSION` names `GL_CORE_REPORTED` (`caps.c`, 14, "1.4.0",
since its criteria passed: every feature of the version built or an
exception, the whole `gl-gpu` run, `gltest` whole at 32 and 16 bpp,
`make hw-test`, `gates.sh` and the application runs. The steps: "1.2.1" on
2026-11-22, "1.3.0" on 2026-11-23, "1.4.0" on 2026-11-27), and a
version whose features are built but not reported yet (`GL_CORE_BUILT`,
14, which a build may set,
`-DGL_CORE_BUILT=N` in a build directory of its own) is in force
under `GL_OPT_EXT_TEST` only, as a pending row is (`gl_caps_core`). Each
step of `GL_CORE_REPORTED` is a commit of `caps.c` alone. A later
version's limits answer only while it is in force (`limit_core`), and an
extension's limits while its row or the version that took it is
(`limit_taken`: `GL_MAX_TEXTURE_UNITS` by multitexture, its value also
the units GL takes, `gl_units`, bounded by `GlTexUnits`,
`GL_MAX_CUBE_MAP_TEXTURE_SIZE` by cube maps, the anisotropy maximum by
its row, `GL_MAX_TEXTURE_LOD_BIAS` by its row or 1.4), its
enums and caps likewise (`gl_cap_index` maps `GL_TEXTURE_3D` at 1.2,
the multisample enables at 1.3). An entry not built is a stub that logs
(section 7).

**How a row lands.** A row whose code is in waits in `caps.c`'s
`pending[]`/`pending_limits[]`. Under `GL_OPT_EXT_TEST` (gl-gpu and the
host tests) it works as if reported but is not in `GL_EXTENSIONS`. Since
`wglGetProcAddress` gives only reported entries in the guest, the row's
`gltest` case runs on a build that carries the row. Once the card and
the guest pass, the row moves into `exts[]` or `limits[]` in a commit of
`caps.c` alone. The rows reported today and their scenes are listed in
`README.md`. An extension's enums and parameters are accepted only while
its row is reported (`gl_caps_has_ext`, also under `GL_OPT_EXT_TEST`).
Before that they are the errors plain GL 1.1 gives (`GL_CLAMP_TO_EDGE`
is `GL_INVALID_ENUM` without `GL_EXT_texture_edge_clamp`).

**Pixel formats** are rows of `caps.c` too (`pfs[]`, `pending_pfs[]`,
`gl_caps_pf_count` and `gl_caps_pf`, `struct gl_pf` in `gl_drv.h`), each with
its test, a pending one counted only under `GL_OPT_EXT_TEST`. Offered
only on 16- and 32-bpp desktops (at 8 bpp, with `GlOff`, without the VxD
or a VxD without `SCREEN_GET` the ICD offers none and `OPENGL32.DLL`
serves the DC with its 24 generic formats). All are
`PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER`, RGBA, no
generic flag, the desktop's colour bits. The buffers underneath are the
same (Z32_FLOAT with stencil), the descriptors differ so that GDI's
`ChoosePixelFormat` and Quake III's own scoring find an exact match.
The formats with samples come after the plain ones, each with its
twin's descriptor (a descriptor has no field for samples), so that
every request finds a plain format first. `GlMsFormats` = 0 offers the
plain three only:

| # | Alpha | Depth | Stencil | Samples | Test |
| --- | --- | --- | --- | --- | --- |
| 1 | 8 at 32 bpp, 0 at 16 | 24 | 8 | 1 | `gltest pf`: depth test, stencil counting, destination alpha blending |
| 2 | as 1 | 24 | 0 | 1 | `gltest pf` |
| 3 | as 1 | 16 | 0 | 1 | `gltest pf` |
| 4, 5, 6 | as 1, 2, 3 | | | 2 | `msaa`, `gltest msaa:2` |
| 7, 8, 9 | as 1, 2, 3 | | | 4 | `msaa`, `gltest msaa:4` |
| 10, 11, 12 | as 1, 2, 3 | | | 8 | `msaa`, `gltest msaa:8` |

`OPENGL32.DLL` appends its 24 generic formats after the ICD's
(formats 13-36). `gl/pf.c` answers a format by its WGL attributes for
`WGL_ARB_pixel_format` and `WGL_ARB_multisample`: no more than the
descriptor says (acceleration full, swap method undefined, GDI,
bitmaps, palettes, stereo, layers, transparency and accumulation none,
the shares true on the main plane as the extension says),
`WGL_NUMBER_PIXEL_FORMATS_ARB` the ICD's count (checked before the
format number). The entry `wglChoosePixelFormatARB` matches by Mesa's criteria
and weights (`stw_ext_pixelformat.c`: an exact attribute that differs
drops a format, a minimum not met drops it, the excess a penalty, ties
by number), booleans as booleans, unknown and 3dfx attributes skipped,
the float list rounded, a NaN 0. What `ChoosePixelFormat` picks for the games' requests
is in `docs/ddi/runtime.md` 15a: a request without stencil still gets
the stencil format, and format 2 is reached only by a program that
scores the formats itself, as Quake III does.

**Extensions behind a switch.** `GL_EXT_paletted_texture` and
`GL_EXT_shared_texture_palette` are reported unless `PalTextures` is 0
(section 8). It is 1 by default, as for the Direct3D driver's P8
textures (`hal32/design.md` 18).

**Extensions that are not offered.** Not offered for any game, and accepted as such:
`GL_EXT_color_subtable` (its `glColorSubTableEXT` is the paletted row's), `GL_ATI_pn_triangles`, `GL_3DFX_*`, `GL_WIN_swap_hint`,
`GL_SGI_cull_vertex`, FXT1 and `GL_EXT_clip_volume_hint` (a hint, which may
be added empty if a binary insists). Not planned unless a game needs them:
`GL_ATI_texture_env_combine3`, vendor vertex-buffer extensions and `GL_NV_vertex_array_range`. Not
offered with S3TC: DXT2 and DXT4, sRGB, 3D and other compressed
formats (FXT1, LATC, RGTC). Not reported with GL 1.4:
`GL_ARB_shadow_ambient`, `GL_EXT_shadow_funcs`, `GL_MESA_window_pos`,
`GL_ARB_imaging`, the point-sprite extensions,
`GL_EXT_texture_mirror_clamp`.

## 10. Testing

The scenes (`gl/tests/scenes.c` and `gl/tests/scenes_*.c`, and the groups
are listed in `README.md`) are written against the GL API only: each draws a small picture, reads it back with
`glReadPixels` and compares it with a picture it computes from GL's
rules (a model rasteriser with GL's pixel centres, window coordinates
from the lower left, colours quantised as the drawable stores them).
Pixels whose centre lies within 0.05 pixel of an edge are not judged,
except in the scenes about edges (`basic/centres`, `basic/fill`). Under
forced FSAA the models cover each sample. The same file runs in four
places: `gl/tests/test_gl_scenes` (host, `make test`, over the fake
channel: no scene raises a GL error), `tools/linux/gl-gpu` (the card,
`make hw-test`), `tools/linux/gl-ref` (the host's Mesa, a check of the
scenes' own models) and `tools/win98/gltest` (the guest, through GDI,
`OPENGL32.DLL` and the ICD, plus the WGL cases). The configurations,
the forced runs and the differences gl-ref knows: `docs/testing.md`
2.6, 2.7 and 3.2.

The scenes are split by the part of gl/ they judge: `scenes.c` holds
the model, the judging and the scenes of the subset, and exports what
the other files use through `scenes_int.h` (everything with the `gls_`
prefix). Each family of the GL 1.1 completion has its own file
`scenes_<part>.c` with a table `gls_scenes_<part>[]` and a reset
`gls_reset_<part>` (`list`, `attrib`, `pixel`, `teximage`, `raster`,
`light`, `eval`, `select`, `get`). `gls_run` walks `scenes.c`'s table,
then the others in that order. A group may span tables. Before every
scene `scenes.c`'s reset puts back GL's initial state as far as its
scenes change it, then every file's reset puts back what its own scenes
change, then the errors are cleared. `struct gls_gl` has every one of
the 336 entries (the guest's `OPENGL32.DLL` exports them all), the 49
core entries of 1.2 and 1.3 and the 47 of 1.4 (with their 47 extension
names), bound from the driver's lookup and NULL
while their version is not in force. The files of GL 1.2 and 1.3
(`pix12`, `tex3d`, `spec`, `core12`, `core13`, `tex13`), then S3TC's
(`s3tc`), the multisample one (`msaa`) and GL 1.4's (`blend14`, `swrap`,
`wpos` and `mdraw` in `scenes_frag14.c`, `tex14`, `point14`, `scolor` and
`fogcoord` in `scenes_scolor.c`, `genmip`, `depthtex` and `shadow` in
`scenes_depth.c`, `core14`, `tex4`) are walked after `get`, in that
order. `scenes_texspeed.c` and `scenes_readspeed.c` hold no scene: their
`gls_texspeed` and `gls_readspeed` time texture uploads and read-backs
through the GL API for `gl-gpu texspeed`, `gl-gpu readspeed`, `gltest
texspeed` and `gltest readspeed`, the same code on the card from Linux
and in the guest (section 11), and `gls_run` does not run them. `gls.core` is the version
in force (gl-gpu and `test_gl_scenes` from `gl_drv_core`, gl-ref and gltest from the `GL_VERSION` read, where Mesa's
"4.5" counts as 14). The function `gls_core(e, v)` lets a scene of a later version
print "not offered" and return without a check. `basic/get-all` and
`test_gl_get` walk `gettab.h`'s rows up to the version in force, and
1.4's also while the extension row that brings each is (`GT_ROWEXT`).
The scene `core14/get-all` (in `get`'s table, beside the walk it shares) walks
1.4's rows by the version alone, and `test_gl_get` walks and scans once
more without `GL_OPT_EXT_TEST`, as the guest has it. `core12/version`,
`core13/version` and `core14/version` take each version's additions by
their core names. The host test `test_gl_scenes` runs them and `core14/get-all` once
more under `GL_OPT_CORE_ONLY`.

Windows 98 receives only code that passed on the card. The host tests
(`gl/tests/test_gl_*.c`) check each part against a reference written
from the specification and independent of gl/: the environment and
combine modes through the generated pixel programs in the interpreter
against GL 1.1's table 3.11 and the extensions' text, fog, lighting and
coordinate generation against the specification's formulas
(`test_gl_light`: 586 checks, 1680 lit vertices and 792 back colours
against GL 1.1 2.13.1 in doubles, the two-sided keys and
`VERTEX_TWO_SIDE_ENABLE`), the CPU
vertex pipeline against the generated vertex program (section 5), the
pixel core against a reference written from 3.6 and 4.3.2
(`test_gl_pixel`, 897 checks, also the raster position and the pixel
commands over the fake channel) and `glReadPixels` (`test_gl_read`, 1448
checks: with the read-back buffer and again without one), the texture image commands (`test_gl_teximage`, 29221 checks:
`glCopyTex*` into the six storages at 32 and 16 bpp by both paths,
`glGetTexImage`, `glGetTexLevelParameter`, proxies, priorities,
residency, the 1D enable, the generated mipmaps after a sub-image over
its footprint against the whole chain, and `test_gl_tex` 10542 checks), the
rasterisation methods (`test_gl_state`: the stipple, logic operation,
edge-flag and smoothing methods' values), the attribute stacks
(`test_gl_attrib`, 861 checks: the field
table covers `struct gl_state` as laid out, every field and enable
comes back from its group's pop and from no other), selection and feedback (`test_gl_select`, 421 checks), display lists
(`test_gl_list`, 931 checks: the encoding, every generated
saver's round trip, names, nesting, images, arrays, sharing, memory), every
`glGet` and `glIsEnabled` name of `gettab.h` on a new context
(`test_gl_get`, 25663 checks, host test, 2026-11-30: the four queries,
the exact count, the initial values, the conversions,
`glEnable`/`glDisable`, a scan of every enum value 0-0xffff for answers
outside the table, while the scene `basic/get-all` walks the same table
through the GL API), texel
storage against `g3d_tex`'s layout through the fake's block-linear model,
vertex fetch, read-back, swap bookkeeping, statistics and the generated
table's order. Four texture units (docs/history/plans/gl14-plan.md WP9):
`test_gl_tex4` (3794 checks, host test, 2026-11-27: the count under
`GL_OPT_EXT_TEST`, without it and bounded by `gl_os.tex_units`, the
refusals, units 2 and 3's state and queries, 400 four-unit environment
programs in the interpreter against table 3.11 and `GL_ADD`'s, the
crossbar's `GL_TEXTURE3` and `GL_TEXTURE0`, the TIC/TSC bindings 0-3,
the compact, wide and wide4 layouts and their strides, each unit's
coordinates from immediate mode, arrays, `glArrayElement` and current
values, the wide4 layout's most vertices, the attribute stacks, lists,
the raster position), and `test_gl_texgen` and `test_gl_swtnl` generate and
transform on all four units.

## 11. Performance

The measurements (frame rates, per-frame counters, CPU profiles against
the Direct3D HAL, the experiments) are application results:
`docs/software.md` "OpenGL against Direct3D: where the time goes". The
barrier fact behind the second decision is `docs/hw/3d.md` "Vertex
fetch". What they settled in the design:

- **No cache of client-array copies.** gl/ copies every draw's range
  into the ring, twice the bytes of the HAL, whose draws reuse a copy
  made earlier in the same DrawPrimitives2 call, a bracket GL has not
  for client arrays: they may change between any two draws without a
  call, and a safe hash reads every byte.
- **Every array draw sends its whole vertex binding** and
  `VERTEX_ARRAY_FLUSH`. The HAL keeps a binding that did not change.
- **No read-back after a vertex copy.** The kick's barrier makes the
  copy land (`test_gl_arrays copied_at_kick`, card B and the reference
  VM, `arrays cva basic light` 20 and 10 times, 0 failures, 2026-11-16).
- **A kick ends in a `REF_CNT` fence, and the batch size stays**: the
  fence costs about 1 %, fewer kicks lose a quarter (the GPU gets the
  frame late).
- **The tab's settings are aged with `GetTickCount`** (`gl32/vxd.c
  glv_settings`) at the first textured draw of every batch, and the
  swap reads it three or four times. Asking less often saves ring-0
  time and no frame rate, so it stays.
- **A game's own settings** (`core/profile.h`, `SETTINGS.md` "Settings
  for one game") are looked up once, in nv50gl.dll's `DllMain`, by the
  program's full path. `glv_settings` lays them over every copy it reads.
- **`glFinish` waits for everything sent**, as GL says. Unreal
  Tournament 2003 and Quake III call it every frame, and the GPU idles
  at each frame's start until the next first kick. A `glFinish` before
  a swap is not treated as a flush: that would not be GL.
- **Texture uploads cost what their bytes cost**, at every size: the
  rows go through the vertex ring in bands of up to 1 MiB with no wait
  but a ring segment's, and the 2D engine's copies are a small part.
  `gltest texspeed` (`gl/tests/scenes_texspeed.c`, reference VM, card B,
  2026-11-28), each to `glFinish`: `GL_RGBA8` 256 to 2048 a side at 1.9
  to 2.2 GB/s of the client's bytes (1024 x 1024 in 1.96 ms, 2048 x 2048
  in 7.7 ms, a 724 x 724 sub-image 0.97 ms), `GL_RGB8` and
  `GL_LUMINANCE8` 1.2 to 1.7 GB/s, raw DXT5 blocks 1.4 to 2.1 GB/s, RGB
  DXT1 encoded by the driver 18.4 MB/s (the encoder's time). A new
  texture costs what an image into the old one does (the chain's
  `BO_ALLOC` is not seen at these sizes), and 128 new 256 x 256 `GL_RGBA8`
  textures with their nine levels take 28.8 ms (224 us a texture). On
  the Linux host the same code is bound by the uncached BAR1 (about 400
  MB/s, RGB8's byte stores 19 MB/s, `docs/hw/basics.md` "BAR1
  write-combining"): `build/gl-gpu`'s times say nothing of the guest's.
- **Read-backs go through system memory** (section 3): the CPU reads
  each band from the read-back buffer, not from VRAM through BAR1 one
  bus read at a time (`docs/hw/basics.md` "MMIO quirks"). `gltest
  readspeed` (`gl/tests/scenes_readspeed.c`, reference VM, card B,
  2026-11-30), without the buffer and with it: `glReadPixels` of 256 x
  256 depths as bytes 108.2 -> 0.71 ms, as floats 108.1 -> 0.92 ms, of
  RGBA bytes 215.1 -> 0.32 ms, of stencil indices 107.4 -> 0.54 ms (512
  x 512 four times as long both ways). A `glCopyTexSubImage2D` of 256 x
  256 into `GL_ALPHA8` or `GL_LUMINANCE8` (the read-back path) takes 54.9 ->
  1.11 ms, into `GL_RGBA8` (the blit path) 39 us both. A `glGetTexImage`
  of a 256 x 256 RGBA8 level takes 53.9 -> 0.33 ms, Paul's Projects'
  shadow-map demo's step (a depth clear, 256 x 256 depths as bytes, a
  `GL_ALPHA8` sub-image) 108.2 -> 0.82 ms (the demo's frame rates:
  `docs/software.md` "Paul's Projects' shadow-map demo"). What a depth
  read costs is mostly the CPU's conversion. `build/gl-gpu
  readspeed` on the reference host gives the same picture (the step
  106.8 -> 0.78 ms).

## 12. Deviations from GL and known limits

Deliberate, each logged once where a program can run into it:

- `GL_CLAMP` is clamp-to-edge unless `GlClampSpec` is set (section 5).
- **The imaging subset** (exception X1 of `docs/history/plans/gl13-plan.md`,
  1.2.1 3.6.2 and 4.1.7's blend colour and equation, optional in 1.2):
  `GL_EXTENSIONS` has no `GL_ARB_imaging`, its entries are NULL from
  `wglGetProcAddress` and its enums are `GL_INVALID_ENUM`. The table `gettab.h` has
  no rows for its names and `test_gl_get`'s scan finds no answer for
  them. GL 1.4 makes the blend colour and equations core, and they are
  built (section 5). The colour tables, convolution, histogram, minmax
  and colour matrix stay out (the plan's D1 for 1.4).
- `glSecondaryColorPointer` takes a size of 4 beside table 2.4's 3 (its
  RGB used, Mesa's and the later versions' rule), so a program passing 4
  keeps a valid pointer. The secondary colour's alpha is 1 and unused.
- **Colour index** (exception E1 of `docs/history/plans/gl11-plan.md`): no pixel
  format is colour-index (an 8-bpp desktop gets the system's renderer,
  section 9), and every context keeps the index state as GL 1.1 says for
  an RGBA context: all `glIndex` forms (allowed between `glBegin` and
  `glEnd`), `glClearIndex` and `glIndexMask` (`GL_INVALID_OPERATION`
  there) set state and nothing draws with it, without an error or a log
  line. The query `glGet` answers `GL_CURRENT_INDEX` and `GL_INDEX_CLEAR_VALUE`
  (rounded), `GL_INDEX_WRITEMASK` (exact), `GL_INDEX_BITS` 0,
  `GL_INDEX_MODE` false. A `glEnable(GL_INDEX_LOGIC_OP)` is recorded
  without a log line, and a draw with the index array enabled
  (`glIndexPointer`) draws without an error.
- **Accumulation buffer** (exception E2): no pixel format has one
  (`cAccumBits` 0). As GL 1.1 says for a context without it: `glAccum` is
  `GL_INVALID_OPERATION`, logged once a context (an unknown operation
  `GL_INVALID_ENUM`). The entry `glClearAccum` clamps to [-1, 1], is
  kept and answered. A `glClear(GL_ACCUM_BUFFER_BIT)` is accepted and
  clears nothing. `GL_ACCUM_*_BITS` are 0.
- `glGetIntegerv(GL_ALPHA_TEST_REF)` converts the reference like a colour
  (table 2.6), as Mesa does. The letter of 6.1.2 would round it.
- `glMultiTexCoordARB` takes the unit numbers below
  `GL_MAX_TEXTURE_UNITS` as targets, as Mesa does (other invalid
  targets stay errors, and GL 1.4 2.7 leaves them undefined).
- `glMaterial` between `glBegin` and `glEnd` applies to the whole
  primitive, on both faces (the value at `glEnd`, exception E3). `GL_COLOR_MATERIAL`, the usual way to
  vary materials per vertex, is exact. A tracked material is the vertex
  colour as bytes (rounded to 8 bits, clamped to [0, 1]),
  while `glGetMaterial` answers the float colour.
- Selection and feedback (section 5): in feedback an immediate vertex's
  colour comes back as the wide layout keeps it, clamped to 8 bits a
  component (array colours are exact). A polygon without area counts as
  back facing and is a hit unless back faces are culled (Mesa drops it).
  The entries `glSelectBuffer`/`glFeedbackBuffer` with a NULL buffer store size 0,
  so entering the mode then is `GL_INVALID_OPERATION`, and the mode stays
  (Mesa switches anyway).
- A spot light's cone ends at rho > cos(cutoff) (Mesa's, where GL says >=),
  in the CPU pipeline too.
- Under two-sided lighting `GL_LINES` take the front colour, and a
  polygon drawn in `GL_LINE` mode its face's (`docs/hw/3d.md` "Two-sided
  colours").
- An incomplete cube map before an enabled complete 2D texture leaves
  the unit off (GL 1.3 3.8.15 and 3.8.10), while Mesa takes the next enabled
  target with a complete texture.
- A depth read gives the stored float whatever depth bits the pixel
  format names (16 and 24 alike).
- A read from a B5G6R5 drawable into a packed type with wider fields
  goes through the 8-bit bytes `glReadPixels` makes of the stored value,
  so a 10-bit field can be two steps from q / (2^m - 1) (`packed/read`,
  the card, 67x53 B5G6R5, 2026-11-22).
- Pixel rectangles (section 5): exception D1, `glDrawPixels` and
  `glCopyPixels` are not textured by the program's units (GL textures
  them at the raster position's coordinates). Exception D2, their depth
  and stencil forms make no colour fragment and pass no stencil or alpha
  test. The quads of `glBitmap`, `glDrawPixels` and `glCopyPixels` are
  fogged at the raster distance taken as positive: under
  `GL_EYE_PLANE`'s signed distance a raster position behind the eye is
  fogged as if in front.
- The default texture (name 0) is each context's own, also when contexts
  share their names (the later specifications' rule, while GL 1.1 does
  not say).
- Texture levels: a level that does not follow level 0's chain is
  recorded but not stored. Level 0 re-specified at another size drops
  the other levels, logged once a context (GL keeps them, incomplete).
  With
  `GL_TEXTURE_BASE_LEVEL` above 0 the base level must have the storage
  the chain was made for.
- **Texture borders** (exception E4): border 1 is accepted, the interior
  stored and the border texels dropped. The sizes, `GL_TEXTURE_BORDER`
  and the sub-image offsets (from -border) keep the border. Sampling
  beyond the edge follows the wrap mode with `GL_TEXTURE_BORDER_COLOR`.
  Logged once a context ("border texels dropped (E4)"). Mesa strips the
  border instead.
- **3D texture borders** (exception X2): as E4, `border` 1 accepted,
  the border texels dropped, the sizes and `GL_TEXTURE_BORDER` keep it.
- S3TC: the decode is the card's (NVIDIA's DXT1 colours: white and
  black give green 0xaf/0x50 where the appendix's thirds give 0xaa/0x55,
  and DXT5's alpha by the card's steps), and `glGetTexImage` returns what is
  sampled (C1 of `docs/history/plans/s3tc-plan.md`, a hardware limit like the
  16-bit formats' bit replication). 1D, 3D and bordered images of an
  S3TC internal format through `glTexImage*`/`glCopyTexImage*` are
  stored as their base format, uncompressed (`GL_TEXTURE_COMPRESSED`
  false, the internal format the base one: 3.8.1, D7). Mixing RGB DXT1
  and RGBA DXT1 levels in one chain makes the texture incomplete (the
  storages differ: 3.8.10 "the same internal format").
- **Depth textures** (GL 1.4, section 5): 32-bit floats whatever
  resolution the internal format asks (D7: 3.8.1 lets the GL choose,
  `GL_TEXTURE_DEPTH_SIZE` 32). The entry `glGetTexImage` reads them with
  `GL_DEPTH_COMPONENT` as `GL_ARB_depth_texture` and GL 1.5 do, where 1.4's
  6.1.4 calls that format an error (D9, section 5). `GL_TEXTURE_COMPARE_FUNC`
  takes 1.4's `GL_LEQUAL` and `GL_GEQUAL` only (D8: `GL_EXT_shadow_funcs`
  is not offered). Under `GL_LINEAR` the compare's result is the card's
  weighting of four compares by its 8-bit weights (D10).
- 1D textures sample a 2D texture of one row: the hardware's level of
  detail takes t into account, so a t that varies across a primitive
  changes the mip level, while `glTexCoord1` and coordinates with s only are
  not affected.
- **Compressed formats.** S3TC's (section 5) are the only ones, in
  force while `GL_EXT_texture_compression_s3tc` (and `GL_S3_s3tc` for
  its names) is reported. The encoder is lossy, within the bounds of
  `make dxtc-check` (`docs/build.md` "Cross-checks"). Without the rows
  (`GL_OPT_CORE_ONLY` shows it) the compressed API holds to GL 1.3's
  letter with no format, as exception X3 of
  `docs/history/plans/gl13-plan.md` had it: `GL_NUM_COMPRESSED_TEXTURE_FORMATS`
  0, the six generic formats replaced by their base formats,
  `glCompressedTex*Image*` `GL_INVALID_ENUM` after the target, level,
  size, border and `imageSize` checks, `glGetCompressedTexImage` and
  `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` `GL_INVALID_OPERATION`. The
  generic `GL_COMPRESSED_ALPHA`, `_LUMINANCE`, `_LUMINANCE_ALPHA` and
  `_INTENSITY` stay uncompressed (no S3TC format has their base
  formats).
- A cube map's `GL_REPEAT` and `GL_CLAMP` sample at the face's edge
  (as `GL_CLAMP_TO_EDGE`, while GL 1.3 3.8.6 runs a face's s and t through
  3.8.7's wraps), and its `GL_CLAMP` does not follow `GlClampSpec`.
  `GL_CLAMP_TO_BORDER` is GL's on each face.
- **A border under `GL_CLAMP_TO_BORDER`** (exception X5): the constant
  `GL_TEXTURE_BORDER_COLOR` is sampled, not border texels (they are
  dropped, E4).
- **Multisampling** (section 6): on a drawable of a plain format
  `GL_SAMPLE_BUFFERS` and `GL_SAMPLES` are 0 and, as GL 1.3 says then,
  `GL_MULTISAMPLE`, the three sample enables and `glSampleCoverage` (the
  value clamped to [0, 1], the invert kept) are kept, answered and
  pushed and have no effect. The tab's forced FSAA stays invisible to GL
  there (`glDisable(GL_MULTISAMPLE)` does not turn it off, P4 of
  `docs/history/plans/msaa-plan.md`). On a format with samples:
  - fewer samples than the format names when the buffers do not fit,
    logged (P1)
  - `WGL_NUMBER_PIXEL_FORMATS_ARB` counts the ICD's formats only (P2)
  - the coverage mask takes the same samples at every pixel, no dither
    (P3)
  - points drawn by samples are squares, not 3.3.2's circle, whatever
    `GL_POINT_SMOOTH` says (the card draws no circle, nor does llvmpipe)
  - under a fractional `glPixelZoom` each pixel takes the group at its
    centre for all its samples (3.6.6 decides per sample)
  - depth and stencil pixel rectangles are written by the CPU into every
    sample, without the coverage mask
- Paletted textures (section 5): every colour index format keeps 8 bits
  an index (`GL_TEXTURE_INDEX_SIZE_EXT` 8, the extension lets the GL
  choose), so `GL_COLOR_INDEX1_EXT` to `GL_COLOR_INDEX4_EXT` keep more
  than their size and an index beyond the table reads entry index &
  (width - 1). A table is at most 256 entries (a wider one is
  `GL_INVALID_VALUE`, its proxy width 0). `GL_GENERATE_MIPMAP` makes no
  levels below an index image (an average of indices is no index) and
  logs it once a context. Levels of one texture with index formats of
  other sizes make it incomplete.
- The cube-map proxy (`GL_PROXY_TEXTURE_CUBE_MAP`) records a square level
  up to `GL_CUBE_MAX` and zeroes any other without an error (GL 1.3
  3.8.1, as Mesa). The internal formats 1 to 4 in
  `glCopyTexImage` are `GL_INVALID_VALUE` (Mesa: `GL_INVALID_ENUM`).
  `glGetTexLevelParameter`'s internal format of a level not defined is 1
  (Mesa: `GL_RGBA`).
- The LOD bias and the LOD clamps are the TSC's: a bias beyond 15 either
  way is 15, `GL_TEXTURE_MIN_LOD` below 0 is 0, `GL_TEXTURE_MAX_LOD` above
  15 is 15 (4.8 fixed point). One texture on two units with different
  biases takes two TSC entries.
- Anisotropy on a point minification (`GL_NEAREST`,
  `GL_NEAREST_MIPMAP_*`) is left at 1, also under the tab's forced level
  (the extension's "should" allows it, the HAL's rule).
- `GL_NV_fog_distance`'s default is `GL_EYE_PLANE_ABSOLUTE_NV` (GL 1.1's
  \|z_eye\|, Mesa's). `GL_EYE_RADIAL_NV` is computed per vertex and
  interpolated, which the extension allows, and has no effect under GL
  1.4's fog coordinate. `GL_FOG_INDEX` is kept for `glGet` and used by
  nothing.
- The combine extensions: the ARB extension's operand set is taken under
  both names (the EXT one's limits are not enforced), `GL_TEXTUREn_ARB`
  as a source only while combine4 is reported, and a source unit that is
  off reads (0, 0, 0, 1).
- `wglSwapIntervalEXT` sets no last error for a negative interval, and
  there is no `wglGetExtensionsStringEXT`/`ARB`: the name stands in
  `GL_EXTENSIONS`, where Quake 2 and Quake III look. The interval's
  default is 1, so under the tab's setting "application" a program that
  never asks is held to the refresh rate.
- One GL thread at a time (section 7). `DrvShareLists` shares texture
  names and display lists together, and a second context with lists of its
  own is refused before its textures are joined.
- Evaluators (section 5): a NULL control-point array is
  `GL_INVALID_VALUE` (as Mesa, while GL 1.1 does not say), and `glMap` while
  texture unit 1 is active is `GL_INVALID_OPERATION` (GL 1.2.1 F.2.13,
  as Mesa). The evaluated texture coordinates are unit 0's.
- Display lists (section 7): an unknown `pname` in a compiled v form
  (`glLightfv`, `glMaterialfv`, `glTexParameterfv`, ...) is not refused
  at compile time. The command raises its error when the list runs, as
  in Mesa. Arguments that cannot be saved compile to an error node that
  raises the command's error at the run. An array draw replayed inside
  `glBegin`/`glEnd` raises `GL_INVALID_OPERATION` and its nodes are
  skipped. A compiled `glBegin` without its `glEnd` is not noticed at
  `glEndList`. After a compiled array draw has run, the current values
  are its last element's. Lists replay through the `gli_` functions,
  not pre-assembled vertices: correct, not fast.
- A drawable of a destroyed window stays until the next context is made
  or deleted, or the last context goes: the ICD is not told of a
  window's end and looks with `IsWindow` then. A resize shows one frame
  at the old size.
- Line widths go in eighths and point sizes in sixteenths (the card's
  steps, the reported granularities). Smooth points cover about 10 %
  less than GL's disc. Under forced FSAA point and line smoothing are
  off.
- `glDrawRangeElements` trusts its range: an index outside it reads
  zeros (GL: undefined).
- Under forced FSAA the depth buffer is Z32_S8_X24 under every pixel
  format (8 bytes a sample at 4x and 8x also without stencil). The swap
  resolves into the drawable's single-sampled buffer and copies that,
  one pass more than a resolve straight into the window's rectangles.

These limits stay until a program needs more.

## 13. The OpenGL gates

Phase 8's gates 8.0 to 8.9, their exit criteria and their states are in
`docs/history/gates-2026-12.md`.

Optional steps beside the gates, each with its own small check: forced
FSAA from the driver tab (built, `gltest fsaa:forced`), and for Quake 2
`GL_EXT_point_parameters` (built with GL 1.4's row, `point14/atten`) and
`GL_SGIS_multitexture` (not built).
