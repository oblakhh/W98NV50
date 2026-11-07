/*
 * draw.c - drawing with the fixed-function programs (hal32/README.md D2).
 *
 * Per draw: the framebuffer (hw.c), the fixed-function keys from the
 * context's state (shader/frontend: ff_build_keys), the two programs from
 * a cache (compiled on a miss by sh_compile_ffvs/ffps and placed in the
 * code buffer), their linkage, the constants (shader/frontend/ffconst.h),
 * the render states that are 3D-class state, the viewport, and the vertex
 * fetch from the vertex ring, into which each DrawPrimitives2 call's
 * vertices are copied (they are in system memory). Then the primitive.
 *
 * The program cache is the DLL's shared data and holds no pointer into a
 * process's heap (crt.c): code goes to the code buffer, the program info
 * and its defs are copied.
 */
#include "d3d/d3d.h"
#include "g3d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"

#define S3D NV50_SUBCH_3D

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static float dwf(DWORD u)
{
    union { DWORD u; float f; } x;
    x.u = u;
    return x.f;
}

static float rsf(const D3DCTX *c, DWORD rs)
{
    union { DWORD u; float f; } x;
    x.u = c->rs[rs];
    return x.f;
}

static void m1(DWORD mthd, DWORD v)
{
    pb_method1(chan_pb(), S3D, mthd, v);
}

/* --------------------------------------------------------- state set */

void d3d_ctx_init(D3DCTX *c)
{
    DWORD i;
    ff_state_init(&c->ff);
    tnl_init(c);
    c->rs[D3DRS_ZENABLE] = 1;
    c->rs[D3DRS_ZWRITEENABLE] = 1;
    c->rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    c->rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    c->rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    c->rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    c->rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    c->rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    c->rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
    c->rs[D3DRS_COLORWRITEENABLE] = 0xF;
    c->rs[D3DRS_STENCILFAIL] = c->rs[D3DRS_STENCILZFAIL] = c->rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    c->rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRS_STENCILMASK] = c->rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
    c->rs[D3DRS_POINTSIZE] = fui(1.0f);
    c->rs[D3DRS_POINTSIZE_MAX] = fui(64.0f);
    c->rs[D3DRS_FOGEND] = fui(1.0f);
    c->rs[D3DRS_FOGDENSITY] = fui(1.0f);
    c->zmin = 0.0f;
    c->zmax = 1.0f;
    c->dirty = D3DDIRTY_ALL;
    for (i = 0; i < FF_MAX_STAGES; i++) {   /* D3D's sampler defaults */
        c->ts[i][D3DTSS_ADDRESSU] = c->ts[i][D3DTSS_ADDRESSV] = c->ts[i][25] = D3DTADDRESS_WRAP;
        c->ts[i][D3DTSS_MAGFILTER] = D3DTFG_POINT;
        c->ts[i][D3DTSS_MINFILTER] = D3DTFN_POINT;
        c->ts[i][D3DTSS_MIPFILTER] = D3DTFP_NONE;
        c->ts[i][D3DTSS_MAXANISOTROPY] = 1;
    }
}

void d3d_set_rs(D3DCTX *c, DWORD rs, DWORD v)
{
    if (rs < 256) c->rs[rs] = v;
    ff_state_set_rs(&c->ff, rs, v);
    c->dirty |= D3DDIRTY_RS | D3DDIRTY_VSCONST | D3DDIRTY_PSCONST;
}

void d3d_set_tss(D3DCTX *c, DWORD stage, DWORD tss, DWORD v)
{
    if (stage >= FF_MAX_STAGES) return;
    if (tss == D3DTSS_TEXTUREMAP) {     /* DX7: a CreateSurfaceEx handle */
        c->tex_handle[stage] = v;
        c->tex_gen[stage] = 0;
        return;
    }
    /* DX8+ contexts (interface 4 and up) send D3DTEXF_* filters; the
     * sampler code reads the DX7 D3DTFG/TFN/TFP numbers (open question
     * 12: the runtime does not translate for a DX8-level driver, as
     * vmhal9x's mesa3d.c also assumes) */
    if (c->dxif >= 4) {
        if (tss == D3DTSS_MAGFILTER) v = v == D3DTEXF_POINT ? D3DTFG_POINT : v == D3DTEXF_ANISOTROPIC ? D3DTFG_ANISOTROPIC
                                         : v == D3DTEXF_NONE ? D3DTFG_POINT : D3DTFG_LINEAR;
        else if (tss == D3DTSS_MINFILTER) v = v == D3DTEXF_POINT || v == D3DTEXF_NONE ? D3DTFN_POINT
                                              : v == D3DTEXF_ANISOTROPIC ? D3DTFN_ANISOTROPIC : D3DTFN_LINEAR;
        else if (tss == D3DTSS_MIPFILTER) v = v == D3DTEXF_NONE ? D3DTFP_NONE : v == D3DTEXF_POINT ? D3DTFP_POINT
                                              : D3DTFP_LINEAR;
    }
    if (tss < 32) c->ts[stage][tss] = v;
    if (tss == D3DTSS_ADDRESS) c->ts[stage][D3DTSS_ADDRESSU] = c->ts[stage][D3DTSS_ADDRESSV] = v;
    ff_state_set_tss(&c->ff, stage, tss, v);
    c->dirty |= D3DDIRTY_PSCONST;
}

/* ------------------------------------------------------ program cache */

#define MAX_PROGS 160
#define MAX_DEFS  32
typedef struct {
    DWORD used, stage, hash, keylen;
    BYTE  key[sizeof(struct ffvs_key) > sizeof(struct ffps_key) ? sizeof(struct ffvs_key) : sizeof(struct ffps_key)];
    DWORD off;                          /* in the stage's code segment */
    struct sh_nv50_info info;
    struct sh_nv50_def defs[MAX_DEFS];
} PROG;
static PROG progs[MAX_PROGS];
static DWORD seg_next[2], n_compiled;

