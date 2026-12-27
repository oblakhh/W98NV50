/* SPDX-License-Identifier: MIT */
/*
 * msaa.c - see msaa.h. Mesa references are to
 * ref/mesa/src/gallium/drivers/nouveau/nv50/nv50_<file>.c; method and
 * kind names to core/hw/nv50_3d.h, nv50_2d.h and nv50_defs.h.
 */
#include "msaa.h"
#include "hw/nv50_2d.h"
#include "hw/nv50_3d.h"
#include "hw/nv50_defs.h"

u32 nv50_ms_level(u32 n)
{
    u32 l = 2;
    if (n < 2) return 1;
    while (l < NV50_MS_MAX && l * 2 <= n) l *= 2;
    return l;
}

/* log2 of a level: 1 -> 0, 2 -> 1, 4 -> 2, 8 -> 3 (anything else as its level) */
static u32 ms_log2(u32 samples)
{
    u32 l = nv50_ms_level(samples), k = 0;
    while (l > 1) { l >>= 1; k++; }
    return k;
}

/* miptree.c nv50_miptree_init_ms_mode: 2x = 2x1, 4x = 2x2, 8x = 4x2 */
u32 nv50_ms_shift_x(u32 samples)
{
    u32 k = ms_log2(samples);
    return (k + 1) / 2;         /* 0, 1, 1, 2 */
}

u32 nv50_ms_shift_y(u32 samples)
{
    u32 k = ms_log2(samples);
    return k / 2;               /* 0, 0, 1, 1 */
}

u32 nv50_ms_mode(u32 samples)
{
    switch (nv50_ms_level(samples)) {
    case 2: return NV50_3D_MULTISAMPLE_MODE_2X1;
    case 4: return NV50_3D_MULTISAMPLE_MODE_2X2;
    case 8: return NV50_3D_MULTISAMPLE_MODE_4X2;
    default: return NV50_3D_MULTISAMPLE_MODE_1X1;
    }
}

/* miptree.c nv50_mt_choose_storage_type: Z kinds base + ms; 32-bit colour
 * 0x70 at 1x and 2x, 0xf8 / 0xf9 at 4x / 8x whose bit 7 is the
 * compression Mesa masks off without it (& ~0x180): 0x78 / 0x79; 16-bit
 * and 8-bit colour 0x70 whatever the count */
u32 nv50_ms_kind(u32 base_kind, u32 bpp, u32 samples)
{
    u32 ms = ms_log2(samples);
    switch (base_kind) {
    case NV_G80_STORAGE_TYPE_Z32_MS1:        return NV_G80_STORAGE_TYPE_Z32_MS1 + ms;
    case NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1: return NV_G80_STORAGE_TYPE_Z32_S8_X24_MS1 + ms;
    case NV_G80_STORAGE_TYPE_Z24_S8_MS1:     return NV_G80_STORAGE_TYPE_Z24_S8_MS1 + ms;
    case NV_G80_STORAGE_TYPE_BLOCKLINEAR:
        if (bpp != 32) return NV_G80_STORAGE_TYPE_BLOCKLINEAR;
        if (ms == 2) return NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS4;
        if (ms == 3) return NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS8;
        return NV_G80_STORAGE_TYPE_BLOCKLINEAR;
    default:
        return base_kind;
    }
}

u32 nv50_ms_pitch(u32 w, u32 bpp, u32 samples)
{
    return ((w << nv50_ms_shift_x(samples)) * (bpp / 8) + 63) & ~63u;
}

u32 nv50_ms_rows(u32 h, u32 samples)
{
    return ((h << nv50_ms_shift_y(samples)) + 3) & ~3u;
}

u32 nv50_ms_surface_bytes(u32 w, u32 h, u32 bpp, u32 samples)
{
    return nv50_ms_pitch(w, bpp, samples) * nv50_ms_rows(h, samples);
}

