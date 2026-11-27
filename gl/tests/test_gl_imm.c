/* SPDX-License-Identifier: MIT */
/* test_gl_imm.c - immediate mode: for all ten primitive types the draw
 * sent (GL's number to VERTEX_BEGIN_GL, the whole primitives' vertex
 * count), the vertices in the ring in the layout of gl_int.h with the
 * current colour, the glBegin/glEnd errors, glRect, and the ffmap keys of
 * untextured drawing with the pixel program passing the colour through;
 * GL 1.4's secondary colour and fog coordinate (docs/history/plans/gl14-plan.md
 * WP5, D6): the 72-byte wide layout taken where the program reads either
 * (the colour sum without lighting, fog from the fog coordinate), each
 * vertex's own values inside glBegin, the arrays bound at 64 and 68, the
 * compact layout otherwise, the values' forms and the keys. */
#include "gltest.h"
#include "interp/interp.h"
#include "ir/ir.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

#define S3 NV50_SUBCH_3D
#define X(name) ((gl_pfn_##name)gl_ext_table[GL_X_##name])

/* the format and offset of the array bound for attribute a of the wide
 * layout drawn last at its stride (72 the wide one, 104 the wide4 one) */
static int wide_attr_s(u32 a, u32 fmt, u32 off, u64 base, u32 stride)
{
    u32 at = F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(a) / 4], fe = F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(a) / 4];
    u64 start = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(a) / 4] << 32 | F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(a) / 4];
    return (at & 0x7fffffe0u) == fmt && (at & 15u) == a && (fe & NV50_3D_VERTEX_ARRAY_FETCH_ENABLE) &&
           (fe & 0xfff) == stride && start == base + off;
}

static int wide_attr(u32 a, u32 fmt, u32 off, u64 base)
{
    return wide_attr_s(a, fmt, off, base, GL_VTXW_STRIDE(GL_LAYOUT_WIDE));
}

/* vertex k of a wide layout in the ring at base (its fields up to the stride) */
static const struct gl_vtxw *ring_w(u64 base, u32 k, u32 stride)
{
    const u8 *p = (const u8 *)fake_cpu(&F, base);
    return p ? (const struct gl_vtxw *)(p + (u64)k * stride) : NULL;
}