/* what the hardware state says (the DirectDraw channel's 3D object) */
static struct {
    D3DCTX *owner;                      /* the context whose state was emitted last */
    PROG *vp, *fp;
    u64 vtx_gpu;                        /* vertex streams as bound */
    DWORD vtx_fvf, vtx_stride;
    BOOL d2_init;
    BOOL vp_rhw;                        /* the viewport as emitted is for XYZRHW vertices */
} st;

static void cache_reset(void)
{
    chan_wait(blk->halLastSeq);         /* nothing may still run the old code */
    ZeroMemory(progs, sizeof progs);
    seg_next[0] = seg_next[1] = 0;
    st.vp = st.fp = NULL;
    hal_log("3D: program cache reset after %lu programs", n_compiled);
}

/* the loaded copy of a compiled program as the code needs it elsewhere */
static void as_program(const PROG *p, struct sh_program *out)
{
    ZeroMemory(out, sizeof *out);
    out->stage = p->stage ? SH_STAGE_PIXEL : SH_STAGE_VERTEX;
    out->nv50 = p->info;
    out->nv50.defs = (struct sh_nv50_def *)p->defs;
}

static PROG *get_prog(DWORD stage, const void *key, DWORD keylen)
{
    DWORD h = ff_key_hash(key, keylen), i, freei = MAX_PROGS, bytes, *dst;
    struct sh_program sp;
    struct sh_diag d;
    int r;
    PROG *p;
    for (i = 0; i < MAX_PROGS; i++) {
        if (progs[i].used && progs[i].stage == stage && progs[i].hash == h && progs[i].keylen == keylen &&
            !memcmp(progs[i].key, key, keylen))
            return &progs[i];
        if (!progs[i].used && freei == MAX_PROGS) freei = i;
    }
    ZeroMemory(&sp, sizeof sp);
    r = stage ? sh_compile_ffps((const struct ffps_key *)key, &sp, &d) : sh_compile_ffvs((const struct ffvs_key *)key, &sp, &d);
    if (r != SH_OK) {
        hal_log("3D: %s program does not compile: %s", stage ? "pixel" : "vertex", d.msg);
        return NULL;
    }
    bytes = (sp.code_words * 4 + 255) & ~255ul;
    if (sp.nv50.ndef > MAX_DEFS || bytes + 0x1000 > G3D_SEG_SIZE) {
        hal_log("3D: %s program too large (%lu defs, %lu bytes)", stage ? "pixel" : "vertex", sp.nv50.ndef, bytes);
        sh_program_free(&sp);
        return NULL;
    }
    if (freei == MAX_PROGS || seg_next[stage] + bytes + 0x1000 > G3D_SEG_SIZE) {
        cache_reset();
        freei = 0;
    }
    p = &progs[freei];
    ZeroMemory(p, sizeof *p);
    p->used = 1;
    p->stage = stage;
    p->hash = h;
    p->keylen = keylen;
    CopyMemory(p->key, key, keylen);
    p->off = seg_next[stage];
    seg_next[stage] += bytes;
    p->info = sp.nv50;
    p->info.defs = NULL;
    if (sp.nv50.ndef) CopyMemory(p->defs, sp.nv50.defs, sp.nv50.ndef * sizeof(struct sh_nv50_def));
    /* each program at a fresh place of its segment (gpu3d.c: no rewrite in place) */
    dst = (DWORD *)(d3dhw_code_cpu() + (stage ? G3D_FP_SEG : G3D_VP_SEG) + p->off);
    CopyMemory(dst, sp.code, sp.code_words * 4);
    (void)*(volatile DWORD *)&dst[sp.code_words - 1];   /* the writes land before what follows */
    sh_program_free(&sp);
    n_compiled++;
    D3D_LOG("3D: %s program %lu: %lu instructions at %lx, %lu inputs, %lu gprs", stage ? "pixel" : "vertex",
            n_compiled, p->info.instructions, p->off, p->info.ninput, p->info.gpr_count);
    return p;
}

/* ------------------------------------------------- vertex fetch (FVF) */

typedef struct {
    BYTE present, comps, offset;
    DWORD fmt;                          /* VERTEX_ARRAY_ATTRIB format/type bits */
} VELEM;

typedef struct {
    VELEM pos, normal, psize, diffuse, specular, tc[8];
    DWORD decl;                         /* FF_DECL_* */
    BYTE  tc_dims[8];
} FVFINFO;

static DWORD float_fmt(DWORD n)
{
    static const DWORD f[5] = { 0, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32,
                                NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 };
    return f[n] | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT;
}

