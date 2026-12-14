/* SPDX-License-Identifier: MIT */
/*
 * curs.c - the hardware cursor (disp.h, modesetting M8).
 *
 * Ports:
 *   nvkm/engine/disp/nv50.c  nv50_disp_pioc_init / nv50_disp_pioc_fini
 *                            (the cursor PIO channel, chid 7: nv50_disp_curs
 *                            ctrl 7 user 7), nv50_disp_chan_intr (its error
 *                            interrupt, 0x610028 bit 23), nv50_disp_chan_user
 *                            (the user page at 0x640000 + chid * 0x1000)
 *   dispnv50/curs507a.c      curs507a_space (FREE >= 4 before a write),
 *                            curs507a_point (SET_CURSOR_HOT_SPOT_POINT_OUT),
 *                            curs507a_update (UPDATE, no core interlock)
 *   dispnv50/head827d.c      head827d_curs_set / head827d_curs_clr: the
 *                            g84 class adds HEAD_SET_CONTEXT_DMA_CURSOR
 *                            (0x89c) to 507d's CONTROL_CURSOR (0x880) and
 *                            OFFSET_CURSOR (0x884)
 *   include/nvhw/class/cl507a.h, cl827d.h  the fields
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Divergences:
 *  - nouveau's DRM cursor plane takes an A8R8G8B8 image and blends it
 *    (COMPOSITION_ALPHA_BLEND, hot spot 0, the position offset by the DRM
 *    core). Windows hands the display driver an AND/XOR shape (api.h
 *    CURSOR_SET) whose inverting pixels (AND 1, XOR 1) alpha cannot
 *    express. The engine's COMPOSITION_XOR can, measured on the card
 *    (docs/history/hardware-2026-12-13.md 2026-11-08 M8; rnndb names the mode and nothing else): a
 *    pixel with alpha 0xff is shown opaque, one with any other alpha is
 *    XORed with the screen (alpha 0x00 and 0x80 alike), so 0x00000000 is
 *    transparent, 0x00ffffff inverts, 0x00rrggbb is the screen ^ colour
 *    and 0xffrrggbb the colour: GDI's dest = (dest AND and) XOR xor, pixel
 *    for pixel. nv50_cursor_convert encodes every shape that way and every
 *    shape up to 64x64 is a hardware cursor; nothing falls back to the
 *    DIB engine for its pixels. (ALPHA_BLEND: a straight blend, alpha 0
 *    transparent, 0x80 half; PREMULT_ALPHA_BLEND: alpha 0 XORs too.)
 *  - The position is written from the display driver at interrupt time
 *    through the user page (GET_INFO curs_lin), not from here; nv50_curs_point
 *    is the same two stores for the VxD's CURSOR_MOVE and nv50tool.
 */
#include "disp/disp.h"
#include "hw/nv50_regs.h"

/* head h's channel: chid 7 + h (nvkm_disp_chan_new_: ctrl/user + head) */
#define CURS_CTRL(h)        (0x00610200u + (NV50_DISP_CURS_CHID + (h)) * 0x10u)     /* nv50_disp_pioc_init: 0x610200 + ctrl * 0x10 */
#define CURS_USER(h)        (0x00640000u + (NV50_DISP_CURS_CHID + (h)) * 0x1000u)   /* nv50_disp_chan_user */
#define CURS_INTR_MASK(h)   (0x00010001u << (NV50_DISP_CURS_CHID + (h)))            /* nv50_disp_chan_intr */
#define CURS_INTR_ON(h)     (0x00010000u << (NV50_DISP_CURS_CHID + (h)))

struct nv50_evo_curs *nv50_curs_of(struct nv50_disp *d, u32 head)
{
    return head ? &d->curs1 : &d->curs;
}

/* ---------------------------------------------------------------- the PIO channel */

/* nvkm_msec(device, 2000, if (!(rd32(ctrl) & 0x00030000)) break) and the
 * state-1 variant */
static int curs_wait_state(struct nv50_core *c, u32 h, u32 want, u32 ms)
{
    u64 start = os_time_us();
    for (;;) {
        u32 v = nv_rd32(c, CURS_CTRL(h));
        if ((v & 0x00030000) == want) return 0;
        if (os_time_us() - start > (u64)ms * 1000ull) return -1;
        os_sleep_us(10);
    }
}

