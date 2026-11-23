# Plan: multisample pixel formats for OpenGL

The plan for real multisampling in nv50-legacy's OpenGL ICD: pixel
formats with 2, 4 and 8 samples a pixel, reached through
`WGL_ARB_pixel_format` and `WGL_ARB_multisample`, the WGL extension
strings, and GL 1.3's multisample state (`GL_ARB_multisample`) with an
effect on the card. It is written for agents that work **one at a time**
on branch `gl-msaa`, made from `gl-s3tc` once `docs/history/plans/s3tc-plan.md`
is executed; the lead merges each package after its tests and a review.
The owner decided on 2026-11-23 to take up S3TC and then multisample
pixel formats. The accumulation buffer stays out (exception E2; the
owner's question about it stays open). Nothing is merged into `main` or
pushed; the owner reviews later.

Read first: `CLAUDE.md` (rules 1, 2, 5 and the documentation rules),
`docs/history/plans/gl13-plan.md` (the procedure; its X4),
`docs/history/plans/s3tc-plan.md` (the same procedure one branch earlier),
`gl/design.md` (sections 6 "Forced FSAA", 7, 9 "Pixel formats", 10,
12), `gl/fb.c`, `core/msaa.h`, `pushbuf/g3d.h` (the multisample state),
`gl32/README.md` and `gl32/icd.c` (the pixel formats, `DrvGetProcAddress`),
`docs/ddi/runtime.md` 15a (how `OPENGL32.DLL` calls the ICD),
`docs/hw/3d.md` "Multisampling" and "Compression", `hal32/design.md`
(the Direct3D HAL's multisampled shadows and `MSAA_MASK`),
`docs/compat.md` (NeHe lesson 46, Soldier of Fortune II, the Serious
Engine), `docs/testing.md` 2.6, 2.7, 3.2. The texts judged against are
`ARB_multisample` (GL and WGL parts), `WGL_ARB_pixel_format`,
`WGL_ARB_extensions_string` and `WGL_EXT_extensions_string` (the
Khronos registry's text files; the lead puts them into
`tmp/gl-msaa/spec/` once) and GL 1.3's sections 3.2.1, 3.3-3.5's
multisample rasterization, 4.1.3, 4.2.3, 4.3
(`tmp/gl13/spec/glspec13.txt`). The second opinion is Mesa: its own
Windows ICD, `ref/mesa/src/gallium/frontends/wgl/` (`stw_pixelformat.c`:
the formats and their order; `stw_ext_pixelformat.c`: the attributes,
the matching and its weights; `stw_ext_extensionsstring.c`),
`ref/mesa/include/GL/wglext.h` (the names and values),
`state_tracker/st_atom_msaa.c` (the coverage mask) and the nv50 driver
(`nv50_state.c`: `MULTISAMPLE_CTRL`; `nv50_state_validate.c`: the
sample mask).

## Contents

1. Where it stands: the inventory
2. What is built, classification, decisions
3. Foundation (WP0)
4. Design by package
5. Tests
6. Packages, files, order
7. Integration, review, test
8. Measurements
9. Exit criteria
10. Risks and open questions

## 1. Where it stands: the inventory

No pixel format has a multisample buffer (exception X4, `gl/design.md`
12): `GL_SAMPLE_BUFFERS` and `GL_SAMPLES` are 0, and GL 1.3's
multisample enables and `glSampleCoverage` are kept without effect. The
driver tab's forced FSAA multisamples every drawable below GL, invisible
to it.

| Part | Today | Missing |
| --- | --- | --- |
| The card | 2x, 4x, 8x in Mesa's layout and kinds (4x/8x 32-bpp colour and the Z32_S8_X24 buffer compressed); sample positions fixed and measured; `MULTISAMPLE_ENABLE` 0 draws whole pixels by the centre rule; `MSAA_MASK` bit n writes sample n, also with the enable 0; the 2D engine's bilinear resolve, 8x in two passes; points by `POINT_RASTER_RULES` D3D give GL 1.3's multisample square (`docs/hw/3d.md` "Multisampling", 2026-11-10 to 2026-11-16) | `MULTISAMPLE_CTRL`'s alpha to coverage (bit 0) and alpha to one (bit 4): unused, unmeasured (A1, A2); smoothing and the OGL point rule with the enable 0 on a multisampled buffer (A5, A6) |
| `gl/fb.c` | forced FSAA: a drawable's buffers at the tab's level (`gl_os.fsaa`), one level lower at a time when they do not fit (128 MB kept for textures, 8192 elements, refused); the resolve before the swap's copy, a front present, `glReadPixels`, `glCopyPixels` and `glCopyTex*`; depth read as the mean of a pixel's samples, stencil as the centremost sample; pixel rectangles written into every sample; point and line smoothing off; the D3D point rule | a sample count from the pixel format; the state below with an effect |
| GL state | `GLC_MULTISAMPLE` (initially on), `GLC_SAMPLE_ALPHA_TO_COVERAGE`, `_ALPHA_TO_ONE`, `_SAMPLE_COVERAGE`, `st.sample_coverage`, `st.sample_invert`, `GL_MULTISAMPLE_BIT`, `glSampleCoverage` in lists, all kept and answered (X4) | `MULTISAMPLE_ENABLE`, `MULTISAMPLE_CTRL` and `MSAA_MASK` from them; `GL_SAMPLE_BUFFERS`/`GL_SAMPLES` from the drawable |
| `pushbuf/g3d` | `g3d_ms_mode`, `g3d_ms_enable`, `g3d_sample_mask`; `MULTISAMPLE_CTRL` 0 in `g3d_init` | `g3d_ms_ctrl` |
| `gl32/icd.c` | three formats (`pfs[]`: depth 24 with stencil 8, 24, 16), all `DRAW_TO_WINDOW`, `SUPPORT_OPENGL`, `DOUBLEBUFFER` in the desktop's colour; `DrvGetProcAddress` answers gl/'s table (`gl_caps_get_proc`), where the only WGL row is `WGL_EXT_swap_control` (its functions in `gl/fb.c`) | the format table as rule-1 rows in `gl/caps.c`; the nine formats with samples; the WGL functions |
| `OPENGL32.DLL` (NT 4's, in Windows 98 SE; `docs/ddi/runtime.md` 15a) | the ICD's formats numbered first, the 24 generic ones after; the count asked from `DrvDescribePixelFormat` before every pixel-format call; `ChoosePixelFormat` picks format 1 for every 32-bit game request and format 3 for (16, 16, 0); `wglGetProcAddress` reaches `DrvGetProcAddress` with a context current | what it does with 12 ICD formats (A8) |
| Direct3D | DX8 multisample types 2, 4, 8 on X8R8G8B8, A8R8G8B8, R5G6B5 with D16, D24X8, D24S8; the application's own type on a surface, the tab's level only on flip chains; `D3DRS_MULTISAMPLEMASK` into `MSAA_MASK` on the application's own targets, 0xffff on forced ones and for clears (`hal32/design.md`) | nothing |
| gl-ref | 64x48 and 67x53 RGBA8 pbuffers | multisample configurations. Mesa 26.0.8's llvmpipe has EGL pbuffer configurations with 4 and 8 samples (45 each, none with 2; a request for 2 gets 4) and `GL_SAMPLE_BUFFERS` 1 on them, but `glReadPixels` from such a pbuffer fails with `GL_INVALID_OPERATION` ("no readbuffer"); a multisample framebuffer object (`glRenderbufferStorageMultisample`) resolved by `glBlitFramebuffer` reads back; its sample positions (`glGetMultisamplefv`) are the G92's at 4x in the G92's order and the G92's set at 8x in another order; `glSampleCoverage(0.5)` covers 2 of 4 samples (eglinfo and probes in `tmp/gl-s3tc/` on the reference host, 2026-11-23) |

**The programs** (`docs/compat.md`):

| Program | Asks for | Today |
| --- | --- | --- |
| NeHe lesson 46 | `WGL_ARB_multisample` through `wglGetExtensionsStringARB` (`GL_EXTENSIONS` when that is NULL); `wglChoosePixelFormatARB` for 4 samples, then 2; `glEnable`/`glDisable(GL_MULTISAMPLE_ARB)` on a key | draws without; the enable taken at 1.3 without effect |
| Soldier of Fortune II demo | `GL_ARB_multisample` ("not found"), the `WGL_ARB` pixel-format names | read in WP0 |
| Serious Sam TFE and TSE demos (Serious Engine) | `WGL_ARB_extensions_string` and `WGL_ARB_pixel_format` by address, used only for multisampling (the 1.10 source, `Gfx_OpenGL.cpp:233-286`) | not asked |

## 2. What is built, classification, decisions

**The pixel formats** (rows in `gl/caps.c`, each with its test; at 16
and 32 bpp, as today's three):

| # | Depth | Stencil | Samples | `WGL_SAMPLE_BUFFERS_ARB` | Descriptor |
| --- | --- | --- | --- | --- | --- |
| 1, 2, 3 | 24, 24, 16 | 8, 0, 0 | 1 | 0 | as today |
| 4, 5, 6 | as 1, 2, 3 | | 2 | 1 | equal to its twin's (a descriptor has no field for samples) |
| 7, 8, 9 | as 1, 2, 3 | | 4 | 1 | equal to its twin's |
| 10, 11, 12 | as 1, 2, 3 | | 8 | 1 | equal to its twin's |

**The rows**: `WGL_ARB_extensions_string` (`wglGetExtensionsStringARB`),
`WGL_EXT_extensions_string` (`wglGetExtensionsStringEXT`),
`WGL_ARB_pixel_format` (`wglGetPixelFormatAttribivARB`,
`wglGetPixelFormatAttribfvARB`, `wglChoosePixelFormatARB`),
`WGL_ARB_multisample` (the two attributes), `GL_ARB_multisample`
(`glSampleCoverageARB`; its enums are GL 1.3's values). The WGL string
is "WGL_ARB_extensions_string WGL_ARB_multisample WGL_ARB_pixel_format
WGL_EXT_extensions_string WGL_EXT_swap_control" (113 bytes);
`GL_EXTENSIONS` gets `GL_ARB_multisample` (571 bytes with the S3TC
names, under the 1024-byte bound of `docs/history/plans/s3tc-plan.md` D4).

**Decisions, taken here for the owner's review:**

| # | Decision | Why |
| --- | --- | --- |
| P-D1 | **Formats with samples come after the plain ones**, inside the count `DrvDescribePixelFormat` answers, with descriptors equal to their twins'. A switch `GlMsFormats` = 0 (`HKLM\Software\nvlegacy\nv50`, read when the DLL loads) offers the three plain formats only | `SetPixelFormat` reaches the ICD only for a number within that count, so a format a program can set must be in it; Mesa's ICD orders its formats by sample count (0, 4, 8, 16) the same way, as NVIDIA's drivers did. For every request a plain format is as good as its twin and comes first, so `ChoosePixelFormat` and the games' own scoring that keeps the first best (Quake III's) do not change their pick; A8 and section 5's runs check it. The switch is the A/B and the way out for a program that picks a format with samples unasked; section 8 has the stronger fallback |
| P-D2 | **2x, 4x and 8x** | the card's and Direct3D's levels; CSAA is not used (`docs/hw/3d.md`) |
| P-D3 | **The application's format wins over the tab**: a drawable of a format with samples takes its count and the tab's level is not asked; a plain format keeps forced FSAA, invisible to GL as today | Direct3D's rule (the application's type on its surfaces, the tab on flip chains only); a program that chose its samples gets them |
| P-D4 | **The WGL functions live in gl32** (`gl32/wgl.c`: Win32 types, `SetLastError`), the format table and the matching in gl/ (`gl/caps.c` rows, `gl/pf.c`), portable and host-tested; the functions work without a current context and after the last context went | the usual flow gets the pointers through a dummy window's context, deletes it and calls `wglChoosePixelFormatARB` on the real window's DC; gl/'s screen state is gone by then (`gl_stop`), the VxD and `SCREEN_GET` are not |
| P-D5 | `WGL_NUMBER_PIXEL_FORMATS_ARB` is the ICD's count (12; 3 under `GlMsFormats` = 0); a number beyond it fails with `ERROR_INVALID_PIXEL_FORMAT` | Mesa's ICD answers its own count; `OPENGL32.DLL`'s generic formats are not the ICD's to describe |
| P-D6 | **`wglChoosePixelFormatARB`'s order is Mesa's** (`stw_ext_pixelformat.c`): an exact attribute that differs drops a format, a minimum one that is not met drops it and its excess is a penalty by Mesa's weights, the formats sorted by penalty, ties by number | a request without samples gets the plain formats first; one for N samples the fewest samples at least N first |
| P-D7 | `GL_EXTENSIONS` keeps `WGL_EXT_swap_control` (Quake 2 and Quake III look there) and gets no other WGL name, unless WP0's reading finds a program that looks for one there | the WGL names belong in the WGL string; every program read so far asks `wglGetExtensionsStringARB` first |
| P-D8 | **The coverage mask** of `glSampleCoverage(v, invert)` is the lowest floor(v x N) samples, inverted under `invert` (Mesa's `st_atom_msaa.c`) | GL 1.3 4.1.3 leaves the mapping to the implementation; the same rule as Mesa makes gl-ref's pictures the card's |
| P-D9 | **Attributes claim no more than the descriptor**: `WGL_ACCELERATION_ARB` full, `WGL_SWAP_METHOD_ARB` undefined, `WGL_SUPPORT_GDI_ARB`, `WGL_DRAW_TO_BITMAP_ARB`, the palettes, stereo, layers, transparency and the shares false or 0, `WGL_ACCUM_*` 0 (E2), `WGL_AUX_BUFFERS_ARB` 0 | rule 1: what is claimed is tested; the swap's copy keeps the back buffer, but no descriptor says so |
| P-D10 | **A drawable whose buffers do not fit falls back** one level at a time, as forced FSAA does, logged; `GL_SAMPLES` answers what it got, `GL_SAMPLE_BUFFERS` 0 at one sample | a window of 1600x1200 at 8x takes 198 MB (`docs/hw/3d.md` "In OpenGL"); a game gets a picture rather than `GL_OUT_OF_MEMORY` |
| P-D11 | Resolves, reads and pixel writes stay forced FSAA's (box-mean colour, the mean depth, the centremost stencil, every sample written) | measured and passing on every group under forced FSAA; GL 1.3 4.3 leaves the combination of samples to the implementation |
| P-D12 | No accumulation buffer, no new format for it | E2; the owner's question stays in `docs/open-points.md` |

**Deviations and known limits** (into `gl/design.md` 12 when built):

| # | What | Behaviour |
| --- | --- | --- |
| P1 | Fewer samples than the format names | when the buffers do not fit (P-D10), logged once a drawable |
| P2 | `WGL_NUMBER_PIXEL_FORMATS_ARB` | the ICD's formats only (P-D5) |
| P3 | The coverage mask | the same samples at every pixel, no dither (P-D8; allowed) |
| P4 | Forced FSAA under a plain format | stays invisible to GL (`GL_SAMPLE_BUFFERS` 0, `GL_MULTISAMPLE` without effect on it), X4's rule for that case |
| P5 | Only if A1 or A2 fails | alpha to coverage or alpha to one kept without effect, logged once a context |

X4 ends for formats with samples: `gl/design.md` 12's X4 entry is
replaced by these facts; X4 itself stays in the archived GL 1.3 plan.

## 3. Foundation (WP0, the first agent)

One commit series on `gl-msaa` that changes no behaviour at what is
reported (`make test`, `make gl-ref-check`, `make win98`, `make
gen-stale` unchanged apart from gl-ref's new configurations; one
`gl-gpu` and one `gltest` run).

1. **Reading** (`tmp/gl-msaa/wp0/READING.md`): how NeHe lesson 46,
   Soldier of Fortune II and the Serious Engine ask (their strings:
   `wglGetExtensionsString*`, the WGL and GL multisample names, their
   cvars or settings; the attribute lists where a source is on the host:
   NeHe 46's `arb_multisample.cpp`, the Serious Engine 1.10's
   `Gfx_OpenGL.cpp:233-286`); whether any program looks for a WGL name in
   `GL_EXTENSIONS` (P-D7). It decides `wgl:choose`'s request lists and
   section 5's settings.
2. **The format rows** (`gl/caps.c`, `gl/gl_int.h`): `struct gl_pf {
   depth, stencil, samples, test }`; `pfs[]` the three of today (test
   `gltest pf`), moved from `gl32/icd.c`; `pending_pfs[]` the nine with
   samples (test `msaa`), counted only under `GL_OPT_EXT_TEST`;
   `gl_caps_pf_count()`, `gl_caps_pf(i)`. `gl32/icd.c` takes the three
   from there (no change in what it offers).
3. **The WGL rows** (`gl/caps.c`): a row says which string it belongs to
   (GL, WGL or both: `WGL_EXT_swap_control`); `gl_caps_wgl_string()`
   builds the WGL string from the rows in force; pending:
   `WGL_ARB_extensions_string`, `WGL_EXT_extensions_string`,
   `WGL_ARB_pixel_format` (tests `gltest wgl:strings`, `wgl:attribs`,
   `wgl:choose`: functions of the shell alone, with no card side),
   `WGL_ARB_multisample` and `GL_ARB_multisample` (`msaa/buffers`).
4. **Entries and names**: `SampleCoverageARB` in `gl/gen/glext.in` under
   `GL_ARB_multisample`, derived from `SampleCoverage`; `gl/wgl.h` with
   the WGL attribute names and values (`make gen-check` against
   `ref/mesa/include/GL/wglext.h`).
5. **Interfaces**: `struct gl_drawable_desc` gets `samples` (0: none, the
   tab decides as today); `pushbuf/g3d.[ch]` gets `g3d_ms_ctrl(p,
   alpha_to_coverage, alpha_to_one)` (`MULTISAMPLE_CTRL`, Mesa's
   `nv50_state.c:196-201`), not called yet.
6. **Scenes**: `gls_scenes_msaa` (empty) in `gl/tests/scenes_msaa.c`, in
   `gls_run`'s order after `s3tc`; `struct gls` gets `app_ms` (the
   drawable has sample buffers) and `pos[8]`, the sample positions the
   per-sample models use (core/msaa.h's on the card, the
   implementation's in gl-ref), so the `fsaa` models read `gls.pos`
   instead of core/msaa.h directly; a scene that asserts X4's "no
   effect" (`core13/multisample-state`) judges by `gls.app_ms`.
7. **gl-ref's multisample configurations** (`tools/linux/gl-ref`):
   "64x48 rgba8 d24s8 llvmpipe msaa 4x" and "... 8x" as framebuffer
   objects of that many samples (the pbuffers cannot be read, section
   1), bound as the scenes' drawable; gl-ref's own `glReadPixels`,
   `glCopyPixels` and `glCopyTex*` resolve the colour into a
   single-sampled object by `glBlitFramebuffer` and read from it; the
   positions from `glGetMultisamplefv`. Every group runs there with the
   per-sample models (`gls.ms`), a check of those models against a second
   implementation; depth and stencil reads (one sample through the blit,
   not the mean) are `known`.

## 4. Design by package

Common rules as in the GL 1.3 plan: portable C99 in gl/ (GCC 32/64-bit
and MinGW, no C runtime beyond `memcpy`/`memset`/`memcmp`); `gl32/` is
MinGW with the imports `tools/gen/check_imports.py` allows (KERNEL32,
USER32, GDI32, ADVAPI32); a change in `core/` passes `make watcom-check`
(rule 2; none is planned); every 3D-class sequence is checked against
Mesa's nv50 driver first (rule 5); what the card shows goes into
`docs/hw/3d.md` with the date, what `OPENGL32.DLL` does into
`docs/ddi/runtime.md` 15a (through the docs agent).

### WP1 Pixel formats and WGL: `gl/pf.c`, `gl/tests/test_gl_pf.c`, `gl32/wgl.c`, `gl32/icd.c`, `tools/win98/gltest` (`pf`, `wgl`), `tools/win98/gldemo` (`ms=N`) (Opus; review Opus, effort higher)

- **`gl/pf.c`** (no dependence on gl/'s screen state beyond the options
  word that selects pending rows, which gl32 never sets to
  `GL_OPT_EXT_TEST`): `gl_pf_count(color, ms)` (the rows in force; the
  three plain ones for `ms` 0, the shell's `GlMsFormats`; none for a
  colour of 0); `gl_pf_describe(i, color, desc)` (flags, colour bits and
  shifts, alpha, depth, stencil, samples: what `pf_fill` writes today);
  `gl_pf_attrib(i, color, attribute, value)` for every attribute of
  `WGL_ARB_pixel_format` and `WGL_ARB_multisample` (P-D9), 0 for an
  unknown one; `gl_pf_choose(color, iattribs, fattribs, max, formats,
  n)` by P-D6, the float list taken like the integer one.
- **`gl32/wgl.c`**: `wglGetExtensionsStringARB(HDC)` and
  `wglGetExtensionsStringEXT(void)` (`gl_caps_wgl_string()`; the ARB one
  as the extension says for its DC), `wglGetPixelFormatAttribivARB`,
  `wglGetPixelFormatAttribfvARB`, `wglChoosePixelFormatARB`: `__stdcall`,
  the DC's desktop colour by `pf_count`'s rules (`GlOff`, the VxD,
  `SCREEN_GET`, 16 or 32 bpp), a layer plane other than 0 and an unknown
  attribute as the extension's text says (`SetLastError`), a format
  number beyond the count `ERROR_INVALID_PIXEL_FORMAT` (P-D5). Each runs
  inside the export frame and is logged as the exports are (the first
  four calls, then powers of two; all with `GlLog`).
- **`DrvGetProcAddress`** answers the five WGL names itself while their
  rows are in force (a `gl_drv.h` call that asks `gl_caps_has_ext`),
  before gl/'s table; `wglSwapIntervalEXT` and `wglGetSwapIntervalEXT` stay gl/'s.
- **`gl32/icd.c`**: `pf_count` and `pf_fill` from `gl/pf.c`;
  `DrvSetPixelFormat` takes 1 to the count; a window's format gives its
  drawable `samples` (WP2 makes them real; until then a format with
  samples is pending and never offered in the guest); `GlMsFormats` read
  with the other switches.
- **gldemo** gets `ms=N`: its window's format through
  `wglChoosePixelFormatARB` (the dummy-window flow), for a visible check
  of the swap and the resolve.
- **gltest**: `pf` (the ICD's formats as the build has them, 4 to 12
  equal to their twins, `ChoosePixelFormat`'s picks for every request of
  `docs/ddi/runtime.md` 15a unchanged, the generic formats after the
  ICD's); `wgl:strings` (both functions, with a context current and with
  none, the pointer kept after the context went; the names);
  `wgl:attribs` (every attribute of every format, integer and float,
  against `DescribePixelFormat`; the count; every error);
  `wgl:choose` (plain requests give 1 to 3 first; NeHe 46's, the Serious
  Engine's and Soldier of Fortune II's lists from WP0; every sample
  count; impossible requests give none; `nMaxFormats`); `wgl:flow` (a
  context on format 1 of a dummy window, the pointers, the context and
  window deleted, `wglChoosePixelFormatARB` on a second window,
  `SetPixelFormat`, a context, a draw, a swap).
- **`test_gl_pf`**: every attribute of every format at both colour
  formats, every criterion of the matching, the order, empty and NULL
  lists, the errors, `GlMsFormats` = 0.

### WP2 Multisampled drawables and `GL_ARB_multisample` with effect: `gl/fb.c`, `gl/hwstate.c`, `gl/state.c`, `gl/get.c`, `gl/clear.c`, `gl/tests/fake.[ch]`, `test_gl_fsaa.c`, `scenes_msaa.c`, `tools/linux/gl-gpu`, `tools/win98/gltest` (`msaa` windows, `wgl:set`) (Opus, effort higher; review Opus, effort higher)

- **The drawable** (`fb.c`): `desc.samples` N > 1 makes the buffers at N
  through forced FSAA's code (kinds, compression from 64 KiB, the 8x
  intermediate), the tab's level not asked (P-D3); P-D10's fallback;
  `dr->app_ms` set. A plain format's drawable is as today.
- **Queries** (`get.c`): `GL_SAMPLE_BUFFERS` 1 and `GL_SAMPLES` N on a
  drawable with `app_ms`, 0 and 0 otherwise (forced included, P4).
- **"Multisample in effect"** = `GLC_MULTISAMPLE` on and `app_ms` (GL
  1.3 3.2.1, 4.1.3). A new dirty group of `hwstate.c` sends from it:
  - `MULTISAMPLE_ENABLE`: in effect, or a forced drawable (1 as today);
  - `MULTISAMPLE_CTRL` (`g3d_ms_ctrl`): alpha to coverage and alpha to
    one while in effect and enabled (A1, A2), else 0;
  - `MSAA_MASK` (`g3d_sample_mask`): while in effect and
    `GL_SAMPLE_COVERAGE` on, P-D8's mask of N bits, else 0xffff;
    `glClear` sends 0xffff before its clear and the mask after (4.2.3:
    the coverage does not apply to clears), as the HAL does;
  - smoothing: while in effect point, line and polygon smoothing off
    (3.3.2, 3.4.4, 3.5.6: multisample rasterization replaces them); with
    `GL_MULTISAMPLE` off on an `app_ms` drawable as on a single-sampled
    one (A5);
  - points: `POINT_RASTER_RULES` D3D while in effect (GL 1.3's square,
    measured), OGL otherwise (A6).
  The group is marked by the enables, `glSampleCoverage`, a pop of
  `GL_MULTISAMPLE_BIT` or `GL_ENABLE_BIT`, and a drawable bound with
  another `app_ms` or sample count (`gl_fb_bind`).
- **Reads and writes**: unchanged (P-D11); the swap, the front present,
  `glReadPixels`, `glCopyPixels` and `glCopyTex*` resolve when something
  was drawn since the last resolve.
- **The fake** (`gl/tests/fake.c`): `MULTISAMPLE_CTRL` and `MSAA_MASK` in
  its per-sample coverage, the enable's centre rule.
- **gl-gpu**: six configurations "64x48 bgra8 d24s8 msaa Nx" and "67x53
  b5g6r5 d16 msaa Nx" for N = 2, 4, 8 (`desc.samples` N, `gl_os.fsaa`
  answering 0) and "64x48 bgra8 d24s8 msaa 2x, forced 8x" (the format
  wins), after the forced ones; every group runs in them with the
  per-sample models; `build/gl-gpu msaa:N [group ...]` as `fsaa:N`.
- **The probe** (`gl-gpu msprobe`, kept as a test): the multisampled
  colour buffer copied raw by M2MF and printed per sample (the
  2026-11-16 probe made a test), for A1, A2, A5, A6.
- **gltest**: windows on formats 4 to 12 (`msaa:N`, every group and the
  `msaa` group on them); `wgl:set` (`SetPixelFormat` of each format 4 to
  12 on a fresh window, a context on it, `GL_SAMPLE_BUFFERS` and
  `GL_SAMPLES` as the format says, the tab at 8x beside a 2x format).

### WPD Documents (one agent, at the end)

`gl/README.md` (multisample formats in "What it implements", the rows,
`pf.c` in the file table, the scene counts), `gl/design.md` (6: forced
FSAA and the application's formats, P-D3; 7: the WGL functions through
`DrvGetProcAddress`; 9: the twelve formats, the WGL string; 10: the
`msaa` group, the configurations, gl-ref's objects; 12: X4 replaced,
P1-P5), `gl32/README.md` (`wgl.c`, the formats, `GlMsFormats`),
`docs/ddi/runtime.md` 15a (A8), `docs/hw/3d.md` (A1-A7),
`docs/testing.md` (2.6, 2.7, 3.2), `docs/compat.md` (WP0's reading,
section 5's runs, every program's format), `docs/history.md` (timeline;
the decision log: P-D1 to P-D12 taken without the owner),
`docs/open-points.md` (the owner's multisample question closed; the
accumulation buffer's stays), `docs/roadmap.md` item 2,
`tab32/README.md` where it says what the tab's FSAA does to OpenGL.
Handovers in `tmp/gl-msaa/<wp>/HANDOVER.md`; the executed plan moves
unchanged to `docs/history/plans/`.

## 5. Tests

As before: every scene passes gl-ref (at 4x and 8x; 2x has no Mesa
configuration) before the card, or prints a reasoned `known`; the rows
wait in `pending[]` and `pending_pfs[]` until their tests pass on the
card and in the guest.

| Package | Scenes (group `msaa`, `gl/tests/scenes_msaa.c`) | Host test | Rows |
| --- | --- | --- | --- |
| WP0 | every group in gl-ref's 4x and 8x objects with the per-sample models | `test_gl_table` (the WGL string), `test_gl_fsaa` (`gls.pos`) | none |
| WP1 | none (the guest cases of section 4) | `test_gl_pf` | `WGL_ARB_extensions_string`, `WGL_EXT_extensions_string`, `WGL_ARB_pixel_format` (with the three plain formats) |
| WP2 | `buffers` (the two queries in every configuration), `enable` (off: whole pixels by the centre rule; on: edges per sample), `toggle` (on and off between draws of one frame), `coverage` (values 0, k/N, 1 on interior pixels: k of N samples), `coverage-invert`, `coverage-off` (no effect with `GL_MULTISAMPLE` off), `alpha-coverage` (an alpha ramp: monotone, none at 0 and all at 1, each region's mean within 1/N of alpha), `alpha-one` (the written alpha 1, read through destination alpha at 32 bpp), `alpha-off` (no effect with multisample off), `smooth` (smoothing ignored while in effect, taken with it off), `points`, `lines`, `clear` (the coverage mask does not reach `glClear`), `read` (colour, depth, stencil), `copypix`, `copytex`, `drawpix` (every sample), `attrib` (`GL_MULTISAMPLE_BIT` brings the hardware state back), `list` (`glSampleCoverage` compiled), `wins` (a 2x format under the tab's 8x: 2 samples) | `test_gl_fsaa` (the methods each state sends over the fake, the clear's mask, the fallback through `gl_os.vram_free`), `test_gl_attrib` | the nine formats, `WGL_ARB_multisample`, `GL_ARB_multisample` |

**gltest** adds `wgl:*` and `msaa:N` (section 4); `getproc` adds the
five WGL names and `glSampleCoverageARB` by their rows.

**Applications** (the VM only; a pass as in the S3TC plan, and with
`GlLog` = 1 the format each program sets):

| Program | Run | Looks at |
| --- | --- | --- |
| NeHe lesson 46 | windowed; its key toggles `GL_MULTISAMPLE` (nvagent's input) | the names asked; the format it sets (a 4x one); edges antialiased in `capshot.py`'s picture, aliased after the toggle; the frame time at 1x and 4x (A7) |
| Serious Sam TFE and TSE demos | a level (regression; the engine's multisample path is the 3dfx T-buffer, WP0's reading) | no format with samples chosen, the picture, the frame rate |
| Soldier of Fortune II demo | its multisample setting (WP0), `+map demo_col3` | "...using GL_ARB_multisample", the format, the picture |
| `gldemo ms=4`, windowed and full screen | as `docs/testing.md` 3.2 | its marks, the swap's timing |
| Every program of the GL 1.3 regression set, NeHe lessons 1-48 | as `docs/history/plans/gl13-plan.md` section 5 | **the format each sets is the one it set before** (the ICD's log); the Quake III-engine games count nine more formats ("PFDs found"); frame rates within the noise; with the tab at 4x the forced runs as before |

## 6. Packages, files, order

Run **sequentially**, in this order; each is one agent in its own
worktree and branch off `gl-msaa`. Sizes as in the S3TC plan (S below
500 lines, M 500 to 1200, L above). Opus implements every package;
"higher" is the agent's reasoning effort one step above the default.

| # | WP | Owns | Size | Implements | Reviews |
| --- | --- | --- | --- | --- | --- |
| 1 | WP0 foundation, reading, gl-ref's objects | section 3; afterwards the lead owns `gl_int.h`, `gl_drv.h`, `gl/wgl.h`, `gl/gen/*`, `caps.c`, Makefiles, `scenes.c`, `scenes_int.h`, `scenes.h`, `tools/linux/gl-ref` | M | Opus | lead |
| 2 | WP1 pixel formats and WGL | `gl/pf.c`, `test_gl_pf.c`, `gl32/wgl.c`, `gl32/icd.c`, `gl32/Makefile`, gltest's `pf` and `wgl`, gldemo | M | Opus | Opus, higher |
| 3 | WP2 multisampled drawables and the state | `gl/fb.c`, `hwstate.c`, `state.c`, `get.c`, `clear.c`, `gl/tests/fake.[ch]`, `test_gl_fsaa.c`, `scenes_msaa.c`, gl-gpu's configurations and probe, gltest's `msaa` windows and `wgl:set` | L | Opus, higher | Opus, higher |
| 4 | MV | the rows (WP1's after WP1, the rest after WP2) and the application runs | - | lead | - |
| 5 | WPD | every `*.md`; the plan moves to `docs/history/plans/` | M | Opus | lead |

Higher effort goes to WP2 (state that hides behind passing tests: which
mask reaches which draw, and when) and to the reviews of the matching
rules (WP1) against `WGL_ARB_pixel_format`'s text. A card defect the fake
does not predict goes to a fresh agent with the probe's output, not to
more card sessions by the same one. Hunks in files a package does not
own go through the lead as in the S3TC plan.

## 7. Integration, review, test

As `docs/history/plans/s3tc-plan.md` section 7, with `gl-msaa`, worktree
branches `gl-msaa-<wp>`, commits `gl-msaa: <wp>: ...` and output under
`tmp/gl-msaa/<wp>/`. In addition:

- the guest cases of a pending pixel format or WGL row run on a build
  that carries the row (gl32 has no `GL_OPT_EXT_TEST`), prepared apart;
- the whole `gl-gpu` includes the seven multisample configurations from
  WP2 on, and `make gl-ref-check` the two multisample objects from WP0
  on;
- the VM runs are made at 32 and 16 bpp, and once with the tab's FSAA at
  4x.

At the end `tmp/gl-msaa/REPORT.md` for the owner. Nothing is pushed.

## 8. Measurements

A1-A7 on the card (the probe or a scene, recorded in `docs/hw/3d.md`),
A8 in the guest (`docs/ddi/runtime.md` 15a):

| # | Question | If the answer is no |
| --- | --- | --- |
| A1 | `MULTISAMPLE_CTRL` bit 0 (alpha to coverage): how many and which samples an alpha covers at 2x, 4x, 8x, whether it dithers across pixels, that it ANDs with `MSAA_MASK` | the enable is kept without effect, logged once a context (P5); the pixel programs of this generation cannot write a coverage mask, so there is no software path; the owner decides |
| A2 | bit 4 (alpha to one): the written alpha 1, coverage still from the fragment's alpha | as A1 (P5) |
| A3 | `MSAA_MASK` from P-D8's masks on interior pixels, inverted, and with alpha to coverage | a defect: `MSAA_MASK` is measured (bit n, sample n) |
| A4 | `MULTISAMPLE_ENABLE` and `MSAA_MASK` changed between two draws of one batch take effect at the second | a `GRAPH_SERIALIZE` before the change, measured again |
| A5 | point, line and polygon smoothing on a multisampled buffer with `MULTISAMPLE_ENABLE` 0: what the samples get | the scene's model follows the card where GL leaves it open (each sample the pixel's smoothed value is GL's) |
| A6 | points by the OGL rule with `MULTISAMPLE_ENABLE` 0 on a multisampled buffer: whole pixels by the centre rule | the D3D rule with the enable 0, measured again |
| A7 | the resolve and the swap with a format's samples cost what forced FSAA's do (0.45, 0.71, 1.86 ms at 1024x768) | recorded |
| A8 | `OPENGL32.DLL` with twelve ICD formats: `DescribePixelFormat`'s count (36), `ChoosePixelFormat`'s picks (1 and 3 for the requests of 15a), `SetPixelFormat` of 4 to 12 reaching `DrvSetPixelFormat` with that number, `wglCreateContext` on such a window, `wglGetProcAddress` with no context current, a generic window's format kept | a format 4 to 12 picked by `ChoosePixelFormat`: the formats with samples are counted only once the process has asked `DrvGetProcAddress` for `wglChoosePixelFormatARB` or `wglGetPixelFormatAttrib*ARB` (`OPENGL32.DLL` asks the count before every pixel-format call), measured again; `SetPixelFormat` not reaching the ICD for them: the nine formats are not offered and the owner decides |

## 9. Exit criteria

**`WGL_ARB_extensions_string`, `WGL_EXT_extensions_string` and
`WGL_ARB_pixel_format` may be reported** (with the three plain formats)
when WP0 and WP1 are merged; `make test` passes with `test_gl_pf`;
`gltest` whole with `pf`, `wgl:strings`, `wgl:attribs`, `wgl:choose`
and `wgl:flow` passes at 32 and 16 bpp on a build that carries the rows;
`make hw-test` and `tools/vm/gates.sh` pass there; the regression
programs set the formats they set before.

**The nine formats with samples, `WGL_ARB_multisample` and
`GL_ARB_multisample` may be reported** when, in addition, WP2 is merged;
`make gl-ref-check` passes with the `msaa` group at 4x and 8x; the whole
`gl-gpu` run passes in every configuration (the three buffer
configurations, forced FSAA 2x/4x/8x, the seven multisample ones,
`GlClampSpec`, forced anisotropy), 0 failures, with A1-A7 recorded;
`gltest` whole, `msaa:2`, `msaa:4`, `msaa:8`, `wgl:set` and
`fsaa:forced` pass at 32 and 16 bpp on a build that carries the rows,
with A8 recorded; `make hw-test` and `gates.sh` pass there; section 5's
runs show **no program setting a format with samples it did not ask
for**, and NeHe lesson 46 and Soldier of Fortune II drawing
antialiased through a format with samples. (Amended after WP0's reading:
the Serious Engine's only multisample path is the 3dfx T-buffer behind
`GL_3DFX_multisample`, so the Serious Sam demos are run as a regression
check and as a test shape for `wglChoosePixelFormatARB`, not as an exit
criterion.)

The formats land in one commit of `caps.c` alone, each name in its
own; a row whose criteria do not hold stays pending and the owner
decides.

## 10. Risks and open questions

- **A program that picks a format with samples unasked** pays 2 to 8
  times the bandwidth and up to 198 MB a window. Mitigated by the order
  (P-D1), checked by A8 and the runs, with `GlMsFormats` and A8's
  fallback as the ways out.
- **`OPENGL32.DLL` with more ICD formats**: the generic formats move
  from 4-27 to 13-36; a test or tool that assumed the count is changed
  with WP1 (gltest's `pf` expects three driver formats; its `font` case
  finds the generic format by its flags and needs nothing).
- **WGL calls without a context** (P-D4): the functions use only the
  VxD and `SCREEN_GET`; a DC of another device (a printer's) answers
  no formats.
- **Alpha to coverage** is unmeasured (A1); a game that relies on it
  (none known) would see P5.
- **Memory**: an application's 8x drawable costs what forced 8x does;
  the fallback (P-D10) keeps a picture.
- **The extension string** reaches 571 bytes; within the S3TC plan's
  bound.
- **A context on windows of different formats**: the multisample state
  follows the bound drawable (`gl_fb_bind`); covered by `wins` and the
  configurations' order, a risk only in programs with several windows.
- **Decided without the owner, for review**: P-D1 to P-D12, the five
  rows and the WGL string, the switch's name and default.
- **Open for the owner**: whether formats with samples are offered by
  default (P-D1: on, `GlMsFormats` = 0 turns them off); whether the
  tab's forced FSAA should become visible to GL (P4: no); the
  accumulation buffer (E2, open since the GL 1.1 completion); whether
  `gl-msaa` is merged with the branches before it or after its own
  review.