static void parse_fvf(DWORD fvf, FVFINFO *v)
{
    DWORD off = 0, i, ntex;
    static const BYTE tcsize[4] = { 2, 3, 4, 1 };   /* D3DFVF_TEXCOORDSIZEn codes */
    ZeroMemory(v, sizeof *v);
    switch (fvf & D3DFVF_POSITION_MASK) {
    case D3DFVF_XYZRHW:
        v->pos.present = 1; v->pos.comps = 4; v->pos.fmt = float_fmt(4); off = 16;
        v->decl |= FF_DECL_XYZRHW;
        break;
    case D3DFVF_XYZ:
        v->pos.present = 1; v->pos.comps = 3; v->pos.fmt = float_fmt(3); off = 12;
        break;
    default: {                          /* XYZB1..5: blending weights after xyz (D4) */
        DWORD nb = (((fvf & D3DFVF_POSITION_MASK) - D3DFVF_XYZB1) >> 1) + 1;
        v->pos.present = 1; v->pos.comps = 3; v->pos.fmt = float_fmt(3);
        off = 12 + 4 * nb;
        break;
    }
    }
    if (fvf & D3DFVF_NORMAL) {
        v->normal.present = 1; v->normal.comps = 3; v->normal.offset = (BYTE)off; v->normal.fmt = float_fmt(3);
        off += 12;
        v->decl |= FF_DECL_NORMAL;
    }
    if (fvf & D3DFVF_PSIZE) {
        v->psize.present = 1; v->psize.comps = 1; v->psize.offset = (BYTE)off; v->psize.fmt = float_fmt(1);
        off += 4;
        v->decl |= FF_DECL_PSIZE;
    }
    if (fvf & D3DFVF_DIFFUSE) {         /* D3DCOLOR: bytes B, G, R, A */
        v->diffuse.present = 1; v->diffuse.comps = 4; v->diffuse.offset = (BYTE)off;
        v->diffuse.fmt = NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM |
                         NV50_3D_VERTEX_ARRAY_ATTRIB_BGRA;
        off += 4;
        v->decl |= FF_DECL_DIFFUSE;
    }
    if (fvf & D3DFVF_SPECULAR) {
        v->specular = v->diffuse;
        v->specular.present = 1; v->specular.comps = 4; v->specular.offset = (BYTE)off;
        v->specular.fmt = NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM |
                          NV50_3D_VERTEX_ARRAY_ATTRIB_BGRA;
        off += 4;
        v->decl |= FF_DECL_SPECULAR;
    }
    ntex = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    for (i = 0; i < ntex && i < 8; i++) {
        DWORD n = tcsize[(fvf >> (16 + 2 * i)) & 3];
        v->tc[i].present = 1; v->tc[i].comps = (BYTE)n; v->tc[i].offset = (BYTE)off; v->tc[i].fmt = float_fmt(n);
        v->tc_dims[i] = (BYTE)n;
        off += 4 * n;
    }
}

static const VELEM *elem_for(const FVFINFO *v, DWORD sem, DWORD idx)
{
    switch (sem) {
    case IR_SEM_POSITION:
    case IR_SEM_POSITIONT: return idx == 0 ? &v->pos : NULL;
    case IR_SEM_NORMAL: return idx == 0 ? &v->normal : NULL;
    case IR_SEM_PSIZE: return &v->psize;
    case IR_SEM_COLOR: return idx == 0 ? &v->diffuse : idx == 1 ? &v->specular : NULL;
    case IR_SEM_TEXCOORD: return idx < 8 ? &v->tc[idx] : NULL;
    }
    return NULL;
}

/* the vertex program's inputs from the vertices at gpu (count of them) */
static void bind_streams(const PROG *vp, DWORD fvf, DWORD stride, u64 gpu, DWORD count)
{
    struct pb *p = chan_pb();
    FVFINFO v;
    DWORD attrib[16], fetch_on = 0, k, a;
    u64 limit = gpu + (u64)stride * (count ? count : 1) - 1;
    parse_fvf(fvf, &v);
    for (a = 0; a < 16; a++) attrib[a] = 0x7e080010;           /* FLOAT 32_32_32_32 CONST: (0, 0, 0, 1) */
    for (k = 0; k < vp->info.ninput; k++) {
        const struct sh_nv50_varying *in = &vp->info.in[k];
        const VELEM *e = elem_for(&v, in->sem, in->sem_index);
        a = in->hw;
        if (a >= 16) continue;
        if (e && e->present) {
            attrib[a] = e->fmt | a;     /* stream a, offset 0: the stream address has the element offset */
            fetch_on |= 1u << a;
        }
    }
    pb_space(p, 20 + 16 * 8);
    pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_ATTRIB(0), 16);
    for (a = 0; a < 16; a++) pb_push(p, attrib[a]);
    for (k = 0; k < vp->info.ninput; k++) {
        const struct sh_nv50_varying *in = &vp->info.in[k];
        const VELEM *e = elem_for(&v, in->sem, in->sem_index);
        a = in->hw;
        if (a >= 16) continue;
        if (!(fetch_on & (1u << a))) {
            /* not in the vertices: D3D's defaults, diffuse white, the rest (0, 0, 0, 1) */
            float d = in->sem == IR_SEM_COLOR && in->sem_index == 0 ? 1.0f : 0.0f;
            pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
            pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(a), 4);
            pb_push(p, fui(d));
            pb_push(p, fui(d));
            pb_push(p, fui(d));
            pb_push(p, fui(1.0f));
            continue;
        }
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 3);
        pb_push(p, NV50_3D_VERTEX_ARRAY_FETCH_ENABLE | stride);
        pb_push64(p, gpu + e->offset);
        pb_begin(p, S3D, NV50_3D_VERTEX_ARRAY_LIMIT_HIGH(a), 2);
        pb_push64(p, limit);
    }
    for (a = 0; a < 16; a++)
        if (!(fetch_on & (1u << a))) {
            BOOL input = FALSE;
            for (k = 0; k < vp->info.ninput; k++) if (vp->info.in[k].hw == a) input = TRUE;
            if (!input) pb_method1(p, S3D, NV50_3D_VERTEX_ARRAY_FETCH(a), 0);
        }
}

/* ------------------------------------------------------------ constants */

static void upload_cb(DWORD buf, const PROG *pr, const float (*c)[4], DWORD napp, int fragment, DWORD space)
{
    static float cb[256][4];
    struct sh_program sp;
    DWORD n = pr->info.user_cb_vec4 ? pr->info.user_cb_vec4 : 1, size;
    if (n > 256) n = 256;               /* D2: no indexed vertex blending yet */
    as_program(pr, &sp);
    sh_nv50_build_user_cb(&sp, c, napp, cb, n);
    size = (n * 16 + 255) & ~255ul;
    g3d_cb_bind(chan_pb(), buf, d3dhw_cb_gpu() + (u64)buf * G3D_CB_MAX, size, fragment, space);
    g3d_cb_data(chan_pb(), buf, 0, (const u32 *)cb, n * 4, size / 4);
}

static void d3dcolor(DWORD c, float out[4])
{
    out[0] = (float)((c >> 16) & 0xFF) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFF) / 255.0f;
    out[2] = (float)(c & 0xFF) / 255.0f;
    out[3] = (float)(c >> 24) / 255.0f;
}

