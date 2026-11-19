# The OpenGL driver: design

nv50-legacy's OpenGL is an installable client driver (ICD), `nv50gl.dll`,
that Windows 98's own `OPENGL32.DLL` loads into a program's process. It
implements a native OpenGL 1.1 fixed-function subset with the extensions
the target games use, over the same building blocks the Direct3D HAL
uses: the pushbuffer library, the 3D-engine sequences and the shader
compiler's fixed-function generators. This document describes how it is
built and why, for whoever changes `gl/` or `gl32/`: the split between
the portable GL and the Windows shell, the channel and buffers, how GL
state becomes hardware state and generated programs, the swap, the
rules for what is reported, and the measured facts the design rests on.
The current feature set, the file table and how to build and test are
in `README.md` beside it; the shell is `gl32/README.md`; what
`OPENGL32.DLL` really does is `docs/ddi/runtime.md` section 15a; how the
games use it is `docs/compat.md`. The plan this was built from, with
its step-by-step record, is archived as
`docs/history/plans/opengl-plan.md` (its sections are cited by code).

Contents:

1. Why a native GL 1.1 driver
2. Structure
3. The channel, the buffers, kicks and fences
4. Core API additions
5. From GL state to the hardware
6. Presenting: the swap
7. Contexts, threads and entry points
8. Faults, logging and switches
9. What is reported (rule 1)
10. Testing
11. Performance
12. Deviations from GL 1.1 and known limits
13. The OpenGL gates

## 1. Why a native GL 1.1 driver

OpenGL reaches applications on Windows 98 three ways: an ICD loaded by
the system's `OPENGL32.DLL`, a replacement `opengl32.dll` in each
program's directory, or an MCD under Microsoft's software pipeline. The
ICD is the interface the system defines: one install serves every
program, the games' own detection treats its pixel formats as hardware
(a format without `PFD_GENERIC_FORMAT`), and nothing has to be copied
into game directories. A replacement DLL would have to implement GDI's
undocumented pixel-format calls; an MCD keeps transformation and lighting
in software and has no multitexture.

The GL behind the ICD is this project's own, not Mesa's nv50 driver:

1. The targets are fixed-function GL 1.1 with a handful of extensions:
   no GLSL; lighting and texture coordinate generation in the forms the
   fixed-function generators already have for Direct3D.
2. Mesa's nv50 driver needs Gallium, Mesa's GL state machine, the GLSL
   compiler, its C++ code generator (40471 lines) with a C++ runtime, a
   WGL frontend and a winsys over libdrm; Mesa for Windows 9x exists only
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
| `gl/` | the GL implementation in portable C behind `gl_drv.h` (`build/libgl.a` on Linux, linked into the tests and gl-gpu; compiled into nv50gl.dll) | GCC (host tests, card runner; 32- and 64-bit clean), MinGW (nv50gl.dll). Not Open Watcom: rule 2 names `core/` and `shader/`; gl/ follows `pushbuf/g3d.h`, which is for 32-bit flat clients | Linux tests, Windows 98 ring 3 |
| `gl/gen/` | the generated dispatch table and its committed inputs | `tools/gen/gldispatch.py` (rule 4) | build |
| `gl/tests/` | host tests and the scenes shared by the card runner and the guest test | GCC | Linux |
| `gl32/` | nv50gl.dll: the `Drv*` exports, pixel formats, drawables, the swap, `gl_os` over the VxD | MinGW i686, `-march=pentium4 -msse2`, no C runtime (`hal32/crt.c` compiled in as it is) | Windows 98, the game's process |
| `tools/linux/gl-gpu`, `gl-ref` | gl/ on the card over VFIO; the scenes on the host's Mesa | GCC | Linux |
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
| `pushbuf/g3d_tex.c` | the miptree and cube layouts, the formats' hardware side, the TIC entry, the TSC entry from a `g3d_sampler` (moved out of the HAL's `texture.c` for both; the HAL's output is identical word for word, `hal32/tests/test_texmap`, 2026-11-15) |
| `shader/` | every GL draw runs a generated fixed-function program pair; GL state becomes `struct ff_d3d_state` in one file, `gl/ffmap.c` |
| `core/settings.c` | `nv50_flip_rule`, `nv50_flip_lead`: the swap's vsync, frame limit and frames ahead |
| `core/msaa.h`, `core/msaa.c` | the forced FSAA's kinds, sizes, sample positions and resolve |
| `hal32/d3d/idx.h` | the index range scan (SSE2) |
| `hal32/crt.c` | the few C library functions the shader compiler and GCC need |

Not shared: the HAL's `draw.c`, `dp2.c`, `tnl.c`, `shadow.c`, `hw.c`,
`surface.c`, `flip.c`, written against DirectDraw surfaces, the DP2
token stream and the shared-arena rules; gl/'s equivalents are smaller
(no linear twin of every surface, no Lock, no handle tables across
processes). `gl/draw.c` and `gl/tex.c` follow the HAL's structure
(program cache by key hash, differential constant upload, TIC/TSC
caches).

**The HAL lock and the HAL's fault frame are not used.** The lock
protects the shared arena and the one DirectDraw channel; the ICD has
neither, its channel, buffers and state belong to one process. A fault
inside nv50gl.dll happens on the game's own thread without a
cross-process lock held (the ICD is never entered with the Win16 lock,
section 7): the game gets Windows' fault dialog and dies, and the VxD
reclaims its channel and buffers (section 4).

## 3. The channel, the buffers, kicks and fences

- **One channel per process** that uses GL, created at the first context
  (`gl_drv_open`): `CHAN_CREATE` as `NV50_CLIENT_GL` with a 1 MiB
  pushbuffer and 2048 IB entries, handed to the process with
  `CHAN_OWN`. Its own PGRAPH context; all GL contexts of the process
  draw on it, and a context switch marks all state dirty
  (`gl_scr.owner`). The GL is closed with the last context; a program
  that deletes its only context and makes a new one gets a new channel.
- **Fixed buffers** as `pushbuf/g3d.h` wants them (code, TLS, stack,
  TIC/TSC, the four constant buffers bound once by `g3d_init`), sized as
  the HAL sizes them.
- **The vertex ring**: 16 MiB in four segments, each guarded by the
  fence of its last use; taking a segment that the batch not yet kicked
  uses kicks first (the HAL's scheme). It is also the staging area of
  texture uploads (bands of up to 1 MiB).
- **The read-back staging buffer**: 2 MiB of VRAM, read through BAR1 by
  `glReadPixels` in bands.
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
  letterbox bars; scene `basic/fresh`, 5 and 688 wrong pixels on the
  card without the clear, none with it, 2026-11-16). There is no front
  buffer of the ICD's own.