static s32 input_of(u32 sem, u32 idx)
{
    u32 k;
    for (k = 0; gl_scr.vp && k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

/* GL 1.4's two attributes through immediate mode */
static void gl14_attrs(void)
{
    u32 pass;
    CHECK(sizeof(struct gl_vtxw) == GL_VTXW_BYTES && GL_VTXW_BYTES == 104 && offsetof(struct gl_vtxw, scol) == GL_VTXW_SCOL &&
          offsetof(struct gl_vtxw, fog) == GL_VTXW_FOG && offsetof(struct gl_vtxw, nrm) == GL_VTXW_NRM &&
          offsetof(struct gl_vtxw, tc[1]) == GL_VTXW_TC(1) && offsetof(struct gl_vtxw, tc[3]) == GL_VTXW_TC(3) &&
          GL_VTXW_STRIDE(GL_LAYOUT_WIDE) == 72 && GL_VTXW_STRIDE(GL_LAYOUT_WIDE4) == 104);
    /* the current values: initially (0, 0, 0, 1) and 0; as given, not
     * clamped; alpha 1; the integer forms by table 2.6 */
    {
        GLfloat c[4], f = 9;
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        G(GetFloatv)(GL_CURRENT_FOG_COORDINATE, &f);
        CHECK(G(GetError)() == GL_NO_ERROR && c[0] == 0 && c[1] == 0 && c[2] == 0 && c[3] == 1 && f == 0);
        X(SecondaryColor3f)(1.5f, -0.25f, 0.5f);
        X(FogCoordd)(-12.5);
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        G(GetFloatv)(GL_CURRENT_FOG_COORDINATE, &f);
        CHECK(c[0] == 1.5f && c[1] == -0.25f && c[2] == 0.5f && c[3] == 1 && f == -12.5f);
        X(SecondaryColor3b)(127, -128, 0);
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        CHECK(c[0] == 1.0f && c[1] == -1.0f && c[2] == 1.0f / 255.0f);
        X(SecondaryColor3us)(65535, 0, 32768);
        G(GetFloatv)(GL_CURRENT_SECONDARY_COLOR, c);
        CHECK(c[0] == 1.0f && c[1] == 0.0f && fabs(c[2] - 32768.0 / 65535.0) < 1e-7);
    }
    for (pass = 0; pass < 4; pass++) {
        /* 0: the colour sum (COLOR1); 1: fog from the coordinate (FOG0);
         * 2: both; 3: neither: the compact layout, no such input */
        u32 k, first;
        s32 hs, hf;
        if (pass == 0 || pass == 2) G(Enable)(GL_COLOR_SUM);
        if (pass >= 1 && pass <= 2) {
            X(FogCoordf)(0);
            G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
            G(Enable)(GL_FOG);
        }
        CHECK(G(GetError)() == GL_NO_ERROR);
        CHECKF((gl_ffmap_needs(C) & (GL_NEED_SCOLOR | GL_NEED_FOG)) ==
               ((pass == 0 || pass == 2 ? GL_NEED_SCOLOR : 0u) | (pass == 1 || pass == 2 ? GL_NEED_FOG : 0u)),
               "pass %u: needs %x", pass, gl_ffmap_needs(C));
        fake_log_reset(&F);
        G(Begin)(GL_TRIANGLES);
        for (k = 0; k < 3; k++) {
            G(Color4ub)(255, (GLubyte)(k * 50), 0, 255);
            X(SecondaryColor3ub)((GLubyte)(k * 60 + 1), 128, (GLubyte)(255 - k));   /* each vertex its own */
            X(FogCoordf)((GLfloat)k * 2.5f - 3.0f);
            G(Vertex2f)((GLfloat)k, 1.0f);
        }
        G(End)();
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 1);
        hs = input_of(IR_SEM_COLOR, 1);
        hf = input_of(IR_SEM_FOG, 0);
        first = fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, 0);
        if (pass == 3) {
            CHECK(hs < 0 && hf < 0 && first != 0);      /* the compact layout in the ring */
            continue;
        }
        CHECKF((hs >= 0) == (pass != 1) && (hf >= 0) == (pass != 0), "pass %u: inputs %d %d", pass, hs, hf);
        CHECK(first == 0);                  /* the wide layout: the draw's own address */
        {
            u32 a, base_a = 99;
            u64 base = 0;
            for (a = 0; a < 16; a++) {      /* the position's array gives the vertices' address */
                u32 at = F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(a) / 4];
                if ((s32)a == input_of(IR_SEM_POSITION, 0) && !(at & NV50_3D_VERTEX_ARRAY_ATTRIB_CONST)) {
                    base = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(a) / 4] << 32 |
                           F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(a) / 4];
                    base_a = a;
                }
            }
            CHECK(base_a != 99 && wide_attr(base_a, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 |
                                                     NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT, GL_VTXW_POS, base));
            if (hs >= 0)
                CHECK(wide_attr((u32)hs, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM,
                                GL_VTXW_SCOL, base));
            if (hf >= 0)
                CHECK(wide_attr((u32)hf, NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT,
                                GL_VTXW_FOG, base));
            CHECK(ring_w(base, 0, 72) != NULL);
            for (k = 0; ring_w(base, k, 72) && k < 3; k++) {
                const struct gl_vtxw *w = ring_w(base, k, 72);
                CHECKF(w->scol[0] == k * 60 + 1 && w->scol[1] == 128 && w->scol[2] == 255 - k && w->scol[3] == 255 &&
                       w->fog == (GLfloat)k * 2.5f - 3.0f && w->col[1] == k * 50 && w->pos[0] == (GLfloat)k,
                       "pass %u vertex %u", pass, k);
                /* and the fake's fetch delivers them */
                if (hs >= 0) CHECK(F.draw.attr[k][hs][0] == (float)(k * 60 + 1) / 255.0f && F.draw.attr[k][hs][1] == 128.0f / 255.0f);
                if (hf >= 0) CHECK(F.draw.attr[k][hf][0] == (GLfloat)k * 2.5f - 3.0f);
            }
        }
        G(Disable)(GL_COLOR_SUM);
        G(Disable)(GL_FOG);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    }
    /* under lighting the colour sum's secondary colour is the lit one: the
     * vertex's own is not read (the normal makes it wide all the same) */
    G(Enable)(GL_COLOR_SUM);
    G(Enable)(GL_LIGHTING);
    CHECK(!(gl_ffmap_needs(C) & GL_NEED_SCOLOR));
    {
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(!vk.has_specular && !pk.specular_add);    /* GL_SINGLE_COLOR: no secondary colour at all */
        G(Disable)(GL_LIGHTING);
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(vk.has_specular && pk.specular_add && !vk.lighting);
        G(Disable)(GL_COLOR_SUM);
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(!vk.has_specular && !pk.specular_add);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
        G(Enable)(GL_FOG);
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(vk.fog == FFVS_FOG_DEPTH && vk.fog_eye == FFVS_FOGEYE_COORD && pk.fog_abs == 0);
        G(Disable)(GL_FOG);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    }
    X(SecondaryColor3f)(0, 0, 0);
    X(FogCoordf)(0);
    CHECK(G(GetError)() == GL_NO_ERROR);
    /* the wide layout's most vertices a primitive (GL_VTXW_MAX, one ring
     * segment) although vbuf grew larger under the compact layout: the
     * rest is dropped and logged once, what fits is drawn (not the whole
     * primitive lost to GL_OUT_OF_MEMORY) */
    {
        u32 k, lines0;
        G(Begin)(GL_POINTS);
        for (k = 0; k < 40000; k++) G(Vertex2f)((GLfloat)k, 0.0f);
        G(End)();
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && C->vcap > GL_VTXW_MAX && C->vcap <= GL_VTX_MAX);
        C->logged &= ~GL_LOG_BIG;
        lines0 = F.lines;
        G(Enable)(GL_COLOR_SUM);        /* the wide layout */
        fake_log_reset(&F);
        G(Begin)(GL_POINTS);
        for (k = 0; k < GL_VTXW_MAX + 100; k++) G(Vertex2f)((GLfloat)k, 1.0f);
        G(End)();
        G(Flush)();
        CHECKF(G(GetError)() == GL_NO_ERROR && fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 1 &&
               fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == GL_VTXW_MAX && F.draw.n == GL_VTXW_MAX &&
               !F.draw.oob,
               "a wide primitive of %u vertices: %u drawn (most %u)", GL_VTXW_MAX + 100,
               fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0), GL_VTXW_MAX);
        CHECKF(F.lines == lines0 + 1 && strstr(F.last_line, "the rest is dropped"), "logged once: %s", F.last_line);
        /* again: no second line, the same draw */
        fake_log_reset(&F);
        G(Begin)(GL_POINTS);
        for (k = 0; k < GL_VTXW_MAX + 5; k++) G(Vertex2f)((GLfloat)k, 2.0f);
        G(End)();
        G(Flush)();
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines0 + 1 &&
              fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == GL_VTXW_MAX);
        G(Disable)(GL_COLOR_SUM);
    }
}

