# Fixed-function program generators: design

The G92 has no fixed-function hardware, so every draw without an
application shader runs programs generated from the current render state
(docs/architecture.md section 4.3). This document is the contract
between the generators (`ffkeys.c`, `ffvs.c`, `ffps.c`, `fog.c`,
`dither.c`, `a2c.c`), their two users (the Direct3D HAL, `hal32/d3d/`, and the
OpenGL driver, `gl/ffmap.c`) and the backend: the keys, the I/O
semantics, the constant layout, every formula with its source, and the
choices made where the references disagree. The file table of the
folder is `README.md` beside it; the IR the generators emit is
`shader/ir/design.md`.

## 1. Flow

```
DP2 RENDERSTATE / TEXTURESTAGESTATE --ff_state_set_rs/tss--> struct ff_d3d_state
draw: HAL fills tex_target[], nlights/light_type[], decl, decl_tc_dims[], draw_points, vs_is_ff, ps_is_ff
ff_build_keys(&state, &vk, &pk, light_order); ff_state_unsupported(&state) -> log / fall back (section 8; nothing reported today)
cache lookup by ff_key_hash(key bytes) + memcmp
miss: sh_compile_ffvs(&vk, &prog) / sh_compile_ffps(&pk, &prog)
      = sh_build_ffvs/ffps (validated IR) + sh_nv50_compile (NV50 code + 3D class state)
constants: HAL writes ffconst.h layout (lights in light_order) and IR_FILE_BUMPENV
```

`sh_build_ff*` follow the `sh_parse_tokens` contract: `SH_OK` and an
initialised, validated module (usage computed) the caller frees with
`ir_module_fini`, or an error with `diag` filled (`SH_ERR_ARG` for a
malformed key). `m->source` is `IR_SRC_FFVS` / `IR_SRC_FFPS`, version 0.0.
Either key may be skipped when that stage is programmable
(`ff_build_keys(s, NULL, &pk, NULL)`).

## 2. I/O semantics

Linkage is by semantic (ir/design.md section 2). Inputs the HAL's vertex
fetch provides to the vertex program:

| Semantic | Content | Read when |
| --- | --- | --- |
| `POSITION0` | object position xyz (w ignored: D3D uses 1, Wine `test_ffp_w`; OpenGL's `gl_pos_w` takes the input w) | not XYZRHW |
| `POSITIONT0` | screen x, y, z, rhw | XYZRHW |
| `POSITION1`, `NORMAL1` | second position / normal | tweening |
| `BLENDWEIGHT0` | weights .x .y .z | 1-3 weights |
| `BLENDINDICES0` | matrix indices .x .y .z .w: UBYTE4 as unnormalised 0..255, or D3DCOLOR as 0..1 (key says which) | indexed blending |
| `NORMAL0` | normal xyz | key `normal` |
| `COLOR0`, `COLOR1` | diffuse, specular as RGBA floats (D3DCOLOR BGRA swizzled by fetch) | key `has_diffuse` / `has_specular` |
| `PSIZE0` | .x point size | key `point_per_vertex` |
| `TEXCOORDn` | coordinate set n; missing components are fetch defaults (0, 0, 0, 1) | routed passthru stages |

Vertex program outputs = pixel program inputs:

| Semantic | Written | Content |
| --- | --- | --- |
| `POSITION0` | always | clip-space position |
| `COLOR0` | always | diffuse, saturated (lit, or vertex diffuse, or (1,1,1,1)) |
| `COLOR1` | always | specular, saturated (lit specular, or vertex specular, or 0) |
| `BCOLOR0`, `BCOLOR1` (`IR_SEM_BCOLOR`) | OpenGL's `FFVS_GLL_TWOSIDE` | the back face's colours, lit with the reversed normal and the back material; no pixel input has this semantic: the backend's linkage hands them to a back-facing polygon's `COLOR0`/`COLOR1` (`backend/nv50/design.md` section 2) |
| `TEXCOORDi` | bit i of `tc_out_mask` | coordinates **for texture stage i** (after TEXCOORDINDEX routing, texgen and the texture matrix). Stage i's texture is sampler i. |
| `FOG0` (`.x`, scalar) | `fog != NONE` | vertex fog: the fog factor f (1 = no fog), saturated; FOGVERTEXMODE NONE / XYZRHW: the input specular alpha; table fog: the depth \|z\| or \|w\| for the pixel stage's table fog |
| `PSIZE0` (`.x`, scalar) | `point_size` | clamped point size in pixels |

The pixel program writes `COLOR0`. It reads `COLOR0`, `COLOR1` (for
`D3DTA_SPECULAR`, specular add, `FFPS_FOG_SPECALPHA`), `TEXCOORDi` for
every sampling stage and `FOG0` for fog other than `SPECALPHA`. A
programmable vertex shader in front of the FF pixel program provides the
same semantics (oD0, oD1, oTn, oFog); table fog behind it (key `fog_pos`)
reads the fragment position input `POSITION0` (window z, 1 / w; ir/design.md
section 2) instead of `FOG0`.

## 3. Constants

`ffconst.h` is normative (indices, conventions, formulas for the HAL);
summary:

| Vertex `c[]` | Content |
| --- | --- |
| 0-3 | projection matrix columns |
| 4, 5 | XYZRHW screen-to-clip scale and offset (incl. the half-pixel shift) |
| 6 | `D3DRS_AMBIENT` |
| 7-11 | material diffuse, ambient, specular, emissive, (power) |
| 12 | vertex fog (end, 1/(end-start), density) |
| 13 | table-fog depth select (zsel, wsel): affine projection (1, 0), else (0, 1) |
| 14, 15 | point (size, min, max), point scale (A, B, C, viewport height) |
| 16 | tween factor |
| 17-21 | OpenGL only (`FFVS_GLL_TWOSIDE`): the back material, diffuse, ambient, specular, emissive, (power) (`FFVS_C_BACK_*`), laid out as 7-11 |
| 24-31 | user clip planes 0-7 in view space (section 5, "User clip planes") |
| 32-87 | 8 lights x 7 (colours, view-space position, to-light direction, range/attenuation, spot) |
| 88-119 | texture matrices 0-7, columns |
| 120 + 8n | WORLDMATRIX(n) * VIEW columns (4) and the normal matrix columns (3), n < 256 |
| 128-159 | OpenGL only: the texture coordinate generation planes, component c of stage i at `FFVS_C_TEXGEN(i) + c`; these are WORLDMATRIX(1)-(4)'s slots, which only Direct3D's vertex blending reads, and OpenGL never blends |

Total `FFVS_CONST_COUNT` = 2168 vec4 (34.7 KB) when the full blend
palette is used; non-indexed programs read at most `c[151]`. With
indexed blending the vertex program sets `m->const_rel_range =
FFVS_CONST_COUNT`, so the backend reports `user_cb_vec4` = 2168 for the
relatively addressed palette (without it the backend would bind only
D3D's 256 vec4 and palette entries from index 17 on would read 0).

Backend c-spaces (`backend/nv50/design.md` section 1): this `c[]` layout
is user c-space 0 (no defs, no clamp; build it like any program's with
`sh_nv50_build_user_cb`), and the bump-env values go to aux c-space 1 in
the same layout the ps 1.x bump instructions use.

| Pixel `c[]` | Content |
| --- | --- |
| 0 | `D3DRS_TEXTUREFACTOR` |
| 1 | `D3DRS_FOGCOLOR` |
| 2 | table fog (end, 1/(end-start), density) |
| 3-10 | `D3DTSS_CONSTANT` per stage |
| 11 | table-fog depth select behind an application VS (A, B): d = \|(pos.z * A + B) / pos.w\| |
| 12, 13 | colour key range of stage 0's texture, low and high (key `ckey`; per channel the key's value minus / plus half a step of the format, (-1, 2) for a channel it lacks) |
| `be[2s]`, `be[2s+1]` | `IR_FILE_BUMPENV`: BUMPENVMAT00/01/10/11, (LSCALE, LOFFSET) of stage s |

## 4. Keys

All fields are `u8`; `ff_build_keys` memsets both keys, so hashing the
bytes is valid (`test_ffkeys.c` checks there are no padding holes).
Constant-only state never enters a key.

### Vertex key

| Field | From | Canonical rules |
| --- | --- | --- |
| `xyzrhw` | FVF `XYZRHW` / decl `POSITIONT` | everything except colours, fog, point size and passthru coordinates is zero |
| `blend_weights` | `D3DRS_VERTEXBLEND` 1-3 | 0 for DISABLE, 0WEIGHTS, TWEENING |
| `blend_indexed` | `D3DRS_INDEXEDVERTEXBLENDENABLE` + index type in the decl | only with 1-3 weights or 0WEIGHTS and indices in the decl |
| `tween`, `tween_normal` | `VERTEXBLEND == TWEENING`, `POSITION1` / `NORMAL1` in the decl | |
| `normal`, `normalize` | `NORMAL0` in the decl, `D3DRS_NORMALIZENORMALS` | only if lighting with lights, or a texgen needing normals |
| `lighting` | `D3DRS_LIGHTING` | |
| `nlights_dir/point/spot` | enabled lights by `D3DLIGHTTYPE` (PARALLELPOINT counts as directional) | lighting only; sorted, so light order does not matter |
| `specular`, `local_viewer` | `D3DRS_SPECULARENABLE`, `D3DRS_LOCALVIEWER` | lighting only; local viewer only with specular |
| `*_src` | `D3DRS_*MATERIALSOURCE` with `D3DRS_COLORVERTEX` | MATERIAL when COLORVERTEX is off or the colour is missing in the decl; specular source only with specular |
| `has_diffuse`, `has_specular` | `COLOR0` / `COLOR1` in the decl | only when the program reads them |
| `fog`, `fog_range` | `D3DRS_FOGENABLE`, `FOGTABLEMODE`, `FOGVERTEXMODE`, `RANGEFOGENABLE` | table mode wins (DEPTH); XYZRHW or vertex mode NONE -> SPECALPHA |
| `fog_eye` | OpenGL only: `ff_fog_distance` after `ff_build_keys` (gl/ffmap.c; `GL_FOG_DISTANCE_MODE_NV`, GL 1.4's `GL_FOG_COORDINATE_SOURCE`) | 0 (CLIP) for Direct3D; Z, RADIAL or COORD only with DEPTH and without XYZRHW |
| `point_size`, `point_per_vertex`, `point_scale` | point-list draw, `PSIZE` in decl, `D3DRS_POINTSCALEENABLE` | only for point lists; no scale for XYZRHW |
| `clip_planes` | `D3DRS_CLIPPLANEENABLE` | 0 for XYZRHW (section 8); each bit a clip-distance output (section 5) |
| `tc_out_mask` | FF PS: stages that sample; app PS: stages with texgen or a present coordinate set | |
| `tc_gen[i]`, `tc_src[i]`, `tc_dims[i]` | `D3DTSS_TEXCOORDINDEX` high / low word, components of that set in the decl | src/dims only for passthru; XYZRHW forces passthru |
| `tc_xform[i]`, `tc_proj[i]` | `D3DTSS_TEXTURETRANSFORMFLAGS` | count 2-4 only (COUNT1 and invalid counts = no transform, Windows behaviour); proj dropped for COUNT4 and XYZRHW |
| `gl_light` | OpenGL only: `ff_gl_vertex` after `ff_build_keys` (gl/ffmap.c): `FFVS_GLL_MODEL` (GL 1.1's viewer, spot and specular rules), `FFVS_GLL_SUMSPEC` (GL 1.1's single colour, and GL 1.2's `GL_SINGLE_COLOR`; without it, GL 1.2's `GL_SEPARATE_SPECULAR_COLOR`: the specular term in `COLOR1`/`BCOLOR1`), `FFVS_GLL_TWOSIDE` (`GL_LIGHT_MODEL_TWO_SIDE`: the back colours) | 0 for Direct3D; only with lighting (not XYZRHW, not behind an application vertex shader); `FFVS_GLL_TWOSIDE` only with `FFVS_GLL_MODEL` |
| `gl_back` | OpenGL only, with `FFVS_GLL_TWOSIDE`: `FFVS_GLB_*`, the back face's components that are the vertex colour (`GL_COLOR_MATERIAL` by its face) and whether it has a specular term (`FFVS_GLB_SPEC`) | 0 otherwise; a tracked component only where the declaration has the colour, `FFVS_GLB_SPECULAR` only with `FFVS_GLB_SPEC` |
| `gl_pos_w` | OpenGL only: the position input's w is taken, and the lights, the local viewer, the reflection vector and a scaled point's distance use the eye position divided by its w | 0 for Direct3D; not with XYZRHW |
| `gl_pad` | - | 0 |
| `tc_glgen[i][c]` | OpenGL only: `ff_gl_vertex` (`GL_TEXTURE_GEN_*`, `GL_TEXTURE_GEN_MODE`), per component s, t, r, q | 0 for Direct3D; only on written passthru stages of transformed vertices; SPHERE on s, t, REFLECTION and NORMAL on s, t, r; a mode reading the normal sets `normal`/`normalize` |

### Pixel key

| Field | From | Canonical rules |
| --- | --- | --- |
| `nstages` | first stage with `COLOROP == DISABLE` | later stages all zero (DX6 rule) |
| `st[i].cop/carg0-2` | `D3DTSS_COLOROP`, `COLORARG0-2` | unused args 0; op reading a missing texture -> SELECTARG1(CURRENT) (Wine `is_invalid_op`); bump ops keep no args |
| `st[i].aop/aarg0-2` | `D3DTSS_ALPHAOP`, `ALPHAARG0-2` | 0 = alpha unchanged (DISABLE, or BUMPENVMAP*/PREMODULATE); DOTPRODUCT3 colour op copies itself here; bump stages have none |
| `st[i].result_temp` | `D3DTSS_RESULTARG == TEMP` | |
| `st[i].tex` | texture bound to stage i (2D/cube/volume) | only if the stage samples (explicit TEXTURE arg, implicit BLENDTEXTUREALPHA(PM)/bump, or the previous stage is PREMODULATE) |
| `st[i].proj` | `D3DTTFF_PROJECTED` | only for 2D/volume |
| `st[i].bump` | previous stage BUMPENVMAP(LUMINANCE) | only if this stage samples |
| `st[i].shadow` | OpenGL only: `ff_tss.shadow` (gl/ffmap.c: `GL_COMPARE_R_TO_TEXTURE` on a depth texture, GL 1.4 3.8.14) | 0 for Direct3D; only on an OpenGL stage (`ff_tss.gl`) that samples a 2D texture (gl/'s 1D textures are 2D) and is not bumped; `spad` after it is 0 |
| `specular_add` | `D3DRS_SPECULARENABLE` | OpenGL: 0 with `FFVS_GLL_SUMSPEC` (`ff_gl_vertex`: the vertex program summed the specular term into `COLOR0`); 1 under GL 1.2's separate specular colour where a face has a term (gl/ffmap.c sets it also for a back face's term alone) |
| `fog`, `fog_pos` | `D3DRS_FOGENABLE`, `FOGTABLEMODE`, VS kind and outputs (`ff_fog_mode`) | table modes win (depth from `FOG0` with the FF VS; `fog_pos` = depth from the fragment position behind an application VS); else FACTOR (FF VS, VS writing oFog, or a VS writing neither oFog nor oD1: `FOG0` reads 0 = fully fogged, W: Wine d3d8 `fog_with_shader_test`) or SPECALPHA (VS writing oD1 but not oFog, Wine's rule) |
| `fog_abs` | OpenGL only: `ff_fog_distance` with `EYE_PLANE_ABSOLUTE` (GL's default) | 0 for Direct3D; only with a table mode from `FOG0` (not `fog_pos`) |
| `dither` | `D3DRS_DITHERENABLE` and the render target's format (`rt_dither`, draw time; `ff_dither_mode`) | 0 unless DITHERENABLE is on and the target is 16 bpp (the classes 565, 555 and 444; the HAL renders every 16-bpp target as B5G6R5, so only 565 reaches it); 32-bpp targets never dither (as NVIDIA's drivers of the time: their dither only applied below 8 bits a channel) |
| `dblend` | the draw's blend state (`rt_dblend`, draw time; `ff_dblend_mode`): the form of the dither for a blended draw, `FFPS_DBLEND_SRCALPHA` for SRCALPHA, INVSRCALPHA | 0 without `dither`. Whoever sets it sends the card the source factor ONE (`hal32/d3d/dblend.h`). OpenGL leaves it 0 |
| `flat` | `D3DRS_SHADEMODE` = FLAT (`shade_mode`; `ff_flat_mode`); gl/ sets it from glShadeModel | COLOR0 and COLOR1 become flat inputs (`IR_IOF_FLAT`: the provoking vertex's values). Not SHADE_MODEL FLAT alone: it holds c / w of that vertex, and the perspective read gives c w_pixel / w_vertex (docs/hw/3d.md, 2026-11-17). Behind an application pixel shader: `sh_parse_opts.ps_flat` |
| `ckey` | `D3DRS_COLORKEYENABLE` (DX5-7) and a source colour key on stage 0's texture (`tex_ckey`, draw time) | 1 only with both, stage 0 enabled and textured; then `st[0].tex` is set even if no argument reads the texture |

## 5. Formulas

Sources: the D3D9 SDK pages "Mathematics of Lighting", "Fog Formulas",
"Texture Coordinate Processing", "D3DTEXTUREOP" (as documented; the SDK
is not in the repo), Wine's FFP generator (`dlls/wined3d/glsl_shader.c`,
`utils.c`; read, not copied) and Windows results recorded in Wine's
`dlls/d3d9/tests/visual.c`. "W:" marks a choice decided by a recorded
Windows result.

**Transform.** `E = sum_i w_i * ((pos, 1) * WORLD(m_i) * VIEW)`, last
weight `1 - sum`; `clip = E * PROJ`; normal `n = sum_i w_i * (N * Nm_i)` with
`Nm_i` the transposed upper-left 3x3 of the **4x4** `inverse(WORLD(m_i)*VIEW)`
(the inverse transpose of the 3x3 for affine matrices; W: ddraw7.c
`test_lighting` non-affine world, Wine utils.c `compute_normal_matrix`),
normalised (zero stays zero) with NORMALIZENORMALS. Indexed blending
rounds each index to the nearest matrix (D3DCOLOR indices x 255 first),
then scales by the palette stride. Tweening:
`pos = lerp(POSITION0, POSITION1, t)`. Input w is ignored (W: `test_ffp_w`).
`E` is not divided by `E.w` anywhere (W: `test_fog`, vertex fog uses the
undivided view z). **OpenGL** with `gl_pos_w`: the position's w is taken
(`E` and the clip position follow it), and what GL 1.1 computes at a
point in eye coordinates, the lights' vectors, the local viewer and the
reflection vector of `SPHERE_MAP` and `REFLECTION_MAP` (2.13.1,
2.10.4), takes `E.xyz * (1 / E.w)` where `E.w` is not 0 (`eye_point()`;
0 is taken as it is); `EYE_LINEAR`, the clip planes and the fog
distance keep `E` undivided, as GL says.

**XYZRHW.** `w = rhw != 0 ? 1/rhw : 1`, `clip = ((x,y,z)*scale + offset) * w, w)`.

**Lighting** (per light, view space, `L` towards the light):
`att = d > Range ? 0 : 1/(a0 + a1 d + a2 d^2)` (point, spot; 1 for directional;
DX6 `D3DLIGHT_PARALLELPOINT` is a directional light with `L = normalize(view-space Position)`,
Wine glsl_shader.c);
spot `rho = L . (-spotdir)`: `1` if `rho > cos(Theta/2)`, `0` if
`rho <= cos(Phi/2)`, else `((rho - cos(Phi/2)) / (cos(Theta/2) - cos(Phi/2)))^Falloff`;
`ambient += La * att * spot`; with a normal: `diffuse += Ld * sat(N.L) * att * spot`,
`specular += Ls * (N.H)^Power * att * spot` if `N.L > 0` and `N.H > 0`,
`H = normalize(L + V)`, `V = normalize(-E)` (LOCALVIEWER) or `(0, 0, -1)`
(W: `test_specular_lighting`). Output
`COLOR0 = sat(Ca*(Ga + ambient) + Cd*diffuse + Ce)`, alpha `Cd.a`;
`COLOR1.rgb = sat(Cs.rgb * specular)`, `COLOR1.a = sat(Cs.a)` with
SPECULARENABLE (W: ddraw7.c `test_specular_lighting`), else the vertex
specular. Lights without a normal only add ambient (Wine). **OpenGL**
(GL 1.1 section 2.13.1; `ff_gl_vertex`, the key's `gl_light`; Mesa
`ffvertex_prog.c` `build_lighting` cross-read): the eye looks down -z, so
the infinite viewer is `(0, 0, 1)` (`FFVS_GLL_MODEL`); lights have no
range; a spot light (a position with w != 0 and a cutoff other than 180)
is `rho^exponent` where `rho > cos(cutoff)` and 0 elsewhere (c[+6] =
(cos(cutoff), 0, exponent, 0); the comparison strict as Mesa's, the
specification's `>=` differs on the cone's edge only); the diffuse term is
`max(N.L, 0)`, not clamped at 1 (a normal longer than 1 without
GL_NORMALIZE lights more; decision 5 below is Direct3D's); the specular
term is `max(N.H, 0)^shininess` where `N.L > 0` (0^0 = 1, as Mesa's LIT),
the power limited to `GL_POW_MAX` = 1e18 before the `N.L > 0` gate
multiplies it (an unnormalised normal with N.H >= 2 and a high shininess
would overflow to inf, and inf x 0 is no number in the interpreter;
the card gives +0 under `MUL_ZERO_WINS`, `backend/nv50/design.md`
section 2);
directional lights with a cutoff have a constant spot factor, which gl/
folds into their colours. GL 1.1 has one colour (`FFVS_GLL_SUMSPEC`):
`COLOR0 = sat(Ca*(Ga + ambient) + Cd*diffuse + Cs*specular + Ce)`,
`COLOR1 = 0`, and the pixel program adds nothing (`specular_add` 0).
GL 1.2's separate specular colour is the key without `FFVS_GLL_SUMSPEC`:
`Cs*specular` goes to `COLOR1` (its alpha 0) and the pixel program adds
it after the texture stages and before fog, as Direct3D's specular add
(1.2.1 3.9); no generator change (`test_ffkeys`' Direct3D digest stays
`1db68e48`).
Two-sided lighting (`FFVS_GLL_TWOSIDE`): the lighting sum a second
time with the normal reversed (the negated N.L and N.H) and the back
material (c[17-21], the colour material by its face from `gl_back`)
into `BCOLOR0`/`BCOLOR1`; the front colours are unchanged.

**Fog.** Vertex fog is evaluated per vertex (W: `test_fog_interpolation`)
on `d = |E.z|` or `|E.xyz|` (range): LINEAR `(end - d)/(end - start)`
(everything fogged when start == end), EXP `e^-(d*density)`, EXP2
`e^-(d*density)^2`, saturated. Table fog: the vertex program passes
`|z_clip|` (affine projection) or `|w_clip|` (W: `test_fog`; NVIDIA uses
the vertex output z, GeForce 8+ take abs), XYZRHW passes screen z or
`1/rhw` by the same projection rule (W: ddraw7 `test_table_fog_zw`; the
HAL learns the projection from SETTRANSFORM, or from WINFO's w range
where the runtime transforms: equal ends = affine); the pixel program
applies the same three formulas, LINEAR with start == end as a step at
end (W: ddraw7 `test_fog_special`; the HAL's scale is 1e30). Final
`rgb = f * rgb + (1 - f) * FOGCOLOR`, after specular add. The same stage
(`fog.c`) runs behind an application pixel shader (`sh_parse_opts.ps_fog`),
without specular add (W: Wine d3d8 `test_specular_shaders`: vs + ps with
SPECULARENABLE gives the ps result 0x7f00, not 0xff00; the FF pixel program
behind a vs does add it: 0x7f3f). With an application vertex shader:
oFog is the factor as is, whatever FOGVERTEXMODE says; no oFog and no oD1
is fully fogged; table mode wins and uses the fragment depth (W:
`fog_with_shader_test`, GeForce 7600GS data; the `10_epilogue.txt`
fixtures on the card, `make hw-test`, 2026-11-08, whose runner checks the
position input at w = 1 only). That depth comes from the
fragment position input: `d = |(pos.z * A + B) / pos.w|`, (A, B) = (1 /
(zmax - zmin), -zmin / (zmax - zmin)) for an affine projection matrix
(`z_clip = z_ndc * w`, the vertex output z) and (0, 1) otherwise (`w`);
D3D picks z or w by the projection matrix even with a vertex shader (Wine
`stateblock.c` `ortho_fog`). **OpenGL** (GL 1.1 section 3.10,
`GL_NV_fog_distance`; `ff_fog_distance`, the keys' `fog_eye` and
`fog_abs`): the same three formulas in the pixel program on GL's
eye-space fog distance instead of z or w, whatever the projection: the
vertex program passes the signed `E.z` (`EYE_PLANE`), the pixel program
takes `|FOG0|` per fragment for `EYE_PLANE_ABSOLUTE` (GL's default and
1.1's `|z_e|`): an absolute value per vertex would fog a primitive that
crosses the eye plane, such as a floor the eye stands on, by an
interpolation of `|z|` where the near plane cuts it (Mesa
`ffvertex_prog.c` `build_fog`, `st_nir_lower_fog`, issue 15407); with
`EYE_RADIAL_NV` it passes `|E.xyz|` per vertex, interpolated (the
extension allows it). GL 1.4's fog coordinate (3.10,
`GL_FOG_COORDINATE_SOURCE` `GL_FOG_COORDINATE`; `FF_FOGDIST_COORD`,
`fog_eye` COORD, `FF_KEY_VERSION` 14): the vertex program passes its
input FOG0's x (the vertex's fog coordinate, which gl/ binds to the
array or the current value) and the pixel program fogs by the
interpolated value as it is, no absolute value (`fog_abs` 0; 3.10: "c is
the interpolated value of the fog coordinate"; Mesa `build_fog`
`FDM_FROM_ARRAY`). Direct3D's table fog takes the absolute value per
vertex (above, W: `fog_special_test`), and keeps it.

**Texture coordinates.** Sources: passthru set (its declared components),
camera-space normal `n`, position `E.xyz`, reflection
`R = I - 2 (n.I) n` with `I = normalize(E.xyz)`, sphere map
`R.xy / (2 |R - (0,0,1)|) + 0.5` (W: `test_generated_texcoords`; generated
coordinates count as 3 components). With COUNT2-4 the source is padded
with 1 in the first missing component and 0 after it, multiplied by the
texture matrix, components `>= count` are 0, PROJECTED copies component
`count - 1` into w. Without a transform the source components are passed
and the rest is 0 **including w**; PROJECTED copies the last source
component into w (W: `test_texture_transform_flags`). **OpenGL** (GL 1.1
2.10.4, ARB_texture_cube_map 3.8.6; `ff_gl_vertex`, the key's
`tc_glgen`, per component): the passthru set with GL's `(0, 0, 0, 1)`
where it has no component, then each generated component replaced:
OBJECT_LINEAR `plane . (xo, yo, zo, 1)`, EYE_LINEAR `plane . E` (the
plane as gl/ keeps it, `p M^-1` at glTexGen; c[FFVS_C_TEXGEN(i) + c]),
SPHERE_MAP `R.xy / (2 |R + (0, 0, 1)|) + 0.5` (GL's eye looks down -z),
REFLECTION_MAP `R`, NORMAL_MAP `n`; a stage with any of them has four
components, and gl/ gives the texture matrix as COUNT4 (all four
multiplied) with PROJECTED where q may not be 1 (the pixel program
divides per fragment).

**User clip planes.** For each plane k of `D3DRS_CLIPPLANEENABLE` the
vertex program writes the scalar output `IR_SEM_CLIPDIST` k =
`dp4(E, c[24 + k])`, E the view-space position; the HAL uploads the
planes transformed to view space (gl/ uploads GL's eye-space planes,
which are the same space). Behind an application vertex shader the D3D
front end appends `CLIPDIST k = dp4(oPos, plane k)` for the bits of
`sh_parse_opts.vs_clip_mask`, the planes in clip space as set (Wine
`stateblock.c`: untransformed with a vs; `glsl_shader.c`:
`dot(gl_Position, clip_planes[k])`), uploaded to the vertex aux c-space.
Checked on the card by the `10_epilogue.txt` fixtures (`make hw-test`,
2026-11-08).

**Points.** `size = PSIZE or POINTSIZE`; scaled:
`Vh * size * sqrt(1/(A + B*d + C*d^2))`, `d = |E|`; clamped to
`[POINTSIZE_MIN, POINTSIZE_MAX]` (the larger of the size and the
minimum, then the smaller of that and the maximum: a maximum below the
minimum wins). **OpenGL** (GL 1.4 3.3's distance attenuation,
`gl/ffmap.c`): the same program with `Vh` 1 in the constant, `A, B, C`
GL's coefficients, the bounds `GL_POINT_SIZE_MIN` and `_MAX` clamped to
the point range, and with `gl_pos_w` `d` the length of the eye point
`E.xyz / E.w` (3.3: the eye-coordinate distance to the vertex). The
size reaches the rasterizer as the PSIZE output (the linkage's
`SEMANTIC_PTSZ`), which the card rounds for aliased points as it rounds
`POINT_SIZE` (`docs/hw/3d.md` "Point sprites"), so the program does not
round.

**Texture stages.** `current = diffuse`, `temp = 0`. Arguments:
`COMPLEMENT` = `1 - x`, `ALPHAREPLICATE` = `x.aaaa`; the alpha op uses
the arguments' alpha. Ops (results saturated): SELECTARG1/2 `a1`/`a2`,
MODULATE(2X/4X) `a1*a2` (x2, x4), ADD `a1+a2`, ADDSIGNED(2X)
`a1+a2-0.5` (x2), SUBTRACT `a1-a2`, ADDSMOOTH `a1+a2-a1*a2`,
BLEND{DIFFUSE,TEXTURE,FACTOR,CURRENT}ALPHA `a1*al + a2*(1-al)` (al of
the diffuse, this stage's texture, TFACTOR, current-before-the-stage),
BLENDTEXTUREALPHAPM `a1 + a2*(1-tex.a)`, MODULATEALPHA_ADDCOLOR
`a1 + a1.a*a2`, MODULATECOLOR_ADDALPHA `a1*a2 + a1.a`,
MODULATEINVALPHA_ADDCOLOR `(1-a1.a)*a2 + a1`, MODULATEINVCOLOR_ADDALPHA
`(1-a1)*a2 + a1.a`, DOTPRODUCT3 `4*dot3(a1-.5, a2-.5)` into rgba,
MULTIPLYADD `a1*a2 + a0`, LERP `a0*a1 + (1-a0)*a2`; all W: `texop_test`.
DOTPRODUCT3 replaces the stage's alpha operation (Wine's rule). **OpenGL**
(GL 1.3 3.8.12, `GL_COMBINE`'s dot3): `FF_TOP_GL_DOT3RGB` (29), taken only
from a stage marked `ff_tss.gl`, is DOTPRODUCT3's
`4*dot3(a1-.5, a2-.5)` into the colour only, the alpha operation as set
(`GL_DOT3_RGB`; as an alpha operation it is DOTPRODUCT3's); `GL_DOT3_RGBA`
is DOTPRODUCT3 itself, whose alpha on an OpenGL stage takes the stage's
`alphashift` (`GL_ALPHA_SCALE`: "The RGB and ALPHA results of the texture
function are then multiplied by the values of RGB_SCALE and ALPHA_SCALE,
respectively"; Mesa the same) and on a Direct3D stage the colour's shift,
0. The plan named the new operation `FF_TOP_GL_DOT3RGBA`; the one
Direct3D lacks is the colour-only one.
BUMPENVMAP(LUMINANCE) on stage s: current unchanged; stage s+1 samples at
`uv + (du*M00 + dv*M10, du*M01 + dv*M11)` (offset times w when
projected), luminance multiplies that sample by
`sat(tex_s.z * LSCALE + LOFFSET)` (W: `fixed_function_bumpmap_test`,
including the clamp). Projected 2D/volume lookups divide by w; cube
lookups never project. Specular add: `rgb = sat(rgb + specular.rgb)`.
**OpenGL's depth compare** (GL 1.4 3.8.14, the key's `shadow`): the
stage's lookup carries `IR_INSTF_TEX_SHADOW` with the coordinates
(s / q, t / q, sat(r / q)) where the stage projects (the program divides:
`rcp` and `mul`, no `IR_INSTF_TEX_PROJ`) and (s, t, sat(r)) where it does
not: R is r clamped to [0, 1], which the card does not do itself
(`docs/hw/3d.md` "Depth compare"). The compare function is the
sampler's and the depth mode the texture's swizzle, so the stage takes
the sample as any texture's; Direct3D's programs do not change.

**Dither** (`dither`, last, after fog; `dither.c`): the ideal ordered
dither writes q = floor(v n + (M + 0.5)/16), n = 2^bits - 1 (31 / 63 for
the green of 565 / 15), M the 4x4 Bayer matrix at (x mod 4, y mod 4) of
the window pixel (rows 0 8 2 10 | 12 4 14 6 | 3 11 1 9 | 15 7 13 5): a
value the target holds is unchanged and any other one averages to itself
within 1/32 step over 4x4 pixels. The G92's ROP makes an 8-bit value and
keeps its top bits, not exactly at the half-way points (docs/hw/3d.md;
`d3dtest legacy` in the reference VM, 2026-11-10), so the program writes the middle of q's 8-bit bucket,
`c = sat((s q + (s - 1)/2) / 255)`, s = 2^(8 - bits), which any such
rounding maps back to q with 1.5 or more eighths of a step of margin;
alpha untouched. The NV50 has no dither switch
(rnndb, Mesa), so this is the pixel program's job; it runs before
blending, not after it as a hardware dither would. Cost: 51 NV50 instructions more for the
default stage-0 program (16 -> 67), only in programs with the key set;
the programs of 32-bpp targets are byte for byte the ones without it
(3000 random keys compared).

**The dither of a blended draw** (`dblend`, `sh_parse_opts.ps_dblend`).
The card would multiply a dithered colour by the layer's alpha. What is
left of the dither then crosses no level, and a soft cloud steps by whole
levels. So for SRCALPHA, INVSRCALPHA the program multiplies by the alpha
itself, adds the dither to the product, and the card takes the source
factor ONE. With c and a saturated, D = (M + 0.5)/16:

    t     = min(1, 255 a / 8)
    k     = s D - 0.5 + 0.02 - 255 c (1 - s n / 255)
    c_out = sat(c a + t k / 255)

- t takes the dither away where the layer fades out: alpha 0 changes no
  pixel. Alpha 1 is the plain dither, except at 12 (5 bits) and 18
  (6 bits) of 4096 values on a rounding edge.
- The last term of k moves the card's steps (every s) to the levels
  (every 255/n). It takes the layer's own colour for the result, since
  the program does not know what it is drawn over. So a layer far from
  its background comes out too weak, by up to 0.9 of a level. It is an
  even offset and no step.
- The largest jump at an alpha step of 1/100 is 0.46 of a level on 5
  bits and 0.56 on 6, where the plain form gives 0.9 (`test_ff`). In the
  layers of `d3dtest dither` the GTS 250 gives 0.26 and 0.40.
- The numbers that are the card's stand in `dither.h`, with the rule they
  follow (`docs/hw/3d.md` "ROP: writing colour").
- Cost: 61 NV50 instructions for the default stage-0 program (16 -> 77).

**Sharpened alpha** (`a2c`, `a2c_ref`, last, after the dither; `a2c.c`;
the epilogue behind a ps 1.x shader `sh_parse_opts.ps_a2c`, `ps_a2c_ref`):
transparency antialiasing's sharpened alpha, its default (`core/msaa.h`
`nv50_taa_sharp_*`, `docs/history/plans/transparency-aa-plan.md` TA5b). The
caller sets `ff_d3d_state.a2c_width` and `a2c_ref` only for a draw its
decision takes with `NV50_TAA_SHARPEN`; the alpha becomes `sat((a - c) k
+ 128/255)` with `c = (4 P - 1) / 1020`, P the smallest 8-bit alpha the
alpha test passes, so that alpha to coverage (which the G92 dithers over
2 x 2 pixels, with no switch for it: `docs/hw/3d.md` "In OpenGL") covers
a texel's inside fully and only a narrow band at the edge partly. A
width of 1..254 is the constant k (one mad), 255 takes k = 1 /
max(|dx| + |dy|, 1/1024) from the alpha's derivatives (`DSX`, `DSY`: the
backend's `quadop`), 7 IR instructions. The colour is untouched; the
alpha written is the sharpened one. Without a width the key is the one
before (`test_ff` "a2c width 0"): no program changes.

**Colour keying** (`ckey`, before the cascade): stage 0's sample t
discards the pixel when `lo < t < hi` in all four channels (c[12], c[13]:
the key's low and high values decoded in the texture's format, minus /
plus half a step, so no texel value is on a bound; a channel the format
lacks always matches): `m = min over the channels of min(t - lo, hi - t)`,
`kil(-m)` (6 IR instructions; the default stage-0 program goes from 16
to 42 NV50 instructions with the key, and is unchanged without). D3D: "texels that match the key
are not drawn", independent of the alpha test and blending; the pixel is
discarded, so it writes no depth either (Windows, Wine ddraw4.c
`test_ck_rgba`: a keyed quad in front leaves the one behind visible),
and the alpha channel is part of the key for formats that have one
(the same test). Stage 0 only, read even when no argument names the
texture, as Wine (`wined3d_ffp_get_fs_settings`, `glsl_shader.c`); see
section 6 for the choice and for filtering.

## 6. Decisions where the references disagree

1. **Vertex fog interpolation**: SDK and Windows (Wine `test_fog_interpolation`)
   evaluate per vertex; Wine's GLSL interpolates the distance and evaluates
   per pixel. Per vertex.
2. **Vertex fog depth**: Wine divides the view position by w; Windows
   (`test_fog`, view `_44 = 2`, marked todo_wine) uses the undivided view z.
   Undivided. Lighting and texgen use the same undivided `E` (unverified
   for non-affine view matrices).
3. **Table fog with an affine projection**: AMD/refrast use pixel z/w
   (with depth bias), NVIDIA the vertex output z (`test_fog` accepts both).
   NVIDIA's (this is an NVIDIA card).
4. **Non-local viewer**: the view vector is `(0, 0, -1)` (towards the
   camera in D3D view space), as Wine and the Windows results; the SDK
   formula is often quoted with `(0, 0, 1)`, which would put the eye
   behind the camera.
5. **Diffuse `N.L`** is clamped to `[0, 1]` (Wine) where the SDK only
   drops negative values; equal for unit normals.
6. **Texture matrix padding / COUNT1**: shader-model padding is
   `(0, 0, 0, 1)`, Windows FF pads with `1` in the first missing component
   and treats COUNT1 as no transform (`test_texture_transform_flags`).
   Windows.
7. **Bump luminance clamp**: FF clamps the factor to [0, 1] (Windows,
   `fixed_function_bumpmap_test`); the ps 1.x `texbeml` path applies the
   same clamp because it drives the same bump-env unit, although Wine's
   GLSL `texbeml` does not clamp (ir/design.md sections 8 and 14).
8. **Stage result saturation**: every stage result is clamped to [0, 1]
   (fixed-point pipeline); Wine leaves SELECT/MODULATE/LERP/BLEND results
   unclamped, which only differs for signed (V8U8-style) textures read
   directly.
9. **PREMODULATE** (interpretation, unverified): Wine does not implement
   it; the SDK says "modulate this texture stage with the next texture
   stage". Implemented as `a1 * texture(s+1)`. **Do not advertise
   `D3DTEXOPCAPS_PREMODULATE`** until checked against Windows.
10. **Missing texture**: an op with an explicit `D3DTA_TEXTURE` argument
    on a stage without a texture behaves as SELECTARG1(CURRENT) (Wine
    `is_invalid_op`, derived from Windows behaviour). **Our extension, no
    Windows data:** the same rule for ops that read the texture implicitly
    (BLENDTEXTUREALPHA(PM), BUMPENVMAP(LUMINANCE)), so a bump stage without
    a texture stops perturbing the next stage.
11. **Specular alpha** with lighting is the material (source) specular
    alpha, `sat(Cs.a)`, independent of the lights: Windows writes 0x80 for
    material alpha 0.5 with light specular alpha 0 for every light type
    (Wine `dlls/ddraw/tests/ddraw7.c` `test_specular_lighting`,
    ProcessVertices; Wine's software pipeline, wined3d/device.c, agrees).
    Wine's GLSL generator multiplies by the lights' alpha instead.
12. **Normal matrix**: the transposed upper-left 3x3 of the 4x4 inverse of
    WORLD*VIEW, not the inverse transpose of the 3x3: they differ for
    non-affine matrices, and Windows follows the former (ddraw7.c
    `test_lighting`, "Lit quad with non-affine matrix" is black).
13. **Colour keying**: the DX7 docs say texels matching the texture's
    key are not drawn, without saying which stages or what filtering
    does. Here as in Wine: stage 0's texture only (a key set by habit on a
    lightmap of a later stage would otherwise punch holes), compared on
    the *filtered* sample. With point sampling that is the texel itself,
    exactly; with bilinear filtering a pixel is discarded only where the
    texels it blends all match (blends of key and non-key texels are
    drawn, so the key colour bleeds into a one-texel fringe, as in Wine).
    The alternative, converting keyed texels to alpha 0 at upload and
    discarding below alpha 0.5 (closer to what hardware of the time did
    with bilinear filtering: a black fringe and an edge at half way),
    needs a format conversion, two TIC entries and a new copy whenever
    the key changes, and loses the texture's own alpha; not done.
    `D3DRENDERSTATE_COLORKEYBLENDENABLE` (DX7: blend key texels as
    transparent black instead) is not generated; the HAL logs it.

## 7. Interpretations not covered by a reference result

* Indexed blending with `VERTEXBLEND = DISABLE` is treated as not indexed.
* D3DCOLOR blend indices: index i is component i after the fetch swizzle.
* Texgen and texture transforms are ignored for XYZRHW vertices (pass-through).
* A routed coordinate set missing from the declaration gives (0, 0, 0, 0).
* Table fog with XYZRHW and screen z interpolates z perspective-correctly
  (as Wine); exact would need z*w and w interpolated separately.
* Spot lights with Theta == Phi: the HAL writes 1e30 for the reciprocal.
* CAMERASPACEREFLECTIONVECTOR ignores LOCALVIEWER (Windows result is for
  the default LOCALVIEWER = TRUE only).

## 8. Gaps

What the generated programs do not reproduce, and the D3D features that
are handled elsewhere. `ff_state_unsupported` reports nothing today; its
flags `FF_UNSUP_TABLE_FOG_VS` and `FF_UNSUP_CLIP_PLANES` stay reserved
since table fog behind a vertex shader (`fog_pos`) and the clip planes
(section 5) are generated.

* **User clip planes on XYZRHW vertices**: none (the key's `clip_planes`
  is 0 there).
* **Point sprites**: coordinate replacement (`D3DRS_POINTSPRITEENABLE`)
  is left to the hardware's point-coordinate replacement on the TEXCOORD
  interpolants (hal32/design.md section 24); the pixel key does not
  see it.
* **D3DRS_WRAP0-7** (cylindrical texture wrapping) and its DX5 form
  WRAPU/V are not emulated: the G92 has no such interpolation (D3D10
  dropped it), so it would need per-triangle coordinate fixes on the CPU
  or in a geometry program; Wine does not do it either.
* **Dither before blending**: `D3DRS_DITHERENABLE` into a 16-bpp target
  is the key's `dither` (section 5), applied to the program's colour.
  For SRCALPHA, INVSRCALPHA it goes through the blend (`dblend`). With
  any other factors, with another BLENDOP and in OpenGL a blended draw's
  result is the blend of a dithered source with the undithered
  destination (hardware dithers the blend's result). Of many thin layers
  each is still rounded to 16 bits.
* **`D3DRENDERSTATE_COLORKEYBLENDENABLE`** is not generated (section 6,
  decision 13); the HAL logs it.
* **Pre-DX7 behaviour**: DX6-and-older lighting (different attenuation)
  is not these programs' job: those interfaces have no hardware T&L, so
  the runtime transforms and lights with its own (DX6) rules and sends
  TL vertices. DX5 `TEXTUREMAPBLEND` and the other DX5/DX6 texture
  render states reach the HAL and become stage-0 states there
  (`hal32/d3d/legacy.c`), so these generators only ever see stage
  states.
* **Texture format fix-ups** (L6V5U5 luminance in `.z`, V8U8, palettes,
  missing channels) are the texture descriptors' job (TIC swizzle), not
  these programs'.

## 9. Testing

`tests/test_ffkeys.c`: layout without padding, canonical keys for
equivalent states (disabled stages, unused arguments, light order,
lighting-off state, colour sources, fog modes, COUNT1, XYZRHW), the DP2
setters, rejected malformed keys, 2000 random states generating valid
programs with no hash collision, and 113 D3D constants compared with
MinGW's `d3d9types.h`; `ff_fog_distance` (OpenGL's keys change only
with table fog from the fixed-function vertex program); and the digest
of what 4200 Direct3D states compile to (NV50 code and metadata,
digest 1db68e48), recorded before the OpenGL-only key fields were added,
which keep it (also with `FF_KEY_VERSION` 11, GL 1.3's dot3, 12, GL
1.4's depth compare: every state there sets `ff_tss.shadow` on its
Direct3D stages, and every key keeps `shadow` and `spad` 0, 13, the
point distance of `gl_pos_w`, and 14, the fog coordinate's `fog_eye`);
`ff_fog_distance`'s fog coordinate (the program reads the FOG0 input's x
alone and passes it to FOG0, both signs, through the interpreter); the
depth compare's rules, refusals and
lookup (`test_shadow`); OpenGL's attenuated points (`test_gl_point`: the
keys of a point draw with the scale and `gl_pos_w`, the program's PSIZE
against 3.3's formula at eye points with w 1 and 2 through the
interpreter, the clamp's order, nothing for other primitives).

`tests/test_ff.c`: `ref_vs`/`ref_ps`, an independent plain-C model of
section 5 working on the raw D3D state, versus the generated programs in
the interpreter with constants filled per `ffconst.h`; every light type x
material source x specular/local viewer, blending/indexed (UBYTE4 and
D3DCOLOR)/tweening, every fog mode x RHW x projection, every texgen x
transform count x projection, points, 700 op x argument x modifier cases,
stage rules, OpenGL's fog (three modes by three fog distances and GL
1.4's fog coordinate at eye positions in front of, behind and beside the
eye under a GL frustum and an orthographic projection, and fragments
interpolated between a vertex behind the eye plane and one in front of
it, the fog coordinate through 0), OpenGL's depth compare
(432 cases: each depth mode with `GL_LEQUAL`, `GL_GEQUAL` and none,
nearest and linear, projected or not, on unit 0 and behind a colour
texture on unit 1), the 16-bpp dither (every pixel of 8x8 at both centre
conventions, and a 256-value gradient as the ROP rounds it, and a blended
draw's form with every colour at 64 alphas as the card blends and stores
it), the colour
key (every 5/6-bit value of R5G6B5 and every 8-bit value of a channel of
A8R8G8B8 against the key and its neighbours, with and without alpha in
the format, a key range, a key on a texture no argument reads), Quake 3 lightmap, DX7 BumpEarth, cube-map reflection, an
XYZRHW sprite, and 10000 random states. Recorded Windows results ported
as data from Wine's d3d9 `visual.c`: `test_specular_lighting` (15 cases,
exact to 0/255), `test_color_vertex` (13 FVF cases), `texop_test` (22
ops), `fixed_function_bumpmap_test` (8 + 3), `test_fog` (256 cases:
table x vertex mode x RHW x ortho), `test_generated_texcoords` (4),
`test_texture_transform_flags` (104 FFP cases). Ported by the
independent review from the same file: `test_lighting_matrices` (8
pixels), `test_texture_blending` (19), `texop_range_test`,
`dp3_alpha_test`, `alphareplicate_test`, `test_table_fog_zw` (incl.
rhw = 0), `test_negative_fixedfunction_fog` (abs of vertex and table fog
depth), `test_pointsize`, `test_texcoordindex` (12 pixels). From
`dlls/ddraw/tests/ddraw7.c`: `test_specular_lighting` specular alpha (9)
and `test_lighting` identity / rotation / non-affine / blended world (4).

`tests/test_ff_nv50.c` runs all of `test_ff.c` again with every program
compiled by the NV50 backend and executed on its ISA simulator
(`backend/nv50/sim`, its bit-exact FP and SFU models, tolerance 2^-14 per the
backend design.md section 5), constants uploaded through `sh_nv50_build_user_cb` /
`_aux_cb`, and every reference comparison additionally linked VP -> FP
through `sh_nv50_link` (VP_RESULT_MAP, FP_INTERPOLANT_CTRL). The
simulator's results replace the interpreter's, so the Windows-recorded
and reference checks judge the backend output. 1000 random states by
default; `FF_RANDOM=n` sets the count for both tests (test_ff: 10000).

`build/shader-gpu ff` runs the same suite on the card, every program
compiled, drawn and read back (`make hw-test`;
`shader/tests/gpu/README.md`): 8110 checks, 0 failures when it first
passed (2026-11-03), 72289 checks with the OpenGL combine cases
(2026-11-16), 82184 with OpenGL 1.4's depth compare cases (card B,
2026-11-26).

Provenance: D3D state numbers from MinGW-w64 `d3d9types.h`/`d3d8types.h`/
`d3dtypes.h`; the Windows results are measured values from Wine's
LGPL test suite, carried over as numbers with the test set-up re-written
here, not code.
