/* SPDX-License-Identifier: MIT */
/*
 * draw.c - what a draw needs on the channel, and the draw
 * (docs/history/plans/opengl-plan.md 4.5). Structured after the Direct3D HAL's
 * hal32/d3d/draw.c, which is proven on the card:
 *   - the program cache: fixed-function keys (ffmap.c gl_ffmap_keys),
 *     hashed, compiled by the shader compiler, the programs used longest
 *     ago dropped when the cache is full (get_prog, pushbuf/pcache.h);
 *   - constants: the four buffers of g3d.h, bound once by g3d_init,
 *     uploaded as differences against a shadow (g3d_cb_update; cb_data);
 *   - textures: the units' TIC/TSC entries and bindings (tex.c
 *     gl_tex_validate) before the programs, whose keys follow what the
 *     units sample;
 *   - vertices: the immediate layout copied into the vertex ring, one
 *     hardware vertex array per attribute over the whole ring (bind_streams'
 *     form: array a, offset 0, the array's address at the attribute),
 *     VERTEX_ARRAY_FLUSH after every copy (Mesa's vbo_dirty; docs/hw/3d.md
 *     "Vertex fetch keeps data across draws"), then VERTEX_BEGIN_GL with
 *     GL's own primitive number, VERTEX_BUFFER_FIRST/COUNT, VERTEX_END_GL.
 */
#include "gl_int.h"
#include "hw/nv50_3d.h"
#include "nv50_classes.h"
#include "ir/ir.h"

#define S3D NV50_SUBCH_3D

static void m1(struct pb *p, u32 mthd, u32 v)
{
    pb_method1(p, S3D, mthd, v);
}

/* ------------------------------------------------------------ programs */

/* A free place and room for a program's code: when there is none, the
 * programs used longest ago go, one by one. Their code is overwritten, so
 * the GPU must be done with it: a draw is in the batch of its programs'
 * last use or the next few (a texture or the ring may kick in between). The
 * last GL_KH_N kicks' fences are at hand (kh), so a program not used for
 * longer than those waits for the oldest of them, which has nearly always
 * passed, and any other for everything queued. */
static u32 make_room(u32 stage, u32 hash, u32 bytes)
{
    /* the GPU prefetches past a program's end: 4 KiB of the segment stay free (g3d.h) */
    u32 i, v, limit = (stage ? G3D_FP_SIZE : G3D_VP_SIZE) - 0x1000u;
    while ((i = pcache_place(&gl_scr.pc, stage, hash, bytes, limit)) == PCACHE_END) {
        if ((v = pcache_oldest(&gl_scr.pc)) == PCACHE_END) return PCACHE_END;
        if (gl_scr.batch - gl_scr.progs[v].batch < GL_KH_N + 16u || gl_scr.kh_next < GL_KH_N) gl_idle();
        else gl_wait(gl_scr.kh[gl_scr.kh_next % GL_KH_N].seq);
        if (gl_scr.vp == &gl_scr.progs[v]) gl_scr.vp = NULL;
        if (gl_scr.fp == &gl_scr.progs[v]) gl_scr.fp = NULL;
        gl_scr.progs[v].used = 0;
        pcache_drop(&gl_scr.pc, v);
        if (gl_scr.ndropped++ < 4 || !(gl_scr.ndropped & 255))
            gl_log("program cache full: %u dropped so far of %u compiled, %u held", gl_scr.ndropped, gl_scr.ncompiled,
                   gl_scr.pc.count);
    }
    return i;
}

static void as_program(const struct gl_prog *p, struct sh_program *out)
{
    memset(out, 0, sizeof *out);
    out->stage = p->stage ? SH_STAGE_PIXEL : SH_STAGE_VERTEX;
    out->nv50 = p->info;
    out->nv50.defs = (struct sh_nv50_def *)p->defs;
}

/* What a new pixel program is for, one line a stage: the texture
 * environment as the generators' key has it (shader/frontend/keys.h: the
 * operation's number, its arguments arg1, arg2, arg0, arg3 in hexadecimal,
 * the shift), so that a game's log shows the environments it sets */
