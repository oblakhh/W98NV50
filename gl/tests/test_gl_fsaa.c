/* SPDX-License-Identifier: MIT */
/* test_gl_fsaa.c - forced FSAA (G11) on the host, over the fake channel
 * (fake.h: clears reach every sample of a multisampled target, the 2D
 * engine's bilinear blit is carried out): at the driver's levels 2, 4 and
 * 8 (gl_os.fsaa) a drawable gets a multisampled colour buffer of
 * core/msaa.h's kind and size (4x/8x 32-bpp compressed from 64 KiB up), a
 * depth/stencil buffer at the level (4x/8x compressed likewise), the 8x
 * intermediate, and keeps
 * its single-sampled colour buffer; the targets are bound in elements
 * with MULTISAMPLE_MODE and multisample rasterization on; the resolve
 * (core/msaa.c's parameters) gives every pixel the mean of its own
 * samples, once a picture, before glReadPixels and the copy out; depth
 * reads the mean of the samples and stencil the centremost one; a level
 * that does not fit the VRAM gl_os.vram_free reports, the engines' 8192
 * elements or BO_ALLOC falls back one level at a time, logged; at 1x
 * nothing of it happens. Since docs/history/plans/msaa-plan.md WP0 also
 * g3d_ms_ctrl's MULTISAMPLE_CTRL and the scenes' sample positions
 * (gls.pos: the caller's, or core/msaa.h's when it gives none). Since its
 * WP2 a pixel format's samples (desc.samples): the same buffers at the
 * format's level whatever the tab says (P-D3), GL_SAMPLE_BUFFERS and
 * GL_SAMPLES, the methods each multisample state sends (MULTISAMPLE_ENABLE,
 * MULTISAMPLE_CTRL, MSAA_MASK by P-D8, the point rule, the smoothing
 * enables) and when (the enables, glSampleCoverage, a list, a pop, a
 * drawable bound), the clear under every sample (the fake applies
 * MSAA_MASK to clears), the stencil quad without the coverage, the fall
 * back through gl_os.vram_free (P-D10). */
#include "gltest.h"
#include "scenes_int.h"
#include "msaa.h"
#include "hw/nv50_defs.h"

static const GLubyte pal[6] = { 0, 32, 64, 96, 128, 255 };

static void colour(int x, int y, GLubyte *c)
{
    c[0] = pal[(x + y) % 6];
    c[1] = pal[(x * 3 + y * 5) % 6];
    c[2] = pal[(x / 2 + y * 7) % 6];
    c[3] = pal[(x * 5 + y) % 6];
}

static int stored(int v, int bits)
{
    int max = (1 << bits) - 1, q = (v * max + 127) / 255;
    if (!bits) return 255;
    if (bits == 8) return v;
    return (q * 255 * 2 + max) / (2 * max);
}

static void paint(int w, int h)
{
    int x, y;
    G(Enable)(GL_SCISSOR_TEST);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            GLubyte c[4];
            colour(x, y, c);
            G(Scissor)(x, y, 1, 1);
            G(ClearColor)(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, c[3] / 255.0f);
            G(Clear)(GL_COLOR_BUFFER_BIT);
        }
    G(Disable)(GL_SCISSOR_TEST);
}

static u32 log2u(u32 n)
{
    u32 k = 0;
    while (n > 1) { n >>= 1; k++; }
    return k;
}

/* what set_bytes (fb.c) counts for a w x h drawable at ms samples */
static u64 bytes_at(u32 w, u32 h, u32 bpp, u32 ms)
{
    u64 n = nv50_ms_surface_bytes(w, h, bpp, 1) + (u64)nv50_ms_surface_bytes(w, h, 64, ms);
    if (ms > 1) n += (u64)nv50_ms_surface_bytes(w, h, bpp, ms) + nv50_ms_temp_bytes(w, h, bpp, ms);
    return n;
}

/* the centremost sample (nearest the pixel's centre, the lowest-numbered
 * of the nearest) at each level, from core/msaa.c's table worked by hand:
 * 2x (4,4) (c,c) tie; 4x all four 2 + 6 off; 8x samples 3 (7,b) and 4
 * (9,5) are 1 + 3 off */
static u32 centre_of(u32 ms)
{
    return ms == 8 ? 3 : 0;
}