- **Ownership**: every buffer object is handed to the process with
  `BO_OWN`; the channel is the process's by `CHAN_OWN`. A program that
  dies inside a frame leaves nothing behind (`gltest crash`: two
  children killed inside a frame, the channel and 9 buffer objects back
  within 53 ms, in the reference VM, 2026-11-15).
- **Fences**: `pb_ref` (the channel's reference counter) at every kick;
  a wait polls the control page, and after 2 s a `FENCE_WAIT` that
  cannot succeed makes the core write its PGRAPH/PFIFO hang dump; the
  wait fails and gl/ marks the channel lost: every later entry returns
  at once and the swap fails (rule 7). The same for a pushbuffer that
  gets no room.
- **Kicks**: at the swap, `glFlush`, `glFinish`, `glReadPixels`, when the
  pushbuffer or a ring segment fills, and after the draw that brings the
  commands not yet handed over to `GL_KICK_WORDS` (4096;
  `gl_draw_done`), so the GPU draws while the program makes the rest of
  its frame. Without the last, a program that calls `glFinish` every
  frame left the GPU idle while it built the frame (Unreal Tournament
  2003's fly-by: 134 fps before, 197-199 after; section 11).
- **Statistics**: a context's end logs what it drew and the process's
  kicks, ring segments, bytes copied, command words and fence waits by
  who asked ("context drew: ...", "the process so far: ...";
  `gl/tests/test_gl_stat.c`).

## 4. Core API additions

The ICD needs four additions to `core/include/nv50core/api.h`, all
appended calls or values (no layout change, so `NV50CORE_API_VERSION`
stays 9 and an older VxD answers `ERROR_NOT_SUPPORTED`; without them the
ICD offers no pixel format and the system's software renderer serves):

| Addition | What | Why |
| --- | --- | --- |
| `NV50_CLIENT_GL` = 5 | client type for the log and the hang dump | which channel hung |
| `CHAN_OWN` (0x0022) | hand a channel to the calling process; at `Destroy_Process` the core destroys it once the GPU is idle on it, before the process's buffer objects are reaped; one that never drains keeps its slot, logged with the hang state | a crashed game must not leak one of 31 channels and the buffers it pins |
| `SCREEN_GET` (0x004D) | a generation number, the desktop's geometry, format and `fb_offset`, whether the display is Windows' (foreground) and whether a native mode is up | the swap must know where and whether to copy without trusting a value read earlier |
| `SCREEN_SET` (0x004E), from nv50.drv | background first thing in `SwitchToBgnd`, in `PhysicalDisable` and before every mode set; foreground with the mode after every set that succeeded, on both display paths; the core clears foreground at every native `MODE_SET`/`MODE_RELEASE`; every report bumps the generation | on the VBE path the VxD does not otherwise learn of a full-screen DOS box |

`core/tests` cover channel ownership (create, own, release, slot free,
buffers reaped); `tools/gen/abi_layout.py` covers the structures.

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
| MODELVIEW, PROJECTION and per-unit TEXTURE stacks (depth 32, 2, 2: GL 1.1's minimums) | CPU matrices (`matrix.c`), column-major as GL gives them; they go into the vertex constants as world-view = modelview and projection = GL's projection (row j of a GL matrix is the generators' column j) |
| Window coordinates | the buffers are stored top-down like the screen and GL's origin is the lower left: the viewport transform flips y and the scissor's rows flip with it (Mesa's state tracker for a window-system framebuffer). Clip z stays in [-w, w]: the hardware clips there with `DEPTH_CLIP_NEGATIVE_Z` 0, as Mesa does for GL. The front-face sense is not flipped: the hardware decides facing on the stored picture, so `GL_CCW` is `FRONT_FACE_CCW` (card B, `gl-gpu`, 2026-11-15; `docs/hw/3d.md` "OpenGL's conventions") |
| `glBegin`/`glEnd` (`imm.c`) | the vertices are assembled into a fixed layout (position 4 floats, colour 4 bytes, two 2-float texture coordinates: 36 bytes), or a 64-byte one when the program reads more (the normal for lighting or a generation that reads it, a unit's r and q for a generation, its texture matrix or a cube map, a q other than 1; decided at `glBegin`, and a q other than 1 widens a primitive at its vertex), copied into the vertex ring and drawn at `glEnd`. GL's primitive types go to the hardware unchanged (`VERTEX_BEGIN_GL`), the provoking vertex last; the hardware takes a polygon's first vertex itself, by GL's table 2.2 for all ten types. The other `glVertex`/`glColor`/`glTexCoord`/`glNormal`/`glRect` forms are generated conversions. `glVertex4` with w != 1 is sent as (x/w, y/w, z/w, 1): the generators take the input w as 1, Direct3D's rule |
| Vertex arrays (`arrays.c`) | a draw copies the element range its indices span into the ring and binds one hardware array per input of the vertex program at the range's first element: arrays the hardware fetches as they are (2 or 3 floats of position, 2 to 4 of texture coordinates, 3 of a normal, RGBA bytes; 4-byte aligned, stride below 4 KiB) byte for byte at the client's stride, interleaved ones in one copy, the rest converted on the CPU (positions divided by w, colours to bytes and normals to floats by table 2.6, coordinates to four floats); an array that is off is a constant attribute (`VTX_ATTR`). Indices go inline less the range's first (`VB_ELEMENT_U32`, pairs in `VB_ELEMENT_U16`), as the HAL sends them; `glDrawRangeElements` trusts its range. A draw whose copies would exceed 3 MiB is drawn in the immediate layout in pieces |
| `glLockArraysEXT`/`glUnlockArraysEXT` | the arrays enabled at the lock are copied once for the locked range and reused while their pointer, size, type, stride and ring segment hold, and until a `gl*Pointer` call or `glEnable/DisableClientState` names the array again, even with the same address (the Quake III engine's fog pass rewrites and re-specifies its colours under the lock; scene `cva/respecify`). Arrays enabled after the lock are not locked: the extension allows no more |
| Texture environment (`GL_MODULATE`, `GL_REPLACE`, `GL_DECAL`, `GL_BLEND`, `GL_ADD`) by the bound texture's base format | `gl_tex_env_stage` writes Direct3D stage operations following GL 1.1's table 3.11: MODULATE = `MODULATE(TEXTURE, CURRENT)`; REPLACE = `SELECTARG1(TEXTURE)` (alpha `SELECTARG2(CURRENT)` on an RGB texture); DECAL = `BLENDTEXTUREALPHA`, current alpha; BLEND = `LERP(TEXTURE, CONSTANT, CURRENT)` with `GL_TEXTURE_ENV_COLOR` as the stage constant; ADD = `ADD` (alpha `MODULATE`). No key field is new |
| Two texture units (`GL_ARB_multitexture`) | unit u is the generators' stage u (TEXCOORDu, sampler u, its own TIC and TSC binding); each unit has its binding, environment, enables, texture matrix stack and current coordinates. A unit that is off before one that is on passes the colour on; the stages end after the last unit that is on. Unit numbers 0 and 1 are taken as `glMultiTexCoordARB` targets as Mesa does (Quake III's `r_primitives 3` passes them; GL says `GL_INVALID_ENUM`) |
| The combine environment (`GL_EXT/ARB_texture_env_combine`, `GL_NV_texture_env_combine4`) | `gl_tex_combine_stage`: sources TEXTURE, CONSTANT (the unit's environment colour), PRIMARY_COLOR, PREVIOUS are the stage arguments TEXTURE, CONSTANT, DIFFUSE, CURRENT; operands are the COMPLEMENT and ALPHAREPLICATE modifiers; REPLACE, MODULATE, ADD, ADD_SIGNED, SUBTRACT, INTERPOLATE are SELECTARG1, MODULATE, ADD, ADDSIGNED, SUBTRACT, LERP (GL's Arg2 as arg0); scales 2 and 4 of MODULATE and 2 of ADD_SIGNED are the 2X/4X operations. Where Direct3D has no form the pixel key has OpenGL's fields, 0 for Direct3D: `cshift`/`ashift` (the result times 2 or 4 before the saturation), `carg3`/`aarg3` with `FF_TOP_GL_ADD4` and `FF_TOP_GL_ADD4SIGNED` (combine4's sums of two products), the selectors `FF_TA_GL_ZERO` and `FF_TA_GL_TEX0 + n`, taken only from a stage marked `ff_tss.gl`. The ARB extension's operand set is accepted under both names |
| Fog (`glFog`, GL 1.1 3.10; `GL_NV_fog_distance`) | the generators' table fog in GL's mode, the factor per pixel after the texture stages, on GL's eye-space distance whatever the projection: the vertex program passes the signed eye z and the pixel program takes \|z\| per fragment (`ffps_key.fog_abs`, `GL_EYE_PLANE_ABSOLUTE_NV`, the default), so a primitive that crosses the eye plane is fogged by each fragment's own distance (Mesa's issue 15407); `GL_EYE_PLANE` passes the signed z, `GL_EYE_RADIAL_NV` \|eye xyz\| per vertex, interpolated (`ffvs_key.fog_eye`). The colour, end, 1/(end - start) and density are pixel constants; start == end fogs everything. Fog is per pixel whatever `GL_FOG_HINT` says |
| `glClipPlane` | the plane goes through the inverse of the modelview at the call (2.11) and is kept in eye coordinates, which are the generators' view space; the vertex program writes a clip distance per enabled plane (6 reported) |
| Lighting (`light.c`; GL 1.1 2.13) | GL's lights by type (w 0 directional, a cutoff of 180 a point light, else a spot light) in the generators' slot order, the material, the light model's ambient and the normal matrix (the inverse of the modelview's upper-left 3x3) as vertex constants, `GL_COLOR_MATERIAL` as material sources; `ffvs_key.gl_light` gives GL's rules: the infinite viewer at +z, the spot rho^exponent inside the cutoff, no range, max(N.L, 0) not clamped at 1, max(N.H, 0)^shininess where N.L > 0, and GL 1.1's single colour (the specular term in the primary colour before the clamp, no specular add). A light's position goes through the modelview at the `glLight` call and its spot direction through the upper-left 3x3; a directional light with a cutoff has one spot factor, folded into its colours. Light and material colours are kept as given. `GL_EXT_rescale_normal` multiplies the factor 1/sqrt(m31^2 + m32^2 + m33^2) of the inverse modelview into the normal matrix's constants; the programs are the ones without it |
| Texture coordinate generation, the texture matrix, projection (`texgen.c`; 2.10.4, 2.10.2) | per component (`ffvs_key.tc_glgen`): OBJECT_LINEAR, EYE_LINEAR (the plane kept as p M^-1 at the `glTexGen` call, as GL defines it), SPHERE_MAP with GL's eye down -z, REFLECTION_MAP and NORMAL_MAP; the planes as vertex constants (`FFVS_C_TEXGEN`); then the unit's texture matrix on all four coordinates (Direct3D's COUNT4) where it is not the identity, and the division by q per fragment (PROJECTED) where q may not be 1 (a generated q, a matrix whose last row is not (0, 0, 0, 1), a q in the draw's coordinates) |
| Cube maps (`GL_ARB_texture_cube_map`) | a cube binding beside the 2D one per unit (a default cube map per context) and an enable that wins over `GL_TEXTURE_2D`; six faces' chains in `g3d_tex`'s cube layout (each face one face stride on), a TIC entry of target CUBE and a sampler clamping every axis (`G3D_SAMPLER_CUBE`: the card filters within a face and pulls in the opposite edge under WRAP). An incomplete cube map (completeness per face, with the base and maximum level) leaves the unit off. `GL_TEXTURE_WRAP_R` (GL 1.2) is kept and answered while the extension is reported |
| Alpha test, blending, depth test and mask, depth range, stencil, colour mask, culling, polygon mode, polygon offset, scissor, line width, point size (`hwstate.c`) | 3D-class state, each sequence checked against Mesa's `nv50_state.c` and `nv50_state_validate.c` (rule 5); comparison functions, blend factors and stencil operations pass GL's own numbers (the 3D class takes them, `nouveau_gldefs.h`) |
| `glShadeModel(GL_FLAT)` | a bit of the pixel key (`ffps_key.flat`): the colours are flat inputs of the pixel program, from the provoking vertex by `PROVOKING_VERTEX_LAST`. The hardware's `SHADE_MODEL` FLAT alone holds the colour at the provoking vertex's c / w, wrong under perspective (`docs/hw/3d.md`; scene `basic/flat-clip`, 2026-11-17) |
| `GL_DITHER` (on by default) | at 16 bpp the generators' ordered dither, as Direct3D's `DITHERENABLE`; nothing at 32 bpp |
| `glDrawBuffer(GL_FRONT)` (and `FRONT_LEFT`, `LEFT`, `FRONT_AND_BACK`) | drawing goes to the back buffer and `glFlush`/`glFinish` present it through `gl_os.front` when something was sent since the last time; `GL_BACK_LEFT`/`GL_BACK_RIGHT` are the back buffer (no stereo formats) |
| `glReadPixels` | colour: kick, a 2D-engine copy of the rectangle into the staging buffer, wait, the CPU converts and flips (pack alignment). Depth and stencil: rows of the Z32_S8_X24 buffer copied out by M2MF after `GRAPH_SERIALIZE` (the 2D engine has no format for it; on the card the depth float is in bytes 0-3 and the stencil in byte 4), depths clamped and converted by table 4.7, stencil indices masked |
| `glCallList`, `glCallLists` | every list is one that is not defined (no list ever is: `glNewList` is a stub); nothing is called, no error, logged once a context. `glIsList` answers FALSE |
| `glHint` | the five GL 1.1 targets are kept and none is followed (fog per pixel, perspective-correct interpolation); a mode not followed is logged once a target |

**Textures** (`tex.c`; GL 1.1 3.8):

- Objects by the application's names in a hash table per namespace (the
  first games never call `glGenTextures`; it reserves names, an object
  exists from its first bind); a default texture per context, also when
  contexts share their names; `DrvShareLists` joins namespaces
  (`gl_drv_share`). An object lives while its name or a unit holds it.
- `glTexImage2D` of level 0 allocates the whole chain in `g3d_tex`'s
  layout (kind 0x70); later levels go into it at their offsets. A level
  that does not follow level 0's chain is recorded but not stored, and
  level 0 re-specified at another size drops the other levels.
- Texels are stored by the base internal format, whatever resolution was
  asked (GL allows it): RGBA and RGB in four bytes (`G3D_TF_RGBA8`,
  `G3D_TF_RGBX8`), luminance, alpha and intensity in one byte and
  luminance-alpha in two through TIC swizzles (Mesa's rows: L8
  `R R R 1`, A8 `0 0 0 R`, I8 `R R R R`, L8A8 `R R R G`). Every GL 1.1
  colour format and type, and `GL_BGR_EXT`/`GL_BGRA_EXT`, is converted by
  the CPU with the unpack alignment.
- Uploads: the converted rows go into the vertex ring, and the 2D engine
  copies them raw into the level (R8_UNORM, B5G6R5 and BGRA8 copies of
  the stored bytes) after `GRAPH_SERIALIZE`, in order with the draws: a
  draw queued before a `glTexSubImage2D` samples the old texels. The next
  textured draw flushes the TIC/TSC and texture caches.
- TIC entries are a cache over the table's 2048, handed out by a clock
  hand to entries no queued batch reads (each carries the fence of the
  last batch that bound it); TSC entries are a cache of their eight
  words, reset after an idle wait when full; a chain is freed once the
  fence of its last batch has passed.
- Completeness by 3.8.9 (the same base and storage on every level); an
  incomplete texture leaves its unit off.
- `GL_CLAMP` is the hardware's clamp-to-edge: the games use it for sky
  boxes and 2D pictures and expect no border colour bleeding in, the
  behaviour of the drivers they were written on. GL 1.1's letter (the
  border colour blended in at the edge, `G3D_WRAP_CLAMP_GL`) under the
  switch `GlClampSpec` = 1 (`gl_os.options` bit `GL_OPT_CLAMP_SPEC`,
  `gl/gl_os.h`). The hardware's address modes are in `docs/hw/3d.md`.
- `GL_TEXTURE_MAX_ANISOTROPY_EXT` goes into the TSC's anisotropy (16 at
  most) on a linear minification only; the driver tab's forced level
  comes through `gl_os.aniso`, asked once a batch, and raises a linear
  minification to it as the HAL's `texmap_sampler` does. On the card the
  level sampled under anisotropy is the extension's (a 16:1 footprint at
  1, 2, 4, 16 samples level 4, 3, 2, 0; `docs/hw/3d.md` "Level of detail", 2026-11-16).
- `GL_EXT_texture_lod_bias` is the unit's bias in the TSC entry of
  whatever texture it samples (13 bits, 8 of them the fraction: -16 to
  15 255/256); `GL_SGIS_texture_lod`'s base and maximum level are the
  TIC entry's first and last level, its LOD clamps the TSC's.

**The program cache, constants, bindings** (`draw.c`): fixed-function
keys hashed, looked up linearly by hash in a table of 128 programs
(`GL_MAX_PROGS`), compiled by the shader compiler, each program at a fresh
offset of its code segment, the whole cache reset after an idle wait
when a segment is full; constants uploaded as differences against a
shadow (`g3d_cb_update`); the units' TIC/TSC entries bound before the
programs, whose keys follow what the units sample; `VERTEX_ARRAY_FLUSH`
after every copy (the vertex fetch keeps data across draws,
`docs/hw/3d.md` "Vertex fetch"). A copy into the ring needs no read-back: the kick's
barrier (`PB_WMB`, a locked instruction, then a read through BAR1 before
`IB_PUT`) makes the writes land, as for the HAL's vertex copies (section
11).

## 6. Presenting: the swap

`DrvSwapBuffers` is always a copy: the back buffer is the ICD's own;
the 2D engine copies it into GDI's screen inside the window's visible
region, on the GL channel after the frame's 3D work, so no fence between
channels is needed. Windowed and full screen are one path. Per swap
(`gl32/icd.c`):

1. **The rule**: `nv50_flip_rule` (`core/settings.c`, linked into
   nv50gl.dll) with the driver tab's vsync and frame limit (read with
   `SETTINGS_GET` at the first context and at most every 250 ms) and the
   drawable's interval from `WGL_EXT_swap_control` (1 by default, the
   extension's; kept by the shell across a drawable made anew). With a
   wait, the frame's GPU work is waited for first (`gl_drv_finish`), then
   the display's blank after the refreshes asked for, and the copy is
   queued in it; a frame limit that is no whole number of refreshes holds
   the swap by time. Without a wait the copy goes at once.