static void key_log(const struct ffps_key *k)
{
    u32 i;
    for (i = 0; i < k->nstages; i++) {
        const struct ffps_stage *s = &k->st[i];
        gl_log("  stage %u: colour op %u (%x %x %x %x) << %u, alpha op %u (%x %x %x %x) << %u%s", i, s->cop, s->carg1,
               s->carg2, s->carg0, s->carg3, s->cshift, s->aop, s->aarg1, s->aarg2, s->aarg0, s->aarg3, s->ashift,
               s->tex ? "" : ", no texture read");
    }
    gl_log("  %u stage(s), fog %u, specular add %u, dither %u", k->nstages, k->fog, k->specular_add, k->dither);
}

/* A bound program is looked up only when the state behind its key changes,
 * so draws may use it long after: it was in use until now */
static void still_used(const struct gl_prog *p)
{
    if (!p) return;
    pcache_use(&gl_scr.pc, (u32)(p - gl_scr.progs));
    gl_scr.progs[p - gl_scr.progs].batch = gl_scr.batch;
}

static const struct gl_prog *get_prog(u32 stage, const void *key, u32 keylen)
{
    u32 h = ff_key_hash(key, keylen), i, bytes;
    struct sh_program sp;
    struct sh_diag d;
    struct gl_prog *p;
    u32 *dst;
    int r;
    for (i = pcache_first(&gl_scr.pc, h); i != PCACHE_END; i = pcache_next(&gl_scr.pc, i)) {
        p = &gl_scr.progs[i];
        if (p->stage == stage && p->hash == h && p->keylen == keylen && !memcmp(p->key, key, keylen)) {
            pcache_use(&gl_scr.pc, i);
            p->batch = gl_scr.batch;
            return p;
        }
    }
    memset(&sp, 0, sizeof sp);
    r = stage ? sh_compile_ffps((const struct ffps_key *)key, &sp, &d)
              : sh_compile_ffvs((const struct ffvs_key *)key, &sp, &d);
    if (r != SH_OK) {
        gl_log("%s program does not compile: %s", stage ? "pixel" : "vertex", d.msg);
        return NULL;
    }
    bytes = (sp.code_words * 4 + 255) & ~255u;
    if (sp.nv50.ndef > GL_MAX_DEFS || (i = make_room(stage, h, bytes)) == PCACHE_END) {
        gl_log("%s program too large (%u defs, %u bytes)", stage ? "pixel" : "vertex", sp.nv50.ndef, bytes);
        sh_program_free(&sp);
        return NULL;
    }
    p = &gl_scr.progs[i];
    memset(p, 0, sizeof *p);
    p->used = 1;
    p->stage = (u8)stage;
    p->hash = h;
    p->keylen = keylen;
    memcpy(p->key, key, keylen);
    p->batch = gl_scr.batch;
    p->off = pcache_offset(&gl_scr.pc, i);
    p->info = sp.nv50;
    p->info.defs = NULL;
    if (sp.nv50.ndef) memcpy(p->defs, sp.nv50.defs, sp.nv50.ndef * sizeof(struct sh_nv50_def));
    dst = (u32 *)((u8 *)gl_scr.code.cpu + (stage ? G3D_FP_SEG : G3D_VP_SEG) + p->off);
    memcpy(dst, sp.code, sp.code_words * 4);
    (void)*(volatile u32 *)&dst[sp.code_words - 1];     /* the writes land before what follows (draw.c) */
    sh_program_free(&sp);
    gl_scr.ncompiled++;
    gl_log("%s program %u: %u instructions at %x, %u inputs, %u gprs", stage ? "pixel" : "vertex",
           gl_scr.ncompiled, p->info.instructions, p->off, p->info.ninput, p->info.gpr_count);
    if (stage) key_log((const struct ffps_key *)key);
    return p;
}

static int programs(struct gl_context *c)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    const struct gl_prog *vp, *fp;
    u32 tries = 0;
