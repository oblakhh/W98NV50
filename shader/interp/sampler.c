/* SPDX-License-Identifier: MIT */
/*
 * sampler.c - software texture sampler for the interpreter: 2D, cube and
 * volume, point and bilinear/trilinear-in-3D filtering, wrap / clamp /
 * mirror / border addressing, mip level 0 only.
 *
 * Conventions (D3D9): texel i covers [i, i+1) / size, its centre is at
 * (i + 0.5) / size; point sampling picks floor(u * size); linear sampling
 * blends around u * size - 0.5. Cube face selection uses the major-axis
 * table of the OpenGL 2.1 specification (table 3.21); the G92 agrees at
 * every texel centre of 4x4 faces (shader-gpu cube, docs/history/hardware-2026-12-13.md
 * 2026-11-03). Ties between axes of equal magnitude, which D3D leaves
 * open, go as on the G92: z before y before x; a zero direction samples
 * the +Z face's centre (the card with the backend's normalisation,
 * 0 * rcp(0) = 0 under MUL_ZERO_WINS).
 *
 * Depth textures (sh_texture.depth_mode, 2D and 1D): a texel's x is its
 * depth; a lookup with a reference and a compare function replaces each
 * texel fetched, the border's too, by the comparison's 1 or 0, and the
 * filter weighs those (OpenGL 1.4 3.8.14's "comparing more than one depth
 * texture value"; the card's TSC compare: docs/hw/3d.md "Depth compare");
 * the filtered value then becomes the sample by the depth mode.
 */
#include "interp/interp.h"
#include <math.h>
#include <string.h>

static int addr(int i, int size, u32 mode, int *border)
{
    *border = 0;
    switch (mode) {
    case SH_ADDR_CLAMP:
        return i < 0 ? 0 : i >= size ? size - 1 : i;
    case SH_ADDR_MIRROR: {
        int p = 2 * size, j = i % p;
        if (j < 0) j += p;
        return j < size ? j : p - 1 - j;
    }
    case SH_ADDR_BORDER:
        if (i < 0 || i >= size) { *border = 1; return 0; }
        return i;
    default: {
        int j = i % size;
        return j < 0 ? j + size : j;
    }
    }
}

/* ref <cmp> d (enum ir_cmp); a NaN on either side compares false */
static int depth_cmp(u32 cmp, float ref, float d)
{
    switch (cmp) {
    case IR_CMP_GT: return ref > d;
    case IR_CMP_EQ: return ref == d;
    case IR_CMP_GE: return ref >= d;
    case IR_CMP_LT: return ref < d;
    case IR_CMP_NE: return ref < d || ref > d;
    case IR_CMP_LE: return ref <= d;
    default: return 0;
    }
}

/* a denormal as 0 of its sign: how the G92's compare takes a depth texel
 * and the reference (gl-gpu gdepth, docs/hw/3d.md "Depth compare") */
static float ftz(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    if ((x.u & 0x7f800000u) == 0) x.u &= 0x80000000u;
    return x.f;
}

/* texel (x, y, z); on a depth texture its depth in all four components,
 * or with a reference (ref not NULL) and a compare the comparison's 1 or 0
 * (denormals compared as 0) */
static void fetch(const struct sh_texture *t, int x, int y, int z, const float *ref, float out[4])
{
    int bx, by, bz = 0;
    u32 w = t->width, h = t->height;
    const float *p;
    int ix = addr(x, (int)w, t->address[0], &bx);
    int iy = addr(y, (int)h, t->address[1], &by);
    int iz = 0;
    if (t->target == IR_TEX_3D) iz = addr(z, (int)t->depth, t->address[2], &bz);
    else if (t->target == IR_TEX_CUBE) iz = z;      /* face, already resolved */
    if (bx || by || bz) {
        memcpy(out, t->border, 4 * sizeof(float));
    } else {
        p = t->texels + 4u * (((u32)iz * h + (u32)iy) * w + (u32)ix);
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
    }
    if (t->depth_mode != SH_DEPTH_NONE) {
        float d = out[0];
        if (ref && t->compare != IR_CMP_NONE) d = depth_cmp(t->compare, ftz(*ref), ftz(d)) ? 1.0f : 0.0f;
        out[1] = out[2] = out[3] = out[0] = d;
    }
}

/* a depth texture's sample from its filtered depth (all four components) */
static void depth_out(const struct sh_texture *t, float out[4])
{
    switch (t->depth_mode) {
    case SH_DEPTH_LUMINANCE: out[3] = 1.0f; break;
    case SH_DEPTH_ALPHA: out[0] = out[1] = out[2] = 0.0f; break;
    default: break;
    }
}

/* Linear filter weights as the texture unit uses them (weight_bits n):
 * each axis weight is rounded half up to a multiple of 1/2^n. The G92
 * does this with n = 8: sampling texels 0 and 1 at the 1025 fractions
 * k/1024 gives 257 distinct weights, k/1024 * 256 rounded half up
 * (0.5 -> 1, 1.5 -> 2, 253.5 -> 254), and at 997 coordinates u = j/997
 * the weight is frac(u * width - 0.5) rounded so, not u or u * width
 * (shader-gpu filter, docs/history/hardware-2026-12-13.md 2026-11-03). The corner weights
 * built from them: sample_2d, sample_3d. */

