/* SPDX-License-Identifier: MIT */
/*
 * test_texconv.c - hal32/d3d/texconv.h: L6V5U5 -> X8L8V8U8 for all 65536
 * texels against the D3D normalisation (texconv.h: 15 -> 1.0, -16 ->
 * -1.0, negative v -> v / 16, positive v -> v / 15 up to the 8-bit step,
 * L / 63), read back as the G92 reads X8L8V8U8 (SNORM v / 127 with -128
 * clamped, UNORM / 255); and the 16 texels of Wine's d3d9 visual.c
 * test_signed_formats (designed on and checked against Windows drivers),
 * whose V8U8 and X8L8V8U8 data are the same values after normalisation.
 */
#include <stdio.h>
#include <math.h>
#include "d3d/texconv.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static float snorm8(u8 b)
{
    float f = (float)(signed char)b / 127.0f;
    return f < -1.0f ? -1.0f : f;
}

static int s5(u32 v)                    /* 5-bit two's complement */
{
    v &= 31u;
    return (v & 16u) ? (int)v - 32 : (int)v;
}

/* D3D's value of a 5-bit du/dv (texconv.h) */
static float d3d_s5(int v)
{
    return v < 0 ? (float)v / 16.0f : (float)v / 15.0f;
}

int main(void)
{
    /* Wine d3d9 visual.c test_signed_formats: content_l6v5u5 and the same
     * texels as V8U8 (content_v8u8) and X8L8V8U8 (content_x8l8v8u8) */
    static const u16 l6[16] = { 0x0000, 0xfdef, 0x0230, 0xfc00, 0x0010, 0x0200, 0x01e0, 0x000f,
                                0x4067, 0x53b9, 0x0421, 0xffff, 0x8108, 0x0318, 0xc28c, 0x909c };
    static const u32 x8[16] = { 0x00000000, 0x00ff7f7f, 0x00008880, 0x00ff0000, 0x00000080, 0x00008000, 0x00007f00,
                                0x0000007f, 0x0041193b, 0x0051e8c8, 0x00040808, 0x00fff8f8, 0x00824444, 0x0000c0c0,
                                0x00c2a066, 0x009222e0 };
    u32 t, i, worst_l = 0;
    float worst_uv = 0.0f;
    for (i = 0; i < 16; i++) {
        u8 src[2], dst[4];
        u32 got;
        src[0] = (u8)l6[i];
        src[1] = (u8)(l6[i] >> 8);
        texconv_l6v5u5(src, dst, 1);
        got = (u32)dst[0] | (u32)dst[1] << 8 | (u32)dst[2] << 16 | (u32)dst[3] << 24;
        CHECK(got == x8[i], "Wine texel %u: L6V5U5 %04x -> %08x, Windows-checked X8L8V8U8 %08x", i, l6[i], got, x8[i]);
    }
    for (t = 0; t < 65536; t++) {
        u8 src[2], dst[4];
        int du = s5(t), dv = s5(t >> 5), l = (int)(t >> 10);
        float eu, ev, gu, gv, gl, el;
        src[0] = (u8)t;
        src[1] = (u8)(t >> 8);
        texconv_l6v5u5(src, dst, 1);
        gu = snorm8(dst[0]);
        gv = snorm8(dst[1]);
        gl = (float)dst[2] / 255.0f;
        eu = d3d_s5(du);
        ev = d3d_s5(dv);
        el = (float)l / 63.0f;
        /* the sign always, the value within an 8-bit step, the ends exact */
        CHECK((gu < 0) == (du < 0) && (gv < 0) == (dv < 0) && (gu == 0) == (du == 0) && (gv == 0) == (dv == 0),
              "texel %04x: sign of du %d / dv %d lost (%g %g)", t, du, dv, (double)gu, (double)gv);
        if (fabsf(gu - eu) > worst_uv) worst_uv = fabsf(gu - eu);
        if (fabsf(gv - ev) > worst_uv) worst_uv = fabsf(gv - ev);
        CHECK(fabsf(gu - eu) <= 1.0f / 127.0f && fabsf(gv - ev) <= 1.0f / 127.0f,
              "texel %04x: du %d -> %g (D3D %g), dv %d -> %g (D3D %g)", t, du, (double)gu, (double)eu, dv, (double)gv,
              (double)ev);
        if (du == 15) CHECK(gu == 1.0f, "du 15 is not 1.0 (%g)", (double)gu);
        if (du == -16) CHECK(gu == -1.0f, "du -16 is not -1.0 (%g)", (double)gu);
        if (du == -15) CHECK(gu > -1.0f, "du -15 is -1.0");
        CHECK(dst[3] == 0, "texel %04x: X byte %02x", t, dst[3]);
        CHECK(fabsf(gl - el) <= 0.5f / 255.0f + 1e-6f, "texel %04x: L %d -> %u (D3D %g)", t, l, dst[2], (double)el);
        if ((u32)fabsf(gl * 255.0f - el * 255.0f) > worst_l) worst_l = (u32)fabsf(gl * 255.0f - el * 255.0f);
    }
    /* a row: texels in order, nothing written past the end */
    {
        u8 src[8] = { 0x08, 0x83, 0x1f, 0x00, 0xe0, 0x01, 0xff, 0xff }, dst[20];
        for (i = 0; i < 20; i++) dst[i] = 0xAA;
        texconv_l6v5u5(src, dst, 4);
        CHECK(dst[0] == 0x44 && dst[1] == 0xc0 && dst[2] == 0x82 && dst[4] == 0xf8 && dst[8] == 0 && dst[9] == 0x7f &&
              dst[12] == 0xf8 && dst[13] == 0xf8 && dst[14] == 0xff && dst[16] == 0xAA,
              "row of 4: %02x %02x %02x .. %02x %02x %02x", dst[0], dst[1], dst[2], dst[12], dst[13], dst[16]);
    }
    /* colour key ranges: every texel of a channel, decoded as the sampler
     * does (v / (2^bits - 1)), is inside exactly when it is the key */
    {
        static const struct { const char *name; u32 mask[4]; u32 low, high; } k[] = {
            { "R5G6B5", { 0xF800, 0x07E0, 0x001F, 0 }, 0xF81F, 0xF81F },
            { "X8R8G8B8", { 0x00FF0000, 0x0000FF00, 0x000000FF, 0 }, 0xFF00FF00, 0xFF00FF00 },
            { "A8R8G8B8", { 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000 }, 0x7F00FF00, 0x7F00FF00 },
            { "A1R5G5B5", { 0x7C00, 0x03E0, 0x001F, 0x8000 }, 0x0000, 0x0000 },
            { "A4R4G4B4", { 0x0F00, 0x00F0, 0x000F, 0xF000 }, 0xF123, 0xF345 },     /* a range */
            { "R5G6B5, high 0", { 0xF800, 0x07E0, 0x001F, 0 }, 0x1234, 0 },
        };
        u32 f, c;
        for (f = 0; f < sizeof k / sizeof k[0]; f++) {
            float lo[4], hi[4];
            texconv_ckey(k[f].low, k[f].high, k[f].mask, lo, hi);
            for (c = 0; c < 4; c++) {
                u32 m = k[f].mask[c], shift = 0, n, v, vl, vh;
                if (!m) {
                    CHECK(lo[c] < 0.0f && hi[c] > 1.0f, "%s: missing channel %u not always in range", k[f].name, c);
                    continue;
                }
                while (!((m >> shift) & 1u)) shift++;
                n = m >> shift;
                vl = (k[f].low & m) >> shift;
                vh = (k[f].high & m) >> shift;
                if (vh < vl) vh = vl;
                for (v = 0; v <= n; v++) {
                    float t = (float)v / (float)n;
                    int in = t > lo[c] && t < hi[c];
                    CHECK(in == (v >= vl && v <= vh), "%s channel %u: value %u %s the key's range %u..%u (%g..%g)",
                          k[f].name, c, v, in ? "inside" : "outside", vl, vh, (double)lo[c], (double)hi[c]);
                }
            }
        }
    }
    printf("test_texconv: %d checks, %d failures (L6V5U5: du/dv within %.4f of D3D's value, L exact to the 8-bit step)\n",
           checks, fails, (double)worst_uv);
    return fails ? 1 : 0;
}