again:
    gl_ffmap_keys(c, &vk, &pk);
    still_used(gl_scr.vp);
    still_used(gl_scr.fp);
    vp = get_prog(0, &vk, sizeof vk);
    fp = vp ? get_prog(1, &pk, sizeof pk) : NULL;
    if (!vp || !fp) return 0;
    if (!vp->used || vp->stage != 0 || vp->hash != ff_key_hash(&vk, sizeof vk)) {   /* fp's compile dropped it */
        if (tries++) return 0;
        goto again;
    }
    if (vp != gl_scr.vp || fp != gl_scr.fp) {
        struct sh_program sv, sf;
        struct sh_nv50_linkage lk;
        struct sh_diag d;
        as_program(vp, &sv);
        as_program(fp, &sf);
        if (sh_nv50_link(&sv, &sf, &lk, &d) != SH_OK) {
            gl_log("programs do not link: %s", d.msg);
            return 0;
        }
        g3d_programs(gl_scr.pb, &vp->info, vp->off, &fp->info, fp->off, &lk);
        /* two-sided lighting: a back-facing polygon's pixels read the back
         * colours the linkage names (shader.h sh_nv50_linkage.two_side;
         * Mesa nv50_state.c:248 with light_twoside) */
        m1(gl_scr.pb, NV50_3D_VERTEX_TWO_SIDE_ENABLE, lk.two_side);
        c->stat.progs++;
        if (vp != gl_scr.vp) c->dirty |= GL_D_VSCONST | GL_D_VTXBIND;
        if (fp != gl_scr.fp) c->dirty |= GL_D_PSCONST;
        gl_scr.vp = vp;
        gl_scr.fp = fp;
    }
    return 1;
}

/* ------------------------------------------------------------ constants */

static const u32 cb_size[4] = { G3D_CB_VS_USER_SIZE / 4, G3D_CB_FS_USER_SIZE / 4, G3D_CB_AUX_SIZE / 4,
                                G3D_CB_AUX_SIZE / 4 };

/* hal32/d3d/draw.c cb_data: an upload as a difference against the shadow
 * once the shadow is known to hold the whole bound buffer, else whole */
static void cb_data(u32 buf, const u32 *data, u32 words, u32 size)
{
    u32 fill = size / 4, total, i;
    if (gl_scr.cb_words[buf] > fill) fill = gl_scr.cb_words[buf];
    total = fill > words ? fill : words;
    if (gl_scr.cb_known[buf] && total <= G3D_CB_VS_USER_SIZE / 4) {
        g3d_cb_update(gl_scr.pb, buf, gl_scr.cb_shadow[buf], data, words, fill);
    } else {
        g3d_cb_data(gl_scr.pb, buf, 0, data, words, fill);
        for (i = 0; i < total && i < G3D_CB_VS_USER_SIZE / 4; i++) gl_scr.cb_shadow[buf][i] = i < words ? data[i] : 0;
        if (total >= cb_size[buf]) gl_scr.cb_known[buf] = 1;
    }
    gl_scr.cb_words[buf] = words;
}

static void upload(u32 buf, const struct gl_prog *pr, const GLfloat (*k)[4], u32 napp, u32 max)
{
    static GLfloat cb[256][4];
    struct sh_program sp;
    u32 n = pr->info.user_cb_vec4 ? pr->info.user_cb_vec4 : 1;
    if (n > max) n = max;
    as_program(pr, &sp);
    sh_nv50_build_user_cb(&sp, k, napp, cb, n);
    cb_data(buf, (const u32 *)cb, n * 4, (n * 16 + 255) & ~255u);
}

static void upload_aux(u32 buf, const struct gl_prog *pr)
{
    static GLfloat zero[IR_MAX_AUX][4], cb[IR_MAX_AUX][4];
    struct sh_program sp;
    as_program(pr, &sp);
    sh_nv50_build_aux_cb(&sp, (const GLfloat (*)[4])zero, cb, IR_MAX_AUX);
    cb_data(buf, (const u32 *)cb, IR_MAX_AUX * 4, G3D_CB_AUX_SIZE);
}

static void constants(struct gl_context *c, u32 dirty)
{
    static GLfloat k[256][4];
    const struct gl_prog *vp = gl_scr.vp, *fp = gl_scr.fp;
    if (dirty & GL_D_VSCONST) {
        u32 n = vp->info.user_cb_vec4 ? vp->info.user_cb_vec4 : 1;
        if (n > 256) n = 256;
        gl_ffmap_vs_constants(c, k, n);
        upload(G3D_CB_VS_USER, vp, (const GLfloat (*)[4])k, n, 256);
        if (vp->info.aux_count) upload_aux(G3D_CB_VS_AUX, vp);
    }
    if (dirty & GL_D_PSCONST) {
        gl_ffmap_ps_constants(c, k, 16);
        upload(G3D_CB_FS_USER, fp, (const GLfloat (*)[4])k, 16, 16);
        if (fp->info.aux_count) upload_aux(G3D_CB_FS_AUX, fp);
    }
}

/* ------------------------------------------------------------ vertex arrays */

