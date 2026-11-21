/* SPDX-License-Identifier: MIT */
/*
 * ffconst.h - constant layout of the fixed-function programs.
 *
 * The generated vertex and pixel programs read their state from IR
 * constant registers c[] (IR_FILE_CONST) at the indices below; the HAL
 * fills them from its D3D state shadow. Vertex and pixel programs have
 * separate constant files (the backend binds them as separate constant
 * buffers; see shader/backend/nv50/design.md for the GPU-side buffer
 * contract). Everything that is a constant here never enters a key.
 *
 * Conventions
 *   - One entry is one vec4 (16 bytes). Unused components: write 0.
 *   - Matrices: D3D matrices are row-vector (v' = v * M). Each matrix is
 *     stored as its COLUMNS: c[base + j] = (_1j, _2j, _3j, _4j), so the
 *     program computes v'.j = dp4(v, c[base + j]). (I.e. upload the
 *     transpose of the D3DMATRIX, row by row.)
 *   - Colours: D3DCOLORVALUE (r, g, b, a) floats; D3DCOLOR render states
 *     (AMBIENT, TEXTUREFACTOR, FOGCOLOR) converted to 0..1 floats.
 *   - "view space" = after WORLD and VIEW (D3D camera space); lights are
 *     given to D3D in world space and the HAL transforms them by VIEW.
 *
 * The meaning of each value and its D3D source is also tabled in design.md.
 */
#ifndef NV50_SH_FFCONST_H
#define NV50_SH_FFCONST_H

/* ------------------------------------------------- vertex program c[] */

/* PROJECTION matrix columns (D3DTS_PROJECTION). */
#define FFVS_C_PROJ             0   /* 0..3 */

/*
 * XYZRHW (pre-transformed) vertices: screen -> clip space.
 *   ndc  = (x, y, z) * SCREEN_SCALE.xyz + SCREEN_OFFSET.xyz
 *   w    = rhw != 0 ? 1 / rhw : 1
 *   clip = (ndc * w, w)
 * With viewport (X, Y, W, H) and the hardware viewport mapping ndc x,y in
 * [-1, 1] to the viewport and ndc z 1:1 to depth:
 *   scale  = ( 2/W, -2/H, 1, 0)
 *   offset = (-1 - 2*X/W + px, 1 + 2*Y/H + py, 0, 0)
 * where (px, py) is the D3D pixel-centre correction: the centre of pixel
 * (i, j) is at (i, j) in D3D9 screen space and at (i + .5, j + .5) in
 * the hardware's window space (top-left origin assumed), so a D3D screen
 * position x must land at window x + 0.5. If the 3D class has no
 * pixel-centre setting the HAL folds that half pixel into the offset:
 * px = +1/W, py = -1/H (ndc y points up); otherwise px = py = 0.
 * Untransformed vertices need the same shift in the viewport transform.
 * docs/design.md "Token mapping", VIEWPORTINFO; implementation direction 12.
 */
#define FFVS_C_SCREEN_SCALE     4
#define FFVS_C_SCREEN_OFFSET    5

#define FFVS_C_AMBIENT          6   /* D3DRS_AMBIENT (rgba) */
#define FFVS_C_MAT_DIFFUSE      7   /* D3DMATERIAL.Diffuse */
#define FFVS_C_MAT_AMBIENT      8   /* D3DMATERIAL.Ambient */
#define FFVS_C_MAT_SPECULAR     9   /* D3DMATERIAL.Specular */
#define FFVS_C_MAT_EMISSIVE    10   /* D3DMATERIAL.Emissive */
#define FFVS_C_MAT_POWER       11   /* (D3DMATERIAL.Power, 0, 0, 0) */

/*
 * Vertex fog: (end, scale, density, 0) with scale = 1 / (end - start).
 * When start == end, write end = 0, scale = 0 (D3D fogs everything with
 * vertex fog then; Wine stateblock.c, measured on Windows).
 *   LINEAR f = (end - d) * scale     EXP f = 2^(-density*d*log2 e)
 *   EXP2   f = 2^(-(density*d)^2 * log2 e)
 */
