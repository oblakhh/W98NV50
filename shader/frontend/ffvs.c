/* SPDX-License-Identifier: MIT */
/*
 * ffvs.c - fixed-function vertex program generator: struct ffvs_key ->
 * IR module (docs/design.md "Shader pipeline", "Fixed-function keys",
 * "Emulated D3D features"). The constant layout is ffconst.h, the
 * VS -> PS semantic contract and every formula with its source design.md.
 *
 * Formulas: the D3D9 SDK "Mathematics of Lighting", "Fog Formulas",
 * "Texture Coordinate Processing" pages (as documented, not in the repo),
 * cross-read with Wine's FFP generator (dlls/wined3d/glsl_shader.c,
 * shader_glsl_generate_ffp_vertex_shader) and, where they disagree, the
 * behaviour Wine's d3d9 visual tests record from Windows (design.md lists
 * each case). No code is taken from Wine.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/keys.h"
#include "frontend/ffconst.h"
#include "frontend/ffgen.h"

#define LOG2E 1.44269504f
#define TINY  1e-30f
/* OpenGL's specular power (n.h)^shininess is kept finite: with a normal
 * longer than 1 it overflows, and an infinity times the 0 of a face turned
 * from the light, or of a light's colour channel, is not a number (the
 * colour then black instead of the other terms). Whatever reaches this
 * bound saturates the colour unless the factors after it are below 1e-18 */
#define GL_POW_MAX 1e18f

struct vsctx {
    struct ffg g;
    const struct ffvs_key *k;
    s32 pos;          /* temp: object position (xyz, 1) after tweening */
    s32 nrm;          /* temp: object normal after tweening, -1 none */
    s32 ec;           /* temp: view-space position (not divided by w) */
    s32 ecd;          /* temp: OpenGL's point in eye coordinates, ec.xyz / ec.w (gl_pos_w), -1 until needed */
    s32 n;            /* temp: view-space normal, -1 none */
    s32 clip;         /* temp: clip-space position */
    s32 ndist;        /* temp .x: |ec.xyz| when needed, else -1 */
};

static struct ir_src crel(s32 index, u32 comp)
{
    struct ir_src s = ffg_c(index);
    s.rel.file = IR_FILE_ADDR;
    s.rel.index = 0;
    s.rel.comp = (u8)comp;
    return s;
}

/* dst.c = dp(src, c[base + c]) for c < n; dp4 or dp3 */
static void mat_mul(struct ffg *g, s32 dst, u32 n, struct ir_src src, s32 base, int rel, u32 relcomp, u32 op)
{
    u32 c;
    for (c = 0; c < n; c++) {
        struct ir_src col = rel ? crel(base + (s32)c, relcomp) : ffg_c(base + (s32)c);
        ffg_op2(g, op, ffg_dt(dst, 1u << c), src, col);
    }
}

/* dst.xyz = src.xyz / |src.xyz|, a zero vector stays zero */
static void normalize3(struct ffg *g, s32 dst, struct ir_src src)
{
    s32 t = ffg_temp(g);
    ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), src, src);
    ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_l1(TINY));
    ffg_op1(g, IR_OP_RSQ, ffg_dt(t, IR_MASK_X), ffg_t(t));
    ffg_op2(g, IR_OP_MUL, ffg_dt(dst, IR_MASK_XYZ), src, ffg_rep(ffg_t(t), FFG_X));
}

/* dst.x = |src.xyz| (0 for a zero vector) */
static void length3(struct ffg *g, s32 dst, struct ir_src src)
{
    s32 t = ffg_temp(g);
    ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), src, src);
    ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_X), ffg_l1(TINY));
    ffg_op1(g, IR_OP_RSQ, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Y));
    ffg_op2(g, IR_OP_MUL, ffg_dt(dst, IR_MASK_X), ffg_t(t), ffg_rep(ffg_t(t), FFG_Y));
}

/* The view-space point the lights' vectors, the local viewer and the
 * reflection vector are taken at. Direct3D: the view-space position.
 * OpenGL (gl_pos_w; GL 1.1 2.13.1, 2.10.4): the eye coordinates divided by
 * their w, as they are where that w is 0 */
static struct ir_src eye_point(struct vsctx *v)
{
    struct ffg *g = &v->g;
    if (!v->k->gl_pos_w) return ffg_t(v->ec);
    if (v->ecd < 0) {
        s32 t = ffg_temp(g);
        v->ecd = ffg_temp(g);
        /* t = w != 0 ? w : 1 */
        ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_X), ffg_neg(ffg_abs(ffg_rep(ffg_t(v->ec), FFG_W))), ffg_l1(0.0f));
        ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(v->ec), FFG_W), ffg_comp(ffg_rep(ffg_t(t), FFG_X)));
        ffg_op1(g, IR_OP_RCP, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X));
        ffg_op2(g, IR_OP_MUL, ffg_dt(v->ecd, IR_MASK_XYZ), ffg_t(v->ec), ffg_rep(ffg_t(t), FFG_X));
    }
    return ffg_t(v->ecd);
}

static s32 dist_eye(struct vsctx *v)
{
    if (v->ndist < 0) {
        v->ndist = ffg_temp(&v->g);
        length3(&v->g, v->ndist, ffg_t(v->ec));
    }
    return v->ndist;
}

/* ---------------------------------------------------------- transform */

static void gen_rhw_position(struct vsctx *v)
{
    struct ffg *g = &v->g;
    s32 in = ffg_in(g, IR_SEM_POSITIONT, 0), t = ffg_temp(g);
    s32 opos = ffg_out(g, IR_SEM_POSITION, 0);
    v->clip = ffg_temp(g);
    /* w = rhw != 0 ? 1/rhw : 1 (Wine treats rhw == 0 as 1) */
    ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_X), ffg_neg(ffg_abs(ffg_rep(ffg_i(in), FFG_W))), ffg_l1(0.0f));
    ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_i(in), FFG_W), ffg_comp(ffg_rep(ffg_t(t), FFG_X)));
    ffg_op1(g, IR_OP_RCP, ffg_dt(v->clip, IR_MASK_W), ffg_rep(ffg_t(t), FFG_X));
    ffg_op(g, IR_OP_MAD, ffg_dt(t, IR_MASK_XYZ), ffg_i(in), ffg_c(FFVS_C_SCREEN_SCALE), ffg_c(FFVS_C_SCREEN_OFFSET));
    ffg_op2(g, IR_OP_MUL, ffg_dt(v->clip, IR_MASK_XYZ), ffg_t(t), ffg_rep(ffg_t(v->clip), FFG_W));
    ffg_mov(g, ffg_do(opos, IR_MASK_XYZW), ffg_t(v->clip));
}

