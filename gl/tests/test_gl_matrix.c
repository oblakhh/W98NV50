/* SPDX-License-Identifier: MIT */
/* test_gl_matrix.c - the matrix stacks and their entries against GL 1.1's
 * formulas (2.10.2) in double precision, GL 1.3's transpose forms and
 * queries (2.10.2, 6.1.2), and the transform as the card
 * runs it: the fixed-function vertex program gl/ picks, with the constants
 * ffmap.c gives it, executed by the shader interpreter, must put a vertex
 * where projection * modelview * v puts it (clip z in [-w, w], GL's). */
#include "gltest.h"
#include "interp/interp.h"
#include "ir/ir.h"
#include "frontend/keys.h"
#include <math.h>

static void dmul(double *r, const double *a, const double *b)
{
    double t[16];
    int i, j, k;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) {
            double s = 0;
            for (k = 0; k < 4; k++) s += a[k * 4 + i] * b[j * 4 + k];
            t[j * 4 + i] = s;
        }
    memcpy(r, t, sizeof t);
}

static void did(double *m)
{
    int i;
    for (i = 0; i < 16; i++) m[i] = (i % 5) == 0;
}

static int close_to(const GLfloat *got, const double *want, double tol)
{
    int i;
    for (i = 0; i < 16; i++)
        if (fabs(got[i] - want[i]) > tol * (1 + fabs(want[i]))) return 0;
    return 1;
}

static double rnd(unsigned *s)
{
    *s = *s * 1103515245u + 12345u;
    return ((*s >> 8) & 0xffff) / 65535.0 * 2.0 - 1.0;
}