static int curs_chan_init(struct nv50_core *c, u32 h)
{
    struct nv50_evo_curs *k = nv50_curs_of(c->disp, h);
    u32 v;

    os_memset(k, 0, sizeof *k);
    /* nvkm_disp_chan_init: intr(true), then func->init */
    NV_SRC("engine/disp/nv50.c:557-562 nv50_disp_chan_intr (cursor chid 7 + head)");
    nv_mask(c, NV_PDISPLAY_INTR_EN_0, CURS_INTR_MASK(h), CURS_INTR_ON(h));
    v = nv_rd32(c, CURS_CTRL(h));
    NV_SRC("engine/disp/nv50.c:593 nv50_disp_pioc_init");
    nv_wr32(c, CURS_CTRL(h), 0x00002000);
    if (curs_wait_state(c, h, 0x00000000, nv50_disp_ms(c, 2000))) {
        os_err("disp: head %u's cursor channel: timeout0 (0x%06x = %08x, was %08x)", h, CURS_CTRL(h), nv_rd32(c, CURS_CTRL(h)), v);
        nv50_disp_timeout(c, "cursor channel init");
        nv_mask(c, NV_PDISPLAY_INTR_EN_0, CURS_INTR_MASK(h), 0);
        return NV50_ERR_TIMEOUT;
    }
    NV_SRC("engine/disp/nv50.c:603 nv50_disp_pioc_init");
    nv_wr32(c, CURS_CTRL(h), 0x00000001);
    if (curs_wait_state(c, h, 0x00010000, nv50_disp_ms(c, 2000))) {
        os_err("disp: head %u's cursor channel: timeout1 (0x%06x = %08x)", h, CURS_CTRL(h), nv_rd32(c, CURS_CTRL(h)));
        nv50_disp_timeout(c, "cursor channel init");
        nv_mask(c, NV_PDISPLAY_INTR_EN_0, CURS_INTR_MASK(h), 0);
        return NV50_ERR_TIMEOUT;
    }
    k->init = NV_TRUE;
    os_info("disp: head %u's cursor channel up: 0x%06x = %08x (was %08x), user page at BAR0 %06x, FREE %u", h, CURS_CTRL(h),
            nv_rd32(c, CURS_CTRL(h)), v, CURS_USER(h), nv_rd32(c, CURS_USER(h) + NV50_CURS_FREE) & 0x3f);
    return NV50_OK;
}

int nv50_curs_chan_init(struct nv50_core *c)
{
    int r;
    if (!c->disp) return NV50_ERR_HW;
    r = curs_chan_init(c, 0);
    if (r != NV50_OK) {
        os_memset(&c->disp->curs1, 0, sizeof c->disp->curs1);
        return r;
    }
    if (curs_chan_init(c, 1) != NV50_OK)
        os_err("disp: the second screen (head 1) has no hardware cursor this session");
    return NV50_OK;
}

static void curs_chan_fini(struct nv50_core *c, u32 h)
{
    struct nv50_evo_curs *k = nv50_curs_of(c->disp, h);
    u32 v;
    if (!k->init) return;
    NV_SRC("engine/disp/nv50.c:574-581 nv50_disp_pioc_fini");
    nv_mask(c, CURS_CTRL(h), 0x00000001, 0x00000000);
    if (curs_wait_state(c, h, 0x00000000, nv50_disp_ms(c, 2000))) {
        os_err("disp: head %u's cursor channel: fini timeout (0x%06x = %08x); proceeding as nouveau does", h, CURS_CTRL(h),
               nv_rd32(c, CURS_CTRL(h)));
        nv50_disp_timeout(c, "cursor channel fini");
    }
    /* nvkm_disp_chan_fini: then intr(false) */
    nv_mask(c, NV_PDISPLAY_INTR_EN_0, CURS_INTR_MASK(h), 0);
    v = nv_rd32(c, CURS_CTRL(h));
    k->init = NV_FALSE;
    os_info("disp: head %u's cursor channel deactivated: 0x%06x = %08x (%u point(s), %u waited for FREE, %u gave up, %u error(s))",
            h, CURS_CTRL(h), v, k->points, k->free_waits, k->free_timeouts, k->errored);
}

void nv50_curs_chan_fini(struct nv50_core *c)
{
    if (!c->disp) return;
    curs_chan_fini(c, 1);
    curs_chan_fini(c, 0);
}

/* curs507a_space: FREE >= 4 within 100 ms */
static int curs_space(struct nv50_core *c, u32 h)
{
    struct nv50_evo_curs *k = nv50_curs_of(c->disp, h);
    u64 start = 0;
    u32 free_ = nv_rd32(c, CURS_USER(h) + NV50_CURS_FREE) & 0x3f;
    if (free_ >= 4) return 0;
    k->free_waits++;
    start = os_time_us();
    while ((nv_rd32(c, CURS_USER(h) + NV50_CURS_FREE) & 0x3f) < 4) {
        if (os_time_us() - start > 100000ull) {
            if (++k->free_timeouts == 1)
                os_err("disp: head %u's cursor channel: FREE stayed at %u for 100 ms (0x%06x = %08x); positions may be lost", h,
                       nv_rd32(c, CURS_USER(h) + NV50_CURS_FREE) & 0x3f, CURS_CTRL(h), nv_rd32(c, CURS_CTRL(h)));
            return -1;
        }
        os_sleep_us(10);
    }
    return 0;
}