u32 nv50_ms_temp_bytes(u32 w, u32 h, u32 bpp, u32 samples)
{
    if (nv50_ms_level(samples) < 8) return 0;
    return nv50_ms_surface_bytes(w, h, bpp, 2);     /* 2w x h: the 2x layout */
}

/* nv50_context.c nv50_context_get_sample_position (x16, y16) and
 * nv50_tex.c msaa_sample_xy_offsets (the element of each sample) */
static const u8 ms_pos[1 + 2 + 4 + 8][4] = {
    { 0x8, 0x8, 0, 0 },                                                                     /* MS1 */
    { 0x4, 0x4, 0, 0 }, { 0xc, 0xc, 1, 0 },                                                 /* MS2 */
    { 0x6, 0x2, 0, 0 }, { 0xe, 0x6, 1, 0 }, { 0x2, 0xa, 0, 1 }, { 0xa, 0xe, 1, 1 },         /* MS4 */
    { 0x1, 0x7, 0, 0 }, { 0x5, 0x3, 1, 0 }, { 0x3, 0xd, 0, 1 }, { 0x7, 0xb, 1, 1 },         /* MS8 */
    { 0x9, 0x5, 2, 0 }, { 0xf, 0x1, 3, 0 }, { 0xb, 0xf, 2, 1 }, { 0xd, 0x9, 3, 1 }
};

int nv50_ms_sample_pos(u32 samples, u32 i, u32 *x16, u32 *y16, u32 *ex, u32 *ey)
{
    u32 l = nv50_ms_level(samples), base = l - 1;     /* 1 -> 0, 2 -> 1, 4 -> 3, 8 -> 7 */
    const u8 *p;
    if (i >= l) return 0;
    p = ms_pos[base + i];
    if (x16) *x16 = p[0];
    if (y16) *y16 = p[1];
    if (ex) *ex = p[2];
    if (ey) *ey = p[3];
    return 1;
}

int nv50_ms_sample_at(u32 samples, u32 ex, u32 ey)
{
    u32 l = nv50_ms_level(samples), i;
    for (i = 0; i < l; i++)
        if (ms_pos[l - 1 + i][2] == ex && ms_pos[l - 1 + i][3] == ey) return (int)i;
    return -1;
}

u32 nv50_ms_tri_cover(u32 samples, const s32 v[3][2], u32 px, u32 py, int *on_edge)
{
    u32 l = nv50_ms_level(samples), i, n = 0;
    if (on_edge) *on_edge = 0;
    for (i = 0; i < l; i++) {
        const u8 *p = ms_pos[l - 1 + i];
        s64 sx = (s64)px * 16 + p[0], sy = (s64)py * 16 + p[1];
        s64 e0 = (v[1][0] - v[0][0]) * (sy - v[0][1]) - (v[1][1] - v[0][1]) * (sx - v[0][0]);
        s64 e1 = (v[2][0] - v[1][0]) * (sy - v[1][1]) - (v[2][1] - v[1][1]) * (sx - v[1][0]);
        s64 e2 = (v[0][0] - v[2][0]) * (sy - v[2][1]) - (v[0][1] - v[2][1]) * (sx - v[2][0]);
        int pos = e0 > 0 || e1 > 0 || e2 > 0, neg = e0 < 0 || e1 < 0 || e2 < 0;
        if (pos && neg) continue;                   /* outside */
        if (e0 == 0 || e1 == 0 || e2 == 0) {
            if (on_edge) *on_edge = 1;
            continue;
        }
        n++;
    }
    return n;
}

u32 nv50_ms_resolve_passes(u32 samples)
{
    return nv50_ms_level(samples) >= 8 ? 2 : 1;
}

/* the 32.32 origin srcx = (1 << ms) / 2 elements, phase16 / 16 added */
static void origin(u32 ms, s32 phase16, s32 *i, u32 *f)
{
    s64 v = ((s64)1 << (ms + 31)) + ((s64)phase16 << 28);
    *i = (s32)(v >> 32);
    *f = (u32)v;
}

