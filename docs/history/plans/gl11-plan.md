# Plan: the rest of OpenGL 1.1

The plan for `docs/roadmap.md` item 2: every GL 1.1 entry of the ICD is
implemented or is a recorded exception. It is written for a taskforce of
agents working in parallel on branch `gl11`; the owner reviews the branch
afterwards. Decided 2026-11-20 on the code as of commit 4138744.

Read first: `CLAUDE.md` (rules 1, 2, 4, 5), `gl/README.md`,
`gl/design.md` (sections 5, 7, 9, 10, 12), `docs/testing.md` 2.6, 2.7,
3.2, 3.3.

## 1. Where it stands

- 106 of the 336 entries are generated stubs (`gl_stub_hit`:
  `GL_INVALID_OPERATION` and one log line). By family: display lists 4,
  `glBitmap` 1, `glRasterPos*` 24, pixel rectangles and transfer 8 + 3
  queries, attribute stacks 4, evaluators 23, feedback and selection 8,
  colour index 12 (`glIndex*` 10, `glClearIndex`, `glIndexMask`),
  accumulation 2, stipples 2 + 1 query, `glLogicOp` 1, `glEdgeFlag(v)` 2,
  1D textures 2, `glCopyTex*` 4, `glGetTexImage` and
  `glGetTexLevelParameter*` 3, `glPrioritizeTextures` and
  `glAreTexturesResident` 2.
- Implemented entries with gaps (`gl/design.md` 12): `glPixelStore` (the
  alignment only), `glReadPixels` (no pixel transfer, no stencil as
  `GL_BITMAP`), `glTexImage2D` (no border, no proxy, no
  `GL_COLOR_INDEX` images), `glClear` under a stencil mask, two-sided
  lighting, `glVertex4` with w != 1, points and lines one pixel wide,
  `GL_POINT_SMOOTH`/`GL_LINE_SMOOTH` untested, `GL_POLYGON_SMOOTH` and
  edge flags not drawn, `glCallList(s)`/`glIsList`/`glDeleteLists` for
  undefined lists only, `DrvShareLists` textures only, `DrvCopyContext`
  refused, `glGet` without the state of the stub families.
