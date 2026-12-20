/* SPDX-License-Identifier: MIT */
/*
 * keys.h - fixed-function shader keys (shader/frontend/design.md)
 * and the D3D state block the HAL's DP2 shadow fills to produce them.
 *
 * Keys are hashed and compared byte for byte by the program cache, so:
 *   - every field is a u8 (or an array / struct of u8): alignment 1, no
 *     padding anywhere (tests/test_ffkeys.c checks the sizes add up);
 *   - ff_build_keys() memsets the key before filling it;
 *   - keys are canonical: state that does not change the generated code is
 *     zeroed (unused arguments, disabled stages, material sources with
 *     lighting off, ...), and state that only changes constants never
 *     enters a key (matrices, colours, fog start/end/density, light
 *     positions, bump matrices, point size values, ...; see ffconst.h).
 *
 * Alpha test, blending, depth, stencil, culling, fill mode, shade mode and
 * sampler state stay in hardware and are not part of any key.
 *
 * State numbers: D3DRS_*, D3DTSS_*, D3DTOP_*, D3DTA_*, D3DMCS_*, D3DFOG_*,
 * D3DVBF_*, D3DTTFF_*, D3DTSS_TCI_* and D3DLIGHT_* as defined in MinGW-w64
 * d3d9types.h (checked identical in d3d8types.h and, for the DX7 subset,
 * d3dtypes.h D3DRENDERSTATE_* / D3DTSS_*). The FF_D3D* copies below exist
 * so the portable compiler does not include Windows headers; the test
 * tests/test_ffkeys.c compares them against MinGW's headers when they
 * are installed.
 *
 * The meaning of every field, which D3D state it derives from and the
 * canonicalisation rules are in design.md ("Keys").
 */
#ifndef NV50_SH_KEYS_H
#define NV50_SH_KEYS_H

#include "nv50core/types.h"

#define FF_MAX_STAGES 8
#define FF_MAX_LIGHTS 8
#define FF_KEY_VERSION 16          /* bump on any change of key layout or meaning (3: ffps_key.dither,
                                    * 4: ffps_key.ckey, 5: ffvs_key.fog_eye and ffps_key.fog_abs,
                                    * 6: ffps_stage.cshift, ashift, carg3 and aarg3, the operations
                                    * FF_TOP_GL_* and the selectors FF_TA_GL_*; 6 and 7 on the
                                    * other side of a merge: ffvs_key.gl_light and tc_glgen;
                                    * 8: both together; 9: ffps_key.flat; 10: FFVS_GLL_TWOSIDE,
                                    * ffvs_key.gl_back and gl_pos_w; 11: FF_TOP_GL_DOT3RGB, and an
                                    * OpenGL stage's DOTPRODUCT3 takes the alpha's shift; 12:
                                    * ffps_stage.shadow, GL 1.4's depth compare; 13: gl_pos_w's point
                                    * scale takes the eye point's distance, GL 1.4's attenuation; 14:
                                    * FFVS_FOGEYE_COORD, GL 1.4's fog coordinate; 15: ffps_key.a2c and
                                    * a2c_ref, transparency antialiasing's sharpened alpha; 16:
                                    * ffps_key.depth16, the depth of a 16-bit Z buffer) */

/* ---------------------------------------------------- D3D state numbers */

/* D3DRENDERSTATETYPE (d3d9types.h) */
#define FF_D3DRS_SHADEMODE                 9
#define FF_D3DSHADE_FLAT      1            /* D3DSHADEMODE */
#define FF_D3DSHADE_GOURAUD   2
#define FF_D3DRS_DITHERENABLE             26
#define FF_D3DRS_FOGENABLE                28
#define FF_D3DRS_SPECULARENABLE           29
#define FF_D3DRS_FOGCOLOR                 34
#define FF_D3DRS_FOGTABLEMODE             35
#define FF_D3DRS_FOGSTART                 36
#define FF_D3DRS_FOGEND                   37
#define FF_D3DRS_FOGDENSITY               38
#define FF_D3DRS_COLORKEYENABLE           41   /* d3dtypes.h D3DRENDERSTATE_COLORKEYENABLE (DX5-7; gone in DX8) */
#define FF_D3DRS_RANGEFOGENABLE           48
#define FF_D3DRS_TEXTUREFACTOR            60
#define FF_D3DRS_LIGHTING                137
#define FF_D3DRS_AMBIENT                 139
#define FF_D3DRS_FOGVERTEXMODE           140
#define FF_D3DRS_COLORVERTEX             141
#define FF_D3DRS_LOCALVIEWER             142
#define FF_D3DRS_NORMALIZENORMALS        143
#define FF_D3DRS_DIFFUSEMATERIALSOURCE   145
#define FF_D3DRS_SPECULARMATERIALSOURCE  146
#define FF_D3DRS_AMBIENTMATERIALSOURCE   147
#define FF_D3DRS_EMISSIVEMATERIALSOURCE  148
#define FF_D3DRS_VERTEXBLEND             151
#define FF_D3DRS_CLIPPLANEENABLE         152
#define FF_D3DRS_POINTSIZE               154
#define FF_D3DRS_POINTSIZE_MIN           155
#define FF_D3DRS_POINTSPRITEENABLE       156
#define FF_D3DRS_POINTSCALEENABLE        157
#define FF_D3DRS_POINTSCALE_A            158
#define FF_D3DRS_POINTSCALE_B            159
#define FF_D3DRS_POINTSCALE_C            160
#define FF_D3DRS_POINTSIZE_MAX           166
#define FF_D3DRS_INDEXEDVERTEXBLENDENABLE 167
#define FF_D3DRS_TWEENFACTOR             170