static void gen_transform(struct vsctx *v)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 in = ffg_in(g, IR_SEM_POSITION, 0), opos;
    u32 nmat = (u32)k->blend_weights + 1, j;
    int indexed = k->blend_indexed != FFVS_BLENDIDX_NONE;
    s32 w = -1, tp = -1, tn = -1;

    /* object position with w = 1: D3D ignores the input w (Wine d3d9
     * visual.c test_ffp_w, measured on Windows); OpenGL's has its w
     * (gl_pos_w; GL 1.1 2.10) */
    v->pos = ffg_temp(g);
    if (k->tween) {
        s32 in1 = ffg_in(g, IR_SEM_POSITION, 1);
        ffg_op(g, IR_OP_LRP, ffg_dt(v->pos, IR_MASK_XYZ), ffg_rep(ffg_c(FFVS_C_TWEEN), FFG_X), ffg_i(in1), ffg_i(in));
    } else {
        ffg_mov(g, ffg_dt(v->pos, IR_MASK_XYZ), ffg_i(in));
    }
    if (k->gl_pos_w) ffg_mov(g, ffg_dt(v->pos, IR_MASK_W), ffg_i(in));
    else ffg_mov(g, ffg_dt(v->pos, IR_MASK_W), ffg_l1(1.0f));
    v->nrm = -1;
    if (k->normal) {
        s32 nin = ffg_in(g, IR_SEM_NORMAL, 0);
        v->nrm = ffg_temp(g);
        if (k->tween_normal) {
            s32 nin1 = ffg_in(g, IR_SEM_NORMAL, 1);
            ffg_op(g, IR_OP_LRP, ffg_dt(v->nrm, IR_MASK_XYZ), ffg_rep(ffg_c(FFVS_C_TWEEN), FFG_X), ffg_i(nin1), ffg_i(nin));
        } else {
            ffg_mov(g, ffg_dt(v->nrm, IR_MASK_XYZ), ffg_i(nin));
        }
    }

    /* blend weights: w.j for j < weights from BLENDWEIGHT0, last = 1 - sum */
    if (nmat > 1) {
        s32 bw = ffg_in(g, IR_SEM_BLENDWEIGHT, 0);
        w = ffg_temp(g);
        ffg_mov(g, ffg_dt(w, (1u << k->blend_weights) - 1u), ffg_i(bw));
        ffg_mov(g, ffg_dt(w, 1u << k->blend_weights), ffg_l1(1.0f));
        for (j = 0; j < k->blend_weights; j++)
            ffg_op2(g, IR_OP_ADD, ffg_dt(w, 1u << k->blend_weights),
                    ffg_rep(ffg_t(w), k->blend_weights), ffg_neg(ffg_rep(ffg_t(w), j)));
    }
    if (indexed) {
        /* a0.j = round(index_j) * stride: round to the nearest matrix first
         * (D3DCOLOR indices are scaled by 255 first), then scale, so an index
         * that is not exactly integral (unorm conversion) still selects a
         * whole matrix */
        s32 bi = ffg_in(g, IR_SEM_BLENDINDICES, 0), t = ffg_temp(g);
        u32 mk = (1u << nmat) - 1u;
        float sc = k->blend_indexed == FFVS_BLENDIDX_COLOR ? 255.0f : 1.0f;
        struct ir_inst *mv;
        ffg_op(g, IR_OP_MAD, ffg_dt(t, mk), ffg_i(bi), ffg_l1(sc), ffg_l1(0.5f));
        ffg_op1(g, IR_OP_FLR, ffg_dt(t, mk), ffg_t(t));
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, mk), ffg_t(t), ffg_l1((float)FFVS_WV_STRIDE));
        mv = ffg_op1(g, IR_OP_MOVA, ir_dst_reg(IR_FILE_ADDR, 0, mk), ffg_t(t));
        mv->round = IR_ROUND_NEAREST;
    }

    v->ec = ffg_temp(g);
    v->n = -1;
    if (v->nrm >= 0) v->n = ffg_temp(g);
    if (nmat > 1) { tp = ffg_temp(g); if (v->nrm >= 0) tn = ffg_temp(g); }
    for (j = 0; j < nmat; j++) {
        s32 base = indexed ? FFVS_C_WV0 : FFVS_C_WV((s32)j);
        s32 dp = nmat > 1 ? tp : v->ec, dn = nmat > 1 ? tn : v->n;
        mat_mul(g, dp, 4, ffg_t(v->pos), base, indexed, j, IR_OP_DP4);
        if (v->nrm >= 0) mat_mul(g, dn, 3, ffg_t(v->nrm), base + 4, indexed, j, IR_OP_DP3);
        if (nmat > 1) {
            struct ir_src wj = ffg_rep(ffg_t(w), j);
            if (j == 0) ffg_op2(g, IR_OP_MUL, ffg_dt(v->ec, IR_MASK_XYZW), ffg_t(tp), wj);
            else ffg_op(g, IR_OP_MAD, ffg_dt(v->ec, IR_MASK_XYZW), ffg_t(tp), wj, ffg_t(v->ec));
            if (v->nrm >= 0) {
                if (j == 0) ffg_op2(g, IR_OP_MUL, ffg_dt(v->n, IR_MASK_XYZ), ffg_t(tn), wj);
                else ffg_op(g, IR_OP_MAD, ffg_dt(v->n, IR_MASK_XYZ), ffg_t(tn), wj, ffg_t(v->n));
            }
        }
    }
    if (v->n >= 0 && k->normalize) normalize3(g, v->n, ffg_t(v->n));

    v->clip = ffg_temp(g);
    mat_mul(g, v->clip, 4, ffg_t(v->ec), FFVS_C_PROJ, 0, 0, IR_OP_DP4);
    opos = ffg_out(g, IR_SEM_POSITION, 0);
    ffg_mov(g, ffg_do(opos, IR_MASK_XYZW), ffg_t(v->clip));
}

/* ----------------------------------------------------------- lighting */

static struct ir_src mcs(struct vsctx *v, u32 src, s32 material)
{
    if (src == FF_D3DMCS_COLOR1) return ffg_i(ffg_in(&v->g, IR_SEM_COLOR, 0));
    if (src == FF_D3DMCS_COLOR2) return ffg_i(ffg_in(&v->g, IR_SEM_COLOR, 1));
    return ffg_c(material);
}