static void run(u32 color, u32 fsaa)
{
    static GLubyte buf[64 * 64 * 4], buf2[64 * 64 * 4];
    static GLfloat zf[64 * 64];
    static GLubyte sb[64 * 64];
    const int w = 37, h = 23;
    u32 ms = fsaa ? nv50_ms_level(fsaa) : 1, bpp = color == GL_DRV_COLOR_B5G6R5 ? 16 : 32, sx, sy;
    u32 kind, flags, b0, i;
    u64 size;
    int bits[4], x, y, bad;
    char what[64];
    snprintf(what, sizeof what, "%ux %u bpp", ms, bpp);
    setup_fsaa = fsaa;
    CHECKF(setup((u32)w, (u32)h, color, 24, 8) == 0, "%s", what);
    setup_fsaa = 0;
    sx = nv50_ms_shift_x(ms);
    sy = nv50_ms_shift_y(ms);
    bits[0] = bits[2] = bpp == 16 ? 5 : 8;
    bits[1] = bpp == 16 ? 6 : 8;
    bits[3] = bpp == 16 ? 0 : 8;
    CHECKF(gl_drv_drawable_samples(D) == ms, "%s: %u samples", what, gl_drv_drawable_samples(D));
    CHECKF(F.vram_asked == (ms > 1 ? 1u : 0u), "%s: vram_free asked %u times", what, F.vram_asked);

    /* the buffers */
    CHECKF(fake_bo_info(D->color.gpu, &kind, &flags, &size) == 0 && kind == 0x70 && !(flags & GL_BO_COMPRESS) &&
           size == nv50_ms_surface_bytes(w, h, bpp, 1), "%s: colour kind %x flags %x size %llu", what, kind, flags,
           (unsigned long long)size);
    if (ms > 1) {
        CHECKF(fake_bo_info(D->msc.gpu, &kind, &flags, &size) == 0 && kind == nv50_ms_kind(0x70, bpp, ms) &&
               !!(flags & GL_BO_COMPRESS) == (ms >= 4 && bpp == 32 && size >= 0x10000) &&
               size == nv50_ms_surface_bytes(w, h, bpp, ms),
               "%s: multisampled colour kind %x flags %x size %llu", what, kind, flags, (unsigned long long)size);
        CHECKF(ms == 8 ? fake_bo_info(D->tmp.gpu, &kind, &flags, &size) == 0 && kind == 0x70 &&
                             size == nv50_ms_temp_bytes(w, h, bpp, ms)
                       : D->tmp.handle == 0, "%s: the 8x intermediate", what);
    } else {
        CHECKF(D->msc.handle == 0 && D->tmp.handle == 0, "%s: no multisampled buffers at 1x", what);
    }
    CHECKF(fake_bo_info(D->zeta.gpu, &kind, &flags, &size) == 0 && kind == 0x60 + log2u(ms) &&
           !!(flags & GL_BO_COMPRESS) == (ms >= 4 && size >= 0x10000) && size == nv50_ms_surface_bytes(w, h, 64, ms),
           "%s: depth kind %x flags %x size %llu", what, kind, flags, (unsigned long long)size);
    CHECKF(D->bytes == bytes_at((u32)w, (u32)h, bpp, ms), "%s: %llu bytes", what, (unsigned long long)D->bytes);
    if (ms > 1) CHECKF(strstr(F.last_line, "forced by the driver's setting") != NULL, "%s: [%s]", what, F.last_line);

    /* the targets, bound by the first clear */
    fake_log_reset(&F);
    G(ClearColor)(0.0f, 0.0f, 0.0f, 0.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    {
        const u32 *m = F.last[NV50_SUBCH_3D];
        gpu_addr rt = ms > 1 ? D->msc.gpu : D->color.gpu;
        CHECKF(m[NV50_3D_RT_HORIZ(0) / 4] == (u32)w << sx && m[NV50_3D_RT_VERT(0) / 4] == (u32)h << sy,
               "%s: RT %x %x", what, m[NV50_3D_RT_HORIZ(0) / 4], m[NV50_3D_RT_VERT(0) / 4]);
        CHECKF(m[NV50_3D_RT_ADDRESS_LOW(0) / 4] == (u32)rt && m[NV50_3D_RT_ADDRESS_HIGH(0) / 4] == (u32)(rt >> 32),
               "%s: the target's address", what);
        CHECKF(m[NV50_3D_ZETA_HORIZ / 4] == (u32)w << sx && m[NV50_3D_ZETA_VERT / 4] == (u32)h << sy, "%s: ZETA %x %x",
               what, m[NV50_3D_ZETA_HORIZ / 4], m[NV50_3D_ZETA_VERT / 4]);
        CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_MULTISAMPLE_MODE) >= 1 && m[NV50_3D_MULTISAMPLE_MODE / 4] == nv50_ms_mode(ms),
               "%s: MULTISAMPLE_MODE %u", what, m[NV50_3D_MULTISAMPLE_MODE / 4]);
        CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_MULTISAMPLE_ENABLE) >= 1 &&
               m[NV50_3D_MULTISAMPLE_ENABLE / 4] == (ms > 1 ? 1u : 0u), "%s: MULTISAMPLE_ENABLE %u", what,
               m[NV50_3D_MULTISAMPLE_ENABLE / 4]);
        CHECKF(m[NV50_3D_SCREEN_SCISSOR_HORIZ / 4] == (u32)w << 16 && m[NV50_3D_SCREEN_SCISSOR_VERT / 4] == (u32)h << 16,
               "%s: the screen scissor in pixels", what);
        CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_MSAA_MASK(0)) >= 1 && m[NV50_3D_MSAA_MASK(0) / 4] == 0xffff &&
               m[NV50_3D_MSAA_MASK(3) / 4] == 0xffff, "%s: the sample mask every sample", what);
        CHECKF(m[NV50_3D_POINT_RASTER_RULES / 4] == (ms > 1 ? NV50_3D_POINT_RASTER_RULES_D3D : NV50_3D_POINT_RASTER_RULES_OGL),
               "%s: POINT_RASTER_RULES %u", what, m[NV50_3D_POINT_RASTER_RULES / 4]);
    }

    /* GL 1.3's multisample state (docs/history/plans/gl13-plan.md X4) does not
     * reach the forced FSAA: with GL_MULTISAMPLE off and the three others
     * on, a coverage of 0 inverted, the 3D class keeps its MULTISAMPLE_ENABLE
     * and sample mask, and GL_SAMPLE_BUFFERS and GL_SAMPLES stay 0 */
    gl_scr.options |= GL_OPT_EXT_TEST;
    if (gl_caps_core(13)) {
        GLint sb = -1, sn = -1;
        fake_log_reset(&F);
        G(Disable)(GL_MULTISAMPLE);
        G(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        G(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
        G(Enable)(GL_SAMPLE_COVERAGE);
        ((gl_pfn_SampleCoverage)gl_ext_table[GL_X_SampleCoverage])(0.0f, GL_TRUE);
        G(GetIntegerv)(GL_SAMPLE_BUFFERS, &sb);
        G(GetIntegerv)(GL_SAMPLES, &sn);
        G(Begin)(GL_TRIANGLES);
        G(Vertex2f)(-1.0f, -1.0f);
        G(Vertex2f)(1.0f, -1.0f);
        G(Vertex2f)(-1.0f, 1.0f);
        G(End)();
        G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        G(Flush)();
        {
            const u32 *m = F.last[NV50_SUBCH_3D];
            CHECKF(G(GetError)() == GL_NO_ERROR && sb == 0 && sn == 0, "%s: GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", what,
                   sb, sn);
            CHECKF(m[NV50_3D_MSAA_MASK(0) / 4] == 0xffff && m[NV50_3D_MULTISAMPLE_CTRL / 4] == 0 &&
                   m[NV50_3D_MULTISAMPLE_ENABLE / 4] == (ms > 1 ? 1u : 0u),
                   "%s: the multisample enables reached the 3D class (mask %x, ctrl %x, enable %u)", what,
                   m[NV50_3D_MSAA_MASK(0) / 4], m[NV50_3D_MULTISAMPLE_CTRL / 4], m[NV50_3D_MULTISAMPLE_ENABLE / 4]);
        }
        G(Enable)(GL_MULTISAMPLE);
        G(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
        G(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
        G(Disable)(GL_SAMPLE_COVERAGE);
        ((gl_pfn_SampleCoverage)gl_ext_table[GL_X_SampleCoverage])(1.0f, GL_FALSE);
    }
    gl_scr.options &= ~GL_OPT_EXT_TEST;

    /* every sample cleared: the resolve gives each pixel its own colour */
    paint(w, h);
    b0 = F.bilinear;
    memset(buf, 0xcd, sizeof buf);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (bad = 0, y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            GLubyte c[4];
            int k;
            colour(x, y, c);
            for (k = 0; k < 4; k++) if (buf[(y * w + x) * 4 + k] != stored(c[k], bits[k])) bad++;
        }
    CHECKF(bad == 0, "%s: %d components wrong after the clears", what, bad);
    CHECKF(F.bilinear - b0 == (ms > 1 ? nv50_ms_resolve_passes(ms) : 0u), "%s: %u resolve blits", what, F.bilinear - b0);
    CHECKF(F.bad_blits == 0, "%s: %u blits refused", what, F.bad_blits);
    b0 = F.bilinear;
    G(ReadPixels)(3, 2, 9, 5, GL_RGBA, GL_UNSIGNED_BYTE, buf2);
    CHECKF(F.bilinear == b0, "%s: nothing drawn, no second resolve", what);

    /* samples that differ, written by hand: the mean of each pixel's own */
    if (ms > 1) {
        u8 *mc = (u8 *)fake_cpu(&F, D->msc.gpu);
        u32 pitch = nv50_ms_pitch((u32)w, bpp, ms), bp = bpp / 8, r;
        static double mean[64 * 64][3];
        for (r = 0; r < (u32)h; r++)
            for (x = 0; x < w; x++) {
                double sum[3] = { 0, 0, 0 };
                for (i = 0; i < ms; i++) {
                    u32 ex, ey, k;
                    u8 *p;
                    nv50_ms_sample_pos(ms, i, NULL, NULL, &ex, &ey);
                    p = mc + fake_surf_off(pitch, bp, 0, ((u32)x << sx) + ex, (r << sy) + ey);
                    for (k = 0; k < 3; k++) {   /* channel k: red, green, blue */
                        u32 v = ((u32)x * 7 + r * 13 + i * 29 + k * 41) & 255;
                        if (bp == 4) {
                            p[2 - k] = (u8)v;
                        } else {
                            u32 max = k == 1 ? 63 : 31, q = v * max / 255, word = (u32)p[0] | (u32)p[1] << 8;
                            if (k == 0) word = (word & 0x07ffu) | q << 11;
                            else if (k == 1) word = (word & ~(63u << 5)) | q << 5;
                            else word = (word & ~31u) | q;
                            p[0] = (u8)word;
                            p[1] = (u8)(word >> 8);
                            v = q;
                        }
                        sum[k] += v;
                    }
                    if (bp == 4) p[3] = 255;
                }
                for (i = 0; i < 3; i++) mean[r * (u32)w + (u32)x][i] = sum[i] / ms;
            }
        D->ms_dirty = 1;
        G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        for (bad = 0, y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                u32 r0 = (u32)(h - 1 - y), k;
                for (k = 0; k < 3; k++) {
                    double m = mean[r0 * (u32)w + (u32)x][k], got = buf[(y * w + x) * 4 + k];
                    if (bp == 2) {          /* back to the stored bits */
                        double max = k == 1 ? 63.0 : 31.0;
                        got = (double)(int)(got * max / 255.0 + 0.5);
                    }
                    if (got < m - 1.0 || got > m + 1.0) bad++;
                }
            }
        CHECKF(bad == 0, "%s: %d components off the mean of their pixel's samples", what, bad);
    }

    /* depth and stencil by hand: the mean of the depths, the centremost stencil */
    {
        u8 *zb = (u8 *)fake_cpu(&F, D->zeta.gpu);
        u32 pitch = nv50_ms_pitch((u32)w, 64, ms), r;
        static float zmean[64 * 64];
        static u8 scentre[64 * 64];
        for (r = 0; r < (u32)h; r++)
            for (x = 0; x < w; x++) {
                double sum = 0.0;
                for (i = 0; i < ms; i++) {
                    u32 ex, ey;
                    float z = 0.1f + 0.01f * (float)x + 0.02f * (float)r + 0.003f * (float)i * (float)((x + (int)r) % 5);
                    u8 *p;
                    nv50_ms_sample_pos(ms, i, NULL, NULL, &ex, &ey);
                    p = zb + fake_surf_off(pitch, 1, 0, (((u32)x << sx) + ex) * 8, (r << sy) + ey);
                    memcpy(p, &z, 4);
                    p[4] = (u8)(i * 16 + ((u32)x + r) % 16);
                    sum += z;
                    if (i == centre_of(ms)) scentre[r * (u32)w + (u32)x] = p[4];
                }
                zmean[r * (u32)w + (u32)x] = (float)(sum / ms);
            }
        G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
        G(ReadPixels)(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, zf);
        G(PixelStorei)(GL_PACK_ALIGNMENT, 1);
        G(ReadPixels)(0, 0, w, h, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, sb);
        for (bad = 0, y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                u32 j = (u32)(h - 1 - y) * (u32)w + (u32)x;
                float d = zf[y * w + x] - zmean[j];
                if (d < -1e-6f || d > 1e-6f || sb[y * w + x] != scentre[j]) bad++;
            }
        CHECKF(bad == 0, "%s: %d depths or stencil indices off (the mean, sample %u)", what, bad, centre_of(ms));
        /* a part, as unsigned shorts: the rows and columns line up */
        {
            u16 us[11 * 7];
            G(ReadPixels)(5, 3, 11, 7, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, us);
            for (bad = 0, y = 0; y < 7; y++)
                for (x = 0; x < 11; x++) {
                    u32 j = (u32)(h - 1 - (3 + y)) * (u32)w + (u32)(5 + x);
                    int want = (int)(zmean[j] * 65535.0 + 0.5), d = (int)us[y * 11 + x] - want;
                    if (d < -1 || d > 1) bad++;
                }
            CHECKF(bad == 0, "%s: %d depths of the part off", what, bad);
        }
        CHECK(G(GetError)() == GL_NO_ERROR);
    }

    /* the copy out: resolved first, once a picture; a draw makes the next one resolve */
    {
        struct gl_bo dst;
        struct gl_present pr;
        struct gl_rect rc;
        u32 seq, dp = 256, bp = bpp / 8;
        const u8 *o;
        paint(w, h);
        CHECK(F.os.bo_alloc(F.os.ctx, (u64)dp * 32, 0, GL_BO_CPU, &dst) == 0);
        rc.x0 = 0; rc.y0 = 0; rc.x1 = w; rc.y1 = h;
        pr.dst = dst.gpu; pr.pitch = dp; pr.width = 64; pr.height = 32; pr.color = color;
        pr.dx = 2; pr.dy = 1; pr.nrect = 1; pr.rect = &rc;
        b0 = F.bilinear;
        CHECK(gl_drv_present(D, &pr, &seq) == 0 && seq);
        CHECKF(F.bilinear - b0 == (ms > 1 ? nv50_ms_resolve_passes(ms) : 0u), "%s: present: %u resolve blits", what,
               F.bilinear - b0);
        o = (const u8 *)dst.cpu;
        G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
        G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);   /* resolved already: the same picture */
        CHECKF(F.bilinear - b0 == (ms > 1 ? nv50_ms_resolve_passes(ms) : 0u), "%s: the read after present resolves nothing",
               what);
        for (bad = 0, y = 0; y < h; y++)        /* drawable row y (top-down) is GL row h - 1 - y */
            for (x = 0; x < w; x++) {
                const u8 *p = o + (u32)(y + 1) * dp + (u32)(x + 2) * bp;
                const GLubyte *q = buf + ((h - 1 - y) * w + x) * 4;
                if (bp == 4) {
                    if (p[2] != q[0] || p[1] != q[1] || p[0] != q[2] || p[3] != q[3]) bad++;
                } else {
                    u32 v = (u32)p[0] | (u32)p[1] << 8;
                    if ((int)q[0] != stored((int)((v >> 11) * 255 / 31), 5) && (int)q[0] != (int)(((v >> 11) * 510 + 31) / 62)) bad++;
                }
            }
        CHECKF(bad == 0, "%s: present: %d pixels wrong", what, bad);
        b0 = F.bilinear;
        CHECK(gl_drv_present(D, &pr, &seq) == 0);
        CHECKF(F.bilinear == b0, "%s: a second present with nothing drawn resolves nothing", what);
        G(Begin)(GL_TRIANGLES);
        G(Vertex2f)(-1.0f, -1.0f);
        G(Vertex2f)(1.0f, -1.0f);
        G(Vertex2f)(0.0f, 1.0f);
        G(End)();
        CHECK(gl_drv_present(D, &pr, &seq) == 0);
        CHECKF(F.bilinear - b0 == (ms > 1 ? nv50_ms_resolve_passes(ms) : 0u), "%s: a draw, then present: %u resolve blits",
               what, F.bilinear - b0);
        F.os.bo_free(F.os.ctx, &dst);
    }
    CHECKF(F.bad_blits == 0, "%s: %u blits refused", what, F.bad_blits);
    teardown();
}

/* compression only from 64 KiB up (4 KiB pages carry no tags: core/bo.c
 * refuses them with an error line) */
static void compression(void)
{
    u32 kind, flags;
    u64 size;
    setup_fsaa = 4;
    CHECK(setup(200, 150, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(fake_bo_info(D->msc.gpu, &kind, &flags, &size) == 0 && size >= 0x10000 && (flags & GL_BO_COMPRESS));
    CHECK(fake_bo_info(D->zeta.gpu, &kind, &flags, &size) == 0 && size >= 0x10000 && (flags & GL_BO_COMPRESS));
    teardown();
    CHECK(setup(20, 10, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(fake_bo_info(D->msc.gpu, &kind, &flags, &size) == 0 && size < 0x10000 && !(flags & GL_BO_COMPRESS));
    CHECK(fake_bo_info(D->zeta.gpu, &kind, &flags, &size) == 0 && size < 0x10000 && !(flags & GL_BO_COMPRESS));
    teardown();
    setup_fsaa = 0;
}

/* MULTISAMPLE_CTRL (docs/history/plans/msaa-plan.md 3.5): g3d_init leaves 0, and
 * g3d_ms_ctrl's two flags are bits 0 and 4 (Mesa nv50_state.c:196-201).
 * gl/ does not send it yet (the plan's WP2) */
static void ms_ctrl(void)
{
    static const u32 want[4] = { 0x00, 0x01, 0x10, 0x11 };
    u32 k;
    CHECK(setup(16, 8, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    G(Clear)(GL_COLOR_BUFFER_BIT);
    G(Finish)();
    CHECK(fake_count(&F, NV50_SUBCH_3D, NV50_3D_MULTISAMPLE_CTRL) >= 1 && F.last[NV50_SUBCH_3D][NV50_3D_MULTISAMPLE_CTRL / 4] == 0);
    for (k = 0; k < 4; k++) {
        u32 n = fake_count(&F, NV50_SUBCH_3D, NV50_3D_MULTISAMPLE_CTRL);
        g3d_ms_ctrl(gl_scr.pb, k & 1, k >> 1);
        gl_kick();
        CHECKF(fake_count(&F, NV50_SUBCH_3D, NV50_3D_MULTISAMPLE_CTRL) == n + 1 &&
               F.last[NV50_SUBCH_3D][NV50_3D_MULTISAMPLE_CTRL / 4] == want[k], "alpha to coverage %u, to one %u: %x", k & 1,
               k >> 1, F.last[NV50_SUBCH_3D][NV50_3D_MULTISAMPLE_CTRL / 4]);
    }
    teardown();
}

/* the scenes' sample positions (docs/history/plans/msaa-plan.md 3.6): gls_run takes
 * gls.pos as the caller gives it (gl-ref: Mesa's), and core/msaa.h's, the
 * card's, when the caller leaves it 0, in GL window coordinates */
static gl_proc pos_proc(void *ctx, const char *name)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < GL_E_COUNT; i++)
        if (!strcmp(gl_entry_names[i], name)) return gl_entry_table[i];
    return NULL;
}

static void pos_print(void *ctx, const char *line)
{
    (void)ctx;
    (void)line;
}

static void scene_pos(void)
{
    static const char *const none[1] = { "no-such-group" };
    static const double mesa4[4][2] = { { 0.375, 0.125 }, { 0.875, 0.375 }, { 0.125, 0.625 }, { 0.625, 0.875 } };
    u32 ms, i;
    CHECK(setup(16, 8, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    for (ms = 2; ms <= 8; ms *= 2) {
        struct gls e;
        memset(&e, 0, sizeof e);
        CHECK(gls_bind(&e, pos_proc, NULL) == 0);
        e.w = 16;
        e.h = 8;
        e.config = "host";
        e.print = pos_print;
        e.ms = (int)ms;
        CHECK(gls_run(&e, none, 1) == 0 && e.checks == 0);
        for (i = 0; i < ms; i++) {
            u32 x16 = 0, y16 = 0;
            nv50_ms_sample_pos(ms, i, &x16, &y16, NULL, NULL);
            CHECKF(e.pos[i][0] == x16 / 16.0 && e.pos[i][1] == 1.0 - y16 / 16.0 && gls_ms_n() == (int)ms &&
                   gls_ms_off[i][0] == e.pos[i][0] && gls_ms_off[i][1] == e.pos[i][1],
                   "%ux sample %u: %g %g", ms, i, e.pos[i][0], e.pos[i][1]);
        }
        for (; i < 8; i++) CHECK(e.pos[i][0] == 0.0 && e.pos[i][1] == 0.0);
    }
    {
        struct gls e;
        memset(&e, 0, sizeof e);
        CHECK(gls_bind(&e, pos_proc, NULL) == 0);
        e.w = 16;
        e.h = 8;
        e.config = "host";
        e.print = pos_print;
        e.ms = 4;
        e.app_ms = 1;
        memcpy(e.pos, mesa4, sizeof mesa4);
        CHECK(gls_run(&e, none, 1) == 0);
        for (i = 0; i < 4; i++)
            CHECK(e.pos[i][0] == mesa4[i][0] && e.pos[i][1] == mesa4[i][1] && gls_ms_off[i][0] == mesa4[i][0] &&
                  gls_ms_off[i][1] == mesa4[i][1]);
    }
    teardown();
}

static void fallback(void)
{
    const u32 w = 37, h = 23;
    u64 need4 = bytes_at(w, h, 32, 4), need8 = bytes_at(w, h, 32, 8);
    CHECK(need8 > need4);
    /* the budget: 8x does not fit, 4x does */
    setup_fsaa = 8;
    setup_vram = need4 + GL_FSAA_RESERVE;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4 && strstr(F.last_line, "(8x asked)"), "budget: %u samples [%s]",
           gl_drv_drawable_samples(D), F.last_line);
    teardown();
    /* nothing fits: single-sampled, logged */
    setup_vram = 1;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 1 && D->msc.handle == 0 && strstr(F.last_line, "no level fits"),
           "no room: %u samples [%s]", gl_drv_drawable_samples(D), F.last_line);
    teardown();
    setup_vram = 0;
    /* BO_ALLOC refuses the 8x colour kind, compressed and not: 4x */
    setup_fail_kind = NV_G80_STORAGE_TYPE_BLOCKLINEAR_32_MS8;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4, "refused: %u samples", gl_drv_drawable_samples(D));
    /* the screen's eight (code, TLS, stack, TIC/TSC, constants, ring,
     * staging, read-back) and the drawable's */
    CHECKF(fake_live_bos() == 8 + 3, "refused: %u buffers live (the 8x attempt's freed)", fake_live_bos());
    teardown();
    setup_fail_kind = 0;
    /* more than 8192 elements across at 8x: 4x */
    CHECK(setup(2100, 8, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4 && strstr(F.last_line, "(8x asked)"), "2100 wide: %u samples",
           gl_drv_drawable_samples(D));
    teardown();
    /* a resize takes the setting as it is then; the old buffers count as free */
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_drv_drawable_samples(D) == 8);
    F.fsaa = 2;
    F.vram_free = bytes_at(40, 30, 32, 2) + GL_FSAA_RESERVE - D->bytes;
    CHECK(gl_drv_drawable_resize(D, 40, 30) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 2 && D->d.width == 40 && D->bytes == bytes_at(40, 30, 32, 2),
           "resize: %u samples", gl_drv_drawable_samples(D));
    F.fsaa = 0;
    CHECK(gl_drv_drawable_resize(D, 41, 30) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 1 && D->msc.handle == 0, "resize to the application's: %u samples",
           gl_drv_drawable_samples(D));
    CHECKF(fake_live_bos() == 8 + 2, "%u buffers live after the resizes", fake_live_bos());
    teardown();
    setup_fsaa = 0;
}

/* ------------------------------------------------------------ a pixel format's samples (docs/history/plans/msaa-plan.md WP2) */

#define SC(v, inv) ((gl_pfn_SampleCoverage)gl_ext_table[GL_X_SampleCoverage])((GLfloat)(v), (GLboolean)(inv))

/* a triangle: the state is validated, the methods sent */
static void draw1(void)
{
    G(Begin)(GL_TRIANGLES);
    G(Vertex2f)(-1.0f, -1.0f);
    G(Vertex2f)(1.0f, -1.0f);
    G(Vertex2f)(-1.0f, 1.0f);
    G(End)();
    G(Flush)();
}

static u32 M(u32 mthd)
{
    return F.last[NV50_SUBCH_3D][mthd / 4];
}

static GLint geti(GLenum pname)
{
    GLint v = -1;
    G(GetIntegerv)(pname, &v);
    return v;
}

/* the index in the fake's log of the first `mthd` from `from` on; nlog: none */
static u32 log_find(u32 mthd, u32 from)
{
    u32 i;
    for (i = from; i < F.nlog; i++)
        if (F.log[i].subc == NV50_SUBCH_3D && F.log[i].mthd == mthd) return i;
    return F.nlog;
}

/* the value of the last `mthd` before log index `before`; def: none */
static u32 log_last(u32 mthd, u32 before, u32 def)
{
    u32 i, v = def;
    for (i = 0; i < before && i < F.nlog; i++)
        if (F.log[i].subc == NV50_SUBCH_3D && F.log[i].mthd == mthd) v = F.log[i].val;
    return v;
}

/* P-D8: the lowest floor(v x N) samples, the others inverted */
static u32 want_mask(u32 n, double v, int inv)
{
    u32 k = (u32)(v * n), m = (1u << k) - 1u;
    return (inv ? ~m : m) & ((1u << n) - 1u);
}

static void app_run(u32 color, u32 samples)
{
    static GLubyte buf[64 * 64 * 4];
    const int w = 37, h = 23;
    u32 ms = nv50_ms_level(samples), bpp = color == GL_DRV_COLOR_B5G6R5 ? 16 : 32, k, i;
    char what[64];
    int bad, x, y;
    snprintf(what, sizeof what, "format %ux %u bpp", ms, bpp);
    setup_samples = samples;
    setup_fsaa = 8;                     /* the tab at 8x beside the format's level: the format wins (P-D3) */
    setup_opts = GL_OPT_EXT_TEST;
    CHECKF(setup((u32)w, (u32)h, color, 24, 8) == 0, "%s", what);
    setup_samples = 0;
    setup_fsaa = 0;
    setup_opts = 0;
    CHECKF(gl_drv_drawable_samples(D) == ms && gl_drv_drawable_app_ms(D) && D->app_ms == 1, "%s: %u samples, app_ms %u",
           what, gl_drv_drawable_samples(D), D->app_ms);
    CHECKF(strstr(F.last_line, "of its pixel format") != NULL, "%s: [%s]", what, F.last_line);
    CHECKF(D->bytes == bytes_at((u32)w, (u32)h, bpp, ms) && D->msc.handle && (ms < 8 || D->tmp.handle), "%s: the buffers", what);
    CHECKF(geti(GL_SAMPLE_BUFFERS) == 1 && geti(GL_SAMPLES) == (GLint)ms && G(GetError)() == GL_NO_ERROR,
           "%s: GL_SAMPLE_BUFFERS %d, GL_SAMPLES %d", what, geti(GL_SAMPLE_BUFFERS), geti(GL_SAMPLES));

    /* the initial state: GL_MULTISAMPLE on, the rest off */
    fake_log_reset(&F);
    draw1();
    CHECKF(M(NV50_3D_MULTISAMPLE_ENABLE) == 1 && M(NV50_3D_MULTISAMPLE_CTRL) == 0 && M(NV50_3D_MSAA_MASK(0)) == 0xffff &&
           M(NV50_3D_POINT_RASTER_RULES) == NV50_3D_POINT_RASTER_RULES_D3D && M(NV50_3D_MULTISAMPLE_MODE) == nv50_ms_mode(ms),
           "%s: initially enable %u ctrl %x mask %x points %u", what, M(NV50_3D_MULTISAMPLE_ENABLE), M(NV50_3D_MULTISAMPLE_CTRL),
           M(NV50_3D_MSAA_MASK(0)), M(NV50_3D_POINT_RASTER_RULES));

    /* the coverage: every k/N and between, inverted, P-D8's masks */
    G(Enable)(GL_SAMPLE_COVERAGE);
    for (k = 0; k <= 2 * ms; k++) {
        double v = (double)k / (2.0 * ms);
        int inv;
        for (inv = 0; inv < 2; inv++) {
            SC(v, inv);
            draw1();
            CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, v, inv) && M(NV50_3D_MSAA_MASK(3)) == want_mask(ms, v, inv),
                   "%s: glSampleCoverage(%g, %d): mask %x, want %x", what, v, inv, M(NV50_3D_MSAA_MASK(0)),
                   want_mask(ms, v, inv));
        }
    }
    SC(0.5, 0);
    for (i = 0; i <= ms; i++)           /* gl_ms_coverage_mask itself */
        CHECKF(gl_ms_coverage_mask(ms, (GLfloat)i / (GLfloat)ms, GL_FALSE) == (1u << i) - 1u &&
               gl_ms_coverage_mask(ms, (GLfloat)i / (GLfloat)ms, GL_TRUE) == ((~((1u << i) - 1u)) & ((1u << ms) - 1u)),
               "%s: gl_ms_coverage_mask(%u/%u)", what, i, ms);
    /* GL_MULTISAMPLE off: no 4.1.3, whole pixels by the centre rule */
    G(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G(Enable)(GL_SAMPLE_ALPHA_TO_ONE);
    draw1();
    CHECKF(M(NV50_3D_MULTISAMPLE_CTRL) == 0x11 && M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0) &&
           M(NV50_3D_MULTISAMPLE_ENABLE) == 1, "%s: alpha to coverage and to one: ctrl %x mask %x", what,
           M(NV50_3D_MULTISAMPLE_CTRL), M(NV50_3D_MSAA_MASK(0)));
    G(Disable)(GL_SAMPLE_ALPHA_TO_ONE);
    draw1();
    CHECKF(M(NV50_3D_MULTISAMPLE_CTRL) == 0x01, "%s: alpha to coverage alone: ctrl %x", what, M(NV50_3D_MULTISAMPLE_CTRL));
    G(Disable)(GL_MULTISAMPLE);
    draw1();
    CHECKF(M(NV50_3D_MULTISAMPLE_ENABLE) == 0 && M(NV50_3D_MULTISAMPLE_CTRL) == 0 && M(NV50_3D_MSAA_MASK(0)) == 0xffff &&
           M(NV50_3D_POINT_RASTER_RULES) == NV50_3D_POINT_RASTER_RULES_OGL,
           "%s: GL_MULTISAMPLE off: enable %u ctrl %x mask %x points %u", what, M(NV50_3D_MULTISAMPLE_ENABLE),
           M(NV50_3D_MULTISAMPLE_CTRL), M(NV50_3D_MSAA_MASK(0)), M(NV50_3D_POINT_RASTER_RULES));
    CHECKF(geti(GL_SAMPLE_BUFFERS) == 1 && geti(GL_SAMPLES) == (GLint)ms, "%s: the queries with GL_MULTISAMPLE off", what);
    /* smoothing: off while multisampling is in effect, GL's with it off */
    G(Enable)(GL_LINE_SMOOTH);
    G(Enable)(GL_POINT_SMOOTH);
    G(Enable)(GL_POLYGON_SMOOTH);
    draw1();
    CHECKF(M(NV50_3D_LINE_SMOOTH_ENABLE) == 1 && M(NV50_3D_POINT_SMOOTH_ENABLE) == 1 && M(NV50_3D_POLYGON_SMOOTH_ENABLE) == 1,
           "%s: smoothing with GL_MULTISAMPLE off", what);
    G(Enable)(GL_MULTISAMPLE);
    draw1();
    CHECKF(M(NV50_3D_LINE_SMOOTH_ENABLE) == 0 && M(NV50_3D_POINT_SMOOTH_ENABLE) == 0 && M(NV50_3D_POLYGON_SMOOTH_ENABLE) == 0 &&
           M(NV50_3D_MULTISAMPLE_ENABLE) == 1 && M(NV50_3D_MULTISAMPLE_CTRL) == 0x01 &&
           M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0), "%s: GL_MULTISAMPLE on again: no smoothing, ctrl %x mask %x", what,
           M(NV50_3D_MULTISAMPLE_CTRL), M(NV50_3D_MSAA_MASK(0)));
    G(Disable)(GL_LINE_SMOOTH);
    G(Disable)(GL_POINT_SMOOTH);
    G(Disable)(GL_POLYGON_SMOOTH);
    G(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);

    /* the clear under every sample, the mask before and after it */
    fake_log_reset(&F);
    G(ClearColor)(0.25f, 0.5f, 0.75f, 1.0f);
    G(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    {
        u32 at = log_find(NV50_3D_CLEAR_BUFFERS, 0), after = log_find(NV50_3D_MSAA_MASK(0), at);
        CHECKF(at < F.nlog && log_last(NV50_3D_MSAA_MASK(0), at, 0xffff) == 0xffff && after < F.nlog &&
               F.log[after].val == want_mask(ms, 0.5, 0), "%s: the clear's mask %x, then %x", what,
               log_last(NV50_3D_MSAA_MASK(0), at, 0xffff), after < F.nlog ? F.log[after].val : 0xdeadu);
    }
    memset(buf, 0xcd, sizeof buf);
    G(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    G(ReadPixels)(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    for (bad = 0, y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const GLubyte *p = buf + (y * w + x) * 4;
            if (p[0] != stored(64, bpp == 16 ? 5 : 8) || p[1] != stored(128, bpp == 16 ? 6 : 8) ||
                p[2] != stored(191, bpp == 16 ? 5 : 8))
                bad++;
        }
    CHECKF(bad == 0, "%s: %d pixels not the clear colour in every sample (coverage 0.5 on)", what, bad);
    /* the stencil quad (a partial write mask) without the coverage and alpha to coverage */
    G(Enable)(GL_SAMPLE_ALPHA_TO_COVERAGE);
    G(StencilMask)(0x0f);
    fake_log_reset(&F);
    G(Clear)(GL_STENCIL_BUFFER_BIT);
    G(Flush)();
    {
        u32 at = log_find(NV50_3D_VERTEX_BEGIN_GL, 0);
        CHECKF(at < F.nlog && log_last(NV50_3D_MSAA_MASK(0), at, 0xdead) == 0xffff &&
               log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead) == 0, "%s: the stencil quad: mask %x ctrl %x", what,
               log_last(NV50_3D_MSAA_MASK(0), at, 0xdead), log_last(NV50_3D_MULTISAMPLE_CTRL, at, 0xdead));
    }
    G(StencilMask)(0xff);
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0) && M(NV50_3D_MULTISAMPLE_CTRL) == 0x01,
           "%s: after the stencil quad: mask %x ctrl %x", what, M(NV50_3D_MSAA_MASK(0)), M(NV50_3D_MULTISAMPLE_CTRL));
    G(Disable)(GL_SAMPLE_ALPHA_TO_COVERAGE);

    /* glPushAttrib(GL_MULTISAMPLE_BIT) / glPopAttrib, GL_ENABLE_BIT */
    G(PushAttrib)(GL_MULTISAMPLE_BIT);
    SC(1.0, 1);
    G(Disable)(GL_SAMPLE_COVERAGE);
    G(Disable)(GL_MULTISAMPLE);
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == 0xffff && M(NV50_3D_MULTISAMPLE_ENABLE) == 0, "%s: changed under the push", what);
    G(PopAttrib)();
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0) && M(NV50_3D_MULTISAMPLE_ENABLE) == 1,
           "%s: GL_MULTISAMPLE_BIT popped: mask %x enable %u", what, M(NV50_3D_MSAA_MASK(0)), M(NV50_3D_MULTISAMPLE_ENABLE));
    G(PushAttrib)(GL_ENABLE_BIT);
    G(Disable)(GL_SAMPLE_COVERAGE);
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == 0xffff, "%s: GL_SAMPLE_COVERAGE off under GL_ENABLE_BIT", what);
    G(PopAttrib)();
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0), "%s: GL_ENABLE_BIT popped: mask %x", what,
           M(NV50_3D_MSAA_MASK(0)));
    /* glSampleCoverage compiled into a list */
    {
        GLuint l = G(GenLists)(1);
        G(NewList)(l, GL_COMPILE);
        SC(0.25, 1);
        G(EndList)();
        draw1();
        CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0), "%s: compiled, not run", what);
        G(CallList)(l);
        draw1();
        CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.25, 1), "%s: the list run: mask %x", what, M(NV50_3D_MSAA_MASK(0)));
        G(DeleteLists)(l, 1);
    }
    SC(0.5, 0);

    /* another drawable bound: a plain format's (as the tab has it) and back */
    {
        struct gl_drawable_desc d2;
        struct gl_drawable *D2;
        d2.width = 16;
        d2.height = 8;
        d2.color = color;
        d2.depth_bits = 24;
        d2.stencil_bits = 8;
        d2.samples = 0;
        F.fsaa = 0;
        CHECK((D2 = gl_drv_drawable_create(&d2)) != NULL);
        CHECK(gl_drv_make_current(C, D2) == 0);
        fake_log_reset(&F);
        draw1();
        CHECKF(M(NV50_3D_MSAA_MASK(0)) == 0xffff && M(NV50_3D_MULTISAMPLE_ENABLE) == 0 &&
               M(NV50_3D_POINT_RASTER_RULES) == NV50_3D_POINT_RASTER_RULES_OGL && geti(GL_SAMPLE_BUFFERS) == 0 &&
               geti(GL_SAMPLES) == 0, "%s: a plain drawable bound: mask %x enable %u", what, M(NV50_3D_MSAA_MASK(0)),
               M(NV50_3D_MULTISAMPLE_ENABLE));
        {   /* its first clear (fb_init) under every sample */
            u32 at = log_find(NV50_3D_CLEAR_BUFFERS, 0);
            CHECKF(at < F.nlog && log_last(NV50_3D_MSAA_MASK(0), at, 0xdead) == 0xffff, "%s: fb_init's clear: mask %x", what,
                   log_last(NV50_3D_MSAA_MASK(0), at, 0xdead));
        }
        CHECK(gl_drv_make_current(C, D) == 0);
        draw1();
        CHECKF(M(NV50_3D_MSAA_MASK(0)) == want_mask(ms, 0.5, 0) && M(NV50_3D_MULTISAMPLE_ENABLE) == 1 &&
               geti(GL_SAMPLES) == (GLint)ms, "%s: back: mask %x enable %u", what, M(NV50_3D_MSAA_MASK(0)),
               M(NV50_3D_MULTISAMPLE_ENABLE));
        CHECK(gl_drv_make_current(C, D2) == 0);
        gl_drv_make_current(NULL, NULL);
        gl_drv_drawable_destroy(D2);
        CHECK(gl_drv_make_current(C, D) == 0);
    }
    G(Disable)(GL_SAMPLE_COVERAGE);
    CHECK(G(GetError)() == GL_NO_ERROR);
    CHECKF(F.bad_blits == 0, "%s: %u blits refused", what, F.bad_blits);
    teardown();
}