static void vs_constants(D3DCTX *c, const PROG *vp, const SURFREC *rt)
{
    static float k[256][4];
    float w = (float)(c->vw ? c->vw : rt->width), h = (float)(c->vh ? c->vh : rt->height);
    float x = (float)c->vx, y = (float)c->vy, fs = rsf(c, D3DRS_FOGSTART), fe = rsf(c, D3DRS_FOGEND);
    ZeroMemory(k, sizeof k);
    /* XYZRHW: screen -> clip (ffconst.h); D3D's pixel centres (pixel i
     * at x = i, at window x = i + 0.5) are the viewport's half pixel */
    k[FFVS_C_SCREEN_SCALE][0] = 2.0f / w;
    k[FFVS_C_SCREEN_SCALE][1] = -2.0f / h;
    k[FFVS_C_SCREEN_SCALE][2] = 1.0f;
    k[FFVS_C_SCREEN_OFFSET][0] = -1.0f - 2.0f * x / w;
    k[FFVS_C_SCREEN_OFFSET][1] = 1.0f + 2.0f * y / h;
    d3dcolor(c->rs[D3DRS_AMBIENT], k[FFVS_C_AMBIENT]);
    if (fe != fs) {
        k[FFVS_C_FOG][0] = fe;
        k[FFVS_C_FOG][1] = 1.0f / (fe - fs);
    }
    k[FFVS_C_FOG][2] = rsf(c, D3DRS_FOGDENSITY);
    k[FFVS_C_FOGSEL][0] = 1.0f;
    k[FFVS_C_POINT][0] = rsf(c, D3DRS_POINTSIZE);
    k[FFVS_C_POINT][1] = rsf(c, D3DRS_POINTSIZE_MIN);
    k[FFVS_C_POINT][2] = rsf(c, D3DRS_POINTSIZE_MAX);
    k[FFVS_C_POINTSCALE][0] = rsf(c, D3DRS_POINTSCALE_A);
    k[FFVS_C_POINTSCALE][1] = rsf(c, D3DRS_POINTSCALE_B);
    k[FFVS_C_POINTSCALE][2] = rsf(c, D3DRS_POINTSCALE_C);
    k[FFVS_C_POINTSCALE][3] = h;
    if (!(c->ff.decl & FF_DECL_XYZRHW)) tnl_constants(c, k, c->light_order);   /* D4 */
    upload_cb(0, vp, (const float (*)[4])k, 256, 0, SH_NV50_CB_USER);
}

static void ps_constants(D3DCTX *c, const PROG *fp)
{
    static float k[16][4];
    float fs = rsf(c, D3DRS_FOGSTART), fe = rsf(c, D3DRS_FOGEND);
    ZeroMemory(k, sizeof k);
    d3dcolor(c->rs[D3DRS_TEXTUREFACTOR], k[0]);
    d3dcolor(c->rs[D3DRS_FOGCOLOR], k[1]);
    if (fe != fs) {
        k[2][0] = fe;
        k[2][1] = 1.0f / (fe - fs);
    }
    k[2][2] = rsf(c, D3DRS_FOGDENSITY);
    upload_cb(1, fp, (const float (*)[4])k, 16, 1, SH_NV50_CB_USER);
    if (fp->info.bumpenv_mask) {        /* bump-env matrices and luminance scale/offset: aux c-space, buffer 2 */
        static float be[16][4], cb[16][4];
        struct sh_program sp;
        DWORD s;
        for (s = 0; s < 8; s++) {
            const DWORD *t = c->ts[s];
            be[2 * s][0] = dwf(t[D3DTSS_BUMPENVMAT00]);
            be[2 * s][1] = dwf(t[D3DTSS_BUMPENVMAT01]);
            be[2 * s][2] = dwf(t[D3DTSS_BUMPENVMAT10]);
            be[2 * s][3] = dwf(t[D3DTSS_BUMPENVMAT11]);
            be[2 * s + 1][0] = dwf(t[D3DTSS_BUMPENVLSCALE]);
            be[2 * s + 1][1] = dwf(t[D3DTSS_BUMPENVLOFFSET]);
            be[2 * s + 1][2] = be[2 * s + 1][3] = 0.0f;
        }
        as_program(fp, &sp);
        sh_nv50_build_aux_cb(&sp, (const float (*)[4])be, cb, 16);
        g3d_cb_bind(chan_pb(), 2, d3dhw_cb_gpu() + 2u * G3D_CB_MAX, 256, 1, SH_NV50_CB_AUX);
        g3d_cb_data(chan_pb(), 2, 0, (const u32 *)cb, 64, 64);
    }
}

/* --------------------------------------------- render states, viewport */

static DWORD gl_cmp(DWORD d3dcmp)       /* D3DCMP_NEVER..ALWAYS = GL's order */
{
    return d3dcmp >= 1 && d3dcmp <= 8 ? 0x200 + d3dcmp - 1 : 0x207;
}

static DWORD gl_blend_gl(DWORD b, BOOL alpha);

/* G80_BLEND_FACTOR (rnndb nv_3ddefs.xml; Mesa nv50_blend_fac): GL's
 * factor numbers with 0x4000 */
static DWORD gl_blend(DWORD b, BOOL alpha)
{
    return 0x4000u | gl_blend_gl(b, alpha);
}

static DWORD gl_blend_gl(DWORD b, BOOL alpha)
{
    switch (b) {
    case D3DBLEND_ZERO: return 0x0000;
    case D3DBLEND_ONE: return 0x0001;
    case D3DBLEND_SRCCOLOR: return alpha ? 0x0302 : 0x0300;
    case D3DBLEND_INVSRCCOLOR: return alpha ? 0x0303 : 0x0301;
    case D3DBLEND_SRCALPHA: return 0x0302;
    case D3DBLEND_INVSRCALPHA: return 0x0303;
    case D3DBLEND_DESTALPHA: return 0x0304;
    case D3DBLEND_INVDESTALPHA: return 0x0305;
    case D3DBLEND_DESTCOLOR: return alpha ? 0x0304 : 0x0306;
    case D3DBLEND_INVDESTCOLOR: return alpha ? 0x0305 : 0x0307;
    case D3DBLEND_SRCALPHASAT: return 0x0308;
    }
    return 0x0001;
}