void nv50_ms_resolve_blit(u32 w, u32 h, u32 samples, u32 pass, s32 phase16, struct nv50_ms_blit *b)
{
    u32 l = nv50_ms_level(samples);
    u32 smx, smy, dmx = 0, dmy = 0;             /* the source's and the destination's block shifts */
    if (l == 8 && pass == 0) {                  /* 4 x 2 -> 2 x 1: the intermediate */
        smx = 2; smy = 1; dmx = 1;
    } else if (l == 8) {                        /* the intermediate (2 x 1) -> the picture */
        smx = 1; smy = 0;
    } else {
        smx = nv50_ms_shift_x(l);
        smy = nv50_ms_shift_y(l);
    }
    b->control = NV50_2D_BLIT_CONTROL_FILTER_BILINEAR | NV50_2D_BLIT_CONTROL_ORIGIN_CORNER;
    b->dw = w << dmx;
    b->dh = h << dmy;
    b->tw = b->dw;
    b->th = b->dh;
    b->sw = w << smx;
    b->sh = h << smy;
    b->du_int = 1u << (smx - dmx);              /* Mesa: du_dx = (w << 32) / w, << (src ms_x - dst ms_x) */
    b->du_frac = 0;
    b->dv_int = 1u << (smy - dmy);
    b->dv_frac = 0;
    /* the origin is half a step into the source (the centre of the
     * elements one destination element averages: Mesa's (1 << ms_x) / 2
     * when the destination is single-sampled) */
    origin(smx - dmx, phase16, &b->sx_int, &b->sx_frac);
    origin(smy - dmy, phase16, &b->sy_int, &b->sy_frac);
}

void nv50_ms_edge_blit(u32 w, u32 h, u32 samples, u32 i, struct nv50_ms_blit *b)
{
    u32 l = nv50_ms_level(samples), column = i != 1, row = i != 0;
    nv50_ms_resolve_blit(w, h, l, 0, 0, b);
    if (column) b->dw = 1;
    if (row) b->dh = 1;
    if (l == 1) return;                 /* one sample, the centre: the plain copy again */
    if (l == 2) {                       /* 2 x 1 elements, the second lower right of the centre */
        b->sx_int = 1;
        b->sx_frac = 0x80000000u;
        return;
    }
    if (column) {
        b->sx_int = l == 8 ? 3 : 1;     /* the middle of elements 2 and 3 of 4, or element 1 of 2 */
        b->sx_frac = l == 8 ? 0 : 0x80000000u;
    }
    if (row) {                          /* element row 1 of 2 */
        b->sy_int = 1;
        b->sy_frac = 0x80000000u;
    }
}

void nv50_ms_upload_blit(u32 w, u32 h, u32 samples, u32 rule, struct nv50_ms_blit *b)
{
    u32 l = nv50_ms_level(samples), mx = nv50_ms_shift_x(l), my = nv50_ms_shift_y(l);
    b->control = NV50_2D_BLIT_CONTROL_FILTER_POINT_SAMPLE |
                 (rule == NV50_MS_UPLOAD_CORNER ? NV50_2D_BLIT_CONTROL_ORIGIN_CORNER : NV50_2D_BLIT_CONTROL_ORIGIN_CENTER);
    b->dw = w << mx;
    b->dh = h << my;
    b->tw = b->dw;
    b->th = b->dh;
    b->sw = w;
    b->sh = h;
    b->du_int = mx ? 0 : 1;                     /* 1 / N */
    b->du_frac = mx ? 1u << (32 - mx) : 0;
    b->dv_int = my ? 0 : 1;
    b->dv_frac = my ? 1u << (32 - my) : 0;
    b->sx_int = b->sy_int = 0;
    b->sx_frac = b->sy_frac = 0;
    if (rule == NV50_MS_UPLOAD_CORNER) return;
    /* -(1/2 - 1/(2N)) = -1 + (1/2 + 1/(2N)): int -1, fraction 2^31 + 2^(31 - ms) */
    if (mx) { b->sx_int = -1; b->sx_frac = 0x80000000u + (1u << (31 - mx)); }
    if (my) { b->sy_int = -1; b->sy_frac = 0x80000000u + (1u << (31 - my)); }
}