/* A coordinate as the texture unit takes it (G92, shader-gpu assume texinf
 * and texwrap, docs/history/hardware-2026-12-13.md 2026-11-03): WRAP applies to the
 * normalised coordinate before it is scaled to texels, u - floor(u) (600
 * of 600 coordinates up to 2^20 exact; scaling first missed 15); then a
 * NaN coordinate becomes 0, so under WRAP +-inf and huge values sample as
 * u = 0, and under CLAMP +inf / -inf take the last / first texel like any
 * huge value while NaN takes the first. Measured with WRAP and CLAMP; D3D
 * leaves all of it open. */
static float coord(float u, u32 mode)
{
    if (mode == SH_ADDR_WRAP) u = u - floorf(u);   /* NaN for +-inf */
    return u == u ? u : 0.0f;
}

static float safe_floor(float v)
{
    if (!(v > -1e9f)) return -1e9f;     /* NaN and huge negative */
    if (v > 1e9f) return 1e9f;
    return floorf(v);
}

static void sample_2d(const struct sh_texture *t, float u, float v, int layer, const float *ref, float out[4])
{
    u = coord(u, t->address[0]);
    v = coord(v, t->address[1]);
    if (t->filter == SH_FILTER_LINEAR) {
        float fu = u * (float)t->width - 0.5f, fv = v * (float)t->height - 0.5f;
        float x0 = safe_floor(fu), y0 = safe_floor(fv);
        float a = fu - x0, b = fv - y0, c00[4], c10[4], c01[4], c11[4];
        int ix = (int)x0, iy = (int)y0, k;
        fetch(t, ix, iy, layer, ref, c00); fetch(t, ix + 1, iy, layer, ref, c10);
        fetch(t, ix, iy + 1, layer, ref, c01); fetch(t, ix + 1, iy + 1, layer, ref, c11);
        if (!(a >= 0.0f && a <= 1.0f)) a = 0.0f;
        if (!(b >= 0.0f && b <= 1.0f)) b = 0.0f;
        if (t->weight_bits) {
            /* The G92's four weights, in units of 1/2^n: A, B the rounded
             * axis weights, the corner w11 = A * B / 2^n rounded half up,
             * the others from it so the four sum to 2^n. Read directly from
             * a 2x2 texture with one-hot texels at 399 (u, v): all match
             * (rounding each product instead missed 7). */
            float sc = (float)(1u << t->weight_bits), A = floorf(a * sc + 0.5f), B = floorf(b * sc + 0.5f);
            float W11 = floorf(A * B / sc + 0.5f);
            float w00 = (sc - A - B + W11) / sc, w10 = (A - W11) / sc, w01 = (B - W11) / sc, w11 = W11 / sc;
            for (k = 0; k < 4; k++) out[k] = c00[k] * w00 + c10[k] * w10 + c01[k] * w01 + c11[k] * w11;
        } else {
            for (k = 0; k < 4; k++)
                out[k] = (c00[k] * (1 - a) + c10[k] * a) * (1 - b) + (c01[k] * (1 - a) + c11[k] * a) * b;
        }
    } else {
        fetch(t, (int)safe_floor(u * (float)t->width), (int)safe_floor(v * (float)t->height), layer, ref, out);
    }
}