/* the back face's material component (FFVS_GLB_* bit): the vertex colour where it tracks it */
static struct ir_src mcs_back(struct vsctx *v, u32 bit, s32 material)
{
    if (v->k->gl_back & bit) return ffg_i(ffg_in(&v->g, IR_SEM_COLOR, 0));
    return ffg_c(material);
}

static void gen_lighting(struct vsctx *v, s32 od, s32 os)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    u32 nl = (u32)k->nlights_dir + k->nlights_point + k->nlights_spot, i;
    s32 amb = ffg_temp(g), dif = ffg_temp(g), spc = -1, vdir = -1;
    s32 L = ffg_temp(g), att = ffg_temp(g), t = ffg_temp(g), h = -1;
    int nrm = v->n >= 0, gl = (k->gl_light & FFVS_GLL_MODEL) != 0, sum = (k->gl_light & FFVS_GLL_SUMSPEC) != 0;
    /* OpenGL's two-sided lighting (2.13.1): the back face's sums with the
     * reversed normal (its N.L and N.H are the front's negated) and the
     * back material */
    int two = (k->gl_light & FFVS_GLL_TWOSIDE) != 0, bspec = two && (k->gl_back & FFVS_GLB_SPEC);
    s32 difb = -1, spcb = -1, tb = -1;

    ffg_mov(g, ffg_dt(amb, IR_MASK_XYZ), ffg_c(FFVS_C_AMBIENT));
    ffg_mov(g, ffg_dt(dif, IR_MASK_XYZ), ffg_l1(0.0f));
    if (k->specular || bspec) {
        if (k->specular) {
            spc = ffg_temp(g);
            ffg_mov(g, ffg_dt(spc, IR_MASK_XYZ), ffg_l1(0.0f));
        }
        h = ffg_temp(g);
        if (nrm && nl) {
            /* direction to the viewer: local viewer -normalize(V), else
             * (0, 0, -1) (the D3D camera looks down +z; Wine glsl_shader.c,
             * checked by Wine d3d9 visual.c test_specular_lighting); OpenGL's
             * eye looks down -z, its infinite viewer is (0, 0, 1) (GL 1.1
             * 2.13.1, Mesa ffvertex_prog.c build_lighting) */
            vdir = ffg_temp(g);
            if (k->local_viewer) {
                normalize3(g, vdir, eye_point(v));
                ffg_mov(g, ffg_dt(vdir, IR_MASK_XYZ), ffg_neg(ffg_t(vdir)));
            } else {
                ffg_mov(g, ffg_dt(vdir, IR_MASK_XYZ), ffg_l(0.0f, 0.0f, gl ? 1.0f : -1.0f, 0.0f));
            }
        }
    }
    if (two) {
        difb = ffg_temp(g);
        tb = ffg_temp(g);
        ffg_mov(g, ffg_dt(difb, IR_MASK_XYZ), ffg_l1(0.0f));
        if (bspec) {
            spcb = ffg_temp(g);
            ffg_mov(g, ffg_dt(spcb, IR_MASK_XYZ), ffg_l1(0.0f));
        }
    }

    for (i = 0; i < nl; i++) {
        s32 b = FFVS_C_LIGHT((s32)i);
        int dirl = i < k->nlights_dir, spot = i >= (u32)k->nlights_dir + k->nlights_point;
        if (dirl) {
            ffg_mov(g, ffg_dt(L, IR_MASK_XYZ), ffg_c(b + 4));
            ffg_mov(g, ffg_dt(att, IR_MASK_X), ffg_l1(1.0f));
        } else {
            /* t = (1, d, d^2), att = 1 / dot(t, (a0, a1, a2)) if d <= range */
            ffg_op2(g, IR_OP_ADD, ffg_dt(L, IR_MASK_XYZ), ffg_c(b + 3), ffg_neg(eye_point(v)));
            ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_Z), ffg_t(L), ffg_t(L));
            ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_W), ffg_rep(ffg_t(t), FFG_Z), ffg_l1(TINY));
            ffg_op1(g, IR_OP_RSQ, ffg_dt(t, IR_MASK_W), ffg_rep(ffg_t(t), FFG_W));
            ffg_op2(g, IR_OP_MUL, ffg_dt(L, IR_MASK_XYZ), ffg_t(L), ffg_rep(ffg_t(t), FFG_W));
            ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Z), ffg_rep(ffg_t(t), FFG_W));
            ffg_mov(g, ffg_dt(t, IR_MASK_X), ffg_l1(1.0f));
            ffg_op2(g, IR_OP_DP3, ffg_dt(att, IR_MASK_X), ffg_t(t), ffg_swz(ffg_c(b + 5), FFG_Y, FFG_Z, FFG_W, FFG_W));
            ffg_op1(g, IR_OP_RCP, ffg_dt(att, IR_MASK_X), ffg_rep(ffg_t(att), FFG_X));
            if (!gl) {          /* OpenGL's lights have no range */
                ffg_op2(g, IR_OP_SGE, ffg_dt(t, IR_MASK_W), ffg_rep(ffg_c(b + 5), FFG_X), ffg_rep(ffg_t(t), FFG_Y));
                ffg_op2(g, IR_OP_MUL, ffg_dt(att, IR_MASK_X), ffg_t(att), ffg_rep(ffg_t(t), FFG_W));
            }
            if (spot && gl) {
                /* OpenGL: rho = dot(L, -spotdir); spot = rho > cos(cutoff) ?
                 * rho^exponent : 0, c[b + 6] = (cos(cutoff), 0, exponent, 0)
                 * (GL 1.1 2.13.1; the comparison as Mesa's) */
                ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), ffg_t(L), ffg_c(b + 4));
                ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_Z), ffg_rep(ffg_c(b + 6), FFG_X), ffg_rep(ffg_t(t), FFG_X));
                ffg_op2(g, IR_OP_POW, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(b + 6), FFG_Z));
                ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_t(t), FFG_Z));
                ffg_op2(g, IR_OP_MUL, ffg_dt(att, IR_MASK_X), ffg_t(att), ffg_t(t));
            } else if (spot) {
                /* rho = dot(L, -spotdir); x = sat((rho - cos(phi/2)) / (cos(theta/2) - cos(phi/2)));
                 * spot = rho > cos(phi/2) ? x^falloff : 0 */
                ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), ffg_t(L), ffg_c(b + 4));
                ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_Z), ffg_rep(ffg_c(b + 6), FFG_X), ffg_rep(ffg_t(t), FFG_X));
                ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_neg(ffg_rep(ffg_c(b + 6), FFG_X)));
                ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(b + 6), FFG_Y))->dst.sat = 1;
                ffg_op2(g, IR_OP_POW, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(b + 6), FFG_Z));
                ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_t(t), FFG_Z));
                ffg_op2(g, IR_OP_MUL, ffg_dt(att, IR_MASK_X), ffg_t(att), ffg_t(t));
            }
        }
        /* ambient += La * att */
        ffg_op(g, IR_OP_MAD, ffg_dt(amb, IR_MASK_XYZ), ffg_c(b + 2), ffg_rep(ffg_t(att), FFG_X), ffg_t(amb));
        if (!nrm) continue;     /* no normal: lights only contribute ambient (Wine) */
        /* diffuse += Ld * sat(N.L) * att; OpenGL: max(N.L, 0), not clamped
         * at 1 (2.13.1's n (.) VP, Mesa's LIT): a normal longer than 1
         * without GL_NORMALIZE lights more */
        ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), ffg_t(v->n), ffg_t(L));
        if (gl) ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_X), ffg_l1(0.0f));
        else ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_X), ffg_l1(1.0f))->dst.sat = 1;
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_t(t), ffg_rep(ffg_t(att), FFG_X));
        ffg_op(g, IR_OP_MAD, ffg_dt(dif, IR_MASK_XYZ), ffg_c(b + 0), ffg_rep(ffg_t(t), FFG_Y), ffg_t(dif));
        if (two) {              /* the back face: max(-N.L, 0) */
            ffg_op2(g, IR_OP_MAX, ffg_dt(tb, IR_MASK_Y), ffg_neg(ffg_rep(ffg_t(t), FFG_X)), ffg_l1(0.0f));
            ffg_op2(g, IR_OP_MUL, ffg_dt(tb, IR_MASK_Y), ffg_t(tb), ffg_rep(ffg_t(att), FFG_X));
            ffg_op(g, IR_OP_MAD, ffg_dt(difb, IR_MASK_XYZ), ffg_c(b + 0), ffg_rep(ffg_t(tb), FFG_Y), ffg_t(difb));
        }
        if (k->specular || bspec) {
            /* H = normalize(L + vdir); specular += Ls * (N.H)^P * att when N.L > 0 and N.H > 0;
             * OpenGL: max(N.H, 0)^P when N.L > 0 (2.13.1: 0^0 is 1, as Mesa's LIT), the power
             * kept finite before the N.L gate multiplies it (GL_POW_MAX) */
            ffg_op2(g, IR_OP_ADD, ffg_dt(h, IR_MASK_XYZ), ffg_t(L), ffg_t(vdir));
            normalize3(g, h, ffg_t(h));
        }
        if (bspec) {            /* max(-N.H, 0)^P of the back material when -N.L > 0 */
            ffg_op2(g, IR_OP_DP3, ffg_dt(tb, IR_MASK_Y), ffg_t(v->n), ffg_t(h));
            ffg_op2(g, IR_OP_SLT, ffg_dt(tb, IR_MASK_Z), ffg_rep(ffg_t(t), FFG_X), ffg_l1(0.0f));
            ffg_op2(g, IR_OP_MAX, ffg_dt(tb, IR_MASK_Y), ffg_neg(ffg_rep(ffg_t(tb), FFG_Y)), ffg_l1(0.0f));
            ffg_op2(g, IR_OP_POW, ffg_dt(tb, IR_MASK_Y), ffg_rep(ffg_t(tb), FFG_Y), ffg_rep(ffg_c(FFVS_C_BACK_POWER), FFG_X));
            ffg_op2(g, IR_OP_MIN, ffg_dt(tb, IR_MASK_Y), ffg_rep(ffg_t(tb), FFG_Y), ffg_l1(GL_POW_MAX));
            ffg_op2(g, IR_OP_MUL, ffg_dt(tb, IR_MASK_Y), ffg_t(tb), ffg_rep(ffg_t(tb), FFG_Z));
            ffg_op2(g, IR_OP_MUL, ffg_dt(tb, IR_MASK_Y), ffg_t(tb), ffg_rep(ffg_t(att), FFG_X));
            ffg_op(g, IR_OP_MAD, ffg_dt(spcb, IR_MASK_XYZ), ffg_c(b + 1), ffg_rep(ffg_t(tb), FFG_Y), ffg_t(spcb));
        }
        if (k->specular) {
            ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_Y), ffg_t(v->n), ffg_t(h));
            ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_Z), ffg_l1(0.0f), ffg_rep(ffg_t(t), FFG_X));
            if (gl) ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Y), ffg_l1(0.0f));
            else ffg_op2(g, IR_OP_SLT, ffg_dt(t, IR_MASK_W), ffg_l1(0.0f), ffg_rep(ffg_t(t), FFG_Y));
            ffg_op2(g, IR_OP_POW, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Y), ffg_rep(ffg_c(FFVS_C_MAT_POWER), FFG_X));
            if (gl) ffg_op2(g, IR_OP_MIN, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Y), ffg_l1(GL_POW_MAX));
            ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_t(t), ffg_rep(ffg_t(t), FFG_Z));
            if (!gl) ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_t(t), ffg_rep(ffg_t(t), FFG_W));
            ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_Y), ffg_t(t), ffg_rep(ffg_t(att), FFG_X));
            ffg_op(g, IR_OP_MAD, ffg_dt(spc, IR_MASK_XYZ), ffg_c(b + 1), ffg_rep(ffg_t(t), FFG_Y), ffg_t(spc));
        }
    }

    /* COLOR0 = sat(Ca * ambient + Cd * diffuse + Ce), alpha = Cd.a; OpenGL 1.1's
     * single colour adds Cs * specular before the clamp (2.13.1, 2.13.9) */
    {
        struct ir_src ca = mcs(v, k->ambient_src, FFVS_C_MAT_AMBIENT);
        struct ir_src cd = mcs(v, k->diffuse_src, FFVS_C_MAT_DIFFUSE);
        struct ir_src ce = mcs(v, k->emissive_src, FFVS_C_MAT_EMISSIVE);
        s32 r = ffg_temp(g);
        ffg_op2(g, IR_OP_MUL, ffg_dt(r, IR_MASK_XYZ), ca, ffg_t(amb));
        ffg_op(g, IR_OP_MAD, ffg_dt(r, IR_MASK_XYZ), cd, ffg_t(dif), ffg_t(r));
        if (sum && k->specular)
            ffg_op(g, IR_OP_MAD, ffg_dt(r, IR_MASK_XYZ), mcs(v, k->specular_src, FFVS_C_MAT_SPECULAR), ffg_t(spc),
                   ffg_t(r));
        ffg_op2(g, IR_OP_ADD, ffg_do(od, IR_MASK_XYZ), ffg_t(r), ce)->dst.sat = 1;
        ffg_sat(g, ffg_do(od, IR_MASK_W), cd);
    }
    /* COLOR1.rgb = sat(Cs.rgb * specular), COLOR1.a = sat(Cs.a) with specular
     * (Windows: Wine ddraw7.c test_specular_lighting, ProcessVertices writes the
     * material specular alpha whatever the lights' alpha), else the vertex
     * specular; OpenGL's single colour: 0 */
    if (sum) {
        ffg_mov(g, ffg_do(os, IR_MASK_XYZW), ffg_l1(0.0f));
    } else if (k->specular) {
        struct ir_src cs = mcs(v, k->specular_src, FFVS_C_MAT_SPECULAR);
        ffg_op2(g, IR_OP_MUL, ffg_do(os, IR_MASK_XYZ), cs, ffg_t(spc))->dst.sat = 1;
        ffg_sat(g, ffg_do(os, IR_MASK_W), cs);
    } else if (k->has_specular) {
        ffg_sat(g, ffg_do(os, IR_MASK_XYZW), ffg_i(ffg_in(g, IR_SEM_COLOR, 1)));
    } else {
        ffg_mov(g, ffg_do(os, IR_MASK_XYZW), ffg_l1(0.0f));
    }
    /* the back colours: the same sums of the back face's terms and material */
    if (two) {
        struct ir_src ca = mcs_back(v, FFVS_GLB_AMBIENT, FFVS_C_BACK_AMBIENT);
        struct ir_src cd = mcs_back(v, FFVS_GLB_DIFFUSE, FFVS_C_BACK_DIFFUSE);
        struct ir_src ce = mcs_back(v, FFVS_GLB_EMISSIVE, FFVS_C_BACK_EMISSIVE);
        struct ir_src cs = mcs_back(v, FFVS_GLB_SPECULAR, FFVS_C_BACK_SPECULAR);
        s32 ob = ffg_out(g, IR_SEM_BCOLOR, 0), ob1 = ffg_out(g, IR_SEM_BCOLOR, 1), r = ffg_temp(g);
        ffg_op2(g, IR_OP_MUL, ffg_dt(r, IR_MASK_XYZ), ca, ffg_t(amb));
        if (nrm) ffg_op(g, IR_OP_MAD, ffg_dt(r, IR_MASK_XYZ), cd, ffg_t(difb), ffg_t(r));
        if (sum && bspec && nrm) ffg_op(g, IR_OP_MAD, ffg_dt(r, IR_MASK_XYZ), cs, ffg_t(spcb), ffg_t(r));
        ffg_op2(g, IR_OP_ADD, ffg_do(ob, IR_MASK_XYZ), ffg_t(r), ce)->dst.sat = 1;
        ffg_sat(g, ffg_do(ob, IR_MASK_W), cd);
        if (!sum && bspec) {
            ffg_op2(g, IR_OP_MUL, ffg_do(ob1, IR_MASK_XYZ), cs, ffg_t(spcb))->dst.sat = 1;
            ffg_sat(g, ffg_do(ob1, IR_MASK_W), cs);
        } else if (!sum && !k->specular && k->has_specular) {
            ffg_sat(g, ffg_do(ob1, IR_MASK_XYZW), ffg_i(ffg_in(g, IR_SEM_COLOR, 1)));
        } else {
            ffg_mov(g, ffg_do(ob1, IR_MASK_XYZW), ffg_l1(0.0f));
        }
    }
}