2. **The blank** is the raster outside the desktop's picture, not the
   flip's take line: natively the lines outside the scaled picture (35 of
   1235 lines with 1024x768 scaled to 1600x1200, 0.47 ms), on the VBE
   path `[take_line, total)`. It is found by polling `SCANOUT_STATUS`;
   blanks are counted by time from the last one's start and taken again
   from the line counter at every copy; the poll yields (`Sleep(0)`) only
   while half a frame is left. A 1024x768 copy is short against the
   blank (0.37 ms on card B, `docs/hw/3d.md`).
3. **The visible region**: `GetRandomRgn(hdc, rgn, SYSRGN)` and
   `GetRegionData`, which Windows 98 answers in the DC's coordinates
   (`docs/ddi/runtime.md` 15a), moved by `GetDCOrgEx` to the drawable's;
   a covered, partly off-screen, minimised or hidden window gets exactly
   its visible pixels. An empty region copies nothing. Where
   `GetRandomRgn` gives no region (not seen on Windows 98; logged once),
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
   client area's size after every swap; nothing tells the ICD of a
   resize earlier, so one frame is drawn at the old size.

Measured in the reference VM at 59.95 Hz (`gltest swap:interval`, 32 and 16 bpp,
2026-11-16): interval 1 59.95 frames a second, 2 29.97, 3 19.98, 0 above
30000; the tab's vsync on with interval 0 59.95, off with interval 1
above 30000; a 30 fps limit 29.97, 45 fps 44.98, 200 fps 199.3.