static DWORD gl_blendop(DWORD op)
{
    switch (op) {
    case D3DBLENDOP_SUBTRACT: return 0x800a;
    case D3DBLENDOP_REVSUBTRACT: return 0x800b;
    case D3DBLENDOP_MIN: return 0x8007;
    case D3DBLENDOP_MAX: return 0x8008;
    }
    return 0x8006;
}

/* D3DSTENCILOP_* to GL's numbers (nvgl_stencil_op) */
static DWORD gl_stencil_op(DWORD op)
{
    switch (op) {
    case D3DSTENCILOP_ZERO: return 0x0000;
    case D3DSTENCILOP_REPLACE: return 0x1e01;
    case D3DSTENCILOP_INCRSAT: return 0x1e02;
    case D3DSTENCILOP_DECRSAT: return 0x1e03;
    case D3DSTENCILOP_INVERT: return 0x150a;
    case D3DSTENCILOP_INCR: return 0x8507;
    case D3DSTENCILOP_DECR: return 0x8508;
    }
    return 0x1e00;                      /* KEEP */
}

static void emit_rs(D3DCTX *c)
{
    struct pb *p = chan_pb();
    BOOL z = d3dhw_bound_z() != NULL;
    DWORD src = c->rs[D3DRS_SRCBLEND], dst = c->rs[D3DRS_DESTBLEND], cull = c->rs[D3DRS_CULLMODE], fill, cw;
    /* DX6 BOTHSRCALPHA / BOTHINVSRCALPHA: source and destination together */
    if (src == D3DBLEND_BOTHSRCALPHA) { src = D3DBLEND_SRCALPHA; dst = D3DBLEND_INVSRCALPHA; }
    else if (src == D3DBLEND_BOTHINVSRCALPHA) { src = D3DBLEND_INVSRCALPHA; dst = D3DBLEND_SRCALPHA; }
    pb_space(p, 80);
    m1(NV50_3D_DEPTH_TEST_ENABLE, z && c->rs[D3DRS_ZENABLE] != 0);
    m1(NV50_3D_DEPTH_WRITE_ENABLE, z && c->rs[D3DRS_ZENABLE] != 0 && c->rs[D3DRS_ZWRITEENABLE] != 0);
    m1(NV50_3D_DEPTH_TEST_FUNC, gl_cmp(c->rs[D3DRS_ZFUNC]));
    /* stencil (nv50_zsa_state_create), with a buffer that has it */
    if (z && d3dhw_bound_z()->zfmt == NV_G80_ZETA_FORMAT_Z32_S8_X24_FLOAT && c->rs[D3DRS_STENCILENABLE]) {
        pb_begin(p, S3D, NV50_3D_STENCIL_ENABLE, 8);
        pb_push(p, 1);
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILFAIL]));
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILZFAIL]));
        pb_push(p, gl_stencil_op(c->rs[D3DRS_STENCILPASS]));
        pb_push(p, gl_cmp(c->rs[D3DRS_STENCILFUNC]));
        pb_push(p, c->rs[D3DRS_STENCILREF] & 0xFF);
        pb_push(p, c->rs[D3DRS_STENCILWRITEMASK] & 0xFF);
        pb_push(p, c->rs[D3DRS_STENCILMASK] & 0xFF);
    } else {
        m1(NV50_3D_STENCIL_ENABLE, 0);
    }
    m1(NV50_3D_STENCIL_TWO_SIDE_ENABLE, 0);
    /* D3D's triangles are clockwise on screen (y down) when they face the
     * viewer; window y here is D3D's y (SCREEN_Y_CONTROL 0) */
    cw = NV50_3D_FRONT_FACE_CW;
    pb_begin(p, S3D, NV50_3D_CULL_FACE_ENABLE, 3);
    pb_push(p, cull == D3DCULL_CW || cull == D3DCULL_CCW);
    pb_push(p, cw);
    pb_push(p, cull == D3DCULL_CW ? NV50_3D_CULL_FACE_FRONT : NV50_3D_CULL_FACE_BACK);
    m1(NV50_3D_SHADE_MODEL, c->rs[D3DRS_SHADEMODE] == D3DSHADE_FLAT ? NV50_3D_SHADE_MODEL_FLAT : NV50_3D_SHADE_MODEL_SMOOTH);
    fill = c->rs[D3DRS_FILLMODE] == D3DFILL_POINT ? NV50_3D_POLYGON_MODE_FRONT_POINT
         : c->rs[D3DRS_FILLMODE] == D3DFILL_WIREFRAME ? NV50_3D_POLYGON_MODE_FRONT_LINE : NV50_3D_POLYGON_MODE_FRONT_FILL;
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 2);
    pb_push(p, fill);
    pb_push(p, fill);
    m1(NV50_3D_BLEND_ENABLE(0), c->rs[D3DRS_ALPHABLENDENABLE] != 0);
    pb_begin(p, S3D, NV50_3D_BLEND_EQUATION_RGB, 5);
    pb_push(p, gl_blendop(c->rs[D3DRS_BLENDOP]));
    pb_push(p, gl_blend(src, FALSE));
    pb_push(p, gl_blend(dst, FALSE));
    pb_push(p, gl_blendop(c->rs[D3DRS_BLENDOP]));
    pb_push(p, gl_blend(src, TRUE));
    m1(NV50_3D_BLEND_FUNC_DST_ALPHA, gl_blend(dst, TRUE));
    m1(NV50_3D_ALPHA_TEST_ENABLE, c->rs[D3DRS_ALPHATESTENABLE] != 0);
    m1(NV50_3D_ALPHA_TEST_REF, fui((float)(c->rs[D3DRS_ALPHAREF] & 0xFF) / 255.0f));
    m1(NV50_3D_ALPHA_TEST_FUNC, gl_cmp(c->rs[D3DRS_ALPHAFUNC]));
    {
        DWORD cw_ = c->rs[D3DRS_COLORWRITEENABLE];
        m1(NV50_3D_COLOR_MASK(0), ((cw_ & 1) ? 0x0001u : 0) | ((cw_ & 2) ? 0x0010u : 0) | ((cw_ & 4) ? 0x0100u : 0) |
                                      ((cw_ & 8) ? 0x1000u : 0));
    }
}