/* P-D10: a format's level that does not fit falls back one at a time,
 * logged; GL_SAMPLES what the buffers got, GL_SAMPLE_BUFFERS 0 at one */
static void app_fallback(void)
{
    const u32 w = 37, h = 23;
    u64 need4 = bytes_at(w, h, 32, 4);
    setup_samples = 8;
    setup_vram = need4 + GL_FSAA_RESERVE;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4 && D->app_ms && strstr(F.last_line, "(8x asked, fewer fit)") &&
           geti(GL_SAMPLE_BUFFERS) == 1 && geti(GL_SAMPLES) == 4, "format 8x, room for 4x: %u samples [%s]",
           gl_drv_drawable_samples(D), F.last_line);
    teardown();
    setup_vram = 1;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 1 && !D->app_ms && !gl_drv_drawable_app_ms(D) && strstr(F.last_line, "no level fits") &&
           geti(GL_SAMPLE_BUFFERS) == 0 && geti(GL_SAMPLES) == 0, "format 8x, no room: %u samples [%s]",
           gl_drv_drawable_samples(D), F.last_line);
    fake_log_reset(&F);
    G(Enable)(GL_SAMPLE_COVERAGE);
    SC(0.0, 0);
    draw1();
    CHECKF(M(NV50_3D_MSAA_MASK(0)) == 0xffff && M(NV50_3D_MULTISAMPLE_ENABLE) == 0, "format 8x at one sample: no coverage");
    teardown();
    setup_vram = 0;
    /* the tab's level is not asked for a format's drawable, its resize included */
    setup_fsaa = 2;
    setup_samples = 4;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECK(gl_drv_drawable_samples(D) == 4 && D->app_ms);
    F.fsaa = 8;
    CHECK(gl_drv_drawable_resize(D, 40, 30) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4 && D->app_ms && D->bytes == bytes_at(40, 30, 32, 4), "resize: %u samples",
           gl_drv_drawable_samples(D));
    teardown();
    setup_fsaa = 0;
    setup_samples = 0;
    /* a plain format under the tab: forced, invisible to GL (P4) */
    setup_fsaa = 4;
    CHECK(setup(w, h, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    CHECKF(gl_drv_drawable_samples(D) == 4 && !D->app_ms && !gl_drv_drawable_app_ms(D) && geti(GL_SAMPLE_BUFFERS) == 0 &&
           geti(GL_SAMPLES) == 0, "forced 4x: app_ms %u", D->app_ms);
    G(Disable)(GL_MULTISAMPLE);
    G(Enable)(GL_LINE_SMOOTH);
    draw1();
    CHECKF(M(NV50_3D_MULTISAMPLE_ENABLE) == 1 && M(NV50_3D_LINE_SMOOTH_ENABLE) == 0 &&
           M(NV50_3D_POINT_RASTER_RULES) == NV50_3D_POINT_RASTER_RULES_D3D, "forced 4x: GL_MULTISAMPLE off changes nothing");
    teardown();
    setup_fsaa = 0;
}

int main(void)
{
    static const u32 levels[5] = { 0, 2, 3, 4, 8 };
    u32 i;
    for (i = 0; i < 5; i++) {
        run(GL_DRV_COLOR_BGRA8, levels[i]);
        run(GL_DRV_COLOR_B5G6R5, levels[i]);
    }
    compression();
    fallback();
    ms_ctrl();
    scene_pos();
    for (i = 0; i < 5; i++) {
        if (levels[i] < 2) continue;
        app_run(GL_DRV_COLOR_BGRA8, levels[i]);
        app_run(GL_DRV_COLOR_B5G6R5, levels[i]);
    }
    app_fallback();
    return done("test_gl_fsaa");
}