static u32 add_sat(u32 a, u32 b)
{
    return a > 0xffffffffu - b ? 0xffffffffu : a + b;
}

u32 nv50_fsaa_cost(u32 w, u32 h, u32 bpp, u32 samples, u32 stencil, u32 buffers)
{
    u32 l = nv50_ms_level(samples), i, sum = 0;
    u32 shadow = nv50_ms_surface_bytes(w, h, bpp, l), temp = nv50_ms_temp_bytes(w, h, bpp, l);
    u32 z = nv50_ms_surface_bytes(w, h, stencil ? 64 : 32, l);
    for (i = 0; i < buffers; i++) sum = add_sat(add_sat(sum, shadow), temp);
    return add_sat(sum, z);
}

u32 nv50_fsaa_fit(u32 w, u32 h, u32 bpp, u32 samples, u32 stencil, u32 buffers, u32 budget)
{
    u32 l = nv50_ms_level(samples);
    while (l > 1 && nv50_fsaa_cost(w, h, bpp, l, stencil, buffers) > budget) l >>= 1;
    return l;
}

/* ------------------------------------------------- transparency antialiasing */

/* msaa.h nv50_ms_a2c_mask: the place of pixel (x, y) in its quad, p = (x
 * & 1) + 2 (y & 1), takes the quad's levels rank[p], rank[p] + 4, ...;
 * the order its samples come in (gl-gpu msprobe taa's "order" lines) */
u32 nv50_ms_a2c_mask(u32 samples, u32 alpha8, u32 x, u32 y)
{
    static const u8 rank[4] = { 0, 2, 3, 1 };
    static const u8 ord2[4][2] = { { 1, 0 }, { 0, 1 }, { 0, 1 }, { 1, 0 } };
    static const u8 ord4[4] = { 3, 0, 1, 2 };
    static const u8 ord8[4][8] = { { 6, 2, 5, 1, 3, 7, 4, 0 }, { 5, 1, 6, 2, 4, 0, 7, 3 },
                                   { 2, 6, 1, 5, 3, 7, 0, 4 }, { 1, 5, 2, 6, 4, 0, 3, 7 } };
    u32 n = nv50_ms_level(samples), p = (x & 1u) + 2u * (y & 1u), k, c, i, m = 0;
    if (alpha8 > 255) alpha8 = 255;
    if (n < 2) return alpha8 >= 128 ? 1u : 0u;
    k = (alpha8 * 4u * n + 128u) / 256u;
    c = (k + 3u - rank[p]) / 4u;
    for (i = 0; i < c; i++) m |= 1u << (n == 2 ? ord2[p][i] : n == 4 ? ord4[i] : ord8[p][i]);
    return m;
}

/* the decision and its reason (msaa.h nv50_taa) */
static u32 taa_eval(const struct nv50_taa_in *in, const char **why)
{
    if (!in->alpha_test) { *why = "no alpha test"; return 0; }
    if (!in->on) { *why = "not taken (the switch is off)"; return NV50_TAA_TEST; }
    if (in->driver_pass) { *why = "not taken (a driver pass)"; return NV50_TAA_TEST; }
    if (in->samples < 2) { *why = "not taken (one sample)"; return NV50_TAA_TEST; }
    if (in->samples < NV50_TAA_MIN_SAMPLES) { *why = "not taken (2x: 4x and 8x only)"; return NV50_TAA_TEST; }
    if (!in->ms_enable) { *why = "not taken (multisampling off)"; return NV50_TAA_TEST; }
    if (in->app_ms_ops) { *why = "not taken (the application's alpha to coverage or alpha to one)"; return NV50_TAA_TEST; }
    if (in->func != NV50_3D_ALPHA_TEST_FUNC_GREATER && in->func != NV50_3D_ALPHA_TEST_FUNC_GEQUAL) {
        *why = "not taken (the function is not GREATER or GEQUAL)";
        return NV50_TAA_TEST;
    }
    if (in->ref16 < NV50_TAA_REF_LO || in->ref16 > NV50_TAA_REF_HI) {
        *why = "not taken (reference outside 0.25..0.75)";
        return NV50_TAA_TEST;
    }
    if (!in->blend_plain) { *why = "not taken (blending)"; return NV50_TAA_TEST; }
    if (NV50_TAA_VARIANT_IS_REPLACE(in->variant)) { *why = "alpha to coverage, the test replaced"; return NV50_TAA_A2C; }
    *why = "alpha to coverage of the sharpened alpha, the test replaced";
    return NV50_TAA_A2C | NV50_TAA_SHARPEN;
}