**Why a copy and not a flip.** Flips need the back buffer inside the
scanout window, which the HAL's flip chains own, and a way back to GDI's
surface when the game loses the screen; windowed GL needs the copy
anyway. A 3 MiB copy a frame is far below what limits these games.

**Beside GDI, DirectDraw and DOS boxes.** The ICD writes only inside its
window's visible region; GDI writes outside it, and the two channels
need no order between them (a GL copy in flight under a CPU read of the
same pixels is a stale read of a game window). On the VBE path the
mouse cursor is drawn into the framebuffer and a swap over it erases it
until it moves. DirectDraw and Direct3D run on their own channel and
PGRAPH context; a full-screen DirectDraw flip chain shows another
buffer, and a GL swap then writes into GDI's surface, invisible until
DirectDraw flips back. Both allocate from the core's one VRAM heap; the
HAL's budgets count only the HAL's own buffers, not the ICD's. A full-screen DOS box drops the frames from the
moment nv50.drv reports background (`SwitchToBgnd`); the report comes
after the VBIOS took the display (0.41 s natively, 0.26 s on the VBE
path, in the reference VM), and a program does not get to swap in that time on
either path (`docs/ddi/runtime.md` 15a). This keeps rule 6 on the VBE
path, where the desktop sits at VRAM offset 0. The 3D work into the
ICD's own buffers goes on. `tools/vm/gl-dosbox.sh` ran gldemo through
two and three round trips of a full-screen DOS box (50000 to 60000
frames dropped each, the copies back each time; in the reference VM, 2026-11-16).