static void gen_colours(struct vsctx *v)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 od = ffg_out(g, IR_SEM_COLOR, 0), os = ffg_out(g, IR_SEM_COLOR, 1);
    if (k->lighting && !k->xyzrhw) { gen_lighting(v, od, os); return; }
    /* unlit: vertex colours, defaults diffuse (1,1,1,1) and specular 0 */
    if (k->has_diffuse) ffg_sat(g, ffg_do(od, IR_MASK_XYZW), ffg_i(ffg_in(g, IR_SEM_COLOR, 0)));
    else ffg_mov(g, ffg_do(od, IR_MASK_XYZW), ffg_l1(1.0f));
    if (k->has_specular) ffg_sat(g, ffg_do(os, IR_MASK_XYZW), ffg_i(ffg_in(g, IR_SEM_COLOR, 1)));
    else ffg_mov(g, ffg_do(os, IR_MASK_XYZW), ffg_l1(0.0f));
}

/* ---------------------------------------------------------------- fog */

static void gen_fog(struct vsctx *v)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 of, t;
    if (k->fog == FFVS_FOG_NONE) return;
    of = ffg_out(g, IR_SEM_FOG, 0);
    g->m->outputs[of].flags |= IR_IOF_SCALAR;
    if (k->fog == FFVS_FOG_SPECALPHA) {
        if (k->has_specular) ffg_sat(g, ffg_do(of, IR_MASK_X), ffg_rep(ffg_i(ffg_in(g, IR_SEM_COLOR, 1)), FFG_W));
        else ffg_mov(g, ffg_do(of, IR_MASK_X), ffg_l1(0.0f));
        return;
    }
    if (k->fog == FFVS_FOG_DEPTH && k->fog_eye == FFVS_FOGEYE_Z) {
        /* OpenGL (ff_fog_distance): the eye-space z as it is; the pixel
         * program takes its absolute value per fragment for
         * EYE_PLANE_ABSOLUTE (ffps_key.fog_abs) */
        ffg_mov(g, ffg_do(of, IR_MASK_X), ffg_rep(ffg_t(v->ec), FFG_Z));
        return;
    }
    if (k->fog == FFVS_FOG_DEPTH && k->fog_eye == FFVS_FOGEYE_COORD) {
        /* OpenGL 1.4's fog coordinate (3.10): the vertex's own, the input
         * FOG0.x (the array's or the current value), as it is; the pixel
         * program fogs by its interpolation without an absolute value */
        ffg_mov(g, ffg_do(of, IR_MASK_X), ffg_rep(ffg_i(ffg_in(g, IR_SEM_FOG, 0)), FFG_X));
        return;
    }
    if (k->fog == FFVS_FOG_DEPTH && k->fog_eye == FFVS_FOGEYE_RADIAL) {
        /* OpenGL's EYE_RADIAL_NV: |eye xyz| per vertex, interpolated (the
         * extension allows it) */
        ffg_mov(g, ffg_do(of, IR_MASK_X), ffg_t(dist_eye(v)));
        return;
    }
    t = ffg_temp(g);
    if (k->fog == FFVS_FOG_DEPTH) {
        /* |zsel * z + wsel * w| of the clip position (Wine test_fog: w with a
         * perspective projection; z with an affine one, NVIDIA using the
         * vertex output z; GeForce 8+ take abs() - Wine fog_special_test) */
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(v->clip), FFG_Z), ffg_rep(ffg_c(FFVS_C_FOGSEL), FFG_X));
        ffg_op(g, IR_OP_MAD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(v->clip), FFG_W), ffg_rep(ffg_c(FFVS_C_FOGSEL), FFG_Y), ffg_t(t));
        ffg_mov(g, ffg_do(of, IR_MASK_X), ffg_abs(ffg_rep(ffg_t(t), FFG_X)));
        return;
    }
    /* vertex fog, evaluated per vertex (Wine test_fog_interpolation):
     * d = |view z| (undivided, Wine test_fog) or the range |view position| */
    if (k->fog_range) ffg_mov(g, ffg_dt(t, IR_MASK_X), ffg_t(dist_eye(v)));
    else ffg_mov(g, ffg_dt(t, IR_MASK_X), ffg_abs(ffg_rep(ffg_t(v->ec), FFG_Z)));
    if (k->fog == FFVS_FOG_LINEAR) {
        ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_c(FFVS_C_FOG), FFG_X), ffg_neg(ffg_t(t)));
        ffg_op2(g, IR_OP_MUL, ffg_do(of, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(FFVS_C_FOG), FFG_Y))->dst.sat = 1;
        return;
    }
    ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(FFVS_C_FOG), FFG_Z));
    if (k->fog == FFVS_FOG_EXP2) ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_t(t));
    ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_l1(-LOG2E));
    ffg_op1(g, IR_OP_EX2, ffg_do(of, IR_MASK_X), ffg_t(t))->dst.sat = 1;
}

