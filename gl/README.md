# gl/: the OpenGL implementation

`gl/` is W98NV50's OpenGL: a native OpenGL 1.4 fixed-function
implementation, complete with the exceptions of `design.md` section 12,
with S3TC texture compression and multisample pixel formats, with the
extensions Quake 2, the Quake III-engine games and the Unreal-engine
renderers use. It is portable C behind a narrow interface (`gl_drv.h`). The Windows shell `gl32/` makes it the
installable client driver `nv50gl.dll` that Windows 98's `OPENGL32.DLL`
loads, and `tools/linux/gl-gpu` runs it on the card from Linux. Every
draw runs a program pair from the shader compiler's fixed-function
generators. How it is built and why is `design.md`. The shell is
`gl32/README.md`. How games use it is `docs/software.md`.

## What it implements

- **The version**: OpenGL 1.4, `GL_VERSION` "1.4.0 W98NV50
  <release>", every feature of GL 1.1 to 1.4 with the exceptions below
  (`design.md` section 12). The core entries of 1.2, the 46 of 1.3 and
  the 47 of 1.4 are reached through `wglGetProcAddress`. In the lists
  below a feature that came after GL 1.1 names its version.
- **Later versions**: a later GL version is taken up only when the
  previous one is complete, and only if games or the driver gain from
  it. OpenGL 1.5 is possible under that rule. Not planned: OpenGL 2.0
  and later, GLSL, vertex and fragment program extensions, and Mesa as
  the implementation. The extensions that are not offered are listed in
  `design.md` section 9.
- **Geometry**: immediate mode with every vertex, colour, texture
  coordinate and normal form. Vertex arrays (`glDrawArrays`,
  `glDrawElements`, `glArrayElement`, `glInterleavedArrays`). The matrix
  stacks. The viewport, depth range. Culling, polygon mode and offset,
  flat and smooth shading. Lighting and materials with colour material,
  two-sided lighting. Positions of any w. Texture coordinate generation
  and the texture matrix with projected coordinates. User clip planes.
  Edge flags. Evaluators (every 5.1 entry, on the CPU). GL 1.2:
  `glDrawRangeElements` and its limits, the separate specular colour,
  normal rescaling. GL 1.3: the transpose matrices. GL 1.4: the window
  position, multiple draws, point parameters, the secondary colour and
  the fog coordinate.
- **Textures**: 2D textures by name with mipmaps, every filter,
  `GL_REPEAT` and `GL_CLAMP`, every GL 1.1 colour format and type,
  colour-index images, the five environment modes. 1D textures,
  `glCopyTexImage`/`glCopyTexSubImage` 1D and 2D, `glGetTexImage`,
  `glGetTexLevelParameter`, proxies, priorities. GL 1.2: 3D textures
  (`glTexImage3D`, `glTexSubImage3D`, `glCopyTexSubImage3D`,
  `GL_TEXTURE_WRAP_R`, the 3D proxy), BGRA formats, clamp to edge, the
  texture level of detail. GL 1.3: the multitexture, cube-map, `GL_ADD`
  and combine features by version, `GL_DOT3_RGB`/`GL_DOT3_RGBA`,
  `GL_CLAMP_TO_BORDER`, the compressed-texture API (with S3TC's formats
  while its row is reported), the cube-map proxy. GL 1.4: automatic
  mipmap generation, depth textures and the shadow compare, mirrored
  repeat, the crossbar and the object's LOD bias, and four texture
  units.
- **S3TC**: the four formats of `GL_EXT_texture_compression_s3tc` and
  `GL_S3_s3tc`'s four names on 2D textures and cube maps, by
  `glCompressedTexImage2D` and its sub-image call (raw blocks) and by
  `glTexImage2D`, `glCopyTexImage2D` and their sub-image calls (images
  encoded by the driver). `glGetCompressedTexImage`. The generic
  `GL_COMPRESSED_RGB` and `GL_COMPRESSED_RGBA` as RGB DXT1 and DXT5. The
  decode is the card's.
- **Pixels**: the pixel store in both directions, pixel transfer and
  maps. `glReadPixels` of every format and type, stencil as `GL_BITMAP`
  among them. The raster position, `glBitmap`, `glDrawPixels`,
  `glCopyPixels`, `glPixelZoom`. GL 1.2: the packed pixel types and the
  pixel store's image fields.
- **Fragments**: scissor, alpha, depth and stencil tests, blending,
  colour mask, the 16-bpp dither, fog, line and polygon stipples, logic
  operations, point and line smoothing, `GL_POLYGON_SMOOTH`, points and
  lines wider than one pixel. GL 1.2: the aliased point and line ranges
  by version. GL 1.3: the multisample state (with effect on a pixel
  format with samples). GL 1.4: the blend colour, equations and separate
  factors, the squaring factors, the stencil wrap.
