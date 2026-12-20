/* SPDX-License-Identifier: MIT */
/*
 * ffps.c - fixed-function pixel program generator: struct ffps_key -> IR
 * module. The D3D texture-stage cascade (up to 8 stages, every D3DTOP_*),
 * specular add, fog, the 16-bpp dither (dither.c), transparency
 * antialiasing's sharpened alpha (a2c.c) and the colour key's
 * discard. Alpha test, blending and depth stay in hardware.
 *
 * Formulas: D3D9 SDK "D3DTEXTUREOP" and "Texture Blending" pages (as
 * documented, not in the repo), cross-read with Wine's FFP fragment
 * generator (dlls/wined3d/glsl_shader.c shader_glsl_ffp_fragment_op) and
 * checked against Windows results recorded in Wine's d3d9 visual tests
 * (texop_test, fixed_function_bumpmap_test; tests/test_ff.c ports them).
 * design.md lists every formula and the points where references disagree.
 * No code is taken from Wine.
 *
 * Every stage result is saturated to [0, 1] (the fixed-function pipeline
 * is fixed point); texture samples are not.
 *
 * Portable C99 subset (CLAUDE.md rule 2).
 */
#include "shader.h"
#include "frontend/keys.h"
#include "frontend/ffconst.h"
#include "frontend/ffgen.h"

struct psctx {
    struct ffg g;
    const struct ffps_key *k;
    s32 diffuse, specular;          /* input slots, -1 until used */
    s32 cur, temp;                  /* temps */
    s32 tex[FF_MAX_STAGES];         /* temps holding the sampled texture, -1 none */
};

static struct ir_src in_diffuse(struct psctx *p)
{
    if (p->diffuse < 0) p->diffuse = ffg_in(&p->g, IR_SEM_COLOR, 0);
    return ffg_i(p->diffuse);
}

static struct ir_src in_specular(struct psctx *p)
{
    if (p->specular < 0) p->specular = ffg_in(&p->g, IR_SEM_COLOR, 1);
    return ffg_i(p->specular);
}

static struct ir_src texval(struct psctx *p, u32 stage)
{
    if (stage < FF_MAX_STAGES && p->tex[stage] >= 0) return ffg_t(p->tex[stage]);
    return ffg_l(0.0f, 0.0f, 0.0f, 1.0f);       /* nothing bound: D3D samples (0, 0, 0, 1) */
}

/* D3DTA_* argument of stage i as an operand (may carry the COMP modifier) */
static struct ir_src arg(struct psctx *p, u32 i, u32 a)
{
    struct ir_src s;
    switch (a & FF_D3DTA_SELECTMASK) {
    case FF_D3DTA_DIFFUSE:  s = in_diffuse(p); break;
    case FF_D3DTA_TEXTURE:  s = texval(p, i); break;
    case FF_D3DTA_TFACTOR:  s = ffg_c(FFPS_C_TFACTOR); break;
    case FF_D3DTA_SPECULAR: s = in_specular(p); break;
    case FF_D3DTA_TEMP:     s = ffg_t(p->temp); break;
    case FF_D3DTA_CONSTANT: s = ffg_c(FFPS_C_TSSCONST((s32)i)); break;
    case FF_TA_GL_ZERO:     /* OpenGL's (keys.h): 0, its complement 1 */
        return ffg_l1(a & FF_D3DTA_COMPLEMENT ? 1.0f : 0.0f);
    case FF_D3DTA_CURRENT:  s = ffg_t(p->cur); break;
    default:                /* OpenGL's FF_TA_GL_TEX0 + n: stage n's texture */
        s = texval(p, (a & FF_D3DTA_SELECTMASK) - FF_TA_GL_TEX0);
        break;
    }
    if (a & FF_D3DTA_ALPHAREPLICATE) s = ffg_rep(s, FFG_W);
    if (a & FF_D3DTA_COMPLEMENT) s.mod = IR_SMOD_COMP;
    return s;
}

/* an operand without modifier, so the op may apply its own */
static struct ir_src plain(struct psctx *p, struct ir_src s)
{
    s32 t;
    if (s.mod == IR_SMOD_NONE && !s.neg && !s.abs) return s;
    t = ffg_temp(&p->g);
    ffg_mov(&p->g, ffg_dt(t, IR_MASK_XYZW), s);
    return ffg_t(t);
}