**Mode changes and gamma.** `ChangeDisplaySettings` is nv50.drv's
ordinary mode set; the swap takes the screen's geometry at every copy,
and a depth change under a drawable drops its frames until the depth is
back (`gltest swap:mode`). `SetDeviceGammaRamp` from a GL window reaches
`GAMMA_SET` on the native path (`gltest swap:gamma`);
`WGL_3DFX_gamma_control` is not offered, and the Quake III-engine games
then use GDI's ramp.

**Forced FSAA** (the driver tab's `fsaa`, `gl/fb.c`): `gl_os.fsaa` is
asked when a drawable's buffers are made (created or resized; the shell
reads the settings afresh), so a changed level applies to the next
window or size. At 2, 4 or 8 the drawable gets a colour buffer and a
Z32_S8_X24 buffer of that many samples a pixel in `core/msaa.h`'s layout
and kinds (0x70/0x78/0x79 and 0x61/0x62/0x63; 4x and 8x compressed, as
the HAL's forced buffers), drawn with `MULTISAMPLE_MODE`, multisample
rasterization, the sample mask every sample, and points by the D3D
raster rule (GL 1.3's multisample square; the OGL rule covers an uneven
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

## 7. Contexts, threads and entry points

- `OPENGL32.DLL` calls `DrvCreateLayerContext(dc, 0)` for
  `wglCreateContext` whenever the export exists; `DrvSetContext` binds
  the context to the drawable of the DC's window and returns the
  336-entry table; `DrvReleaseContext` kicks and unbinds;
  `DrvShareLists(a, b)` gives b a's texture names unless b has names of
  its own; `DrvCopyContext` and the layer-plane exports answer failure
  (no overlay planes). Every export arrives on the calling application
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
  against ReactOS's `glfuncs.h` by `make gen-check`), `gl_impl.in` (which
  entries gl/ implements; the other forms are derived conversions) and
  `glext.in` (the extension entries, checked against Mesa's `glext.h`;
  the 32 `glMultiTexCoord*ARB` forms derive from `glMultiTexCoord4fARB`,
  `glDrawRangeElementsEXT` from `glDrawRangeElements`).
  `gl_drv_get_proc` hands out an extension's entries only while `caps.c`
  reports the extension; `DrvGetProcAddress` reaches it for GL 1.1 names
  too.
- **Every one of the 336 entries exists.** An entry outside the
  implemented set is a generated stub: it sets `GL_INVALID_OPERATION`
  and logs `gl: glXxx not implemented` once a process, so a program that
  needs more says so in the log. `glEnable` of a capability that is not
  drawn is recorded and logged once. GL 1.1's core cannot be hidden behind
  a cap, so the version string stays "1.1.0" (section 9).
- **Errors**: each generated entry leaves its number in `gl_entry_cur`,
  and `gl_error` logs the first GL error of each entry and process with
  the entry's name and, for an enumerated argument, its value. Errors
  follow the specification: an enum outside the accepted set is
  `GL_INVALID_ENUM`, a negative size `GL_INVALID_VALUE`, any of these
  between `glBegin` and `glEnd` `GL_INVALID_OPERATION`, with no other
  effect. A texture chain that finds no VRAM, also after a second try
  once the GPU is idle and freed chains are reaped, and a draw that gets
  no ring space are logged and answer `GL_OUT_OF_MEMORY`; nothing
  blocks. Each new pixel program's stages are logged, which shows a
  game's texture environments.
- **Strings**: `GL_VENDOR` "nv50-legacy", `GL_RENDERER` "nv50-legacy
  GeForce GTS 250 (NV92)", `GL_VERSION` "1.1.0" followed by the release
  (`nv50core/version.h`). None of the target games' renderer-name checks
  matches it, which is their generic path. The extension string stays
  below 512 bytes: the Quake III-engine games copy it into 1024-byte
  buffers.

## 8. Faults, logging and switches

- Log lines start `gl: ` and go where the other parts write theirs
  (`LOG_WRITE`'s targets: port 0xE9 in a VM, the VxD's ring on a PC).
- Every export logs its arguments, its answer, the thread and the Win16
  lock's count (`_ConfirmWin16Lock`): its first four calls, then at powers of
  two; all with `GlLog` = 1. The swap logs every change of the rule
  and of the screen's generation and, when a window or the GL goes, its
  counts (swaps, copies, dropped frames, blanks missed).
- Each export runs inside a small frame at `fs:[0]` whose handler logs
  `gl: FAULT in DrvX: code, address, nv50gl+offset, registers` and passes
  the fault on to the application: nothing is answered or unwound (it is
  not the HAL's answer-and-resume frame). The link map
  (`build/win98/gl32/nv50gl.map`) names the function. The `gl*` entries
  have no frame: one costs about 4 ns an entry, and `glVertex3f` runs
  hundreds of thousands of times a frame in Quake 2.
- Registry switches under `HKLM\Software\nvlegacy\nv50`, read when the
  DLL loads: `GlOff` (offer no pixel formats: the system's software
  renderer takes over; the A/B for "is it our driver"), `GlLog` (every
  export call logged), `GlClampSpec` (`GL_CLAMP` by GL 1.1's letter,
  `gl_os.options`).
- `GL_OPT_EXT_TEST` (`gl_os.options`, not a registry switch): the rows of
  `caps.c` that are implemented but not reported yet work as if
  reported, except in `GL_EXTENSIONS`; gl-gpu and the host tests set it
  (section 9).

## 9. What is reported (rule 1)

nv50gl.dll reports an extension (in `GL_EXTENSIONS` or through
`DrvGetProcAddress`), a pixel format and a limit (`GL_MAX_*`, the point
size and line width ranges, subpixel bits) only when a named scene
passes on the card (`gl-gpu`, `make hw-test`) and in the guest
(`gltest`). The tables live in one file, `gl/caps.c`, as the Direct3D
caps live in `hal32/d3d/init.c`; each row names its scene
(`group/name` of `gl/tests/scenes.c`). GL 1.1's core is not a cap: what
is not implemented is a stub that logs (section 7), and the version
stays "1.1.0".

**How a row lands.** A row whose code is in waits in `caps.c`'s
`pending[]`/`pending_limits[]`; under `GL_OPT_EXT_TEST` (gl-gpu and the
host tests) it works as if reported but is not in `GL_EXTENSIONS`. Since
`wglGetProcAddress` gives only reported entries in the guest, the row's
`gltest` case runs on a build that carries the row; once the card and
the guest pass, the row moves into `exts[]` or `limits[]` in a commit of
`caps.c` alone. The rows reported today and their scenes are listed in
`README.md`. An extension's enums and parameters are accepted only while
its row is reported (`gl_caps_has_ext`, also under `GL_OPT_EXT_TEST`);
before that they are the errors plain GL 1.1 gives (`GL_CLAMP_TO_EDGE`
is `GL_INVALID_ENUM` without `GL_EXT_texture_edge_clamp`).

**Pixel formats.** Offered only on 16- and 32-bpp desktops (at 8 bpp,
with `GlOff`, without the VxD or a VxD without `SCREEN_GET` the ICD
offers none and `OPENGL32.DLL` serves the DC with its 24 generic
formats). All are `PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL |
PFD_DOUBLEBUFFER`, RGBA, no generic flag, the desktop's colour bits; the
buffers underneath are the same (Z32_FLOAT with stencil), the descriptors
differ so that GDI's `ChoosePixelFormat` and Quake III's own scoring find
an exact match:

| # | Alpha | Depth | Stencil | Test |
| --- | --- | --- | --- | --- |
| 1 | 8 at 32 bpp, 0 at 16 | 24 | 8 | `gltest pf`: depth test, stencil counting, destination alpha blending |
| 2 | as 1 | 24 | 0 | `gltest pf` |
| 3 | as 1 | 16 | 0 | `gltest pf` |

`OPENGL32.DLL` appends its 24 generic formats after these three
(formats 4-27). `ChoosePixelFormat` picks format 1 for (32, 24, 8),
Quake 2's (24, 32, 0), (32, 24, 0) and Unreal Tournament's (24, 32, 8),
and format 3 for (16, 16, 0): a request without stencil still gets the
stencil format, and format 2 is reached only by a program that scores
the formats itself, as Quake III does (in the reference VM, 2026-11-15).

## 10. Testing

The scenes (`gl/tests/scenes.c`, 142 in 29 groups) are written against
the GL API only: each draws a small picture, reads it back with
`glReadPixels` and compares it with a picture it computes from GL's
rules (a model rasteriser with GL's pixel centres, window coordinates
from the lower left, colours quantised as the drawable stores them).
Pixels whose centre lies within 0.05 pixel of an edge are not judged,
except in the scenes about edges (`basic/centres`, `basic/fill`). Under
forced FSAA the models cover each sample. The same file runs in four
places:

- `gl/tests/test_gl_scenes` (host, `make test`): through gl/ over the
  fake channel, checking that no scene raises a GL error;
- `tools/linux/gl-gpu` (the card, `make hw-test`): through gl/ and the
  in-process core, in three configurations (64x48 BGRA8 with depth 24
  and stencil 8, 67x53 BGRA8, 67x53 B5G6R5 with depth 16 and no
  stencil), every group again at forced 2x, 4x and 8x, the texture wrap
  scenes under `GlClampSpec`, anisotropy under a forced 16, and the copy
  out;
- `tools/linux/gl-ref` (`make gl-ref-check`): on the host's Mesa
  (llvmpipe), as a check of the scenes' own models; the differences it
  knows are listed in it (`cube/incomplete-2d`: Mesa takes the next
  enabled complete target; `fog/across` on Mesa 26: \|z\| per vertex);
- `tools/win98/gltest` (the guest): through GDI, `OPENGL32.DLL` and the
  ICD, plus the WGL cases (the pixel format list and
  `ChoosePixelFormat`'s picks, share lists, the swap's window cases,
  intervals, mode changes, gamma, dropped frames, `GlOff`, a crashed
  child).

Windows 98 receives only code that passed on the card. The host tests
(`gl/tests/test_gl_*.c`) check each part against a reference written
from the specification and independent of gl/: the environment and
combine modes through the generated pixel programs in the interpreter
against GL 1.1's table 3.11 and the extensions' text, fog, lighting and
coordinate generation against the specification's formulas, texel
storage against `g3d_tex`'s layout through the fake's block-linear model,
vertex fetch, read-back, swap bookkeeping, statistics and the generated
table's order.

## 11. Performance

Measured in the reference VM on card B at 1024x768x32 (`docs/compat.md`,
"OpenGL against Direct3D: where the time goes", 2026-11-16, a host that
was not quiet):

- The frame is the GPU's at 1024x768 with both renderers, the CPU's at
  640x480: the Unreal Tournament 2003 demo's fly-by runs at 79 % of
  Direct3D's rate at 1024x768 (5.07 against 4.01 ms a frame) and 84 % at
  640x480; `glFinish`'s wait drops from 0.92 to 0.04 ms a frame.
- The vertex copies run at the same rate as the HAL's (2.6 against 2.9
  GB/s, the BAR1 write rate under VFIO); gl/ copies twice the bytes
  (2.24 MiB against 1.1 MB a frame) because 73 % of the HAL's draws reuse
  a copy made earlier in the same DrawPrimitives2 call, a bracket GL has
  not for client arrays. A cache of client-array copies by pointer or
  hash is not done: client arrays may change between any two draws
  without a call, and a safe hash reads every byte.
- Every array draw sends its whole vertex binding (the 16 attribute
  formats, a fetch disable for each unused attribute, every array's
  address and limit) and `VERTEX_ARRAY_FLUSH`; the HAL keeps a binding
  that did not change. The fly-by's frame holds 77.8 thousand command
  words against the HAL's 56.7 thousand (state 28.4 against 15.8
  thousand, indices 49.4 against 40.9).
