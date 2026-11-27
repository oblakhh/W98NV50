# Plan: OpenGL 1.4

The plan for the step after OpenGL 1.3, S3TC and multisample pixel
formats (`docs/roadmap.md` item 2): the ICD goes from OpenGL 1.3 to 1.4,
complete and tested before `GL_VERSION` names it (the owner's version
rule), and reports the extension names of 1.4's features that the
games of 2001-2004 look for. It is written for the lead and for the
agents that work **one at a time** on branch `gl14` (made from
`gl-msaa`, where 1.3.0, S3TC and the multisample pixel formats are
complete); the lead merges each package after its tests and a review.
The owner approved OpenGL 1.4 on 2026-11-25; the plan was made on the
code as of commit cc80248. OpenGL 1.5 (buffer objects, occlusion
queries) and the ARB program extensions that came with 1.4
(`GL_ARB_vertex_program`) are not part of it.

Read first: `CLAUDE.md` (rules 1, 2, 4, 5 and the documentation rules),
`docs/history/plans/gl13-plan.md` (the procedure this plan repeats: the
version as a cap, `GL_CORE_REPORTED`/`GL_CORE_BUILT`, `glext.in`'s
version column, the pending rows), `docs/history/plans/s3tc-plan.md`
(D4, the extension string's bound) and `msaa-plan.md`, `gl/README.md`,
`gl/design.md` (sections 5, 7, 9, 10, 12), `gl/caps.c`,
`shader/frontend/design.md` (sections 2-5), `shader/ir/design.md`,
`pushbuf/g3d_tex.h`, `docs/hw/3d.md` ("Coordinates", "Formats", "Point
sprites", "Depth and stencil"), `docs/hw/2d.md` ("Stretched blits"),
`docs/compat.md` (the sections on GL 1.2.1, 1.3.0, S3TC and multisample).
The text judged against is the OpenGL 1.4 specification
(`tmp/gl14/spec/glspec14.txt` and the PDF beside it, with `SHA256SUMS`;
section numbers below are 1.4's); the second opinion is Mesa
(`ref/mesa/src/mesa/main/`, the state tracker `ref/mesa/src/mesa/state_tracker/`,
the nv50 driver `ref/mesa/src/gallium/drivers/nouveau/nv50/` and its
code generator `ref/mesa/src/gallium/drivers/nouveau/codegen/`).

## Contents

1. Where it stands: the inventory
2. Classification, decisions, extension names, the version step
3. Foundation (WP0)
4. Design by package
5. Tests
6. Packages, files, order
7. Integration, review, test
8. Measurements on the card
9. Exit criteria for "1.4.0"
10. Risks and open questions

## 1. Where it stands: the inventory

`GL_VERSION` is "1.3.0 nv50-legacy <release>". Of 1.4 only the unit's
LOD bias is there (`GL_EXT_texture_lod_bias`); several features have
their hardware path in the Direct3D HAL or the generators already. Each
row says what is missing.

| Feature (1.4 section; appendix G) | Today | Missing |
| --- | --- | --- |
| Blend squaring (4.1.7 table 4.1; G.2) | `gli_BlendFunc` takes GL 1.1's tables: `GL_SRC_COLOR` and its complement as destination factors only, `GL_DST_COLOR` and its complement as source factors only (`gl/state.c`) | both pairs on both sides; the 3D class takes GL's factor numbers (`hwstate.c` `blend`, `0x4000 \| factor`) |
| Blend colour and equation (4.1.7; G.3) | exception X1 (`gl/design.md` 12): not offered; `hwstate.c` sends `FUNC_ADD` | `glBlendColor` (clamped), `glBlendEquation` (`FUNC_ADD`, `FUNC_SUBTRACT`, `FUNC_REVERSE_SUBTRACT`, `MIN`, `MAX`), the four constant factors, `NV50_3D_BLEND_COLOR(0..3)`, `BLEND_EQUATION_RGB`/`_ALPHA` |
| Separate blend functions (4.1.7; G.9) | one factor pair for colour and alpha, sent to both halves of the method group | `glBlendFuncSeparate`, `GL_BLEND_SRC_RGB`/`_ALPHA`, `GL_BLEND_DST_RGB`/`_ALPHA` (`GL_BLEND_SRC`/`_DST` are the RGB ones) |
| Stencil wrap (4.1.5; G.10) | GL 1.1's six operations (`state.c` `is_stencil_op`) | `GL_INCR_WRAP`, `GL_DECR_WRAP`; the 3D class takes GL's numbers (`NV50_3D_STENCIL_FRONT_OP_*_INCR_WRAP` 0x8507); the HAL's `D3DSTENCILOP_INCR`/`DECR` are the same operations |
| Mirrored repeat (3.8.7; G.13) | `GL_REPEAT`, `GL_CLAMP`, `GL_CLAMP_TO_EDGE`, `GL_CLAMP_TO_BORDER`; `G3D_WRAP_MIRROR` is the HAL's `D3DTADDRESS_MIRROR`, equal to the RGB device (`docs/hw/3d.md` "Coordinates") | `GL_MIRRORED_REPEAT` on s, t and a 3D texture's r (`tex.c` `wrap_hw`) |
| Texture crossbar (3.8.13, 3.8.15; G.11) | `GL_TEXTUREn` as a combine source only under `GL_COMBINE4_NV` (`tex.c`; the generators' `FF_TA_GL_TEX0 + n`) | the sources under `GL_COMBINE` |
| Texture LOD bias (3.8.8; G.12) | the unit's bias (`GL_TEXTURE_FILTER_CONTROL`, `GL_EXT_texture_lod_bias`), in the TSC entry of each texture and unit | the texture object's `GL_TEXTURE_LOD_BIAS` (`glTexParameter`), summed with the unit's and clamped to `GL_MAX_TEXTURE_LOD_BIAS` (15, its row) |
| Window raster position (2.12; G.14) | `glRasterPos` through the CPU vertex pipeline (`rpos.c`) | `glWindowPos{23}{sifd}(v)`: 16 entries; window x, y, z by the depth range, the current colours clamped, the current texture coordinates, the raster distance; selection |
| Multiple draw arrays (2.8; G.6) | `glDrawArrays`, `glDrawElements`, `glDrawRangeElements` | `glMultiDrawArrays`, `glMultiDrawElements`; in lists |
| Point parameters (3.3; G.7) | `glPointSize` through the `POINT_SIZE` method (1 to 64 in sixteenths, `wide/points`); the generators' point size output with Direct3D's scale (`point_size`, `point_scale`; the HAL's per-vertex sizes pass `d3d8test`'s point scenes, `docs/hw/3d.md` "Point sprites") | `glPointParameter{if}(v)`: `GL_POINT_SIZE_MIN`, `_MAX`, `GL_POINT_FADE_THRESHOLD_SIZE`, `GL_POINT_DISTANCE_ATTENUATION`; the derived size per vertex |
| Secondary colour (2.7, 2.8, 2.12, 2.13.1, 3.9; G.8) | `COLOR1` only from lighting under the separate specular colour; the generators read a `COLOR1` input and add it after the stages (`has_specular`, `specular_add`: Direct3D's specular) | `glSecondaryColor3*` (16 entries), `glSecondaryColorPointer` and its array, the current value, `GL_COLOR_SUM`, the colour sum without lighting, the immediate layout, lists, the raster secondary colour, bitmaps |
| Fog coordinate (2.7, 2.8, 2.12, 3.10; G.5) | fog on the eye distance (`ffvs_key.fog_eye`, `ffps_key.fog_abs`); `GL_FOG_COORDINATE_SOURCE_EXT` refused (`gl/design.md` 12) | `glFogCoord{fd}(v)`, `glFogCoordPointer` and its array, `GL_FOG_COORDINATE_SOURCE`, the current value, the vertex program's `FOG0` from the attribute, the raster distance, the immediate layout, lists |
| Automatic mipmap generation (3.8.4, 3.8.8, 5.6; G.1) | none: programs build their chains; the 2D engine's bilinear blit gives the box mean within 1 for 2:1 reductions at 8 bits (the multisample resolve, `docs/hw/2d.md` "Stretched blits") | `GL_GENERATE_MIPMAP`, `GL_GENERATE_MIPMAP_HINT`, the levels base + 1 to p recomputed after every change of the base level by any image command, on every target and storage |
| Depth textures (3.8.1, 3.8.2, 3.8.5, 6.1.4; G.4) | none in gl/. The card samples a Z32_FLOAT surface through a TIC of COMPONENTS ZF32 bit for bit (`docs/hw/3d.md` "Formats", `shader-gpu zconv`); M2MF reads the depth buffer (Z32_S8_X24, 8 bytes an element) for `glReadPixels` (`fb.c` `gl_fb_read_zs`) | `GL_DEPTH_COMPONENT`, `_16`, `_24`, `_32` on 1D and 2D targets and their proxies; a depth storage; depth images from client memory and from the depth buffer; `GL_TEXTURE_DEPTH_SIZE`; `GL_DEPTH_TEXTURE_MODE` (luminance, intensity, alpha) |
| Shadows (3.8.14; G.4) | none. Mesa's nv50 compares in the sampler: TSC word 0 bit 9 and the function in bits 10-12 (`nv50_state.c` 561-565), the reference after the coordinates as one more TEX argument (`nv50_ir_lowering_nv50.cpp` `handleTEX`, `nv50_ir_emit_nv50.cpp` `emitTEX`); the IR has no compare (`shader/ir/ir.h`) | `GL_TEXTURE_COMPARE_MODE` (`GL_COMPARE_R_TO_TEXTURE`), `GL_TEXTURE_COMPARE_FUNC` (`GL_LEQUAL`, `GL_GEQUAL`), r clamped to [0, 1] against the texel; the compare in the IR, the interpreter, the code generator and the pixel generator |
| New `glGet` names and attribute groups (6.2) | none | `get.c`, `gettab.h`, `attrib.c` for every name of 1.4's state tables |
| The rest of the imaging subset (3.6.2: colour tables, convolution, histogram, minmax, the colour matrix) | X1 | stays X1, narrowed (section 2) |

### Entry points and the version string

- 1.4 has **47 core entries** (Mesa's `glext.h`, `GL_VERSION_1_4`):
  `glBlendFuncSeparate`, `glMultiDrawArrays`, `glMultiDrawElements`,
  `glPointParameterf`/`fv`/`i`/`iv`, `glFogCoordf`/`fv`/`d`/`dv`,
  `glFogCoordPointer`, the 16 `glSecondaryColor3*`,
  `glSecondaryColorPointer`, the 16 `glWindowPos{23}*`, `glBlendColor`,
  `glBlendEquation`. The extension names add 47 more: `glBlendColorEXT`,
  `glBlendEquationEXT`, `glBlendFuncSeparateEXT`, the 5 `glFogCoord*EXT`,
  `glMultiDrawArraysEXT`, `glMultiDrawElementsEXT`,
  `glPointParameterfARB`/`fvARB`, `glPointParameterfEXT`/`fvEXT`, the 17
  `glSecondaryColor*EXT`, the 16 `glWindowPos*ARB`.
- They are reached as 1.2's and 1.3's are: `wglGetProcAddress` calls
  `DrvGetProcAddress`, which hands out a `gl/gen/glext.in` entry while
  its row or its version is in force (`gl/design.md` 7). Every extension
  of section 2 has the same enum values as its core feature, so each is
  one implementation under two or three names.

### What the programs ask for

From `docs/compat.md` (the binaries' strings and logs):

- **Point parameters**: Quake 2 (`GL_EXT_point_parameters`, used when
  offered: `gl_ext_pointparameters`), the Jedi Knight II demo and the
  Soldier of Fortune II demo ("GL_EXT_point_parameters not found").
- **Secondary colour**: the Soldier of Fortune II demo, Unreal
  Tournament's and Deus Ex's OpenGL renderers (`glSecondaryColorPointerEXT`).
- **Fog coordinate**: Deus Ex's OpenGL renderer (`glFogCoordPointerEXT`),
  NeHe lesson 41 (quits without it).
- **Crossbar**: the UT2003 demo's OpenGL renderer names
  `GL_ARB_texture_env_crossbar`.
- **Blend colour and equation**: the Serious Engine names
  `glBlendColorEXT` and `glBlendEquationEXT` and does not ask for them at
  1.3.0.
- No program read so far compares version numbers (`docs/compat.md`
  "The OpenGL programs at GL 1.3.0").

The free demos that exercise 1.4's features beyond these are listed for
the owner in `tmp/gl14/DEMOS.md` (gitignored; research from released
sources, readmes and logs, 2026-11-25); the ones the owner approves for
download join section 5's application runs. Every engine read there
decides by extension names, not by `GL_VERSION`; the names it found
asked for are those of section 2, with `GL_SGIX_depth_texture` and
`GL_SGIX_shadow` for one shadow-map demo's hardware path. No demo found
uses the window position, the blend colour or blend squaring: those
rest on the scenes alone.

## 2. Classification, decisions, extension names, the version step

**Everything in section 1's "Missing" column is built.** 1.4 adds no
exception. Carried over unchanged: E1-E4, D1 and D2 of GL 1.1 (`gl/design.md`
12; E4's border rule also covers depth textures and generated levels),
X2-X5 of 1.3, the S3TC and multisample deviations, the level-chain rule,
one GL thread.

**Decisions** (taken here, for the owner's review; they go into
`gl/design.md` when built):

| # | Decision | Why |
| --- | --- | --- |
| D1 | **X1 narrows**: blend colour and equation are 1.4's core (G.3) and are built; colour tables, convolution, histogram, minmax and the colour matrix stay out, `GL_ARB_imaging` is not reported, its other entries stay NULL | 1.4 makes only the blending part core; no program asks for the rest |
| D2 | **No point fade**: `GL_POINT_FADE_THRESHOLD_SIZE` is kept, checked (`GL_INVALID_VALUE` below 0), answered and pushed, and changes nothing; on a format with samples the width stays the derived size | 3.3: "an implementation may optionally fade"; Mesa's state tracker does not fade either |
| D3 | **Point attenuation in the vertex program** by the generators' Direct3D formula `Vh * size * sqrt(1 / (A + B d + C d^2))` with the viewport-height constant 1, clamped to [max(min, 1), min(max, 64)] (`GL_POINT_SIZE_MIN`/`MAX`, then the implementation's range); where the attenuation is (1, 0, 0) the CPU computes the clamped size and sends it as `POINT_SIZE`, as today | 3.3's formula is Direct3D's without Vh; no generator change and the HAL's measured per-vertex path |
| D4 | **The secondary colour is Direct3D's specular colour to the generators**: without lighting the vertex program passes the `COLOR1` input (`has_specular`) and the pixel program adds its RGB after the stages and before fog (`specular_add`) while `GL_COLOR_SUM` is on; with lighting the colour sum is always applied (3.9) and the lit `csec` is today's (0 under `GL_SINGLE_COLOR`). Its alpha is not used. No generator change expected | 3.9 is the specular add's order and arithmetic |
| D5 | **The fog coordinate is used as it is**: a new value of `ffvs_key.fog_eye`, `FFVS_FOGEYE_COORD`, makes `FOG0` the attribute's value; the pixel program's table fog takes it without an absolute value (`fog_abs` 0), per fragment as the distances today; `FF_KEY_VERSION` rises | 3.10: "c is the interpolated value of the fog coordinate" |
| D6 | **The immediate wide layout grows to 72 bytes**: the secondary colour as four unsigned bytes at 64 and the fog coordinate as a float at 68; `glBegin` takes the wide layout also when the program reads either (`gl_ffmap_needs`) | the compact 36-byte layout keeps every draw that reads neither |
| D7 | **Depth textures are stored as 32-bit floats** (`GL_TH_Z32F`, a TIC of COMPONENTS ZF32), whatever resolution is asked: `GL_TEXTURE_DEPTH_SIZE` 32 | the depth buffer's own format (Z32_FLOAT, `docs/hw/3d.md` "Depth and stencil"): a copy keeps every bit; 3.8.1 lets the resolution be chosen |
| D8 | **`GL_TEXTURE_COMPARE_FUNC` takes `GL_LEQUAL` and `GL_GEQUAL` only** (others `GL_INVALID_ENUM`) | 1.4's letter; the other six are `GL_EXT_shadow_funcs` and 1.5 |
| D9 | **`glGetTexImage` of depth**: `GL_DEPTH_COMPONENT` as format is `GL_INVALID_ENUM` (6.1.4); a colour format on a depth texture is `GL_INVALID_OPERATION`. Changed after the WP7 review (2026-11-27): follows the extension | 6.1.4's letter; 1.4 does not say what a colour format returns, Mesa refuses it |
| D10 | **The compare is the sampler's** (TSC compare, the reference as one more TEX argument; under `GL_LINEAR` the card's weighting of four compares) where H4 passes; otherwise the program compares one nearest texel and applies the mode | 3.8.14: with a linear filter "r may be computed by comparing more than one depth texture value ... implementation-dependent"; one comparison is allowed too |
| D11 | **The reference is clamped to [0, 1] by the program** (a saturated r / q) before the sampler sees it | 3.8.14 clamps R; whether the card clamps for a float format is H4's question, and the clamp costs one modifier |
| D12 | **Mipmap generation**: the 2D engine's bilinear 2:1 reduction (the 4x resolve's parameters) level by level for every storage and case H8 passes; the CPU's 2x2 box filter (2x2x2 for 3D textures) for the others, for 3D textures, and for S3TC (decoded by the card's rule, `gl/dxtc.c`, filtered, encoded again); `GL_GENERATE_MIPMAP_HINT` kept and not followed | 3.8.8: "No particular filter algorithm is required, though a 2x2 box filter is recommended"; the GPU path needs no wait for a level copied or drawn every frame |
| D13 | **Two texture units stay** (`GL_MAX_TEXTURE_UNITS` 2, 1.4's minimum) | units 3 and 4 are not part of 1.4; the owner's question (section 10) |
| D14 | **Crossbar's undefined cases** (3.8.15: a source unit that is off or incomplete) read (0, 0, 0, 1), as combine4's do today | the generators' existing rule |
| D15 | **Gates**: every 1.4 feature is in force while one of its extension rows is reported or version 14 is (one helper each in `gl_int.h`, section 3); the per-object LOD bias, which has no extension, by version only | the rule of `docs/history/plans/gl13-plan.md` 3.2 |

**Extension names.** Twenty rows, each over a scene that exists
anyway, because the era's programs ask by name (section 1):

| Row | Its feature (and entries) | Scene |
| --- | --- | --- |
| `GL_EXT_blend_color` | `glBlendColorEXT`, the constant factors | `blend14/color` |
| `GL_EXT_blend_minmax` | `glBlendEquationEXT`, `GL_MIN`, `GL_MAX` | `blend14/minmax` |
| `GL_EXT_blend_subtract` | `glBlendEquationEXT`, the two subtractions | `blend14/subtract` |
| `GL_EXT_blend_func_separate` | `glBlendFuncSeparateEXT` | `blend14/separate` |
| `GL_NV_blend_square` | the factors of G.2 | `blend14/square` |
| `GL_EXT_stencil_wrap` | `GL_INCR_WRAP`, `GL_DECR_WRAP` | `swrap` |
| `GL_ARB_window_pos` | the 16 `glWindowPos*ARB` | `wpos` |
| `GL_EXT_multi_draw_arrays` | `glMultiDrawArraysEXT`, `glMultiDrawElementsEXT` | `mdraw` |
| `GL_ARB_texture_mirrored_repeat`, `GL_IBM_texture_mirrored_repeat` | `GL_MIRRORED_REPEAT` | `tex14/mirror` |
| `GL_ARB_texture_env_crossbar` | `GL_TEXTUREn` under `GL_COMBINE` | `tex14/crossbar` |
| `GL_ARB_point_parameters`, `GL_EXT_point_parameters` | `glPointParameterf(v)ARB`, `...EXT` | `point14/atten` |
| `GL_EXT_secondary_color` | the 17 `EXT` entries, `GL_COLOR_SUM` | `scolor/sum` |
| `GL_EXT_fog_coord` | the 5 `EXT` entries, the fog source | `fogcoord/coord` |
| `GL_SGIS_generate_mipmap` | `GL_GENERATE_MIPMAP`, its hint | `genmip/2d` |
| `GL_ARB_depth_texture` | the depth formats, the mode | `depthtex/sample` |
| `GL_ARB_shadow` | the compare (with `GL_ARB_depth_texture` only) | `shadow/compare` |
| `GL_SGIX_depth_texture`, `GL_SGIX_shadow` | the same formats; `GL_TEXTURE_COMPARE_SGIX` (a boolean) and `GL_TEXTURE_COMPARE_OPERATOR_SGIX` (`GL_TEXTURE_LEQUAL_R_SGIX`, `_GEQUAL_R_SGIX`) as other names of the compare mode and function (WP7) | `shadow/sgix` |

`GL_EXTENSIONS` grows from 571 to **1015 bytes** (978 without the
SGIX pair), inside the 1024-byte bound of
`docs/history/plans/s3tc-plan.md` D4 (Quake III 1.11 and Wolfenstein's
multiplayer copy 1024 bytes; `test_gl_table` checks the bound). New rows
go after the existing ones, the SGIX pair last, so a program that cuts
the string loses only them; `GL_IBM_texture_mirrored_repeat` and then
the SGIX pair give way first if a later name would cross the bound.

**Not reported**, a row each if a program on the list asks (and the
bound allows): `GL_ARB_shadow_ambient`, `GL_EXT_shadow_funcs`,
`GL_MESA_window_pos`, `GL_ARB_imaging` (D1), `GL_ARB_point_sprite` and
`GL_NV_point_sprite` (not 1.4; the card's point sprites are the HAL's,
section 10), `GL_EXT_texture_mirror_clamp`.

**The version step.** `GL_VERSION` changes once, to "1.4.0 nv50-legacy
<release>", in a commit of `gl/caps.c` alone after section 9's criteria
(V14). If a feature cannot be built on the card (the hard case is the
compare, H4, which has a fallback), what passes stays reachable through
its rows, the string stays "1.3.0" and the owner decides.

## 3. Foundation (WP0, the first agent)

One commit series on `gl14` that changes no behaviour at the reported
version (`make test`, `make gl-ref-check`, `make win98`, `make
gen-stale` unchanged; one `gl-gpu` and one `gltest` run).

1. **Version 14 as a cap** (`gl/caps.c`, `gl_int.h`): `GL_CORE_REPORTED`
   stays 13, `GL_CORE_BUILT` 13 (raised to 14 by WP8's merge; a package
   checks its work with `-DGL_CORE_BUILT=14` in a build directory of its
   own, as in the 1.3 plan); `GL_CORE_STR` "1.4.0" for 14;
   `gl_caps_has_ext("GL_VERSION_1_4")` answers `gl_caps_core(14)`;
   `limit_taken(GL_MAX_TEXTURE_LOD_BIAS)` also by version 14.
2. **Gates** (`gl_int.h`, D15): `gl_has_blend_color`,
   `gl_has_blend_minmax`, `gl_has_blend_subtract`, `gl_has_blend_fsep`,
   `gl_has_blend_square`, `gl_has_stencil_wrap`, `gl_has_mirror`,
   `gl_has_crossbar`, `gl_has_window_pos`, `gl_has_multidraw`,
   `gl_has_point_param`, `gl_has_scolor`, `gl_has_fogcoord`,
   `gl_has_genmip`, `gl_has_depth_tex`, `gl_has_shadow`: each its rows
   `|| gl_caps_core(14)`; `gl_has_sgix_shadow` by its row alone.
3. **Entries** (`gl/gen/glext.in`, `tools/gen/gldispatch.py`): the
   fourth column takes `GL_VERSION_1_4`; the 94 lines of section 1, the
   `EXT` blend equation under `GL_EXT_blend_minmax|GL_EXT_blend_subtract`.
   `derive_ext` rules: the `EXT`/`ARB` names to the core functions, the
   `glSecondaryColor3*` forms to `glSecondaryColor3f` (the integer
   forms by table 2.6's conversion, as `glColor3*`), the `glFogCoord`
   forms to `glFogCoordf`, the `glWindowPos` forms to `glWindowPos3f`
   (the 2-forms with z 0), `glPointParameteri(v)` to the f forms. The
   entries with a body of their own go into `gl_impl.in` under their
   file with skeletons that call `gl_stub_hit`: `BlendColor`,
   `BlendEquation`, `BlendFuncSeparate` (`state.c`), `WindowPos3f`
   (`rpos.c`), `MultiDrawArrays`, `MultiDrawElements`,
   `SecondaryColorPointer`, `FogCoordPointer` (`arrays.c`),
   `SecondaryColor3f`, `FogCoordf` (`imm.c`), `PointParameterf`,
   `PointParameterfv` (`state.c`). `gl/gen/gl_list.in`: `fixed` for the
   colour, fog coordinate, window position, blend and `PointParameterf`
   entries, `custom` for `PointParameterfv` (1 or 3 floats by `pname`)
   and the two multiple draws (compiled as the draws they make, their
   arrays read at compile time as `glDrawArrays`'s are), `now` for the
   two pointers (client state, 5.4). `make gen-check` checks every new
   signature against `ref/mesa`'s `glext.h`.
4. **Enums** (`gl/glapi.h`): every 1.4 name of section 1 and the
   extensions' names of the same values (`_EXT`, `_ARB`, `_IBM`,
   `_SGIS`, `_SGIX`) and `GL_SGIX_shadow`'s four, checked by `make
   gen-check`.
5. **State up front** (`gl/gl_int.h`, each field with its attribute group
   and its row in `attrib.c`'s `gl_attrib_fields`): `st.blend_color[4]`,
   `st.blend_eq`, `st.blend_src_a`, `st.blend_dst_a` (`GL_COLOR_BUFFER_BIT`);
   `st.point_min`, `st.point_max`, `st.point_fade`, `st.point_atten[3]`
   (`GL_POINT_BIT`); `st.fog_src`, `GLC_COLOR_SUM` (`GL_FOG_BIT`, the
   enable also `GL_ENABLE_BIT`); `st.hint_genmip` (`GL_HINT_BIT`); the
   current secondary colour and fog coordinate and the raster secondary
   colour (`GL_CURRENT_BIT`); `GL_ARR_SCOLOR`, `GL_ARR_FOG` in `enum
   gl_arr` (the client vertex-array group; `glInterleavedArrays` turns
   both off, 2.8); in `struct gl_texobj` `lod_bias`, `gen_mipmap`,
   `depth_mode`, `compare_mode`, `compare_func` (the bound objects'
   parameters of `GL_TEXTURE_BIT`). The new caps join `GLC_DRAWN_MASK`
   only once their package draws them.
6. **Rows**: the twenty names of section 2 into `pending[]` with their
   scenes. No new limit (`GL_MAX_TEXTURE_LOD_BIAS` is the `EXT` row's
   value).
7. **Scenes and harnesses**: `struct gls_gl` gets the new entries (NULL
   when the GL has none); `gls_core(e, 14)`; empty tables in
   `gl/tests/scenes_frag14.c` (`blend14`, `swrap`, `wpos`, `mdraw`),
   `scenes_tex14.c` (`tex14`), `scenes_point14.c` (`point14`),
   `scenes_scolor.c` (`scolor`, `fogcoord`), `scenes_genmip.c`
   (`genmip`), `scenes_depth.c` (`depthtex`, `shadow`), `scenes_core14.c`
   (`core14`), in `gls_run`'s order after `msaa`. `gettab.h` rows get
   version 14 and, for a name an extension row also brings, the row's
   name (the walks ask `gl_caps_has_ext`).
8. **The programs' reading** (`tools/linux/glstrings.py --aggregate`
   over the installed renderers as for 1.2.1 and 1.3.0, and over the
   demos the owner approved from `tmp/gl14/DEMOS.md`): which name each
   asks for, which path it takes when a name appears (Quake 2's point
   particles, Unreal Tournament's and Deus Ex's secondary colour and fog
   coordinate, the UT2003 demo's crossbar), "1.4" next to the GL strings,
   and every copy of `GL_EXTENSIONS` into a buffer: none below 1024
   bytes, or the bound of section 2 changes. Notes in
   `tmp/gl14/wp0/READING.md` for WPD.

## 4. Design by package

Common rules as in the 1.3 plan: portable C99 as gl/ is; changes in
`shader/` also pass `make watcom-check` (rule 2) and keep
`test_ffkeys`' Direct3D digest `1db68e48`; `pushbuf/` keeps compiling
for the HAL (`make win98`, the HAL's tests). Every 3D-class or 2D-class
sequence is checked against Mesa's nv50 driver first (rule 5); what the
card shows goes into `docs/hw/3d.md` or `docs/hw/2d.md` with the date
(through WPD).

### WP1 Blending, stencil wrap, the window position, multiple draws: `gl/state.c`, `gl/hwstate.c`, `gl/rpos.c`, `gl/arrays.c`, `gl/get.c`, `scenes_frag14.c` (Opus)

- **Blending** (4.1.7): `glBlendColor` clamps to [0, 1];
  `glBlendEquation` takes `GL_FUNC_ADD` always, `GL_MIN`/`GL_MAX` by
  `gl_has_blend_minmax()`, the two subtractions by
  `gl_has_blend_subtract()`, else `GL_INVALID_ENUM`; `glBlendFuncSeparate`
  and `glBlendFunc` (which sets both pairs) take table 4.1: every factor
  on both sides but `GL_SRC_ALPHA_SATURATE` (source only), the constant
  ones by `gl_has_blend_color()`, the squaring ones by
  `gl_has_blend_square()`. `hwstate.c` `blend`: `BLEND_EQUATION_RGB` and
  `_ALPHA` the equation, the four factors as `0x4000 | factor`,
  `BLEND_COLOR(0..3)` the floats (Mesa `nv50_state.c` `nv50_blend_state_create`,
  `nv50_set_blend_color`). If H1 shows the card applies factors under
  `MIN`/`MAX`, the factors are sent as `ONE`/`ONE` then. `glGet` of the
  six names, `GL_BLEND_SRC`/`GL_BLEND_DST` the RGB ones.
- **Stencil wrap** (4.1.5): `is_stencil_op` takes `GL_INCR_WRAP` and
  `GL_DECR_WRAP` by `gl_has_stencil_wrap()`; the methods take the value
  as it is. `clear.c`'s stencil quad and `fb.c`'s CPU stencil writes do
  not use the operations.
- **The window position** (2.12): `gli_WindowPos3f(x, y, z)`: the raster
  position (x, y, n + clamp(z)(f - n), w 1), valid; the raster colour and
  secondary colour the current ones clamped to [0, 1] (no lighting); the
  raster texture coordinates the current ones of each unit (no
  generation, no texture matrix); the raster distance the current fog
  coordinate when `GL_FOG_COORDINATE_SOURCE` is `GL_FOG_COORDINATE`, else
  0 (WP5 adds the two attributes; until then the colour and 0). In
  `GL_SELECT` mode a hit at the window z, as Mesa's
  `window_pos3f` (5.2, checked); in `GL_FEEDBACK` mode nothing.
  Compiled into lists as itself (`fixed`).
- **Multiple draws** (2.8): `glMultiDrawArrays` and `glMultiDrawElements`
  loop over the `glDrawArrays`/`glDrawElements` paths for each count above
  0 (locked arrays and `glDrawRangeElements`' trust stay as they are); a
  negative `primcount` is `GL_INVALID_VALUE` (Mesa); compiled into a list
  as the draws they make.

### WP2 Texture state: `gl/tex.c`, `gl/tex_int.h`, `scenes_tex14.c` (Opus)

- **Mirrored repeat** (3.8.7): `GL_MIRRORED_REPEAT` for s, t and r by
  `gl_has_mirror()`; `wrap_hw` gives `G3D_WRAP_MIRROR`; a cube map keeps
  its own rule (edges). H3 checks GL's formula on the card (NEAREST and
  LINEAR across the mirror seams, a 3D texture's r, 1D).
- **Crossbar** (3.8.13, 3.8.15): `GL_TEXTUREn` (n below
  `GL_MAX_TEXTURE_UNITS`) as `GL_SOURCEi_RGB`/`_ALPHA` under `GL_COMBINE`
  by `gl_has_crossbar()`; `gl_tex_combine_stage`'s `FF_TA_GL_TEX0 + n`
  as for combine4 (D14). Unit n's texture is sampled with unit n's
  coordinates; the generators sample a stage's texture where another
  stage names it (`ffps.c` `texval`), which the scenes check for a stage
  before and after the unit it reads.
- **The object's LOD bias** (3.8.8): `glTexParameter(GL_TEXTURE_LOD_BIAS)`
  and its `glGet` by version 14 only; `tsc_of` takes the sum of the
  object's and the unit's bias clamped to the reported maximum (15) and
  then the TSC's [-16, 15] as today; the TSC cache key holds the result.

### WP3 Shadow compare in the shader compiler and the depth-texture probe: `shader/ir/*`, `shader/interp/*`, `shader/backend/nv50/*`, `shader/frontend/keys.h`, `ffps.c`, `pushbuf/g3d_tex.[ch]`, a probe in `tools/linux/gl-gpu` (Opus, effort higher)

The hardware half of depth textures and shadows, written and measured
before gl/ uses it (as the 3D storage was in the 1.3 plan).

- **IR**: `IR_INSTF_TEX_SHADOW` on `IR_OP_TEX` (1D and 2D targets): the
  reference is `s0.z` (a 1D target reads `s0.x` and `s0.z`); not with
  `IR_INSTF_TEX_PROJ` or `_BIAS` (the generator divides itself, D11).
  `validate.c` checks it; `print.c` shows it; `shader/ir/design.md` says
  it.
- **Interpreter** (`sampler.c`, `interp.h`): `struct sh_texture` gets the
  compare function (none, `IR_CMP_LE`, `IR_CMP_GE`): each texel fetched
  is replaced by 1 or 0 before the filter weights, which is H4's model
  of the card (if H4 finds another weighting, that is the model).
- **Code generator** (`lower.c` `lower_tex`, `emit.c`): one more TEX
  argument after the coordinates, the reference (`nv50_ir_lowering_nv50.cpp`
  `handleTEX`: "dref comes before bias/lod"; `emitTEX`: argc + 1 in bits
  22-23 of word 0); a 1D shadow lookup is (s, 0, ref). The simulator
  (`backend/nv50/sim`) follows if it decodes the argument count.
- **Pixel generator** (`keys.h`, `ffps.c`): `ffps_stage.shadow` (OpenGL
  only, 0 for Direct3D): the stage's coordinates become (s / q, t / q,
  sat(r / q)) where the stage projects, (s, t, sat(r)) where it does not,
  and the TEX carries `IR_INSTF_TEX_SHADOW`; `FF_KEY_VERSION` 12. If H4
  fails, the same field makes a nearest TEX of the depth texel, a
  comparison into 0 or 1, and the mode's replication instead (D10's
  fallback), with no TSC compare; the IR flag then stays for the HAL's
  sake unused.
- **g3d** (`g3d_tex.[ch]`): `G3D_TF_Z32F` (TIC COMPONENTS ZF32, R FLOAT,
  G/B/A UINT, swizzle R R R ONE_FLOAT: the `zconv` probe's entry; gl/
  composes the other swizzles of `GL_DEPTH_TEXTURE_MODE`, `0 0 0 R` and
  `R R R R`, into `tic0` as for L8, A8, I8); `struct g3d_sampler` gets
  `compare` (0, or GL's `GL_LEQUAL`/`GL_GEQUAL`): word 0 bit 9 and
  `(func & 7) << 10` (Mesa's `nvgl_comparison_op` of GL's numbers).
- **The probe** (`gl-gpu gdepth`, kept as a test; no GL): an R32 level
  of known depths (a ramp and a checkerboard) in kind 0x70 and in kind
  0x40, written by M2MF; sampled by program pairs from the IR with and
  without `IR_INSTF_TEX_SHADOW` through the Z32F TIC and TSCs of each
  function, nearest and linear, at texel centres, between texels and at
  references below 0 and above 1, each swizzle; the read-backs compared
  with the interpreter. Measurements H4 and H5 (section 8).
- Host tests: `shader/tests` (the IR flag through the interpreter
  against a written model; the code generator's words for argc + 1),
  `test_ffkeys` (the digest; the new field's canonical rules). On the
  card: `shader-gpu ff` keeps passing.

### WP4 Point parameters: `gl/state.c`, `gl/ffmap.c`, `gl/hwstate.c`, `gl/draw.c`, `gl/get.c`, `scenes_point14.c` (Opus)

- `glPointParameterf(v)` and the i forms (derived): `GL_POINT_SIZE_MIN`,
  `GL_POINT_SIZE_MAX` (initially 64, the top of the range),
  `GL_POINT_FADE_THRESHOLD_SIZE` (initially 1; D2),
  `GL_POINT_DISTANCE_ATTENUATION` (three floats, v form only; initially
  1, 0, 0); a value below 0 for the three sizes is `GL_INVALID_VALUE`;
  `GL_POINT_BIT`; lists; `glGet`.
- `ffmap.c` (D3): where the attenuation is not (1, 0, 0) and the draw
  makes points (`GL_POINTS`, or a polygon mode `GL_POINT` on either
  face), the state block asks for the generators' point size with scale
  (`draw_points`, `point_scale`): `FFVS_C_POINT` = (size, max(min, 1),
  min(max, 64)), `FFVS_C_POINTSCALE` = (a, b, c, 1); the program's
  `PSIZE` output goes out through the backend's `vp_psize_slot` as the
  HAL's does, and the `POINT_SIZE` method is not used for that draw.
  Otherwise the CPU's clamp(size, min, max) clamped to [1, 64] is the
  `POINT_SIZE` method's value. The eye distance d is the one the
  generator's `dist_eye` takes (with `gl_pos_w` the divided position, as
  GL's other point computations; checked against 3.3 in the review).
- Aliased points: 3.3.1 rounds the width to the nearest integer; H6
  measures the card's handling of a per-vertex size; if it does not
  round, `ffmap.c` asks for a rounding in the program (a key bit of the
  vertex key, `FF_KEY_VERSION` with it).
- Points of the CPU paths (selection, feedback, the raster position)
  are unaffected: no size reaches them.

### WP5 Secondary colour and the fog coordinate: `gl/imm.c`, `gl/arrays.c`, `gl/ffmap.c`, `gl/swtnl.c`, `gl/rpos.c`, `gl/drawpix.c`, `gl/meta.c`, `gl/list.c`, `gl/attrib.c`, `gl/get.c`, `shader/frontend/keys.h`, `ffvs.c`, `ffkeys.c`, `scenes_scolor.c` (Opus, effort higher)

- **Current values** (2.7): `glSecondaryColor3f` (alpha 1; the other
  forms derived with table 2.6's conversions), `glFogCoordf`; allowed
  inside `glBegin`/`glEnd`; `GL_CURRENT_SECONDARY_COLOR`,
  `GL_CURRENT_FOG_COORDINATE`; `GL_CURRENT_BIT`; lists (`fixed`).
- **Arrays** (2.8): `glSecondaryColorPointer` (size 3 only; byte to
  double types), `glFogCoordPointer` (float, double), the client states,
  their queries and pointers, `GL_CLIENT_VERTEX_ARRAY_BIT`,
  `glInterleavedArrays` turning both off, `glArrayElement`
  (`gl_arr_element`), the locked arrays. The vertex fetch: three
  unsigned bytes as FORMAT 8_8_8 UNORM and one float as FORMAT 32 where
  the client's stride and alignment allow (H7), else converted on the
  CPU into four bytes and one float as the other converted arrays are;
  an array that is off is the current value as a constant attribute
  (`VTX_ATTR`).
- **Immediate mode** (D6): `struct gl_vtxw` gets `scol[4]` and `fog`
  (72 bytes, `GL_VTXW_SCOL` 64, `GL_VTXW_FOG` 68); `gl_ffmap_needs`
  reports a program that reads the secondary colour (`GL_COLOR_SUM` on
  without lighting) or the fog coordinate (fog on with the coordinate
  as source); every reader of the wide layout (`gl_tnl_in_imm`,
  selection, the expanded array draws) takes the new size.
- **The colour sum** (3.9, D4): `ffmap.c` sets the Direct3D specular
  states: without lighting `has_specular` from the declaration (the
  array or the constant) and `specular_add` while `GL_COLOR_SUM` is on;
  with lighting as today. Flat shading already takes `COLOR1` flat.
- **The fog coordinate** (3.10, D5): `glFog(GL_FOG_COORDINATE_SOURCE)`
  takes `GL_FOG_COORDINATE` or `GL_FRAGMENT_DEPTH` by
  `gl_has_fogcoord()` (the refusal of `gl/design.md` 12 goes);
  `ff_fog_distance` gets the source; the vertex key's
  `FFVS_FOGEYE_COORD` makes `FOG0` = the input `FOG0.x` (a vertex input
  of semantic `FOG`, bound to the array or the constant), `fog_abs` 0;
  `FF_KEY_VERSION` 13 (12 is WP3's). `GL_NV_fog_distance`'s mode has no
  effect under the coordinate source.
- **The CPU vertex pipeline** (`swtnl.c`): `struct gl_tnl_in`/`_out`
  carry the secondary colour (unlit: the current or the array's) and
  the fog coordinate; `test_gl_swtnl` compares them with the program's
  `COLOR1` and `FOG0`. Feedback keeps the primary colour (5.3).
- **The raster position** (2.12): the raster secondary colour (lit or
  current); the raster distance the current fog coordinate under the
  coordinate source; `GL_CURRENT_RASTER_SECONDARY_COLOR` is not a 1.4
  query (the state is internal). **Bitmaps** (3.7): the quad of
  `drawpix.c`/`meta.c` takes the raster secondary colour as its
  secondary colour and, under the coordinate source, the raster distance
  as its fog coordinate; **pixel rectangles** (3.6.4) take the raster
  distance for fog and no secondary colour.
- **Evaluators** (5.1): evaluated vertices take the current secondary
  colour and fog coordinate (1.4 has no maps for them).
- WP1's window position gets its two attributes here.

### WP6 Automatic mipmap generation: `gl/tex.c`, `gl/teximage.c`, `gl/texcomp.c`, `gl/tex_int.h`, `gl/tests/fake.[ch]`, `scenes_genmip.c`, a probe in `tools/linux/gl-gpu` (Opus)

- `GL_GENERATE_MIPMAP` per object (`glTexParameter`, `glGet`,
  `GL_TEXTURE_BIT`, lists), `GL_GENERATE_MIPMAP_HINT` (`glHint`, kept,
  D12), by `gl_has_genmip()`.
- **When** (3.8.8): after `glTexImage1D/2D/3D`, `glTexSubImage*`,
  `glCopyTexImage1D/2D`, `glCopyTexSubImage*`, `glCompressedTexImage2D`
  and its sub-image call change the base level (`GL_TEXTURE_BASE_LEVEL`)
  of an object with the flag on, never for a proxy target; a cube map's
  changed face only. **What**: levels base + 1 to p, p the last level of
  a complete chain by 3.8.10 under `GL_TEXTURE_MAX_LEVEL`, each with the
  base level's internal format and border, defined as if given by
  `glTexImage*` (sizes, `glGetTexLevelParameter`), in the chain level 0
  allocated (the level-chain rule).
- **How** (D12): `gl_tex_genmip(c, t, face)`: per level the 2D engine's
  bilinear blit from level l to l + 1 (`pb_nv50_2d_blit_ctl` with the
  4x resolve's control word and phase, `core/msaa.h`, DU = DV = 2, a
  dimension already 1 kept with DU or DV 1 as H8 decides) on the
  block-linear surfaces of both levels, for the storages and cases H8
  passes; the CPU's box filter otherwise: the level read back by the
  `glGetTexImage` path (`gl_tex_get_rows`), filtered, uploaded by the
  sub-image path. 3D textures on the CPU (2x2x2). S3TC (`texcomp.c`) on
  the CPU from the RGBA image the encoder had (a `glTexImage2D` of the
  base level) or from the base level decoded by the card's rule, each
  level encoded. A depth storage as R32_FLOAT where H8 passes. One kick
  for the chain; no wait on the GPU path.
- The fake (`fake.c`) models the 2D engine's reduction by H8's measured
  rule so that `test_gl_teximage` can judge chains on the host.
- **The probe** (`gl-gpu ggenmip`, kept; no GL): chains of each storage
  (RGBA8, RGBX8, R8, G8R8, R32_FLOAT) from 64 x 64, 64 x 4, 4 x 64, 1 x 32
  and 32 x 1 with random texels, reduced by the 2D engine, every texel
  read back and compared with the exact box mean (H8).

### WP7 Depth textures and shadows in gl/: `gl/tex.c`, `gl/teximage.c`, `gl/tex_int.h`, `gl/pixel.c`, `gl/ffmap.c`, `gl/fb.c`, `gl/get.c`, hunks in `gl/attrib.c`, `gl/list.c`, `scenes_depth.c` (Opus, effort higher)

- **Formats and targets** (3.8.1): `GL_DEPTH_COMPONENT`, `_16`, `_24`,
  `_32` by `gl_has_depth_tex()`, base format `GL_DEPTH_COMPONENT`,
  storage `GL_TH_Z32F` (D7; four bytes a texel); 1D, 2D and their
  proxies; any other target `GL_INVALID_OPERATION`; the format pairing
  of 3.8.1 (`GL_INVALID_OPERATION` both ways). Not compressed, never
  S3TC.
- **Images**: `glTexImage1D/2D` and `glTexSubImage1D/2D` with
  `GL_DEPTH_COMPONENT` data through the pixel core's depth unpack (every
  type, `GL_DEPTH_SCALE`/`_BIAS`, clamped to [0, 1], table 2.6/2.9 as for
  `glDrawPixels`); `glCopyTexImage1D/2D` and `glCopyTexSubImage1D/2D` of a
  depth level from the depth buffer (3.8.2), by the read-back path
  (`gl_fb_read_zs` rows, the transfer's depth scale and bias, uploaded),
  and by a 2D-engine copy where H5 passes and no transfer is set
  (single-sampled drawables; forced FSAA takes the read-back path, which
  reads the samples as `glReadPixels` does).
- **Queries** (D9): `glGetTexImage` refuses as D9 says;
  `glGetTexLevelParameter` answers `GL_TEXTURE_DEPTH_SIZE` 32 for a depth
  level and 0 otherwise, the colour sizes 0; `GL_TEXTURE_INTERNAL_FORMAT`
  as given.
- **Parameters**: `GL_DEPTH_TEXTURE_MODE` (`GL_LUMINANCE`,
  `GL_INTENSITY`, `GL_ALPHA`; initially luminance),
  `GL_TEXTURE_COMPARE_MODE` (`GL_NONE`, `GL_COMPARE_R_TO_TEXTURE`) by
  `gl_has_shadow()`, `GL_TEXTURE_COMPARE_FUNC` (D8); on every target,
  kept and pushed; effective only on a depth texture (3.8.14).
- **Sampling**: the TIC of a depth texture is `G3D_TF_Z32F` with the
  mode's swizzle; the texture environment takes it as a luminance,
  intensity or alpha texture (table 3.22's row of the mode); the border
  colour's first component is the border depth (3.8.7; H4 checks it
  under `GL_CLAMP_TO_BORDER` with the compare). With the compare on a
  depth texture: the TSC's compare and function (D10), the stage's
  `ffps_stage.shadow`, and r in the vertex program's output for the
  stage (`gl_ffmap_needs` asks for r and q as for a cube map or a
  generation).
- **Generation**: WP6's path for the depth storage.
- `GL_ARB_depth_texture` and `GL_ARB_shadow` are the same code under
  their rows; `GL_ARB_shadow` only together with the depth row.
- **The SGIX pair**: `GL_SGIX_depth_texture` is the same formats (its
  `_SGIX` names have the ARB values); `GL_SGIX_shadow`'s
  `GL_TEXTURE_COMPARE_SGIX` (true: `GL_COMPARE_R_TO_TEXTURE`, false:
  `GL_NONE`) and `GL_TEXTURE_COMPARE_OPERATOR_SGIX`
  (`GL_TEXTURE_LEQUAL_R_SGIX`: `GL_LEQUAL`, `_GEQUAL_R_SGIX`:
  `GL_GEQUAL`) are `glTexParameter` and `glGetTexParameter` names of
  the same two fields, by `gl_has_sgix_shadow()`, as NVIDIA's drivers of
  the time kept one state under both. Scene `shadow/sgix` (the compare
  through the SGIX names, the state seen through both; "not offered" on
  `gl-ref`, whose Mesa has no SGIX names).

### WP8 The rest of 1.4 and its version: `gl/get.c`, `gl/tests/gettab.h`, `scenes_core14.c` (Opus)

`gettab.h` rows of version 14 for every name of 1.4's state tables not
yet in; `core14/get-all` and `core14/version` (the string's form, every
1.4 feature usable with no extension name consulted); a last pass over
appendix G and the 1.4 state tables against the code, what it finds
closed here or handed to the package that owns it; `GL_CORE_BUILT` 14;
then V14 (section 7).

### WPD Documents (one agent, after V14)

As in the 1.3 plan: `gl/README.md` (what it implements, the extension
table, files, scene counts), `gl/design.md` (5: blending, stencil wrap,
the window position, points, the two attributes, mipmap generation,
depth textures and shadows; 7: the entries, the version 14 cap; 9; 10;
12: D1-D15 where they are behaviour, the removed limits),
`shader/frontend/design.md` and `README.md` (`FF_KEY_VERSION` 12 and 13,
`FFVS_FOGEYE_COORD`, `ffps_stage.shadow`), `shader/ir/design.md` (the
shadow flag), `pushbuf/README.md` (`G3D_TF_Z32F`, the sampler's
compare), `gl32/README.md`, `docs/hw/3d.md` and `docs/hw/2d.md`
(H1-H8), `docs/ddi/runtime.md` 15a (the 1.4 core names), `docs/testing.md`
2.6, 2.7, 3.2 (groups, counts, the probes), `docs/compat.md` (WP0's
reading, the application runs, the demos), `tests/games.md` (the new
demos), `docs/open-points.md`, `docs/roadmap.md` item 2,
`docs/history.md` (timeline, the decisions D1-D15). No package edits
documents; each hands its facts over in its merge request text, which
the lead keeps in `tmp/gl14/<wp>/HANDOVER.md` for this agent. When the
plan is executed it moves unchanged to `docs/history/plans/`.

## 5. Tests

Each scene draws through the GL API, reads back and judges against a
model (`gl/design.md` 10); it passes `gl-ref` (Mesa's llvmpipe implements
all of 1.4) before the card, or prints a reasoned `known`. Rows wait in
`pending[]` until their scene passes on the card and in the guest.

| Package | Scene groups (`gl/tests/scenes_<file>.c`) | Host tests | Rows |
| --- | --- | --- | --- |
| WP1 | `blend14`: `color` (each constant factor as source and destination, 32 and 16 bpp), `minmax` (factors ignored), `subtract`, `revsubtract` (clamped at 0), `separate` (colour and alpha factors apart, `SRC_ALPHA_SATURATE` as alpha 1), `square`, `state`, `attrib`, `list`, `errors`; `swrap`: `incr` and `decr` across 255 and 0, under write masks, a volume counted in two passes (front faces `GL_INCR_WRAP`, back faces `GL_DECR_WRAP`) over a stencil cleared to 255, so that both wrap); `wpos`: `xyz` (the depth range, z clamped), `colors` (lighting on is ignored), `texcoords` (no generation, no matrix), `distance` (fog from the raster distance), `bitmap`, `drawpixels`, `select`, `list`; `mdraw`: `arrays`, `elements` (each type), `zero-counts`, `locked`, `list`, `errors` | `test_gl_state` (the validation tables), `test_gl_arrays` (the loops), `test_gl_list` (the savers) | the five blend rows, `GL_EXT_stencil_wrap`, `GL_ARB_window_pos`, `GL_EXT_multi_draw_arrays` |
| WP2 | `tex14`: `mirror` (s, t, both; nearest and linear across the seams; 1D; a 3D texture's r; under the `GlClampSpec` configuration), `crossbar` (unit 0 reads `GL_TEXTURE1`, unit 1 `GL_TEXTURE0`, both swapped, alpha sources, a disabled source unit), `lodbias-object` (the sum with the unit's, both clamps, two units with one texture), `errors` | `test_gl_tex` (wrap, TSC words of the bias), `test_gl_combine` (crossbar sources) | the two mirror rows, `GL_ARB_texture_env_crossbar` |
| WP3 | `gl-gpu gdepth` (the probe) | `shader/tests` (the flag in the interpreter and the code generator), `test_ffkeys` (digest) | none |
| WP4 | `point14`: `atten` (linear and quadratic at several distances, against 3.3 in doubles), `clamp` (min, max, the implementation's 64), `default` (attenuation (1, 0, 0) with min and max), `smooth`, `polygon-mode`, `msaa` (on the formats with samples), `state`, `attrib`, `list`, `errors` | `test_gl_state` (point parameters), `test_ffkeys` (the GL point keys) | the two point rows |
| WP5 | `scolor`: `sum` (current and array, every type, with and without `GL_COLOR_SUM`), `lit` (lighting implies the sum; single and separate colour), `textured` (after the stages), `fog-order` (before fog), `flat`, `rasterpos`, `bitmap`, `immediate` (inside `glBegin`), `interleaved`, `list`, `attrib`; `fogcoord`: `coord` (linear, exp, exp2 from the attribute, interpolated), `negative` (no absolute value), `array` (float, double, strides), `source` (switching), `rasterpos`, `bitmap`, `fog-distance-mode` (no effect under the coordinate), `list`, `attrib` | `test_gl_imm` (the 72-byte layout), `test_gl_arrays` (the fetch), `test_gl_swtnl` (`COLOR1`, `FOG0`), `test_gl_fog` (the source), `test_ffkeys` | `GL_EXT_secondary_color`, `GL_EXT_fog_coord` |
| WP6 | `genmip`: `2d` (each storage, against a box filter with H8's tolerance), `1d`, `3d`, `cube` (the changed face only), `subimage`, `copy` (`glCopyTexSubImage2D` into level 0), `base-level` (base and max level), `npot-chain` (64 x 4), `s3tc` (encoded levels within the encoder's bounds), `depth`, `proxy` (no generation), `flag-off`, `attrib`, `list`; `gl-gpu ggenmip` (the probe) | `test_gl_teximage` (the triggers, the levels defined), `test_gl_tex` (the CPU box filter) | `GL_SGIS_generate_mipmap` |
| WP7 | `depthtex`: `sample` (each mode under `GL_REPLACE` and `GL_MODULATE`), `upload` (every type, scale and bias), `copy`, `copysub` (from drawn depths, read back by nearest sampling), `1d`, `mipmap`, `level` (`GL_TEXTURE_DEPTH_SIZE`), `proxy`, `getteximage` (D9), `errors` (targets, pairing), `attrib`, `list`; `shadow`: `compare` (`GL_LEQUAL`, `GL_GEQUAL`, nearest, a ramp against a constant r: the exact boundary), `linear` (in [0, 1], monotone, H4's model), `projected` (an occluder's depth copied, a floor lit through `GL_EYE_LINEAR` s, t, r, q and a texture matrix: the shadow's outline), `clamp-r`, `border`, `non-depth` (the compare bypassed on an RGBA texture), `unit1`, `fsaa` (copy under forced FSAA), `sgix` | `test_gl_teximage` (depth images), `test_gl_tex` (TIC swizzles, TSC compare words) | `GL_ARB_depth_texture`, `GL_ARB_shadow`, the SGIX pair |
| WP8 | `core14/get-all` at 1.4, `core14/version` | `test_gl_get` at version 14 (every 1.4 name; no answer outside the table at 1.3 and 1.4), `test_gl_table` (the string, 1015 bytes, the bound) | none |

**gltest** runs the same groups in the guest; its `getproc` case
checks the 47 core entries of 1.4 (given at 1.4, NULL before) and each
`EXT`/`ARB` name by its row.

**Applications** (the reference VM; a pass is the expected picture
through `capshot.py`, a log without `not implemented`, `FAULT`, an `[E]`
line, a fence timeout or a new GL error, and the extension lines that
the rows explain). Run on the build with the twenty rows, then on the
build with "1.4.0":

| Program | Looks at |
| --- | --- |
| Before the rows: WP0's reading | what each program will do with the new names (section 3, item 8) |
| Quake 2 3.14 | point particles with `gl_ext_pointparameters` 1 (its default): the blaster's and the explosions' particles as attenuated points; `timedemo` within the noise, against `gl_ext_pointparameters 0` back to back |
| Jedi Knight II demo, Soldier of Fortune II demo | "...using GL_EXT_point_parameters" and "GL_EXT_secondary_color" lines; their particles and weather where a map has them |
| Unreal Tournament 436 and Deus Ex 1.112fm, OpenGLDrv | "Device supports" `GL_EXT_secondary_color` (and `GL_EXT_fog_coord` in Deus Ex); the fog and specular paths they take; `DM-Turbine`, Liberty Island |
| UT2003 demo, OpenGL | `GL_ARB_texture_env_crossbar` in "Device supports"; the fly-by Antalus, picture and frame rate against the build without the rows |
| NeHe lessons 1-48 | as at 1.3.0; lesson 41 now runs (volumetric fog through `GL_EXT_fog_coord`) |
| Serious Sam TFE and TSE demos | whether the Serious Engine asks for the blend entries now (`GlLog` = 1); the logs |
| The 1.3 regression set (GLQuake, Quake III 1.11 and 1.32, Wolfenstein, Elite Force, Medal of Honor, Alice, Half-Life: Uplink) | no regression; each Quake III-engine game prints the 1015-byte `GL_EXTENSIONS` whole |
| The demos approved from `tmp/gl14/DEMOS.md`, its top picks: Tribes 2 (free since 2004; the fog coordinate on every fogged building), the ThinkTanks and Marble Blast Gold demos (the same Torque path), the IL-2 Sturmovik demo (secondary colour), FlightGear 0.9.8a (point parameters for its lights), DarkPlaces with the Quake shareware data (every blend through `glBlendFuncSeparateEXT`, the subtraction), the UT2004 demo's OpenGL renderer (the crossbar), the small tech demos of Paul's Projects, Delphi3D, NVIDIA's SDK, Humus and CodeSampler (shadow maps through the ARB and SGIX names, stencil wrap, mipmap generation, mirrored repeat, min/max, subtraction), utglr for the installed Unreal Tournament (multiple draws, secondary colour) | start, a map or scene for a few minutes, the extension lines, the feature in use (fog volumes, shadows, lights, particles) against the same demo with the row's name hidden where the demo has a switch; each a row in `tests/games.md` |

A regression that a row causes is fixed if it is ours; if it is the
program's own (it takes a path that needs what we do not offer), the
case goes to the owner with the choice between the row and the program
(section 10).

## 6. Packages, files, order

Run **sequentially**, in this order; each is one agent in its own
worktree and branch off `gl14`, merged by the lead after section 7's
steps. Sizes are new and changed lines with tests: S below 500, M 500
to 1200, L above. Opus implements and reviews every package; "higher" is
the agent's reasoning effort one step above the default.

| # | WP | Owns | Size | Implements | Reviews |
| --- | --- | --- | --- | --- | --- |
| 1 | WP0 foundation | section 3; afterwards the lead owns `gl_int.h`, `glapi.h`, `gl/gen/*`, `gldispatch.py`, `caps.c`, Makefiles, `scenes.c`, `scenes_int.h`, `scenes.h` | M (mechanical) | Opus | lead |
| 2 | WP1 blending, stencil wrap, window position, multiple draws | `gl/state.c`, `hwstate.c`, `rpos.c`, `arrays.c` (the draws), `get.c`, `scenes_frag14.c` | M | Opus | Opus |
| 3 | WP2 texture state | `gl/tex.c`, `tex_int.h`, `scenes_tex14.c` | S | Opus | Opus |
| 4 | WP3 shadow compare in shader/, the probe | `shader/ir/*`, `shader/interp/*`, `shader/backend/nv50/*`, `shader/frontend/keys.h`, `ffps.c`, `pushbuf/g3d_tex.[ch]`, the probe | M | Opus, higher | Opus, higher |
| 5 | WP4 point parameters | `gl/state.c`, `ffmap.c`, `hwstate.c`, `draw.c`, `scenes_point14.c` | S-M | Opus | Opus |
| 6 | WP5 secondary colour, fog coordinate | `gl/imm.c`, `arrays.c`, `ffmap.c`, `swtnl.c`, `rpos.c`, `drawpix.c`, `meta.c`, `list.c`, `shader/frontend/keys.h`, `ffvs.c`, `ffkeys.c`, `scenes_scolor.c` | L | Opus, higher | Opus, higher |
| 7 | WP6 mipmap generation | `gl/tex.c`, `teximage.c`, `texcomp.c`, `gl/tests/fake.[ch]`, `scenes_genmip.c`, the probe | M | Opus | Opus, higher |
| 8 | WP7 depth textures and shadows in gl/ | `gl/tex.c`, `teximage.c`, `tex_int.h`, `pixel.c`, `ffmap.c`, `fb.c`, `scenes_depth.c`, named hunks elsewhere | L | Opus, higher | Opus, higher |
| 9 | WP8 rest of 1.4 | `gl/get.c`, `gettab.h`, `scenes_core14.c` | S | Opus | lead |
| 9a | WP9 four texture units (owner, 2026-11-25) | `gl/gl_int.h` (`GL_TEX_UNITS` 4), every per-unit structure and loop in gl/ (state, arrays, immediate layout, attrib, lists, combine and crossbar sources, texgen, the matrices), `ffmap.c` and the key (units 2 and 3; `FF_KEY_VERSION` as the generators need), the TIC/TSC bindings 2-3, `caps.c` (`GL_MAX_TEXTURE_UNITS` 4 under rule 1), `scenes_tex4.c` | M | Opus, higher | Opus, higher |
| 10 | V14 | the version step and the application runs (sections 7, 9); UT2003's frame rate at 2 against 4 units | - | lead | - |
| 11 | WPD | every `*.md`; the plan moves to `docs/history/plans/` | M | Opus | lead |

The order puts the cheap features first (their rows can be run in the
guest early), the one hardware unknown with a design consequence (the
compare, WP3) before gl/ depends on it, and the two packages that touch
the generators (WP3, WP5) apart from each other. Effort "higher" goes
where a wrong reading costs a card session or hides behind passing
tests: the code generator's TEX and its model (WP3), the vertex layout
and the generators' new input (WP5), and the texture paths of depth
images (WP7); the reviews of those and of the generation triggers (WP6)
read against 1.4's text with section numbers. If an agent is stuck on
the card (a picture the fake or the interpreter does not predict), the
lead stops it and hands that defect to a fresh agent at effort higher
with the evidence, rather than letting the first iterate on card
sessions.

A package that needs a change in a file it does not own asks the lead,
who commits it on `gl14` first, or lets the package make the hunk and
names it in the handover.

## 7. Integration, review, test

1. Worktree and branch: `git worktree add ../nvlegacy-wt/<wp> -b
   gl14-<wp> gl14`; small commits `gl14: <wp>: ...`. Tools and output
   under the main checkout's gitignored `tmp/gl14/<wp>/`, never `/tmp`.
2. Before asking for the merge, in the worktree: `make test`, `make
   gen-stale`, `make gen-check`, `make gl-ref-check`, `make win98`,
   `make watcom-check` if `core/` or `shader/` changed, and the
   package's groups on the card: `flock
   tmp/card.lock build/gl-gpu <groups>` (the VM
   off; nothing but `capd` reads the capture device).
3. Review by an agent that did not write the package, against the
   specification's text with section numbers in its findings; the
   findings go back to the package's agent (resumed), not to a third.
4. The lead merges (`git merge --no-ff gl14-<wp>`), then in the main
   checkout: `make test`, `make win98`, the whole `gl-gpu` under the lock
   (every group and configuration, 0 failures), then the VM
   (`tools/vm/cycle.sh`, `tools/vm/glrun.sh gltest`) with the package's
   groups, then `gltest` whole. A merge that is red is reverted.
5. Rows: after the card and the guest pass, the lead moves each row from
   `pending[]` to `exts[]` in a commit of `caps.c` alone (the guest run
   of a row on a build that carries it, `gl/design.md` 9); then that
   row's application runs of section 5.
6. **The version step** (V14): a build with `GL_CORE_REPORTED` 14,
   prepared apart; on it `make test`, the whole `gl-gpu`, the whole
   `gltest` (`core14/version` and `getproc` among them), `make hw-test`,
   `tools/vm/gates.sh`, then section 5's applications. Only then the
   commit of `caps.c` alone lands on `gl14`.
7. At the end: WPD, a summary for the owner in `tmp/gl14/REPORT.md`
   (what was built, the decisions taken without the owner, the
   measurements, the application and demo results). Nothing is pushed;
   `gl14` waits for the owner like the earlier OpenGL branches.

## 8. Measurements on the card

Each is a scene or a probe, recorded in `docs/hw/3d.md` (`2d.md` for H5
and H8) with the date:

| # | Package | Question | If the answer is no |
| --- | --- | --- | --- |
| H1 | WP1 | `MIN`/`MAX` ignore the factors; the four constant factors with `BLEND_COLOR` at 32 and 16 bpp and on formats with samples; the subtractions clamp at 0; `SRC_ALPHA_SATURATE` as an alpha source factor is 1 | under `MIN`/`MAX` the factors are sent as `ONE`/`ONE`; another failure is a defect to find, not a tolerance |
| H2 | WP1 | `INCR_WRAP` from 255 gives 0 and `DECR_WRAP` from 0 gives 255 on Z32_S8_X24, under partial write masks and in a volume counted in two passes | none known: the operations are the HAL's `D3DSTENCILOP_INCR`/`DECR`; a failure stops the row and goes to the owner |
| H3 | WP2 | `MIRROR` is GL's mirrored repeat (3.8.7) at the seams under NEAREST and LINEAR, on r of a 3D texture and on 1D | none expected (Direct3D's mirror matched the RGB device); a seam off by a texel is a defect |
| H4 | WP3 | the TSC compare with the reference as one more TEX argument on a ZF32 TIC: exact under NEAREST for `LEQUAL` and `GEQUAL`; under LINEAR the weighting (the interpreter's model); with storage in kind 0x70 as well as 0x40; whether the card clamps the reference (D11 clamps anyway); the mode's swizzle applied to the result; the border depth under `GL_CLAMP_TO_BORDER` | D10's fallback: the program compares one nearest texel and replicates the result by the mode; the TSC compare stays off; if only kind 0x40 works, depth textures are allocated in it |
| H5 | WP3, WP7 | the 2D engine copies a rectangle of the Z32_S8_X24 buffer, taken as RG32_FLOAT, into an R32_FLOAT level, bits equal to M2MF's | every depth copy takes the read-back path (`gl_fb_read_zs`) |
| H6 | WP4 | a per-vertex point size: the width of an aliased point at x.25, x.5, x.75 (3.3.1: the nearest integer); smooth points; polygon mode `GL_POINT` with the program's size; points on formats with samples | the vertex program rounds the size for aliased points (a key bit, `FF_KEY_VERSION` with it) |
| H7 | WP5 | the fetch of three unsigned bytes (FORMAT 8_8_8) and of one float (FORMAT 32) at a client's stride, the missing components (0, 0, 1) and (0, 0, 0, 1) | the CPU converts such arrays into four bytes and one float |
| H8 | WP6 | the 2D engine's bilinear 2:1 reduction (the 4x resolve's control and phase) on A8B8G8R8, X8B8G8R8, R8, G8R8 and R32_FLOAT levels, and with one dimension already 1, within one 8-bit step of the box mean (floats within 2^-20) | the CPU's box filter for that storage or case |

## 9. Exit criteria for "1.4.0"

**`GL_VERSION` may say "1.4.0 nv50-legacy <release>" when all of these
hold:**

1. WP0-WP8 are merged; every feature of section 1's table is built (D1
   for the imaging subset's rest); `grep -h 'gl_stub_hit(gl_entry_cur)'
   gl/*.c` finds nothing.
2. `make test` passes with `test_gl_get` walking every 1.4 name and
   `test_ffkeys`' Direct3D digest `1db68e48`; `make watcom-check` passes;
   `make gl-ref-check` has no failure in the 1.4 groups (`blend14`,
   `swrap`, `wpos`, `mdraw`, `tex14`, `point14`, `scolor`, `fogcoord`,
   `genmip`, `depthtex`, `shadow`, `core14`).
3. The whole `gl-gpu` run passes on the card in every configuration
   (the three buffer configurations, forced FSAA 2x/4x/8x, `GlClampSpec`,
   forced anisotropy, the seven multisample configurations) and the
   probes `gdepth` and `ggenmip`, 0 failures, with H1-H8 recorded.
4. `gltest` whole passes in the guest at 32 and 16 bpp on the build that
   carries the version, `getproc` with the 47 core entries among it,
   and `msaa:2/4/8` and `fsaa:forced` with the 1.4 groups.
5. `make hw-test` and `tools/vm/gates.sh` pass on that build, and section
   5's application runs show no regression that is ours.

The twenty rows land by rule 1 on their own, each when its scene has
passed on the card and in the guest; they do not wait for the version
and the version does not wait for them. The demos are not a criterion:
what they show goes to `docs/compat.md` and, where it is ours, into the
packages or `docs/open-points.md`.

## 10. Risks and open questions

- **The compare on the card** (H4) is the one feature without a
  precedent here (the HAL has no depth textures). WP3 measures it before
  gl/ depends on it; D10 has a fallback that needs no sampler compare.
- **A program changes its path when a name appears**: Quake 2 draws its
  particles as points, Unreal Tournament and Deus Ex may move their fog
  or specular to the secondary colour and the fog coordinate, the UT2003
  demo may change its combiner setup with the crossbar. Section 5 runs
  each before and after its row; a regression that is the program's own
  goes to the owner with the row's removal as the alternative.
- **The extension string** grows to 1015 of 1023 bytes; WP0's reading
  confirms no installed program or approved demo copies it into less.
  Call of Duty and its United Offensive demo crash on a string that is
  too long (Wine bugs 43060 and 39478), but with strings of the drivers
  of their own time (the workarounds cut the string to 2002-2004's
  extensions, longer than 1015 bytes); WP0's reading checks their
  buffer if the owner installs one. A name beyond these replaces
  `GL_IBM_texture_mirrored_repeat` or the SGIX pair.
- **Mipmap generation behind a program's back**: a program that keeps
  `GL_GENERATE_MIPMAP` on a texture it updates every frame pays a chain
  of 2D blits each time (no wait); one whose storage needs the CPU path
  pays a read-back. The application runs show it; the CPU cases are 3D,
  S3TC and what H8 refuses.
- **The generators change twice** (`FF_KEY_VERSION` 12 and 13, OpenGL
  fields only); the Direct3D digest is the guard, as before.
- **The wide layout grows** to 72 bytes; every reader of it is in
  `test_gl_imm`, `test_gl_swtnl` and the selection tests.
- **Sequential work** means a late package can find a gap in an early
  one; the fix goes on `gl14` by the lead or the resumed agent, with the
  early package's tests rerun.
- **Decided without the owner, for review**: D1-D15 and the twenty
  names (with `GL_IBM_texture_mirrored_repeat` the first to go, then the
  SGIX pair), the names not reported, one version step.
- **Open for the owner**:
  - **Texture units 3 and 4** (D13): decided by the owner on 2026-11-25:
    four units, as WP9 (section 6's row 9a) after WP8 and before V14.
    1.4 needs two; the UT2003 demo's renderer is set for up to eight
    (`MaxTextureUnits=8`) and engines of 2003-2004 use four where
    offered; the Direct3D HAL already offers eight stages through the
    same generators. Measure: UT2003's fly-by at 2 and at 4 units (the
    tab or a registry switch limiting the units for the A/B run).
  - **Point sprites** (`GL_ARB_point_sprite`, `GL_NV_point_sprite`):
    not 1.4 (2.0 core), but the card's sprites are the HAL's measured
    path (`docs/hw/3d.md` "Point sprites") and particle-heavy demos of
    2003-2004 ask for them: a small package after V14 if a demo on the
    list wants it.
  - **`GL_ARB_vertex_program`**, approved together with 1.4 and used
    (mostly optionally) by 2003-2004 engines: a front end into the
    shader IR that the Direct3D vertex shaders already use; not part of
    this plan.
  - Whether `gl14` is merged with the earlier OpenGL branches or after
    its own review.