/* D3DTEXTURESTAGESTATETYPE (d3d9types.h; d3d8types.h has the same numbers) */
#define FF_D3DTSS_COLOROP                  1
#define FF_D3DTSS_COLORARG1                2
#define FF_D3DTSS_COLORARG2                3
#define FF_D3DTSS_ALPHAOP                  4
#define FF_D3DTSS_ALPHAARG1                5
#define FF_D3DTSS_ALPHAARG2                6
#define FF_D3DTSS_BUMPENVMAT00             7
#define FF_D3DTSS_BUMPENVMAT01             8
#define FF_D3DTSS_BUMPENVMAT10             9
#define FF_D3DTSS_BUMPENVMAT11            10
#define FF_D3DTSS_TEXCOORDINDEX           11
#define FF_D3DTSS_BUMPENVLSCALE           22
#define FF_D3DTSS_BUMPENVLOFFSET          23
#define FF_D3DTSS_TEXTURETRANSFORMFLAGS   24
#define FF_D3DTSS_COLORARG0               26
#define FF_D3DTSS_ALPHAARG0               27
#define FF_D3DTSS_RESULTARG               28
#define FF_D3DTSS_CONSTANT                32

/* D3DTEXTUREOP */
#define FF_D3DTOP_DISABLE                  1
#define FF_D3DTOP_SELECTARG1               2
#define FF_D3DTOP_SELECTARG2               3
#define FF_D3DTOP_MODULATE                 4
#define FF_D3DTOP_MODULATE2X               5
#define FF_D3DTOP_MODULATE4X               6
#define FF_D3DTOP_ADD                      7
#define FF_D3DTOP_ADDSIGNED                8
#define FF_D3DTOP_ADDSIGNED2X              9
#define FF_D3DTOP_SUBTRACT                10
#define FF_D3DTOP_ADDSMOOTH               11
#define FF_D3DTOP_BLENDDIFFUSEALPHA       12
#define FF_D3DTOP_BLENDTEXTUREALPHA       13
#define FF_D3DTOP_BLENDFACTORALPHA        14
#define FF_D3DTOP_BLENDTEXTUREALPHAPM     15
#define FF_D3DTOP_BLENDCURRENTALPHA       16
#define FF_D3DTOP_PREMODULATE             17
#define FF_D3DTOP_MODULATEALPHA_ADDCOLOR  18
#define FF_D3DTOP_MODULATECOLOR_ADDALPHA  19
#define FF_D3DTOP_MODULATEINVALPHA_ADDCOLOR 20
#define FF_D3DTOP_MODULATEINVCOLOR_ADDALPHA 21
#define FF_D3DTOP_BUMPENVMAP              22
#define FF_D3DTOP_BUMPENVMAPLUMINANCE     23
#define FF_D3DTOP_DOTPRODUCT3             24
#define FF_D3DTOP_MULTIPLYADD             25
#define FF_D3DTOP_LERP                    26
/* not Direct3D's: OpenGL's GL_NV_texture_env_combine4 (gl/ffmap.c), taken
 * only from a stage that says it is OpenGL's (ff_tss.gl) */
#define FF_TOP_GL_ADD4                    27     /* arg0 * arg1 + arg2 * arg3 */
#define FF_TOP_GL_ADD4SIGNED              28     /* arg0 * arg1 + arg2 * arg3 - 0.5 */
/* GL 1.3's GL_DOT3_RGB (3.8.12, GL_ARB_texture_env_dot3): DOTPRODUCT3's
 * 4 (arg1 - 0.5) . (arg2 - 0.5) into the colour only, the alpha operation
 * as set. GL_DOT3_RGBA is DOTPRODUCT3 itself (the dot product into all
 * four, the alpha operation replaced), on an OpenGL stage with the alpha
 * scaled by ff_tss.alphashift (1.3 3.8.12: "The RGB and ALPHA results of
 * the texture function are then multiplied by the values of RGB_SCALE and
 * ALPHA_SCALE, respectively"). As an alpha operation it is DOTPRODUCT3's */
#define FF_TOP_GL_DOT3RGB                 29
#define FF_TOP_LAST                       29