#define FMT_F4  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_F2  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_F3  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_UB4 (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM)   /* R, G, B, A */
#define FMT_F1  (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT)
#define FMT_CONST 0x7e080010u           /* FLOAT 32_32_32_32 CONST: the latest VTX_ATTR value (g3d_init) */

/* where the immediate layout has a program input: its offset and format */
static int layout_of(u32 sem, u32 idx, u32 *off, u32 *fmt)
{
    if (sem == IR_SEM_POSITION && idx == 0) { *off = GL_VTX_POS; *fmt = FMT_F4; return 1; }
    if (sem == IR_SEM_COLOR && idx == 0) { *off = GL_VTX_COL; *fmt = FMT_UB4; return 1; }
    if (sem == IR_SEM_TEXCOORD && idx == 0) { *off = GL_VTX_TC0; *fmt = FMT_F2; return 1; }
    if (sem == IR_SEM_TEXCOORD && idx == 1) { *off = GL_VTX_TC1; *fmt = FMT_F2; return 1; }
    return 0;
}

/* where a wide layout has a program input (the wide one units 0 and 1,
 * the wide4 one all four) */
static int layout_w(u32 layout, u32 sem, u32 idx, u32 *off, u32 *fmt)
{
    if (sem == IR_SEM_POSITION && idx == 0) { *off = GL_VTXW_POS; *fmt = FMT_F4; return 1; }
    if (sem == IR_SEM_COLOR && idx == 0) { *off = GL_VTXW_COL; *fmt = FMT_UB4; return 1; }
    if (sem == IR_SEM_NORMAL && idx == 0) { *off = GL_VTXW_NRM; *fmt = FMT_F3; return 1; }
    if (sem == IR_SEM_TEXCOORD && idx < GL_VTXW_UNITS(layout)) { *off = GL_VTXW_TC(idx); *fmt = FMT_F4; return 1; }
    if (sem == IR_SEM_COLOR && idx == 1) { *off = GL_VTXW_SCOL; *fmt = FMT_UB4; return 1; }   /* GL 1.4 */
    if (sem == IR_SEM_FOG && idx == 0) { *off = GL_VTXW_FOG; *fmt = FMT_F1; return 1; }
    return 0;
}

/* The program's inputs from a layout at `base` (the compact one over the
 * whole ring, a wide one over a draw's n vertices: `end` its last byte).
 * An input the layout lacks is a constant: the current normal for a
 * normal, the current secondary colour (in bytes, as the wide layouts
 * have it) and fog coordinate for GL 1.4's two (which a program reads
 * only from a wide layout: imm.c, gl_ffmap_needs), a unit's current
 * coordinates for its TEXCOORD (a unit beyond the layout's samples only
 * under the wide4 one: gl_ffmap_needs), else (0, 0, 0, 1) */
static void bind_arrays(const struct gl_context *c, const struct gl_prog *vp, u32 layout, gpu_addr base, u64 end)
{
    struct pb *p = gl_scr.pb;
    u32 attrib[16], aoff[16], on = 0, input = 0, a, k;
    GLfloat kv[16][4];
    u32 stride = layout ? GL_VTXW_STRIDE(layout) : GL_VTX_BYTES;
    for (a = 0; a < 16; a++) attrib[a] = FMT_CONST;
    for (k = 0; k < vp->info.ninput; k++) {
        u32 off, fmt, sem = vp->info.in[k].sem, idx = vp->info.in[k].sem_index;
        a = vp->info.in[k].hw;
        if (a >= 16) continue;
        input |= 1u << a;
        if (layout ? layout_w(layout, sem, idx, &off, &fmt) : layout_of(sem, idx, &off, &fmt)) {
            attrib[a] = fmt | a;        /* array a, offset 0 */
            aoff[a] = off;
            on |= 1u << a;
            continue;
        }
        kv[a][0] = kv[a][1] = kv[a][2] = 0.0f;
        kv[a][3] = 1.0f;
        if (sem == IR_SEM_NORMAL) {
            memcpy(kv[a], c->normal, sizeof c->normal);
        } else if (sem == IR_SEM_COLOR && idx == 1) {
            u32 q;
            for (q = 0; q < 4; q++) kv[a][q] = GL_NUB(c->scolor_ub[q]);
        } else if (sem == IR_SEM_FOG) {
            kv[a][0] = c->fogcoord;
        } else if (sem == IR_SEM_TEXCOORD && idx < GL_TEX_UNITS) {
            memcpy(kv[a], c->tc[idx], sizeof kv[a]);
        }
    }
    pb_space(p, 20 + 16 * 8);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (a = 0; a < 16; a++) pb_push(p, attrib[a]);
    for (a = 0; a < 16; a++) {
        if (!(on & (1u << a))) {
            pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
            if (input & (1u << a)) {    /* an input the layout lacks */
                pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(a), 4);
                pb_push(p, gl_fui(kv[a][0]));
                pb_push(p, gl_fui(kv[a][1]));
                pb_push(p, gl_fui(kv[a][2]));
                pb_push(p, gl_fui(kv[a][3]));
            }
            continue;
        }
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 3);
        pb_push(p, NV50_3D_VERTEX_ARRAY_FETCH_ENABLE | stride);
        pb_push64(p, base + aoff[a]);
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(a), 2);
        pb_push64(p, end);
    }
}

