/*
 * zpass.c - a 16-bit Z buffer's lock, converted on the card (hal32/README.md
 * D1; d3d/shadow.c zeta_resolve, docs/hw/STATUS.md 2026-11-13).
 *
 * The depth (block-linear Z32_FLOAT, kind 0x40) is bound as texture 0 of
 * the fragment stage, as Mesa samples Z32_FLOAT (TIC COMPONENTS ZF32, R
 * FLOAT; nv50_formats.c), with unnormalised coordinates and point
 * sampling, and one quad over the buffer runs the internal program
 * SH_INT_ZCONV16_FP (shader/frontend/internal.c): each pixel fetches its
 * own depth at the fragment position and writes D3D's 16-bit value, the
 * exact rule of d3d/zconv.h, into an R16_UNORM target, block-linear in
 * VRAM (kind 0x70; a pitch-linear target took 1.45 ms instead of 0.64 at
 * 1600x1200, one in system memory 20 ms). The pass binds no Z buffer
 * (it needs none). The caller copies the result out with M2MF.
 *
 * On the card (shader-gpu zconv, 2026-11-13): 1.92 million depths (every
 * whole step, every rounding edge and two floats on each side of it,
 * the specials, random bit patterns) give exactly zconv.h's values, also
 * through an R32_FLOAT TIC, into pitch-linear targets in VRAM and system
 * memory, and for a depth the ROP wrote in the same batch.
 *
 * Runs only inside a Lock (or a partial depth fill) of a Z buffer drawn
 * into since its last lock; nothing here is emitted or allocated for an
 * application that never locks its Z buffer. The programs are compiled
 * at the first such lock and kept at D3D_CODE_INTERNAL of the code
 * segments (the program cache stays below it) until the 3D context's
 * buffers are made again (d3dhw_epoch). The pass leaves the 3D state as
 * a dropped batch would (d3dhw_state_lost): the next draw emits its
 * targets, programs, render states, viewport, textures and vertex
 * streams again.
 */
#include "d3d/d3d.h"
#include "g3d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"
#include "ir/ir.h"

#define S3D NV50_SUBCH_3D
/* the depth's TIC and TSC entries: the last of each table (texture.c
 * uses TIC 0..1023 and TSC 0..511 of the 2048) */
#define ZP_TIC 2047u
#define ZP_TSC 2047u

static struct {
    DWORD epoch;                        /* d3dhw_epoch the programs were placed for, 0 = none */
    BOOL  failed;                       /* they do not compile or link: the CPU converts (logged once) */
    struct sh_nv50_info vi, fi;         /* defs NULL: the programs have none */
    struct sh_nv50_linkage lk;
    DWORD attr;                         /* the vertex program's position attribute */
    u64   tic_gpu;                      /* what TIC ZP_TIC holds (with tic_epoch) */
    DWORD tic_w, tic_h, tic_epoch;
    DWORD n_log;
} zp;