/* D3DTA_* argument selectors and modifiers */
#define FF_D3DTA_SELECTMASK             0x0f
#define FF_D3DTA_DIFFUSE                0x00
#define FF_D3DTA_CURRENT                0x01
#define FF_D3DTA_TEXTURE                0x02
#define FF_D3DTA_TFACTOR                0x03
#define FF_D3DTA_SPECULAR               0x04
#define FF_D3DTA_TEMP                   0x05
#define FF_D3DTA_CONSTANT               0x06
#define FF_TA_GL_ZERO                   0x07    /* not Direct3D's (ff_tss.gl): 0; with COMPLEMENT 1 (combine4's GL_ZERO) */
#define FF_TA_GL_TEX0                   0x08    /* not Direct3D's (ff_tss.gl): 0x08 + n is stage n's texture
                                                 * (combine4's GL_TEXTUREn_ARB), n = 0..7; (0, 0, 0, 1) where
                                                 * that stage has none or lies behind the cascade's end */
#define FF_D3DTA_COMPLEMENT             0x10
#define FF_D3DTA_ALPHAREPLICATE         0x20

/* D3DMATERIALCOLORSOURCE */
#define FF_D3DMCS_MATERIAL                 0
#define FF_D3DMCS_COLOR1                   1
#define FF_D3DMCS_COLOR2                   2

/* D3DFOGMODE */
#define FF_D3DFOG_NONE                     0
#define FF_D3DFOG_EXP                      1
#define FF_D3DFOG_EXP2                     2
#define FF_D3DFOG_LINEAR                   3

/* D3DVERTEXBLENDFLAGS */
#define FF_D3DVBF_DISABLE                  0
#define FF_D3DVBF_1WEIGHTS                 1
#define FF_D3DVBF_2WEIGHTS                 2
#define FF_D3DVBF_3WEIGHTS                 3
#define FF_D3DVBF_TWEENING               255
#define FF_D3DVBF_0WEIGHTS               256

/* D3DTEXTURETRANSFORMFLAGS */
#define FF_D3DTTFF_DISABLE                 0
#define FF_D3DTTFF_COUNT1                  1
#define FF_D3DTTFF_COUNT2                  2
#define FF_D3DTTFF_COUNT3                  3
#define FF_D3DTTFF_COUNT4                  4
#define FF_D3DTTFF_PROJECTED           0x100

/* D3DTSS_TCI_* (high word of D3DTSS_TEXCOORDINDEX) */
#define FF_D3DTSS_TCI_PASSTHRU                    0x00000
#define FF_D3DTSS_TCI_CAMERASPACENORMAL           0x10000
#define FF_D3DTSS_TCI_CAMERASPACEPOSITION         0x20000
#define FF_D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR 0x30000
#define FF_D3DTSS_TCI_SPHEREMAP                   0x40000

/* D3DLIGHTTYPE */
#define FF_D3DLIGHT_POINT                  1
#define FF_D3DLIGHT_SPOT                   2
#define FF_D3DLIGHT_DIRECTIONAL            3
#define FF_D3DLIGHT_PARALLELPOINT          4   /* d3dtypes.h (DX6/DX7 only) */

/* ------------------------------------------------------------- keys */

/* ffvs_key.fog: what the vertex program writes to FOG0.x */
enum ffvs_fog {
    FFVS_FOG_NONE = 0,         /* no FOG0 output */
    FFVS_FOG_SPECALPHA,        /* FOG0 = input specular alpha (FOGVERTEXMODE NONE, or XYZRHW) */
    FFVS_FOG_LINEAR,           /* FOG0 = vertex fog factor, D3DFOG_LINEAR */
    FFVS_FOG_EXP,              /* FOG0 = vertex fog factor, D3DFOG_EXP */
    FFVS_FOG_EXP2,             /* FOG0 = vertex fog factor, D3DFOG_EXP2 */
    FFVS_FOG_DEPTH             /* table fog: FOG0 = |depth| (z or w, selected by a constant), or OpenGL's
                                * eye distance (fog_eye) */
};

/* ffvs_key.fog_eye: with FFVS_FOG_DEPTH, where FOG0's depth comes from.
 * Direct3D: CLIP. OpenGL (ff_fog_distance): its eye-space fog distance
 * (GL 1.1 section 3.10, GL_NV_fog_distance) */
enum ffvs_fogeye {
    FFVS_FOGEYE_CLIP = 0,      /* |zsel * z + wsel * w| of the clip position (Direct3D's table fog) */
    FFVS_FOGEYE_Z,             /* the eye-space z as it is, signed: EYE_PLANE, and EYE_PLANE_ABSOLUTE with
                                * the pixel program's absolute value (ffps_key.fog_abs) */
    FFVS_FOGEYE_RADIAL,        /* |eye xyz|, per vertex and interpolated (EYE_RADIAL_NV) */
    FFVS_FOGEYE_COORD          /* the vertex's fog coordinate as it is, the input FOG0.x (GL 1.4 3.10:
                                * GL_FOG_COORDINATE_SOURCE GL_FOG_COORDINATE; no absolute value) */
};

/* ffvs_key.tc_gen[i]: D3DTSS_TCI_* >> 16 */
enum ffvs_texgen {
    FFVS_TCG_PASSTHRU = 0,
    FFVS_TCG_NORMAL,           /* CAMERASPACENORMAL */
    FFVS_TCG_POSITION,         /* CAMERASPACEPOSITION */
    FFVS_TCG_REFLECTION,       /* CAMERASPACEREFLECTIONVECTOR */
    FFVS_TCG_SPHEREMAP         /* SPHEREMAP */
};

/* ffvs_key.gl_light: OpenGL's lighting (GL 1.1 section 2.13.1) where it is
 * not Direct3D's, set by ff_gl_vertex; 0 for Direct3D */
#define FFVS_GLL_MODEL   0x01u     /* the eye looks down -z: the infinite viewer is (0, 0, 1); a spot light is
                                    * rho^exponent inside its cutoff (rho = L.(-spotdir) > cos(cutoff)), 0
                                    * outside; no range; the diffuse term max(N.L, 0) (not clamped at 1),
                                    * the specular term max(N.H, 0)^shininess when N.L > 0 */
#define FFVS_GLL_SUMSPEC 0x02u     /* GL 1.1's one colour: the specular term is added into COLOR0 before the
                                    * clamp, COLOR1 is 0 (ff_gl_vertex clears ffps_key.specular_add) */
#define FFVS_GLL_TWOSIDE 0x04u     /* GL_LIGHT_MODEL_TWO_SIDE (2.13.1), with FFVS_GLL_MODEL only: the lighting
                                    * sum a second time with the reversed normal and the back material
                                    * (c[FFVS_C_BACK_*], ffvs_key.gl_back) into the back colours, the
                                    * outputs IR_SEM_BCOLOR 0 (and 1: as COLOR1). The hardware takes them
                                    * for a back-facing polygon where the linkage says two-sided
                                    * (shader.h sh_nv50_linkage.two_side) */
#define FFVS_GLL_ALL     0x07u

/* ffvs_key.gl_back, with FFVS_GLL_TWOSIDE (else 0): the back face's
 * material. The components that are the vertex colour COLOR0 instead of
 * the back material's constant (GL_COLOR_MATERIAL by its face, 2.13.3),
 * where the declaration has the colour; and whether the back face has a
 * specular term at all (the front face's: ffvs_key.specular) */
#define FFVS_GLB_AMBIENT  0x01u
#define FFVS_GLB_DIFFUSE  0x02u
#define FFVS_GLB_SPECULAR 0x04u    /* only with FFVS_GLB_SPEC */
#define FFVS_GLB_EMISSIVE 0x08u
#define FFVS_GLB_SPEC     0x10u    /* the back face's specular term is computed */
#define FFVS_GLB_ALL      0x1fu

/* ffvs_key.tc_glgen[i][c]: OpenGL's generation of component c (s, t, r,
 * q) of stage i's coordinates (GL 1.1 section 2.10.4, ARB_texture_cube_map
 * 3.8.6), set by ff_gl_vertex; 0 for Direct3D. A stage with any of them
 * takes its source set with GL's (0, 0, 0, 1) where it has no component,
 * replaces the generated ones, then the texture matrix as tc_xform says */
enum ffvs_glgen {
    FFVS_GLGEN_NONE = 0,       /* the source's component */
    FFVS_GLGEN_OBJECT,         /* OBJECT_LINEAR: c[FFVS_C_TEXGEN(i) + c] . the object position (x, y, z, 1; its
                                * own w under gl_pos_w) */
    FFVS_GLGEN_EYE,            /* EYE_LINEAR: c[FFVS_C_TEXGEN(i) + c] . the eye position */
    FFVS_GLGEN_SPHERE,         /* SPHERE_MAP (s, t only): r.xy / (2 |r + (0, 0, 1)|) + 0.5 */
    FFVS_GLGEN_REFLECTION,     /* REFLECTION_MAP (s, t, r): r = u - 2 (n.u) n, u = normalize(eye position) */
    FFVS_GLGEN_NORMAL          /* NORMAL_MAP (s, t, r): the eye-space normal n */
};

/* ffvs_key.blend_indexed */
#define FFVS_BLENDIDX_NONE   0
#define FFVS_BLENDIDX_UBYTE4 1     /* BLENDINDICES arrive as 0..255 (UBYTE4 fetched unnormalised) */
#define FFVS_BLENDIDX_COLOR  2     /* BLENDINDICES arrive as D3DCOLOR 0..1 (multiplied by 255) */

struct ffvs_key {
    u8 version;                /* FF_KEY_VERSION */
    u8 xyzrhw;                 /* pre-transformed vertices (D3DFVF_XYZRHW / POSITIONT) */
    u8 blend_weights;          /* D3DRS_VERTEXBLEND: weights read from BLENDWEIGHT0 (0..3); matrices = weights + 1 */
    u8 blend_indexed;          /* D3DRS_INDEXEDVERTEXBLENDENABLE: FFVS_BLENDIDX_* (index type from the declaration) */
    u8 tween;                  /* D3DRS_VERTEXBLEND == D3DVBF_TWEENING with POSITION1 in the declaration */
    u8 tween_normal;           /* tweening and NORMAL1 in the declaration */
    u8 normal;                 /* NORMAL0 in the declaration and something needs it (lighting, texgen) */
    u8 normalize;              /* D3DRS_NORMALIZENORMALS (only with normal) */
    u8 lighting;               /* D3DRS_LIGHTING */
    u8 nlights_dir;            /* enabled D3DLIGHT_DIRECTIONAL and _PARALLELPOINT lights (constant slots 0 ..) */
    u8 nlights_point;          /* enabled D3DLIGHT_POINT lights (slots after the directional ones) */
    u8 nlights_spot;           /* enabled D3DLIGHT_SPOT lights (last) */
    u8 specular;               /* D3DRS_SPECULARENABLE, with lighting */
    u8 local_viewer;           /* D3DRS_LOCALVIEWER, with lighting and specular */
    u8 diffuse_src;            /* D3DRS_DIFFUSEMATERIALSOURCE (with COLORVERTEX, validated), D3DMCS_* */
    u8 ambient_src;            /* D3DRS_AMBIENTMATERIALSOURCE */
    u8 specular_src;           /* D3DRS_SPECULARMATERIALSOURCE (with specular) */
    u8 emissive_src;           /* D3DRS_EMISSIVEMATERIALSOURCE */
    u8 has_diffuse;            /* COLOR0 in the declaration and read */
    u8 has_specular;           /* COLOR1 in the declaration and read */
    u8 fog;                    /* enum ffvs_fog, from D3DRS_FOGENABLE/FOGTABLEMODE/FOGVERTEXMODE */
    u8 fog_range;              /* D3DRS_RANGEFOGENABLE, with vertex fog */
    u8 point_size;             /* write PSIZE0 (the draw is a point list) */
    u8 point_per_vertex;       /* PSIZE0 in the declaration (else D3DRS_POINTSIZE) */
    u8 point_scale;            /* D3DRS_POINTSCALEENABLE (not for XYZRHW) */
    u8 clip_planes;            /* D3DRS_CLIPPLANEENABLE bits 0..7: CLIPDIST outputs (0 for XYZRHW) */
    u8 tc_out_mask;            /* bit i: write TEXCOORDi for stage i */
    u8 fog_eye;                /* enum ffvs_fogeye: FFVS_FOG_DEPTH's source, 0 for Direct3D */
    u8 tc_gen[FF_MAX_STAGES];  /* enum ffvs_texgen, D3DTSS_TEXCOORDINDEX high word */
    u8 tc_src[FF_MAX_STAGES];  /* PASSTHRU: source TEXCOORD set, D3DTSS_TEXCOORDINDEX low word */
    u8 tc_dims[FF_MAX_STAGES]; /* PASSTHRU: components of that set in the declaration, 0 = absent */
    u8 tc_xform[FF_MAX_STAGES];/* D3DTSS_TEXTURETRANSFORMFLAGS count: 0 = no matrix, 2..4 = COUNTn */
    u8 tc_proj[FF_MAX_STAGES]; /* D3DTTFF_PROJECTED: copy the divisor into .w */
    u8 gl_light;               /* FFVS_GLL_*: OpenGL's lighting rules (ff_gl_vertex), with lighting only; 0 for
                                * Direct3D */
    u8 gl_back;                /* FFVS_GLB_*: the back face's material under FFVS_GLL_TWOSIDE; else 0 */
    u8 gl_pos_w;               /* OpenGL (ff_gl_vertex): the position input's w is taken (Direct3D: the
                                * object position is (x, y, z, 1)), and what GL computes at a point in
                                * eye coordinates (the lights' vectors, the local viewer, the reflection
                                * vector of SPHERE_MAP and REFLECTION_MAP: 2.13.1, 2.10.4; with
                                * point_scale the point's distance, GL 1.4 3.3) takes the eye position
                                * divided by its w where that is not 0; EYE_LINEAR, the clip planes and
                                * the fog distance take the eye coordinates as they are.
                                * Not for XYZRHW; 0 for Direct3D */
    u8 gl_pad;                 /* 0 */
    u8 tc_glgen[FF_MAX_STAGES][4]; /* enum ffvs_glgen of s, t, r, q: OpenGL's coordinate generation
                                    * (ff_gl_vertex), with tc_gen PASSTHRU only; 0 for Direct3D */
};

/* ffps_key.fog */
enum ffps_fog {
    FFPS_FOG_NONE = 0,
    FFPS_FOG_FACTOR,           /* blend with FOG0.x (vertex fog factor or oFog) */
    FFPS_FOG_SPECALPHA,        /* blend with COLOR1.w (programmable VS with oD1 but without oFog) */
    FFPS_FOG_LINEAR,           /* table fog, FOG0.x is the depth (fog_pos: the fragment position) */
    FFPS_FOG_EXP,
    FFPS_FOG_EXP2
};

/* ffps_key.depth16: the depth of a 16-bit Z buffer (ffps.c), on the grid
 * of 2^-FFPS_DEPTH16_BITS */
enum ffps_depth16 {
    FFPS_DEPTH16_NONE = 0,         /* the fragment's depth as it is */
    FFPS_DEPTH16_NEAREST,          /* the nearest multiple of the grid */
    FFPS_DEPTH16_FLOOR,            /* the next multiple of the grid at or below */
    FFPS_DEPTH16_CEIL              /* the next multiple of the grid at or above */
};
#define FFPS_DEPTH16_BITS 18       /* the grid: 2^-18, a quarter of a 16-bit step (hal32/design.md
                                    * section 14, "The depth of a 16-bit Z buffer") */