/* ------------------------------------------------------------ validation */

int gl_validate(struct gl_context *c)
{
    struct gl_drawable *dr = c->dr;
    u32 dirty;
    if (gl_scr.lost || !dr) return 0;
    if (gl_scr.owner != c) {
        c->dirty = GL_D_ALL;
        gl_scr.owner = c;
    }
    if (gl_scr.fb != dr) {
        gl_fb_bind(dr);                 /* the targets reset the scissor, the zeta the depth state */
        c->dirty = GL_D_ALL;
    }
    /* the texture units first: what they sample decides the programs */
    if (((c->dirty & GL_D_TEX) || gl_any_unit_on(c, GLC_TEXTURE_2D) || gl_any_unit_on(c, GLC_TEXTURE_CUBE_MAP) ||
         gl_any_unit_on(c, GLC_TEXTURE_1D) || gl_any_unit_on(c, GLC_TEXTURE_3D)) &&
        !gl_tex_validate(c))
        return 0;
    /* transparency antialiasing's switch, and the sharpened alpha its
     * decision asks of the pixel program */
    gl_hw_taa_poll(c);
    {
        u32 sharp = gl_hw_taa_sharp(c);
        if (sharp != c->taa_sharp) {
            c->taa_sharp = sharp;
            c->dirty |= GL_D_PROG;
        }
    }
    if ((c->dirty & GL_D_PROG) && !programs(c)) return 0;
    dirty = c->dirty;
    gl_hw_emit(c, dirty);
    if (dirty & (GL_D_VSCONST | GL_D_PSCONST)) constants(c, dirty);
    if (dirty & GL_D_VSCONST) c->stat.vsconst++;
    if (dirty & GL_D_PSCONST) c->stat.psconst++;
    if (dirty & GL_D_VTXBIND) gl_scr.vb_imm = 0;   /* bound again by the next immediate draw */
    c->dirty = 0;
    dr->ms_dirty = 1;                   /* a draw follows: forced FSAA resolves before the next copy out (fb.c) */
    return 1;
}

/* ------------------------------------------------------------ the draw */

/* 2.6.2: the edge flags of separate triangles, separate quadrilaterals
 * and polygons; 3.5.4: they decide which edges and vertices GL_LINE and
 * GL_POINT draw (strips and fans have none) */
int gl_edges_drawn(const struct gl_context *c, GLenum prim)
{
    if (prim != GL_TRIANGLES && prim != GL_QUADS && prim != GL_POLYGON) return 0;
    return c->st.poly_front != GL_FILL || c->st.poly_back != GL_FILL;
}

/* The vertices as inline indices inside one VERTEX_BEGIN_GL, with the
 * EDGEFLAG method between the runs of equal flags: the hardware takes a
 * vertex's flag from EDGEFLAG when the vertex arrives (old Mesa
 * nv50_push.c's edge-flag runs; screen init leaves EDGEFLAG 1,
 * nv50_screen.c:633 and g3d_init). 2047 indices a header (arrays.c
 * emit_indices). */