#define FFVS_C_FOG             12
/*
 * Table-fog depth select: (zsel, wsel, 0, 0). FOG0 = |zsel*z + wsel*w|,
 * z and w of the clip-space position (XYZRHW: screen z and 1/rhw).
 * Projection affine (_14 = _24 = _34 = 0, _44 = 1): (1, 0) else (0, 1).
 */
#define FFVS_C_FOGSEL          13

/* Points: (POINTSIZE, POINTSIZE_MIN, POINTSIZE_MAX, 0) */
#define FFVS_C_POINT           14
/* Point scale: (POINTSCALE_A, _B, _C, viewport height in pixels) */
#define FFVS_C_POINTSCALE      15
/* Tweening: (D3DRS_TWEENFACTOR, 0, 0, 0) */
#define FFVS_C_TWEEN           16

/*
 * OpenGL's back material (ffvs_key.gl_light FFVS_GLL_TWOSIDE; gl/ffmap.c):
 * as the front one at FFVS_C_MAT_*.
 */
#define FFVS_C_BACK_DIFFUSE    17
#define FFVS_C_BACK_AMBIENT    18
#define FFVS_C_BACK_SPECULAR   19
#define FFVS_C_BACK_EMISSIVE   20
#define FFVS_C_BACK_POWER      21   /* (GL_SHININESS, 0, 0, 0) */

/* 22..23 reserved. User clip planes (design.md section 5, "User clip
 * planes"): plane k in view space at FFVS_C_CLIPPLANE + k. */
#define FFVS_C_CLIPPLANE       24   /* 24..31 */

/*
 * Lights, compacted and sorted by the key builder: slot k < nlights,
 * directional slots first, then point, then spot (ff_build_keys()
 * light_order tells the HAL which D3DLIGHT goes to which slot).
 *   +0 Diffuse   +1 Specular   +2 Ambient          (D3DLIGHT9 colours)
 *   +3 (position in view space, 1)                 point, spot
 *   +4 (-normalize(direction in view space), 0)    directional, spot:
 *      the unit vector pointing TOWARDS the light;
 *      D3DLIGHT_PARALLELPOINT (DX6, counted as directional): (normalize(
 *      (Position, 1) * VIEW).xyz, 0), no attenuation (Wine glsl_shader.c)
 *   +5 (Range, Attenuation0, Attenuation1, Attenuation2)   point, spot
 *   +6 (cos(Phi/2), 1/(cos(Theta/2) - cos(Phi/2)), Falloff, 0)   spot;
 *      when Theta == Phi write a large value (1e30) for the reciprocal
 * OpenGL's lights (ffvs_key.gl_light FFVS_GLL_MODEL; gl/ffmap.c): a light
 * with w = 0 is directional (+4 = normalize(position in eye coordinates)),
 * one with w != 0 a point light (+3 = position / w) or, with a spot cutoff
 * other than 180, a spot light (+4 = -normalize(spot direction));
 *   +5 (unused: no range, k0, k1, k2)        GL_*_ATTENUATION
 *   +6 (cos(cutoff), 0, exponent, 0)         GL_SPOT_CUTOFF, GL_SPOT_EXPONENT
 */
#define FFVS_C_LIGHT0          32
#define FFVS_LIGHT_STRIDE       7
#define FFVS_C_LIGHT(k)        (FFVS_C_LIGHT0 + FFVS_LIGHT_STRIDE * (k))  /* 32..87 */

/* Texture matrices D3DTS_TEXTURE0..7, columns. */
#define FFVS_C_TEXMAT0         88
#define FFVS_C_TEXMAT(i)       (FFVS_C_TEXMAT0 + 4 * (i))                 /* 88..119 */

/*
 * World-view matrices. Matrix n = WORLDMATRIX(n) * VIEW:
 *   +0..3  columns of WORLD(n) * VIEW
 *   +4..6  columns of the normal matrix N (row-vector convention:
 *          n' = n * N): N = transpose of the upper-left 3x3 of the 4x4
 *          inverse(WORLD(n) * VIEW), i.e. column c of N = (inv_c1, inv_c2,
 *          inv_c3) = row c of that inverse. For affine matrices this is the
 *          inverse transpose of the upper 3x3; for non-affine ones it is
 *          not, and Windows uses the 4x4 inverse (Wine ddraw7.c
 *          test_lighting "Lit quad with non-affine matrix" is black; Wine
 *          utils.c compute_normal_matrix). Singular matrices: Wine keeps
 *          WORLD*VIEW itself (ddraw behaviour, inconsistent on newer
 *          runtimes); the HAL should do the same.
 *   +7     unused
 * Non-indexed blending uses n = 0 .. weights; indexed blending uses the
 * BLENDINDICES value (0..255) through a0 (stride FFVS_WV_STRIDE).
 */