/*
 * One D3DTOP into res (mask .xyz for colour, .w for alpha). a0..a2 are
 * the evaluated arguments. Every result is saturated, after `shift` more
 * doublings (OpenGL's RGB and alpha scale, keys.h cshift; 0: Direct3D).
 */
static void top(struct psctx *p, u32 i, u32 op, u32 mask, s32 res,
                struct ir_src a0, struct ir_src a1, struct ir_src a2, struct ir_src a3, u32 shift)
{
    struct ffg *g = &p->g;
    struct ir_dst d = ffg_dt(res, mask);
    struct ir_inst *in = NULL;
    d.sat = 1;
    switch (op) {
    case FF_D3DTOP_SELECTARG1: in = ffg_op1(g, IR_OP_MOV, d, a1); break;
    case FF_D3DTOP_SELECTARG2: in = ffg_op1(g, IR_OP_MOV, d, a2); break;
    case FF_D3DTOP_MODULATE:   in = ffg_op2(g, IR_OP_MUL, d, a1, a2); break;
    case FF_D3DTOP_MODULATE2X: in = ffg_op2(g, IR_OP_MUL, d, a1, a2); in->dst.shift = 1; break;
    case FF_D3DTOP_MODULATE4X: in = ffg_op2(g, IR_OP_MUL, d, a1, a2); in->dst.shift = 2; break;
    case FF_D3DTOP_ADD:        in = ffg_op2(g, IR_OP_ADD, d, a1, a2); break;
    case FF_D3DTOP_ADDSIGNED:
    case FF_D3DTOP_ADDSIGNED2X: {
        /* a1 + a2 - 0.5, x2 for ADDSIGNED2X */
        s32 t = ffg_temp(g);
        ffg_op2(g, IR_OP_ADD, ffg_dt(t, mask), a1, a2);
        in = ffg_op2(g, IR_OP_ADD, d, ffg_t(t), ffg_l1(-0.5f));
        if (op == FF_D3DTOP_ADDSIGNED2X) in->dst.shift = 1;
        break;
    }
    case FF_D3DTOP_SUBTRACT:   in = ffg_op2(g, IR_OP_ADD, d, a1, ffg_neg(a2)); break;
    case FF_D3DTOP_ADDSMOOTH:  /* a1 + a2 - a1*a2 = a2 * (1 - a1) + a1 */
        a1 = plain(p, a1);
        in = ffg_op(g, IR_OP_MAD, d, a2, ffg_comp(a1), a1);
        break;
    case FF_D3DTOP_BLENDDIFFUSEALPHA:   /* a1 * alpha + a2 * (1 - alpha) */
        in = ffg_op(g, IR_OP_LRP, d, ffg_rep(in_diffuse(p), FFG_W), a1, a2); break;
    case FF_D3DTOP_BLENDTEXTUREALPHA:
        in = ffg_op(g, IR_OP_LRP, d, ffg_rep(texval(p, i), FFG_W), a1, a2); break;
    case FF_D3DTOP_BLENDFACTORALPHA:
        in = ffg_op(g, IR_OP_LRP, d, ffg_rep(ffg_c(FFPS_C_TFACTOR), FFG_W), a1, a2); break;
    case FF_D3DTOP_BLENDCURRENTALPHA:
        in = ffg_op(g, IR_OP_LRP, d, ffg_rep(ffg_t(p->cur), FFG_W), a1, a2); break;
    case FF_D3DTOP_BLENDTEXTUREALPHAPM: /* a1 + a2 * (1 - texture alpha) */
        in = ffg_op(g, IR_OP_MAD, d, a2, ffg_comp(ffg_rep(plain(p, texval(p, i)), FFG_W)), a1); break;
    case FF_D3DTOP_PREMODULATE:         /* a1 * texture of the next stage (design.md "Interpretations") */
        in = ffg_op2(g, IR_OP_MUL, d, a1, texval(p, i + 1)); break;
    case FF_D3DTOP_MODULATEALPHA_ADDCOLOR:    /* a1 + a1.a * a2 */
        in = ffg_op(g, IR_OP_MAD, d, a2, ffg_rep(a1, FFG_W), a1); break;
    case FF_D3DTOP_MODULATECOLOR_ADDALPHA:    /* a1 * a2 + a1.a */
        in = ffg_op(g, IR_OP_MAD, d, a1, a2, ffg_rep(a1, FFG_W)); break;
    case FF_D3DTOP_MODULATEINVALPHA_ADDCOLOR: /* (1 - a1.a) * a2 + a1 */
        a1 = plain(p, a1);
        in = ffg_op(g, IR_OP_MAD, d, a2, ffg_comp(ffg_rep(a1, FFG_W)), a1); break;
    case FF_D3DTOP_MODULATEINVCOLOR_ADDALPHA: /* (1 - a1) * a2 + a1.a */
        a1 = plain(p, a1);
        in = ffg_op(g, IR_OP_MAD, d, ffg_comp(a1), a2, ffg_rep(a1, FFG_W)); break;
    case FF_D3DTOP_DOTPRODUCT3:               /* sat(4 * dot(a1 - .5, a2 - .5)), replicated */
    case FF_TOP_GL_DOT3RGB: {                 /* OpenGL's GL_DOT3_RGB: the same, the colour only (keys.h) */
        struct ir_src b1 = plain(p, a1), b2 = plain(p, a2);
        b1.mod = IR_SMOD_BX2; b2.mod = IR_SMOD_BX2;
        in = ffg_op2(g, IR_OP_DP3, d, b1, b2);
        break;
    }
    case FF_D3DTOP_MULTIPLYADD: in = ffg_op(g, IR_OP_MAD, d, a1, a2, a0); break;   /* a1 * a2 + a0 */
    case FF_D3DTOP_LERP:        in = ffg_op(g, IR_OP_LRP, d, a0, a1, a2); break;   /* a0 * a1 + (1 - a0) * a2 */
    case FF_TOP_GL_ADD4:
    case FF_TOP_GL_ADD4SIGNED: {        /* OpenGL's: a0 * a1 + a2 * a3 (- 0.5) */
        s32 t = ffg_temp(g);
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, mask), a0, a1);
        if (op == FF_TOP_GL_ADD4) {
            in = ffg_op(g, IR_OP_MAD, d, a2, a3, ffg_t(t));
        } else {
            ffg_op(g, IR_OP_MAD, ffg_dt(t, mask), a2, a3, ffg_t(t));
            in = ffg_op2(g, IR_OP_ADD, d, ffg_t(t), ffg_l1(-0.5f));
        }
        break;
    }
    default:
        break;      /* DISABLE, BUMPENVMAP(LUMINANCE): no result */
    }
    if (in && shift) in->dst.shift = (s8)(in->dst.shift + (s8)shift);
}

