# gl/: the OpenGL implementation

`gl/` is nv50-legacy's OpenGL: a native OpenGL 1.4 fixed-function
implementation, complete with the exceptions of `design.md` section 12
(on branch `gl14`),
with S3TC texture compression and multisample pixel formats, with the
extensions Quake 2, the Quake III-engine games and the Unreal-engine
renderers use. It is portable C behind a narrow interface (`gl_drv.h`); the Windows shell `gl32/` makes it the
installable client driver `nv50gl.dll` that Windows 98's `OPENGL32.DLL`
loads, and `tools/linux/gl-gpu` runs it on the card from Linux. Every
draw runs a program pair from the shader compiler's fixed-function
generators. How it is built and why is `design.md`; the shell is
`gl32/README.md`; how games use it is `docs/compat.md`.

## What it implements

- **GL 1.4** with `GL_VERSION` "1.4.0 nv50-legacy <release>": what 1.4
  adds to the lists below: automatic mipmap generation, depth textures
  and the shadow compare, the blend colour, equations and separate
  factors, the squaring factors, the stencil wrap, the window position,
  multiple draws, point parameters, the secondary colour and the fog
  coordinate, mirrored repeat, the crossbar and the object's LOD bias;
  and four texture units. The 47 core entries of 1.4 are reached through
  `wglGetProcAddress`.