u32 nv50_taa_sharp_width(u32 variant)
{
    u32 w = NV50_TAA_VARIANT_WIDTH(variant);
    return NV50_TAA_VARIANT_KIND(variant) == NV50_TAA_VARIANT_SHARPEN && w ? w : NV50_TAA_SHARP_DERIV;
}

u32 nv50_taa_pass8(u32 func, u32 ref16)
{
    if (ref16 > 0xffffu) ref16 = 0xffffu;
    /* a/255 >= ref16/65535 <=> 257 a >= ref16; > <=> 257 a > ref16 */
    return func == NV50_3D_ALPHA_TEST_FUNC_GREATER ? ref16 / 257u + 1u : (ref16 + 256u) / 257u;
}

/* msaa.h nv50_taa_sharp_alpha8: 255 alpha' = V / D exactly, with
 * d = 4 a8 - (4 P - 1):
 *   constant k        V = k d + 512,             D = 4
 *   fwidth fw8 > 0    V = 255 d + 512 fw8,       D = 4 fw8   (k = 255 / fw8)
 *   fwidth 0          V = 256 d + 128,           D = 1       (k = 1024)
 * then rounded to nearest and clamped to 0..255 */
static u32 clamp8(s32 v)
{
    return v < 0 ? 0u : v > 255 ? 255u : (u32)v;
}

u32 nv50_taa_sharp_alpha8(u32 a8, u32 pass8, u32 width, u32 fw8, u32 *hi)
{
    s32 d = 4 * (s32)(a8 > 255 ? 255 : a8) - (4 * (s32)(pass8 > 256 ? 256 : pass8) - 1), V, D, q, r;
    u32 lo, up;
    if (width != NV50_TAA_SHARP_DERIV) { V = (s32)width * d + 512; D = 4; }
    else if (fw8) { V = 255 * d + 512 * (s32)fw8; D = 4 * (s32)fw8; }
    else { V = 256 * d + 128; D = 1; }
    q = V >= 0 ? V / D : -((-V + D - 1) / D);            /* floor */
    r = V - q * D;                                      /* 0 <= r < D */
    lo = up = clamp8(2 * r < D ? q : q + 1);
    if (64 * r - 32 * D < D && 32 * D - 64 * r < D) {   /* within 1/64 of half-way */
        lo = clamp8(q);
        up = clamp8(q + 1);
    }
    if (hi) *hi = up;
    return lo;
}

u32 nv50_taa(const struct nv50_taa_in *in)
{
    const char *why;
    return taa_eval(in, &why);
}

const char *nv50_taa_why(const struct nv50_taa_in *in)
{
    const char *why;
    taa_eval(in, &why);
    return why;
}

const char *nv50_taa_func_name(u32 func)
{
    static const char *const n[8] = { "NEVER", "LESS", "EQUAL", "LEQUAL", "GREATER", "NOTEQUAL", "GEQUAL", "ALWAYS" };
    if (func < NV50_3D_ALPHA_TEST_FUNC_NEVER || func > NV50_3D_ALPHA_TEST_FUNC_ALWAYS) return "?";
    return n[func - NV50_3D_ALPHA_TEST_FUNC_NEVER];
}