static void sample(struct psctx *p, u32 i)
{
    struct ffg *g = &p->g;
    const struct ffps_stage *st = &p->k->st[i];
    s32 tc = ffg_in(g, IR_SEM_TEXCOORD, i), t = ffg_temp(g);
    struct ir_src coord = ffg_i(tc);
    struct ir_inst *in;

    if (st->bump && i > 0) {
        /* (du, dv) of the previous stage's texture through its bump matrix:
         * u += du*M00 + dv*M10, v += du*M01 + dv*M11 (be = M00, M01, M10, M11).
         * Projected: only the interpolated coordinate is divided, so the
         * offset is pre-multiplied by w (Wine glsl_shader.c). */
        s32 c = ffg_temp(g), off = ffg_temp(g);
        struct ir_src prev = texval(p, i - 1);
        struct ir_src be = ir_src_reg(IR_FILE_BUMPENV, (s32)(2 * (i - 1)));
        ffg_op2(g, IR_OP_MUL, ffg_dt(off, IR_MASK_X | IR_MASK_Y), ffg_rep(prev, FFG_X), be);
        ffg_op(g, IR_OP_MAD, ffg_dt(off, IR_MASK_X | IR_MASK_Y), ffg_rep(prev, FFG_Y), ffg_swz(be, FFG_Z, FFG_W, FFG_Z, FFG_W), ffg_t(off));
        if (st->proj) {
            ffg_op(g, IR_OP_MAD, ffg_dt(c, IR_MASK_X | IR_MASK_Y), ffg_t(off), ffg_rep(coord, FFG_W), coord);
        } else {
            ffg_op2(g, IR_OP_ADD, ffg_dt(c, IR_MASK_X | IR_MASK_Y), ffg_t(off), coord);
        }
        ffg_mov(g, ffg_dt(c, IR_MASK_Z | IR_MASK_W), coord);
        coord = ffg_t(c);
    }
    if (st->shadow) {
        /* OpenGL 1.4 3.8.14: the reference R is r clamped to [0, 1]; the
         * division by q is the program's, since the lookup has the reference
         * where a projected one has q (ir/design.md 6; the card compares the
         * reference as it is: docs/hw/3d.md "Depth compare") */
        s32 c = ffg_temp(g);
        if (st->proj) {
            s32 q = ffg_temp(g);
            ffg_op1(g, IR_OP_RCP, ffg_dt(q, IR_MASK_X), ffg_rep(coord, FFG_W));
            ffg_op2(g, IR_OP_MUL, ffg_dt(c, IR_MASK_X | IR_MASK_Y), coord, ffg_rep(ffg_t(q), FFG_X));
            ffg_op2(g, IR_OP_MUL, ffg_dt(c, IR_MASK_Z), coord, ffg_rep(ffg_t(q), FFG_X))->dst.sat = 1;
        } else {
            ffg_mov(g, ffg_dt(c, IR_MASK_X | IR_MASK_Y), coord);
            ffg_sat(g, ffg_dt(c, IR_MASK_Z), coord);
        }
        coord = ffg_t(c);
    }
    in = ffg_op1(g, IR_OP_TEX, ffg_dt(t, IR_MASK_XYZW), coord);
    in->sampler = (u8)i;
    in->tex_target = st->tex;
    if (st->shadow) in->flags |= IR_INSTF_TEX_SHADOW;
    else if (st->proj) in->flags |= IR_INSTF_TEX_PROJ;
    g->m->sampler_target[i] = st->tex;
    g->m->sampler_mask |= 1u << i;
    if (st->bump == FFPS_BUMP_LUM && i > 0) {
        /* luminance: texture *= sat(L * LSCALE + LOFFSET), L = previous .z; the
         * factor is clamped (Windows result in Wine fixed_function_bumpmap_test) */
        s32 f = ffg_temp(g);
        struct ir_src be1 = ir_src_reg(IR_FILE_BUMPENV, (s32)(2 * (i - 1) + 1));
        ffg_op(g, IR_OP_MAD, ffg_dt(f, IR_MASK_X), ffg_rep(texval(p, i - 1), FFG_Z), ffg_rep(be1, FFG_X),
               ffg_rep(be1, FFG_Y))->dst.sat = 1;
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_XYZW), ffg_t(t), ffg_rep(ffg_t(f), FFG_X));
    }
    p->tex[i] = t;
}

