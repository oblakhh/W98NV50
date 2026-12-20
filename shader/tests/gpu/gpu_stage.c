/* SPDX-License-Identifier: MIT */
/*
 * gpu_stage.c - see gpu_stage.h.
 *
 * Pixel programs: an IR-built vertex program outputs each input of the
 * program under test from a vertex constant, so the value is the same at
 * all three vertices and interpolation (w = 1) keeps it; the triangle
 * covers an 8x8 RGBA32F target per colour output, cleared to a marker so a
 * discarded pixel shows; programs that write depth get a Z32_FLOAT zeta
 * buffer (and block-linear colour targets). Every covered pixel must read
 * the same. A sampler the program uses without a texture gets the
 * interpreter's missing texture, (0, 0, 0, 1).
 *
 * Vertex programs: one point of size 2; the result map takes HPOS from the
 * constant entries (0x41 0x41 0x40 0x41: x = y = 1, z = 0, w = 1), so the
 * point covers pixels (0,0)-(1,1) whatever the program computes, and points
 * the flat input of a pass-through pixel program (one colour output: the
 * backend has one so far) at the program's o[] words, 4 per draw, so every
 * written output word, position included, is read back.
 *
 * Results are compared with the interpreter (the exit criterion) and with
 * the ISA simulator in the card's mode (MUL_ZERO_WINS, G92 saturate, w = 1,
 * linear filter weights rounded to 1/256 as the texture unit does): bit
 * for bit (sim_exact), and within the tolerance for the verdict SIMDIFF (a
 * documented hardware behaviour explains the difference from the
 * interpreter; the order of the texture unit's blend arithmetic is not
 * known, so a filtered texel may be an ulp off the simulator's).
 */
#include "gpu_stage.h"
#include "backend/nv50/sim/sim.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "g3d.h"
#include "pb_nv50.h"
#include <stdio.h>
#include <string.h>

#define RT_W      8
#define RT_H      8
#define MARKER    (-12345.0f)
#define NTEX      16

static struct gpu3d *gpu;
static const float marker[4] = { MARKER, MARKER, MARKER, MARKER };
static int zero_wins = 1;

void (*gpu_stage_patch)(struct sh_program *p);
void (*gpu_stage_pre_constants)(struct gpu3d *g);

void gpu_stage_init(struct gpu3d *g)
{
    gpu = g;
}

void gpu_stage_zero_wins(int on)
{
    zero_wins = on;
    gpu3d_isa_flags(gpu, on ? NV50_3D_ISA_FLAGS_MUL_ZERO_WINS : 0);
}

static void sim_result(struct gpu_stage_result *r, int ret, const struct nv50_sim_io *sio, const char *err)
{
    r->sim_ran = ret == 0;
    memcpy(r->sim_out, sio->outputs, sizeof r->sim_out);
    snprintf(r->sim_err, sizeof r->sim_err, "%s", ret ? err : "");
}

static u32 fbits(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static void verdict(struct gpu_stage_result *r, int v, const char *fmt, const char *a)
{
    r->verdict = v;
    snprintf(r->why, sizeof r->why, fmt, a ? a : "");
}

/* o = position input 0 (window pixels), one output per fragment input i
 * with its semantic, = c(i); built as IR, so colours are not saturated as
 * vs_1_x / vs_2_x colour outputs would be */
static int make_vp(const struct sh_program *fp, struct sh_program *vp, char *why, size_t whylen)
{
    struct sh_ir_module vm;
    struct sh_diag d;
    struct ir_inst *in;
    s32 ip, op;
    u32 i;
    int r;
    if (ir_module_init(&vm, SH_STAGE_VERTEX)) { snprintf(why, whylen, "out of memory"); return 1; }
    ip = ir_input_slot(&vm, IR_SEM_POSITION, 0);
    op = ir_output_slot(&vm, IR_SEM_POSITION, 0);
    in = ir_emit(&vm, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, op, 0xf);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, ip);
    for (i = 0; i < fp->nv50.ninput; i++) {
        u32 sem = fp->nv50.in[i].sem, mask = 0xf;
        if (sem == IR_SEM_POSITION) continue;      /* the rasteriser's, from HPOS (run_pixel sets it) */
        if (sem == IR_SEM_VPOS || sem == IR_SEM_VFACE) {
            snprintf(why, whylen, "fragment input %s", ir_semantic_name(sem));
            ir_module_fini(&vm);
            return 1;
        }
        op = ir_output_slot(&vm, sem, fp->nv50.in[i].sem_index);
        if (sem == IR_SEM_FOG || sem == IR_SEM_PSIZE) {
            vm.outputs[op].flags |= IR_IOF_SCALAR;
            mask = IR_MASK_X;
        }
        in = ir_emit(&vm, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, op, mask);
        in->src[0] = ir_src_reg(IR_FILE_CONST, (s32)i);
    }
    ir_compute_usage(&vm);
    r = ir_validate(&vm, &d);
    if (!r) r = sh_nv50_compile(&vm, vp, &d);
    if (r) snprintf(why, whylen, "generated vertex program: %s", d.msg);
    ir_module_fini(&vm);
    return r ? 1 : 0;
}