static u32 whole(GLenum p, u32 n)
{
    static const u32 lines_min[10] = { 1, 2, 2, 2, 3, 3, 3, 4, 4, 3 };
    if (n < lines_min[p]) return 0;
    switch (p) {
    case GL_LINES: return n - n % 2;
    case GL_TRIANGLES: return n - n % 3;
    case GL_QUADS: return n - n % 4;
    case GL_QUAD_STRIP: return n - n % 2;
    }
    return n;
}

int main(void)
{
    u32 p, n;
    setup_opts = GL_OPT_EXT_TEST;       /* GL 1.4's rows pending: their entries and enums */
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    /* every type with 1..9 vertices */
    for (p = GL_POINTS; p <= GL_POLYGON; p++)
        for (n = 1; n <= 9; n++) {
            u32 k, w = whole(p, n), first;
            fake_log_reset(&F);
            G(Begin)(p);
            for (k = 0; k < n; k++) {
                G(Color4ub)((GLubyte)(k * 20), (GLubyte)(255 - k), (GLubyte)p, (GLubyte)(n * 10));
                G(TexCoord2f)((GLfloat)k * 0.5f, -(GLfloat)k);
                G(Vertex3f)((GLfloat)k, (GLfloat)(k * 2), (GLfloat)p);
            }
            G(End)();
            CHECK(G(GetError)() == GL_NO_ERROR);
            if (!w) {
                CHECKF(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 0, "prim %u n %u", p, n);
                continue;
            }
            CHECKF(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 0, "not before the kick");
            G(Flush)();
            CHECKF(fake_count(&F, S3, NV50_3D_VERTEX_BEGIN_GL) == 1 && fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, 0) == p,
                   "prim %u n %u", p, n);
            CHECKF(fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == w, "prim %u n %u: count %u", p, n,
                   fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0));
            CHECK(fake_count(&F, S3, NV50_3D_VERTEX_ARRAY_FLUSH) == 1 && fake_count(&F, S3, NV50_3D_VERTEX_END_GL) == 1);
            first = fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, 0);
            for (k = 0; k < w; k++) {
                const struct gl_vtx *v = (const struct gl_vtx *)((u8 *)gl_scr.ring.cpu + (u64)(first + k) * GL_VTX_BYTES);
                CHECK(v->pos[0] == (GLfloat)k && v->pos[1] == (GLfloat)(k * 2) && v->pos[2] == (GLfloat)p && v->pos[3] == 1.0f);
                CHECK(v->col[0] == (GLubyte)(k * 20) && v->col[1] == (GLubyte)(255 - k) && v->col[2] == p &&
                      v->col[3] == (GLubyte)(n * 10));
                CHECK(v->tc0[0] == (GLfloat)k * 0.5f && v->tc0[1] == -(GLfloat)k);
            }
        }
    /* the layout's arrays: position 4 floats at 0, colour 4 bytes at 16, stride 36 */
    {
        u32 a, fetch_pos = 0, fetch_col = 0;
        for (a = 0; a < 16; a++) {
            u32 at = F.last[S3][NV50_3D_VERTEX_ARRAY_ATTRIB(a) / 4];
            u64 start = (u64)F.last[S3][NV50_3D_VERTEX_ARRAY_START_HIGH(a) / 4] << 32 |
                        F.last[S3][NV50_3D_VERTEX_ARRAY_START_LOW(a) / 4];
            u32 fe = F.last[S3][NV50_3D_VERTEX_ARRAY_FETCH(a) / 4];
            if ((at & 0x7fffffffu) == (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_32_32_32_32 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_FLOAT | a) &&
                (fe & NV50_3D_VERTEX_ARRAY_FETCH_ENABLE)) {
                fetch_pos = (fe & 0xfff) == 36 && start == gl_scr.ring.gpu;
            }
            if (at == (NV50_3D_VERTEX_ARRAY_ATTRIB_FORMAT_8_8_8_8 | NV50_3D_VERTEX_ARRAY_ATTRIB_TYPE_UNORM | a) &&
                (fe & NV50_3D_VERTEX_ARRAY_FETCH_ENABLE)) {
                fetch_col = (fe & 0xfff) == 36 && start == gl_scr.ring.gpu + 16;
            }
        }
        CHECK(fetch_pos && fetch_col);
    }
    /* colours: floats clamped and rounded, the integer forms normalised */
    G(Begin)(GL_POINTS);
    G(Color4f)(2.0f, -1.0f, 0.5f, 1.0f / 255.0f);
    G(Vertex2f)(0.0f, 0.0f);
    ((gl_pfn_Color3b)gl_entry_table[GL_E_Color3b])(127, -128, 63);   /* (2c + 1) / 255 */
    G(Vertex2f)(0.0f, 0.0f);
    ((gl_pfn_Color3us)gl_entry_table[GL_E_Color3us])(65535, 0, 32768);
    G(Vertex2f)(0.0f, 0.0f);
    G(End)();
    fake_log_reset(&F);
    G(Flush)();
    {
        u32 first = fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, 0);
        const struct gl_vtx *v = (const struct gl_vtx *)((u8 *)gl_scr.ring.cpu + (u64)first * GL_VTX_BYTES);
        CHECK(v[0].col[0] == 255 && v[0].col[1] == 0 && v[0].col[2] == 128 && v[0].col[3] == 1);
        CHECK(v[1].col[0] == 255 && v[1].col[1] == 0 && v[1].col[2] == 127 && v[1].col[3] == 255);
        CHECK(v[2].col[0] == 255 && v[2].col[1] == 0 && v[2].col[2] == 128);
    }
    /* glVertex4 with w: sent as given (the vertex program takes w), w = 0 too */
    G(Begin)(GL_POINTS);
    ((gl_pfn_Vertex4f)gl_entry_table[GL_E_Vertex4f])(2.0f, 4.0f, 6.0f, 2.0f);
    ((gl_pfn_Vertex4f)gl_entry_table[GL_E_Vertex4f])(2.0f, 4.0f, 6.0f, 0.0f);
    G(End)();
    fake_log_reset(&F);
    G(Flush)();
    CHECK(fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == 2);
    {
        const struct gl_vtx *v = (const struct gl_vtx *)((u8 *)gl_scr.ring.cpu +
                                                          (u64)fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, 0) * GL_VTX_BYTES);
        CHECK(v[0].pos[0] == 2.0f && v[0].pos[1] == 4.0f && v[0].pos[2] == 6.0f && v[0].pos[3] == 2.0f);
        CHECK(v[1].pos[0] == 2.0f && v[1].pos[1] == 4.0f && v[1].pos[2] == 6.0f && v[1].pos[3] == 0.0f);
    }
    /* glRect: a polygon of four */
    fake_log_reset(&F);
    G(Rectf)(1.0f, 2.0f, 3.0f, 4.0f);
    G(Flush)();
    CHECK(fake_nth(&F, S3, NV50_3D_VERTEX_BEGIN_GL, 0) == GL_POLYGON && fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_COUNT, 0) == 4);
    {
        const struct gl_vtx *v = (const struct gl_vtx *)((u8 *)gl_scr.ring.cpu +
                                                          (u64)fake_nth(&F, S3, NV50_3D_VERTEX_BUFFER_FIRST, 0) * GL_VTX_BYTES);
        CHECK(v[0].pos[0] == 1 && v[0].pos[1] == 2 && v[1].pos[0] == 3 && v[1].pos[1] == 2 && v[2].pos[0] == 3 &&
              v[2].pos[1] == 4 && v[3].pos[0] == 1 && v[3].pos[1] == 4);
    }
    gl14_attrs();
    /* errors */
    G(Begin)(GL_POLYGON + 1);
    CHECK(G(GetError)() == GL_INVALID_ENUM);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    G(Begin)(GL_LINES);
    G(Rectf)(0, 0, 1, 1);
    G(End)();
    CHECK(G(GetError)() == GL_INVALID_OPERATION);
    /* many vertices: the ring goes round its segments */
    {
        u32 k, r, lines0 = F.lines;
        for (r = 0; r < 40; r++) {
            G(Begin)(GL_TRIANGLES);
            for (k = 0; k < 30000; k++) G(Vertex2f)((GLfloat)k, (GLfloat)r);
            G(End)();
        }
        CHECK(G(GetError)() == GL_NO_ERROR && F.lines == lines0);
        CHECK(F.kicks > 3);              /* each new segment after the first lap waits for its fence */
    }

    /* ffmap: untextured, unlit, no fog; the dither key only at 16 bpp */
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        struct sh_ir_module mod;
        struct sh_diag d;
        struct sh_interp_io io;
        u32 i;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.nstages == 0 && pk.fog == 0 && pk.specular_add == 0 && pk.dither == 0);
        CHECK(vk.has_diffuse && !vk.has_specular && !vk.lighting && !vk.point_size && !vk.clip_planes);
        CHECK(sh_build_ffps(&pk, &mod, &d) == SH_OK);
        sh_interp_io_init(&io);
        for (i = 0; i < mod.ninput; i++)
            if (mod.inputs[i].usage == IR_SEM_COLOR && mod.inputs[i].usage_index == 0) {
                io.inputs[i][0] = 0.125f; io.inputs[i][1] = 0.25f; io.inputs[i][2] = 0.5f; io.inputs[i][3] = 0.75f;
            }
        CHECK(sh_interp_run(&mod, &io, &d) == SH_OK);
        for (i = 0; i < mod.noutput; i++)
            if (mod.outputs[i].usage == IR_SEM_COLOR)
                CHECK(io.outputs[i][0] == 0.125f && io.outputs[i][1] == 0.25f && io.outputs[i][2] == 0.5f &&
                      io.outputs[i][3] == 0.75f);
        ir_module_fini(&mod);
    }
    teardown();
    CHECK(setup(32, 32, GL_DRV_COLOR_B5G6R5, 16, 0) == 0);
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.dither == FFPS_DITHER_565);   /* GL_DITHER is on by default (4.1.7) */
        G(Disable)(GL_DITHER);
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(pk.dither == 0);
    }
    teardown();
    return done("test_gl_imm");
}