- **State and queries**: `glGet*` and `glIsEnabled` (every name of GL
  1.1's state tables whose family is built), `glGetTexParameter`,
  `glGetTexEnv`, `glHint` (kept, not followed). Display lists (every
  command 5.4 lets into a list, nested, shared by `DrvShareLists`). The
  attribute stacks, server and client, 16 deep. Selection and feedback
  (on the CPU, in every primitive type and feedback format).
- **WGL and the pixel formats**: twelve pixel formats, the plain three
  and their twins with 2, 4 and 8 samples, found through
  `wglChoosePixelFormatARB` (`WGL_ARB_pixel_format`,
  `WGL_ARB_multisample`, `wglGetExtensionsStringARB`/`EXT`). On a format
  with samples `GL_SAMPLE_BUFFERS` 1, `GL_MULTISAMPLE`, alpha to
  coverage and to one and `glSampleCoverage` take effect
  (`GL_ARB_multisample`). The driver tab's forced FSAA stays below GL on
  the plain formats.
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
  | `GL_EXT_paletted_texture` (unless `PalTextures` = 0) | `paltex` |
  | `GL_EXT_shared_texture_palette` (unless `PalTextures` = 0) | `shpal` |

  `GL_IBM_texture_mirrored_repeat` (the same code as the ARB name) waits
  in `pending[]`: with it `GL_EXTENSIONS` would be 1015 bytes, over the
  999 bytes Unreal Tournament 436 and Deus Ex start with (`design.md` 7).
  The paletted rows are in force unless the switch `PalTextures` is 0
  (`design.md` 8), and while they are named, `GL_NV_blend_square`,
  `GL_ARB_window_pos` and `GL_SGIS_texture_lod` leave the string (`design.md` 7).

  The pixel formats are rows with their tests as well (`design.md` 9).

- **Limits**: `GL_MAX_MODELVIEW_STACK_DEPTH` 32, projection and texture
  stacks 2 (`xform/stacks`), `GL_MAX_VIEWPORT_DIMS` 8192
  (`xform/viewport-max`). `GL_MAX_TEXTURE_SIZE` 4096 (`tex/max-size`).
  `GL_POINT_SIZE_RANGE` 1 to 64, granularity 0.0625 (`wide/points`).
  `GL_LINE_WIDTH_RANGE` 1 to 10, granularity 0.125 (`wide/lines`).
  `GL_SUBPIXEL_BITS` 4 (`basic/centres`). `GL_MAX_TEXTURE_UNITS` 4
  (`tex4/units`, gl32's `GlTexUnits` can lower the count). `GL_MAX_CLIP_PLANES` 6 (`clip/six`).
  `GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16 (`aniso/max`).
  `GL_MAX_TEXTURE_LOD_BIAS_EXT` 15 (`lodbias/max`). `GL_MAX_LIGHTS` 8
  (`light/eight`). `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048
  (`cube/max-size`). `GL_MAX_LIST_NESTING` 64 (`lists/nesting`).
  `GL_MAX_ATTRIB_STACK_DEPTH` 16 (`attrib/depth`),
  `GL_MAX_CLIENT_ATTRIB_STACK_DEPTH` 16 (`attrib/client`).
  `GL_MAX_PIXEL_MAP_TABLE` 256 (`drawpix/maps`). `GL_MAX_EVAL_ORDER` 30
  (`eval/order-max`). `GL_MAX_NAME_STACK_DEPTH` 64 (`select/names`).
  At 1.2: `GL_MAX_3D_TEXTURE_SIZE` 512 (`tex3d/max-size`, also with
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
  border is accepted and its texels dropped (E4, X2 for 3D textures),
  and `GL_CLAMP_TO_BORDER` samples the border colour, not border texels
  (X5). GL 1.2's imaging subset is not offered but for GL 1.4's blend
  colour and equations (X1). The plain pixel
  formats have no multisample buffer, also under the tab's forced FSAA
  (X4 for them). S3TC is 2D only (1D, 3D and bordered
  images of an S3TC format are stored uncompressed).
- **Not implemented**: none of the 336 GL 1.1 entries and none of the
  core entries of 1.2 and 1.3. What departs from GL's letter is an
  exception or a deviation of `design.md` section 12.

**Entries** (`design.md` section 7): every one of the 336 entries, and
every core entry of 1.2 and 1.3 (`gen/glext.in`), has its `gli_`
function in the file of its family (the file table below) or derives
from one. An entry that is not built would call `gl_stub_hit`
(`GL_INVALID_OPERATION` and one log line a process). None does, `grep
-h 'gl_stub_hit(gl_entry_cur)' gl/*.c` finds nothing. What is open
is in `docs/open-points.md`, "OpenGL".

## Files

| File | What |
| --- | --- |
| `gl_drv.h` | the interface a shell uses: open, contexts, drawables, make current, the table, extension lookup, present, wait, finish, swap interval, lost, `gl_drv_copy` for `DrvCopyContext` |
| `gl_os.h` | what gl/ needs from its host: memory, log, buffer objects, the channel and fences, time, the front present, the tab's forced anisotropy and FSAA, free VRAM, options |
| `gl_int.h` | internal structures: the screen, contexts, drawables, state (each field with its attribute group), texture objects, the vertex layouts, sizes and limits, the files' hooks (`design.md` 2) |
| `glapi.h` | GL 1.1 types and every GL 1.1 enum value (checked against Mesa's `GL/gl.h` by `make gen-check`) |
| `context.c` | the process's screen, contexts, drawables, the current context, kicks and fences, the vertex ring, the read-back buffer. The files' context init and fini, `gl_drv_share` |
| `state.c` | the state tracker: GL 1.1's per-fragment and rasterisation state with its initial values, the dirty groups. The stipples, `glLogicOp`, `glEdgeFlag` and their `glGet` values |
| `get.c` | `glGet*`: its own state, `caps.c`'s limits, then the files' getters |
| `caps.c` | what is reported, each row with its scene. The strings |
| `matrix.c` | the matrix stacks, user clip planes |
| `imm.c` | `glBegin`/`glEnd` and the current vertex attributes |
| `arrays.c` | vertex arrays and the locked arrays. `gl_arr_element` (one element as floats) |
| `draw.c` | the program cache, constants, the draw, the batch kick, edge-flag runs |
| `ffmap.c` | GL state into the fixed-function generators' state block and constants |
| `hwstate.c` | GL state into 3D-class methods (stipples, logic operation, smoothing among them) |
| `pal.c` | 8-bit paletted textures (`GL_EXT_paletted_texture`, `GL_EXT_shared_texture_palette`): the colour tables and their queries, the indices of colour index levels, their conversion into the chain through `pushbuf/g3d_pal.c` (`design.md` 5) |
| `tex.c`, `tex_int.h` | texture objects, images, parameters, environments (combine), uploads through the pixel core, TIC/TSC entries, cube maps, 1D and 3D textures, proxies, borders (E4, X2), priorities and residency. GL 1.4's depth textures, their modes and the compare (`design.md` 5) |
| `light.c` | lighting state |
| `texgen.c` | texture coordinate generation state |
| `fb.c` | a drawable's buffers, forced FSAA, `glReadPixels`, rectangles read for `drawpix.c`, depth and stencil rectangles written by read-modify-write, the copy out |
| `clear.c` | `glClear`. Under a partial stencil write mask its stencil part through a `meta.c` quad |
| `swtnl.c` | the CPU vertex pipeline: one vertex through transform, lighting of both faces, coordinate generation and the texture matrices. Clipping of lines and polygons. Window coordinates. Facing (`design.md` 5). Used by the raster position, selection and feedback |
| `list.c` | display lists: the namespaces, compiling (the hand-written savers), nodes in chunks, replay, `glCallList(s)`, nesting, sharing, the `GL_LIST_*` values (`design.md` 7) |
| `attrib.c`, `attrib.h` | the attribute stacks: `glPushAttrib`, `glPopAttrib`, `glPushClientAttrib`, `glPopClientAttrib`, their depths for `glGet`, `gl_drv_copy`. The field table that gives every field of the state block its group (`design.md` 7) |
| `pixel.c` | the pixel core: `glPixelStore`, `glPixelTransfer`, `glPixelMap*`, `glGetPixelMap*`, a rectangle's layout in client memory (GL 1.2's image fields too), unpack and pack of its rows with the transfer operations, GL 1.2's packed types (`design.md` 5) |
| `rpos.c` | the raster position: `glRasterPos` (every form derives from `glRasterPos4f`) through the CPU vertex pipeline, `GL_CURRENT_RASTER_*` |
| `drawpix.c` | `glBitmap`, `glDrawPixels`, `glCopyPixels`, `glPixelZoom` |
| `meta.c` | drawing quads in window coordinates through the context's own pipeline, for `drawpix.c` and `clear.c` |
| `teximage.c` | `glTexImage1D`, `glTexSubImage1D`, `glTexImage3D`, `glTexSubImage3D`, `glCopyTexImage1D/2D`, `glCopyTexSubImage1D/2D` (read-back and blit paths, a depth level from the depth buffer), `glCopyTexSubImage3D`, `glGetTexImage`, `glGetTexLevelParameter*` |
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
| `tests/` | host tests (`test_gl_*.c`), the table of GL 1.1's `glGet` names (`gettab.h`), the tests' S3TC reference decoder (`dxtref.[ch]`: the appendix's arithmetic and the card's measured decode), the fake channel (`fake.c`), the scenes: `scenes.c` with the model and judging helpers (`scenes_int.h`), and the files `scenes_<part>.c` of the GL 1.1 completion's parts (`design.md` 10). `scenes_texspeed.c` and `scenes_readspeed.c`, no scenes: the upload and read-back timings `gl-gpu texspeed`/`readspeed` and `gltest texspeed`/`readspeed` run (`design.md` 11) |

## Build

- `make` builds `build/libgl.a` with GCC, the host tests, `build/gl-gpu`
  and `build/gl-ref`. gl/ is not compiled with Open Watcom (CLAUDE.md
  rule 2 names `core/` and `shader/`).
- `make win98` builds nv50gl.dll from gl/, `gl32/`, `shader/` and
  `pushbuf/` with MinGW (`gl32/Makefile`).
- `make gen-gl` regenerates `gen/gl_entries.[ch]` and `gen/gl_list.[ch]`
  from the committed inputs (`tools/gen/gldispatch.py`). `make
  gen-stale` checks they match. `make gen-check` compares the table with Mesa's `gldrv.h` and ReactOS's
  `glfuncs.h`, the enums with Mesa's `GL/gl.h`, the extension entries
  with Mesa's `glext.h` (needs `ref/`).

## Test

| Check | Where | What |
| --- | --- | --- |
| `make test` | host | `tests/test_gl_*` over the fake channel `tests/fake.c`, each described in "The host tests" below. `test_gl_scenes` runs every scene over the fake channel without a GL error |
| `make gl-ref-check` | host | the scenes on the host's Mesa (llvmpipe), a check of the scenes' own models |
| `make hw-test` | the card | `build/gl-gpu`: every scene group in three buffer configurations, under forced FSAA 2x/4x/8x, on the multisample pixel formats, `GlClampSpec`, forced anisotropy, two texture units (`GlTexUnits` 2), and the alpha-test groups under transparency antialiasing |
| `gltest` | the guest | the scenes through `OPENGL32.DLL` and the ICD, plus the WGL cases (`tools/win98/gltest`, `docs/testing.md`) |

The scenes (`tests/scenes.c` and `tests/scenes_*.c`, 549 scenes in 77
groups, among them `basic`, `xform`, `raster`, `read`, `tex`, `arrays`, `cva`,
`mtex`, `envadd`, `clip`, `stencil`, `bgra`, `lists`, `compat`, `fog`,
`fogdist`, `aniso`, `combine`, `combine4`, `lodbias`, `texlod`, `edge`,
`light`, `material`, `texgen`, `texmat`, `cube`, `swap`, `fsaa`,
`index`, `accum`, `eval`, `attrib`, `pixstore`, `rpos`, `bitmap`, `drawpix`, `copypix`, `zsrect`, `tex1d`, `copytex`, `getteximage`, `texlevel`, `proxy`, `texborder`, `texindex`, `deftex`, `stipple`, `logicop`, `edgeflag`, `wide`, `select`, `feedback`, `packed`, `tex3d`, `spec`, `core12`, `core13`, `tex13`, `s3tc`, `msaa`, `tex4` (four texture units), `taa` (transparency antialiasing), `paltex`, `shpal` (paletted textures)) draw
through the GL API only and judge their read-back against pictures they
compute from GL's rules.

### The host tests

- **the OpenGL driver** (`gl/tests/`), over `fake.c`, an OS layer
  whose channel decodes every submission, carries out the 3D clears
  and the 2D blits on the buffers (pitch-linear, or block-linear in
  every tile mode, 1, 2 or 4 bytes a pixel, a slice of a 3D level
  included), M2MF's copies with POSITION_Z, every draw's vertex
  fetch (what each attribute delivers for each vertex), clears every
  sample of a multisampled target and the 2D engine's bilinear
  resolve: `test_gl_dxtc` (the S3TC codec against
  `gl/tests/dxtref.c`: the decoder on the documented cases and 10^5
  random blocks a format, the encoder's exactness on solid and
  two-colour blocks, its bounds on gradients, noise and partial
  blocks, determinism, the speed printed), `test_gl_dxtref` (the
  tests' reference decoder, the appendix's arithmetic and the card's
  measured decode, on the documented values), `test_gl_util` (the log formatter, sqrt, sin/cos and
  `gl_powf` without libm against libm), `test_gl_table` (the
  generated table against `gl/gen/gl11.in`, the stubs' error and log
  line, the strings, the log line of the first GL error of an entry),
  `test_gl_state` (initial values and errors through glGet, every
  emitter's methods, the stipple, logic operation, edge-flag and
  smoothing methods among them, context and drawable switches, glHint's log
  line), `test_gl_matrix` (the matrix entries against GL's formulas, GL 1.3's transposes,
  the stacks, the fixed-function vertex program in the interpreter),
  `test_gl_imm` (immediate mode for all ten primitive types, the ring
  layout, ffmap's keys), `test_gl_read` (glReadPixels in every colour
  format and type under the whole pack state and the transfer
  operations at BGRA8 and B5G6R5, depth and stencil, stencil as
  GL_BITMAP, the copy out, with the read-back buffer in system memory
  and without one), `test_gl_pixel` (the pixel core against a
  reference written from 3.6 and 4.3.2: the layout, every format and
  type both ways, the transfer operations and maps, the raster
  position, glBitmap, glDrawPixels, glCopyPixels and the depth and
  stencil rectangles over the fake channel, GL 1.2's packed types
  against a reference from tables 3.8-3.12, the image fields, the
  float parameters' rounding), `test_gl_attrib` (the
  field table against `struct gl_state`, every field and enable back
  from its own group's pop only, the stacks' limits and errors, the
  texture units, colour material, the methods sent again after a pop,
  the client stack, gl_drv_copy), `test_gl_teximage` (a picture in
  the colour buffer through glCopyTex* into the six storages at 32 and
  16 bpp by both paths, levels, sub-images, clipping by the drawable,
  1D, borders, glGetTexImage's formats, types and alignment,
  glGetTexLevelParameter, proxies, priorities, residency, the 1D
  enable, the 3D commands over the fake's 3D layout, their sizes,
  levels and errors, GL 1.3's generic compressed formats, the
  compressed commands' errors and queries, S3TC: the blocks in the
  fake's layout to 1x1, sub-images, both read-backs against
  `dxtref`, the level parameters, proxies, cube faces, the S3 names,
  1D/3D/bordered images stored as their base format, a list, the ARB
  names, the encoder's path and every error, GL 1.4's generated
  mipmaps after a sub-image over its footprint byte for byte the
  whole chain's in LA8, 3D, every S3TC storage, bordered images and
  cube faces, after every command that drops or outdates a face's
  record, the counts in `gl/design.md` 10), `test_gl_scenes`
  (every card scene through gl/ without a GL error, `core12/version`,
  `core13/version`, `core14/version` and `core14/get-all` also with
  every extension row off, `GL_OPT_CORE_ONLY`), `test_gl_tex` (texture names, every
  storage format from every client format and type, the unpack store
  and transfer through the pixel core, colour-index images, 1D
  textures, proxies, borders, sub-images, completeness, the
  environment's five modes on six base formats against GL 1.1's table
  3.11, the TIC/TSC entries, GL 1.3's `GL_CLAMP_TO_BORDER` with the
  border words of all six storages,
  `GL_CLAMP` with and without `GL_OPT_CLAMP_SPEC`, the TIC cache going
  round its 2048 entries, deferred frees, `gl_drv_share`, BGR/BGRA
  texels), `test_gl_arrays` (every array format and type of GL 1.1 by
  `glDrawArrays`, `glDrawElements` of the three index types and
  `glDrawRangeElements` against 2.8 and table 2.6,
  `glInterleavedArrays`, `glArrayElement`, the locked copies of
  `GL_EXT_compiled_vertex_array`, draws too large for the ring, the
  kick after `GL_KICK_WORDS`), `test_gl_mtex` (each texture unit's
  state, every pair of environment modes on every pair of base
  formats, `glClipPlane`), `test_gl_fog` (810 fragments against GL 1.1
  3.10's formulas on each fragment's own eye position,
  GL_NV_fog_distance's three modes), `test_gl_aniso`
  (`GL_TEXTURE_MAX_ANISOTROPY_EXT`, the TSC field for 1 to 16, the
  driver's forced level), `test_gl_combine` (26494 random combine
  environments on one and two units, combine4 and GL 1.3's dot3
  among them, against a reference written from the extensions' and
  1.3's text, Unreal Tournament's
  three environments, the LOD bias), `test_gl_texlod`
  (`GL_SGIS_texture_lod`, `GL_CLAMP_TO_EDGE`), `test_gl_pal` (the
  paletted textures: refused with `PalTextures` = 0, the chain's texels
  converted from the indices at the first draw and after a table
  change only, a sub-image at once, the shared table, the levels,
  `GL_EXTENSIONS` within 999 bytes), `test_gl_light`
  (glLight, glLightModel, glMaterial, glColorMaterial, 948 lit
  vertices and 396 back colours against GL 1.1 2.13.1 in doubles,
  `GL_EXT_rescale_normal` and positions of any w among them, the
  two-sided keys and VERTEX_TWO_SIDE_ENABLE, under GL 1.2's
  separate specular colour both colours of every case and the
  state), `test_gl_texgen` (288
  vertices' coordinates against 2.10.4
  and 2.10.2, 60 fragments of a projected triangle), `test_gl_cube`
  (`GL_ARB_texture_cube_map`: 320 samples against the extension's
  face and texel table, `GL_TEXTURE_WRAP_R`), `test_gl_fsaa` (the
  driver's forced FSAA at 0, 2, 3, 4 and 8 at BGRA8 and B5G6R5:
  buffers, MULTISAMPLE_MODE, scissored clears read back after the
  resolve, the resolve against each pixel's mean within 1, depth as
  the mean and stencil as the centremost sample, the fallback to a
  lower level, a pixel format's samples at 2, 4, 8 beside the tab,
  `GL_SAMPLE_BUFFERS`/`GL_SAMPLES`, the methods each multisample
  state sends, the coverage masks, the clears' masks, the pops, a
  list, the fall back, forced FSAA invisible to GL), `test_gl_swap` (the front-buffer present at glFlush
  and glFinish, the swap interval), `test_gl_stat` (the statistics a
  context's last log lines give), `test_gl_swtnl` (the CPU vertex
  pipeline against the generated vertex program in the interpreter
  over random states, GL's text where the draw path has nothing to
  compare with, the clipping judged by sampling, `gl/design.md` 5 has
  what it compares and the record, the number of states is its
  argument, `build/gl/tests/test_gl_swtnl 60000`, 1500 by default),
  `test_gl_get` (every `glGet` and `glIsEnabled` name of the state
  tables of GL 1.1 to 1.4 from `gl/tests/gettab.h` up to the version
  in force, and 1.4's also by the extension rows that bring them, on a
  new context, a scan of every enum value for answers outside the
  table or of a later version, both under `GL_OPT_EXT_TEST` and as the
  guest has it, colour index and the accumulation buffer:
  `gl/design.md` 10 and 12, 255 names at 1.2, 275 at 1.3 (276 with
  `GL_MAX_TEXTURE_LOD_BIAS`, which `GL_EXT_texture_lod_bias` brings),
  298 at 1.4),
  `test_gl_pf` (the pixel formats' WGL attributes at both colours with and without the formats with samples and `GlMsFormats` 0, every criterion and the order of `wglChoosePixelFormatARB`, empty and NULL lists, NaN and out-of-range floats, the errors, the requests of NeHe 46, Soldier of Fortune II and the Serious Engine, 10512 checks with every format reported), `test_gl_select` (selection and feedback: hits, records, the name
  stack, every primitive type through clipping and culling, the
  feedback formats and tokens, polygon modes with edge flags, flat and
  back colours, the pixel tokens, overflow, errors), `test_gl_list`
  (display lists: the encoding, every generated saver's
  round trip, names, nesting, images, arrays, sharing, memory),
  `test_gl_eval` (random maps of every target and order against de
  Casteljau's construction, the meshes, the automatic normal,
  `glGetMap`).
  Extension tests run with
  `GL_OPT_EXT_TEST` where an extension's caps row is pending (rule 1),
  and check that its enums are refused without it.

### The scene groups

How the scenes are run on the card, their configurations and their
output are in `docs/testing.md` 2.6, the runs on record in
`docs/testing.md` 8. The groups and what each scene judges:

- `core12` (1.2.1 2.8, 3.3, 3.4, 6.1.11, table 6.25): `range-max` (one
  `glDrawRangeElements` of exactly `GL_MAX_ELEMENTS_VERTICES` vertices
  and `GL_MAX_ELEMENTS_INDICES` indices as one-pixel quads in layers,
  both index types), `ranges` (the smooth names are GL 1.1's, the aliased
  maxima at least the smooth ones), `version` (`GL_VERSION`'s form, the
  version named in force, every 1.2 feature reached with no extension
  name). `basic/errors` takes every `GL_VERSION` `caps.c` can name.
- `basic`: `fresh` first (a new drawable's contents before any clear,
  colour 0, depth 1, stencil 0, and a `GL_LEQUAL` quad at window depth 0
  on it, judged only as the first scene on its drawable), clears,
  viewport, scissor, points, lines, the polygon primitives, smooth and
  flat shading, culling, pixel centres, the fill rule, dither, errors
  (the `GL_EXTENSIONS` string up to 511 bytes), `flat-clip` (GL_FLAT with
  a colour at every vertex: the six polygon primitives enlarged 40 and
  3000 times about the drawable's middle, then a fan and a strip on a
  floor under glFrustum with vertices behind the eye, and the fan once
  more in one colour, the model clips at the near plane).
- `xform`: ortho, frustum, transforms, the stacks, depth range, clipping,
  an 8192 viewport, polygon offset. `vertex-w` (glVertex4 and an array of
  four components: perspective by w, lit by a point and a spot light at
  x / w).
- `raster`: alpha, blending, depth, colour mask, stencil, polygon mode.
- `read`: formats, types, alignments, clipping, `depth` (scissored depth
  clears and drawn depths read as floats with the y flip, the seven
  element types under four pack alignments against table 4.7, clipping,
  a read inside a frame as Quake III's flares do, errors, the drawn
  depths' largest distance from their plane printed in units of 2^-24),
  `stencil` (clears and stencil operations as bytes, the seven types,
  clipping, Quake III's `r_measureOverdraw` count, without stencil bits
  GL_INVALID_OPERATION), `types` (colours in every type, table 4.7),
  `transfer` (colour scale, bias and maps, depth scale and bias, the
  stencil shift, offset and map on what is read), `stencil-bitmap`
  (stencil indices as GL_BITMAP in both bit orders from a bit offset).
- `select`: `hits`, `names`, `depth`, `clip`, `cull`, `polymode` (the
  polygon mode plays no part), `overflow`, `rpos` (a valid raster
  position is a hit), `prims` (all ten types), `arrays`, `pick` (picking
  as NeHe lesson 32 does it, under `gluPickMatrix`'s matrix), `errors`,
  `clear` (glClear clears nothing in the mode). `feedback`: `formats` (the
  five), `tokens`, `reset` (GL_LINE_RESET_TOKEN), `passthrough`,
  `overflow`, `polygons`, `clip`, `cull`, `flat`, `flat-lines`,
  `twoside`, `polymode`, `edgeflag`, `pixels`, `arrays`, `errors`,
  `render` (back to GL_RENDER, a picture), `clear`. Both are judged from the
  buffers, and `test_gl_scenes` judges them on the host too (all but
  `feedback/render`).
- `stipple`: `polygon`, `polygon-anchor` (anchored to the window),
  `line`, `line-strip`, `line-factor`, `line-polymode` (the counter in
  polygon mode GL_LINE). `logicop`: `ops` (the sixteen operations at both
  depths), `dither`, `edgeflag`: `triangles`, `quads`, `polygon`,
  `arrays`, `wide`: `lines`, `points`, `smooth-lines`, `smooth-points`
  (coverage sums within a tolerance), `smooth-polygons`,
  `stencil/clear-mask` (a clear under a partial stencil write mask). The
  hardware facts these measure are `docs/hw/3d.md` "Stipples, logic
  operations, edge flags, wide and smooth primitives".
- `spec` (GL 1.2's separate specular colour, or its `EXT` name):
  `separate`, `single`, `two-side`, `fog`, `flat`, `color-material`,
  `state`, against the lighting model split into the two colours:
  textured lit cells (the highlight added after a texture with black
  texels, or modulated under GL_SINGLE_COLOR), no secondary colour
  without lighting, both faces' secondary colours and a back face's term
  alone, fog after the clamped sum, GL_FLAT's provoking vertex for both
  colours, the raster colour and feedback's primary colours (its counts:
  `docs/testing.md` 8.1).
- `core13` (GL 1.3): `names` (the 34 core multitexture entries: the
  selectors and their queries, every `glMultiTexCoord` form on both
  units, two units drawn and from a list), `transpose` (the three
  matrices by the f and d forms, the `GL_TRANSPOSE_*` queries, a list,
  feedback through the CPU pipeline), `multisample-state` (the enables,
  `glSampleCoverage`'s clamp and invert, `GL_MULTISAMPLE_BIT`, a list,
  pictures unchanged while `GL_SAMPLE_BUFFERS` is 0), `compressed` (the
  format count, the hint, the six generic formats sampled as their base
  formats, 1D, 3D, copy, proxy, list, the errors, S3TC's numbers refused
  with no format listed), `cube-proxy` (recorded, zeroed beyond the size
  and when not square, executed in a list), `version` (GL 1.3 appendix
  F: `GL_VERSION`'s form, then every addition over 1.2.1 by its core
  names with no extension name looked up: the 46 entries, multitexture,
  cube maps, compressed textures, multisample, `GL_ADD`, `GL_COMBINE`
  with table 6.17's sixteen initial values and every function, source
  and operand, `GL_TEXTURE0` as a combine source refused (GL 1.4's
  crossbar), `GL_CLAMP_TO_BORDER`, the transposes).
- `s3tc` (while S3TC is taken: a 4x4 RGB DXT1 image by
  `glCompressedTexImage2D`, `arb-names` while the seven ARB entries are
  given): the raw path `formats`, `rgb-rgba`, `levels`, `nonsquare`,
  `subimage`, `getcompressed`, `getteximage`, `texlevel`, `cube`,
  `proxy`, `errors`, `filter` (across block edges), `border` (also under
  `GlClampSpec`), `list`, `mixed`, `big`, `arb-names`, on hand-made
  blocks (four- and three-colour, index 3, one colour, DXT3's steps,
  DXT5's two modes, random bytes) decoded for the model by
  `gl/tests/dxtref.c` (the card's decode while `gls.dxt_card`, judged
  exactly under GL_REPLACE, the appendix's within 2 in gl-ref). The
  encoding scenes `encode`, `encode-levels` (chains to 1 x 1 given level
  by level, linear filtering within the last levels' partial blocks),
  `encode-sub`, `copytex`, `generic`, `s3-names`, `replaced`, judged by
  the plan's bounds on the blocks read back and drawn.
- GL 1.4's groups, each by its core entries while 1.4 is in force or by
  its extension's names (else "not offered"): `blend14` (`color`,
  `minmax`, `subtract`, `revsubtract`, `separate`, `square`, `state`,
  `attrib`, `list`, `errors`), `swrap` (`incr`, `decr`, `masks`,
  `volume`, `state`), `wpos` (`xyz`, `colors`, `texcoords`, `distance`,
  `bitmap`, `drawpixels`, `select`, `list`), `mdraw` (`arrays`,
  `elements`, `zero-counts`, `locked`, `list`, `errors`), `tex14`
  (`mirror` across the seams, also under `GlClampSpec`, `crossbar`, each
  unit reading another's texture, a unit that is off as (0, 0, 0, 1),
  `lodbias-object`, `errors`), `point14` (`atten`, `rounding`, `clamp`,
  `default`, `smooth`, `polygon-mode`, `msaa`, `state`, `attrib`,
  `list`, `errors`: each point at a window position and eye distance of
  its own, judged against 3.3's derived size in doubles), `scolor`
  (`sum`, `array`, `lit`, `textured`, `fog-order`, `flat`, `rasterpos`,
  `bitmap`, `immediate`, `interleaved`, `list`, `attrib`, `state`, Unreal
  Tournament's 8-byte and Deus Ex's 36-byte records among the arrays),
  `fogcoord` (`coord`, `negative`, `array`, `source`, `rasterpos`,
  `bitmap`, `fog-distance-mode`, `list`, `attrib`, `state`), `genmip`
  (`state`, `2d`, `1d`, `3d`, `cube`, `subimage`, `copy`, `base-level`,
  `npot-chain`, `s3tc`, `footprint`, `depth`, `proxy`, `flag-off`,
  `attrib`, `list`: every level against the box mean of the level
  before, within one step, `footprint`'s base levels of 16384 texels or
  more, which gl/ makes again over a sub-image's footprint only, the
  group's count: `docs/testing.md` 8.1), `depthtex` (`state`, `sample`, `upload`, `copy`, `copysub`,
  `1d`, `mipmap`, `level`, `proxy`, `getteximage`, `errors`, `attrib`,
  `list`) and `shadow` (`state`, `compare`, `linear`, `projected`,
  `clamp-r`, `border`, `non-depth`, `unit1`, `fsaa`, `sgix`), judged
  texel by texel through the compare itself. `tex4` (`units`, `env`,
  `combine`, `texgen`, `texmat`, `arrays`, `immediate`, `targets`,
  `attrib`, `list`, `state`, `feedback`: while `GL_MAX_TEXTURE_UNITS` is
  4 or more). `core14/version` (appendix G by core names with no
  extension name looked up, the state put back by the attribute stacks)
  and `core14/get-all` (gettab's 23 rows of 1.4). The hardware facts the
  groups measure are in `docs/hw/3d.md` and `docs/hw/2d.md`.
- `tex13` (GL 1.3, or the `ARB` rows): `dot3-rgb` (four argument pairs
  under the six alpha functions), `dot3-rgba` (the alpha function
  ignored), `dot3-scale` (both functions at every pair of scales),
  `dot3-unit1`, `dot3-errors`. `border-2d` (s, t, both, NEAREST and
  LINEAR on the six base formats), `border-colours` (four colours on the
  six formats, what each reads back printed), `border-mip`, `border-3d`,
  `border-1d`, `border-cube` (six faces, `GL_CLAMP_TO_BORDER` on s and t,
  the edge otherwise), `border-clampspec` (`GL_CLAMP` under `GlClampSpec`
  and without, gl-gpu runs it in its `GlClampSpec` configuration),
  `border-state`. The hardware facts are `docs/hw/3d.md` "Border
  colour".
- `tex3d` (GL 1.2, or `GL_EXT_texture3D`'s entries): `slices`, `linear-r`,
  `mipmap`, `wrap-r`, `subimage`, `copysub`, `getteximage`, `texlevel`,
  `proxy`, `incomplete`, `enable-order` (cube map, 3D, 2D, 1D),
  `texgen-r`, `texmatrix`, `projected`, `unit1`, `formats`, `border`
  (X2), `attrib`, `list`, `errors`, `max-size`, `ext`, against a 3D
  texture model (nearest with undecided boundaries not judged, the 2D
  model's 8-bit weights, then r's).
- `tex1d`: `basic`, `mipmap` (the level by lambda with t constant),
  `enable` (`GL_TEXTURE_2D` wins), `subimage`, `errors`. `copytex`:
  `image` (into level 0 and levels 1-4), `sub` (clipped by the drawable,
  the 1D forms), `formats` (every base internal format), `paths` (the
  blit and the read-back give the same texels), `fsaa` (the resolved
  colours), `expand` (every 5- and 6-bit value from B5G6R5: the rule the
  2D engine follows printed), `getteximage`: `formats`, `types`,
  `levels`, `texlevel/params`, `proxy/levels`, `texborder/e4`,
  `texindex/maps` (colour-index bytes and bitmaps through the shift,
  offset and I_TO_x maps), `deftex/cinematic` (the default texture
  object as Quake 2's cinematics use it: a 256 x 256 image of format 3
  each frame under a mipmap filter, incomplete until the filters become
  `GL_LINEAR`, then a sub-image and an image of format 4).
- `attrib`: one scene a group (`current`, `point`, `line`, `polygon`,
  `polygon-stipple`, `pixel-mode`, `lighting`, `fog`, `depth-buffer`,
  `accum-buffer`, `stencil-buffer`, `viewport`, `transform`, `enable`,
  `color-buffer`, `hint`, `eval`, `list`, `texture`, `scissor`: set,
  push, change, pop, then `glGet` and a picture compared), `all`,
  `depth` (16 deep, the 17th push overflowing), `client`.
- `pixstore`: `unpack` (glDrawPixels under row lengths, skips, every
  alignment and swapped bytes), `swap`, `pack` (glReadPixels under the
  pack state, the bytes between the groups untouched), `bitmap`
  (GL_BITMAP's bit order, row length in bits, skip pixels), `images`
  (GL 1.2's four image fields as state: the glGet forms, the client
  stack, not compiled into lists, ignored by 2D images).
- `packed` (GL 1.2): `teximage`, `drawpix`, `read`, `getteximage` (every
  packed type in each format of table 3.8 through each image command),
  `swap` (swapped elements both ways), `pairing` (the errors, nothing
  written), `list` (a list's packed images).
- `rpos`: `transform` (every form of glRasterPos through the matrices,
  viewport and depth range, the current colour, coordinates and
  distance), `clip` (outside the view volume or a clip plane invalid, on
  the boundary valid), `lit` (the lit colour), `texgen` (generated and
  transformed coordinates).
- `bitmap`: `glyph`, `move` (the position moves, also off the window),
  `invalid` (an invalid position draws nothing with any of the three
  commands), `scissor` (the scissor, the depth test at the raster depth,
  blending), `textured` (at the raster texture coordinates), `fog` (at
  the raster distance).
- `drawpix`: `formats` (every colour format in every type), `zoom`
  (whole, mirrored and fractional factors), `transfer`, `maps`
  (`GL_MAX_PIXEL_MAP_TABLE`), `index`, `index-transfer`, `blend`,
  `depth-test`, `clip`. `copypix`: `color` (zoomed, mirrored, onto
  itself), `transfer`, `clip`, `zsrect`: `depth` (depths under the depth
  test, mask and scissor), `stencil` (indices under the write mask and
  scissor, bytes, bitmaps, shift, offset, map), `transfer`, `copy`
  (glCopyPixels of depth and stencil).
- `tex`: `formats` (24 internal and client format pairs), `env` (the four
  GL 1.1 modes on six base formats), `filter`, `mipmap` (every
  minification filter at levels of detail -1 to 7.25), `wrap` (REPEAT and
  CLAMP with GL_CLAMP's edges under LINEAR), `subimage`, `names`,
  `incomplete`, `respec`, `max-size` (4096 x 4096), `stream` (a texture
  rewritten by glTexSubImage2D before each of 192 quads of one frame,
  whole at 8 x 8 and by its first rows at 128 x 128, as Unreal Tournament
  and Quake 2 stream their lightmaps). The model samples by GL 1.1 3.8
  with the card's 1/256 filter weights.
- `swap`: `interval` (WGL_EXT_swap_control's name, functions and
  interval).
- `arrays`: the six polygon primitives from arrays by `glDrawArrays`, by
  byte, short and int indices, by `glArrayElement` and by
  `glDrawRangeElements`. 24 vertex and colour formats. Six interleaved
  formats. Arrays that are off. Coordinate arrays.
- `cva`: two passes unlocked and locked, Quake III's colours enabled
  after the lock, a repointed locked array, indices past the lock,
  errors, `respecify` (colours locked with the positions, drawn,
  rewritten in the same memory and specified again with glColorPointer at
  the same address, drawn again: the Quake III engine's fog pass).
- `mtex` (`GL_MAX_TEXTURE_UNITS_ARB`, 4 x 4 modes on two units, unit 1
  alone, each unit's coordinate array, per-unit state), `envadd`,
  `clip` (six planes, planes under rotations, a plane through depth),
  `stencil` (Quake III's shadow volumes, clears, masks), `bgra` (texels
  and read-back).
- `tex4` (four texture units, `docs/history/plans/gl14-plan.md` WP9, units 2 and
  3's scenes run while `GL_MAX_TEXTURE_UNITS` is 4 or more, else "not
  offered"): `units` (the count, each unit's selectors, `GL_TEXTURE0` +
  the count refused, `caps.c`'s pending row of 4 names it), `env` (GL
  1.1's environments and `GL_ADD` on three and four units, a unit off
  between, two sets of base formats), `combine` (`GL_COMBINE` on units 2
  and 3, the crossbar's `GL_TEXTURE0` .. `GL_TEXTURE3` while given),
  `texgen` (object and eye planes on all four, a generated q on unit 3),
  `texmat` (units 2 and 3's matrices, a projective one, unit 2's stack),
  `arrays` (a coordinate array each of 2, 3 and 4 components, indexed,
  element by element, locked, one off, interleaved on unit 3),
  `immediate` (four units with lighting, a q on unit 1 from a vertex on,
  unit numbers as targets, `glRect`, GL 1.4's colour sum and fog
  coordinate beside them), `targets` (1D, cube and 3D textures on units 1
  to 3), `attrib`, `list`, `state` (every unit's queries and raster
  coordinates), `feedback` (unit 0's coordinates only, 5.3).
- `paltex` (GL_EXT_paletted_texture, `docs/plans/paletted.md` G1-G12):
  `basic` (16 x 16 indices through a 256-entry table), `bases` (the six
  base formats of a table under `GL_REPLACE` and `GL_MODULATE`),
  `change` (a new table, a part of one, another base between draws, a
  second texture's table kept), `subimage` (a current chain and a stale
  one), `mip` (own levels at levels of detail 0, 1 and 2, a new table
  reaching every level), `filter` (`GL_LINEAR` magnified), `widths`
  (1 to 256 entries, index & (width - 1)), `formats` (the six index
  formats, the six integer types, the index shift, offset and I_TO_I
  map), `1d`, `3d`, `cube` (the other targets), `get` (the tables and
  their parameters in several formats, `glGetTexImage` of indices and
  through the table, `GL_TEXTURE_INDEX_SIZE_EXT`), `errors`, `lists`
  (the tables compiled with their data, a proxy's at once).
- `shpal` (GL_EXT_shared_texture_palette): `basic` (the shared table
  over a texture's own while enabled), `many` (four textures changed by
  one change of the shared table, the initial table after it),
  `state` (the enable in `GL_TEXTURE_BIT` and `GL_ENABLE_BIT` and in a
  list, the tables in no group), `quake` (Quake II's way: one `GL_RGB`
  table of 256, `GL_COLOR_INDEX8_EXT` images with their own levels,
  `GL_MODULATE`).
- `lists`: `undefined` (`glCallList`, `glCallLists`, `glIsList`,
  `glDeleteLists` of lists that are not defined, inside `glBegin`/`glEnd`
  too, errors), `compile` (nothing executed under `GL_COMPILE`),
  `compile-execute`, `nested` (lists calling lists), `nesting` (64 deep,
  the 65th call ignored, `GL_MAX_LIST_NESTING`), `calllists` (the ten
  name types with `glListBase`, table 5.2), `state` (enables, scissor,
  colour mask, a clip plane set by lists), `texture` (`glTexImage2D` and
  `glTexSubImage2D` keep their image as compiled), `arrays`
  (`glDrawArrays`, `glDrawElements`, `glArrayElement` compiled by
  element), `redefine`, `delete` (and `glGenLists`' names), `in-begin`
  (`glCallList(s)` between `glBegin` and `glEnd`), `errors` (the list
  commands' errors and the commands given while compiling, its count on
  Mesa: `docs/testing.md` 8.1). `compat/unit-numbers` (not GL: Quake III's
  `r_primitives 3` strip with unit numbers 0 and 1 as
  `glMultiTexCoord2fARB` targets draws as with the enums, 2 stays
  GL_INVALID_ENUM).
- `fog`: `modes` (the three modes at six eye depths under a glOrtho whose
  clip z is neither |z_eye| nor w), `depth` (the linear factor's clamps
  and EXP2 along the depth, per pixel), `across` (GL_EXP across the eye
  plane, |z| of each pixel), `floor` (a floor under a frustum, GL_LINEAR
  and GL_EXP), `units` (fog after GL_MODULATE on unit 0 and GL_ADD on
  unit 1), `alpha`, `state`.
- `fogdist` (GL_NV_fog_distance): `state`, `radial` (EYE_RADIAL_NV and
  EYE_PLANE_ABSOLUTE_NV on a plane at z -10 drawn in quads of 4 x 4
  pixels), `plane` (GL_EYE_PLANE's signed z in front of the eye and
  across the eye plane).
- `aniso` (GL_EXT_texture_filter_anisotropic): `max` (caps.c's limit),
  `state`, `levels` (the level a 16:1, 4:1 and 4:4 footprint samples at
  anisotropy 1, 2, 4 and the largest, on a texture whose seven levels are
  one colour each), `forced` (the driver's forced level, judged only in
  the run that forces it).
- `combine` (GL_EXT/ARB_texture_env_combine): `functions` (the six
  functions at every pair of colour and alpha scales on one unit),
  `sources` (the four sources through the four colour and two alpha
  operands as REPLACE's Arg0, INTERPOLATE's Arg2 and ADD_SIGNED's Arg1 on
  unit 1), `units` (four two-unit environments, Unreal Tournament's and
  Serious Sam's modulate at twice among them, on six base format pairs),
  `fog`, `state`. Each picture also blended by its alpha, so that alpha
  shows at 16 bpp.
- `combine4` (GL_NV_texture_env_combine4): `add` (GL_ADD and
  GL_ADD_SIGNED of four arguments with GL_ZERO and the other unit's
  texture as sources: Unreal Tournament's fog-map environment), `state`.
- `lodbias` (GL_EXT_texture_lod_bias): `max`, `levels` (the level a 2:1
  and a 4:1 footprint samples under ten biases), `units`, `state`.
- `texlod` (GL_SGIS_texture_lod): `max-level`, `base-level`, `clamp`,
  `state`, `edge` (`clamp`: GL_CLAMP_TO_EDGE on s, t and both, NEAREST
  and LINEAR).
- `light`: `directional`, `point` (attenuation, per vertex), `spot`
  (cutoffs 30 and 60, exponents 4 and 0, the triangles at the cones'
  edges not judged), `specular` (the half vector under the infinite and
  the local viewer, shininess 16), `normalize` (GL_NORMALIZE off and on
  under a scaling modelview, N.L above 1), `eight` (eight lights and
  GL_MAX_LIGHTS), `arrays` (normals as floats and bytes through
  glDrawElements with the colour material), `position` (lights given
  under a modelview stay in eye coordinates), `rescale`
  (`GL_EXT_rescale_normal`: four unit normals under a uniform scale of 2
  and under a scale of (2, 0.5, 0.5)), `two-side` (both windings,
  glFrontFace(GL_CW), one-sided again), `two-side-material` (the colour
  material by face and mode, a specular term on one face alone, the
  local viewer), `two-side-cull`, `two-side-flat` (the provoking vertex's
  colour of the face shown), `two-side-lines` (GL_LINES and GL_LINE
  outlines), `specular-overflow` (an unnormalised normal with a high
  shininess on a face turned from the light: the ambient term).
- `material`: `colour` (GL_COLOR_MATERIAL's five modes), `emission`,
  `shininess` (0, 1, 8, 128), `alpha`, `track`.
- `texgen` (`object`, `eye`, `q`, `mixed`, `sphere`, `normalize`:
  GL_SPHERE_MAP of scaled normals with GL_NORMALIZE and lighting off) and
  `texmat`
  (`affine`, `projective`, `q`, `stack`, `arrays`).
- `cube` (GL_ARB_texture_cube_map): `faces` (24 directions, each texel of
  each face), `normal`, `reflection`, `precedence` (before
  GL_TEXTURE_2D), `incomplete` and `incomplete-2d` (an incomplete cube
  map: the unit off), `max-size` (a 2048 cube map's corners and middles),
  `wrap-r` (`GL_TEXTURE_WRAP_R` set, answered, a non-wrap value refused,
  the picture unchanged), `mip-levels` (a mipmapped cube map: a level
  by the footprint on each face, `GL_TEXTURE_BASE_LEVEL` and
  `GL_TEXTURE_MAX_LEVEL`).
- `msaa` (GL 1.3 3.2.1, 3.3.2, 3.4.4, 3.5.6, 4.1.3, 4.2.3): `buffers`,
  `enable`, `toggle`, `coverage`, `coverage-invert`, `coverage-off`,
  `alpha-coverage`, `alpha-one`, `alpha-off`, `smooth`, `points`,
  `lines`, `clear`, `read`, `copypix`, `copytex`, `drawpix`, `attrib`,
  `list`, `wins`, each judged by what GL says for the drawable: sample
  buffers GL sees (`gls.app_ms`: `GL_MULTISAMPLE` decides and 4.1.3
  applies), the tab's forced FSAA (by samples, no 4.1.3) or one sample.
  The per-sample models at `gls.pos`, the coverage by the lowest-samples
  rule, alpha to coverage by region means (none at 0, all at 1,
  monotone, within 1/N). Not judged: `glDrawPixels` under a fractional
  zoom and the point's circle (`gl/design.md` 12).
- `fsaa`: `edges` (a flat triangle on the 1/16 grid and a rectangle on
  pixel edges against `nv50_ms_tri_cover`, the Direct3D scenes' model:
  every pixel the samples cover in part must be blended under a forced
  level and none at 1x), `blend` (the same at alpha 1/2), `depth` (a
  quad's edge through column 20 and a sloped plane read as floats: the
  mean of the samples, the plane's depth at the centre within 1e-5),
  `stencil` (the centremost sample's index across the edge).
- `eval`: `map1`, `map2` (curves and patches of every target),
  `mesh1`, `mesh2` (the three modes), `normals` (`GL_AUTO_NORMAL` and the
  normal map), `texcoords`, `getmap`, `getmap-order`, `order-max`
  (`GL_MAX_EVAL_ORDER`).
- `basic/get-all`: `gl/tests/gettab.h` through the GL API (the count,
  the four queries agreeing, `glIsEnabled`, GL's initial value except
  for the state the scenes cannot put back).
- `index` (colour index in an RGBA context, `gl/design.md` 12): `state`
  (the calls, their `glGet` values and errors), `draw` (the picture
  unchanged by them, the index array enabled). `accum` (no accumulation
  buffer): `none` (`glAccum`'s errors, `glClearAccum`'s value kept
  and clamped), `clear` (`glClear` with `GL_ACCUM_BUFFER_BIT` clears the colour
  buffer and nothing else, without an error).

The light models are GL 1.1 2.13.1 per vertex in doubles, the triangles
interpolated. The texture models sample a 4 x 4 texture or a cube of 24
colours under GL_REPLACE, not judging pixels within 0.05 texel of a
texel's edge.

## How caps follow tests

An extension, a pixel format or a limit is reported only when the scene
its `caps.c` row names passes on the card and in the guest (CLAUDE.md
rule 1). How a row lands (`pending[]`, `GL_OPT_EXT_TEST`, the move into
`exts[]` or `limits[]` in a commit of `caps.c` alone) and the pixel
formats: `design.md` section 9.