/* ffps_key.dither: D3DRS_DITHERENABLE into a 16-bpp target, by the
 * target's channel bits (frontend/dither.c; = enum sh_ps_dither) */
enum ffps_dither {
    FFPS_DITHER_NONE = 0,      /* off, or a 32-bpp target: no instruction added */
    FFPS_DITHER_565,           /* R5G6B5 */
    FFPS_DITHER_555,           /* X1R5G5B5, A1R5G5B5 */
    FFPS_DITHER_444            /* A4R4G4B4 */
};

/* ffps_stage.bump: how this stage's coordinates are perturbed */
#define FFPS_BUMP_NONE 0
#define FFPS_BUMP_ENV  1           /* previous stage is D3DTOP_BUMPENVMAP */
#define FFPS_BUMP_LUM  2           /* previous stage is D3DTOP_BUMPENVMAPLUMINANCE */

struct ffps_stage {
    u8 cop, carg0, carg1, carg2;   /* D3DTSS_COLOROP / COLORARG0..2 (D3DTOP_*, D3DTA_*); unused args 0 */
    u8 aop, aarg0, aarg1, aarg2;   /* D3DTSS_ALPHAOP / ALPHAARG0..2; aop 0 = alpha unchanged */
    u8 result_temp;                /* D3DTSS_RESULTARG == D3DTA_TEMP */
    u8 tex;                        /* enum ir_tex_target sampled on this stage, 0 = not sampled */
    u8 proj;                       /* D3DTTFF_PROJECTED and the stage samples a 2D/3D texture */
    u8 bump;                       /* FFPS_BUMP_* */
    u8 cshift, ashift;             /* the colour and the alpha result times 2^shift (0..2) before it is
                                    * saturated: OpenGL's GL_RGB_SCALE and GL_ALPHA_SCALE where Direct3D
                                    * has no operation of that scale (ff_tss.colorshift). 0 for Direct3D
                                    * and for the operations that carry a scale (MODULATE2X, MODULATE4X,
                                    * ADDSIGNED2X); DOTPRODUCT3's alpha the colour's on a Direct3D
                                    * stage, ff_tss.alphashift on an OpenGL one (GL_DOT3_RGBA) */
    u8 carg3, aarg3;               /* the fourth argument of FF_TOP_GL_ADD4(SIGNED); else 0 */
    u8 shadow;                     /* OpenGL 1.4's depth compare (3.8.14, ff_tss.shadow): the stage's lookup
                                    * compares its r with each depth texel (IR_INSTF_TEX_SHADOW), the
                                    * coordinates (s / q, t / q, sat(r / q)) where the stage projects, else
                                    * (s, t, sat(r)); the function is the sampler's (the TSC's compare) and
                                    * the depth mode the texture's swizzle. Only on an OpenGL stage that
                                    * samples a 2D texture (gl/'s 1D ones are 2D) and is not bumped; 0 for
                                    * Direct3D */
    u8 spad[3];                    /* zero */
};

