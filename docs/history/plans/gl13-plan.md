# Plan: OpenGL 1.2.1 and OpenGL 1.3

The plan for the step after `docs/roadmap.md` item 2: the ICD goes from
OpenGL 1.1 to 1.2.1 and then to 1.3, each version complete with recorded
exceptions and tested before `GL_VERSION` names it (the owner's version
rule). It is written for agents that work **one at a time** on branch
`gl13` (made from `gl11`); the lead merges each package after its tests
and a review. Decided 2026-11-22 on the code as of commit d17c17f.
OpenGL 1.4 is not part of it: it is decided later, only if a game needs
it.

Read first: `CLAUDE.md` (rules 1, 2, 4, 5 and the documentation rules),
`docs/history/plans/gl11-plan.md` (the procedure this plan repeats),
`gl/README.md`, `gl/design.md` (sections 5, 7, 9, 10, 12), `gl/caps.c`,
`gl32/README.md`, `docs/ddi/runtime.md` 15a, `docs/testing.md` 2.6, 2.7,
3.2, 3.3, `shader/frontend/design.md`, `pushbuf/g3d_tex.h`. The texts
judged against are the OpenGL 1.2.1 and 1.3 specifications (Khronos
registry; the lead puts both PDFs into `tmp/gl13/spec/` once) and, as
the second opinion, Mesa (`ref/mesa/src/mesa/main/`) and its nv50 driver
(`ref/mesa/src/gallium/drivers/nouveau/nv50/`).

## Contents

1. Where it stands: the inventory
2. Classification, exceptions, the version steps
3. Foundation (WP0)
4. Design by package
5. Tests
6. Packages, files, order
7. Integration, review, test
8. Measurements on the card
9. Exit criteria per version
10. Risks and open questions

## 1. Where it stands: the inventory

`GL_VERSION` is "1.1.0 nv50-legacy <release>". Much of 1.2 and 1.3 is
already there as extensions (`gl/caps.c`), each with its scene; the
table says what each core feature still needs. "Gate" means: the code
exists and is accepted only while its extension row is reported; it must
also be accepted by version.

### OpenGL 1.2 (and 1.2.1)

