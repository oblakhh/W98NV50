# gl/: the OpenGL implementation

`gl/` is nv50-legacy's OpenGL: a native OpenGL 1.1 fixed-function
implementation with the extensions Quake 2, the Quake III-engine games
and the Unreal-engine renderers use. It is portable C behind a narrow
interface (`gl_drv.h`); the Windows shell `gl32/` makes it the
installable client driver `nv50gl.dll` that Windows 98's `OPENGL32.DLL`
loads, and `tools/linux/gl-gpu` runs it on the card from Linux. Every
draw runs a program pair from the shader compiler's fixed-function
generators. How it is built and why is `design.md`; the shell is
`gl32/README.md`; how games use it is `docs/compat.md`.

## What it implements

- **GL 1.1** with `GL_VERSION` "1.1.0 nv50-legacy <release>":
  immediate mode with every vertex, colour, texture coordinate and normal
  form; vertex arrays (`glDrawArrays`, `glDrawElements`,
  `glArrayElement`, `glInterleavedArrays`); the matrix stacks; the
  viewport, depth range, scissor; alpha, depth and stencil tests,
  blending, colour mask, culling, polygon mode and offset, flat and
  smooth shading, the 16-bpp dither; 2D textures by name with mipmaps,
  every filter, `GL_REPEAT` and `GL_CLAMP`, every GL 1.1 colour format
  and type, the five environment modes; lighting and materials with
  colour material; texture coordinate generation and the texture matrix
  with projected coordinates; user clip planes; fog; `glReadPixels` of
  colour, depth and stencil; `glGet*`, `glIsEnabled`, `glGetTexParameter`,
  `glGetTexEnv`, `glHint` (kept, not followed); `glCallList` as a call of
  a list that is not defined.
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

- **Limits**: `GL_MAX_MODELVIEW_STACK_DEPTH` 32, projection and texture
  stacks 2 (`xform/stacks`); `GL_MAX_VIEWPORT_DIMS` 8192
  (`xform/viewport-max`); `GL_MAX_TEXTURE_SIZE` 4096 (`tex/max-size`);
  points and lines of one pixel (`basic/points`, `basic/lines`);
  `GL_SUBPIXEL_BITS` 4 (`basic/centres`); `GL_MAX_TEXTURE_UNITS_ARB` 2
  (`mtex/units`); `GL_MAX_CLIP_PLANES` 6 (`clip/six`);
  `GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT` 16 (`aniso/max`);
  `GL_MAX_TEXTURE_LOD_BIAS_EXT` 15 (`lodbias/max`); `GL_MAX_LIGHTS` 8
  (`light/eight`); `GL_MAX_CUBE_MAP_TEXTURE_SIZE_ARB` 2048
  (`cube/max-size`).
- **Not implemented** (106 of the 336 GL 1.1 entries are stubs): display
  list creation (`glNewList`, `glEndList`, `glGenLists`, `glListBase`),
  attribute stacks (`glPushAttrib`, `glPopAttrib`, the client forms),
  pixel rectangles (`glDrawPixels`, `glCopyPixels`, `glBitmap`,
  `glRasterPos*`, `glPixelZoom`, pixel transfer and maps), 1D textures,
  `glCopyTex*`, `glGetTexImage`, `glGetTexLevelParameter*`, colour-index
  mode (`glIndex*`, `glIndexMask`, `glClearIndex`), evaluators
  (`glMap*`, `glEvalCoord*`, `glEvalMesh*`, ...), selection and feedback
  (`glRenderMode`, `glSelectBuffer`, the name stack,
  `glFeedbackBuffer`, `glPassThrough`), the accumulation buffer, line and
  polygon stipples, `glLogicOp`, `glEdgeFlag`, `glPrioritizeTextures`,
  `glAreTexturesResident`. The full list is the generated table
  (`gen/gl_entries.c`, the entries calling `gl_stub_hit`).

**The stub policy.** Every one of the 336 entries exists. An entry that
is not implemented sets `GL_INVALID_OPERATION` and logs `gl: glXxx not
implemented` once a process; `glEnable` of a capability that is not drawn
is recorded and logged once. GL 1.1's core cannot be hidden behind a
cap, so a game that needs a stub says so in the log, and the version
string stays "1.1.0". A stub is implemented when a program needs it;
the open list is `docs/open-points.md`, "OpenGL".

## Files