struct ffps_key {
    u8 version;                    /* FF_KEY_VERSION */
    u8 nstages;                    /* stages before the first COLOROP == DISABLE */
    u8 specular_add;               /* D3DRS_SPECULARENABLE: add COLOR1.rgb after the stages */
    u8 fog;                        /* enum ffps_fog */
    u8 fog_pos;                    /* table fog: depth from the fragment position input (IR_SEM_POSITION:
                                    * window z, 1/w) through c[FFPS_C_FOGSEL], not from FOG0: the vertex
                                    * shader is the application's
                                    * (design.md section 5) */
    u8 dither;                     /* enum ffps_dither: D3DRS_DITHERENABLE and the target's format */
    u8 ckey;                       /* colour keying: stage 0's sample within [c[FFPS_C_CKEY_LO],
                                    * c[FFPS_C_CKEY_HI]) in all four channels discards the pixel
                                    * (D3DRS_COLORKEYENABLE with a source-keyed stage-0 texture) */
    u8 fog_abs;                    /* table fog from FOG0: the depth is |FOG0.x|, taken per fragment
                                    * (OpenGL's EYE_PLANE_ABSOLUTE: the vertex program passes the signed
                                    * eye z, so that a primitive crossing the eye plane is not fogged by
                                    * an interpolation of absolute values; Mesa st_nir_lower_fog). 0 for
                                    * Direct3D */
    u8 flat;                       /* D3DRS_SHADEMODE FLAT, GL_FLAT: COLOR0 and COLOR1 are flat inputs
                                    * (IR_IOF_FLAT), the provoking vertex's values as they are. The
                                    * 3D class's SHADE_MODEL FLAT is not used for it: it holds a
                                    * colour interpolant at the provoking vertex's c / w, which the
                                    * program's perspective multiply by the pixel's w turns into
                                    * c w_pixel / w_vertex (docs/hw/3d.md, 2026-11-17) */
    u8 a2c;                        /* transparency antialiasing's sharpened alpha (frontend/a2c.c): 0 none,
                                    * 1..254 the constant width k, SH_PS_A2C_DERIV from the derivatives;
                                    * a2c_ref the smallest 8-bit alpha the alpha test passes (1..255); both
                                    * 0 without it */
    u8 a2c_ref;
    u8 depth16;                    /* enum ffps_depth16: the depth of a 16-bit Z buffer. The program
                                    * writes the fragment's window z on the grid of
                                    * 2^-FFPS_DEPTH16_BITS (IR_SEM_DEPTH): the nearest grid value, or
                                    * the one below or above (ff_d3d_state.depth16) */
    struct ffps_stage st[FF_MAX_STAGES];
};