/* ------------------------------------------------- user clip planes */

/* CLIPDISTk = dp4(view-space position, c[CLIPPLANE + k]) for each enabled
 * plane: the hardware keeps what is >= 0 (D3D: dot(P, plane) >= 0 is
 * inside); the HAL uploads the planes in view space (ffconst.h) */
static void gen_clip(struct vsctx *v)
{
    const struct ffvs_key *k = v->k;
    struct ffg *g = &v->g;
    u32 i;
    for (i = 0; i < 8; i++) {
        s32 o;
        if (!(k->clip_planes & (1u << i))) continue;
        o = ffg_out(g, IR_SEM_CLIPDIST, i);
        g->m->outputs[o].flags |= IR_IOF_SCALAR;
        ffg_op2(g, IR_OP_DP4, ffg_do(o, IR_MASK_X), ffg_t(v->ec), ffg_c(FFVS_C_CLIPPLANE + (s32)i));
    }
}

/* --------------------------------------------------------- point size */

static void gen_point(struct vsctx *v)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 op, t;
    if (!k->point_size) return;
    op = ffg_out(g, IR_SEM_PSIZE, 0);
    g->m->outputs[op].flags |= IR_IOF_SCALAR;
    t = ffg_temp(g);
    if (k->point_per_vertex) ffg_mov(g, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_i(ffg_in(g, IR_SEM_PSIZE, 0)), FFG_X));
    else ffg_mov(g, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_c(FFVS_C_POINT), FFG_X));
    if (k->point_scale && !k->xyzrhw) {
        /* size = Vh * size * sqrt(1 / (A + B*d + C*d^2)), d = |view position|;
         * OpenGL (gl_pos_w; GL 1.4 3.3): the distance of the eye point, the
         * eye coordinates divided by their w (eye_point), Vh the constant 1 */
        s32 d;
        if (k->gl_pos_w) {
            d = ffg_temp(g);
            length3(g, d, eye_point(v));
        } else {
            d = dist_eye(v);
        }
        ffg_op(g, IR_OP_MAD, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_c(FFVS_C_POINTSCALE), FFG_Z), ffg_rep(ffg_t(d), FFG_X),
               ffg_rep(ffg_c(FFVS_C_POINTSCALE), FFG_Y));
        ffg_op(g, IR_OP_MAD, ffg_dt(t, IR_MASK_Y), ffg_t(t), ffg_rep(ffg_t(d), FFG_X), ffg_rep(ffg_c(FFVS_C_POINTSCALE), FFG_X));
        ffg_op1(g, IR_OP_RSQ, ffg_dt(t, IR_MASK_Y), ffg_rep(ffg_t(t), FFG_Y));
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_t(t), FFG_Y));
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(FFVS_C_POINTSCALE), FFG_W));
    }
    ffg_op2(g, IR_OP_MAX, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(FFVS_C_POINT), FFG_Y));
    ffg_op2(g, IR_OP_MIN, ffg_do(op, IR_MASK_X), ffg_t(t), ffg_rep(ffg_c(FFVS_C_POINT), FFG_Z));
}