| Feature (1.2 section) | Today | Missing |
| --- | --- | --- |
| 3D textures (3.8.1, 3.8.2, 6.1.3, 6.1.4): `glTexImage3D`, `glTexSubImage3D`, `glCopyTexSubImage3D`, `GL_TEXTURE_3D` binding and enable, `GL_PROXY_TEXTURE_3D`, `GL_TEXTURE_WRAP_R`, `GL_TEXTURE_DEPTH`, `GL_MAX_3D_TEXTURE_SIZE`, `GL_UNPACK/PACK_SKIP_IMAGES`, `GL_UNPACK/PACK_IMAGE_HEIGHT` | nothing: `pushbuf/g3d_tex` lays out 2D chains and cubes only; `wrap_r` is kept and answered; the shader IR has `IR_TEX_3D` (interpreter and code generator), never run on the card (the HAL offers no volume textures) | everything: storage layout, TIC entry, slice uploads, the target in every texture path (bind, enable order, parameters, image, sub-image, copy, get, level parameters, proxy, completeness, attribute stacks, lists, `gl_drv_copy`), the r coordinate into the sampler (the wide vertex layout has it) |
| BGRA (`GL_BGR`, `GL_BGRA`; 3.6.4) | `GL_EXT_bgra`, in the pixel core for every path | gate by version |
| Packed pixel types (3.6.4, tables 3.6-3.8, 3.11; 4.3.2): `UNSIGNED_BYTE_3_3_2`, `_2_3_3_REV`, `UNSIGNED_SHORT_5_6_5(_REV)`, `_4_4_4_4(_REV)`, `_5_5_5_1`, `_1_5_5_5_REV`, `UNSIGNED_INT_8_8_8_8(_REV)`, `_10_10_10_2`, `_2_10_10_10_REV` | none (`gl/pixel.c` knows the eight GL 1.1 types) | unpack and pack in the pixel core, so every path gets them: `glTexImage*`, `glTexSubImage*`, `glDrawPixels`, `glReadPixels`, `glGetTexImage`, the image nodes of lists; the format/type pairing error (`GL_INVALID_OPERATION`) |
| Normal rescaling (`GL_RESCALE_NORMAL`, 2.10.3) | `GL_EXT_rescale_normal` | gate by version |
| Separate specular colour (`GL_LIGHT_MODEL_COLOR_CONTROL`, `GL_SEPARATE_SPECULAR_COLOR`, `GL_SINGLE_COLOR`; 2.13.1, colour sum 3.9) | refused (`gl/design.md` 12); the generators have both forms: `FFVS_GLL_SUMSPEC` (today's single colour) and without it the specular term in `COLOR1` (and `BCOLOR1` under two-sided lighting), added after the stages by `ffps_key.specular_add` | the state, `ffmap.c`'s choice, the CPU pipeline's two colours, feedback and the raster position, tests |
| Texture coordinate edge clamping (`GL_CLAMP_TO_EDGE`) | `GL_EXT_texture_edge_clamp` | gate by version |
| Texture LOD control (`GL_TEXTURE_MIN_LOD`, `MAX_LOD`, `BASE_LEVEL`, `MAX_LEVEL`) | `GL_SGIS_texture_lod` | gate by version |
| `glDrawRangeElements`, `GL_MAX_ELEMENTS_VERTICES`, `GL_MAX_ELEMENTS_INDICES` | the entry, by `GL_EXT_draw_range_elements` | gate by version; the two limits (rule 1) |
| New `glGet` names: `GL_ALIASED_POINT_SIZE_RANGE`, `GL_SMOOTH_POINT_SIZE_RANGE`, `GL_SMOOTH_POINT_SIZE_GRANULARITY`, `GL_ALIASED_LINE_WIDTH_RANGE`, `GL_SMOOTH_LINE_WIDTH_RANGE`, `GL_SMOOTH_LINE_WIDTH_GRANULARITY`, `GL_TEXTURE_BINDING_3D`, `GL_LIGHT_MODEL_COLOR_CONTROL`, the pixel store's four, the limits above | none | `get.c`, `caps.c`, `gettab.h` |
| The imaging subset (`GL_ARB_imaging`: colour tables, convolution, histogram, minmax, colour matrix, `glBlendColor`, `glBlendEquation`) | none | **not offered** (optional in 1.2 and 1.3; section 2, X1) |
| 1.2.1: `GL_ARB_multitexture` as the first ARB extension | reported, 2 units | nothing |

### OpenGL 1.3

| Feature (1.3 section) | Today | Missing |
| --- | --- | --- |
| Multitexture as core (2.7, 2.8, 2.10.2): `glActiveTexture`, `glClientActiveTexture`, `glMultiTexCoord{1,2,3,4}{s,i,f,d}(v)`, `GL_MAX_TEXTURE_UNITS` (minimum 2), `GL_ACTIVE_TEXTURE`, `GL_CLIENT_ACTIVE_TEXTURE` | `GL_ARB_multitexture`, 2 units; the ARB-named entries in `gl/gen/glext.in` | the 34 core-named entries (`DrvGetProcAddress` serves only names of `glext.in` whose row is reported), gate by version |
| Cube maps (3.8.6, 3.8.13) | `GL_ARB_texture_cube_map` (same numbers) | gate by version; `GL_PROXY_TEXTURE_CUBE_MAP` (today `GL_INVALID_OPERATION`) |
| Texture environment add (`GL_ADD`) | `GL_EXT_texture_env_add` | gate by version |
| Texture environment combine (3.8.12) | `GL_EXT/ARB_texture_env_combine` (the ARB operand set, `GL_SUBTRACT`) | gate by version |
| Dot3 (`GL_DOT3_RGB`, `GL_DOT3_RGBA`) | not in gl/; the pixel generator has `FF_D3DTOP_DOTPRODUCT3` (4 (a - 0.5) . (b - 0.5), replicated into the colour mask) | the combine functions, the RGBA form (alpha too, the alpha function ignored), scales |
| Border clamp (`GL_CLAMP_TO_BORDER`; 3.8.4) | not in gl/; `G3D_WRAP_BORDER` and the TSC's border colour exist (`g3d_tsc_entry`), used by the HAL and by `GlClampSpec` | the wrap mode, the border colour per storage format (the TIC swizzles), tests |
| Transpose matrices (2.10.2): `glLoadTransposeMatrix{f,d}`, `glMultTransposeMatrix{f,d}`, `GL_TRANSPOSE_MODELVIEW/PROJECTION/TEXTURE/COLOR_MATRIX` | none | four entries, the queries (the colour matrix is the imaging subset's: X1) |
| Compressed textures (3.8.3, 6.1.4): `glCompressedTexImage1D/2D/3D`, `glCompressedTexSubImage1D/2D/3D`, `glGetCompressedTexImage`, the generic internal formats `GL_COMPRESSED_ALPHA/LUMINANCE/LUMINANCE_ALPHA/INTENSITY/RGB/RGBA`, `GL_TEXTURE_COMPRESSION_HINT`, `GL_NUM_COMPRESSED_TEXTURE_FORMATS`, `GL_COMPRESSED_TEXTURE_FORMATS`, `GL_TEXTURE_COMPRESSED`, `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` | none in gl/ (the HAL samples DXT1/3/5: `G3D_TF_DXT*`) | the whole API. 1.3 names no specific format: `GL_NUM_COMPRESSED_TEXTURE_FORMATS` has the minimum 0, and a generic internal format that finds no compressed format is replaced by its base format (3.8.1). So the API is complete with zero formats (section 2, X3) |
| Multisample (3.2.1, 4.1.3, 4.1.11; table 6.x): `GL_MULTISAMPLE` (initially on), `GL_SAMPLE_ALPHA_TO_COVERAGE`, `GL_SAMPLE_ALPHA_TO_ONE`, `GL_SAMPLE_COVERAGE`, `glSampleCoverage`, `GL_SAMPLE_BUFFERS`, `GL_SAMPLES`, `GL_MULTISAMPLE_BIT` | `glEnable(GL_MULTISAMPLE_ARB)` is `GL_INVALID_ENUM` (NeHe 46); the driver tab's forced FSAA works below GL | the state. 1.3 lets `GL_SAMPLE_BUFFERS` be 0 (no multisample pixel format); then the state is kept and has no effect (section 2, X4) |
| New `glGet` names and the attribute bit of the above | none | `get.c`, `attrib.c`, `gettab.h` |

### Entry points and the version string

- `OPENGL32.DLL` exports GL 1.1 only; a program reaches later entries
  through `wglGetProcAddress`, which calls `DrvGetProcAddress(name)`
  (`docs/ddi/runtime.md` 15a) and that `gl_caps_get_proc`: a name of
  `gl/gen/glext.in` is handed out while the extension its line names is
  reported. A core-named entry (`glActiveTexture`, `glTexImage3D`) has no
  line today and answers NULL. The functions are plain `GLAPIENTRY`
  functions of the DLL, not table slots.
- New entries: 1.2 has 4 without the imaging subset (`glDrawRangeElements`
  exists); 1.3 has 46 (2 + 32 multitexture, 4 transpose, 1 sample
  coverage, 7 compressed).
- What the games do with `GL_VERSION` (`docs/compat.md`): the Quake III
  engine games, Unreal Tournament, UT2003, Serious Sam and Half-Life print
  it and decide by extension names; none of the logs read so far shows a
  version comparison. Two programs already take GL 1.2 behaviour without
  asking (Unreal Tournament: `GL_TEXTURE_MAX_LEVEL`, `GL_CLAMP_TO_EDGE`;
  UT2003: `GL_RESCALE_NORMAL`, `GL_TEXTURE_WRAP_R`, `glDrawRangeElements`),
  which a 1.2 version makes legitimate. A higher version can still switch
  a code path nobody has seen: WP5 and WP8 read the renderers' strings
  first and the regression runs of section 5 follow each version step.

## 2. Classification, exceptions, the version steps

Everything in section 1's "Missing" column is implemented, except:

| # | Exception | Behaviour (how a program sees it) | Why |
| --- | --- | --- | --- |
| X1 | The imaging subset (1.2 3.6.2 and 4.1.7's blend colour and equation) | `GL_EXTENSIONS` has no `GL_ARB_imaging`; its entries are NULL from `wglGetProcAddress`; its enums are `GL_INVALID_ENUM` | optional in 1.2 and 1.3 (the specification's own flag is the extension string). Blend colour and equation become core in 1.4 and have hardware methods; they are added as `GL_EXT_blend_color`/`GL_EXT_blend_minmax`/`GL_EXT_blend_subtract` rows if a game asks |
| X2 | 3D texture borders | as E4 of GL 1.1: `border` 1 accepted, the border texels dropped, sizes and `GL_TEXTURE_BORDER` keep it | E4's reason; 3D borders have no user |
| X3 | Specific compressed formats | none: `GL_NUM_COMPRESSED_TEXTURE_FORMATS` 0. A generic compressed internal format stores its base format uncompressed, `GL_TEXTURE_COMPRESSED` false; `glCompressedTexImage*` is `GL_INVALID_ENUM` for every format; `glGetCompressedTexImage` and `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` are `GL_INVALID_OPERATION` (no level is compressed). All of this is 1.3's letter, not a deviation | S3TC stays not offered (`docs/history.md` "Overturned and parked"). The code is laid out so that S3TC is later a format table row plus a raw upload (section 4, WP6) |
| X4 | Multisample buffers | no pixel format has one: `GL_SAMPLE_BUFFERS` 0, `GL_SAMPLES` 0. The enables and `glSampleCoverage` are kept, answered, pushed and popped and have no effect, as 1.3 says for `GL_SAMPLE_BUFFERS` 0. The driver tab's forced FSAA stays invisible to GL: under it `GL_SAMPLE_BUFFERS` is still 0 and `glDisable(GL_MULTISAMPLE)` does not turn it off. No `GL_ARB_multisample`, `WGL_ARB_multisample`, `WGL_ARB_pixel_format` | a multisample format is reachable only through `wglChoosePixelFormatARB` (a WGL extension family with `wglGetExtensionsStringARB`, none of which exists here) and new pixel formats, a risk to the passed gates (E2's argument); any game gets FSAA from the tab |
| X5 | A texture with a border under `GL_CLAMP_TO_BORDER` | samples the constant `GL_TEXTURE_BORDER_COLOR`, not border texels | E4 |

Carried over unchanged from GL 1.1 (`gl/design.md` 12): E1 colour index,
E2 accumulation, E3 `glMaterial` inside `glBegin`, E4 borders, D1 and D2
pixel rectangles, `GL_CLAMP` as clamp-to-edge unless `GlClampSpec`, the
level-chain rule, one GL thread, two texture units (1.3's minimum).

**Deviation the plan removes:** `GL_TEXTURE_WRAP_R` under a 1.1 string
and the refused `GL_LIGHT_MODEL_COLOR_CONTROL`.

**Extension names.** The core features are reached by version. Four
names are added to `GL_EXTENSIONS` because programs of the era ask by
name and each is a row over a scene that exists anyway:
`GL_EXT_texture3D` (with the three `EXT`-named entries),
`GL_EXT_separate_specular_color`, `GL_ARB_texture_env_dot3`,
`GL_ARB_texture_border_clamp`. The string is then 482 bytes (382 today);
it stays below 512 (`gl/design.md` 7; `test_gl_table` checks it). Not
added, a row each if a program asks: `GL_EXT_packed_pixels`,
`GL_ARB_transpose_matrix`, `GL_ARB_texture_env_add`,
`GL_SGIS_texture_edge_clamp`, `GL_EXT_texture_env_dot3` (other numbers
and no scale: not this code), `GL_ARB_texture_compression` (zero
formats: no use), `GL_ARB_multisample` (X4).

**The version steps.** `GL_VERSION` changes twice, each time in a commit
of `gl/caps.c` alone, after section 9's criteria:

1. "1.2.1 nv50-legacy <release>" after WP1-WP5;
2. "1.3.0 nv50-legacy <release>" after WP6-WP8.

If a version's criteria cannot be met (the hard case is 3D textures on
the card, section 8 M1), the features that pass stay reachable through
their extension rows, the version string stays, and the owner decides.

## 3. Foundation (WP0, the first agent)

One commit series on `gl13` that changes no behaviour at the reported
version (`make test`, `make gl-ref-check`, `make win98`, `make gen-stale`
unchanged; one `gl-gpu` and one `gltest` run).

1. **The version as a cap** (`gl/caps.c`, `gl_int.h`):
   `#define GL_CORE_REPORTED 11` and `GL_CORE_BUILT 11` (raised by the
   packages' merges to 12, then 13) and
   `int gl_caps_core(u32 v)`: true when `v <= GL_CORE_REPORTED`, or under
   `GL_OPT_EXT_TEST` when `v <= GL_CORE_BUILT` (the rule of `pending[]`:
   gl-gpu and the host tests run a built version before it is reported;
   `GL_VERSION` and `GL_EXTENSIONS` never name it early).
   `gl_caps_string(GL_VERSION)` is built from `GL_CORE_REPORTED` ("1.1.0",
   "1.2.1", "1.3.0"). `gl_caps_has_ext("GL_VERSION_1_2")` and
   `"GL_VERSION_1_3"` answer `gl_caps_core`. `caps.c`'s header comment
   and `gl/design.md` 9 say "GL's core is a cap by version" from here on.
2. **Gates.** Every check of the form `gl_caps_has_ext("X")` for a
   feature that 1.2 or 1.3 makes core becomes `gl_caps_has_ext("X") ||
   gl_caps_core(n)` through one helper per feature in `gl_int.h`
   (`gl_has_bgra`, `gl_has_edge_clamp`, `gl_has_texlod`,
   `gl_has_rescale`, `gl_has_range` = 12; `gl_has_mtex`, `gl_has_cube`,
   `gl_has_envadd`, `gl_has_combine` = 13). No behaviour changes while
   `GL_CORE_BUILT` is 11.
3. **Entries** (`gl/gen/glext.in`, `tools/gen/gldispatch.py`): the fourth
   column takes `GL_VERSION_1_2`/`GL_VERSION_1_3`. Added lines: 1.2
   `TexImage3D`, `TexSubImage3D`, `CopyTexSubImage3D` and their `EXT`
   names (`GL_EXT_texture3D`); 1.3 `ActiveTexture`, `ClientActiveTexture`,
   the 32 `MultiTexCoord*`, `LoadTransposeMatrixf/d`,
   `MultTransposeMatrixf/d`, `SampleCoverage`, `CompressedTexImage3D/2D/1D`,
   `CompressedTexSubImage3D/2D/1D`, `GetCompressedTexImage`. New
   `derive_ext` rules: a core multitexture name to its ARB function, the
   `EXT` 3D names to the core ones, the d transposes to the f ones.
   The entries with a body of their own go into `gl_impl.in` under their
   file with skeletons that call `gl_stub_hit` (`TexImage3D`,
   `TexSubImage3D`, `CopyTexSubImage3D` in `teximage.c`;
   `LoadTransposeMatrixf`, `MultTransposeMatrixf` in `matrix.c`;
   `SampleCoverage` in `state.c`; the seven compressed ones in a new
   `gl/texcomp.c`) and into `gl/gen/gl_list.in`: `TexImage3D`,
   `TexSubImage3D` and the six `CompressedTex*` `custom`,
   `CopyTexSubImage3D` and `SampleCoverage` `fixed`, the transposes
   `fixed m:16`, `GetCompressedTexImage` `now`. `make gen-check` checks
   every new signature against `ref/mesa`'s `glext.h`.
4. **Enums** (`gl/glapi.h`): every 1.2 and 1.3 name of section 1 (checked
   by `make gen-check`).
5. **State up front** (`gl/gl_int.h`, each field with its attribute
   group, and its row in `attrib.c`'s `gl_attrib_fields` so that
   `test_gl_attrib` stays green): `st.light_color_control`
   (`GL_LIGHTING_BIT`); `GLC_TEXTURE_3D` in `unit_en` (`GL_TEXTURE_BIT`,
   `GL_ENABLE_BIT`); `GLC_MULTISAMPLE`, `GLC_SAMPLE_ALPHA_TO_COVERAGE`,
   `GLC_SAMPLE_ALPHA_TO_ONE`, `GLC_SAMPLE_COVERAGE` and
   `st.sample_coverage`, `st.sample_invert` (`GL_MULTISAMPLE_BIT`, a new
   group in `attrib.c`; the enables also `GL_ENABLE_BIT`);
   `st.hint_tex_compression` (`GL_HINT_BIT`); `struct gl_pixelstore` gets
   `skip_images`, `image_height`; the context gets `def_3d`,
   `bound_3d[GL_TEX_UNITS]`, a third proxy row; `struct gl_tex_image` and
   `struct gl_texobj` get a depth (`d`, `d0`). The new caps are in
   `GLC_DRAWN_MASK` only once their package draws them.
6. **Limits** (`caps.c` `pending_limits[]`): `GL_MAX_3D_TEXTURE_SIZE`
   (`tex3d/max-size`), `GL_MAX_ELEMENTS_VERTICES`,
   `GL_MAX_ELEMENTS_INDICES` (`arrays/range-max`), the four 1.2 range and
   granularity names (`wide/points`, `wide/lines`, same values as today's
   rows), `GL_MAX_TEXTURE_UNITS` and `GL_MAX_CUBE_MAP_TEXTURE_SIZE` are
   the ARB rows' numbers. Pending extension rows: the four names of
   section 2 with their scenes.
7. **Scenes and harnesses**: `struct gls_gl` gets the new entries (NULL
   when the GL has none); `gls_core(n)` tells a scene which version it may
   use: gl-gpu and `test_gl_scenes` from `gl_caps_core`, gl-ref and gltest
   from the `GL_VERSION` they read. A scene of a later version prints
   "not offered" and counts nothing when `gls_core` says no. New empty
   tables `gls_scenes_pix12`, `_tex3d`, `_spec`, `_core12`, `_core13`,
   `_tex13` in `gl/tests/scenes_<pkg>.c`, in `gls_run`'s order.
   `gettab.h` rows get a version field (11, 12, 13); `test_gl_get` and
   `basic/get-all` walk the rows up to the version in force.

## 4. Design by package

Common rules as in the GL 1.1 plan: portable C99 as gl/ is (GCC 32/64-bit
and MinGW; no C runtime beyond `memcpy`/`memset`/`memcmp`, `gl_alloc`,
`util.c`'s maths, `gl_log`); changes in `shader/` also pass `make
watcom-check` (rule 2) and keep `test_ffkeys`' Direct3D digest
`1db68e48`; `pushbuf/` keeps compiling for the HAL (`make win98`, the
HAL's tests). Every 3D-class or 2D-class sequence is checked against
Mesa's nv50 driver first (rule 5); what the card shows goes into
`docs/hw/3d.md` with the date (through the docs agent).

### WP1 Pixels of 1.2: `gl/pixel.c`, `gl/fb.c`, `gl/drawpix.c` (Opus)

- **Packed types** in the pixel core. `gl_px_esize` gives 1, 2, 4 for
  the twelve types (a group is one element); a table
  `{type, element bytes, components, shift and width of each component in
  the order of 1.2's tables 3.8-3.10, reversed flag}` drives
  `gl_px_unpack_rgba`/`gl_px_pack_rgba`: an element is read with
  `rd(p, size, swap)` (so `GL_UNPACK_SWAP_BYTES` swaps the element, 3.6.4),
  each field becomes a float by f / (2^n - 1) and back by table 4.7's
  rounding; for `GL_BGR`/`GL_BGRA` the first field is blue (table 3.11).
  `gl_px_ncomp` for a packed type is 1 element a group; `gl_px_stride`,
  `gl_px_row`, `gl_px_image_bytes`, `gl_px_copy_image` follow from it, so
  lists' image nodes carry packed images without a change in `list.c`.
- **Pairing**: `gl_px_type_ok(format, type)`: 3_3_2, 2_3_3_REV, 5_6_5 and
  5_6_5_REV only with `GL_RGB`; the other eight only with `GL_RGBA` or
  `GL_BGRA`; else `GL_INVALID_OPERATION` in every image command
  (`glTexImage*`, `glTexSubImage*`, `glDrawPixels`, `glReadPixels`,
  `glGetTexImage`); a packed type with `GL_COLOR_INDEX`,
  `GL_STENCIL_INDEX` or `GL_DEPTH_COMPONENT` likewise. Without
  `gl_caps_core(12)` the types are `GL_INVALID_ENUM` as today.
- **Fast paths**: `UNSIGNED_INT_8_8_8_8_REV` with `GL_BGRA` and
  `UNSIGNED_INT_8_8_8_8` forms that are byte orders of RGBA8 or BGRA8
  under an identity transfer take the direct conversion that unsigned
  bytes take today (`gl_px_unpack_rgba8`); `UNSIGNED_SHORT_5_6_5` reads
  from a B5G6R5 drawable keep table 4.7's rounding (no shortcut).
- **The pixel store's 3D fields**: `GL_UNPACK_SKIP_IMAGES`,
  `GL_UNPACK_IMAGE_HEIGHT`, `GL_PACK_SKIP_IMAGES`, `GL_PACK_IMAGE_HEIGHT`
  in `gli_PixelStorei` and `gl_pixel_get`; `gl_px_row3(ps, w, h, format,
  type, pixels, img, row)` addresses row `row` of image `img` (3.6.4's
  formula with the image height and skip); the 2D function is its img 0
  case and ignores the two image fields, as GL says for 1D and 2D.
- `GL_BGR`/`GL_BGRA` and the 1.2 store names are accepted by
  `gl_has_bgra()` / `gl_caps_core(12)`.

### WP2 3D texture storage: `pushbuf/g3d_tex.[ch]`, `pushbuf/pb_nv50.[ch]`, `gl/tests/fake.[ch]`, a probe in `tools/linux/gl-gpu` (Fable)

The hardware half of 3D textures, written and measured before gl/ uses
it. Mesa: `nv50_miptree.c` (`nv50_tex_choose_tile_dims_helper`,
`nv50_miptree_init_layout_tiled`, `nv50_mt_zslice_offset`),
`nv50_tex.c` (`nv50_create_texture_view`), `nv50_transfer.c`
(`nv50_m2mf_rect_setup`, `nv50_2d_transfer_rect`), `nv50_resource.h`
(`NV50_TILE_SIZE_*`).

- **Layout**: `g3d_tex_level3d(f, w, h, d, l, lv)`: a level's depth is
  max(1, d >> l); the tile mode has depth bits (bits 8-11: 2, 4, 8, 16,
  32 slices a tile by Mesa's thresholds) and its height is capped at
  0x20 for a 3D texture; the level takes pitch x rows(aligned to the
  tile's height) x depth(aligned to the tile's depth) bytes; the levels
  follow each other. `struct g3d_tex_level` gets `depth` and the tile
  mode's z bits; `g3d_tex_zslice(lv, z)` is Mesa's slice offset;
  `g3d_tex_size3d`, `g3d_tex_levels3d(w, h, d)`.
- **TIC**: `G3D_TEX_3D`; `g3d_tic_entry` writes
  `NV_TIC_2_TEXTURE_TYPE_THREE_D`, the tile mode's depth bits
  (`(tile_mode & 0xf00) << 17`), word 5 `height | depth << 16`; `struct
  g3d_tic` gets `depth`.
- **TSC**: nothing new; `wrap_p` is used.
- **Slices through the 2D engine**: `pb_nv50_2d_surface_tiled3d(p, src,
  addr, tile_mode, depth, layer, w, h, format)` sends `NV50_2D_DST_FORMAT`
  .. `NV50_2D_DST_LAYER` (or the SRC group, `NV50_2D_SRC_DEPTH`,
  `NV50_2D_SRC_LAYER`) with the level's depth and the slice; the existing
  function is its depth 1, layer 0 case and stays for its callers.
- **The fake** (`fake_surf_off` with z, the 2D blit into and out of a
  layer, the 3D TIC in `fake_draw`'s texture read) follows the same
  layout, written from Mesa's formulas independently of `g3d_tex.c`
  (`test_gl_tex` compares the two).
- **The probe** (`gl-gpu g3d3d`, kept as a test): a 3D chain built with
  the new functions, every slice of every level uploaded with its own
  colour through the 2D engine, sampled by a program pair with
  `IR_TEX_3D` at each slice's centre and between slices, with nearest
  and linear filters, each wrap mode on r, each mip level; and the raw
  buffer read back by M2MF and compared with the fake's layout byte for
  byte. Measurements M1-M3 (section 8).

### WP3 3D textures in gl/: `gl/tex.c`, `gl/teximage.c`, `gl/tex_int.h`, hunks in `gl/ffmap.c`, `gl/list.c`, `gl/attrib.c`, `gl/meta.c`, `gl/context.c` (Opus; review Fable)

- **Objects**: target `GL_TEXTURE_3D`; a default object and a binding a
  unit (`def_3d`, `bound_3d`); `glBindTexture`, `glTexParameter`,
  `glGetTexParameter`, `glIsTexture`, `glDeleteTextures`,
  `glPrioritizeTextures` take it. The enables go cube map, 3D, 2D, 1D
  (1.3 3.8.15). `gl_tex_validate` gives the unit's target to `ffmap.c`,
  which sets `ffps_stage.tex = IR_TEX_3D`; `gl_ffmap_needs` asks for the
  wide vertex layout when a 3D unit is on (as for a cube map: r is
  needed); array draws already fetch three coordinates.
- **Images**: `gl_tex_image` and `gl_tex_subimage` take `dims` 3 and a
  depth; `gl_tex_target_of(c, target, 3, ...)`; sizes are 2^n (+ 2
  border, X2) in each direction, at most `GL_3D_MAX`; the chain has
  1 + log2(max(w, h, d)) levels; completeness by 3.8.10 with the depth
  halving. Storage and conversion are the 2D path's (the six storages).
  Uploads go slice by slice: `gl_tex_put_rows` gets a slice argument and
  uses WP2's layered 2D surface. `glTexImage3D`, `glTexSubImage3D` read
  their images through `gl_px_row3` (image height, skip images).
- **`glCopyTexSubImage3D`**: the read-back path of `glCopyTexSubImage2D`
  into slice zoffset (no blit path: the gain is not worth a second
  measurement).
- **`glGetTexImage`** of a 3D level: every slice copied out through the
  layered source surface and packed with `GL_PACK_IMAGE_HEIGHT` and
  `GL_PACK_SKIP_IMAGES`. **`glGetTexLevelParameter`**: `GL_TEXTURE_DEPTH`
  (0 for the other targets' undefined levels, 1 for their defined ones).
  **Proxy**: `GL_PROXY_TEXTURE_3D`; a level is recorded when its chain
  fits the limit and 256 MiB, else zeroed.
- **Sampler**: `wrap_p = wrap_hw(t->wrap_r)` for a 3D texture;
  `GL_TEXTURE_WRAP_R` is real there and stays kept-and-answered on the
  other targets (the deviation of `design.md` 12 goes: it is 1.2 state).
- **Limit**: `GL_3D_MAX` 512 (`GL_MAX_3D_TEXTURE_SIZE`; the minimum is
  16, Mesa's nv50 limit 2048; 512 x 512 x 512 RGBA8 is 512 MiB, already
  beyond the card's use). Scene `tex3d/max-size`: 512 x 16 x 16,
  16 x 512 x 16 and 16 x 16 x 512 made and sampled at their ends.
- **Elsewhere**: `GL_TEXTURE_BIT` pushes and pops the 3D binding, enable
  and the bound object's parameters (`attrib.c`); `gl_drv_copy` likewise;
  `list.c`'s savers for `glTexImage3D`/`glTexSubImage3D` copy
  w x h x d under the unpack state of the moment; `meta.c` turns the 3D
  enable off with the others; `DrvShareLists` needs nothing (one
  namespace). Selection, feedback and the raster position already carry
  r.
- `GL_EXT_texture3D` is the same code under its row.

### WP4 Separate specular colour: `gl/light.c`, `gl/ffmap.c`, `gl/swtnl.c`, `gl/select.c`, `gl/rpos.c`; `shader/frontend/*` only if a test fails (Opus; review Fable)

- `glLightModel{i,f}(v)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR |
  GL_SEPARATE_SPECULAR_COLOR)`, `glGet`, `GL_LIGHTING_BIT`.
- `ffmap.c`: under lighting with `GL_SEPARATE_SPECULAR_COLOR` the vertex
  key's `gl_light` drops `FFVS_GLL_SUMSPEC` and the pixel key keeps
  `specular_add` (the colour sum after the texture stages and before fog,
  1.2 3.9; RGB only, the secondary alpha is not added). Under two-sided
  lighting the back secondary colour is `BCOLOR1`; the linkage and
  `VERTEX_TWO_SIDE_ENABLE` are those of the two-sided pair (M4).
  Without lighting nothing changes (no secondary colour in 1.2/1.3).
- The generators are expected to need no change: both forms exist and
  `test_ffkeys` covers the Direct3D ones. If the GL combination
  (`FFVS_GLL_MODEL` without `SUMSPEC`, with `TWOSIDE`) shows a gap, it is
  fixed there with `FF_KEY_VERSION` bumped only if a key field's layout
  or meaning changes.
- `swtnl.c`: `struct gl_tnl_out` gets the front and back secondary
  colours; the primary one is then without the specular term.
  `test_gl_swtnl` compares them with the program's `COLOR1`/`BCOLOR1`.
  Feedback returns the primary colour (5.3 has one colour a vertex); the
  raster colour is the primary one (2.12). `glBitmap` and pixel
  rectangles have no secondary colour.
- `GL_RESCALE_NORMAL` by `gl_has_rescale()`.
- `GL_EXT_separate_specular_color` is the same code under its row.

### WP5 The rest of 1.2 and its version: `gl/get.c`, `gl/arrays.c`, `gl/state.c`, `gl/tests/gettab.h` (Opus)

- `GL_MAX_ELEMENTS_VERTICES` 32768 and `GL_MAX_ELEMENTS_INDICES` 65536
  (recommendations, 1.2 2.8: a draw at these sizes is one copy below the
  3 MiB bound of `arrays.c`); scene `arrays/range-max` draws exactly that
  many through `glDrawRangeElements` and judges the picture.
- The six 1.2 names for the point and line ranges; the smooth ones
  answer today's values, the aliased ones the same ranges
  (`wide/points`, `wide/lines` judge both forms).
- `gettab.h`: every 1.2 `glGet`/`glIsEnabled` name with version 12;
  `test_gl_get`'s scan of all enum values must find no answer outside the
  table at 1.1, 1.2 and 1.3.
- A last pass over 1.2's change list (appendix F of 1.2.1) against the
  code; what it finds is closed here or handed to the owning package.
- `GL_CORE_BUILT` 12; then the version step of section 7.

### WP6 The 1.3 entries without hardware: `gl/matrix.c`, `gl/state.c`, `gl/texcomp.c`, `gl/imm.c`/`gl/arrays.c` gates, `gl/tex.c` cube proxy (Opus)

- **Core multitexture names**: generated aliases (WP0); the enum checks
  by `gl_has_mtex()`; `GL_MAX_TEXTURE_UNITS` 2 stays.
- **Transpose matrices**: `gli_LoadTransposeMatrixf`,
  `gli_MultTransposeMatrixf` transpose and call the plain forms' code;
  compiled into lists as themselves (`fixed m:16`); `glGet` of
  `GL_TRANSPOSE_MODELVIEW_MATRIX`, `_PROJECTION_`, `_TEXTURE_`
  (`GL_TRANSPOSE_COLOR_MATRIX`: X1, `GL_INVALID_ENUM`).
- **Multisample state** (X4): the four enables (`GL_MULTISAMPLE`
  initially on), `gli_SampleCoverage(value clamped to [0, 1], invert)`,
  `GL_SAMPLE_COVERAGE_VALUE`, `GL_SAMPLE_COVERAGE_INVERT`,
  `GL_SAMPLE_BUFFERS` 0, `GL_SAMPLES` 0, `GL_MULTISAMPLE_BIT` in
  `attrib.c`. No method is sent; the caps join `GLC_DRAWN_MASK` (nothing
  to draw, no log line). `hwstate.c` is not touched: forced FSAA keeps
  its own `MULTISAMPLE_ENABLE`.
- **Compressed textures** (`texcomp.c`, X3): a format table
  `gl_tc_formats[]` (empty: the row type has the GL format, the base
  format, the `G3D_TF_*` storage, block size); `GL_NUM_COMPRESSED_TEXTURE_FORMATS`
  and `GL_COMPRESSED_TEXTURE_FORMATS` from it; the six generic internal
  formats map to their base formats in `gl_tex_base_of` (the level's
  `GL_TEXTURE_INTERNAL_FORMAT` then answers the base format chosen, as
  3.8.1 says for a replaced format; `GL_TEXTURE_COMPRESSED` false);
  `glHint(GL_TEXTURE_COMPRESSION_HINT)`; `glCompressedTexImage1D/2D/3D`
  and `glCompressedTexSubImage*`: the target, level and size checks, then
  `GL_INVALID_ENUM` for a format not in the table;
  `glGetCompressedTexImage`: `GL_INVALID_OPERATION` for a level that is
  not compressed; `GL_TEXTURE_COMPRESSED_IMAGE_SIZE` likewise. The list
  savers copy `imageSize` bytes and replay the call (its error is raised
  at the run). Proxy targets take the generic formats.
- **Cube maps**: the core names by `gl_has_cube()`;
  `GL_PROXY_TEXTURE_CUBE_MAP` records or zeroes a level (square, at most
  `GL_CUBE_MAX`) instead of `GL_INVALID_OPERATION`.
- `GL_ADD` and `GL_COMBINE` with its state by `gl_has_envadd()`,
  `gl_has_combine()`.

### WP7 The 1.3 texture features with hardware: `gl/tex.c`, `shader/frontend/keys.h`, `ffps.c` (Opus; review Fable)

- **Dot3**: `GL_DOT3_RGB` and `GL_DOT3_RGBA` as `GL_COMBINE_RGB`
  functions (not as alpha functions: `GL_INVALID_ENUM`).
  `gl_tex_combine_stage`: `GL_DOT3_RGB` is `FF_D3DTOP_DOTPRODUCT3` as the
  colour operation, the alpha operation as set; `GL_RGB_SCALE` through
  `cshift` (the saturation after the scale, as for the other functions).
  `GL_DOT3_RGBA` writes the dot product into all four components and
  ignores the alpha function: a new operation `FF_TOP_GL_DOT3RGBA` (29,
  `FF_TOP_LAST` 29), taken only from a stage marked `ff_tss.gl`, written
  with the mask XYZW; `FF_KEY_VERSION` 11. Which scale the alpha of
  `GL_DOT3_RGBA` takes is read from 1.3 3.8.12 and checked on Mesa
  (`gl-ref`); the scene covers scale 1 on both and one case of each
  scale. Host test: `test_gl_combine` against the specification's
  formula in doubles through the interpreter. The Direct3D digest stays.
- **Border clamp**: `wrap_hw` maps `GL_CLAMP_TO_BORDER` to
  `G3D_WRAP_BORDER` on s, t and (3D) r; for a cube map the sampler's
  `G3D_SAMPLER_CUBE` rule stays. The border colour goes into the TSC
  entry **in the stored format's component order**: the TIC swizzles of
  the one- and two-byte storages (L8 `R R R 1`, A8 `0 0 0 R`, I8
  `R R R R`, L8A8 `R R R G`) may or may not apply to the border colour
  (M5); `gl/tex.c` permutes `t->border` by the storage accordingly (GL
  3.8.4's table: a luminance texture takes the border's red, an alpha
  texture its alpha, intensity its red, luminance-alpha red and alpha).
  The same permutation then corrects `GlClampSpec`'s border for those
  storages. The TSC cache key already holds the eight words.
- `GL_ARB_texture_env_dot3` and `GL_ARB_texture_border_clamp` are the
  same code under their rows.

### WP8 The rest of 1.3 and its version: `gl/get.c`, `gl/tests/gettab.h` (Opus)

`gettab.h` rows of version 13; the last pass over 1.3's change list
(appendix G) against the code; `GL_CORE_BUILT` 13; the version step.

### WPD Documents (one agent, after WP5's version step and after WP8's)

As WP10 of the GL 1.1 plan: `gl/README.md` (what it implements, the
extension and limit tables, file table, scene counts), `gl/design.md`
(5: 3D textures, packed pixels, separate specular, dot3, border clamp,
compressed, multisample; 7: entries beyond the table, the version as a
cap, strings; 9; 10; 12: X1-X5, the removed deviations),
`gl32/README.md`, `pushbuf/README.md`, `shader/frontend/design.md` and
README (`FF_KEY_VERSION`), `docs/hw/3d.md` (M1-M6),
`docs/ddi/runtime.md` 15a (core names through `DrvGetProcAddress`),
`docs/testing.md` 2.6, 2.7, 3.2 (groups, counts), `docs/compat.md`
(the regression runs, what each game does with the version),
`docs/open-points.md`, `docs/roadmap.md` item 2, `docs/history.md`
(timeline and the decisions taken without the owner). No package edits
documents; each hands its facts over in its merge request text, which
the lead keeps in `tmp/gl13/<wp>/HANDOVER.md` for this agent. When the
plan is executed it moves unchanged to `docs/history/plans/`.

## 5. Tests

Each scene draws through the GL API, reads back and judges against a
model (`gl/design.md` 10); it passes `gl-ref` (Mesa implements all of
1.3 in its compatibility profile) before the card, or prints a reasoned
`known`. Limits and extension rows wait in the pending tables until
their scene passes on the card and in the guest.

| Package | Scene groups (`gl/tests/scenes_<pkg>.c`) | Host test | Rows |
| --- | --- | --- | --- |
| WP1 | `packed`: `teximage` (each of the 12 types with each allowed format into RGBA and RGB textures, sampled), `drawpix`, `read` (each type and format out of both drawable depths), `getteximage`, `swap` (swap bytes on 2- and 4-byte elements), `pairing` (the errors), `list` (a packed image compiled); `pixstore/images` (skip images, image height; with WP3's scenes) | `test_gl_pixel`: every type against a reference written from tables 3.8-3.11 and 4.7, round trips, every value of the 8-bit type | none |
| WP2 | `gl-gpu g3d3d` (the probe) | `test_gl_tex`: the 3D layout against Mesa's formulas over all sizes to 64 x 64 x 64 and the limit's corners; TIC words | none |
| WP3 | `tex3d`: `slices` (nearest: r picks the slice), `linear-r`, `mipmap` (depth halves; a 2:1:1 chain), `wrap-r` (repeat, clamp to edge), `subimage`, `copysub`, `getteximage`, `texlevel`, `proxy`, `incomplete`, `enable-order` (cube, 3D, 2D, 1D), `texgen-r`, `texmatrix`, `projected`, `unit1`, `formats` (six base formats), `border` (X2), `attrib`, `list`, `errors`, `max-size`, `ext` (the `EXT` entries); `tex3d` under forced FSAA in gl-gpu's fsaa run | `test_gl_teximage`: the 3D commands over the fake, sizes and errors; `test_gl_attrib` (the new fields) | `GL_MAX_3D_TEXTURE_SIZE`, `GL_EXT_texture3D` |
| WP4 | `spec`: `separate` (a lit, textured sphere patch: the specular term not modulated by the texture), `single` (as before), `two-side`, `fog` (sum before fog), `flat`, `color-material`, `state` | `test_gl_light` (both colours against 2.13.1 in doubles), `test_gl_swtnl` (COLOR1, BCOLOR1), `test_gl_select` (feedback's colour) | `GL_EXT_separate_specular_color` |
| WP5 | `core12`: `get-all` at 1.2, `range-max`, `ranges`, `version` (the string's form, every 1.2 feature usable with no extension name consulted) | `test_gl_get` at version 12, `test_gl_table` (the string, its length) | `GL_MAX_ELEMENTS_*`, the range names |
| WP6 | `core13`: `names` (each core entry does what its ARB name does), `transpose` (load, mult, the three queries, in a list), `multisample-state` (enables, coverage value clamp, invert, push/pop, `GL_SAMPLE_BUFFERS` 0, the picture unchanged by any of them), `compressed` (generic formats sample like their base formats, the queries, every error of X3, proxy, hint, in a list), `cube-proxy` | `test_gl_matrix`, `test_gl_tex` (generic formats), `test_gl_attrib` (`GL_MULTISAMPLE_BIT`), `test_gl_list` (the new savers' round trips) | none |
| WP7 | `tex13`: `dot3-rgb`, `dot3-rgba`, `dot3-scale`, `dot3-unit1`, `dot3-errors`; `border-2d` (s, t, both; nearest and linear; each base format's border colour), `border-3d`, `border-1d`, `border-clampspec` | `test_gl_combine` (dot3 in the interpreter), `test_ffkeys` (digest), `shader-gpu ff` on the card | `GL_ARB_texture_env_dot3`, `GL_ARB_texture_border_clamp` |
| WP8 | `core13/get-all` at 1.3, `core13/version` | `test_gl_get` at version 13 | none |

**gltest** runs the same groups in the guest; its WGL cases add
`getproc` (every core-named entry of the reported version is non-NULL
and every later one NULL; the 1.1 names still answer).

**Applications** (the VM only; a pass is the expected picture through
`capshot.py`, a log without `not implemented`, `FAULT` or a new GL error
line, and the same "...using"/"not found" extension lines as before
except for the four new names). Run on the build with the new version
string, after each version step:

| Program | Looks at |
| --- | --- |
| Before the step: `tools/linux/glstrings.py` over the installed games' renderers | strings that compare versions or name core entries (`glActiveTexture`, `glTexImage3D`, `glCompressedTexImage2D`, `glBlendColor`, "1.2", "1.3"); what is found goes into `docs/compat.md` and decides which game is watched first |
| GLQuake, Quake 2 (`demo1`), Quake III 1.32 (`demo four`), Return to Castle Wolfenstein | start, the timedemo, `qconsole.log`; frame rates within the noise of `docs/compat.md` |
| Unreal Tournament (OpenGLDrv), the UT2003 demo (fly-by Antalus, OpenGL) | the log's extension list and the code path it takes (multitexture, combine, compression off), the picture, the frame rate |
| Serious Sam TFE and TSE demos, Medal of Honor: Allied Assault, Jedi Knight II, Elite Force, Soldier of Fortune II, Alice, Half-Life: Uplink | start, a map for a minute, the log (`DrvGetProcAddress` lines name every entry asked for: a NULL answer for a core name of the reported version is a failure) |
| NeHe lessons (all 48) and Windows 98's OpenGL screensavers | as in the GL 1.1 retest; lesson 46 now draws with `glEnable(GL_MULTISAMPLE_ARB)` accepted at 1.3 |

A regression that the version string causes is fixed if it is our fault;
if it is the program's own (it takes a path we do not offer), the case
goes to the owner with the choice between the feature and the string
(section 10).

## 6. Packages, files, order

Run **sequentially**, in this order; each is one agent in its own
worktree and branch off `gl13`, merged by the lead after section 7's
steps. Sizes are new and changed lines with tests: S below 500, M 500
to 1200, L above.

| # | WP | Owns | Size | Implements | Reviews |
| --- | --- | --- | --- | --- | --- |
| 1 | WP0 foundation | section 3; afterwards the lead owns `gl_int.h`, `glapi.h`, `gl/gen/*`, `gldispatch.py`, `caps.c`, Makefiles, `scenes.c`, `scenes_int.h`, `scenes.h` | M (mechanical) | Opus | lead |
| 2 | WP1 pixels of 1.2 | `gl/pixel.c`, `fb.c`, `drawpix.c`, `scenes_pix12.c`, `test_gl_pixel.c` | M | Opus | Opus |
| 3 | WP2 3D storage and probe | `pushbuf/g3d_tex.[ch]`, `pb_nv50.[ch]`, `gl/tests/fake.[ch]`, the probe | M | **Fable** | Opus |
| 4 | WP3 3D textures in gl/ | `gl/tex.c`, `teximage.c`, `tex_int.h`, `scenes_tex3d.c`, `test_gl_teximage.c`, named hunks elsewhere | L | Opus | **Fable** |
| 5 | WP4 separate specular | `gl/light.c`, `ffmap.c`, `swtnl.c`, `select.c`, `rpos.c`, `scenes_spec.c` | S-M | Opus | **Fable** |
| 6 | WP5 rest of 1.2, version 1.2.1 | `gl/get.c`, `arrays.c`, `state.c`, `gettab.h`, `scenes_core12.c` | S | Opus | lead |
| 7 | V12 | the version step and the application runs (section 7, 9) | - | lead | - |
| 8 | WPD (1.2) | every `*.md` | M | Opus | lead |
| 9 | WP6 1.3 without hardware | `gl/matrix.c`, `state.c`, `texcomp.c`, the gates, `scenes_core13.c` | M | Opus | Opus |
| 10 | WP7 dot3 and border clamp | `gl/tex.c`, `shader/frontend/keys.h`, `ffps.c`, `scenes_tex13.c`, `test_gl_combine.c` | M | Opus | **Fable** |
| 11 | WP8 rest of 1.3, version 1.3.0 | `gl/get.c`, `gettab.h` | S | Opus | lead |
| 12 | V13 | the version step and the application runs | - | lead | - |
| 13 | WPD (1.3) | every `*.md`; the plan moves to `docs/history/plans/` | M | Opus | lead |

Fable is used where a wrong reading costs a card session or hides behind
passing tests: the block-linear 3D layout and its probe (WP2), and the
reviews of the texture paths against 3.8 (WP3), of the two colours
through both pipelines (WP4) and of the generator change (WP7). If WP3's
agent is stuck on the card (a picture that the fake does not predict),
the lead hands that defect to a Fable agent rather than letting Opus
iterate on card sessions.

A package that needs a change in a file it does not own (a field, an
enum, a `gls_gl` entry, a generator rule) asks the lead, who commits it
on `gl13` before the package goes on. Since only one agent runs, the
lead can also let the package make the hunk and review it at the merge;
the hunk is named in the handover.

## 7. Integration, review, test

1. Worktree and branch: `git worktree add ../nvlegacy-wt/<wp> -b
   gl13-<wp> gl13`; small commits `gl13: <wp>: ...`. Tools and output
   under the main checkout's gitignored `tmp/gl13/<wp>/`, never `/tmp`.
2. Before asking for the merge, in the worktree: `make test`, `make
   gen-stale`, `make gen-check`, `make gl-ref-check`, `make win98`,
   `make watcom-check` if `core/` or `shader/` changed, and its groups on
   the card: `flock tmp/card.lock build/gl-gpu
   <groups>` (VM off; the holder establishes the state it needs, as in
   the GL 1.1 plan 7.3; nothing but capd reads the capture device).
3. Review by an agent that did not write the package, against the
   specification's text with section numbers in its findings; the
   findings go back to the package's agent (resumed), not to a third.
4. The lead merges (`git merge --no-ff gl13-<wp>`), then in the main
   checkout: `make test`, `make win98`, the whole `gl-gpu` under the lock
   (every group and configuration, 0 failures), then the VM
   (`tools/vm/cycle.sh`, `tools/vm/glrun.sh gltest`) with the package's
   groups, then `gltest` whole. A merge that is red is reverted.
5. Rows: after the card and the guest pass, the lead moves a limit or an
   extension row in a commit of `caps.c` alone (the guest run of a row is
   made on a build that carries it, as `gl/design.md` 9 says).
6. **The version step** (V12, V13): a build with `GL_CORE_REPORTED`
   raised, prepared apart; on it `make test`, the whole `gl-gpu`, the
   whole `gltest` (the `core12`/`core13` `version` scenes and `getproc`
   among them), `make hw-test`, `tools/vm/gates.sh`, then section 5's
   applications. Only then the commit of `caps.c` alone lands on `gl13`.
7. At the end: WPD's last pass, a summary for the owner in
   `tmp/gl13/REPORT.md` (what was built, the exceptions, the decisions
   taken without the owner, the measurements, the application results).
   Nothing is pushed; `gl13` waits for the owner like `gl11`.

## 8. Measurements on the card

Each is a scene or WP2's probe, recorded in `docs/hw/3d.md`:

| # | Question | If the answer is no |
| --- | --- | --- |
| M1 | 3D chains in Mesa's layout: the 2D engine writes slice z of a level through `DST_DEPTH`/`DST_LAYER` (and reads through the SRC pair), and the TIC of type THREE_D samples what was written, on every level | uploads and read-backs through M2MF's block-linear groups with `NV50_M2MF_BLOCKLINEAR_POSITION_OUT_Z`/`_IN_Z` (Mesa `nv50_m2mf_transfer_rect`); if that fails too, the CPU writes the swizzled bytes through a mapping of the buffer by the fake's formula. If no path gives sampled slices, 3D textures are not built: the owner decides between an exception and staying at 1.1 (section 2) |
| M2 | linear filtering between slices, the level of detail with a depth that halves, levels whose depth reached 1 before width and height | the scene's tolerance follows the card where GL leaves it open; a wrong slice is a defect to fix, not a tolerance |
| M3 | `wrap_p`: repeat, edge and border on r | the mode that fails is `GL_INVALID_ENUM`-free but recorded as a deviation; edge is the fallback |
| M4 | the two-sided linkage with `BCOLOR1`: a back face takes the back secondary colour | the secondary colour is summed into the primary one for back faces (the single-colour program) with a log line, recorded as a deviation |
| M5 | whether the TSC's border colour passes through the TIC's swizzle (A8, L8, I8, L8A8 storages), under `G3D_WRAP_BORDER` and `G3D_WRAP_CLAMP_GL` | `tex.c` permutes the border for the answer found; nothing else changes |
| M6 | border colour under linear filtering at the edge of each mip level and on a 3D texture's r | recorded; the scene judges the level it can |

## 9. Exit criteria per version

**`GL_VERSION` may say "1.2.1" when all of these hold:**

1. WP0-WP5 are merged; every feature of section 1's 1.2 table is
   implemented or is X1 or X2; `grep -h 'gl_stub_hit(gl_entry_cur)'
   gl/*.c` finds only the 1.3 skeletons.
2. `make test` passes with `test_gl_get` walking every 1.2 name, and
   `make gl-ref-check` has no failure in the 1.2 groups (`packed`,
   `tex3d`, `spec`, `core12`).
3. The whole `gl-gpu` run passes on the card in every configuration
   (the three buffer configurations, forced FSAA 2x/4x/8x, `GlClampSpec`,
   forced anisotropy), 0 failures, with M1-M4 recorded.
4. `gltest` whole passes in the guest at 32 and 16 bpp on the build that
   carries the version, `getproc` among it.
5. `GL_MAX_3D_TEXTURE_SIZE`, `GL_MAX_ELEMENTS_VERTICES/INDICES` and the
   range names are in `limits[]`.
6. `make hw-test` and `tools/vm/gates.sh` pass on that build, and the
   application runs of section 5 show no regression.

**`GL_VERSION` may say "1.3.0" when**, in addition, WP6-WP8 are merged;
every feature of the 1.3 table is implemented or is X3, X4 or X5; no
skeleton calls `gl_stub_hit`; criteria 2-4 and 6 hold again with the 1.3
groups (`core13`, `tex13`) and M5, M6 recorded; every one of the 46
core-named entries answers from `wglGetProcAddress` in the guest.

The four extension rows land by rule 1 on their own, each when its scene
has passed on the card and in the guest; they do not wait for a version
and a version does not wait for them.

## 10. Risks and open questions

- **3D textures on the card** are the one feature without a precedent in
  this driver (the HAL has no volume textures). WP2 exists to find out
  before gl/ depends on it; M1 has two fallbacks.
- **A program that changes its path at a higher version.** Not seen in
  the logs; the string reading and the runs after each step are the
  guard. The most likely form is a renderer that asks
  `wglGetProcAddress` for an imaging entry (`glBlendColor`) at 1.2
  without looking for `GL_ARB_imaging`, gets NULL and calls it: the ICD's
  `DrvGetProcAddress` log names it, and the answer is the `EXT` blend
  rows (X1), not a lower version.
- **Generic compressed formats stored uncompressed** cost a program that
  asks for them the memory it hoped to save; none of the tested games
  asks without an S3TC extension.
- **`GL_MULTISAMPLE` is on by default and does nothing** (X4): a program
  that reads `GL_SAMPLE_BUFFERS` sees 0 and is told the truth; one that
  only enables it (NeHe 46) draws as before.
- **The extension string** grows to 482 of 512 bytes; the next name
  needs the buffer and the Quake III engine's 1024-byte copies looked at
  again.
- **`FF_KEY_VERSION` 11** (WP7) invalidates nothing persistent; the
  Direct3D digest is the guard. WP4 is expected to need no generator
  change.
- **Sequential work** means a late package can find a gap in an early
  one; the fix goes on `gl13` by the lead or the resumed agent, with the
  early package's tests rerun.
- **Decided without the owner, for review**: X1 (no imaging subset), X3
  (zero compressed formats, S3TC still parked), X4 (no multisample
  pixel formats, no WGL ARB extensions), `GL_MAX_3D_TEXTURE_SIZE` 512,
  `GL_MAX_ELEMENTS_VERTICES` 32768 and `_INDICES` 65536, the four
  extension names added and the seven not added, the version strings
  "1.2.1" and "1.3.0", `glCopyTexSubImage3D` by the read-back path only.
- **Open for the owner**: whether S3TC should come back now that the
  compressed API exists (the hardware samples DXT1/3/5 and UT2003 warns
  without it; it would be a format table, a raw upload and
  `GL_EXT_texture_compression_s3tc` under rule 1); whether multisample
  pixel formats through `WGL_ARB_pixel_format` are wanted beside the
  tab's forced FSAA; whether `gl13` is merged together with `gl11` or
  after its own review.