/* ------------------------------------------------------- state block */

/* ff_d3d_state.decl bits: what the vertex declaration / FVF provides */
#define FF_DECL_XYZRHW        0x0001u  /* D3DFVF_XYZRHW or D3DDECLUSAGE_POSITIONT */
#define FF_DECL_NORMAL        0x0002u  /* D3DFVF_NORMAL / NORMAL0 */
#define FF_DECL_DIFFUSE       0x0004u  /* D3DFVF_DIFFUSE / COLOR0 */
#define FF_DECL_SPECULAR      0x0008u  /* D3DFVF_SPECULAR / COLOR1 */
#define FF_DECL_PSIZE         0x0010u  /* D3DFVF_PSIZE / PSIZE0 */
#define FF_DECL_BLENDIDX_UBYTE4 0x0020u /* D3DFVF_LASTBETA_UBYTE4 / BLENDINDICES as UBYTE4 */
#define FF_DECL_BLENDIDX_COLOR  0x0040u /* D3DFVF_LASTBETA_D3DCOLOR / BLENDINDICES as D3DCOLOR */
#define FF_DECL_POSITION1     0x0080u  /* POSITION1 (tweening) */
#define FF_DECL_NORMAL1       0x0100u  /* NORMAL1 (tweening) */

struct ff_tss {                /* one texture stage, raw DWORD values */
    u32 colorop, colorarg0, colorarg1, colorarg2;
    u32 alphaop, alphaarg0, alphaarg1, alphaarg2;
    u32 resultarg;
    u32 texcoordindex;
    u32 ttff;                  /* D3DTSS_TEXTURETRANSFORMFLAGS */
    /* not Direct3D's (gl/ffmap.c); ff_state_init and the HAL leave them 0.
     * colorshift, alphashift: the colour and the alpha operation's result
     * times 2^shift, 0..2, before the stage saturates it
     * (GL_EXT_texture_env_combine's GL_RGB_SCALE and GL_ALPHA_SCALE on an
     * operation that has no 2X or 4X form; those ignore it).
     * gl: the stage's operations and arguments are OpenGL's: FF_TOP_GL_*
     * with colorarg3/alphaarg3 and the selectors FF_TA_GL_ZERO and
     * FF_TA_GL_TEX0 + n are taken
     * (without it they are what they are to Direct3D: not valid, CURRENT)
     * shadow: on an OpenGL stage, the depth texture bound compares
     * (GL_TEXTURE_COMPARE_MODE GL_COMPARE_R_TO_TEXTURE on a depth texture,
     * GL 1.4 3.8.14): ffps_stage.shadow where the stage samples a 2D
     * texture; gl/ sets the sampler's compare and the texture's mode */
    u32 colorshift, alphashift;
    u32 gl, colorarg3, alphaarg3;
    u32 shadow;
};