static void emit_viewport(D3DCTX *c, const SURFREC *rt)
{
    struct pb *p = chan_pb();
    DWORD x = c->vx, y = c->vy, w = c->vw ? c->vw : rt->width, h = c->vh ? c->vh : rt->height;
    BOOL rhw = (c->ff.decl & FF_DECL_XYZRHW) != 0;
    /* depth: XYZRHW z is the depth itself; clip-space z [0, 1] maps to
     * the viewport's MinZ..MaxZ (ZRANGE) */
    float zs = rhw ? 1.0f : c->zmax - c->zmin, zt = rhw ? 0.0f : c->zmin;
    if (x + w > rt->width) w = rt->width > x ? rt->width - x : 0;
    if (y + h > rt->height) h = rt->height > y ? rt->height - y : 0;
    pb_space(p, 30);
    if (!st.d2_init) {                  /* Mesa's settings for a viewport transform (screen.c:596-607) */
        m1(NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
        m1(NV50_3D_VIEW_VOLUME_CLIP_CTRL, NV50_3D_VIEW_VOLUME_CLIP_CTRL_UNK7 | 0x1000);
        st.d2_init = TRUE;
    }
    /* window = ndc * scale + translate: D3D's screen coordinates plus half
     * a pixel (D3D's pixel centres are integers, the hardware's at .5) */
    pb_begin(p, S3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    pb_push(p, fui((float)w * 0.5f));
    pb_push(p, fui(-(float)h * 0.5f));
    pb_push(p, fui(zs));
    pb_begin(p, S3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    pb_push(p, fui((float)x + (float)w * 0.5f + 0.5f));
    pb_push(p, fui((float)y + (float)h * 0.5f + 0.5f));
    pb_push(p, fui(zt));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(rhw ? 0.0f : c->zmin));
    pb_push(p, fui(rhw ? 1.0f : c->zmax));
    st.vp_rhw = rhw;
    pb_begin(p, S3D, NV50_3D_VIEWPORT_HORIZ(0), 2);   /* also what clears cover */
    pb_push(p, x | w << 16);
    pb_push(p, y | h << 16);
    pb_begin(p, S3D, NV50_3D_SCISSOR_HORIZ(0), 2);    /* D3D clips to the viewport */
    pb_push(p, x | (x + w) << 16);
    pb_push(p, y | (y + h) << 16);
}

/* ----------------------------------------------------------- the draw */

static struct {
    const BYTE *base;                   /* this DrawPrimitives2 call's vertices */
    DWORD stride, fvf, count;
    u64 gpu;                            /* their copy in the vertex ring, 0 = not yet */
    BOOL drew;
} call;

void d3d_vertices(D3DCTX *c, const BYTE *base, DWORD stride, DWORD fvf, DWORD count)
{
    (void)c;
    call.base = base;
    call.stride = stride;
    call.fvf = fvf;
    call.count = count;
    call.gpu = 0;
    call.drew = FALSE;
}

static void vtx_flush(void);

/* everything a draw needs; FALSE: nothing to draw into, or no programs */
static BOOL prepare(D3DCTX *c, BOOL points)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    u8 order[FF_MAX_LIGHTS];
    PROG *vp, *fp;
    FVFINFO v;
    SURFREC *rt = d3dhw_bind(c);
    DWORD i;
    if (!rt) return FALSE;
    if (st.owner != c || d3dhw_fb_changed) {
        c->dirty |= D3DDIRTY_ALL;
        st.owner = c;
        st.vp = st.fp = NULL;
        st.vtx_gpu = 0;
        d3dhw_fb_changed = FALSE;
    }
    parse_fvf(call.fvf, &v);
    c->ff.decl = v.decl;
    for (i = 0; i < FF_MAX_STAGES; i++) {
        c->ff.decl_tc_dims[i] = v.tc_dims[i];
        c->ff.tex_target[i] = 0;
    }
    /* textures of the stages up to the first disabled one */
    for (i = 0; i < FF_MAX_STAGES && c->ff.tss[i].colorop != D3DTOP_DISABLE; i++)
        c->ff.tex_target[i] = (u8)d3dtex_target(c, i);
    if (c->ff.decl & FF_DECL_XYZRHW) c->ff.nlights = 0;
    else tnl_lights(c);                 /* D4 */
    if (((c->ff.decl & FF_DECL_XYZRHW) != 0) != st.vp_rhw) c->dirty |= D3DDIRTY_VIEWPORT | D3DDIRTY_VSCONST;
    c->ff.draw_points = points;
    c->ff.vs_is_ff = 1;
    c->ff.ps_is_ff = 1;
    ff_build_keys(&c->ff, &vk, &pk, order);
    CopyMemory(c->light_order, order, sizeof order);
    vp = get_prog(0, &vk, sizeof vk);
    fp = get_prog(1, &pk, sizeof pk);
    if (!vp || !fp) return FALSE;
    if (vp != st.vp || fp != st.fp) {
        struct sh_program sv, sf;
        struct sh_nv50_linkage lk;
        struct sh_diag d;
        as_program(vp, &sv);
        as_program(fp, &sf);
        if (sh_nv50_link(&sv, &sf, &lk, &d) != SH_OK) {
            hal_log("3D: programs do not link: %s", d.msg);
            return FALSE;
        }
        g3d_programs(chan_pb(), &vp->info, vp->off, &fp->info, fp->off, &lk);
        if (vp != st.vp) { c->dirty |= D3DDIRTY_VSCONST; st.vtx_gpu = 0; }
        if (fp != st.fp) c->dirty |= D3DDIRTY_PSCONST;
        st.vp = vp;
        st.fp = fp;
    }
    for (i = 0; i < FF_MAX_STAGES; i++)
        if (fp->info.sampler_mask & (1u << i)) d3dtex_bind(c, i);
    if (c->dirty & D3DDIRTY_RS) emit_rs(c);
    if (c->dirty & D3DDIRTY_VIEWPORT) { emit_viewport(c, rt); c->dirty |= D3DDIRTY_VSCONST; }
    if (c->dirty & D3DDIRTY_VSCONST) vs_constants(c, vp, rt);
    if (c->dirty & D3DDIRTY_PSCONST) ps_constants(c, fp);
    c->dirty = 0;
    /* the call's vertices into the ring, once */
    if (!call.gpu && call.base && call.count) {
        DWORD bytes = call.count * call.stride;
        BYTE *dst = d3dhw_ring(bytes, &call.gpu);
        if (!dst) { hal_log("3D: %lu bytes of vertices do not fit the ring", bytes); return FALSE; }
        CopyMemory(dst, call.base, bytes);
        vtx_flush();
    }
    if (!call.gpu) return FALSE;
    if (st.vtx_gpu != call.gpu || st.vtx_fvf != call.fvf || st.vtx_stride != call.stride) {
        bind_streams(vp, call.fvf, call.stride, call.gpu, call.count);
        st.vtx_gpu = call.gpu;
        st.vtx_fvf = call.fvf;
        st.vtx_stride = call.stride;
    }
    return TRUE;
}

/* The CPU wrote vertex data the GPU is about to fetch: the vertex fetch
 * may still hold what it read at those addresses on the ring's last lap.
 * Mesa does the same after every upload of user vertex data
 * (nv50_vbo.c: vbo_dirty -> VERTEX_ARRAY_FLUSH before the draw). Without
 * it 3DMark2000's monks had vertices from elsewhere in some frames
 * (2026-11-03). */
static void vtx_flush(void)
{
    struct pb *p = chan_pb();
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_ARRAY_FLUSH, 0);
}