int main(void)
{
    GLfloat m[16];
    double ref[16], t[16];
    GLint d;
    int i, k;
    unsigned seed = 7;
    CHECK(setup(64, 48, GL_DRV_COLOR_BGRA8, 24, 8) == 0);

    /* each entry against its formula, multiplied on the right */
    did(ref);
    G(Translatef)(3.0f, -2.0f, 0.5f);
    did(t); t[12] = 3; t[13] = -2; t[14] = 0.5; dmul(ref, ref, t);
    G(Scalef)(2.0f, 0.5f, -1.0f);
    did(t); t[0] = 2; t[5] = 0.5; t[10] = -1; dmul(ref, ref, t);
    G(Rotatef)(30.0f, 1.0f, 2.0f, 2.0f);
    {   /* about (1, 2, 2) / 3 */
        double x = 1 / 3.0, y = 2 / 3.0, z = 2 / 3.0, c = cos(30 * M_PI / 180), s = sin(30 * M_PI / 180), q = 1 - c;
        did(t);
        t[0] = x * x * q + c; t[4] = x * y * q - z * s; t[8] = x * z * q + y * s;
        t[1] = y * x * q + z * s; t[5] = y * y * q + c; t[9] = y * z * q - x * s;
        t[2] = x * z * q - y * s; t[6] = y * z * q + x * s; t[10] = z * z * q + c;
        dmul(ref, ref, t);
    }
    G(GetFloatv)(GL_MODELVIEW_MATRIX, m);
    CHECK(close_to(m, ref, 1e-6));
    G(LoadIdentity)();
    G(Rotatef)(90.0f, 0.0f, 0.0f, 1.0f);
    G(GetFloatv)(GL_MODELVIEW_MATRIX, m);
    CHECK(fabs(m[0]) < 1e-7 && fabs(m[1] - 1) < 1e-7 && fabs(m[4] + 1) < 1e-7 && fabs(m[5]) < 1e-7);
    G(Rotatef)(10.0f, 0.0f, 0.0f, 0.0f);     /* no axis: no change */
    G(GetFloatv)(GL_MODELVIEW_MATRIX, m);
    CHECK(fabs(m[1] - 1) < 1e-7);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Ortho)(-1.0, 3.0, -2.0, 6.0, 0.5, 10.0);
    G(GetFloatv)(GL_PROJECTION_MATRIX, m);
    did(ref);
    ref[0] = 2 / 4.0; ref[5] = 2 / 8.0; ref[10] = -2 / 9.5; ref[12] = -2 / 4.0; ref[13] = -4 / 8.0; ref[14] = -10.5 / 9.5;
    CHECK(close_to(m, ref, 1e-6));
    G(LoadIdentity)();
    G(Frustum)(-1.0, 2.0, -1.5, 0.5, 1.0, 20.0);
    G(GetFloatv)(GL_PROJECTION_MATRIX, m);
    memset(ref, 0, sizeof ref);
    ref[0] = 2 / 3.0; ref[5] = 2 / 2.0; ref[8] = 1 / 3.0; ref[9] = -1 / 2.0; ref[10] = -21 / 19.0; ref[11] = -1;
    ref[14] = -40 / 19.0;
    CHECK(close_to(m, ref, 1e-6));
    /* the d forms and LoadMatrix/MultMatrix go through the same */
    {
        GLdouble md[16];
        for (i = 0; i < 16; i++) md[i] = i + 1;
        ((gl_pfn_LoadMatrixd)gl_entry_table[GL_E_LoadMatrixd])(md);
        G(GetFloatv)(GL_PROJECTION_MATRIX, m);
        for (i = 0; i < 16; i++) CHECK(m[i] == (GLfloat)(i + 1));
        ((gl_pfn_Translated)gl_entry_table[GL_E_Translated])(1.0, 0.0, 0.0);
        G(GetFloatv)(GL_PROJECTION_MATRIX, m);
        CHECK(m[12] == 13.0f + 1.0f && m[13] == 14.0f + 2.0f);
    }
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    /* GL 1.3's transpose forms (2.10.2): LoadTransposeMatrix(m) is
     * LoadMatrix(m^T), MultTransposeMatrix(m) MultMatrix(m^T), the d forms
     * through the f ones; glGet's GL_TRANSPOSE_*_MATRIX give the top
     * transposed (6.1.2) while 1.3 is in force; compiled into a list as
     * themselves */
    {
        static const GLenum mode[3] = { GL_MODELVIEW, GL_PROJECTION, GL_TEXTURE };
        static const GLenum q[3] = { GL_MODELVIEW_MATRIX, GL_PROJECTION_MATRIX, GL_TEXTURE_MATRIX };
        static const GLenum qt[3] = { GL_TRANSPOSE_MODELVIEW_MATRIX, GL_TRANSPOSE_PROJECTION_MATRIX,
                                      GL_TRANSPOSE_TEXTURE_MATRIX };
        GLfloat r[16], r2[16], mt[16];
        GLdouble rd[16];
        double dr[16], dr2[16];
        int j, core13;
        gl_scr.options |= GL_OPT_EXT_TEST;      /* the built version (GL_CORE_BUILT) */
        core13 = gl_caps_core(13);
        for (k = 0; k < 3; k++) {
            for (i = 0; i < 16; i++) {
                r[i] = (GLfloat)(rnd(&seed) * 4);
                r2[i] = (GLfloat)(rnd(&seed) * 4);
            }
            for (i = 0; i < 4; i++)                 /* the column-major forms of the row-major r, r2 */
                for (j = 0; j < 4; j++) {
                    dr[j * 4 + i] = r[i * 4 + j];
                    dr2[j * 4 + i] = r2[i * 4 + j];
                }
            G(MatrixMode)(mode[k]);
            ((gl_pfn_LoadTransposeMatrixf)gl_ext_table[GL_X_LoadTransposeMatrixf])(r);
            G(GetFloatv)(q[k], m);
            CHECKF(close_to(m, dr, 0), "glLoadTransposeMatrixf, mode %x", mode[k]);
            for (i = 0; i < 16; i++) mt[i] = -1.0f;
            G(GetFloatv)(qt[k], mt);
            if (core13) {
                CHECKF(G(GetError)() == GL_NO_ERROR && !memcmp(mt, r, sizeof r), "GL_TRANSPOSE_* of mode %x", mode[k]);
            } else {
                CHECKF(G(GetError)() == GL_INVALID_ENUM && mt[0] == -1.0f, "GL_TRANSPOSE_* before GL 1.3, mode %x", mode[k]);
            }
            for (i = 0; i < 16; i++) rd[i] = r2[i];
            ((gl_pfn_MultTransposeMatrixd)gl_ext_table[GL_X_MultTransposeMatrixd])(rd);
            dmul(ref, dr, dr2);
            G(GetFloatv)(q[k], m);
            CHECKF(close_to(m, ref, 1e-6), "glMultTransposeMatrixd, mode %x", mode[k]);
            for (i = 0; i < 16; i++) rd[i] = r[i];
            ((gl_pfn_LoadTransposeMatrixd)gl_ext_table[GL_X_LoadTransposeMatrixd])(rd);
            ((gl_pfn_MultTransposeMatrixf)gl_ext_table[GL_X_MultTransposeMatrixf])(r2);
            G(GetFloatv)(q[k], m);
            CHECKF(close_to(m, ref, 1e-6), "glLoadTransposeMatrixd, glMultTransposeMatrixf, mode %x", mode[k]);
            /* in a list: nothing at compile time, the same product when called */
            G(LoadIdentity)();
            G(NewList)(1, GL_COMPILE);
            ((gl_pfn_LoadTransposeMatrixf)gl_ext_table[GL_X_LoadTransposeMatrixf])(r);
            ((gl_pfn_MultTransposeMatrixf)gl_ext_table[GL_X_MultTransposeMatrixf])(r2);
            G(EndList)();
            G(GetFloatv)(q[k], m);
            CHECK(m[0] == 1.0f && m[1] == 0.0f && m[5] == 1.0f);
            G(CallList)(1);
            G(DeleteLists)(1, 1);
            G(GetFloatv)(q[k], m);
            CHECKF(close_to(m, ref, 1e-6), "the transposes in a list, mode %x", mode[k]);
            G(LoadIdentity)();
        }
        G(GetFloatv)(GL_TRANSPOSE_COLOR_MATRIX, mt);   /* the imaging subset's (X1) */
        CHECK(G(GetError)() == GL_INVALID_ENUM);
        ((gl_pfn_LoadTransposeMatrixf)gl_ext_table[GL_X_LoadTransposeMatrixf])(NULL);    /* nothing */
        CHECK(G(GetError)() == GL_NO_ERROR);
        G(Begin)(GL_POINTS);
        ((gl_pfn_MultTransposeMatrixf)gl_ext_table[GL_X_MultTransposeMatrixf])(r);
        G(End)();
        CHECK(G(GetError)() == GL_INVALID_OPERATION);
        gl_scr.options &= ~GL_OPT_EXT_TEST;
        G(MatrixMode)(GL_MODELVIEW);
    }
    /* stacks: 32, 2, 2 deep; overflow and underflow leave the stack as it is */
    for (k = 0; k < 31; k++) G(PushMatrix)();
    CHECK(G(GetError)() == GL_NO_ERROR);
    G(GetIntegerv)(GL_MODELVIEW_STACK_DEPTH, &d);
    CHECK(d == 32);
    G(PushMatrix)();
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    G(Translatef)(5.0f, 0.0f, 0.0f);
    G(PopMatrix)();
    G(GetFloatv)(GL_MODELVIEW_MATRIX, m);
    CHECK(m[12] == 0.0f);
    for (k = 0; k < 30; k++) G(PopMatrix)();
    G(PopMatrix)();
    CHECK(G(GetError)() == GL_STACK_UNDERFLOW);
    G(GetIntegerv)(GL_MODELVIEW_STACK_DEPTH, &d);
    CHECK(d == 1);
    G(MatrixMode)(GL_PROJECTION);
    G(PushMatrix)();
    G(PushMatrix)();
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    G(PopMatrix)();
    G(MatrixMode)(GL_TEXTURE);
    G(PushMatrix)();
    G(PushMatrix)();
    CHECK(G(GetError)() == GL_STACK_OVERFLOW);
    G(PopMatrix)();
    G(MatrixMode)(GL_MODELVIEW);
    G(Ortho)(0.0, 0.0, 0.0, 1.0, 0.0, 1.0);
    CHECK(G(GetError)() == GL_INVALID_VALUE);
    G(Frustum)(-1.0, 1.0, -1.0, 1.0, -1.0, 1.0);
    CHECK(G(GetError)() == GL_INVALID_VALUE);

    /* the vertex program: random modelview and projection, random vertices */
    {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        struct sh_ir_module mod;
        struct sh_diag diag;
        static GLfloat k4[256][4];
        int trial, worst_ok = 1;
        double worst = 0;
        gl_ffmap_state(C, &s);
        ff_build_keys(&s, &vk, &pk, NULL);
        CHECK(vk.xyzrhw == 0 && vk.lighting == 0 && vk.has_diffuse == 1 && vk.tc_out_mask == 0 && vk.fog == 0);
        CHECK(sh_build_ffvs(&vk, &mod, &diag) == SH_OK);
        for (trial = 0; trial < 200; trial++) {
            GLfloat mv[16], pr[16];
            double dmv[16], dpr[16], mvp[16], v[4], want[4];
            struct sh_interp_io io;
            u32 in, out;
            int pos_out = -1, col_out = -1;
            for (i = 0; i < 16; i++) { dmv[i] = rnd(&seed) * 3; dpr[i] = rnd(&seed) * 2; }
            dmv[3] = dmv[7] = dmv[11] = 0; dmv[15] = 1;         /* an affine modelview */
            for (i = 0; i < 16; i++) { mv[i] = (GLfloat)dmv[i]; pr[i] = (GLfloat)dpr[i]; dmv[i] = mv[i]; dpr[i] = pr[i]; }
            G(MatrixMode)(GL_PROJECTION);
            G(LoadMatrixf)(pr);
            G(MatrixMode)(GL_MODELVIEW);
            G(LoadMatrixf)(mv);
            gl_ffmap_vs_constants(C, k4, 256);
            dmul(mvp, dpr, dmv);
            for (i = 0; i < 3; i++) v[i] = rnd(&seed) * 10;
            v[3] = 1;
            for (i = 0; i < 4; i++) want[i] = mvp[i] * v[0] + mvp[4 + i] * v[1] + mvp[8 + i] * v[2] + mvp[12 + i] * v[3];
            sh_interp_io_init(&io);
            io.fconst = (const float (*)[4])k4;
            io.nfconst = 256;
            for (in = 0; in < mod.ninput; in++) {
                if (mod.inputs[in].usage == IR_SEM_POSITION) {
                    io.inputs[in][0] = (float)v[0]; io.inputs[in][1] = (float)v[1]; io.inputs[in][2] = (float)v[2];
                    io.inputs[in][3] = 1;
                } else if (mod.inputs[in].usage == IR_SEM_COLOR) {
                    io.inputs[in][0] = 0.25f; io.inputs[in][1] = 0.5f; io.inputs[in][2] = 0.75f; io.inputs[in][3] = 1;
                }
            }
            CHECK(sh_interp_run(&mod, &io, &diag) == SH_OK);
            for (out = 0; out < mod.noutput; out++) {
                if (mod.outputs[out].usage == IR_SEM_POSITION) pos_out = (int)out;
                if (mod.outputs[out].usage == IR_SEM_COLOR && mod.outputs[out].usage_index == 0) col_out = (int)out;
            }
            CHECK(pos_out >= 0 && col_out >= 0);
            if (pos_out < 0 || col_out < 0) break;
            for (i = 0; i < 4; i++) {
                double e = fabs(io.outputs[pos_out][i] - want[i]) / (1 + fabs(want[i]));
                if (e > worst) worst = e;
            }
            if (io.outputs[col_out][0] != 0.25f || io.outputs[col_out][2] != 0.75f) worst_ok = 0;
        }
        CHECKF(worst < 1e-4, "clip position worst relative error %g", worst);
        CHECK(worst_ok);
        ir_module_fini(&mod);
    }
    teardown();
    return done("test_gl_matrix");
}