static u32 fui(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static void m1(DWORD mthd, DWORD v)
{
    pb_method1(chan_pb(), S3D, mthd, v);
}

/* one program into its segment's internal area; FALSE: does not fit */
static BOOL place(const struct sh_program *p, DWORD seg)
{
    DWORD *dst;
    if (p->code_words * 4 > D3D_CODE_INTERNAL_SIZE || p->nv50.ndef) return FALSE;
    dst = (DWORD *)(d3dhw_code_cpu() + seg + D3D_CODE_INTERNAL);
    CopyMemory(dst, p->code, p->code_words * 4);
    (void)*(volatile DWORD *)&dst[p->code_words - 1];  /* the writes land before what follows */
    return TRUE;
}

static BOOL programs(DWORD epoch)
{
    struct sh_program vp, fp;
    struct sh_diag d;
    BOOL ok;
    if (zp.epoch == epoch) return TRUE;
    if (zp.failed) return FALSE;
    ZeroMemory(&vp, sizeof vp);
    ZeroMemory(&fp, sizeof fp);
    ok = sh_compile_internal(SH_INT_POS_VP, &vp, &d) == SH_OK && sh_compile_internal(SH_INT_ZCONV16_FP, &fp, &d) == SH_OK &&
         sh_nv50_link(&vp, &fp, &zp.lk, &d) == SH_OK;
    if (ok && (!place(&vp, G3D_VP_SEG) || !place(&fp, G3D_FP_SEG))) {
        ok = FALSE;
        d.msg[0] = 0;
    }
    if (ok) {
        zp.vi = vp.nv50;
        zp.fi = fp.nv50;
        zp.vi.defs = zp.fi.defs = NULL;
        zp.attr = vp.nv50.in[0].hw;
        zp.epoch = epoch;
        if (!zp.n_log++) hal_log("Z lock on the card: programs %lu + %lu instructions at %lx of the code segments",
                                 vp.nv50.instructions, fp.nv50.instructions, (DWORD)D3D_CODE_INTERNAL);
    } else {
        zp.failed = TRUE;
        hal_log("Z lock on the card: the programs do not compile or fit (%s): the CPU converts", d.msg);
    }
    sh_program_free(&vp);
    sh_program_free(&fp);
    return ok;
}

/* TIC / TSC entry ZP_TIC / ZP_TSC for z's depth (Mesa nv50_create_texture_view
 * with NV50_TEXVIEW_SCALED_COORDS, as its blitter samples; the sampler of
 * nv50_sampler_state_create, nearest, clamped). Rewritten only when the
 * buffer changed: the pass that read the old one is done (every resolve
 * waits for its copies). */
static void tic(const SURFREC *z, DWORD epoch)
{
    DWORD *e, *k;
    if (zp.tic_epoch == epoch && zp.tic_gpu == z->gpu && zp.tic_w == z->width && zp.tic_h == z->height) return;
    e = (DWORD *)(d3dhw_txc_cpu() + ZP_TIC * 32);
    e[0] = NV_TIC_0_COMPONENTS_SIZES_ZF32 | NV_G80_TIC_TYPE_FLOAT << NV_TIC_0_R_DATA_TYPE__SHIFT |
           NV_G80_TIC_TYPE_UINT << NV_TIC_0_G_DATA_TYPE__SHIFT | NV_G80_TIC_TYPE_UINT << NV_TIC_0_B_DATA_TYPE__SHIFT |
           NV_G80_TIC_TYPE_UINT << NV_TIC_0_A_DATA_TYPE__SHIFT | NV_G80_TIC_SOURCE_R << NV_TIC_0_X_SOURCE__SHIFT |
           NV_G80_TIC_SOURCE_R << NV_TIC_0_Y_SOURCE__SHIFT | NV_G80_TIC_SOURCE_R << NV_TIC_0_Z_SOURCE__SHIFT |
           NV_G80_TIC_SOURCE_ONE_FLOAT << NV_TIC_0_W_SOURCE__SHIFT;
    e[1] = (DWORD)z->gpu;
    e[2] = 0x00001000u | NV_TIC_2_BORDER_SOURCE_COLOR | NV_TIC_2_TEXTURE_TYPE_TWO_D_NO_MIPMAP | NV_TIC_2_LAYOUT_BLOCKLINEAR |
           ((DWORD)(z->gpu >> 32) & 0xFF);      /* tile mode 0, no NORMALIZED_COORDS: texel coordinates */
    e[3] = 0x00300000;
    e[4] = 0x80000000u | z->width;
    e[5] = z->height | 1u << 16;
    e[6] = 0x03000000;
    e[7] = 0;
    (void)*(volatile DWORD *)&e[7];
    k = (DWORD *)(d3dhw_txc_cpu() + G3D_TSC_OFF + ZP_TSC * 32);
    k[0] = 0x00026000u | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_U__SHIFT |
           NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_V__SHIFT | NV_G80_TSC_WRAP_CLAMP_TO_EDGE << NV_TSC_0_ADDRESS_P__SHIFT;
    k[1] = NV_TSC_1_MAG_FILTER_NEAREST | NV_TSC_1_MIN_FILTER_NEAREST | NV_TSC_1_MIP_FILTER_NONE;
    k[2] = k[3] = k[4] = k[5] = k[6] = k[7] = 0;
    (void)*(volatile DWORD *)&k[7];
    zp.tic_gpu = z->gpu;
    zp.tic_w = z->width;
    zp.tic_h = z->height;
    zp.tic_epoch = epoch;
}

BOOL zpass_convert(SURFREC *z, u64 dst)
{
    struct pb *p = chan_pb();
    struct g3d_rt t;
    DWORD epoch = d3dhw_epoch(), i;
    float w = (float)z->width, h = (float)z->height;
    static const float corner[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };
    if (!epoch || z->ms > 1 || z->zfmt != NV_G80_ZETA_FORMAT_Z32_FLOAT || !programs(epoch)) return FALSE;
    tic(z, epoch);
    /* TIC/TSC caches, GRAPH_SERIALIZE (the frame's depth writes have landed),
     * the texture cache: Mesa's texture barrier after drawing into a
     * surface it then samples */
    g3d_tex_flush(p);
    g3d_tex_bind(p, 2, 0, ZP_TIC, ZP_TSC);
    t.addr = dst;
    t.format = NV_G80_SURFACE_FORMAT_R16_UNORM;
    t.tiled = 1;
    t.pitch = 0;
    g3d_targets(p, 1, &t, z->width, z->height, 0, 0);  /* scissor and viewport rectangle: the whole buffer */
    g3d_zeta(p, 0, 0, z->width, z->height, 0, 0);      /* no Z: depth test and writes off */
    g3d_ms_mode(p, NV50_3D_MULTISAMPLE_MODE_1X1);
    g3d_sample_mask(p, 0xFFFF);                         /* the application's mask may leave out sample 0 */
    pb_space(p, 48);
    m1(NV50_3D_MULTISAMPLE_ENABLE, 0);
    m1(NV50_3D_BLEND_ENABLE(0), 0);
    m1(NV50_3D_COLOR_MASK(0), 0x0001);                 /* R */
    m1(NV50_3D_ALPHA_TEST_ENABLE, 0);
    m1(NV50_3D_STENCIL_ENABLE, 0);
    m1(NV50_3D_CULL_FACE_ENABLE, 0);
    pb_begin(p, S3D, NV50_3D_POLYGON_MODE_FRONT, 2);
    pb_push(p, NV50_3D_POLYGON_MODE_FRONT_FILL);
    pb_push(p, NV50_3D_POLYGON_MODE_BACK_FILL);
    /* the viewport transform as the HAL's draws have it (draw.c
     * emit_viewport), [-1, 1] onto the buffer: the quad's corners on the
     * buffer's edges, every pixel centre inside */
    m1(NV50_3D_VIEWPORT_TRANSFORM_EN, 1);
    m1(NV50_3D_VIEW_VOLUME_CLIP_CTRL, NV50_3D_VIEW_VOLUME_CLIP_CTRL_UNK7 | 0x1000);
    pb_begin(p, S3D, NV50_3D_VIEWPORT_SCALE_X(0), 3);
    pb_push(p, fui(w * 0.5f));
    pb_push(p, fui(h * 0.5f));
    pb_push(p, fui(1.0f));
    pb_begin(p, S3D, NV50_3D_VIEWPORT_TRANSLATE_X(0), 3);
    pb_push(p, fui(w * 0.5f));
    pb_push(p, fui(h * 0.5f));
    pb_push(p, fui(0.0f));
    pb_begin(p, S3D, NV50_3D_DEPTH_RANGE_NEAR(0), 2);
    pb_push(p, fui(0.0f));
    pb_push(p, fui(1.0f));
    g3d_programs(p, &zp.vi, D3D_CODE_INTERNAL, &zp.fi, D3D_CODE_INTERNAL, &zp.lk);
    /* the position as an immediate attribute (g3d_init's way; draw.c
     * bind_streams sets every attribute again for the next draw) */
    pb_space(p, 40);
    m1(NV50_3D_VERTEX_ARRAY_ATTRIB(zp.attr), 0x7e080010u);   /* FLOAT 32_32_32_32, CONST */
    m1(NV50_3D_VERTEX_ARRAY_FETCH(zp.attr), 0);
    m1(NV50_3D_VERTEX_BEGIN_GL, NV50_3D_VERTEX_BEGIN_GL_PRIMITIVE_QUADS);
    for (i = 0; i < 4; i++) {
        pb_begin(p, S3D, NV50_3D_VTX_ATTR_4F_X(zp.attr), 4);
        pb_push(p, fui(corner[i][0]));
        pb_push(p, fui(corner[i][1]));
        pb_push(p, fui(0.5f));
        pb_push(p, fui(1.0f));
    }
    m1(NV50_3D_VERTEX_END_GL, 0);
    m1(NV50_3D_GRAPH_SERIALIZE, 0);                     /* the copies out come after the target is written */
    d3dhw_state_lost();
    return TRUE;
}