static void draw_arrays(DWORD prim, DWORD first, DWORD count)
{
    struct pb *p = chan_pb();
    if (!count) return;
    pb_space(p, 8);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    pb_begin(p, S3D, NV50_3D_VERTEX_BUFFER_FIRST, 2);
    pb_push(p, first);
    pb_push(p, count);
    m1(NV50_3D_VERTEX_END_GL, 0);
}

/* indices: n of them, `step` WORDs apart (INDEXEDTRIANGLELIST has a
 * fourth word per triangle), relative to base */
static void draw_indexed(DWORD prim, const WORD *idx, DWORD n, DWORD per, DWORD step, DWORD base)
{
    struct pb *p = chan_pb();
    DWORD i, k, list[2], nl = 0;
    if (!n) return;
    pb_space(p, 8);
    m1(NV50_3D_VB_ELEMENT_BASE, base);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    /* pairs into VB_ELEMENT_U16, an odd last one alone */
    for (i = 0; i < n; i++) {
        DWORD v = idx[(i / per) * step + i % per];
        list[nl++] = v;
        if (nl == 2) {
            pb_space(p, 4);
            pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U16, list[0] | list[1] << 16);
            nl = 0;
        }
    }
    for (k = 0; k < nl; k++) {
        pb_space(p, 4);
        pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U32, list[k]);
    }
    pb_space(p, 4);
    m1(NV50_3D_VERTEX_END_GL, 0);
    m1(NV50_3D_VB_ELEMENT_BASE, 0);
}

/* IMM tokens: vertices inline in the command buffer */
static void draw_inline(D3DCTX *c, DWORD prim, const BYTE *v, DWORD count)
{
    DWORD bytes = count * call.stride;
    u64 gpu;
    BYTE *dst;
    if (!count || !st.vp) return;
    dst = d3dhw_ring(bytes, &gpu);
    if (!dst) return;
    CopyMemory(dst, v, bytes);
    vtx_flush();
    bind_streams(st.vp, call.fvf, call.stride, gpu, count);
    st.vtx_gpu = 0;                     /* the call's own vertices are bound again for the next token */
    draw_arrays(prim, 0, count);
    (void)c;
}

void d3d_draw_token(D3DCTX *c, const D3DHAL_DP2COMMAND *cmd)
{
    const BYTE *p = (const BYTE *)(cmd + 1), *imm = (const BYTE *)(((DWORD)p + 3) & ~3ul);
    DWORD n = cmd->wPrimitiveCount, i;
    BOOL points = cmd->bCommand == D3DDP2OP_POINTS;
    if (!n || !prepare(c, points)) return;
    call.drew = TRUE;
    switch (cmd->bCommand) {
    case D3DDP2OP_POINTS:
        for (i = 0; i < n; i++) {
            const D3DHAL_DP2POINTS *q = (const D3DHAL_DP2POINTS *)p + i;
            draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS, q->wVStart, q->wCount);
        }
        break;
    case D3DDP2OP_LINELIST:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, *(const WORD *)p, 2 * n);
        break;
    case D3DDP2OP_LINESTRIP:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP, *(const WORD *)p, n + 1);
        break;
    case D3DDP2OP_TRIANGLELIST:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, *(const WORD *)p, 3 * n);
        break;
    case D3DDP2OP_TRIANGLESTRIP:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP, *(const WORD *)p, n + 2);
        break;
    case D3DDP2OP_TRIANGLEFAN:
        draw_arrays(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, *(const WORD *)p, n + 2);
        break;
    case D3DDP2OP_INDEXEDLINELIST:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, (const WORD *)p, 2 * n, 2, 2, 0);
        break;
    case D3DDP2OP_INDEXEDLINESTRIP:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP, (const WORD *)p, n + 1, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLELIST:  /* v1 v2 v3 and an edge-flag word per triangle */
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, (const WORD *)p, 3 * n, 3, 4, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLESTRIP:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP, (const WORD *)p, n + 2, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLEFAN:
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, (const WORD *)p, n + 2, 1, 1, 0);
        break;
    case D3DDP2OP_INDEXEDTRIANGLELIST2: {
        WORD start = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES, (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX)), 3 * n,
                     3, 3, start);
        break;
    }
    case D3DDP2OP_INDEXEDLINELIST2: {
        WORD start = ((const D3DHAL_DP2STARTVERTEX *)p)->wVStart;
        draw_indexed(NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, (const WORD *)(p + sizeof(D3DHAL_DP2STARTVERTEX)), 2 * n, 2,
                     2, start);
        break;
    }
    case D3DDP2OP_TRIANGLEFAN_IMM:
        draw_inline(c, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN, imm + sizeof(D3DHAL_DP2TRIANGLEFAN_IMM), n + 2);
        break;
    case D3DDP2OP_LINELIST_IMM:
        draw_inline(c, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES, imm, 2 * n);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------- DX8 draws (D7) */