- A read of each copy's last byte back through the write-combined BAR1
  mapping cost about 1.9 us a draw (9.4 % of the fly-by, 41.7 % of
  Quake 2's demo1 with 1321 `glBegin` draws a frame); it is not done: the
  kick's barrier makes the copy land (`test_gl_arrays copied_at_kick`;
  card B and the reference VM, `arrays cva basic light` 20 and 10 times, 0
  failures). Without it Quake 2 runs 30 % faster, the botmatch 10.6 %,
  Unreal Tournament 436 3.7 %, Quake III 2.2 %, the fly-by 1.6 %
  (2026-11-16).
- A kick's `REF_CNT` fence costs about 1 % (kicks inside a frame without
  it: 200.9 and 201.2 fps against 198.1 and 199.1); fewer kicks lose
  (65536 words a batch: 147.7 and 149.5, the GPU gets the frame late).
- `gl32/vxd.c glv_settings` reads `GetTickCount` to age the tab's
  settings at the first textured draw of every batch, and the swap reads
  it three or four times; in the reference VM each call is a PIT read in VMM,
  about 14 us: ring 0 is 6.8 % of the fly-by's profile, 1.9 % with the
  question every 64 batches; the frame rate does not move at 1024x768.
- `OPENGL32.DLL`'s dispatch costs 0.4 % of the frame.