/*
 * The subset of D3D state the keys derive from, as raw DWORDs in D3D
 * numbering. The HAL keeps one per context in its DP2 state shadow
 * (ff_state_set_rs / ff_state_set_tss accept the DP2 RENDERSTATE and
 * TEXTURESTAGESTATE tokens directly) and fills the draw-time fields.
 * ff_state_init() gives the D3D defaults.
 */
struct ff_d3d_state {
    /* render states */
    u32 lighting, specular_enable, local_viewer, normalize_normals, color_vertex;
    u32 diffuse_src, specular_src, ambient_src, emissive_src;
    u32 vertex_blend, indexed_blend;
    u32 fog_enable, fog_table_mode, fog_vertex_mode, range_fog;
    u32 point_scale_enable;
    u32 dither_enable;                     /* D3DRS_DITHERENABLE */
    u32 shade_mode;                        /* D3DRS_SHADEMODE (FF_D3DSHADE_FLAT: flat colours; gl/ sets it
                                            * from glShadeModel) */
    u32 colorkey_enable;                   /* D3DRS_COLORKEYENABLE (DX5-7) */
    u32 clip_plane_enable;
    /* texture stage states */
    struct ff_tss tss[FF_MAX_STAGES];
    /* draw-time: textures bound per stage (enum ir_tex_target, 0 = none) */
    u8  tex_target[FF_MAX_STAGES];
    /* draw-time: enabled lights (LightEnable), in the HAL's order */
    u32 nlights;
    u32 light_type[FF_MAX_LIGHTS];         /* D3DLIGHTTYPE */
    /* draw-time: vertex declaration summary */
    u32 decl;                              /* FF_DECL_* */
    u8  decl_tc_dims[FF_MAX_STAGES];       /* components of TEXCOORDn (1..4), 0 = absent */
    u32 draw_points;                       /* D3DPT_POINTLIST */
    u32 vs_is_ff;                          /* no vertex shader bound */
    u32 ps_is_ff;                          /* no pixel shader bound */
    u32 vs_writes_fog;                     /* programmable VS writes oFog (FF PS fog source) */
    u32 vs_writes_specular;                /* programmable VS writes oD1 (fog source without oFog) */
    u32 rt_dither;                         /* draw-time: enum ffps_dither of the render target's format
                                            * (FFPS_DITHER_NONE for 32 bpp: dithering is ignored there) */
    u32 tex_ckey;                          /* draw-time: the texture on stage 0 has a source colour key
                                            * (DDCKEY_SRCBLT; its range in c[FFPS_C_CKEY_LO/HI]) */
    u32 a2c_width, a2c_ref;                /* draw-time: transparency antialiasing's sharpened alpha (core/msaa.h
                                            * nv50_taa with NV50_TAA_SHARPEN; ffps_key.a2c): its width (0
                                            * none) and the smallest 8-bit alpha the alpha test passes
                                            * (nv50_taa_pass8). The HAL and gl/ set them per draw; also
                                            * behind an application pixel shader (sh_parse_opts.ps_a2c) */
    u32 depth16;                           /* draw-time: enum ffps_depth16, the depth goes to a Z buffer the
                                            * application made with 16 bits, which the program puts on
                                            * its grid (ffps_key.depth16). The HAL sets it per draw, gl/
                                            * leaves it 0 */
};

void ff_state_init(struct ff_d3d_state *s);
/* DP2 RENDERSTATE / TEXTURESTAGESTATE token values; unknown numbers are ignored. */
void ff_state_set_rs(struct ff_d3d_state *s, u32 rs, u32 value);
void ff_state_set_tss(struct ff_d3d_state *s, u32 stage, u32 tss, u32 value);