/* D3DPRIMITIVETYPE and a primitive count: the GPU's primitive, vertices */
static BOOL prim8(DWORD pt, DWORD n, DWORD *prim, DWORD *nverts)
{
    switch (pt) {
    case D3DPT_POINTLIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_POINTS; *nverts = n; break;
    case D3DPT_LINELIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINES; *nverts = 2 * n; break;
    case D3DPT_LINESTRIP: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_LINE_STRIP; *nverts = n + 1; break;
    case D3DPT_TRIANGLELIST: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLES; *nverts = 3 * n; break;
    case D3DPT_TRIANGLESTRIP: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_STRIP; *nverts = n + 2; break;
    case D3DPT_TRIANGLEFAN: *prim = NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_TRIANGLE_FAN; *nverts = n + 2; break;
    default: return FALSE;
    }
    return n != 0;
}

/* n indices of istride bytes (2 or 4) at ib, each minus sub, inline in
 * the push buffer (VB_ELEMENT_U16 takes two per word, the odd one first
 * through U32); at most 2047 words per method header */
static void draw_elements(DWORD prim, const BYTE *ib, DWORD istride, DWORD n, DWORD sub)
{
    struct pb *p = chan_pb();
    DWORD i = 0, j, k;
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_BEGIN_GL, prim);
    if (istride == 4) {
        const DWORD *x = (const DWORD *)ib;
        while (i < n) {
            k = n - i < 2047 ? n - i : 2047;
            pb_space(p, k + 1);
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U32, k);
            for (j = 0; j < k; j++) pb_push(p, x[i++] - sub);
        }
    } else {
        const WORD *x = (const WORD *)ib;
        if (n & 1) {
            pb_space(p, 2);
            pb_method1(p, S3D, NV50_3D_VB_ELEMENT_U32, (DWORD)x[i++] - sub);
        }
        while (i < n) {
            k = (n - i) / 2 < 2047 ? (n - i) / 2 : 2047;
            pb_space(p, k + 1);
            pb_begin_ni(p, S3D, NV50_3D_VB_ELEMENT_U16, k);
            for (j = 0; j < k; j++, i += 2) pb_push(p, (((DWORD)x[i] - sub) & 0xFFFF) | ((DWORD)x[i + 1] - sub) << 16);
        }
    }
    pb_space(p, 2);
    m1(NV50_3D_VERTEX_END_GL, 0);
}

/* A DX8 draw (DRAWPRIMITIVE and relatives) of the FVF vertices of stream
 * 0: vb is the first vertex the draw can use, n_v of them (non-indexed:
 * the primitive's own count). With indices, index - sub numbers a vertex
 * from vb. The vertices go into the ring like a DX7 call's; the call's own
 * (DX7 tokens in the same DrawPrimitives2) are bound again afterwards. */
void d3d_draw8(D3DCTX *c, DWORD pt, DWORD nprims, const BYTE *vb, DWORD stride, DWORD n_v, const BYTE *ib,
               DWORD istride, DWORD sub)
{
    const BYTE *base = call.base;
    DWORD st_ = call.stride, fvf = call.fvf, count = call.count, prim, nverts;
    u64 gpu = call.gpu;
    static DWORD trace;
    if (!vb || !stride || !prim8(pt, nprims, &prim, &nverts)) return;
    if (trace < 12) hal_log("  d3d_draw8: prim %lu, %lu vertices of %lu bytes from %08lx", pt, ib ? n_v : nverts, stride,
                            (DWORD)vb);
    call.base = vb;
    call.stride = stride;
    call.fvf = c->fvf8;
    call.count = ib ? n_v : nverts;
    call.gpu = 0;
    if (call.count && prepare(c, pt == D3DPT_POINTLIST)) {
        call.drew = TRUE;
        if (trace < 12) hal_log("  d3d_draw8: prepared, ring %08lx%08lx", (DWORD)(call.gpu >> 32), (DWORD)call.gpu);
        if (ib) draw_elements(prim, ib, istride, nverts, sub);
        else draw_arrays(prim, 0, nverts);
    }
    if (trace < 12) hal_log("  d3d_draw8: done");
    trace++;
    call.base = base;
    call.stride = st_;
    call.fvf = fvf;
    call.count = count;
    call.gpu = gpu;
}

void d3d_draw_flush(D3DCTX *c)
{
    SURFREC *rt;
    DWORD seq;
    if (!call.drew) return;
    call.drew = FALSE;
    rt = c->rt ? surf_of(c->rt->lpGbl) : NULL;
    if (!(seq = chan_submit())) return;
    d3dhw_ring_fence(seq);
    if (rt) {
        rt->sh_gpu_newer = TRUE;
        rt->last_seq = seq;
    }
    if (d3dhw_bound_z()) d3dhw_bound_z()->last_seq = seq;
}