/* -------------------------------------------------- texture coordinates */

/* reflection of the eye ray I = normalize(V) about N: I - 2 (N.I) N (V:
 * eye_point) */
static void reflection(struct vsctx *v, s32 dst)
{
    struct ffg *g = &v->g;
    s32 t = ffg_temp(g);
    normalize3(g, dst, eye_point(v));
    if (v->n < 0) return;                     /* no normal: R = I */
    ffg_op2(g, IR_OP_DP3, ffg_dt(t, IR_MASK_X), ffg_t(v->n), ffg_t(dst));
    ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_l1(-2.0f));
    ffg_op(g, IR_OP_MAD, ffg_dt(dst, IR_MASK_XYZ), ffg_t(v->n), ffg_rep(ffg_t(t), FFG_X), ffg_t(dst));
}

static int gl_texgen_on(const struct ffvs_key *k, u32 i)
{
    return (k->tc_glgen[i][0] | k->tc_glgen[i][1] | k->tc_glgen[i][2] | k->tc_glgen[i][3]) != 0;
}

/* OpenGL's coordinate generation (ffvs_key.tc_glgen; GL 1.1 2.10.4,
 * ARB_texture_cube_map 3.8.6): a holds the source's n components; the
 * others become GL's (0, 0, 0, 1), then each generated component is
 * replaced. The sphere map is GL's: the eye looks down -z, so m = 2 |r +
 * (0, 0, 1)| (Direct3D's is r - (0, 0, 1), FFVS_TCG_SPHEREMAP) */