#define FFVS_C_WV0            120
#define FFVS_WV_STRIDE          8
#define FFVS_C_WV(n)           (FFVS_C_WV0 + FFVS_WV_STRIDE * (n))

/*
 * OpenGL's texture coordinate generation (ffvs_key.tc_glgen; GL 1.1
 * 2.10.4): the plane of component c (s, t, r, q) of stage i at
 * FFVS_C_TEXGEN(i) + c, OBJECT_LINEAR's as given, EYE_LINEAR's as kept
 * (p M^-1, M the modelview at glTexGen). OpenGL only: these are WV(1) ..
 * WV(4)'s slots, which only Direct3D's vertex blending reads, and OpenGL
 * never blends.
 */
#define FFVS_C_TEXGEN0        128
#define FFVS_C_TEXGEN(i)       (FFVS_C_TEXGEN0 + 4 * (i))                 /* 128..159 */
#define FFVS_MAX_PALETTE      256
#define FFVS_CONST_COUNT       (FFVS_C_WV0 + FFVS_WV_STRIDE * FFVS_MAX_PALETTE)   /* 2168 */

/* -------------------------------------------------- pixel program c[] */

#define FFPS_C_TFACTOR          0   /* D3DRS_TEXTUREFACTOR (rgba) */
#define FFPS_C_FOGCOLOR         1   /* D3DRS_FOGCOLOR (rgb, 0) */
/*
 * Table fog: (end, scale, density, 0), scale = 1 / (end - start). With
 * start == end the HAL may write scale = +inf: depths below start are
 * then unfogged and above fogged (Wine stateblock.c; drivers disagree
 * at d == start).
 */
#define FFPS_C_FOG              2
#define FFPS_C_TSSCONST0        3   /* D3DTSS_CONSTANT of stage i at 3 + i */
#define FFPS_C_TSSCONST(i)     (FFPS_C_TSSCONST0 + (i))                   /* 3..10 */
/*
 * Table-fog depth behind an application vertex shader (key fog_pos): the
 * pixel program reads the fragment position (window z, 1 / w) and takes
 * d = |(pos.z * A + B) / pos.w|, (A, B, 0, 0) here. For an affine
 * projection (the vertex output z is the depth, FFVS_C_FOGSEL) A = 1 /
 * (zmax - zmin), B = -zmin / (zmax - zmin) of the viewport's depth range
 * (d = z_clip = z_ndc * w); else A = 0, B = 1 (d = w). Same values as
 * ir.h IR_AUX_FOGSEL for the fog epilogue behind a pixel shader.
 */
#define FFPS_C_FOGSEL          11
/*
 * Colour keying (key ckey): stage 0's sample t is discarded when lo < t
 * < hi in all four channels: lo / hi are the key's low / high value in
 * the texture's own format decoded as the sampler decodes it (channel /
 * (2^bits - 1)), minus / plus half a step of that channel; a channel the
 * format does not have (alpha of X8R8G8B8, R5G6B5) gets (-1, 2), which
 * every sample is in (Wine utils.c wined3d_format_get_float_color_key
 * does the same, infinite slop for a missing channel).
 */
#define FFPS_C_CKEY_LO         12
#define FFPS_C_CKEY_HI         13
#define FFPS_CONST_COUNT       14

/*
 * Bump mapping does not use c[]: the pixel program reads IR_FILE_BUMPENV
 * (be[2s] = BUMPENVMAT00, 01, 10, 11 and be[2s+1] = (LSCALE, LOFFSET))
 * of the stage s whose COLOROP is BUMPENVMAP(LUMINANCE), as the ps 1.x
 * texbem path does (ir/design.md section 3).
 */

#endif /* NV50_SH_FFCONST_H */