void gl_emit_edge_runs(u32 base, const u32 *idx, const u8 *edge, u32 n)
{
    struct pb *p = gl_scr.pb;
    u32 i = 0, cur = 1;
    while (i < n) {
        u32 f = edge ? edge[i] : 1u, j = i, k;
        while (j < n && (edge ? (u32)edge[j] : 1u) == f) j++;
        if (f != cur) {
            if (!pb_space(p, 2)) return;
            m1(p, NV50_3D_EDGEFLAG, f);
            cur = f;
        }
        while (i < j) {
            k = j - i < 2047 ? j - i : 2047;
            if (!pb_space(p, k + 1)) return;
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U32, k);
            for (; k; k--, i++) pb_push(p, idx ? idx[i] : base + i);
        }
    }
    if (cur != 1) {
        /* back to TRUE for every other draw: after the primitive, inside
         * its VERTEX_BEGIN_GL (the caller's VERTEX_END_GL follows) */
        if (!pb_space(p, 2)) return;
        m1(p, NV50_3D_EDGEFLAG, 1);
    }
}

void gl_draw_vertices(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout)
{
    gl_draw_vertices_ef(c, prim, v, n, layout, NULL);
}

void gl_draw_vertices_ef(struct gl_context *c, GLenum prim, const void *v, u32 n, u32 layout, const u8 *edge)
{
    struct pb *p;
    void *cpu;
    u32 first;
    if (c->render_mode != GL_RENDER) {  /* selection, feedback: nothing reaches the channel (select.c) */
        gl_select_draw(c, prim, v, n, layout);
        return;
    }
    gl_ffmap_prim(c, prim);             /* points under GL 1.4's attenuation: the program's size */
    if (!gl_validate(c)) return;
    c->stat.imm++;
    GL_STAT_ADD(c->stat.imm_kv, c->stat.imm_v, n);
    if (layout) {
        /* a wide layout: the draw's vertices at an address of their own,
         * bound for this draw (an array draw's way, arrays.c); of each
         * whole vertex the layout's part (the wide one units 0 and 1) */
        gpu_addr gpu;
        u32 stride = GL_VTXW_STRIDE(layout), i;
        if (!(cpu = gl_ring_bytes(n * stride, &gpu))) {
            if (!gl_scr.lost) gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        if (stride == GL_VTXW_BYTES) {          /* no read-back: the kick's pb_flush_writes (arrays.c) */
            memcpy(cpu, v, n * GL_VTXW_BYTES);
        } else {
            for (i = 0; i < n; i++) memcpy((u8 *)cpu + i * stride, (const u8 *)v + i * GL_VTXW_BYTES, stride);
        }
        GL_STAT_ADD(c->stat.imm_kb, c->stat.imm_b, n * stride);
        gl_ring_use(gl_ring_seg(gpu));
        gl_tex_touch(c);
        bind_arrays(c, gl_scr.vp, layout, gpu, gpu + (u64)n * stride - 1);
        gl_scr.vb_imm = 0;
        first = 0;
    } else {
        if ((first = gl_ring_alloc(n, &cpu)) == ~0u) {
            if (!gl_scr.lost) gl_error(c, GL_OUT_OF_MEMORY);
            return;
        }
        memcpy(cpu, v, n * GL_VTX_BYTES);       /* in VRAM before the kick's IB_PUT: its pb_flush_writes (arrays.c) */
        GL_STAT_ADD(c->stat.imm_kb, c->stat.imm_b, n * GL_VTX_BYTES);
        /* a kick while the ring gave the vertices started a new batch: the
         * segment and the TIC entries are marked read by it (arrays.c draw) */
        gl_ring_use(gl_ring_seg(gl_scr.ring.gpu + (u64)first * GL_VTX_BYTES));
        gl_tex_touch(c);
        if (!gl_scr.vb_imm) {           /* an array draw bound its own, or the program changed */
            bind_arrays(c, gl_scr.vp, GL_LAYOUT_COMPACT, gl_scr.ring.gpu, gl_scr.ring.gpu + GL_RING_SIZE - 1);
            gl_scr.vb_imm = 1;
        }
    }
    p = gl_scr.pb;
    pb_space(p, 10);
    m1(p, NV50_3D_VERTEX_ARRAY_FLUSH, 0);
    m1(p, NV50_3D_VERTEX_BEGIN_GL, prim);   /* GL_POINTS..GL_POLYGON = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_* */
    if (edge) {
        gl_emit_edge_runs(first, NULL, edge, n);
        pb_space(p, 2);
    } else {
        pb_begin(p, S3D, NV50_3D_VERTEX_BUFFER_FIRST, 2);
        pb_push(p, first);
        pb_push(p, n);
    }
    m1(p, NV50_3D_VERTEX_END_GL, 0);
    gl_draw_done();
}