static void gl_texgen(struct vsctx *v, u32 i, s32 a, u32 n)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 sph = -1, refl = -1;
    u32 c;
    if (n < 3) ffg_mov(g, ffg_dt(a, IR_MASK_XYZ & ~((1u << n) - 1u)), ffg_l1(0.0f));
    if (n < 4) ffg_mov(g, ffg_dt(a, IR_MASK_W), ffg_l1(1.0f));
    for (c = 0; c < 4; c++) {
        u32 m = 1u << c;
        switch (k->tc_glgen[i][c]) {
        case FFVS_GLGEN_OBJECT:
            ffg_op2(g, IR_OP_DP4, ffg_dt(a, m), ffg_t(v->pos), ffg_c(FFVS_C_TEXGEN((s32)i) + (s32)c));
            break;
        case FFVS_GLGEN_EYE:
            ffg_op2(g, IR_OP_DP4, ffg_dt(a, m), ffg_t(v->ec), ffg_c(FFVS_C_TEXGEN((s32)i) + (s32)c));
            break;
        case FFVS_GLGEN_SPHERE:
            if (sph < 0) {
                s32 t = ffg_temp(g);
                sph = ffg_temp(g);
                reflection(v, sph);
                ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_XYZ), ffg_t(sph), ffg_l(0.0f, 0.0f, 1.0f, 0.0f));
                length3(g, t, ffg_t(t));
                ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_l1(2.0f));
                ffg_op1(g, IR_OP_RCP, ffg_dt(t, IR_MASK_X), ffg_t(t));
                ffg_op(g, IR_OP_MAD, ffg_dt(sph, IR_MASK_X | IR_MASK_Y), ffg_t(sph), ffg_rep(ffg_t(t), FFG_X),
                       ffg_l1(0.5f));
            }
            ffg_mov(g, ffg_dt(a, m), ffg_t(sph));
            break;
        case FFVS_GLGEN_REFLECTION:
            if (refl < 0) {
                refl = ffg_temp(g);
                reflection(v, refl);
            }
            ffg_mov(g, ffg_dt(a, m), ffg_t(refl));
            break;
        case FFVS_GLGEN_NORMAL:
            if (v->n >= 0) ffg_mov(g, ffg_dt(a, m), ffg_t(v->n));
            else ffg_mov(g, ffg_dt(a, m), ffg_l1(0.0f));
            break;
        default:
            break;
        }
    }
}

static void gen_texcoord(struct vsctx *v, u32 i)
{
    struct ffg *g = &v->g;
    const struct ffvs_key *k = v->k;
    s32 o = ffg_out(g, IR_SEM_TEXCOORD, i), a, r;
    u32 n, x = k->tc_xform[i];
    int glgen = gl_texgen_on(k, i);

    if (k->xyzrhw) {
        if (k->tc_dims[i]) {
            ffg_mov(g, ffg_do(o, IR_MASK_XYZW), ffg_i(ffg_in(g, IR_SEM_TEXCOORD, k->tc_src[i])));
            if (k->tc_proj[i])  /* the last coordinate into w, which the pixel stage divides by */
                ffg_mov(g, ffg_do(o, IR_MASK_W), ffg_rep(ffg_i(ffg_in(g, IR_SEM_TEXCOORD, k->tc_src[i])), k->tc_dims[i] - 1));
        } else {
            ffg_mov(g, ffg_do(o, IR_MASK_XYZW), ffg_l1(0.0f));
        }
        return;
    }
    /* a = the source vector, n = its component count */
    a = ffg_temp(g);
    switch (k->tc_gen[i]) {
    case FFVS_TCG_NORMAL:
        if (v->n >= 0) ffg_mov(g, ffg_dt(a, IR_MASK_XYZ), ffg_t(v->n));
        else ffg_mov(g, ffg_dt(a, IR_MASK_XYZ), ffg_l1(0.0f));
        n = 3;
        break;
    case FFVS_TCG_POSITION:
        ffg_mov(g, ffg_dt(a, IR_MASK_XYZ), ffg_t(v->ec));
        n = 3;
        break;
    case FFVS_TCG_REFLECTION:
        reflection(v, a);
        n = 3;
        break;
    case FFVS_TCG_SPHEREMAP: {
        /* m = 2 |R + (0, 0, -1)|; (u, v) = R.xy / m + 0.5 */
        s32 t = ffg_temp(g);
        reflection(v, a);
        ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_XYZ), ffg_t(a), ffg_l(0.0f, 0.0f, -1.0f, 0.0f));
        length3(g, t, ffg_t(t));
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_t(t), ffg_l1(2.0f));
        ffg_op1(g, IR_OP_RCP, ffg_dt(t, IR_MASK_X), ffg_t(t));
        ffg_op(g, IR_OP_MAD, ffg_dt(a, IR_MASK_X | IR_MASK_Y), ffg_t(a), ffg_rep(ffg_t(t), FFG_X), ffg_l1(0.5f));
        ffg_mov(g, ffg_dt(a, IR_MASK_Z), ffg_l1(0.0f));
        n = 3;
        break;
    }
    default:
        n = k->tc_dims[i];
        if (!n && !glgen) { ffg_mov(g, ffg_do(o, IR_MASK_XYZW), ffg_l1(0.0f)); return; }
        if (n) ffg_mov(g, ffg_dt(a, (1u << n) - 1u), ffg_i(ffg_in(g, IR_SEM_TEXCOORD, k->tc_src[i])));
        if (glgen) {
            gl_texgen(v, i, a, n);
            n = 4;
        }
        break;
    }
    r = ffg_temp(g);
    if (x) {
        /* texture matrix: missing components are (1, 0, 0, ...) after the last
         * one; components >= count are 0; PROJECTED copies component count-1
         * into w (Wine utils.c compute_texture_matrix and d3d9 visual.c
         * test_texture_transform_flags, measured on Windows) */
        if (n < 4) {
            ffg_mov(g, ffg_dt(a, 1u << n), ffg_l1(1.0f));
            if (n + 1 < 4) ffg_mov(g, ffg_dt(a, IR_MASK_XYZW & ~((2u << n) - 1u)), ffg_l1(0.0f));
        }
        mat_mul(g, r, x, ffg_t(a), FFVS_C_TEXMAT((s32)i), 0, 0, IR_OP_DP4);
        if (x < 4) ffg_mov(g, ffg_dt(r, IR_MASK_XYZW & ~((1u << x) - 1u)), ffg_l1(0.0f));
        if (k->tc_proj[i] && x < 4) ffg_mov(g, ffg_dt(r, IR_MASK_W), ffg_rep(ffg_t(r), x - 1));
    } else {
        /* no transform: the source components, the rest 0 (also w); PROJECTED
         * divides by the last source component */
        ffg_mov(g, ffg_dt(r, (1u << n) - 1u), ffg_t(a));
        if (n < 4) ffg_mov(g, ffg_dt(r, IR_MASK_XYZW & ~((1u << n) - 1u)), ffg_l1(0.0f));
        if (k->tc_proj[i] && n < 4) ffg_mov(g, ffg_dt(r, IR_MASK_W), ffg_rep(ffg_t(a), n - 1));
    }
    ffg_mov(g, ffg_do(o, IR_MASK_XYZW), ffg_t(r));
}