/*
 * Build both keys from the state. vk / pk may be NULL when the stage is
 * programmable. light_order (may be NULL) receives, for each light
 * constant slot k < nlights, the index into s->light_type[] whose
 * parameters the HAL uploads to FFVS_C_LIGHT(k): directional lights
 * first, then point, then spot (ffconst.h). Lights beyond FF_MAX_LIGHTS
 * or of unknown type are dropped.
 */
void ff_build_keys(const struct ff_d3d_state *s, struct ffvs_key *vk, struct ffps_key *pk,
                   u8 light_order[FF_MAX_LIGHTS]);

/*
 * State the generated programs cannot reproduce (design.md "Gaps"); the HAL
 * checks this per draw and does not draw silently wrong. Nothing is
 * reported today; the values stay reserved:
 *   FF_UNSUP_TABLE_FOG_VS  (no longer reported: the pixel program takes the
 *                          table-fog depth from the fragment position behind
 *                          an application vertex shader, key fog_pos)
 *   FF_UNSUP_CLIP_PLANES   (no longer reported: the vertex programs write
 *                          IR_SEM_CLIPDIST outputs)
 */
#define FF_UNSUP_TABLE_FOG_VS  0x1u     /* no longer reported: fog_pos */
#define FF_UNSUP_CLIP_PLANES   0x2u     /* no longer reported: clip planes are generated */
u32 ff_state_unsupported(const struct ff_d3d_state *s);

/* The fog mode of the pixel stage for this state (enum ffps_fog = enum
 * sh_ps_fog): what the FF pixel key gets, and what the HAL passes as
 * sh_parse_opts.ps_fog behind an application pixel shader. */
u32 ff_fog_mode(const struct ff_d3d_state *s);

/* Flat shading of the pixel stage's colour inputs: the FF pixel key's
 * `flat` and sh_parse_opts.ps_flat behind an application pixel shader. */
u32 ff_flat_mode(const struct ff_d3d_state *s);

/* The dither of the pixel stage (enum ffps_dither = enum sh_ps_dither):
 * rt_dither when DITHERENABLE is on, else NONE; the FF pixel key's
 * `dither` and sh_parse_opts.ps_dither behind an application shader. */
u32 ff_dither_mode(const struct ff_d3d_state *s);

/* OpenGL's fog distance (gl/ffmap.c; GL 1.1 section 3.10 and
 * GL_NV_fog_distance), applied to keys ff_build_keys made: the table fog
 * they hold (FFVS_FOG_DEPTH with the fixed-function vertex program, from
 * fog_table_mode) is then computed on the eye-space distance `mode`
 * (FF_FOGDIST_*) instead of Direct3D's z or w. FF_FOGDIST_D3D, vertex fog,
 * pre-transformed vertices and a pixel key behind an application vertex
 * shader (fog_pos) are left as they are. Either key may be NULL. */
#define FF_FOGDIST_D3D           0u     /* Direct3D's rules: the keys unchanged */
#define FF_FOGDIST_EYE_PLANE_ABS 1u     /* |z_eye|, taken per fragment: GL's default (GL_EYE_PLANE_ABSOLUTE_NV) */
#define FF_FOGDIST_EYE_PLANE     2u     /* z_eye, signed (GL_EYE_PLANE) */
#define FF_FOGDIST_EYE_RADIAL    3u     /* |eye xyz| (GL_EYE_RADIAL_NV) */
#define FF_FOGDIST_COORD         4u     /* the vertex's fog coordinate, interpolated, as it is (GL 1.4's
                                         * GL_FOG_COORDINATE source): FFVS_FOGEYE_COORD, fog_abs 0 */
void ff_fog_distance(struct ffvs_key *vk, struct ffps_key *pk, u32 mode);

/* OpenGL's vertex processing where it is not Direct3D's (gl/ffmap.c; GL
 * 1.1 sections 2.10.4 and 2.13), applied to the keys ff_build_keys made
 * from the same state s. The state block carries everything the two
 * share (lights by type, material sources, local viewer, normalisation,
 * texture matrices); this carries the rest, into key fields Direct3D's
 * keys never have, so Direct3D's programs do not change. Either key may
 * be NULL. */
struct ff_gl_vertex {
    u8 light;                  /* FFVS_GLL_*: with lighting on (s->lighting), ffvs_key.gl_light; with
                                * FFVS_GLL_SUMSPEC the pixel key adds no specular colour; FFVS_GLL_TWOSIDE
                                * only with FFVS_GLL_MODEL */
    u8 back;                   /* FFVS_GLB_*: ffvs_key.gl_back under FFVS_GLL_TWOSIDE (a tracked component
                                * only where s->decl has the colour, FFVS_GLB_SPECULAR only with
                                * FFVS_GLB_SPEC) */
    u8 pos_w;                  /* ffvs_key.gl_pos_w: the position's w is taken */
    u8 texgen[FF_MAX_STAGES][4];   /* enum ffvs_glgen of each stage's s, t, r, q: ffvs_key.tc_glgen of the
                                    * stages whose coordinates the program writes; the normal is read
                                    * (s->decl's NORMAL, s->normalize_normals) where one needs it */
};
void ff_gl_vertex(const struct ff_d3d_state *s, const struct ff_gl_vertex *g, struct ffvs_key *vk,
                  struct ffps_key *pk);

/* FNV-1a over the key bytes, for the program cache. */
u32 ff_key_hash(const void *key, u32 size);

#endif /* NV50_SH_KEYS_H */