int nv50_curs_point_head(struct nv50_core *c, u32 h, s32 x, s32 y)
{
    struct nv50_disp *d = c->disp;
    struct nv50_evo_curs *k;
    if (!d || h >= NV50_DISP_HEADS) return NV50_ERR_HW;
    k = nv50_curs_of(d, h);
    if (!k->init) return NV50_ERR_HW;
    if (curs_space(c, h)) return NV50_ERR_TIMEOUT;
    NV_SRC("dispnv50/curs507a.c:62-66 curs507a_point");
    nv_wr32(c, CURS_USER(h) + NV50_CURS_POINT, ((u32)x & 0xffffu) | ((u32)y << 16));
    NV_SRC("dispnv50/curs507a.c:50-54 curs507a_update (INTERLOCK_WITH_CORE DISABLE)");
    nv_wr32(c, CURS_USER(h) + NV50_CURS_UPDATE, 0x00000000);
    k->points++;
    return NV50_OK;
}

int nv50_curs_point(struct nv50_core *c, s32 x, s32 y)
{
    return nv50_curs_point_head(c, 0, x, y);
}

/* ---------------------------------------------------------------- the head's cursor methods */

#define HEAD(m, h) ((m) + (h) * 0x400u)

/* head827d_curs_set: CONTROL_CURSOR ENABLE | FORMAT A8R8G8B8 | SIZE |
 * HOT_SPOT 0 | COMPOSITION | SUB_OWNER NONE; OFFSET_CURSOR origin >> 8;
 * CONTEXT_DMA_CURSOR the core's VRAM handle. head827d_curs_clr: DISABLE
 * with the format and size nouveau writes (A8R8G8B8, 64), ctxdma 0. */
void nv50_disp_head_cursor(struct nv50_core *c, u32 head, const struct nv50_disp_cursor *cur)
{
    u32 ctrl;
    if (cur && cur->enable) {
        ctrl = 0x80000000u | (1u << 24) | ((cur->size == 64 ? 1u : 0u) << 26) | ((cur->comp & 3u) << 28);
        nv50_evo_mthd1(c, HEAD(0x0880, head), ctrl);                             /* HEAD_SET_CONTROL_CURSOR */
        nv50_evo_mthd1(c, HEAD(0x0884, head), (u32)(cur->vram_offset >> 8));     /* HEAD_SET_OFFSET_CURSOR */
        nv50_evo_mthd1(c, HEAD(0x089c, head), NV50_DISP_HANDLE_VRAM);            /* HEAD_SET_CONTEXT_DMA_CURSOR */
    } else {
        ctrl = (1u << 24) | (1u << 26);
        nv50_evo_mthd1(c, HEAD(0x0880, head), ctrl);
        nv50_evo_mthd1(c, HEAD(0x0884, head), 0x00000000);
        nv50_evo_mthd1(c, HEAD(0x089c, head), 0x00000000);
    }
}

int nv50_disp_set_cursor(struct nv50_core *c, u32 head, const struct nv50_disp_cursor *cur)
{
    if (head >= NV50_DISP_HEADS) return NV50_ERR_HW;
    return nv50_disp_set_cursor_heads(c, 1u << head, cur);
}

int nv50_disp_set_cursor_heads(struct nv50_core *c, u32 heads, const struct nv50_disp_cursor *cur)
{
    u32 h, n = 0;
    if (!c->disp || !c->disp->init_done || !heads || (heads >> NV50_DISP_HEADS)) return NV50_ERR_HW;
    if (cur && cur->enable) {
        if (cur->vram_offset & 0xff || (cur->size != 32 && cur->size != 64) || cur->comp > NV50_CURSOR_COMP_XOR)
            return NV50_ERR_INVAL;
        if (cur->vram_offset < c->vram_rsvd_head ||
            cur->vram_offset + cur->size * cur->size * 4u > c->vram_size - c->vram_rsvd_tail) {
            os_err("disp: cursor image at %llx is not in our VRAM", (unsigned long long)cur->vram_offset);
            return NV50_ERR_INVAL;
        }
    }
    for (h = 0; h < NV50_DISP_HEADS; h++) if (heads & (1u << h)) n++;
    if (nv50_evo_wait(c, NV50_DISP_HEAD_CURSOR_DWORDS * n + 3)) return NV50_ERR_HW;
    for (h = 0; h < NV50_DISP_HEADS; h++) if (heads & (1u << h)) nv50_disp_head_cursor(c, h, cur);
    return nv50_evo_update(c, NV_FALSE, 0);
}