/* ---------------------------------------------------------------- API */

int sh_build_ffvs(const struct ffvs_key *k, struct sh_ir_module *m, struct sh_diag *diag)
{
    struct vsctx v;
    u32 i;
    int r;
    if (!k || !m) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffvs: NULL key or module");
    if (ir_module_init(m, SH_STAGE_VERTEX)) return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "ffvs: out of memory");
    if (k->version != FF_KEY_VERSION) {
        ir_module_fini(m);
        return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffvs: key version %u, expected %u", k->version, FF_KEY_VERSION);
    }
    if (k->blend_weights > 3 || k->fog > FFVS_FOG_DEPTH || k->blend_indexed > FFVS_BLENDIDX_COLOR ||
        k->fog_eye > FFVS_FOGEYE_COORD || (k->fog_eye && (k->fog != FFVS_FOG_DEPTH || k->xyzrhw)) ||
        k->gl_light > FFVS_GLL_ALL || (k->gl_light && (!k->lighting || k->xyzrhw)) ||
        ((k->gl_light & FFVS_GLL_TWOSIDE) && !(k->gl_light & FFVS_GLL_MODEL)) ||
        k->gl_back > FFVS_GLB_ALL || (k->gl_back && !(k->gl_light & FFVS_GLL_TWOSIDE)) ||
        ((k->gl_back & FFVS_GLB_SPECULAR) && !(k->gl_back & FFVS_GLB_SPEC)) ||
        ((k->gl_back & (FFVS_GLB_ALL & ~FFVS_GLB_SPEC)) && !k->has_diffuse) ||
        k->gl_pos_w > 1 || (k->gl_pos_w && k->xyzrhw) || k->gl_pad ||
        (u32)k->nlights_dir + k->nlights_point + k->nlights_spot > FF_MAX_LIGHTS) {
        ir_module_fini(m);
        return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffvs: key field out of range");
    }
    for (i = 0; i < FF_MAX_STAGES; i++) {
        u32 c, bad = 0;
        for (c = 0; c < 4; c++) {
            u32 gm = k->tc_glgen[i][c];
            /* OpenGL's modes: sphere map s, t; reflection and normal map s, t, r;
             * passthru stages of a transformed vertex only */
            if (gm > FFVS_GLGEN_NORMAL || (gm == FFVS_GLGEN_SPHERE && c > 1) || (gm > FFVS_GLGEN_SPHERE && c > 2) ||
                (gm && (k->xyzrhw || k->tc_gen[i] != FFVS_TCG_PASSTHRU)))
                bad = 1;
        }
        if (bad || k->tc_gen[i] > FFVS_TCG_SPHEREMAP || k->tc_dims[i] > 4 || k->tc_src[i] >= FF_MAX_STAGES ||
            (k->tc_xform[i] != 0 && (k->tc_xform[i] < 2 || k->tc_xform[i] > 4))) {
            ir_module_fini(m);
            return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffvs: texcoord %u key fields out of range", i);
        }
    }
    memset(&v, 0, sizeof v);
    v.g.m = m;
    v.k = k;
    v.ndist = -1;
    v.ecd = -1;
    v.n = -1;
    v.ec = -1;
    v.nrm = -1;
    m->source = IR_SRC_FFVS;

    if (k->xyzrhw) {
        gen_rhw_position(&v);
        gen_colours(&v);
        if (k->fog == FFVS_FOG_DEPTH) {
            /* table fog for XYZRHW: screen z, or w = 1/rhw (Wine test_fog) */
            s32 of = ffg_out(&v.g, IR_SEM_FOG, 0), t = ffg_temp(&v.g), in = ffg_in(&v.g, IR_SEM_POSITIONT, 0);
            m->outputs[of].flags |= IR_IOF_SCALAR;
            ffg_op2(&v.g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_i(in), FFG_Z), ffg_rep(ffg_c(FFVS_C_FOGSEL), FFG_X));
            ffg_op(&v.g, IR_OP_MAD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(v.clip), FFG_W), ffg_rep(ffg_c(FFVS_C_FOGSEL), FFG_Y), ffg_t(t));
            ffg_mov(&v.g, ffg_do(of, IR_MASK_X), ffg_abs(ffg_rep(ffg_t(t), FFG_X)));
        } else if (k->fog != FFVS_FOG_NONE) {
            /* pre-transformed vertices never get vertex fog: the fog factor is
             * the specular alpha (Wine d3d9 visual.c test_fog / fog_test) */
            s32 of = ffg_out(&v.g, IR_SEM_FOG, 0);
            m->outputs[of].flags |= IR_IOF_SCALAR;
            if (k->has_specular) ffg_sat(&v.g, ffg_do(of, IR_MASK_X), ffg_rep(ffg_i(ffg_in(&v.g, IR_SEM_COLOR, 1)), FFG_W));
            else ffg_mov(&v.g, ffg_do(of, IR_MASK_X), ffg_l1(0.0f));
        }
    } else {
        gen_transform(&v);
        gen_colours(&v);
        gen_fog(&v);
        gen_clip(&v);
    }
    gen_point(&v);
    for (i = 0; i < FF_MAX_STAGES; i++)
        if (k->tc_out_mask & (1u << i)) gen_texcoord(&v, i);

    if (v.g.err) {
        ir_module_fini(m);
        return v.g.err == 1 ? sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "ffvs: out of memory")
                            : sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "ffvs: temp or I/O limit");
    }
    ir_compute_usage(m);
    /* the indexed-blending palette is read relatively up to the last matrix */
    if (k->blend_indexed != FFVS_BLENDIDX_NONE) m->const_rel_range = FFVS_CONST_COUNT;
    r = ir_validate(m, diag);
    if (r) { ir_module_fini(m); return r; }
    return SH_OK;
}