- `glFinish` waits for everything sent, as GL says, and Unreal
  Tournament 2003 and Quake III call it every frame: at 1024x768 the wait
  is the GPU's backlog (the fly-by 0.92 ms a frame for 6.1 kicked
  batches; Quake III 1.12 ms), and the GPU idles at each frame's start
  until the next first kick. A `glFinish` before a swap is not treated as
  a flush: that would not be GL.

Frame rates of the games are in `docs/compat.md`.

## 12. Deviations from GL 1.1 and known limits

Deliberate, each logged once where a program can run into it:

- `GL_CLAMP` is clamp-to-edge unless `GlClampSpec` is set (section 5).
- `GL_TEXTURE_WRAP_R` (GL 1.2) is kept and answered on the 2D and cube
  targets while `GL_ARB_texture_cube_map` is reported (Unreal Tournament
  2003 sets it on its cube maps): a program probing for
  `GL_INVALID_ENUM` sees a GL 1.2 answer under a 1.1 version string.
- `glMultiTexCoordARB` takes the unit numbers 0 and 1 as targets, as
  Mesa does (other invalid targets stay errors).
- `glVertex4` with w != 1 is sent as (x/w, y/w, z/w, 1): exact for
  clipping and interpolation only when all vertices of a primitive share
  their w; w = 0 is dropped. The same for 4-component position arrays.
- `glMaterial` between `glBegin` and `glEnd` applies to the whole
  primitive (the value at `glEnd`); `GL_COLOR_MATERIAL`, the usual way to
  vary materials per vertex, is exact. A tracked material is the vertex
  colour as bytes (rounded to 8 bits, clamped to [0, 1]);
  `glGetMaterial` answers the float colour.
- Two-sided lighting (`GL_LIGHT_MODEL_TWO_SIDE`) is kept and answered,
  drawn one-sided with the front material; it needs a back colour output
  in the generated vertex program, its linkage (BFC0) and
  `VERTEX_TWO_SIDE_ENABLE`. `GL_LIGHT_MODEL_COLOR_CONTROL` (GL 1.2's
  separate specular colour) is refused; the generator's single colour is
  a key bit apart (`FFVS_GLL_SUMSPEC`).
- An incomplete cube map before an enabled complete 2D texture leaves
  the unit off (GL 1.3 3.8.15 and 3.8.10); Mesa takes the next enabled
  target with a complete texture.
- A depth read gives the stored float whatever depth bits the pixel
  format names (16 and 24 alike); a stencil read as `GL_BITMAP` is
  refused; pixel transfer (scale, bias, maps) is not applied.
- `glClear` under a partial stencil write mask clears every stencil bit.
- The default texture (name 0) is each context's own, also when contexts
  share their names (the later specifications' rule; GL 1.1 does not
  say).
- Texture levels: a level that does not follow level 0's chain is
  recorded but not stored; level 0 re-specified at another size drops
  the other levels (GL keeps them, incomplete); with
  `GL_TEXTURE_BASE_LEVEL` above 0 the base level must have the storage
  the chain was made for. Pixel store: the alignment only; row lengths
  and skips are refused.
- The LOD bias and the LOD clamps are the TSC's: a bias beyond 15 either
  way is 15, `GL_TEXTURE_MIN_LOD` below 0 is 0, `GL_TEXTURE_MAX_LOD` above
  15 is 15 (4.8 fixed point). One texture on two units with different
  biases takes two TSC entries.
- Anisotropy on a point minification (`GL_NEAREST`,
  `GL_NEAREST_MIPMAP_*`) is left at 1, also under the tab's forced level
  (the extension's "should" allows it; the HAL's rule).