/* ---------------------------------------------------------------- CURSORSHAPE -> A8R8G8B8 */

/* the XOR mask's colour at (x, y) as 0x00RRGGBB */
static u32 xor_colour(const struct nv50_cursor_set_in *in, const u8 *xr, u32 xpitch, const u32 *palette, u32 x, u32 y)
{
    const u8 *p = xr + (u32)y * xpitch;
    u32 v;
    switch (in->xor_bpp) {
    case 8:
        v = p[x];
        return palette ? palette[v] & 0xffffffu : (v << 16 | v << 8 | v);
    case 16:
        v = (u32)p[x * 2] | (u32)p[x * 2 + 1] << 8;             /* R5G6B5 (the FIVE6FIVE mode) */
        {
            u32 r = (v >> 11) & 0x1f, g = (v >> 5) & 0x3f, b = v & 0x1f;
            r = (r << 3) | (r >> 2);
            g = (g << 2) | (g >> 4);
            b = (b << 3) | (b >> 2);
            return (r << 16) | (g << 8) | b;
        }
    default:                                                    /* 32: xRGB */
        return ((u32)p[x * 4] | (u32)p[x * 4 + 1] << 8 | (u32)p[x * 4 + 2] << 16) & 0xffffffu;
    }
}

u32 nv50_cursor_convert(const struct nv50_cursor_set_in *in, const u8 *bits, const u32 *palette, u32 *argb,
                        struct nv50_cursor_conv *out)
{
    const u8 *and_ = bits, *xor_;
    u32 xpitch, x, y, size, need;

    os_memset(out, 0, sizeof *out);
    os_memset(argb, 0, NV50_CURS_IMAGE_BYTES);
    out->mode = NV50_CURSOR_SOFT;
    if (!in->width || !in->height || in->width > 64 || in->height > 64) {
        out->reason = NV50_CURSOR_WHY_SIZE;
        return out->mode;
    }
    if (in->xor_bpp != 1 && in->xor_bpp != 8 && in->xor_bpp != 16 && in->xor_bpp != 32) {
        out->reason = NV50_CURSOR_WHY_FORMAT;
        return out->mode;
    }
    if (in->and_pitch < (in->width + 7) / 8) {
        out->reason = NV50_CURSOR_WHY_FORMAT;
        return out->mode;
    }
    xpitch = in->xor_bpp == 1 ? in->and_pitch : (in->width * in->xor_bpp + 7) / 8;      /* vmdisp9x mouse_load */
    need = in->and_pitch * in->height + xpitch * in->height;
    if (in->bits_size < need) {
        out->reason = NV50_CURSOR_WHY_FORMAT;
        return out->mode;
    }
    xor_ = and_ + in->and_pitch * in->height;
    /* Always the 64x64 layout (256-byte rows). The card reads 256-byte
     * rows for SIZE W32_H32 too: a packed 32x32 image showed every other
     * row, squashed, over whatever lay after it (docs/history/hardware-2026-12-13.md 2026-11-08 M8);
     * nouveau never shows a 32x32 cursor (its DRM cursor size is 64). The
     * rows and columns past the shape stay transparent. */
    size = 64;
    out->size = size;

    for (y = 0; y < in->height; y++) {
        for (x = 0; x < in->width; x++) {
            u32 a = (and_[y * in->and_pitch + x / 8] >> (7 - (x & 7))) & 1u;
            u32 rgb, px;
            if (in->xor_bpp == 1) rgb = ((xor_[y * xpitch + x / 8] >> (7 - (x & 7))) & 1u) ? 0xffffffu : 0u;
            else rgb = xor_colour(in, xor_, xpitch, palette, x, y);
            if (a) {
                if (!rgb) { px = 0; out->n_clear++; }                   /* transparent: screen ^ 0 */
                else { px = rgb; out->n_invert++; }                     /* alpha 0: screen ^ rgb */
            } else {
                px = 0xff000000u | rgb;                                 /* opaque */
                out->n_opaque++;
            }
            argb[y * size + x] = px;
        }
    }
    if (!out->n_opaque && !out->n_invert) {
        out->mode = NV50_CURSOR_OFF;                /* nothing to see: as good as hidden */
        return out->mode;
    }
    out->comp = NV50_CURSOR_COMP_XOR;               /* the AND/XOR model, see the head comment */
    out->mode = NV50_CURSOR_HW;
    return out->mode;
}