/* textures of every sampler the program reads: iio's, or the
 * interpreter's missing texture (sampler.c sh_tex_sample) */
static int bind_textures(const struct sh_program *fp, const struct sh_interp_io *iio, struct gpu_stage_result *r)
{
    static const float none[6][4] = { { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 },
                                     { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    char why[256];
    u32 k;
    for (k = 0; k < NTEX; k++) {
        const struct sh_texture *t = iio->tex[k];
        struct sh_texture nt;
        if (!(fp->nv50.sampler_mask & (1u << k))) continue;
        if (!t || !t->texels || !t->width || !t->height) {
            memset(&nt, 0, sizeof nt);
            nt.target = fp->nv50.sampler_target[k] == IR_TEX_CUBE ? IR_TEX_CUBE : IR_TEX_2D;
            nt.width = nt.height = nt.depth = 1;
            nt.texels = &none[0][0];
            nt.address[0] = nt.address[1] = nt.address[2] = SH_ADDR_CLAMP;
            t = &nt;
        }
        if (gpu3d_texture(gpu, k, t, why, sizeof why)) {
            verdict(r, GPU_SKIP, "%s", why);
            return 1;
        }
    }
    return 0;
}

static void sim_io(struct nv50_sim_io *sio, const struct sh_interp_io *iio)
{
    u32 k;
    memset(sio, 0, sizeof *sio);
    for (k = 0; k < IR_MAX_IO && k < 32; k++) memcpy(sio->inputs[k], iio->inputs[k], 16);
    sio->consts = iio->fconst;
    sio->nconst = iio->nfconst;
    memcpy(sio->bumpenv, iio->bumpenv, sizeof sio->bumpenv);
    for (k = 0; k < NTEX; k++) sio->tex[k] = iio->tex[k];
    sio->w = 1.0f;
    sio->zero_wins = zero_wins;
    sio->tex_weight_bits = 8;    /* measured: shader-gpu filter, sampler.c weight() */
}

static void run_pixel(const struct sh_ir_module *m, const struct sh_interp_io *iio, float tol, struct gpu_stage_result *r)
{
    static float vcb[64][4], fcb[4096][4], acb[IR_MAX_AUX][4];
    struct sh_program fp, vp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d_vertex v[3];
    struct nv50_sim_io sio;
    char why[256], err[256];
    u32 k, c, i, nrt = 0, x, y;
    int interp_ok = 1, depth = 0, sim_close, zclamp = 0;

    memset(&vp, 0, sizeof vp);
    for (k = 0; k < m->noutput; k++)
        if (m->outputs[k].usage == IR_SEM_DEPTH) depth = 1;
    if (sh_nv50_compile(m, &fp, &d)) { verdict(r, GPU_SKIP, "the backend does not translate it: %s", d.msg); return; }
    if (gpu_stage_patch) gpu_stage_patch(&fp);
    if (bind_textures(&fp, iio, r)) goto out;
    if (make_vp(&fp, &vp, why, sizeof why)) { verdict(r, GPU_FAIL, "%s", why); goto out; }
    if (sh_nv50_link(&vp, &fp, &lk, &d)) { verdict(r, GPU_FAIL, "link: %s", d.msg); goto out; }
    for (k = 0; k < m->noutput; k++)
        if (m->outputs[k].usage == IR_SEM_COLOR && m->outputs[k].usage_index + 1u > nrt) nrt = m->outputs[k].usage_index + 1u;
    if (nrt == 0) nrt = 1;
    if (nrt > GPU3D_MAX_RT) { verdict(r, GPU_SKIP, "more than 4 colour outputs%s", NULL); goto out; }

    /* vertex constants: the fragment inputs; fragment c0 / c1 per contract */
    memset(vcb, 0, sizeof vcb);
    for (i = 0; i < fp.nv50.ninput && i < 64; i++) memcpy(vcb[i], iio->inputs[fp.nv50.in[i].ir_slot], 16);
    memset(fcb, 0, sizeof fcb);
    sh_nv50_build_user_cb(&fp, iio->fconst, iio->nfconst, fcb, 4096);
    gpu3d_targets(gpu, nrt, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, depth ? GPU3D_ZETA : 0);
    gpu3d_clear(gpu, marker);
    gpu3d_clear_depth(gpu, 0.1234567f);
    if (gpu3d_programs(gpu, &vp, &fp, &lk)) { verdict(r, GPU_FAIL, "program upload%s", NULL); goto out; }
    gpu3d_constants(gpu, 0, SH_NV50_CB_USER, (const float (*)[4])vcb,
                    vp.nv50.user_cb_vec4 > fp.nv50.ninput ? vp.nv50.user_cb_vec4 : fp.nv50.ninput);
    if (gpu_stage_pre_constants) gpu_stage_pre_constants(gpu);
    gpu3d_constants(gpu, 1, SH_NV50_CB_USER, (const float (*)[4])fcb, fp.nv50.user_cb_vec4 ? fp.nv50.user_cb_vec4 : 1);
    if (fp.nv50.aux_count) {
        memset(acb, 0, sizeof acb);
        sh_nv50_build_aux_cb(&fp, (const float (*)[4])iio->bumpenv, acb, IR_MAX_AUX);
        gpu3d_constants(gpu, 1, SH_NV50_CB_AUX, (const float (*)[4])acb, IR_MAX_AUX);
    }
    memset(v, 0, sizeof v);
    v[1].a[0][0] = 16;
    v[2].a[0][1] = 16;
    for (i = 0; i < 3; i++) v[i].a[0][3] = 1;
    /* a program reading the fragment position (IR_SEM_POSITION: window
     * x y z, 1 / w) sees the rasteriser's: the triangle is drawn in window
     * coordinates at w = 1, so pos.z is the vertices' z; x, y differ per
     * pixel and 1 / w != 1 cannot be produced here */
    for (k = 0; k < m->ninput; k++)
        if (m->inputs[k].usage == IR_SEM_POSITION && m->inputs[k].usage_index == 0) {
            const float *pz = iio->inputs[k];
            if ((m->inputs[k].mask & 3u) || ((m->inputs[k].mask & 8u) && pz[3] != 1.0f)) {
                verdict(r, GPU_SKIP, "fragment position x, y or 1 / w != 1%s", NULL);
                goto out;
            }
            for (i = 0; i < 3; i++) v[i].a[0][2] = pz[2];
            zclamp = 1;
        }
    /* a fragment position read: the depth clamped, not clipped, as the
     * HAL draws XYZRHW vertices (g3d.h G3D_CLIP_SCISSOR_ZCLAMP), so that a
     * window z outside [0, 1] reaches the program as it is */
    if (zclamp) {
        pb_space(&gpu->bc.pb, 2);
        pb_method1(&gpu->bc.pb, NV50_SUBCH_3D, NV50_3D_VIEW_VOLUME_CLIP_CTRL, G3D_CLIP_SCISSOR_ZCLAMP);
    }
    gpu3d_draw(gpu, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, v, 3, 1);
    if (zclamp) {
        pb_space(&gpu->bc.pb, 2);
        pb_method1(&gpu->bc.pb, NV50_SUBCH_3D, NV50_3D_VIEW_VOLUME_CLIP_CTRL, 0x1);   /* g3d_init's */
    }
    if (gpu3d_finish(gpu, 2000)) { verdict(r, GPU_FAIL, "no fence after the draw (the core logs the hang)%s", NULL); goto out; }

    /* every covered pixel alike; pixel (0,0) is the result */
    for (i = 0; i < nrt; i++)
        for (y = 0; y < RT_H; y++)
            for (x = 0; x < RT_W; x++)
                if (memcmp(gpu3d_pixel(gpu, i, x, y), gpu3d_pixel(gpu, i, 0, 0), 16)) r->nonuniform = 1;
    if (depth)
        for (y = 0; y < RT_H; y++)
            for (x = 0; x < RT_W; x++)
                if (fbits(gpu3d_depth(gpu, x, y)) != fbits(gpu3d_depth(gpu, 0, 0))) r->nonuniform = 1;
    r->discarded = !memcmp(gpu3d_pixel(gpu, 0, 0, 0), marker, 16);
    for (k = 0; k < m->noutput; k++) {
        if (m->outputs[k].usage == IR_SEM_COLOR) {
            memcpy(r->out[k], gpu3d_pixel(gpu, m->outputs[k].usage_index, 0, 0), 16);
            r->got[k] = m->outputs[k].mask;
        }
        if (m->outputs[k].usage == IR_SEM_DEPTH) {
            r->out[k][0] = gpu3d_depth(gpu, 0, 0);
            r->got[k] = 1;
        }
    }

    sim_io(&sio, iio);
    {
        int ret = nv50_sim_run_program(&fp, &sio, err, sizeof err);
        sim_result(r, ret, &sio, err);
        r->sim_exact = ret == 0 && sio.discarded == r->discarded;
    }
    sim_close = r->sim_exact;
    if (r->discarded != iio->discarded) {
        interp_ok = 0;
        snprintf(r->why, sizeof r->why, "discard %s on the card, %s in the interpreter",
                 r->discarded ? "fired" : "not fired", iio->discarded ? "fired" : "not fired");
    }
    if (!r->discarded)
        for (k = 0; k < m->noutput; k++)
            for (c = 0; c < 4; c++) {
                if (!(r->got[k] & (1u << c))) continue;
                if (r->sim_exact && fbits(r->out[k][c]) != fbits(sio.outputs[k][c])) r->sim_exact = 0;
                if (sim_close && !sh_float_close(r->out[k][c], sio.outputs[k][c], tol)) sim_close = 0;
                if (interp_ok && !sh_float_close(r->out[k][c], iio->outputs[k][c], tol)) {
                    interp_ok = 0;
                    snprintf(r->why, sizeof r->why, "%s%u.%c: card %.9g (%08x), interpreter %.9g, simulator %.9g",
                             ir_semantic_name(m->outputs[k].usage), (unsigned)m->outputs[k].usage_index, "xyzw"[c],
                             (double)r->out[k][c], (unsigned)fbits(r->out[k][c]), (double)iio->outputs[k][c],
                             (double)sio.outputs[k][c]);
                }
            }
    r->verdict = interp_ok ? GPU_PASS : sim_close ? GPU_SIMDIFF : GPU_FAIL;
out:
    sh_program_free(&vp);
    sh_program_free(&fp);
}

#define FP_INTERP_OFFSET_SHIFT 8     /* FP_INTERPOLANT_CTRL.OFFSET: first result-map entry of the FP inputs */

/* pass-through pixel program: flat TEXCOORD0 -> COLOR0 */
static struct sh_program passthru;
static int passthru_ok;

static int make_passthru(char *why, size_t whylen)
{
    struct sh_ir_module fm;
    struct sh_diag d;
    struct ir_inst *in;
    s32 ii, oo;
    int r;
    if (passthru_ok) return 0;
    if (ir_module_init(&fm, SH_STAGE_PIXEL)) return 1;
    ii = ir_input_slot(&fm, IR_SEM_TEXCOORD, 0);
    oo = ir_output_slot(&fm, IR_SEM_COLOR, 0);
    fm.inputs[ii].flags |= IR_IOF_FLAT;
    in = ir_emit(&fm, IR_OP_MOV);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, oo, 0xf);
    in->src[0] = ir_src_reg(IR_FILE_INPUT, ii);
    ir_compute_usage(&fm);
    r = ir_validate(&fm, &d);
    if (!r) r = sh_nv50_compile(&fm, &passthru, &d);
    ir_module_fini(&fm);
    if (r) {
        snprintf(why, whylen, "pass-through pixel program: %s", d.msg);
        return 1;
    }
    passthru_ok = 1;
    return 0;
}

static void run_vertex(const struct sh_ir_module *m, const struct sh_interp_io *iio, float tol, struct gpu_stage_result *r)
{
    static float vcb[4096][4], acb[IR_MAX_AUX][4], zero[1][4];
    struct sh_program vp;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct gpu3d_vertex v;
    struct nv50_sim_io sio;
    char why[256], err[256];
    struct { u32 word, slot, comp; } w[128];
    u32 nw = 0, j, c, i, b, nattr = 1, x, y;
    int interp_ok = 1;

    if (make_passthru(why, sizeof why)) { verdict(r, GPU_FAIL, "%s", why); return; }
    if (sh_nv50_compile(m, &vp, &d)) { verdict(r, GPU_SKIP, "the backend does not translate it: %s", d.msg); return; }
    if (gpu_stage_patch) gpu_stage_patch(&vp);
    for (j = 0; j < vp.nv50.noutput; j++) {
        u32 slot = vp.nv50.out[j].ir_slot, want = m->outputs[slot].mask & vp.nv50.out[j].mask;
        if (m->outputs[slot].flags & IR_IOF_SCALAR) want &= 1u;
        for (c = 0; c < 4; c++)
            if ((want & (1u << c)) && nw < 128) {
                w[nw].word = vp.nv50.out[j].slot[c];
                w[nw].slot = slot;
                w[nw].comp = c;
                nw++;
            }
    }
    sim_io(&sio, iio);
    {
        int ret = nv50_sim_run_program(&vp, &sio, err, sizeof err);
        sim_result(r, ret, &sio, err);
        r->sim_exact = ret == 0;
    }

    memset(vcb, 0, sizeof vcb);
    sh_nv50_build_user_cb(&vp, iio->fconst, iio->nfconst, vcb, 4096);
    memset(&v, 0, sizeof v);
    for (i = 0; i < vp.nv50.ninput; i++) {
        u32 hw = vp.nv50.in[i].hw;
        if (hw >= GPU3D_MAX_ATTR) continue;
        memcpy(v.a[hw], iio->inputs[vp.nv50.in[i].ir_slot], 16);
        if (hw + 1 > nattr) nattr = hw + 1;
    }
    if (sh_nv50_link(&vp, &passthru, &lk, &d)) { verdict(r, GPU_FAIL, "link: %s", d.msg); goto out; }
    /* Clip-distance outputs are read back as plain words like the others:
     * the card must not clip the point by them, and the map below is HPOS
     * + the batch's four words. sh_nv50_link had reserved entries 4.. for
     * the planes (SEMANTIC_CLIP, CLIP_DISTANCE_ENABLE) and started the FP
     * inputs behind them (the OFFSET of FP_INTERPOLANT_CTRL and the ids of
     * SEMANTIC_COLOR); with those left in, the card read the words after
     * the planes and clipped by the words themselves (hw-test 2026-11-07:
     * o[1] read 0, o[0] read o[1], a point with 8 planes drew nothing). */
    lk.clip_enable = 0;
    lk.semantic_clip = 4;
    lk.fp_interp = (lk.fp_interp & ~0xff00u) | (4u << FP_INTERP_OFFSET_SHIFT);
    lk.semantic_color = passthru.nv50.fp_semantic_color | (4u << 8);
    for (b = 0; b < nw; b += 4) {
        u8 map[8];
        float got[4];
        memset(map, 0x40, sizeof map);
        map[0] = 0x41;               /* HPOS x = 1 */
        map[1] = 0x41;               /* y = 1 */
        map[3] = 0x41;               /* z = 0, w = 1 */
        for (i = 0; i < 4 && b + i < nw; i++) map[4 + i] = (u8)w[b + i].word;
        lk.result_map_size = 8;
        lk.result_map_words = 2;
        for (i = 0; i < 2; i++)
            lk.result_map[i] = (u32)map[4 * i] | (u32)map[4 * i + 1] << 8 | (u32)map[4 * i + 2] << 16 |
                               (u32)map[4 * i + 3] << 24;
        lk.semantic_ptsz = 0;        /* the program's point size does not move the point */
        gpu3d_targets(gpu, 1, RT_W, RT_H, NV_G80_SURFACE_FORMAT_RGBA32_FLOAT, 16, 0);
        gpu3d_clear(gpu, marker);
        if (gpu3d_programs(gpu, &vp, &passthru, &lk)) { verdict(r, GPU_FAIL, "program upload%s", NULL); goto out; }
        gpu3d_constants(gpu, 0, SH_NV50_CB_USER, (const float (*)[4])vcb, vp.nv50.user_cb_vec4 ? vp.nv50.user_cb_vec4 : 1);
        if (vp.nv50.aux_count) {     /* the clip-plane epilogue reads the planes from the aux c-space (fixture `aux` lines) */
            memset(acb, 0, sizeof acb);
            sh_nv50_build_aux_cb(&vp, (const float (*)[4])iio->bumpenv, acb, IR_MAX_AUX);
            gpu3d_constants(gpu, 0, SH_NV50_CB_AUX, (const float (*)[4])acb, IR_MAX_AUX);
        }
        gpu3d_constants(gpu, 1, SH_NV50_CB_USER, (const float (*)[4])zero, 1);
        gpu3d_point_size(gpu, 2.0f);
        gpu3d_draw(gpu, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, &v, 1, nattr);
        if (gpu3d_finish(gpu, 2000)) { verdict(r, GPU_FAIL, "no fence after the draw (the core logs the hang)%s", NULL); goto out; }
        for (y = 0; y < 2; y++)
            for (x = 0; x < 2; x++)
                if (memcmp(gpu3d_pixel(gpu, 0, x, y), gpu3d_pixel(gpu, 0, 0, 0), 16)) r->nonuniform = 1;
        if (!memcmp(gpu3d_pixel(gpu, 0, 0, 0), marker, 16)) { verdict(r, GPU_FAIL, "the point drew nothing%s", NULL); goto out; }
        memcpy(got, gpu3d_pixel(gpu, 0, 0, 0), 16);
        for (i = 0; i < 4 && b + i < nw; i++) {
            u32 slot = w[b + i].slot, comp = w[b + i].comp;
            r->out[slot][comp] = got[i];
            r->got[slot] |= (u8)(1u << comp);
            if (r->sim_exact && fbits(got[i]) != fbits(sio.outputs[slot][comp])) r->sim_exact = 0;
            if (interp_ok && !sh_float_close(got[i], iio->outputs[slot][comp], tol)) {
                interp_ok = 0;
                snprintf(r->why, sizeof r->why, "%s%u.%c (o[%u]): card %.9g (%08x), interpreter %.9g, simulator %.9g",
                         ir_semantic_name(m->outputs[slot].usage), (unsigned)m->outputs[slot].usage_index, "xyzw"[comp],
                         (unsigned)w[b + i].word, (double)got[i], (unsigned)fbits(got[i]),
                         (double)iio->outputs[slot][comp], (double)sio.outputs[slot][comp]);
            }
        }
    }
    r->verdict = interp_ok ? GPU_PASS : r->sim_exact ? GPU_SIMDIFF : GPU_FAIL;
out:
    sh_program_free(&vp);
}

void gpu_run_stage(const struct sh_ir_module *m, const struct sh_interp_io *iio, float tol, struct gpu_stage_result *r)
{
    memset(r, 0, sizeof *r);
    if (m->stage == SH_STAGE_VERTEX) run_vertex(m, iio, tol, r);
    else run_pixel(m, iio, tol, r);
}