- `GL_NV_fog_distance`'s default is `GL_EYE_PLANE_ABSOLUTE_NV` (GL 1.1's
  \|z_eye\|, Mesa's); `GL_EYE_RADIAL_NV` is computed per vertex and
  interpolated, which the extension allows. `GL_FOG_INDEX` is kept for
  `glGet` and used by nothing; `GL_FOG_COORDINATE_SOURCE_EXT` is refused.
- The combine extensions: the ARB extension's operand set is taken under
  both names (the EXT one's limits are not enforced); `GL_TEXTUREn_ARB`
  as a source only while combine4 is reported; a source unit that is
  off reads (0, 0, 0, 1).
- `wglSwapIntervalEXT` sets no last error for a negative interval, and
  there is no `wglGetExtensionsStringEXT`/`ARB`: the name stands in
  `GL_EXTENSIONS`, where Quake 2 and Quake III look. The interval's
  default is 1, so under the tab's setting "application" a program that
  never asks is held to the refresh rate.
- One GL thread at a time (section 7); `DrvShareLists` shares texture
  names only (there are no display lists).
- A drawable of a destroyed window stays until the next context is made
  or deleted, or the last context goes: the ICD is not told of a
  window's end and looks with `IsWindow` then. A resize shows one frame
  at the old size.
- Points and lines are one pixel wide (the reported ranges);
  `POINT_SMOOTH` and `LINE_SMOOTH` reach the hardware untested.
- `glDrawRangeElements` trusts its range: an index outside it reads
  zeros (GL: undefined). Edge flags are recorded, `glEdgeFlag` is a stub,
  and polygon modes show every edge.
- Under forced FSAA the depth buffer is Z32_S8_X24 under every pixel
  format (8 bytes a sample at 4x and 8x also without stencil); the swap
  resolves into the drawable's single-sampled buffer and copies that,
  one pass more than a resolve straight into the window's rectangles.

What is open about any of these is in `docs/open-points.md`, "OpenGL".

## 13. The OpenGL gates

Phase 8's gates, as `docs/design.md` "Phases and gates" lists them in
one line each. Each gate runs its games with their default settings and
then with each offered extension switched off through the game's own
cvar; both paths complete, and the log holds no `gl: ... not implemented`
line, no `FAULT` and no fence timeout; every gate ends with a look at
the picture against a reference (the game on Microsoft's software
renderer with `GlOff`, or the game's Direct3D renderer). The dates and
evidence of the passed gates are in `docs/gates.md`.

| Gate | Work | Exit criterion | State |
| --- | --- | --- | --- |
| 8.0 Foundations | the probe, gl/ on the card from Linux, the ICD shell, the core API additions | `gltest basic xform raster read pf` 0 failures in the guest; `gl-gpu` the same scenes on the card; `d3dtest`, `d3d8test`, `ddtest` unchanged; a crashed `gltest crash` leaves no channel and no buffer object behind | passed |
| 8.1 Quake 2 in a window | immediate mode, textures, single texturing | Quake 2 with `vid_fullscreen 0`, no extension reported, plays `demo1` to the end with `timedemo 1` at 640x480 and 1024x768 on a 32-bpp and a 16-bpp desktop; the window can be moved, covered and uncovered; `gltest tex` 0 failures; a look at the picture | passed |
| 8.2 Full screen | mode changes, swap control, gamma, Alt+Tab, DOS box | Quake 2 full screen at every mode of its menu the display offers, in and out ten times; `gl_swapinterval` 0 and 1 give uncapped and refresh-rate frame rates; Alt+Tab and back; a full-screen DOS box during a game window drops frames and comes back; `gltest swap` 0 failures | passed |
| 8.3 Quake III Arena | arrays, multitexture, stencil, clip planes, depth read-back | `timedemo 1; demo four` completes at 1024x768x32 with default settings, again with `r_ext_multitexture 0`, `r_ext_compiled_vertex_array 0`, `r_primitives 1` and `3`, `cg_shadows 2`, `r_flares 1`; a map with a portal and a mirror (q3dm0) looks right; `gltest arrays mtex envadd cva clip` 0 failures | passed |
| 8.4 Return to Castle Wolfenstein | fog, anisotropy, fog distance | the single-player game starts, plays the intro and the first level; `gltest fog aniso fogdist` 0 failures (the multiplayer `checkpoint` timedemo was dropped: its patch is not supplied) | passed |
| 8.5 Bare metal and soak | the kit with nv50gl.dll | the three timedemos on the test PC; 30 minutes of each game without a log line of the kinds above; 3DMark2001 SE within its run-to-run spread of the score before phase 8 | passed |
| 8.6 Quake III-engine games | Jedi Knight II, Elite Force, Soldier of Fortune II, Alice, Allied Assault | each game starts with its default settings, loads its first level or a multiplayer map and is played for ten minutes; where the game replays demos a timedemo at 1024x768x32 completes (Alice and Allied Assault: a fixed scene with the game's frame counter, three readings); each extension the game uses off once; `gltest edge drawarrays` and, if reported, `points` 0 failures; signed game by game | open: the games are not supplied |
| 8.7 Unreal and Unreal Tournament | their OpenGLDrv as shipped | Unreal: the castle fly-by with `timedemo 1` at 1024x768x32; Unreal Tournament: the intro fly-by with `timedemo 1` and a botmatch on one map, at 16 and 32 bits, windowed and full screen, mode changes from the game's menu, multitexture on and off in the `.ini`; detail textures and one-pass fog only with `combine` passing | passed on Unreal Tournament (Unreal not supplied) |
| 8.8 Serious Sam | The First and The Second Encounter | each game's demo with its benchmark report at 1024x768x32 in the "normal" and "quality" presets; lens flares visible and occluded correctly; `gltest get lum texmat combine lodbias pixelstore` (and `query` if reported) 0 failures; with `combine` unreported the games complete the same demo single-textured | open: the games are not supplied |
| 8.9 Unreal Tournament 2003 | OpenGL mode | the game's own benchmark (fly-by and botmatch) completes at 1024x768x32 with default detail; a botmatch of ten minutes; the same fly-by on this driver's Direct3D renderer as the reference picture and number; `gltest light texgen cube` (and `mtex4`, `s3tc`, `dot3` if reported) 0 failures | passed (on the demo 2206) |

Optional steps beside the gates, each with its own small check: forced
FSAA from the driver tab (built, `gltest fsaa:forced`), and for Quake 2
`GL_SGIS_multitexture` and `GL_EXT_point_parameters` (not built).
