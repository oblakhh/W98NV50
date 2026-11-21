/* SPDX-License-Identifier: MIT */
/* test_gl_imm.c - immediate mode: for all ten primitive types the draw
 * sent (GL's number to VERTEX_BEGIN_GL, the whole primitives' vertex
 * count), the vertices in the ring in the layout of gl_int.h with the
 * current colour, the glBegin/glEnd errors, glRect, and the ffmap keys of
 * untextured drawing with the pixel program passing the colour through. */
#include "gltest.h"
#include "interp/interp.h"
#include "ir/ir.h"

#define S3 NV50_SUBCH_3D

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