- The 3D class has the units the roadmap doubted (`core/hw/nv50_3d.h`,
  each used by Mesa's `nv50_state.c`/`nv50_state_validate.c`):
  `LOGIC_OP_ENABLE`/`LOGIC_OP` (GL's numbers), `LINE_STIPPLE_ENABLE`/
  `LINE_STIPPLE`, `POLYGON_STIPPLE_ENABLE`/`POLYGON_STIPPLE_PATTERN(32)`,
  `EDGEFLAG`, `VERTEX_TWO_SIDE_ENABLE`, `LINE_WIDTH`, `POINT_SIZE`, the
  smooth enables. Stipples, logic operations and edge flags are therefore
  implemented on the hardware, not excepted.

## 2. Classification

Priority: P1 = a program on the approved list needs it; P2 = GL 1.1
that tools and demos of the era use; P3 = rare, done last, may end as an
exception if its tests do not pass by the end (then its entries keep
today's stub behaviour and the exception is recorded).

| Family | Decision | P | Package |
| --- | --- | --- | --- |
| Display lists (`glNewList`, `glEndList`, `glCallList(s)`, `glGenLists`, `glDeleteLists`, `glIsList`, `glListBase`), shared by `DrvShareLists` | implement | P1 | WP1, WP8 |
| `glPushAttrib`/`glPopAttrib` (all 20 bits), `glPushClientAttrib`/`glPopClientAttrib`, `DrvCopyContext` | implement | P1 | WP2, WP8 |
| `glPixelStore` complete (row length, skips, swap bytes, LSB first, both directions) | implement | P1 | WP3 |
| `glRasterPos*`, `glBitmap` | implement | P1 | WP3 (+WP7a for the lit colour) |
| `glDrawPixels`, `glCopyPixels`, `glPixelZoom` for colour formats and `GL_COLOR_INDEX` | implement; deviation D1 | P2 | WP3 |
| `glDrawPixels`/`glCopyPixels` of `GL_DEPTH_COMPONENT` and `GL_STENCIL_INDEX` | implement by read-modify-write; deviation D2 | P3 | WP3 |
| `glPixelTransfer*`, `glPixelMap*`, `glGetPixelMap*`; applied in `glReadPixels`, `glDrawPixels`, `glCopyPixels`, `glTexImage*`, `glTexSubImage*`, `glCopyTex*`, `glGetTexImage` | implement (CPU) | P2 | WP3 |
| `glReadPixels`: stencil as `GL_BITMAP`, index shift/offset, depth scale/bias | implement | P2 | WP3 |
| `glCopyTexImage2D`, `glCopyTexSubImage2D` | implement | P1 | WP4 |
| 1D textures (`glTexImage1D`, `glTexSubImage1D`, `glCopyTex(Sub)Image1D`, `GL_TEXTURE_1D`) | implement as 2D textures of height 1 | P1 | WP4 |
| `glGetTexImage`, `glGetTexLevelParameter*`, proxy targets, `GL_COLOR_INDEX` images, `glPrioritizeTextures`, `glAreTexturesResident` (always resident) | implement | P1/P2 | WP4 |
| Texture borders (`border` = 1) | **exception E4**: accepted, border texels dropped | P2 | WP4 |
| `glLineStipple`, `glPolygonStipple`, `glGetPolygonStipple` | implement (hardware) | P2 | WP5 |
| `glLogicOp`, `GL_COLOR_LOGIC_OP` | implement (hardware) | P2 | WP5 |
| `glEdgeFlag(v)`, `glEdgeFlagPointer` drawn | implement (`EDGEFLAG` between vertex runs) | P2 | WP5 |
| Line widths and point sizes above 1, `GL_POINT_SMOOTH`, `GL_LINE_SMOOTH` | implement, ranges reported after their scenes | P1 | WP5 |
| `GL_POLYGON_SMOOTH` | hardware enable if its scene is usable, else **exception E5** | P3 | WP5 |
| `glClear` under a partial stencil mask | implement (measure `CLEAR_BUFFERS`; else a quad) | P2 | WP5 |
| Two-sided lighting; `glVertex4` with w != 1 | implement in the generators | P2 | WP5b |
| Evaluators (23 entries, `GL_MAP1_*`/`GL_MAP2_*`, `GL_AUTO_NORMAL`) | implement (CPU) | P2 | WP6 |
| Selection (`glRenderMode(GL_SELECT)`, `glSelectBuffer`, name stack) | implement (CPU pipeline) | P1 (NeHe 32) | WP7 |
| Feedback (`glFeedbackBuffer`, `glPassThrough`) | implement on the same pipeline | P3 | WP7 |
| Colour index (`glIndex*`, `glIndexMask`, `glClearIndex`, `GL_INDEX_LOGIC_OP`, index fog and material) | **exception E1**: state kept and answered, no colour-index pixel format | P2 | WP9 |
| Accumulation (`glAccum`, `glClearAccum`, `GL_ACCUM_BUFFER_BIT`) | **exception E2**: no pixel format has the buffer; GL's answers for that | P2 | WP9 |
| `glGet*`/`glIsEnabled` for every GL 1.1 name | implement | P1 | WP9 |
| `wglUseFontBitmaps`, `wglUseFontOutlines` (in `OPENGL32.DLL`, calling the ICD's table) | check, close what they hit | P1 | WP8 |

**Exceptions and their behaviour** (each lands in `gl/design.md` 12 and
`docs/roadmap.md`):

| # | Exception | Behaviour (how a program sees it) | Why |
| --- | --- | --- | --- |
| E1 | Colour-index rendering | No colour-index pixel format is offered (an 8-bpp desktop gets the system's renderer). In the RGBA contexts the calls are GL's: `glIndex*`, `glIndexMask`, `glClearIndex`, `glIndexPointer` set state that `glGet` answers and nothing draws with; `GL_INDEX_BITS` 0, `GL_RGBA_MODE` true. No error, no log | no program of the era needs an accelerated palette context; the hardware has no index targets |
| E2 | Accumulation buffer | Pixel formats keep `cAccumBits` 0. As GL 1.1 says for a context without the buffer: `glAccum` is `GL_INVALID_OPERATION` (logged once), `glClearAccum` keeps its value, `glClear(GL_ACCUM_BUFFER_BIT)` does nothing, `GL_ACCUM_*_BITS` 0 | a buffer needs new pixel formats; three more formats change what `ChoosePixelFormat` and the games' own scoring pick, a risk to the passed gates the owner should decide. Sketch for later: an RGBA16F surface a drawable, `glAccum` as blended quads |
| E3 | `glMaterial` inside `glBegin`/`glEnd` | as today: the value at `glEnd` for the whole primitive (`GL_COLOR_MATERIAL` is exact) | the material is a constant of the program, not a vertex attribute |
| E4 | Texture borders | `border` 1 is accepted: the interior is stored, the border texels are dropped, `GL_TEXTURE_BORDER` answers 1 and the sizes include it; sampling beyond the edge follows the wrap mode with `GL_TEXTURE_BORDER_COLOR`. Logged once a context | the TIC has no border texels; GL 1.3 onwards deprecates them |
| E5 | `GL_POLYGON_SMOOTH` (if the hardware's form is unusable) | kept and answered, drawn aliased, logged once | needs destination-alpha sorting no program relies on |
| D1 | Pixel rectangles and texturing | `glDrawPixels`/`glCopyPixels` fragments are not textured by the application's units (GL: textured at the raster position's coordinates); fog, the tests, blending and masks apply. Logged once when a unit is on | the image occupies unit 0; a constant texel over an image is not what any program draws |
| D2 | Depth and stencil rectangles | written by read-modify-write on the CPU with scissor, the depth test and mask (stencil mask); no colour fragment is produced | the generated pixel programs have no depth output |

The deviations of `gl/design.md` 12 not named above (clamp-to-edge under
`GL_CLAMP`, `GL_TEXTURE_WRAP_R`, unit numbers as targets, the default
texture per context, the texture-level chain rule, LOD limits, one GL
thread) stay as recorded.

## 3. Foundation (WP0, the lead, before anything else)

One commit series on `gl11` that makes the packages' file ownership
disjoint. It changes no behaviour (`make test`, `make gl-ref-check`,
`make win98` unchanged; one `gl-gpu` and one `gltest` run).

1. **Entry skeletons.** Every stub name goes into `gl/gen/gl_impl.in`
   under the file that will hold it; each new file gets
   `gli_X(struct gl_context *c, ...)` bodies that call
   `gl_stub_hit(GL_E_X)`. New derive rules in `tools/gen/gldispatch.py`:
   `RasterPos{2,3,4}{s,i,f,d}(v)` to `RasterPos4f`, `Index*` to `Indexf`,
   `EvalCoord{1,2}{d,dv,fv}` to `EvalCoord1f`/`2f`, `MapGrid*d` to the f
   form, `PixelTransferi` to `PixelTransferf`, `EdgeFlagv` to `EdgeFlag`.
   The count of open entries is from now `grep -c gl_stub_hit gl/*.c`.
2. **State up front** in `gl/gl_int.h`, each field commented with its
   attribute group (GL 1.1 tables 6.5-6.33): raster position block, edge
   flag, current index, pixel store (`struct gl_pixelstore pack, unpack`
   replacing `pack_align`/`unpack_align`), pixel transfer and maps, zoom,
   stipples, logic op, index mask and clear, accum clear, eval enables
   and grids, list base, render mode, name stack, 1D bindings; all new
   `enum gl_cap` values (the 18 map enables in a separate `u32 eval_en`)
   with their `gl_cap_index` rows; new `GL_LOG_*` bits; the new enums in
   `gl/glapi.h`.
3. **Hooks.** `struct gl_val` and `set1`/`set4` move to `gl_int.h`;
   `get.c query()` ends in a chain of per-file getters
   (`gl_list_get`, `gl_attrib_get`, `gl_pixel_get`, `gl_raster_get`,
   `gl_eval_get`, `gl_select_get`, `gl_index_get`), skeletons answering
   0. `gl_draw_vertices` and the array draws ask `c->render_mode` first
   and hand over to `gl_select_draw` (skeleton). `gli_Clear` moves to
   `gl/clear.c` unchanged. `arrays.c` exports
   `gl_arr_element(c, i, struct gl_arr_elem *out)` (one element's
   attributes as floats) for lists and the CPU pipeline.
4. **Scenes split.** `gl/tests/scenes_int.h` exports `check`, `note`,
   the model helpers and the read-back helpers of `scenes.c`;
   `gls_run` walks a list of tables; each package has
   `gl/tests/scenes_<pkg>.c` with its own `gls_scenes_<pkg>[]`. `struct
   gls_gl` and its name table get every GL 1.1 entry the packages name in
   section 5. The Makefile, `tools/win98/Makefile` and `gl32/Makefile`
   take `gl/tests/scenes*.c` and `gl/*.c` by wildcard.
5. **`caps.c`**: `pending_limits[]` rows for the limits of section 5,
   each with its scene name; only the lead moves rows.

## 4. Design by package

Common rules: portable C99 as the rest of gl/ (GCC 32/64-bit and MinGW;
no C runtime beyond `memcpy`/`memset`/`memcmp`, memory through
`gl_alloc`, maths through `util.c`, no libm, log through `gl_log`);
shader/ changes also pass `make watcom-check` (rule 2). Every 3D-class
sequence is checked against Mesa's nv50 driver first (rule 5), and what
the card shows goes into `docs/hw/3d.md` with the date.

### WP1 Display lists: `gl/list.c`, `gl/gen/gl_list.in`, the generator (Fable)

- **Switch.** `OPENGL32.DLL` copies the table at `DrvSetContext`, so the
  table cannot be swapped. Each generated entry of a list-able command
  tests `c->list.compiling` (one predictable branch on the context
  already loaded) and calls `gl_ls_X(c, args)`, which appends a node and
  returns 1 under `GL_COMPILE` (the entry returns) or 0 under
  `GL_COMPILE_AND_EXECUTE`.
- **What is saved.** The canonical forms only (the derived entries
  convert first). `gl_list.in` names each list-able entry as `fixed`
  (scalars: the generator writes save and replay) or `custom`
  (hand-written in `list.c`): the `v` forms whose count depends on
  `pname` (`glLightfv`, `glMaterialfv`, `glTexParameterfv`, `glTexEnvfv`,
  `glTexGen*v`, `glFogfv`, `glLightModelfv`; an unknown `pname` is
  `GL_INVALID_ENUM` at compile time), `glClipPlane`, `glLoadMatrixf`,
  `glCallLists` (the names copied by type), the image commands
  (`glTexImage1D/2D`, `glTexSubImage1D/2D`, `glDrawPixels`, `glBitmap`,
  `glPolygonStipple`, `glPixelMap*`: unpacked at compile time with the
  current unpack state through WP3's `gl_px_copy_image` into a packed
  copy, replayed with a default unpack state), `glMap1f/2f` (control
  points copied). `glArrayElement`, `glDrawArrays`, `glDrawElements`
  compile to `Begin`, per element the enabled attributes
  (`gl_arr_element`), `End` (GL 1.1 2.8).
- **Not compiled, executed at once** (5.4): `glIsList`, `glGenLists`,
  `glDeleteLists`, `glFeedbackBuffer`, `glSelectBuffer`, `glRenderMode`,
  `glReadPixels`, `glPixelStore*`, `glFlush`, `glFinish`, `glIsEnabled`,
  every `glGet*`, the client state (`gl*Pointer`,
  `glEnable/DisableClientState`, `glInterleavedArrays`,
  `glPush/PopClientAttrib`), `glGenTextures`, `glDeleteTextures`,
  `glIsTexture`, `glAreTexturesResident`, the extension entries
  `glLockArraysEXT`/`glUnlockArraysEXT`, `glClientActiveTextureARB`.
- **Encoding.** A list is a chain of 64 KiB chunks of `u32` words; a
  node is `{u16 op, u16 words}` and its arguments, payloads inline (a
  payload larger than a chunk gets a chunk of its own); no pointers in
  nodes (64-bit clean). Replay is a switch calling `gli_X`.
- **Names.** `struct gl_listns`, a hash by name, reference-counted and
  joined by `gl_drv_share` under the textures' rule. `glGenLists` finds
  a contiguous free range. A list body is reference-counted: a list
  deleted or redefined while it runs ends its run intact.
  `GL_MAX_LIST_NESTING` 64; deeper calls are ignored. `glNewList` inside
  a list or inside `glBegin` is `GL_INVALID_OPERATION`; `glCallList` is
  allowed inside `glBegin`. A list that runs out of memory keeps its old
  definition and sets `GL_OUT_OF_MEMORY`.
- Textures are referenced by name at replay, as GL says.

### WP2 Attribute stacks: `gl/attrib.c` (Opus)

- Depth 16 each (`GL_MAX_ATTRIB_STACK_DEPTH`,
  `GL_MAX_CLIENT_ATTRIB_STACK_DEPTH`), allocated at the first push.
- An entry holds the mask and a copy of what the masked groups cover:
  `struct gl_state`, the context's current values, matrix mode, the
  units' environments and bindings (object references held),
  **the bound objects' parameters** for `GL_TEXTURE_BIT`, list base, the
  eval enables and grids, the transfer state without the map tables.
- `glPopAttrib` restores group by group, by the Attribute column of GL 1.1's state
  tables 6.5-6.33 (one function a
  group: `GL_CURRENT_BIT` ... `GL_SCISSOR_BIT`; `GL_ENABLE_BIT` restores
  every enable), then sets the dirty groups and runs the side effects the
  setters have: `gl_light_track`, `color_ub`, `tc_qmask`, binding
  references, `GL_D_TEX`. The current raster position is restored with
  its valid bit.
- Client: `GL_CLIENT_PIXEL_STORE_BIT` (both `gl_pixelstore`),
  `GL_CLIENT_VERTEX_ARRAY_BIT` (`arr[]`, `client_unit`; the locked
  copies are invalidated as by `gl*Pointer`).
- `gl_drv_copy(src, dst, mask)` for `DrvCopyContext` uses the same group
  functions (WP8 wires it).

### WP3 Pixels: `gl/pixel.c`, `gl/rpos.c`, `gl/drawpix.c`, `gl/meta.c`, `gl/fb.c` (Fable)

- **Milestone 3.1, first: the pixel core** (`pixel.c`), which WP1 and WP4
  wait for. `gl_px_row(ps, w, h, format, type, pixels, row)` (row
  length, skips, alignment), `gl_px_image_bytes`, `gl_px_copy_image`;
  unpack of a row to RGBA bytes (fast, when the transfer state is the
  identity) or floats, with swap bytes, `GL_BITMAP` with LSB first,
  `GL_COLOR_INDEX` through the `I_TO_R/G/B/A` maps; the transfer
  operations of 3.6.3 (scale, bias, `GL_MAP_COLOR`, index shift and
  offset, `GL_MAP_STENCIL`, depth scale and bias); the pack direction for
  `glReadPixels` and `glGetTexImage`. `tex.c`'s `convert_row` and
  `fb.c`'s packers call it. `GL_MAX_PIXEL_MAP_TABLE` 256.
- **`glRasterPos`** (`rpos.c`): the CPU transform of one vertex:
  modelview, projection, clip test (view volume and the enabled clip
  planes: outside is invalid), viewport and depth range; the raster
  colour is the current colour, or the lit colour once WP7a's
  `gl_tnl_vertex` is in; the raster texture coordinates through
  generation and the texture matrix likewise; the raster distance is the
  eye distance.
- **`glBitmap`**: no texture. The set bits become runs a row, drawn as
  `GL_QUADS` in window coordinates with the raster colour, depth and
  distance through `meta.c`, so texturing with the constant raster
  coordinates, fog and every fragment test are GL's. Then the position
  moves by (xmove, ymove). An invalid position draws nothing.
- **`meta.c`**: `gl_meta_begin`/`gl_meta_end` save the state block and
  matrices and set a window-coordinate transform (modelview identity,
  a projection that maps window x, y and gives the constant raster
  depth, eye z = minus the raster distance for fog), lighting,
  generation, clip planes, culling, polygon mode, stipple and offset
  off.
- **`glDrawPixels`** (colour formats, `GL_COLOR_INDEX`, luminance): CPU
  unpack and transfer into a scratch RGBA8 texture of the context
  (`chain_alloc` at the image's size, grown on demand), one quad through
  `meta` with unit 0 = the scratch texture, `GL_REPLACE`, `GL_NEAREST`;
  `glPixelZoom` scales the quad (negative factors mirror it). D1.
- **`glCopyPixels`** `GL_COLOR`: a 2D-engine copy of the source
  rectangle (after `gl_fb_resolve`) into the scratch texture, then the
  quad; through the CPU when a transfer operation is set.
- **Depth and stencil rectangles** (D2): M2MF out of the Z32_S8_X24
  buffer as `read_zs` does, the CPU merges, M2MF back; every sample of a
  pixel under forced FSAA.
- **`glReadPixels`** complete: the pack state, transfer, stencil as
  `GL_BITMAP`.

### WP4 Textures: `gl/tex.c`, `gl/teximage.c` (Opus)

- **1D**: a binding a unit and a default object for `GL_TEXTURE_1D`;
  stored as a 2D chain of height 1 with T clamped to the edge; the
  enable order is cube, 2D, 1D. No key change: the unit samples a 2D
  texture.
- **`glCopyTexImage2D`/`glCopyTexSubImage2D`** (and 1D): after a kick
  order (`GRAPH_SERIALIZE`) and `gl_fb_resolve`. The correct path first:
  read the rectangle as `glReadPixels` does, upload through `upload()`
  (transfer applied, any base format). Then the fast path for RGB and
  RGBA storage without transfer: one 2D-engine blit from the colour
  buffer into the level with the rows reversed (measurement M6); it must
  give the same texels as the first path (`copytex/paths`).
- **`glGetTexImage`**: the level copied out by the 2D engine into the
  staging buffer in bands, packed through the pixel core.
  **`glGetTexLevelParameter`**: width, height, internal format, border,
  the component sizes by base format. **Proxies**: `GL_PROXY_TEXTURE_1D/2D`
  record or zero a level. **Priorities** are kept; every texture is
  resident.
- Borders: E4. `GL_COLOR_INDEX` images through the pixel core.

### WP5 Rasterisation: `gl/hwstate.c`, `gl/state.c`, `gl/imm.c`, `gl/arrays.c`, `gl/draw.c`, `gl/clear.c` (Opus)

- **Logic op**: `LOGIC_OP_ENABLE` + `LOGIC_OP` in `blend()`; blending is
  off while it is on (GL 4.1.9). M3.
- **Polygon stipple**: the 32 words in `raster()`. The buffers are stored
  top-down, so the row sent for hardware row i is GL's row
  `(height - 1 - i) mod 32`: re-sent on `GL_D_FB`. Bit order as Mesa
  (`util_bswap32`). M1.
- **Line stipple**: `LINE_STIPPLE` = pattern << 8 | factor - 1. M2.
- **Edge flags**: the current flag (`glEdgeFlag`) and the array; a
  primitive carries a byte a vertex only once a flag is FALSE and a
  polygon mode is not `GL_FILL`. Such a draw sends its vertices as index
  runs inside one `VERTEX_BEGIN_GL`/`VERTEX_END_GL` with an `EDGEFLAG`
  method between runs (Mesa `nv50_push.c`). M4.
- **Wide and smooth points and lines**: the ranges the scenes confirm (up
  to line width 10, point size 64, Mesa's limits). M5.
- **Masked stencil clear**: M7; else a quad through `meta` with
  `GL_REPLACE`.

### WP5b Generators: `shader/frontend/*`, `gl/ffmap.c`, `gl/light.c` (Fable)

- **Two-sided lighting**: `ffvs_key.gl_light` bit `FFVS_GLL_TWOSIDE`:
  the lighting sum a second time with -N and the back material into a
  back colour output, linked as BFC0, `VERTEX_TWO_SIDE_ENABLE` (M8).
  Back material constants beside the front ones; colour material by its
  face.
- **Position w**: a key bit that makes the vertex program take the
  input's w; `imm.c` and `arrays.c` stop dividing (WP5 files, one hunk
  each, after WP5 is merged).
- `FF_KEY_VERSION` 10; `test_ffkeys`' Direct3D digest stays `1db68e48`;
  `make watcom-check`; `shader-gpu ff` on the card.

### WP6 Evaluators: `gl/eval.c` (Opus)

`glMap1f/d`, `glMap2f/d` for the nine targets (control points copied,
`GL_MAX_EVAL_ORDER` 30), Horner-Bernstein evaluation, `glEvalCoord`,
`glEvalPoint`, `glMapGrid`, `glEvalMesh1/2` in the three modes,
`GL_AUTO_NORMAL` (du x dv, normalised), `glGetMap*`. An evaluated vertex
sets colour, normal and coordinates through the `gli_` setters and
restores the current values after it (5.1). Only `gli_` calls: no change
to `imm.c`.

### WP7a CPU pipeline: `gl/swtnl.c` (Fable)

`gl_tnl_vertex(c, in, out)`: eye and clip position, GL 2.13 lighting
(front and back), coordinate generation, the texture matrix; clipping of
points, lines and polygons against the view volume and the clip planes;
facing. Its host test compares it with the generated vertex programs in
the shader interpreter over random states (as `test_gl_light` does).

### WP7 Selection and feedback: `gl/select.c` (Fable, after WP7a)

`gl_select_draw` assembles every draw's primitives (all ten types,
immediate and arrays, `glRasterPos`, `glBitmap`, pixel rectangles),
runs them through `swtnl`, culls by face, and for `GL_SELECT` keeps the
minimum and maximum depth and writes hit records at each name-stack
change (`GL_MAX_NAME_STACK_DEPTH` 64); for `GL_FEEDBACK` writes the
tokens of 5.3 in the five vertex formats with polygon mode applied.
Nothing reaches the channel in either mode. `glRenderMode` returns the
count, or -1 on overflow.

### WP8 WGL: `gl32/icd.c`, `tools/win98/gltest` WGL cases (Opus, after WP1-WP3)

First, on today's build: a `gltest` case that calls `wglUseFontBitmaps`
and `wglUseFontOutlines` and lists the stubs they hit (`OPENGL32.DLL`
builds lists with `glNewList`, `glBitmap`, `glBegin`..`glEnd`,
`glEndList` and saves and restores the unpack state through
`glGetIntegerv`/`glPixelStorei`; the exact set is the case's result and
goes into `docs/ddi/runtime.md` 15a). Then: `DrvShareLists` shares
lists, `DrvCopyContext` works, text drawn by both functions is judged
against GDI's glyph bitmaps.

### WP9 Exceptions and queries: `gl/get.c`, `gl/index.c`, `gl/accum.c` (Opus)

E1 and E2 as section 2 says; `gl/tests/test_gl_get.c` walks every GL
1.1 `glGet` and `glIsEnabled` name from the specification's tables and
checks the initial values; the gaps it finds are closed in `get.c` or
reported to the owning package.

### WP10 Documents (one agent, continuously)

After each merge: `gl/README.md` (implemented, limits, stub count, file
table), `gl/design.md` (sections 5, 7, 12), `gl32/README.md`,
`docs/architecture.md` 11, `docs/testing.md` 2.6/3.2 (groups, counts),
`docs/hw/3d.md` (M1-M9), `docs/ddi/runtime.md` 15a, `docs/compat.md`
(application results), `docs/open-points.md`, `docs/roadmap.md` item 2.
No package edits these files; packages hand their facts over in the
merge request text.

## 5. Tests

Each scene draws through the GL API, reads back and judges against a
model (`gl/design.md` 10); it must pass `gl-ref` (Mesa) before the card.
New limits wait in `pending_limits[]` until their scene passes on the
card and in `gltest`.

| Package | Scene groups (`scenes_<pkg>.c`) | Host test | Limits |
| --- | --- | --- | --- |
| WP1 | `lists`: `compile`, `compile-execute`, `nested`, `nesting` (64 deep, the 65th ignored), `calllists` (every type, `glListBase`), `state` (state set in a list), `texture`, `arrays`, `redefine`, `delete`, `in-begin`, `errors`, `share` (gltest) | `test_gl_list.c`: encoding, every `fixed` entry round-trips, memory | `GL_MAX_LIST_NESTING` |
| WP2 | `attrib`: one scene a bit (set, push, change, pop, compare `glGet` and a picture), `all`, `depth`, `client` | `test_gl_attrib.c`: every state field belongs to exactly one group | the two stack depths |
| WP3 | `pixstore` (both directions), `rpos` (`transform`, `clip`, `lit`, `texgen`), `bitmap` (`glyph`, `move`, `invalid`, `scissor`, `textured`), `drawpix` (every format and type, `zoom`, `transfer`, `maps`, `index`, `blend`, `depth-test`), `copypix`, `zsrect` (D2), `read` additions | `test_gl_pixel.c` against a reference written from 3.6 | `GL_MAX_PIXEL_MAP_TABLE` |
| WP4 | `tex1d`, `copytex` (`image`, `sub`, `formats`, `paths`, `fsaa`), `getteximage`, `texlevel`, `proxy`, `texborder` (E4), `texindex` | `test_gl_teximage.c` over the fake's 2D blits | none |
| WP5 | `stipple` (`polygon`, `polygon-anchor`, `line`, `line-strip`, `line-factor`), `logicop` (16 ops at both depths), `edgeflag` (triangles, quads, polygon; arrays), `wide` (`lines`, `points`, `smooth-lines`, `smooth-points`: coverage sums within a tolerance), `stencil/clear-mask` | `test_gl_state.c` additions (method values) | line width and point size ranges and granularities |
| WP5b | `light/two-side`, `light/two-side-material`, `xform/vertex-w` | `test_gl_light.c`, `shader/tests` | none |
| WP6 | `eval`: `map1`, `map2`, `mesh1`, `mesh2` (three modes), `normals`, `texcoords`, `getmap`, `order-max` | `test_gl_eval.c` against de Casteljau | `GL_MAX_EVAL_ORDER` |
| WP7 | `select` (`hits`, `names`, `depth`, `clip`, `cull`, `overflow`), `feedback` (the five formats, `tokens`, `passthrough`, `overflow`) | `test_gl_swtnl.c`, `test_gl_select.c` | `GL_MAX_NAME_STACK_DEPTH` |
| WP9 | `basic/get-all`, `index` (E1), `accum` (E2) | `test_gl_get.c` | none |

**Applications** (the VM only; a pass is the expected picture through
`capshot.py` and a log without `not implemented`, `FAULT` or a GL error
line):

| Program | Looks at |
| --- | --- |
| Windows 98's screensavers: 3D Text (outline fonts, lists), 3D Pipes, 3D Flying Objects (two-sided lighting), 3D Maze, 3D Flower Box | first, each for a minute |
| NeHe 12 (lists), 13 (bitmap fonts: `glRasterPos`, `glListBase`, `glCallLists`, `glPushAttrib(GL_LIST_BIT)`), 14 and 15 (outline fonts, generation), 17 (texture fonts), 18 (quadrics), 21 (line width, smooth lines), 28 (lists), 32 (selection: picking works), 36 (`glCopyTexImage2D`), 37 (1D texture, wide lines), 43 (lists, attribute stacks); the others as regression | text readable, picking hits, blur present |
| GLQuake, the Half-Life and Unreal demos | start, a map, the log |
| Gates 8.6 and 8.8: Jedi Knight II, Elite Force, Soldier of Fortune II, Alice, Allied Assault; Serious Sam TFE and TSE | `docs/design.md` "Phases and gates"; results into `docs/gates.md` drafts for the owner |
| Regression: Quake 2, Quake III, Unreal Tournament time demos | frame rates within the noise of `docs/compat.md` (the entry branch costs nothing measurable) |

## 6. Packages, files, order

| WP | Owns (only this package edits) | Model | Depends on |
| --- | --- | --- | --- |
| WP0 | everything in section 3; afterwards `gl_int.h`, `glapi.h`, `gl/gen/*`, `tools/gen/gldispatch.py`, `caps.c`, Makefiles, `scenes.c`, `scenes_int.h`, `scenes.h` | lead | - |
| WP1 | `gl/list.c`, `gl/gen/gl_list.in`, the list hook in `gldispatch.py` (with the lead) | Fable | WP0; 3.1 for images |
| WP2 | `gl/attrib.c` | Opus | WP0 |
| WP3 | `gl/pixel.c`, `rpos.c`, `drawpix.c`, `meta.c`, `fb.c` | Fable | WP0; WP7a for `rpos/lit` |
| WP4 | `gl/tex.c`, `teximage.c` | Opus | WP0; 3.1 |
| WP5 | `gl/hwstate.c`, `state.c`, `imm.c`, `arrays.c`, `draw.c`, `clear.c` | Opus | WP0 |
| WP5b | `shader/frontend/*`, `gl/ffmap.c`, `light.c` | Fable | WP0; WP5 merged |
| WP6 | `gl/eval.c` | Opus | WP0 |
| WP7a | `gl/swtnl.c` | Fable | WP0 |
| WP7 | `gl/select.c` | Fable | WP7a, WP3, WP5 |
| WP8 | `gl32/*`, `tools/win98/gltest/*` | Opus | WP1, WP2, WP3 |
| WP9 | `gl/get.c`, `index.c`, `accum.c`, `util.c` | Opus | WP0; last pass after all |
| WP10 | every `*.md` | Opus | each merge |

Each package also owns its `gl/tests/scenes_<pkg>.c` and
`gl/tests/test_gl_<pkg>.c`.

**Shared files.** A package that needs a field, an enum, a cap, an
entry in `gls_gl`, a derive rule or a hook in a file it does not own
asks the lead, who commits it on `gl11`; the package rebases. A change
of one hunk in another package's file (WP5b in `imm.c`) goes through
that package or after its merge. Nobody but WP10 edits documents.

**Order.** WP0; then in parallel WP1, WP2, WP3 (3.1 merged as soon as it
passes), WP4, WP5, WP6, WP7a, WP9; then WP5b, WP7, WP8; then WP9's last
pass, the `caps.c` rows, the applications. WP2 is merged after the
packages that add state have named their fields (all are in WP0's
header, so it can be written at once) and gets a final review against
the merged tree.

## 7. Integration, review, test

1. A package works in its own worktree and branch:
   `git worktree add ../nvlegacy-wt/<wp> -b gl11-<wp> gl11`; small
   commits `p8: gl: <wp>: ...`. Tools and output go under the main
   checkout's gitignored `tmp/gl11/<wp>/`, never `/tmp`.
2. Before asking for a merge, in the worktree: `make test`, `make
   gen-stale`, `make gl-ref-check` (its scenes pass on Mesa or print a
   reasoned `known`), `make win98`, `make watcom-check` if core/ or
   shader/ changed, and its scenes on the card:
   `flock tmp/card.lock build/gl-gpu <groups>`.
3. **The card is one.** Linux card runs need the VM off, guest runs
   need it on. Every card or VM session, of any agent, runs inside
   `flock tmp/card.lock <script>` (blocking)
   for its whole duration; the holder establishes the state it needs
   (VM off: `nvremote poweroff`, card on vfio; or `tools/vm/cycle.sh`)
   and assumes nothing about the state it finds. Sessions are short and
   batched. Nothing but capd reads the capture device; pictures come
   from `tools/vm/capshot.py`.
4. Review: an agent that did not write the package reads the diff
   against GL 1.1's text (Fable for WP1, WP2, WP3, WP5b, WP7; Opus for
   the rest), with the specification section numbers in its findings.
5. The lead merges (`git merge --no-ff gl11-<wp>`) into `gl11`, then in
   the main checkout: `make test`, `make win98`, full `gl-gpu` under the
   lock (every group, every configuration, 0 failures), then in the VM
   under the lock `tools/vm/cycle.sh` and `tools/vm/glrun.sh gltest`
   with the package's groups, then `gltest` whole. A failure goes back
   to the package; a merge is reverted rather than left red.
6. Limits: after the card and the guest pass, the lead moves the row in
   a commit of `caps.c` alone.
7. At the end: `make hw-test` whole, `tools/vm/gates.sh`, the
   applications of section 5, WP10's last pass, a summary for the owner
   in `tmp/gl11/REPORT.md`. Nothing is pushed.

## 8. Measurements on the card

Each is a scene or a short `gl-gpu` experiment, recorded in
`docs/hw/3d.md`:

| # | Question | If the answer is no |
| --- | --- | --- |
| M1 | polygon stipple: bit and row order, anchored to the window, per pixel under FSAA | a 32x32 pattern texture and a kill in the pixel program (a key bit) |
| M2 | line stipple: the factor's encoding, the counter's reset per `GL_LINES` segment and its run along strips, in polygon mode `GL_LINE` | record the difference as a deviation |
| M3 | logic operations on BGRA8 and B5G6R5, with dither | off at 16 bpp with a log line |
| M4 | `EDGEFLAG` between index runs inside one begin/end | split the primitive on the CPU into the flagged edges for unfilled modes |
| M5 | wide lines and points against GL 3.3/3.4; the smooth forms' coverage | keep the range at 1 and record |
| M6 | a 2D blit from the colour buffer into a tiled level with reversed rows and BGRA8 or B5G6R5 to RGBA8 | band-wise blits a row at a time, or the read-back path only |
| M7 | `CLEAR_BUFFERS` honours the stencil mask | the quad |
| M8 | `VERTEX_TWO_SIDE_ENABLE` with BFC0 linked | two passes with culling |
| M9 | `POLYGON_SMOOTH_ENABLE` | E5 |

## 9. Risks and open questions

- **The entry branch** for lists is in every list-able entry, also
  `glVertex3f`. Expected below the noise; the regression runs decide. If
  it shows, the hot entries get a second table reached through a
  context pointer.
- **Lists replay through `gli_X`**, not pre-assembled vertices: correct,
  not fast. A program that draws its world from lists (none on the
  list) would want vertex runs compiled into ring copies; left open.
- **WP2 against moving state**: a field added outside WP0's header is
  missed by the stacks. `test_gl_attrib.c` fails on a field without a
  group.
- **Selection and feedback** depend on a second implementation of
  lighting and clipping; the interpreter comparison bounds the risk. If
  WP7 is not green at the end, selection and feedback become exception
  E6 with the stub behaviour, and NeHe 32 is recorded as not working.
- **The scratch texture and FSAA**: pixel rectangles under forced FSAA
  write every sample through the quad; the depth and stencil
  read-modify-write must expand to the block. Judged by `fsaa`
  configurations of `drawpix` and `zsrect`.
- **`FF_KEY_VERSION` 10** invalidates nothing persistent (the caches are
  per process); the Direct3D digest is the guard.
- **Decided without the owner, for review**: E2 (no accumulation
  buffer, because it needs new pixel formats); E4 (borders dropped);
  D1; `GL_MAX_EVAL_ORDER` 30, list nesting 64, stack depths 16, name
  stack 64, pixel maps 256; line width to 10 and point size to 64 if M5
  allows.
- **Open for the owner**: whether an accumulation buffer with its pixel
  formats is wanted; whether `GL_VERSION` stays "1.1.0" (it does in this
  plan); whether gates 8.6/8.8 are recorded by the taskforce's runs or
  repeated with the owner at the screen (the plan prepares the evidence
  and leaves `docs/gates.md` to the owner).