int sh_build_ffps(const struct ffps_key *k, struct sh_ir_module *m, struct sh_diag *diag)
{
    struct psctx p;
    struct ffg *g;
    u32 i, uses_temp = 0;
    s32 res, oc;
    int r;

    if (!k || !m) return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffps: NULL key or module");
    if (ir_module_init(m, SH_STAGE_PIXEL)) return sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "ffps: out of memory");
    if (k->version != FF_KEY_VERSION || k->nstages > FF_MAX_STAGES || k->fog > FFPS_FOG_EXP2 || k->fog_pos > 1 ||
        (k->fog_pos && k->fog < FFPS_FOG_LINEAR) || k->fog_abs > 1 || (k->fog_abs && (k->fog < FFPS_FOG_LINEAR || k->fog_pos)) ||
        k->dither > FFPS_DITHER_444 || k->ckey > 1 || (!k->a2c && k->a2c_ref) || k->depth16 > FFPS_DEPTH16_CEIL ||
        (k->ckey && (!k->nstages || !k->st[0].tex))) {
        ir_module_fini(m);
        return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffps: bad key (version %u, %u stages, fog %u)",
                           k->version, k->nstages, k->fog);
    }
    for (i = 0; i < k->nstages; i++) {
        const struct ffps_stage *st = &k->st[i];
        if (st->cop < FF_D3DTOP_SELECTARG1 || st->cop > FF_TOP_LAST || st->aop > FF_TOP_LAST ||
            st->tex >= IR_TEX_COUNT || st->tex == IR_TEX_1D || st->bump > FFPS_BUMP_LUM || st->cshift > 2 ||
            st->ashift > 2 || st->shadow > 1 || (st->shadow && (st->tex != IR_TEX_2D || st->bump))) {
            ir_module_fini(m);
            return sh_diag_set(diag, SH_ERR_ARG, ~0u, "ffps: stage %u key fields out of range", i);
        }
        if ((st->carg0 & 15) == FF_D3DTA_TEMP || (st->carg1 & 15) == FF_D3DTA_TEMP || (st->carg2 & 15) == FF_D3DTA_TEMP ||
            (st->aarg0 & 15) == FF_D3DTA_TEMP || (st->aarg1 & 15) == FF_D3DTA_TEMP || (st->aarg2 & 15) == FF_D3DTA_TEMP ||
            st->result_temp)
            uses_temp = 1;
    }

    memset(&p, 0, sizeof p);
    g = &p.g;
    g->m = m;
    p.k = k;
    p.diffuse = p.specular = -1;
    for (i = 0; i < FF_MAX_STAGES; i++) p.tex[i] = -1;
    m->source = IR_SRC_FFPS;

    /* current = diffuse; temp = 0 (D3D9 docs, D3DTA_TEMP) */
    p.cur = ffg_temp(g);
    ffg_mov(g, ffg_dt(p.cur, IR_MASK_XYZW), in_diffuse(&p));
    p.temp = ffg_temp(g);
    if (uses_temp) ffg_mov(g, ffg_dt(p.temp, IR_MASK_XYZW), ffg_l1(0.0f));

    for (i = 0; i < k->nstages; i++)
        if (k->st[i].tex) sample(&p, i);

    /* colour keying (design.md "Colour keying"): stage 0's sample in the key's
     * range in every channel (ffconst.h FFPS_C_CKEY_LO / HI) discards the
     * pixel: m = the smallest of t - lo and hi - t over the four channels
     * is > 0 only when all four are inside, and kil(-m) fires then (the
     * bounds are half a step off any texel value, so no sample is on one) */
    if (k->ckey && p.tex[0] >= 0) {
        s32 a = ffg_temp(g), b = ffg_temp(g);
        ffg_op2(g, IR_OP_ADD, ffg_dt(a, IR_MASK_XYZW), ffg_t(p.tex[0]), ffg_neg(ffg_c(FFPS_C_CKEY_LO)));
        ffg_op2(g, IR_OP_ADD, ffg_dt(b, IR_MASK_XYZW), ffg_c(FFPS_C_CKEY_HI), ffg_neg(ffg_t(p.tex[0])));
        ffg_op2(g, IR_OP_MIN, ffg_dt(a, IR_MASK_XYZW), ffg_t(a), ffg_t(b));
        ffg_op2(g, IR_OP_MIN, ffg_dt(a, IR_MASK_X | IR_MASK_Y), ffg_t(a), ffg_swz(ffg_t(a), FFG_Z, FFG_W, FFG_Z, FFG_W));
        ffg_op2(g, IR_OP_MIN, ffg_dt(a, IR_MASK_X), ffg_t(a), ffg_rep(ffg_t(a), FFG_Y));
        ffg_op1(g, IR_OP_KIL, ffg_dt(a, IR_MASK_XYZW), ffg_neg(ffg_rep(ffg_t(a), FFG_X)));
    }

    res = ffg_temp(g);
    for (i = 0; i < k->nstages; i++) {
        const struct ffps_stage *st = &k->st[i];
        s32 dst = st->result_temp ? p.temp : p.cur;
        if (st->cop == FF_D3DTOP_BUMPENVMAP || st->cop == FF_D3DTOP_BUMPENVMAPLUMINANCE)
            continue;           /* only perturbs the next stage's coordinates */
        /* both ops read the stage inputs before the stage writes its result */
        top(&p, i, st->cop, IR_MASK_XYZ, res, arg(&p, i, st->carg0), arg(&p, i, st->carg1), arg(&p, i, st->carg2),
            arg(&p, i, st->carg3), st->cshift);
        if (st->aop)
            top(&p, i, st->aop, IR_MASK_W, res, arg(&p, i, st->aarg0), arg(&p, i, st->aarg1), arg(&p, i, st->aarg2),
                arg(&p, i, st->aarg3), st->ashift);
        ffg_mov(g, ffg_dt(dst, st->aop ? IR_MASK_XYZW : IR_MASK_XYZ), ffg_t(res));
    }

    oc = ffg_out(g, IR_SEM_COLOR, 0);
    if (k->specular_add)
        ffg_op2(g, IR_OP_ADD, ffg_dt(p.cur, IR_MASK_XYZ), ffg_t(p.cur), in_specular(&p))->dst.sat = 1;
    if (k->fog != FFPS_FOG_NONE) {
        /* the fog stage (fog.c): the factor from FOG0 / COLOR1.w, or
         * table fog of FOG0's depth (OpenGL's eye z: its absolute value,
         * fog_abs), or behind an application vertex shader (fog_pos) of
         * the fragment position through c[FOGSEL] */
        struct ffg_fog fc;
        fc.color = ffg_c(FFPS_C_FOGCOLOR);
        fc.param = ffg_c(FFPS_C_FOG);
        fc.sel = ffg_c(FFPS_C_FOGSEL);
        fc.depth_pos = k->fog_pos != 0;
        fc.depth_abs = k->fog_abs != 0;
        if (k->fog == FFPS_FOG_SPECALPHA) in_specular(&p);    /* the slot the key builder expects */
        ffg_fog(g, k->fog, &fc, p.cur);
    }
    /* last, as the ROP's conversion would be: the 16-bpp dither */
    if (k->dither != FFPS_DITHER_NONE) ffg_dither(g, k->dither, p.cur);
    /* transparency antialiasing's sharpened alpha, the alpha's last step (a2c.c) */
    if (k->a2c != SH_PS_A2C_NONE) ffg_a2c(g, k->a2c, k->a2c_ref, p.cur);
    ffg_mov(g, ffg_do(oc, IR_MASK_XYZW), ffg_t(p.cur));
    /* a 16-bit Z buffer's depth (the key's depth16): the fragment's window
     * z on the grid of 2^-FFPS_DEPTH16_BITS, which the depth test then
     * compares and the Z buffer stores. FFPS_DEPTH16_NEAREST rounds to
     * the nearest grid value, FFPS_DEPTH16_FLOOR down and
     * FFPS_DEPTH16_CEIL up. Every operation is exact in float but the
     * rounding itself; saturated (design.md section 5) */
    if (k->depth16) {
        s32 ps = ffg_in(g, IR_SEM_POSITION, 0), t = ffg_temp(g), od = ffg_out(g, IR_SEM_DEPTH, 0);
        const float grid = (float)(1ul << FFPS_DEPTH16_BITS);
        float sc = k->depth16 == FFPS_DEPTH16_CEIL ? -grid : grid;
        m->outputs[od].flags |= IR_IOF_SCALAR;
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_i(ps), FFG_Z), ffg_l1(sc));
        if (k->depth16 == FFPS_DEPTH16_NEAREST)
            ffg_op2(g, IR_OP_ADD, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X), ffg_l1(0.5f));
        ffg_op1(g, IR_OP_FLR, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X));
        ffg_op2(g, IR_OP_MUL, ffg_dt(t, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X), ffg_l1(1.0f / sc));
        ffg_sat(g, ffg_do(od, IR_MASK_X), ffg_rep(ffg_t(t), FFG_X));
    }

    if (g->err) {
        ir_module_fini(m);
        return g->err == 1 ? sh_diag_set(diag, SH_ERR_NOMEM, ~0u, "ffps: out of memory")
                           : sh_diag_set(diag, SH_ERR_LIMIT, ~0u, "ffps: temp or I/O limit");
    }
    /* flat shading (the key's `flat`): the colours as flat inputs */
    if (k->flat) {
        u32 q;
        for (q = 0; q < m->ninput; q++)
            if (m->inputs[q].usage == IR_SEM_COLOR && m->inputs[q].usage_index < 2) m->inputs[q].flags |= IR_IOF_FLAT;
    }
    ir_compute_usage(m);
    r = ir_validate(m, diag);
    if (r) { ir_module_fini(m); return r; }
    return SH_OK;
}