| File | What |
| --- | --- |
| `gl_drv.h` | the interface a shell uses: open, contexts, drawables, make current, the table, extension lookup, present, wait, finish, swap interval, lost |
| `gl_os.h` | what gl/ needs from its host: memory, log, buffer objects, the channel and fences, time, the front present, the tab's forced anisotropy and FSAA, free VRAM, options |
| `gl_int.h` | internal structures: the screen, contexts, drawables, state, texture objects, the vertex layouts, sizes and limits |
| `glapi.h` | GL 1.1 types and the enum values gl/ uses (checked against Mesa's `GL/gl.h` by `make gen-check`) |
| `context.c` | the process's screen, contexts, drawables, the current context, kicks and fences, the vertex ring |
| `state.c` | the state tracker: GL 1.1's per-fragment, rasterisation and pixel-store state with its initial values, the dirty groups |
| `get.c` | `glGet*` for the state gl/ keeps |
| `caps.c` | what is reported, each row with its scene; the strings |
| `matrix.c` | the matrix stacks, user clip planes |
| `imm.c` | `glBegin`/`glEnd` and the current vertex attributes |
| `arrays.c` | vertex arrays and the locked arrays |
| `draw.c` | the program cache, constants, the draw, the batch kick |
| `ffmap.c` | GL state into the fixed-function generators' state block and constants |
| `hwstate.c` | GL state into 3D-class methods |
| `tex.c` | texture objects, images, parameters, environments (combine), uploads, TIC/TSC entries, cube maps |
| `light.c` | lighting state |
| `texgen.c` | texture coordinate generation state |
| `fb.c` | a drawable's buffers, forced FSAA, `glClear`, `glReadPixels`, the copy out |
| `util.c` | log formatting, memory, errors, float maths (no C runtime) |
| `gen/` | `gl11.in` (the 336 entries in `GLDISPATCHTABLE` order), `gl_impl.in` (the implemented ones), `glext.in` (extension entries) and the generated `gl_entries.[ch]` |
| `tests/` | host tests, the fake channel (`fake.c`), the scenes (`scenes.c`) |

## Build

- `make` builds `build/libgl.a` with GCC, the host tests, `build/gl-gpu`
  and `build/gl-ref`. gl/ is not compiled with Open Watcom (CLAUDE.md
  rule 2 names `core/` and `shader/`).
- `make win98` builds nv50gl.dll from gl/, `gl32/`, `shader/` and
  `pushbuf/` with MinGW (`gl32/Makefile`).
- `make gen-gl` regenerates `gen/gl_entries.[ch]` from the committed
  inputs (`tools/gen/gldispatch.py`); `make gen-stale` checks they match;
  `make gen-check` compares the table with Mesa's `gldrv.h` and ReactOS's
  `glfuncs.h`, the enums with Mesa's `GL/gl.h`, the extension entries
  with Mesa's `glext.h` (needs `ref/`).

## Test

| Check | Where | What |
| --- | --- | --- |
| `make test` | host | `tests/test_gl_*`: matrices, state and emitters, immediate mode, arrays and the vertex fetch, textures and their storage, environments and combine against references from the specifications, fog, lighting, coordinate generation, cube maps, LOD, anisotropy, read-back, forced FSAA, the swap's bookkeeping, statistics, the generated table and the strings, the float maths; `test_gl_scenes` runs every scene over the fake channel without a GL error |
| `make gl-ref-check` | host | the scenes on the host's Mesa (llvmpipe), a check of the scenes' own models |
| `make hw-test` | the card | `build/gl-gpu`: every scene group in three buffer configurations, under forced FSAA 2x/4x/8x, `GlClampSpec` and forced anisotropy |
| `gltest` | the guest | the scenes through `OPENGL32.DLL` and the ICD, plus the WGL cases (`tools/win98/gltest`, `docs/testing.md`) |

The scenes (`tests/scenes.c`, 142 scenes in 29 groups: `basic`, `xform`,
`raster`, `read`, `tex`, `arrays`, `cva`, `mtex`, `envadd`, `clip`,
`stencil`, `bgra`, `lists`, `compat`, `fog`, `fogdist`, `aniso`,
`combine`, `combine4`, `lodbias`, `texlod`, `edge`, `light`, `material`,
`texgen`, `texmat`, `cube`, `swap`, `fsaa`) draw through the GL API only
and judge their read-back against pictures they compute from GL's rules.

## How caps follow tests

An extension, a pixel format or a limit is reported only when the scene
its `caps.c` row names passes on the card and in the guest (CLAUDE.md
rule 1). New code lands with its row in `pending[]` or
`pending_limits[]`, where it works under `GL_OPT_EXT_TEST` (gl-gpu and
the host tests) but is not reported; after `gl-gpu` and `gltest` pass
on a build carrying the row, the row moves into `exts[]` or `limits[]`
in a commit of `caps.c` alone. `design.md` section 9 has the details and
the pixel formats.