- **GL 1.3**: what 1.3
  adds to the lists below: the multitexture, cube-map, `GL_ADD` and
  combine features by version, `GL_DOT3_RGB`/`GL_DOT3_RGBA`,
  `GL_CLAMP_TO_BORDER`, the transpose matrices, the compressed-texture
  API (with S3TC's formats while its row is reported, below), the
  multisample state (with effect on a pixel format with samples,
  below), the cube-map proxy. The 46 core entries of 1.3 are reached through
  `wglGetProcAddress`.
- **Multisample pixel formats**: twelve pixel formats, the plain three
  and their twins with 2, 4 and 8 samples, found through
  `wglChoosePixelFormatARB` (`WGL_ARB_pixel_format`,
  `WGL_ARB_multisample`, `wglGetExtensionsStringARB`/`EXT`); on a format
  with samples `GL_SAMPLE_BUFFERS` 1, `GL_MULTISAMPLE`, alpha to
  coverage and to one and `glSampleCoverage` take effect
  (`GL_ARB_multisample`). The driver tab's forced FSAA stays below GL on
  the plain formats.
- **S3TC**: the four formats of `GL_EXT_texture_compression_s3tc` and
  `GL_S3_s3tc`'s four names on 2D textures and cube maps, by
  `glCompressedTexImage2D` and its sub-image call (raw blocks) and by
  `glTexImage2D`, `glCopyTexImage2D` and their sub-image calls (images
  encoded by the driver); `glGetCompressedTexImage`; the generic
  `GL_COMPRESSED_RGB` and `GL_COMPRESSED_RGBA` as RGB DXT1 and DXT5; the
  decode is the card's.
- **GL 1.2.1**: what 1.2 adds to the list below: 3D textures (`glTexImage3D`,
  `glTexSubImage3D`, `glCopyTexSubImage3D`, `GL_TEXTURE_WRAP_R`, the 3D
  proxy), the packed pixel types and the pixel store's image fields, the
  separate specular colour, `glDrawRangeElements` and its limits, BGRA
  formats, clamp to edge, the texture level of detail, normal rescaling
  and the aliased point and line ranges by version. The core entries of
  1.2 are reached through `wglGetProcAddress`.
- **GL 1.1**:
  immediate mode with every vertex, colour, texture coordinate and normal
  form; vertex arrays (`glDrawArrays`, `glDrawElements`,
  `glArrayElement`, `glInterleavedArrays`); the matrix stacks; the
  viewport, depth range, scissor; alpha, depth and stencil tests,
  blending, colour mask, culling, polygon mode and offset, flat and
  smooth shading, the 16-bpp dither; 2D textures by name with mipmaps,
  every filter, `GL_REPEAT` and `GL_CLAMP`, every GL 1.1 colour format
  and type, colour-index images, the five environment modes; 1D textures,
  `glCopyTexImage`/`glCopyTexSubImage` 1D and 2D, `glGetTexImage`,
  `glGetTexLevelParameter`, proxies, priorities; lighting and materials with
  colour material, two-sided lighting; positions of any w; texture
  coordinate generation and the texture matrix
  with projected coordinates; user clip planes; fog; the pixel store in
  both directions, pixel transfer and maps; `glReadPixels` of every
  format and type, stencil as `GL_BITMAP` among them; the raster
  position, `glBitmap`, `glDrawPixels`, `glCopyPixels`, `glPixelZoom`; `glGet*` and `glIsEnabled` (every name of GL
  1.1's state tables whose family is built), `glGetTexParameter`,
  `glGetTexEnv`, `glHint` (kept, not followed); display lists (every
  command 5.4 lets into a list, nested, shared by `DrvShareLists`); the
  attribute stacks, server and client, 16 deep; line and polygon
  stipples, logic operations, edge flags, point and line smoothing,
  `GL_POLYGON_SMOOTH`, points and lines wider than one pixel;
  evaluators (every 5.1 entry, on the CPU); selection and feedback (on
  the CPU, in every primitive type and feedback format).
- **Extensions**, each reported after its scene passed on the card and in
  the guest (`caps.c`, CLAUDE.md rule 1):

  | Extension | Scene |
  | --- | --- |
  | `WGL_EXT_swap_control` | `swap/interval` |
  | `GL_ARB_multitexture` (2 units) | `mtex` |
  | `GL_EXT_texture_env_add` | `envadd` |
  | `GL_EXT_compiled_vertex_array` | `cva` |
  | `GL_EXT_bgra` | `bgra` |
  | `GL_EXT_draw_range_elements` | `arrays/range` |
  | `GL_NV_fog_distance` | `fogdist` |
  | `GL_EXT_texture_filter_anisotropic` | `aniso` |
  | `GL_EXT_texture_env_combine`, `GL_ARB_texture_env_combine` | `combine` |
  | `GL_NV_texture_env_combine4` | `combine4` |
  | `GL_EXT_texture_lod_bias` | `lodbias` |
  | `GL_SGIS_texture_lod` | `texlod` |
  | `GL_EXT_texture_edge_clamp` | `edge` |
  | `GL_ARB_texture_cube_map` | `cube` |
  | `GL_EXT_rescale_normal` | `light/rescale` |
  | `GL_EXT_texture3D` | `tex3d` |
  | `GL_EXT_separate_specular_color` | `spec` |
  | `GL_ARB_texture_env_dot3` | `tex13/dot3-*` |
  | `GL_ARB_texture_border_clamp` | `tex13/border-*` |
  | `GL_ARB_texture_compression` | `s3tc/arb-names` |
  | `GL_EXT_texture_compression_s3tc` | `s3tc/formats` |
  | `GL_S3_s3tc` | `s3tc/s3-names` |
  | `WGL_ARB_extensions_string`, `WGL_EXT_extensions_string` (the WGL string only) | `wgl:strings` |
  | `WGL_ARB_pixel_format` (the WGL string only) | `wgl:attribs` |
  | `WGL_ARB_multisample` (the WGL string only) | `msaa/buffers` |
  | `GL_ARB_multisample` | `msaa/buffers` |
  | `GL_EXT_blend_color`, `GL_EXT_blend_minmax`, `GL_EXT_blend_subtract`, `GL_EXT_blend_func_separate`, `GL_NV_blend_square` | `blend14/color`, `/minmax`, `/subtract`, `/separate`, `/square` |
  | `GL_EXT_stencil_wrap` | `swrap` |
  | `GL_ARB_window_pos` | `wpos` |
  | `GL_EXT_multi_draw_arrays` | `mdraw` |
  | `GL_ARB_texture_mirrored_repeat` | `tex14/mirror` |
  | `GL_ARB_texture_env_crossbar` | `tex14/crossbar` |
  | `GL_ARB_point_parameters`, `GL_EXT_point_parameters` | `point14/atten` |
  | `GL_EXT_secondary_color` | `scolor/sum` |
  | `GL_EXT_fog_coord` | `fogcoord/coord` |
  | `GL_SGIS_generate_mipmap` | `genmip/2d` |
  | `GL_ARB_depth_texture` | `depthtex/sample` |
  | `GL_ARB_shadow` | `shadow/compare` |
  | `GL_SGIX_depth_texture`, `GL_SGIX_shadow` | `shadow/sgix` |

  `GL_IBM_texture_mirrored_repeat` (the same code as the ARB name) waits
  in `pending[]`: with it `GL_EXTENSIONS` would be 1015 bytes, over the
  999 bytes Unreal Tournament 436 and Deus Ex start with (`design.md` 7).

  The pixel formats are rows with their tests as well (`design.md` 9).

- **Limits**: `GL_MAX_MODELVIEW_STACK_DEPTH` 32, projection and texture
  stacks 2 (`xform/stacks`); `GL_MAX_VIEWPORT_DIMS` 8192
  (`xform/viewport-max`); `GL_MAX_TEXTURE_SIZE` 4096 (`tex/max-size`);
  `GL_POINT_SIZE_RANGE` 1 to 64, granularity 0.0625 (`wide/points`);
  `GL_LINE_WIDTH_RANGE` 1 to 10, granularity 0.125 (`wide/lines`);
  `GL_SUBPIXEL_BITS` 4 (`basic/centres`); `GL_MAX_TEXTURE_UNITS` 4
  (`tex4/units`; gl32's `GlTexUnits` can lower the count); `GL_MAX_CLIP_PLANES` 6 (`clip/six`);
  `GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16 (`aniso/max`);
  `GL_MAX_TEXTURE_LOD_BIAS_EXT` 15 (`lodbias/max`); `GL_MAX_LIGHTS` 8
  (`light/eight`); `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048
  (`cube/max-size`); `GL_MAX_LIST_NESTING` 64 (`lists/nesting`);
  `GL_MAX_ATTRIB_STACK_DEPTH` 16 (`attrib/depth`),
  `GL_MAX_CLIENT_ATTRIB_STACK_DEPTH` 16 (`attrib/client`);
  `GL_MAX_PIXEL_MAP_TABLE` 256 (`drawpix/maps`); `GL_MAX_EVAL_ORDER` 30
  (`eval/order-max`); `GL_MAX_NAME_STACK_DEPTH` 64 (`select/names`);
  at 1.2: `GL_MAX_3D_TEXTURE_SIZE` 512 (`tex3d/max-size`, also with
  `GL_EXT_texture3D`), `GL_MAX_ELEMENTS_VERTICES` 32768 and
  `GL_MAX_ELEMENTS_INDICES` 65536 (`core12/range-max`),
  `GL_ALIASED_POINT_SIZE_RANGE` 1 to 64 (`wide/points`),
  `GL_ALIASED_LINE_WIDTH_RANGE` 1 to 10 (`wide/lines`).
- **Exceptions** (`design.md` 12): colour index and the accumulation
  buffer are GL 1.1's behaviour for an RGBA context without them: no
  pixel format has either, the state is kept and `glGet` answers it,
  `glAccum` is `GL_INVALID_OPERATION`. Pixel rectangles are not
  textured by the program's units (D1), and their depth and stencil forms
  are written by the CPU without a colour fragment (D2). A texture
  border is accepted and its texels dropped (E4; X2 for 3D textures),
  and `GL_CLAMP_TO_BORDER` samples the border colour, not border texels
  (X5). GL 1.2's imaging subset is not offered but for GL 1.4's blend
  colour and equations (X1); the plain pixel
  formats have no multisample buffer, also under the tab's forced FSAA
  (X4 for them); S3TC is 2D only (1D, 3D and bordered
  images of an S3TC format are stored uncompressed).
- **Not implemented**: none of the 336 GL 1.1 entries and none of the
  core entries of 1.2 and 1.3; what departs from GL's letter is an
  exception or a deviation of `design.md` section 12.

**Entries** (`design.md` section 7): every one of the 336 entries, and
every core entry of 1.2 and 1.3 (`gen/glext.in`), has its `gli_`
function in the file of its family (the file table below) or derives
from one. An entry that is not built would call `gl_stub_hit`
(`GL_INVALID_OPERATION` and one log line a process); none does, `grep
-h 'gl_stub_hit(gl_entry_cur)' gl/*.c` finds nothing. What is still open
is in `docs/open-points.md`, "OpenGL".

## Files

| File | What |
| --- | --- |
| `gl_drv.h` | the interface a shell uses: open, contexts, drawables, make current, the table, extension lookup, present, wait, finish, swap interval, lost, `gl_drv_copy` for `DrvCopyContext` |
| `gl_os.h` | what gl/ needs from its host: memory, log, buffer objects, the channel and fences, time, the front present, the tab's forced anisotropy and FSAA, free VRAM, options |
| `gl_int.h` | internal structures: the screen, contexts, drawables, state (each field with its attribute group), texture objects, the vertex layouts, sizes and limits, the files' hooks (`design.md` 2) |
| `glapi.h` | GL 1.1 types and every GL 1.1 enum value (checked against Mesa's `GL/gl.h` by `make gen-check`) |
| `context.c` | the process's screen, contexts, drawables, the current context, kicks and fences, the vertex ring, the read-back buffer; the files' context init and fini, `gl_drv_share` |
| `state.c` | the state tracker: GL 1.1's per-fragment and rasterisation state with its initial values, the dirty groups; the stipples, `glLogicOp`, `glEdgeFlag` and their `glGet` values |
| `get.c` | `glGet*`: its own state, `caps.c`'s limits, then the files' getters |
| `caps.c` | what is reported, each row with its scene; the strings |
| `matrix.c` | the matrix stacks, user clip planes |
| `imm.c` | `glBegin`/`glEnd` and the current vertex attributes |
| `arrays.c` | vertex arrays and the locked arrays; `gl_arr_element` (one element as floats) |
| `draw.c` | the program cache, constants, the draw, the batch kick, edge-flag runs |
| `ffmap.c` | GL state into the fixed-function generators' state block and constants |
| `hwstate.c` | GL state into 3D-class methods (stipples, logic operation, smoothing among them) |
| `tex.c`, `tex_int.h` | texture objects, images, parameters, environments (combine), uploads through the pixel core, TIC/TSC entries, cube maps, 1D and 3D textures, proxies, borders (E4, X2), priorities and residency; GL 1.4's depth textures, their modes and the compare (`design.md` 5) |
| `light.c` | lighting state |
| `texgen.c` | texture coordinate generation state |
| `fb.c` | a drawable's buffers, forced FSAA, `glReadPixels`, rectangles read for `drawpix.c`, depth and stencil rectangles written by read-modify-write, the copy out |
| `clear.c` | `glClear`; under a partial stencil write mask its stencil part through a `meta.c` quad |
| `swtnl.c` | the CPU vertex pipeline: one vertex through transform, lighting of both faces, coordinate generation and the texture matrices; clipping of lines and polygons; window coordinates; facing (`design.md` 5); used by the raster position, selection and feedback |
| `list.c` | display lists: the namespaces, compiling (the hand-written savers), nodes in chunks, replay, `glCallList(s)`, nesting, sharing, the `GL_LIST_*` values (`design.md` 7) |
| `attrib.c`, `attrib.h` | the attribute stacks: `glPushAttrib`, `glPopAttrib`, `glPushClientAttrib`, `glPopClientAttrib`, their depths for `glGet`, `gl_drv_copy`; the field table that gives every field of the state block its group (`design.md` 7) |
| `pixel.c` | the pixel core: `glPixelStore`, `glPixelTransfer`, `glPixelMap*`, `glGetPixelMap*`, a rectangle's layout in client memory (GL 1.2's image fields too), unpack and pack of its rows with the transfer operations, GL 1.2's packed types (`design.md` 5) |
| `rpos.c` | the raster position: `glRasterPos` (every form derives from `glRasterPos4f`) through the CPU vertex pipeline, `GL_CURRENT_RASTER_*` |
| `drawpix.c` | `glBitmap`, `glDrawPixels`, `glCopyPixels`, `glPixelZoom` |
| `meta.c` | drawing quads in window coordinates through the context's own pipeline, for `drawpix.c` and `clear.c` |
| `teximage.c` | `glTexImage1D`, `glTexSubImage1D`, `glTexImage3D`, `glTexSubImage3D`, `glCopyTexImage1D/2D`, `glCopyTexSubImage1D/2D` (read-back and blit paths; a depth level from the depth buffer), `glCopyTexSubImage3D`, `glGetTexImage`, `glGetTexLevelParameter*` |
| `texcomp.c` | compressed textures: GL 1.3's entries, the generic formats, the format table (S3TC's eight rows, each in force with its `caps.c` row), the raw path and the encoding of images (`design.md` 5) |
| `genmip.c` | GL 1.4's automatic mipmap generation (`GL_GENERATE_MIPMAP`): the levels below the base level after every image command that changed it, by the 2D engine's bilinear blit or on the CPU (3D, luminance-alpha, S3TC) (`design.md` 5) |
| `eval.c` | evaluators on the CPU: `glMap*`, `glMapGrid*`, `glEvalCoord*`, `glEvalPoint*`, `glEvalMesh*`, `glGetMap*`, `GL_AUTO_NORMAL`, the grid values (`design.md` 5) |
| `select.c` | selection and feedback: `glRenderMode`, `glSelectBuffer`, `glFeedbackBuffer`, the name stack, `glPassThrough`, the draws, the raster position and the pixel commands in these modes (`design.md` 5) |
| `index.c` | colour index as an RGBA context keeps it (`design.md` 12): `glIndex` (every form derives from `glIndexf`), `glClearIndex`, `glIndexMask`, their `glGet` values |
| `accum.c` | the accumulation buffer as a context without one has it (`design.md` 12): `glAccum`, `glClearAccum`, `GL_ACCUM_*` |
| `pf.c`, `pf.h` | the pixel formats by their WGL attributes: count, descriptor, every `WGL_ARB_pixel_format` and `WGL_ARB_multisample` attribute, `wglChoosePixelFormatARB`'s matching and order (Mesa's) |
| `wgl.h` | `WGL_ARB_pixel_format`'s and `WGL_ARB_multisample`'s values (checked against Mesa's `wglext.h`) |
| `dxtc.c`, `dxtc.h` | the S3TC codec: the card's decode of DXT1/3/5 blocks and an integer-only encoder tuned to it (`design.md` 5) |
| `util.c` | log formatting, memory, errors, float maths (no C runtime) |
| `gen/` | `gl11.in` (the 336 entries in `GLDISPATCHTABLE` order), `gl_impl.in` (the entries with a `gli_` function, by file), `gl_list.in` (what each of them does in a display list), `glext.in` (extension entries and the core entries of 1.2 and 1.3, each with the extensions or versions it belongs to) and the generated `gl_entries.[ch]` and `gl_list.[ch]` (the generated savers and their replay) |
| `tests/` | host tests (`test_gl_*.c`), the table of GL 1.1's `glGet` names (`gettab.h`), the tests' S3TC reference decoder (`dxtref.[ch]`: the appendix's arithmetic and the card's measured decode), the fake channel (`fake.c`), the scenes: `scenes.c` with the model and judging helpers (`scenes_int.h`), and the files `scenes_<part>.c` of the GL 1.1 completion's parts (`design.md` 10); `scenes_texspeed.c` and `scenes_readspeed.c`, no scenes: the upload and read-back timings `gl-gpu texspeed`/`readspeed` and `gltest texspeed`/`readspeed` run (`design.md` 11) |

## Build

- `make` builds `build/libgl.a` with GCC, the host tests, `build/gl-gpu`
  and `build/gl-ref`. gl/ is not compiled with Open Watcom (CLAUDE.md
  rule 2 names `core/` and `shader/`).
- `make win98` builds nv50gl.dll from gl/, `gl32/`, `shader/` and
  `pushbuf/` with MinGW (`gl32/Makefile`).
- `make gen-gl` regenerates `gen/gl_entries.[ch]` and `gen/gl_list.[ch]`
  from the committed inputs (`tools/gen/gldispatch.py`); `make
  gen-stale` checks they match; `make gen-check` compares the table with Mesa's `gldrv.h` and ReactOS's
  `glfuncs.h`, the enums with Mesa's `GL/gl.h`, the extension entries
  with Mesa's `glext.h` (needs `ref/`).

## Test

| Check | Where | What |
| --- | --- | --- |
| `make test` | host | `tests/test_gl_*`: matrices, state and emitters, immediate mode, arrays and the vertex fetch, four texture units (`test_gl_tex4`), textures and their storage, environments and combine against references from the specifications, fog, lighting, coordinate generation, cube maps, LOD, anisotropy, read-back, forced FSAA, transparency antialiasing's methods (`test_gl_taa`), the swap's bookkeeping, statistics, the generated table and the strings, the float maths, the CPU vertex pipeline against the generated vertex program in the interpreter, every `glGet`/`glIsEnabled` name of GL 1.1's state tables (`tests/gettab.h`), the pixel core against a reference from 3.6 and 4.3.2, the attribute stacks (every state field in exactly one group), the texture image commands by both copy paths, the rasterisation methods, selection and feedback, display lists (the encoding, every generated saver's round trip, names, nesting, images, arrays, sharing, memory), evaluators against de Casteljau; `test_gl_scenes` runs every scene over the fake channel without a GL error |
| `make gl-ref-check` | host | the scenes on the host's Mesa (llvmpipe), a check of the scenes' own models |
| `make hw-test` | the card | `build/gl-gpu`: every scene group in three buffer configurations, under forced FSAA 2x/4x/8x, on the multisample pixel formats, `GlClampSpec`, forced anisotropy, two texture units (`GlTexUnits` 2), and the alpha-test groups under transparency antialiasing |
| `gltest` | the guest | the scenes through `OPENGL32.DLL` and the ICD, plus the WGL cases (`tools/win98/gltest`, `docs/testing.md`) |

The scenes (`tests/scenes.c` and `tests/scenes_*.c`, 528 scenes in 74
groups, among them `basic`, `xform`, `raster`, `read`, `tex`, `arrays`, `cva`,
`mtex`, `envadd`, `clip`, `stencil`, `bgra`, `lists`, `compat`, `fog`,
`fogdist`, `aniso`, `combine`, `combine4`, `lodbias`, `texlod`, `edge`,
`light`, `material`, `texgen`, `texmat`, `cube`, `swap`, `fsaa`,
`index`, `accum`, `eval`, `attrib`, `pixstore`, `rpos`, `bitmap`, `drawpix`, `copypix`, `zsrect`, `tex1d`, `copytex`, `getteximage`, `texlevel`, `proxy`, `texborder`, `texindex`, `stipple`, `logicop`, `edgeflag`, `wide`, `select`, `feedback`, `packed`, `tex3d`, `spec`, `core12`, `core13`, `tex13`, `s3tc`, `msaa`, `tex4` (four texture units), `taa` (transparency antialiasing)) draw
through the GL API only and judge their read-back against pictures they
compute from GL's rules.

## How caps follow tests

An extension, a pixel format or a limit is reported only when the scene
its `caps.c` row names passes on the card and in the guest (CLAUDE.md
rule 1). How a row lands (`pending[]`, `GL_OPT_EXT_TEST`, the move into
`exts[]` or `limits[]` in a commit of `caps.c` alone) and the pixel
formats: `design.md` section 9.