static void sample_3d(const struct sh_texture *t, const float cin[3], float out[4])
{
    float c[3];
    c[0] = coord(cin[0], t->address[0]);
    c[1] = coord(cin[1], t->address[1]);
    c[2] = coord(cin[2], t->address[2]);
    if (t->filter == SH_FILTER_LINEAR) {
        float fw = c[2] * (float)t->depth - 0.5f, z0 = safe_floor(fw), g = fw - z0, lo[4], hi[4];
        int iz = (int)z0, k;
        /* bilinear in each slice, then blend the two slices */
        float fu = c[0] * (float)t->width - 0.5f, fv = c[1] * (float)t->height - 0.5f;
        float x0 = safe_floor(fu), y0 = safe_floor(fv), a = fu - x0, b = fv - y0;
        int ix = (int)x0, iy = (int)y0, layer;
        if (!(a >= 0.0f && a <= 1.0f)) a = 0.0f;
        if (!(b >= 0.0f && b <= 1.0f)) b = 0.0f;
        if (!(g >= 0.0f && g <= 1.0f)) g = 0.0f;
        if (t->weight_bits) {
            /* The G92's eight weights (units of 1/2^n), read from a 2x2x2
             * volume with one-hot texels at 299 (u, v, w): all match
             * (shader-gpu tri, docs/history/hardware-2026-12-13.md 2026-11-03). A, B, C are
             * the rounded axis weights; each slice z has the total T = C
             * (z = 1) or 2^n - C (z = 0), and within it, rounding each
             * product half up:
             *   X1 = A * T, X0 = T - X1          (x totals)
             *   w11 = X1 * B, w10 = X1 - w11
             *   w00 = X0 * (2^n - B), w01 = X0 - w00
             * For T = 2^n this is exactly the 2D rule of sample_2d (all
             * 65536 (A, B)). */
            float sc = (float)(1u << t->weight_bits), A = floorf(a * sc + 0.5f), B = floorf(b * sc + 0.5f);
            float C = floorf(g * sc + 0.5f), w[8];
            int z;
            for (z = 0; z < 2; z++) {
                float T = z ? C : sc - C, X1 = floorf(A * T / sc + 0.5f), X0 = T - X1;
                float w11 = floorf(X1 * B / sc + 0.5f), w00 = floorf(X0 * (sc - B) / sc + 0.5f);
                w[z * 4 + 0] = w00 / sc;                 /* index z * 4 + y * 2 + x */
                w[z * 4 + 1] = (X1 - w11) / sc;
                w[z * 4 + 2] = (X0 - w00) / sc;
                w[z * 4 + 3] = w11 / sc;
            }
            for (layer = 0; layer < 2; layer++) {
                float c00[4], c10[4], c01[4], c11[4];
                fetch(t, ix, iy, iz + layer, NULL, c00); fetch(t, ix + 1, iy, iz + layer, NULL, c10);
                fetch(t, ix, iy + 1, iz + layer, NULL, c01); fetch(t, ix + 1, iy + 1, iz + layer, NULL, c11);
                for (k = 0; k < 4; k++) {
                    float v = c00[k] * w[layer * 4] + c10[k] * w[layer * 4 + 1] + c01[k] * w[layer * 4 + 2] +
                              c11[k] * w[layer * 4 + 3];
                    if (layer) out[k] += v;
                    else out[k] = v;
                }
            }
            return;
        }
        for (layer = 0; layer < 2; layer++) {
            float c00[4], c10[4], c01[4], c11[4], *dst = layer ? hi : lo;
            fetch(t, ix, iy, iz + layer, NULL, c00); fetch(t, ix + 1, iy, iz + layer, NULL, c10);
            fetch(t, ix, iy + 1, iz + layer, NULL, c01); fetch(t, ix + 1, iy + 1, iz + layer, NULL, c11);
            for (k = 0; k < 4; k++)
                dst[k] = (c00[k] * (1 - a) + c10[k] * a) * (1 - b) + (c01[k] * (1 - a) + c11[k] * a) * b;
        }
        for (k = 0; k < 4; k++) out[k] = lo[k] * (1 - g) + hi[k] * g;
    } else {
        fetch(t, (int)safe_floor(c[0] * (float)t->width), (int)safe_floor(c[1] * (float)t->height),
              (int)safe_floor(c[2] * (float)t->depth), NULL, out);
    }
}

static void sample_cube(const struct sh_texture *t, const float c[3], float out[4])
{
    float rx = c[0], ry = c[1], rz = c[2], ax = fabsf(rx), ay = fabsf(ry), az = fabsf(rz);
    float sc, tc, ma;
    int face;
    struct sh_texture ft = *t;
    if (az >= ax && az >= ay) {
        ma = az;
        if (rz >= 0) { face = 4; sc = rx; tc = -ry; } else { face = 5; sc = -rx; tc = -ry; }
    } else if (ay >= ax) {
        ma = ay;
        if (ry >= 0) { face = 2; sc = rx; tc = rz; } else { face = 3; sc = rx; tc = -rz; }
    } else {
        ma = ax;
        if (rx >= 0) { face = 0; sc = -rz; tc = -ry; } else { face = 1; sc = rz; tc = -ry; }
    }
    if (ma == 0.0f) {                    /* the zero direction: +Z, centre */
        face = 4;
        sc = tc = 0.0f;
        ma = 1.0f;
    }
    if (!(ma > 0.0f)) { out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f; return; }
    ft.address[0] = ft.address[1] = SH_ADDR_CLAMP;   /* no seamless filtering across faces */
    sample_2d(&ft, (sc / ma + 1.0f) * 0.5f, (tc / ma + 1.0f) * 0.5f, face, NULL, out);
}

void sh_tex_sample(const struct sh_texture *t, const float coord[3], float out[4])
{
    sh_tex_sample_ref(t, coord, NULL, out);
}

void sh_tex_sample_ref(const struct sh_texture *t, const float coord[3], const float *ref, float out[4])
{
    if (!t || !t->texels || !t->width || !t->height) {
        out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f;
        return;
    }
    switch (t->target) {
    case IR_TEX_CUBE: sample_cube(t, coord, out); break;
    case IR_TEX_3D:
        if (!t->depth) { out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f; return; }
        sample_3d(t, coord, out);
        break;
    default: sample_2d(t, coord[0], t->target == IR_TEX_1D ? 0.0f : coord[1], 0, ref, out); break;
    }
    depth_out(t, out);
}
