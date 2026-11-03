/*
 * hw.c - the 3D engine for Direct3D (hal32/README.md D1).
 *
 * The 3D object runs on the DirectDraw channel (every channel has it
 * bound, core/gr.c): rendering, the shadow copies and DirectDraw's blits
 * stay in one order without fences between channels (README D1
 * decisions). The context's fixed buffers (code, local memory, stack,
 * TIC/TSC tables, constants) are allocated on first use and freed when the
 * last process detaches; the method sequences are pushbuf/g3d.c's, which
 * phase 4 verified on the card.
 */
#include "d3d/d3d.h"
#include "g3d.h"
#include "hw/nv50_defs.h"

static struct {
    BOOL  ready, failed;
    DWORD h[5];                         /* code, tls, stack, txc, cb */
    u64   gpu[5];
    DWORD cpu[5];
    /* the framebuffer last emitted */
    SURFREC *rt, *z;
    DWORD rt_w, rt_h;
} hw;

static BOOL alloc(DWORD i, DWORD size, BOOL map)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out out;
    DWORD e;
    ZeroMemory(&in, sizeof in);
    in.size = size;
    in.align = 4096;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.flags = map ? NV50_BO_FLAG_CPU_MAP : 0;
    ZeroMemory(&out, sizeof out);
    if ((e = vxd_call(NV50_IOCTL_BO_ALLOC, &in, sizeof in, &out, sizeof out)) != 0 || !out.handle) {
        hal_log("3D buffer %lu (%lu KB): BO_ALLOC error %lu", i, size >> 10, e);
        return FALSE;
    }
    hw.h[i] = out.handle;
    hw.gpu[i] = out.gpu;
    hw.cpu[i] = out.cpu_lin;
    return TRUE;
}

BOOL d3dhw_ready(void)
{
    struct g3d_bufs b;
    DWORD seq;
    if (hw.ready) return TRUE;
    if (hw.failed || !chan_ready()) return FALSE;
    if (!alloc(0, G3D_CODE_SIZE, TRUE) || !alloc(1, G3D_TLS_SIZE, FALSE) || !alloc(2, G3D_STACK_SIZE, FALSE) ||
        !alloc(3, G3D_TXC_SIZE, TRUE) || !alloc(4, 4 * G3D_CB_MAX, FALSE)) {
        hw.failed = TRUE;
        d3dhw_fini();
        return FALSE;
    }
    b.code = hw.gpu[0];
    b.tls = hw.gpu[1];
    b.stack = hw.gpu[2];
    b.txc = hw.gpu[3];
    g3d_init(chan_pb(), &b);
    if (!(seq = chan_submit())) { hw.failed = TRUE; return FALSE; }
    chan_wait(seq);
    hw.ready = chan_ready();
    hw.rt = hw.z = NULL;
    hal_log("3D: context buffers at code %08lx, tables %08lx: %s", (DWORD)hw.gpu[0], (DWORD)hw.gpu[3],
            hw.ready ? "ready" : "FAILED");
    return hw.ready;
}

void d3dhw_fini(void)
{
    DWORD i;
    if (hw.ready) chan_wait(blk->halLastSeq);
    for (i = 0; i < 5; i++)
        if (hw.h[i]) {
            struct nv50_bo_free_in in;
            ZeroMemory(&in, sizeof in);
            in.handle = hw.h[i];
            vxd_call(NV50_IOCTL_BO_FREE, &in, sizeof in, NULL, 0);
            hw.h[i] = 0;
        }
    hw.ready = FALSE;
}

/* forget a surface the hardware state names (it is going away) */
void d3dhw_forget(SURFREC *r)
{
    if (hw.rt == r) hw.rt = NULL;
    if (hw.z == r) hw.z = NULL;
}

static SURFREC *rec_of(LPDDRAWI_DDRAWSURFACE_LCL s)
{
    return s ? surf_of(s->lpGbl) : NULL;
}

/* The context's targets as the 3D engine's framebuffer: the render
 * target's shadow (made and brought up to date here) and the Z buffer.
 * Returns the render target, or NULL if there is nothing to draw into. */
SURFREC *d3dhw_bind(D3DCTX *c)
{
    SURFREC *rt = rec_of(c->rt), *z = rec_of(c->z);
    struct g3d_rt t;
    if (!d3dhw_ready() || !rt || rt->zeta) return NULL;
    if (!shadow_attach(rt)) return NULL;
    if (z && (!z->zeta || z->width < rt->width || z->height < rt->height)) z = NULL;
    shadow_upload(rt);
    if (hw.rt == rt && hw.z == z && hw.rt_w == rt->width && hw.rt_h == rt->height) return rt;
    t.addr = rt->sh_gpu;
    t.format = rt->sh_fmt;
    t.tiled = 1;
    t.pitch = 0;
    g3d_targets(chan_pb(), 1, &t, rt->width, rt->height);
    g3d_zeta(chan_pb(), z ? z->gpu : 0, z ? z->zfmt : 0, rt->width, rt->height);
    hw.rt = rt;
    hw.z = z;
    hw.rt_w = rt->width;
    hw.rt_h = rt->height;
    return rt;
}

/* Clear2 / DP2 CLEAR: D3DCLEAR_TARGET, ZBUFFER, STENCIL are G3D_CLEAR_*
 * bit for bit; colour is a D3DCOLOR (A8R8G8B8) */
void d3dhw_clear(D3DCTX *c, DWORD flags, DWORD color, float z, DWORD stencil, const RECT *rects, DWORD n)
{
    SURFREC *rt = d3dhw_bind(c);
    float rgba[4];
    DWORD i, buffers = flags & (G3D_CLEAR_COLOR | G3D_CLEAR_DEPTH | G3D_CLEAR_STENCIL), seq;
    if (!rt) return;
    if (!hw.z) buffers &= G3D_CLEAR_COLOR;
    rgba[0] = (float)((color >> 16) & 0xFF) / 255.0f;
    rgba[1] = (float)((color >> 8) & 0xFF) / 255.0f;
    rgba[2] = (float)(color & 0xFF) / 255.0f;
    rgba[3] = (float)(color >> 24) / 255.0f;
    for (i = 0; i < n; i++) {
        LONG x0 = rects[i].left < 0 ? 0 : rects[i].left, y0 = rects[i].top < 0 ? 0 : rects[i].top;
        if (rects[i].right <= x0 || rects[i].bottom <= y0) continue;
        g3d_clear(chan_pb(), buffers, rgba, z, stencil, (u32)x0, (u32)y0, (u32)rects[i].right, (u32)rects[i].bottom,
                  rt->width, rt->height);
    }
    if (buffers & G3D_CLEAR_COLOR) rt->sh_gpu_newer = TRUE;
    if ((seq = chan_submit()) != 0) {
        rt->last_seq = seq;
        if (hw.z) hw.z->last_seq = seq;
    }
}
