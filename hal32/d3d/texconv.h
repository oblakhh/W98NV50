/* SPDX-License-Identifier: MIT */
/*
 * texconv.h - texel conversions the HAL makes when it uploads a texture
 * (texture.c), for formats the G92 cannot sample as stored, and a colour
 * key's range for the pixel programs. Header only, free of Windows
 * types: hal32/tests/test_texconv.c checks them.
 *
 * L6V5U5 (D3DFMT_L6V5U5, DDPF_BUMPDUDV | DDPF_BUMPLUMINANCE, 16 bits: du
 * in bits 0-4, dv in 5-9, both 5-bit two's complement, luminance in
 * 10-15 unsigned): the G92's B6G5R5 TIC format reads the 5-bit du/dv
 * unsigned whatever the TIC types say (docs/history/hardware-2026-12-13.md 2026-11-03), so
 * the copy the 3D engine samples is X8L8V8U8 (byte 0 du, 1 dv, both
 * signed, read SNORM: v / 127, -128 clamped to -1; byte 2 luminance,
 * UNORM; byte 3 unused), the HAL's existing bump format with the same
 * fixed-function programs (du, dv in .xy, L in .z).
 *
 * The range: D3D reads a 5-bit du/dv of 15 as 1.0 and -16 as -1.0, and
 * -15 not as -1.0 (Wine dlls/d3d9/tests/visual.c test_signed_formats,
 * results from Windows drivers: its V8U8 data are the L6V5U5 data after
 * that normalisation, 15 -> 0x7f, -16 -> 0x80, -15 -> 0x88, 7 -> 0x3b,
 * -7 -> 0xc8, 1 -> 0x08, -1 -> 0xf8). So a negative value v becomes v * 8
 * (exactly v / 16 on [-1, 1)), a positive one v * 8 + v / 2 (bit
 * replication: 15 -> 127, 1.0 exactly). This is what Wine's wined3d does
 * for the same conversion (utils.c convert_r5g5_snorm_l6_unorm_ext, read
 * 2026-11-10; nothing copied). Luminance 0..63 becomes round(L * 255 /
 * 63) (Wine's X8L8V8U8 data for the same texels: 48 -> 0xc2, 32 -> 0x82).
 *
 * Portable C (CLAUDE.md rule 2 does not bind hal32, kept to it anyway).
 */
#ifndef NV50HAL_TEXCONV_H
#define NV50HAL_TEXCONV_H

#include "nv50core/types.h"

/* a 5-bit two's complement du or dv (the low 5 bits of v) as the signed
 * byte of X8L8V8U8 */
static __inline u8 texconv_s5(u32 v)
{
    v &= 31u;
    return (u8)((v & 16u) ? v << 3 : (v << 3) | (v >> 1));
}

/* a 6-bit luminance as the unsigned byte of X8L8V8U8 */
static __inline u8 texconv_u6(u32 l)
{
    return (u8)(((l & 63u) * 255u + 31u) / 63u);
}

/* n L6V5U5 texels (little-endian 16-bit words at src) into n X8L8V8U8
 * texels at dst */
static __inline void texconv_l6v5u5(const u8 *src, u8 *dst, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        u32 t = (u32)src[2 * i] | (u32)src[2 * i + 1] << 8;
        dst[4 * i + 0] = texconv_s5(t);
        dst[4 * i + 1] = texconv_s5(t >> 5);
        dst[4 * i + 2] = texconv_u6(t >> 10);
        dst[4 * i + 3] = 0;
    }
}

/*
 * A texture's source colour key (DDCOLORKEY low / high value, in the
 * texture's own pixel format) as the range the pixel programs discard
 * (shader/frontend/ffconst.h FFPS_C_CKEY_LO / HI, shader/frontend/design.md
 * "Colour keying"): per channel (masks r, g, b, a; 0 = the format has none)
 * the key's value decoded as the sampler decodes it, v / (2^bits - 1), minus
 * half a step for lo, the high value's plus half a step for hi; a channel the
 * format lacks gets (-1, 2), which every sample is in. A high value below
 * the low one in a channel (a single key whose high value was left 0)
 * counts as the low value.
 */
static __inline void texconv_ckey(u32 low, u32 high, const u32 mask[4], float lo[4], float hi[4])
{
    u32 c;
    for (c = 0; c < 4; c++) {
        u32 m = mask[c], shift = 0, vl, vh;
        float n;
        if (!m) {
            lo[c] = -1.0f;
            hi[c] = 2.0f;
            continue;
        }
        while (!((m >> shift) & 1u)) shift++;
        n = (float)(m >> shift);
        vl = (low & m) >> shift;
        vh = (high & m) >> shift;
        if (vh < vl) vh = vl;
        lo[c] = ((float)vl - 0.5f) / n;
        hi[c] = ((float)vh + 0.5f) / n;
    }
}

#endif
