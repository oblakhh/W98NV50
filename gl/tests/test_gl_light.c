/* SPDX-License-Identifier: MIT */
/* test_gl_light.c - lighting (GL 1.1 section 2.13; phase 8 steps G12 and
 * G21) on the host:
 *   - the state of glLight, glLightModel, glMaterial, glColorMaterial:
 *     tables 6.9 to 6.11's initial values, the position and the spot
 *     direction through the modelview at the call, the four forms of each
 *     call, the queries in floats and integers, the errors, the colour
 *     material's tracking;
 *   - the keys a lit draw gets (ffmap.c: the lights by type, the specular
 *     term only where it can be non-zero, the material sources, OpenGL's
 *     rules through keys.h ff_gl_vertex, no specular add in the pixel key);
 *   - the lit colour per vertex: the vertex program in the interpreter
 *     with the constants gl/ uploads, against GL 1.1 2.13.1 written here
 *     from the specification in doubles (not from ffmap.c), over every
 *     light type, local and infinite viewer, spot cutoffs and exponents,
 *     attenuation, shininess, GL_NORMALIZE under a scaling modelview, the
 *     colour material's five modes and faces, eight lights at once;
 *   - what a draw sends: the immediate mode's wide layout with each
 *     vertex's normal (and the compact one without lighting), normal
 *     arrays of every type through the fake's vertex fetch, the current
 *     normal as a constant where the array is off. */
#include "gltest.h"
#include "interp/interp.h"
#include "frontend/ffconst.h"
#include "ir/ir.h"
#include <math.h>

static GLenum err(void)
{
    GLenum e = G(GetError)();
    while (G(GetError)() != GL_NO_ERROR) { }
    return e;
}

static int near4(const GLfloat *a, double x, double y, double z, double w)
{
    return fabs(a[0] - x) < 1e-6 && fabs(a[1] - y) < 1e-6 && fabs(a[2] - z) < 1e-6 && fabs(a[3] - w) < 1e-6;
}

/* the hardware attribute of a vertex program input, -1: not read */
static s32 hw_of(u32 sem, u32 idx)
{
    u32 k;
    if (!gl_scr.vp) return -1;
    for (k = 0; k < gl_scr.vp->info.ninput; k++)
        if (gl_scr.vp->info.in[k].sem == sem && gl_scr.vp->info.in[k].sem_index == idx) return (s32)gl_scr.vp->info.in[k].hw;
    return -1;
}

/* ------------------------------------------------------------ the state */

static void light_state(void)
{
    GLfloat f[4];
    GLint iv[4];
    u32 i;
    static const GLfloat col[4] = { 0.5f, -0.25f, 1.5f, 0.75f };
    /* tables 6.9-6.11 */
    for (i = 0; i < 8; i++) {
        G(GetLightfv)(GL_LIGHT0 + i, GL_AMBIENT, f); CHECK(near4(f, 0, 0, 0, 1));
        G(GetLightfv)(GL_LIGHT0 + i, GL_DIFFUSE, f); CHECK(i ? near4(f, 0, 0, 0, 1) : near4(f, 1, 1, 1, 1));
        G(GetLightfv)(GL_LIGHT0 + i, GL_SPECULAR, f); CHECK(i ? near4(f, 0, 0, 0, 1) : near4(f, 1, 1, 1, 1));
        G(GetLightfv)(GL_LIGHT0 + i, GL_POSITION, f); CHECK(near4(f, 0, 0, 1, 0));
        f[3] = 9;
        G(GetLightfv)(GL_LIGHT0 + i, GL_SPOT_DIRECTION, f); CHECK(near4(f, 0, 0, -1, 9));
        G(GetLightfv)(GL_LIGHT0 + i, GL_SPOT_EXPONENT, f); CHECK(f[0] == 0.0f);
        G(GetLightfv)(GL_LIGHT0 + i, GL_SPOT_CUTOFF, f); CHECK(f[0] == 180.0f);
        G(GetLightfv)(GL_LIGHT0 + i, GL_CONSTANT_ATTENUATION, f); CHECK(f[0] == 1.0f);
        G(GetLightfv)(GL_LIGHT0 + i, GL_LINEAR_ATTENUATION, f); CHECK(f[0] == 0.0f);
        G(GetLightfv)(GL_LIGHT0 + i, GL_QUADRATIC_ATTENUATION, f); CHECK(f[0] == 0.0f);
        CHECK(!G(IsEnabled)(GL_LIGHT0 + i));
    }
    for (i = 0; i < 2; i++) {
        GLenum face = i ? GL_BACK : GL_FRONT;
        G(GetMaterialfv)(face, GL_AMBIENT, f); CHECK(near4(f, 0.2, 0.2, 0.2, 1));
        G(GetMaterialfv)(face, GL_DIFFUSE, f); CHECK(near4(f, 0.8, 0.8, 0.8, 1));
        G(GetMaterialfv)(face, GL_SPECULAR, f); CHECK(near4(f, 0, 0, 0, 1));
        G(GetMaterialfv)(face, GL_EMISSION, f); CHECK(near4(f, 0, 0, 0, 1));
        G(GetMaterialfv)(face, GL_SHININESS, f); CHECK(f[0] == 0.0f);
        G(GetMaterialfv)(face, GL_COLOR_INDEXES, f); CHECK(f[0] == 0.0f && f[1] == 1.0f && f[2] == 1.0f);
    }
    G(GetFloatv)(GL_LIGHT_MODEL_AMBIENT, f); CHECK(near4(f, 0.2, 0.2, 0.2, 1));
    G(GetIntegerv)(GL_LIGHT_MODEL_LOCAL_VIEWER, iv); CHECK(iv[0] == 0);
    G(GetIntegerv)(GL_LIGHT_MODEL_TWO_SIDE, iv); CHECK(iv[0] == 0);
    G(GetIntegerv)(GL_COLOR_MATERIAL_FACE, iv); CHECK(iv[0] == GL_FRONT_AND_BACK);
    G(GetIntegerv)(GL_COLOR_MATERIAL_PARAMETER, iv); CHECK(iv[0] == GL_AMBIENT_AND_DIFFUSE);
    CHECK(!G(IsEnabled)(GL_LIGHTING) && !G(IsEnabled)(GL_NORMALIZE) && !G(IsEnabled)(GL_COLOR_MATERIAL));
    CHECK(err() == GL_NO_ERROR);

    /* the position through the modelview at the call (2.13.2), the spot
     * direction through its upper-left 3x3; later matrices change neither */
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Translatef)(1.0f, 2.0f, 3.0f);
    G(Scalef)(2.0f, 2.0f, 2.0f);
    f[0] = 1; f[1] = 0; f[2] = -1; f[3] = 1;
    G(Lightfv)((GL_LIGHT0 + 3), GL_POSITION, f);
    f[3] = 0;
    G(Lightfv)((GL_LIGHT0 + 4), GL_POSITION, f);
    G(Lightfv)((GL_LIGHT0 + 3), GL_SPOT_DIRECTION, f);
    G(LoadIdentity)();
    G(GetLightfv)((GL_LIGHT0 + 3), GL_POSITION, f); CHECK(near4(f, 3, 2, 1, 1));
    G(GetLightfv)((GL_LIGHT0 + 4), GL_POSITION, f); CHECK(near4(f, 2, 0, -2, 0));
    f[3] = 7;
    G(GetLightfv)((GL_LIGHT0 + 3), GL_SPOT_DIRECTION, f); CHECK(near4(f, 2, 0, -2, 7));
    G(Rotatef)(90.0f, 0.0f, 0.0f, 1.0f);
    f[0] = 1; f[1] = 0; f[2] = 0; f[3] = 0;
    G(Lightfv)((GL_LIGHT0 + 5), GL_POSITION, f);
    G(GetLightfv)((GL_LIGHT0 + 5), GL_POSITION, f); CHECK(fabs(f[0]) < 1e-6 && fabs(f[1] - 1) < 1e-6 && f[3] == 0.0f);
    G(LoadIdentity)();
    /* the forms: colours from integers onto [-1, 1] (table 2.6), the rest as they are */
    G(Lightfv)((GL_LIGHT0 + 1), GL_DIFFUSE, col);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_DIFFUSE, f); CHECK(near4(f, 0.5, -0.25, 1.5, 0.75));   /* not clamped */
    iv[0] = 2147483647; iv[1] = 0; iv[2] = -2147483647 - 1; iv[3] = 1073741823;
    G(Lightiv)((GL_LIGHT0 + 1), GL_SPECULAR, iv);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPECULAR, f);
    CHECK(fabs(f[0] - 1) < 1e-6 && fabs(f[1]) < 1e-6 && fabs(f[2] + 1) < 1e-6 && fabs(f[3] - 0.5) < 1e-6);
    G(GetLightiv)((GL_LIGHT0 + 1), GL_SPECULAR, iv); CHECK(iv[0] == 2147483647 && iv[2] <= -2147483647);
    iv[0] = 3; iv[1] = -4; iv[2] = 5; iv[3] = 1;
    G(Lightiv)((GL_LIGHT0 + 1), GL_POSITION, iv);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_POSITION, f); CHECK(near4(f, 3, -4, 5, 1));
    G(GetLightiv)((GL_LIGHT0 + 1), GL_POSITION, iv); CHECK(iv[0] == 3 && iv[1] == -4 && iv[2] == 5 && iv[3] == 1);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, 12.5f);
    G(Lighti)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, 45);
    f[0] = 0.25f;
    G(Lightfv)((GL_LIGHT0 + 1), GL_LINEAR_ATTENUATION, f);
    iv[0] = 2;
    G(Lightiv)((GL_LIGHT0 + 1), GL_QUADRATIC_ATTENUATION, iv);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, f); CHECK(f[0] == 12.5f);
    G(GetLightiv)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, iv); CHECK(iv[0] == 13);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, f); CHECK(f[0] == 45.0f);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_LINEAR_ATTENUATION, f); CHECK(f[0] == 0.25f);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_QUADRATIC_ATTENUATION, f); CHECK(f[0] == 2.0f);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, 180.0f);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, f); CHECK(f[0] == 180.0f);
    CHECK(err() == GL_NO_ERROR);
    /* errors leave the state alone */
    G(Lightf)(GL_LIGHT0 + 8, GL_SPOT_EXPONENT, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(Lightf)((GL_LIGHT0 + 1), 0x1234, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(Lightf)((GL_LIGHT0 + 1), GL_DIFFUSE, 1.0f); CHECK(err() == GL_INVALID_ENUM);   /* a vector: the v forms */
    G(Lighti)((GL_LIGHT0 + 1), GL_POSITION, 1); CHECK(err() == GL_INVALID_ENUM);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, 129.0f); CHECK(err() == GL_INVALID_VALUE);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, -1.0f); CHECK(err() == GL_INVALID_VALUE);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, 91.0f); CHECK(err() == GL_INVALID_VALUE);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, -1.0f); CHECK(err() == GL_INVALID_VALUE);
    G(Lightf)((GL_LIGHT0 + 1), GL_CONSTANT_ATTENUATION, -0.5f); CHECK(err() == GL_INVALID_VALUE);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, f); CHECK(f[0] == 12.5f);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_CUTOFF, f); CHECK(f[0] == 180.0f);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_CONSTANT_ATTENUATION, f); CHECK(f[0] == 1.0f);
    G(GetLightfv)(GL_LIGHT0 + 9, GL_AMBIENT, f); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(Lightf)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, 3.0f);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(GetLightfv)((GL_LIGHT0 + 1), GL_SPOT_EXPONENT, f); CHECK(f[0] == 12.5f);

    /* the light model */
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, col);
    G(GetFloatv)(GL_LIGHT_MODEL_AMBIENT, f); CHECK(near4(f, 0.5, -0.25, 1.5, 0.75));
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, 1);
    G(GetIntegerv)(GL_LIGHT_MODEL_LOCAL_VIEWER, iv); CHECK(iv[0] == 1);
    {
        u32 lines = F.lines;
        G(LightModelf)(GL_LIGHT_MODEL_TWO_SIDE, 1.0f);
        G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 2);
        CHECK(F.lines == lines);        /* drawn: nothing to log */
    }
    G(GetIntegerv)(GL_LIGHT_MODEL_TWO_SIDE, iv); CHECK(iv[0] == 1);
    G(LightModelf)(GL_LIGHT_MODEL_AMBIENT, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    /* GL_LIGHT_MODEL_COLOR_CONTROL, GL 1.2's and GL_EXT_separate_specular_color's: refused without both */
    G(LightModeli)(0x81F8, 0x81F9); CHECK(err() == (gl_has_sepspec() ? GL_NO_ERROR : GL_INVALID_ENUM));
    iv[0] = 0; iv[1] = 1073741823; iv[2] = 2147483647; iv[3] = 2147483647;
    G(LightModeliv)(GL_LIGHT_MODEL_AMBIENT, iv);
    G(GetFloatv)(GL_LIGHT_MODEL_AMBIENT, f); CHECK(fabs(f[0]) < 1e-6 && fabs(f[1] - 0.5) < 1e-6 && f[2] == 1.0f);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, 0);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    f[0] = 0.2f; f[1] = 0.2f; f[2] = 0.2f; f[3] = 1.0f;
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f);
    CHECK(err() == GL_NO_ERROR);

    /* materials: faces, AMBIENT_AND_DIFFUSE, the shininess's range, inside glBegin/glEnd */
    G(Materialfv)(GL_FRONT, GL_AMBIENT_AND_DIFFUSE, col);
    G(GetMaterialfv)(GL_FRONT, GL_AMBIENT, f); CHECK(near4(f, 0.5, -0.25, 1.5, 0.75));
    G(GetMaterialfv)(GL_FRONT, GL_DIFFUSE, f); CHECK(near4(f, 0.5, -0.25, 1.5, 0.75));
    G(GetMaterialfv)(GL_BACK, GL_DIFFUSE, f); CHECK(near4(f, 0.8, 0.8, 0.8, 1));
    G(Materialf)(GL_BACK, GL_SHININESS, 64.0f);
    G(GetMaterialfv)(GL_BACK, GL_SHININESS, f); CHECK(f[0] == 64.0f);
    G(GetMaterialfv)(GL_FRONT, GL_SHININESS, f); CHECK(f[0] == 0.0f);
    G(Materiali)(GL_FRONT_AND_BACK, GL_SHININESS, 20);
    G(GetMaterialiv)(GL_BACK, GL_SHININESS, iv); CHECK(iv[0] == 20);
    iv[0] = 2147483647; iv[1] = 0; iv[2] = 0; iv[3] = 2147483647;
    G(Materialiv)(GL_FRONT_AND_BACK, GL_EMISSION, iv);
    G(GetMaterialfv)(GL_BACK, GL_EMISSION, f); CHECK(near4(f, 1, 0.5 / 2147483647.5, 0.5 / 2147483647.5, 1));
    G(GetMaterialiv)(GL_FRONT, GL_EMISSION, iv); CHECK(iv[0] == 2147483647 && iv[3] == 2147483647);
    G(Materialf)(GL_FRONT, GL_SHININESS, 128.5f); CHECK(err() == GL_INVALID_VALUE);
    G(Materialf)(GL_FRONT, GL_DIFFUSE, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(Materialfv)(0x1234, GL_DIFFUSE, col); CHECK(err() == GL_INVALID_ENUM);
    G(GetMaterialfv)(GL_FRONT_AND_BACK, GL_DIFFUSE, f); CHECK(err() == GL_INVALID_ENUM);
    G(GetMaterialfv)(GL_FRONT, GL_AMBIENT_AND_DIFFUSE, f); CHECK(err() == GL_INVALID_ENUM);
    {
        u32 lines = F.lines;
        G(Begin)(GL_TRIANGLES);
        G(Materialf)(GL_FRONT, GL_SHININESS, 33.0f);        /* allowed between glBegin and glEnd (2.6.3) */
        G(End)();
        CHECK(err() == GL_NO_ERROR && F.lines == lines + 1);
    }
    G(GetMaterialfv)(GL_FRONT, GL_SHININESS, f); CHECK(f[0] == 33.0f);

    /* GL_COLOR_MATERIAL (2.13.3): the tracked components follow the current
     * colour while it is on, glMaterial does not change them, they keep the
     * last colour when it goes off */
    G(Color4f)(0.25f, 0.5f, 0.75f, 1.0f);
    G(ColorMaterial)(GL_FRONT, GL_DIFFUSE);
    G(GetIntegerv)(GL_COLOR_MATERIAL_FACE, iv); CHECK(iv[0] == GL_FRONT);
    G(GetIntegerv)(GL_COLOR_MATERIAL_PARAMETER, iv); CHECK(iv[0] == GL_DIFFUSE);
    G(Enable)(GL_COLOR_MATERIAL);
    G(GetMaterialfv)(GL_FRONT, GL_DIFFUSE, f); CHECK(near4(f, 0.25, 0.5, 0.75, 1));
    G(GetMaterialfv)(GL_FRONT, GL_AMBIENT, f); CHECK(near4(f, 0.5, -0.25, 1.5, 0.75));   /* not tracked */
    G(GetMaterialfv)(GL_BACK, GL_DIFFUSE, f); CHECK(near4(f, 0.8, 0.8, 0.8, 1));          /* not tracked */
    G(Color4f)(0.0f, 1.0f, 0.0f, 0.5f);
    G(Materialfv)(GL_FRONT, GL_DIFFUSE, col);                                             /* ignored */
    G(GetMaterialfv)(GL_FRONT, GL_DIFFUSE, f); CHECK(near4(f, 0, 1, 0, 0.5));
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_SPECULAR);     /* the diffuse keeps (0, 1, 0, 0.5) */
    G(Color4f)(1.0f, 0.0f, 0.0f, 1.0f);
    G(GetMaterialfv)(GL_BACK, GL_SPECULAR, f); CHECK(near4(f, 1, 0, 0, 1));
    G(GetMaterialfv)(GL_FRONT, GL_DIFFUSE, f); CHECK(near4(f, 0, 1, 0, 0.5));
    G(Color4f)(0.0f, 0.0f, 1.0f, 1.0f);
    G(Disable)(GL_COLOR_MATERIAL);
    G(Color4f)(1.0f, 1.0f, 1.0f, 1.0f);
    G(GetMaterialfv)(GL_FRONT, GL_SPECULAR, f); CHECK(near4(f, 0, 0, 1, 1));
    G(ColorMaterial)(GL_FRONT, 0x1234); CHECK(err() == GL_INVALID_ENUM);
    G(ColorMaterial)(0x1234, GL_AMBIENT); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(ColorMaterial)(GL_FRONT, GL_AMBIENT);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    /* back to table 6.9 */
    for (i = 0; i < 2; i++) {
        GLenum face = i ? GL_BACK : GL_FRONT;
        f[0] = f[1] = f[2] = 0.2f; f[3] = 1.0f;
        G(Materialfv)(face, GL_AMBIENT, f);
        f[0] = f[1] = f[2] = 0.8f;
        G(Materialfv)(face, GL_DIFFUSE, f);
        f[0] = f[1] = f[2] = 0.0f;
        G(Materialfv)(face, GL_SPECULAR, f);
        G(Materialfv)(face, GL_EMISSION, f);
        G(Materialf)(face, GL_SHININESS, 0.0f);
    }
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the reference (GL 1.1 2.13.1) */

struct rl {                             /* a light as given, in eye coordinates */
    int on;
    double amb[4], dif[4], spc[4], pos[4], dir[3], exponent, cutoff, att[3];
};
struct rs {
    struct rl l[8];
    double mamb[4], mdif[4], mspc[4], memi[4], shin, lm_amb[4];
    int local, normalize, cm, cm_mode;  /* cm: the colour material on (cm_face; 0: front) */
    double mv[16];                      /* the modelview (column-major) */
    /* GL_LIGHT_MODEL_TWO_SIDE: the back material; the colour material's face; the vertices' w */
    int two, cm_face;
    double bamb[4], bdif[4], bspc[4], bemi[4], bshin, pw;
    int sep;                            /* GL 1.2's GL_SEPARATE_SPECULAR_COLOR (2.13.1) */
};
static int rs_sep;                      /* what rs_init gives sep */

static double dot3(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void unit3(double *v)
{
    double l = sqrt(dot3(v, v));
    if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; }
}

/* the lit colours of a vertex (object position p with its w, normal n,
 * colour col): the front face's, or the back face's (2.13.1: the back
 * material, the normal reversed; 2.13.3: the colour material by its face).
 * out is c_pri, sec c_sec (1.2 2.13.1: under GL_SINGLE_COLOR (0, 0, 0, 0)
 * and the specular term in c_pri; under GL_SEPARATE_SPECULAR_COLOR the
 * specular term, alpha 0), both clamped (2.13.6) */
static void ref_light(const struct rs *s, const double *p, const double *n, const double *col, int back, double *out,
                      double *sec)
{
    double V[4], N[3], a[3][3], inv[3][3], det, acm[4], dcm[4], scm[4], ecm[4], c[3], cs[3] = { 0, 0, 0 };
    double shin = back ? s->bshin : s->shin;
    int cmf = s->cm_face ? s->cm_face : GL_FRONT, cm = s->cm && cmf != (back ? GL_FRONT : GL_BACK);
    u32 r, k, i;
    for (r = 0; r < 4; r++) V[r] = s->mv[r] * p[0] + s->mv[4 + r] * p[1] + s->mv[8 + r] * p[2] + s->mv[12 + r] * p[3];
    if (V[3] != 0)                      /* 2.13.1: the point in eye coordinates */
        for (r = 0; r < 3; r++) V[r] /= V[3];
    for (r = 0; r < 3; r++)
        for (k = 0; k < 3; k++) a[r][k] = s->mv[k * 4 + r];
    inv[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    inv[0][1] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    inv[0][2] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    inv[1][0] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    inv[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    inv[1][2] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    inv[2][0] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    inv[2][1] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    inv[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    det = a[0][0] * inv[0][0] + a[0][1] * inv[1][0] + a[0][2] * inv[2][0];
    /* 2.10.3: n' = n M^-1 (row vector) */
    for (k = 0; k < 3; k++) N[k] = (n[0] * inv[0][k] + n[1] * inv[1][k] + n[2] * inv[2][k]) / det;
    if (s->normalize == 1) unit3(N);
    if (s->normalize == 2) {            /* GL_EXT_rescale_normal: f = 1 / |third row of M^-1| */
        double q = sqrt(inv[2][0] * inv[2][0] + inv[2][1] * inv[2][1] + inv[2][2] * inv[2][2]) / fabs(det);
        for (k = 0; k < 3; k++) N[k] /= q;
    }
    if (back)
        for (k = 0; k < 3; k++) N[k] = -N[k];
    memcpy(acm, back ? s->bamb : s->mamb, sizeof acm);
    memcpy(dcm, back ? s->bdif : s->mdif, sizeof dcm);
    memcpy(scm, back ? s->bspc : s->mspc, sizeof scm);
    memcpy(ecm, back ? s->bemi : s->memi, sizeof ecm);
    if (cm) {
        switch (s->cm_mode) {
        case GL_AMBIENT: memcpy(acm, col, sizeof acm); break;
        case GL_DIFFUSE: memcpy(dcm, col, sizeof dcm); break;
        case GL_SPECULAR: memcpy(scm, col, sizeof scm); break;
        case GL_EMISSION: memcpy(ecm, col, sizeof ecm); break;
        default: memcpy(acm, col, sizeof acm); memcpy(dcm, col, sizeof dcm); break;
        }
    }
    for (k = 0; k < 3; k++) c[k] = ecm[k] + acm[k] * s->lm_amb[k];
    for (i = 0; i < 8; i++) {
        const struct rl *l = &s->l[i];
        double VP[3], att = 1, spot = 1, h[3], nvp, nh, f;
        if (!l->on) continue;
        if (l->pos[3] != 0) {
            double d;
            for (k = 0; k < 3; k++) VP[k] = l->pos[k] / l->pos[3] - V[k];
            d = sqrt(dot3(VP, VP));
            att = 1.0 / (l->att[0] + l->att[1] * d + l->att[2] * d * d);
        } else {
            for (k = 0; k < 3; k++) VP[k] = l->pos[k];
        }
        unit3(VP);
        if (l->cutoff != 180) {
            double sd[3], rho;
            memcpy(sd, l->dir, sizeof sd);
            unit3(sd);
            rho = -dot3(VP, sd);        /* the unit vector from the light to the vertex . s */
            spot = rho >= cos(l->cutoff * M_PI / 180) ? pow(rho > 0 ? rho : 0, l->exponent) : 0;
        }
        if (s->local) {
            double e[3];
            for (k = 0; k < 3; k++) e[k] = -V[k];
            unit3(e);
            for (k = 0; k < 3; k++) h[k] = VP[k] + e[k];
        } else {
            h[0] = VP[0]; h[1] = VP[1]; h[2] = VP[2] + 1;
        }
        unit3(h);
        nvp = dot3(N, VP);
        nh = dot3(N, h);
        f = nvp > 0 ? 1 : 0;
        for (k = 0; k < 3; k++) {
            double spec = f * pow(nh > 0 ? nh : 0, shin) * scm[k] * l->spc[k];
            c[k] += att * spot * (acm[k] * l->amb[k] + (nvp > 0 ? nvp : 0) * dcm[k] * l->dif[k] + (s->sep ? 0 : spec));
            if (s->sep) cs[k] += att * spot * spec;
        }
    }
    for (k = 0; k < 3; k++) {
        out[k] = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];
        sec[k] = cs[k] < 0 ? 0 : cs[k] > 1 ? 1 : cs[k];
    }
    out[3] = dcm[3] < 0 ? 0 : dcm[3] > 1 ? 1 : dcm[3];
    sec[3] = 0;
}

/* gl/'s state from the reference's, through the API */
static void apply(const struct rs *s)
{
    GLfloat f[4], m[16];
    u32 i, k;
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();                  /* the lights in eye coordinates as given */
    for (i = 0; i < 8; i++) {
        const struct rl *l = &s->l[i];
        GLenum li = GL_LIGHT0 + i;
        if (!l->on) { G(Disable)(li); continue; }
        G(Enable)(li);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->amb[k];
        G(Lightfv)(li, GL_AMBIENT, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->dif[k];
        G(Lightfv)(li, GL_DIFFUSE, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->spc[k];
        G(Lightfv)(li, GL_SPECULAR, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)l->pos[k];
        G(Lightfv)(li, GL_POSITION, f);
        for (k = 0; k < 3; k++) f[k] = (GLfloat)l->dir[k];
        G(Lightfv)(li, GL_SPOT_DIRECTION, f);
        G(Lightf)(li, GL_SPOT_EXPONENT, (GLfloat)l->exponent);
        G(Lightf)(li, GL_SPOT_CUTOFF, (GLfloat)l->cutoff);
        G(Lightf)(li, GL_CONSTANT_ATTENUATION, (GLfloat)l->att[0]);
        G(Lightf)(li, GL_LINEAR_ATTENUATION, (GLfloat)l->att[1]);
        G(Lightf)(li, GL_QUADRATIC_ATTENUATION, (GLfloat)l->att[2]);
    }
    G(Disable)(GL_COLOR_MATERIAL);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mamb[k];
    G(Materialfv)(GL_FRONT_AND_BACK, GL_AMBIENT, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mdif[k];
    G(Materialfv)(GL_FRONT_AND_BACK, GL_DIFFUSE, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->mspc[k];
    G(Materialfv)(GL_FRONT_AND_BACK, GL_SPECULAR, f);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->memi[k];
    G(Materialfv)(GL_FRONT_AND_BACK, GL_EMISSION, f);
    G(Materialf)(GL_FRONT_AND_BACK, GL_SHININESS, (GLfloat)s->shin);
    if (s->two) {
        for (k = 0; k < 4; k++) f[k] = (GLfloat)s->bamb[k];
        G(Materialfv)(GL_BACK, GL_AMBIENT, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)s->bdif[k];
        G(Materialfv)(GL_BACK, GL_DIFFUSE, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)s->bspc[k];
        G(Materialfv)(GL_BACK, GL_SPECULAR, f);
        for (k = 0; k < 4; k++) f[k] = (GLfloat)s->bemi[k];
        G(Materialfv)(GL_BACK, GL_EMISSION, f);
        G(Materialf)(GL_BACK, GL_SHININESS, (GLfloat)s->bshin);
    }
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, s->two);
    for (k = 0; k < 4; k++) f[k] = (GLfloat)s->lm_amb[k];
    G(LightModelfv)(GL_LIGHT_MODEL_AMBIENT, f);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, s->local);
    if (gl_has_sepspec())
        G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, s->sep ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
    if (s->normalize == 1) G(Enable)(GL_NORMALIZE);
    else G(Disable)(GL_NORMALIZE);
    if (gl_caps_has_ext("GL_EXT_rescale_normal")) {
        if (s->normalize == 2) G(Enable)(GL_RESCALE_NORMAL_EXT);
        else G(Disable)(GL_RESCALE_NORMAL_EXT);
    }
    if (s->cm) {
        G(ColorMaterial)(s->cm_face ? (GLenum)s->cm_face : GL_FRONT, (GLenum)s->cm_mode);
        G(Enable)(GL_COLOR_MATERIAL);
    }
    for (k = 0; k < 16; k++) m[k] = (GLfloat)s->mv[k];
    G(LoadMatrixf)(m);
    G(Enable)(GL_LIGHTING);
}

static u32 nvert, nback, nsec, nvert_sep, rng = 12345;
static double rnd(double lo, double hi)
{
    rng = rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (double)((rng >> 8) & 0xffff) / 65535.0;
}

/* the vertex program on vertices against the reference; `what` names the case */
static void run_case(const char *what, const struct rs *s, double tol)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs;
    struct sh_diag d;
    static GLfloat vc[256][4];
    u32 v, i, bad = 0;
    apply(s);
    gl_ffmap_keys(C, &vk, &pk);
    /* the colour sum (3.9) where a face has a specular term, under the separate colour only */
    CHECKF(vk.lighting && vk.gl_light == (FFVS_GLL_MODEL | (s->sep ? 0u : FFVS_GLL_SUMSPEC) |
                                          (s->two ? FFVS_GLL_TWOSIDE : 0u)) &&
           vk.gl_pos_w == 1 && pk.specular_add == (s->sep && (vk.specular || (vk.gl_back & FFVS_GLB_SPEC))),
           "%s: keys", what);
    if (sh_build_ffvs(&vk, &vs, &d) != SH_OK) {
        CHECKF(0, "%s: ffvs: %s", what, d.msg);
        return;
    }
    gl_ffmap_vs_constants(C, vc, 256);
    for (v = 0; v < 12; v++) {
        struct sh_interp_io io;
        double p[4], n[3], col[4], want[4], wantb[4], wsec[4], wsecb[4];
        s32 oc, ob;
        p[0] = rnd(-3, 3); p[1] = rnd(-3, 3); p[2] = rnd(-8, -1);
        p[3] = 1;
        if (s->pw != 0 && (v & 1)) {    /* the same point with another w (2.10) */
            p[3] = s->pw * (1 + (v >> 1));
            for (i = 0; i < 3; i++) p[i] = (double)(float)(p[i] * p[3]);
        }
        n[0] = rnd(-1, 1); n[1] = rnd(-1, 1); n[2] = rnd(-1, 1);
        if (v == 0) { n[0] = 0; n[1] = 0; n[2] = 1; }       /* facing the eye */
        for (i = 0; i < 4; i++) col[i] = (double)((rng >> (4 + i * 5)) & 255) / 255.0;   /* exact in bytes */
        ref_light(s, p, n, col, 0, want, wsec);
        ref_light(s, p, n, col, 1, wantb, wsecb);
        sh_interp_io_init(&io);
        io.fconst = (const float (*)[4])vc;
        io.nfconst = 256;
        for (i = 0; i < vs.ninput; i++) {
            float *x = io.inputs[i];
            switch (vs.inputs[i].usage) {
            case IR_SEM_POSITION: x[0] = (float)p[0]; x[1] = (float)p[1]; x[2] = (float)p[2]; x[3] = (float)p[3]; break;
            case IR_SEM_NORMAL: x[0] = (float)n[0]; x[1] = (float)n[1]; x[2] = (float)n[2]; x[3] = 1; break;
            case IR_SEM_COLOR: x[0] = (float)col[0]; x[1] = (float)col[1]; x[2] = (float)col[2]; x[3] = (float)col[3]; break;
            default: x[3] = 1; break;
            }
        }
        if (sh_interp_run(&vs, &io, &d) != SH_OK || (oc = ir_find_output(&vs, IR_SEM_COLOR, 0)) < 0) {
            CHECKF(0, "%s: vs run: %s", what, d.msg);
            break;
        }
        for (i = 0; i < 4; i++)
            if (fabs(io.outputs[oc][i] - want[i]) > tol) {
                if (bad++ < 3)
                    fprintf(stderr, "  %s: vertex %u component %u is %.6f, GL says %.6f\n", what, v, i,
                            (double)io.outputs[oc][i], want[i]);
                break;
            }
        {
            /* the secondary colour, COLOR1 (its alpha is not read: the
             * colour sum adds RGB, 3.9, and GL's alpha is 0) */
            s32 os = ir_find_output(&vs, IR_SEM_COLOR, 1);
            if (os < 0) {
                bad++;
            } else {
                for (i = 0; i < 3; i++)
                    if (fabs(io.outputs[os][i] - wsec[i]) > tol) {
                        if (bad++ < 3)
                            fprintf(stderr, "  %s: vertex %u secondary component %u is %.6f, GL says %.6f\n", what, v,
                                    i, (double)io.outputs[os][i], wsec[i]);
                        break;
                    }
                if (wsec[0] > 0 || wsec[1] > 0 || wsec[2] > 0) nsec++;
            }
        }
        /* the back colours: outputs of their own under two-sided lighting, none without */
        ob = ir_find_output(&vs, IR_SEM_BCOLOR, 0);
        if ((ob >= 0) != (s->two != 0)) {
            bad++;
        } else if (ob >= 0) {
            s32 ob1 = ir_find_output(&vs, IR_SEM_BCOLOR, 1);
            for (i = 0; i < 4; i++)
                if (fabs(io.outputs[ob][i] - wantb[i]) > tol) {
                    if (bad++ < 3)
                        fprintf(stderr, "  %s: vertex %u back component %u is %.6f, GL says %.6f\n", what, v, i,
                                (double)io.outputs[ob][i], wantb[i]);
                    break;
                }
            if (ob1 < 0) {
                bad++;
            } else {
                for (i = 0; i < 3; i++)
                    if (fabs(io.outputs[ob1][i] - wsecb[i]) > tol) {
                        if (bad++ < 3)
                            fprintf(stderr, "  %s: vertex %u back secondary component %u is %.6f, GL says %.6f\n",
                                    what, v, i, (double)io.outputs[ob1][i], wsecb[i]);
                        break;
                    }
                if (wsecb[0] > 0 || wsecb[1] > 0 || wsecb[2] > 0) nsec++;
            }
            nback++;
        }
        nvert++;
        if (s->sep) nvert_sep++;
    }
    CHECKF(bad == 0, "%s: %u of 12 vertices off", what, bad);
    ir_module_fini(&vs);
}

static void rs_init(struct rs *s)
{
    u32 i;
    memset(s, 0, sizeof *s);
    for (i = 0; i < 8; i++) {
        struct rl *l = &s->l[i];
        l->amb[3] = l->dif[3] = l->spc[3] = 1;
        l->pos[2] = 1;
        l->dir[2] = -1;
        l->cutoff = 180;
        l->att[0] = 1;
    }
    s->mamb[0] = s->mamb[1] = s->mamb[2] = 0.2; s->mamb[3] = 1;
    s->mdif[0] = s->mdif[1] = s->mdif[2] = 0.8; s->mdif[3] = 1;
    s->mspc[3] = s->memi[3] = 1;
    s->lm_amb[0] = s->lm_amb[1] = s->lm_amb[2] = 0.2; s->lm_amb[3] = 1;
    for (i = 0; i < 16; i++) s->mv[i] = (i % 5) == 0;
    s->sep = rs_sep;
}

static void rand_light(struct rl *l, int type)
{
    u32 k;
    l->on = 1;
    for (k = 0; k < 3; k++) {
        l->amb[k] = rnd(0, 0.3);
        l->dif[k] = rnd(0.2, 1);
        l->spc[k] = rnd(0, 1);
    }
    l->pos[0] = rnd(-4, 4); l->pos[1] = rnd(-4, 4); l->pos[2] = rnd(-6, 3);
    /* 0 directional, 1 point, 2 spot, 3 directional with a cutoff (a
     * spot factor the same at every vertex) */
    l->pos[3] = type == 0 || type == 3 ? 0 : rnd(0.5, 2);
    l->dir[0] = -l->pos[0] / (l->pos[3] ? l->pos[3] : 1) + rnd(-1, 1);
    l->dir[1] = -l->pos[1] / (l->pos[3] ? l->pos[3] : 1) + rnd(-1, 1);
    l->dir[2] = -4 - l->pos[2] / (l->pos[3] ? l->pos[3] : 1);
    if (type == 3) {                    /* towards the light's direction, mostly inside the cone */
        l->dir[0] = -l->pos[0] + rnd(-0.5, 0.5);
        l->dir[1] = -l->pos[1] + rnd(-0.5, 0.5);
        l->dir[2] = -l->pos[2] + rnd(-0.5, 0.5);
    }
    l->cutoff = type == 2 || type == 3 ? rnd(20, 89) : 180;
    l->exponent = type >= 2 ? (double)(u32)rnd(0, 40) : 0;
    l->att[0] = rnd(0.5, 1.5); l->att[1] = rnd(0, 0.2); l->att[2] = rnd(0, 0.05);
    if (type == 0 || type == 3) { l->att[0] = 1; l->att[1] = l->att[2] = 0; }
}

static void light_vertices(void)
{
    static const GLenum cms[5] = { GL_AMBIENT, GL_DIFFUSE, GL_SPECULAR, GL_EMISSION, GL_AMBIENT_AND_DIFFUSE };
    static const char *types[4] = { "directional", "point", "spot", "directional spot" };
    struct rs s;
    char what[128];
    u32 t, local, nz, cm, i;
    /* one light of each type (a directional light with a cutoff: its
     * constant spot factor), local and infinite viewer, normalised and not */
    for (t = 0; t < 4; t++)
        for (local = 0; local < 2; local++)
            for (nz = 0; nz < 2; nz++) {
                rs_init(&s);
                rand_light(&s.l[t * 2], (int)t);
                s.mspc[0] = 0.9; s.mspc[1] = 0.7; s.mspc[2] = 0.5;
                s.shin = 1 + 7 * local + 13 * nz;
                s.memi[0] = 0.05; s.memi[2] = 0.1;
                s.local = (int)local;
                s.normalize = (int)nz;
                if (nz) {               /* a modelview that scales: the normals only right normalised */
                    s.mv[0] = 1.6; s.mv[5] = 0.7; s.mv[10] = 1.2; s.mv[4] = 0.3; s.mv[12] = 0.5;
                }
                snprintf(what, sizeof what, "%s light, local viewer %u, GL_NORMALIZE %u", types[t], local, nz);
                run_case(what, &s, 2e-4);
            }
    /* the colour material's modes */
    for (cm = 0; cm < 5; cm++) {
        rs_init(&s);
        rand_light(&s.l[0], 1);
        rand_light(&s.l[1], 0);
        s.mspc[0] = s.mspc[1] = s.mspc[2] = 0.6;
        s.shin = 25;
        s.cm = 1;
        s.cm_mode = (int)cms[cm];
        snprintf(what, sizeof what, "colour material 0x%x", cms[cm]);
        run_case(what, &s, 2e-4);
    }
    /* the spot's cone: exponents 0 and 128, a narrow cutoff, 90 */
    for (i = 0; i < 4; i++) {
        rs_init(&s);
        rand_light(&s.l[3], 2);
        s.l[3].exponent = i == 0 ? 0 : i == 1 ? 128 : 2;
        s.l[3].cutoff = i == 2 ? 5 : i == 3 ? 90 : 60;
        s.l[3].pos[0] = 0; s.l[3].pos[1] = 0; s.l[3].pos[2] = 2; s.l[3].pos[3] = 1;
        s.l[3].dir[0] = 0; s.l[3].dir[1] = 0; s.l[3].dir[2] = -1;
        snprintf(what, sizeof what, "spot exponent %g cutoff %g", s.l[3].exponent, s.l[3].cutoff);
        run_case(what, &s, 2e-4);
    }
    /* eight lights, every type, specular, local viewer; no specular colour
     * anywhere (no specular term in the program) */
    rs_init(&s);
    for (i = 0; i < 8; i++) rand_light(&s.l[i], (int)(i % 4));
    s.mspc[0] = 0.5; s.mspc[1] = 0.6; s.mspc[2] = 0.7;
    s.shin = 50;
    s.local = 1;
    run_case("eight lights", &s, 3e-4);
    {
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(vk.nlights_dir + vk.nlights_point + vk.nlights_spot == 8 && vk.nlights_dir == 4 && vk.nlights_point == 2 &&
              vk.nlights_spot == 2 && vk.specular && vk.local_viewer && vk.normal);
    }
    s.mspc[0] = s.mspc[1] = s.mspc[2] = 0;
    run_case("eight lights, no specular material", &s, 3e-4);
    {
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(!vk.specular && !vk.local_viewer);
    }
    /* two-sided lighting (2.13.1): every light type, a back material of
     * its own with and without a specular term, the colour material on
     * either face or both (2.13.3), vertices with a w other than 1 */
    for (t = 0; t < 4; t++)
        for (cm = 0; cm < 4; cm++)
            for (nz = 0; nz < 2; nz++) {
                static const GLenum faces[4] = { 0, GL_FRONT, GL_BACK, GL_FRONT_AND_BACK };
                rs_init(&s);
                rand_light(&s.l[t], (int)t);
                rand_light(&s.l[4 + t], (int)((t + 1) % 4));
                s.two = 1;
                s.local = (int)((t + cm) & 1);
                s.normalize = (int)nz;
                s.shin = 9;
                if (nz) {               /* the front has the specular term, or the back alone */
                    s.mspc[0] = 0.4; s.mspc[1] = 0.6; s.mspc[2] = 0.8;
                }
                for (i = 0; i < 3; i++) {
                    s.bamb[i] = rnd(0, 1);
                    s.bdif[i] = rnd(0, 1);
                    s.bspc[i] = cm == 1 && nz ? 0 : rnd(0.2, 1);
                    s.bemi[i] = rnd(0, 0.2);
                }
                s.bamb[3] = s.bspc[3] = s.bemi[3] = 1;
                s.bdif[3] = 0.25;
                s.bshin = 30;
                s.cm = cm != 0;
                s.cm_face = (int)faces[cm];
                s.cm_mode = (int)cms[(t + cm + nz) % 5];
                s.pw = nz ? -0.75 : 0.5;
                if (t == 3) {           /* and a modelview with a w row: eye w from it too */
                    s.mv[3] = 0.05; s.mv[7] = -0.04; s.mv[15] = 1.5;
                }
                snprintf(what, sizeof what, "two-sided, %s light, colour material face 0x%x mode 0x%x, w %g",
                         types[t], faces[cm], s.cm ? (unsigned)s.cm_mode : 0u, s.pw);
                run_case(what, &s, 3e-4);
            }
    /* lighting with no light: the scene colour */
    rs_init(&s);
    s.memi[1] = 0.3;
    run_case("no light", &s, 2e-4);
    s.two = 1;
    s.bemi[2] = 0.6; s.bemi[3] = 1;
    s.bdif[3] = 1;
    run_case("no light, two-sided", &s, 2e-4);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    if (gl_has_sepspec()) G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(Disable)(GL_LIGHTING);
    G(Disable)(GL_NORMALIZE);
    for (i = 0; i < 8; i++) G(Disable)(GL_LIGHT0 + i);
    G(LoadIdentity)();
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the keys */

static void light_keys(void)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    GLfloat f[4] = { 0, 0, 0, 0 };
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(!vk.lighting && !vk.normal && !vk.gl_light);
    G(Enable)(GL_LIGHTING);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.lighting && !vk.normal && vk.gl_light == (FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC) &&
          vk.nlights_dir + vk.nlights_point + vk.nlights_spot == 0);
    G(Enable)(GL_LIGHT0);               /* (0, 0, 1, 0): directional; specular 1 but the material's is 0 */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.nlights_dir == 1 && vk.normal && !vk.normalize && !vk.specular && !pk.specular_add);
    CHECK(gl_ffmap_needs(C) == GL_NEED_NORMAL);
    f[0] = f[1] = f[2] = 0.5f; f[3] = 1;
    G(Materialfv)(GL_FRONT, GL_SPECULAR, f);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.specular && !pk.specular_add && !vk.local_viewer);
    G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    f[0] = f[1] = f[2] = 0; f[3] = 1;
    G(Materialfv)(GL_FRONT, GL_SPECULAR, f);     /* one-sided: the back material is not drawn */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(!vk.specular && vk.gl_back == 0);
    /* two-sided: the back face's specular term and tracked components are the key's */
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 1);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == (FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC | FFVS_GLL_TWOSIDE) && vk.gl_back == FFVS_GLB_SPEC &&
          !vk.specular && !vk.has_diffuse);
    G(ColorMaterial)(GL_BACK, GL_AMBIENT_AND_DIFFUSE);
    G(Enable)(GL_COLOR_MATERIAL);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_back == (FFVS_GLB_SPEC | FFVS_GLB_AMBIENT | FFVS_GLB_DIFFUSE) && vk.has_diffuse &&
          vk.diffuse_src == FF_D3DMCS_MATERIAL && vk.ambient_src == FF_D3DMCS_MATERIAL);
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_EMISSION);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_back == (FFVS_GLB_SPEC | FFVS_GLB_EMISSIVE) && vk.emissive_src == FF_D3DMCS_COLOR1);
    G(ColorMaterial)(GL_FRONT, GL_DIFFUSE);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_back == FFVS_GLB_SPEC && vk.diffuse_src == FF_D3DMCS_COLOR1);
    G(Disable)(GL_COLOR_MATERIAL);
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    G(Disable)(GL_LIGHTING);            /* no lighting: no two sides */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == 0 && vk.gl_back == 0 && vk.gl_pos_w == 1);
    G(Enable)(GL_LIGHTING);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    f[0] = f[1] = f[2] = 0; f[3] = 1;
    G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    G(ColorMaterial)(GL_FRONT, GL_SPECULAR);
    G(Enable)(GL_COLOR_MATERIAL);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.specular && vk.specular_src == FF_D3DMCS_COLOR1 && vk.diffuse_src == FF_D3DMCS_MATERIAL && vk.has_diffuse);
    G(ColorMaterial)(GL_BACK, GL_SPECULAR);      /* tracks the back (not drawn); the front keeps the colour */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.specular && vk.specular_src == FF_D3DMCS_MATERIAL);
    G(GetMaterialfv)(GL_FRONT, GL_SPECULAR, f);
    CHECK(f[0] == C->color[0] && f[1] == C->color[1] && f[2] == C->color[2]);
    f[0] = f[1] = f[2] = 0; f[3] = 1;
    G(Materialfv)(GL_FRONT, GL_SPECULAR, f);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(!vk.specular);
    G(ColorMaterial)(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.ambient_src == FF_D3DMCS_COLOR1 && vk.diffuse_src == FF_D3DMCS_COLOR1 && vk.emissive_src == 0);
    G(Disable)(GL_COLOR_MATERIAL);
    G(Enable)(GL_NORMALIZE);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, 1);
    f[0] = 1; f[1] = 2; f[2] = 3; f[3] = 1;
    G(Lightfv)(GL_LIGHT0, GL_POSITION, f);      /* a point light */
    G(Enable)((GL_LIGHT0 + 5));
    G(Lightfv)((GL_LIGHT0 + 5), GL_POSITION, f);
    G(Lightf)((GL_LIGHT0 + 5), GL_SPOT_CUTOFF, 30.0f);  /* a spot light */
    G(Enable)((GL_LIGHT0 + 7));                       /* directional */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.nlights_dir == 1 && vk.nlights_point == 1 && vk.nlights_spot == 1 && vk.normalize);
    G(Disable)(GL_LIGHT0);
    G(Disable)((GL_LIGHT0 + 5));
    G(Disable)((GL_LIGHT0 + 7));
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(!vk.normal && gl_ffmap_needs(C) == 0);
    /* back to the defaults */
    G(Lightf)((GL_LIGHT0 + 5), GL_SPOT_CUTOFF, 180.0f);
    f[0] = 0; f[1] = 0; f[2] = 1; f[3] = 0;
    G(Lightfv)(GL_LIGHT0, GL_POSITION, f);
    G(Lightfv)((GL_LIGHT0 + 5), GL_POSITION, f);
    G(LightModeli)(GL_LIGHT_MODEL_LOCAL_VIEWER, 0);
    G(Disable)(GL_NORMALIZE);
    G(Disable)(GL_LIGHTING);
    G(Color4f)(1, 1, 1, 1);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the draws */

/* the immediate mode: the wide layout with each vertex's normal while
 * lighting reads it, the compact one otherwise */
static void light_draws(void)
{
    static const GLfloat n3[3][3] = { { 0, 0, 1 }, { 0.6f, 0, 0.8f }, { 0, -1, 0 } };
    s32 hn, hp, hc;
    u32 v;
    G(Enable)(GL_LIGHTING);
    G(Enable)(GL_LIGHT0);
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) {
        G(Color4ub)((GLubyte)(v * 60), 128, 255, 255);
        G(Normal3fv)(n3[v]);
        G(Vertex3f)((GLfloat)v, (GLfloat)(v * v), -1.0f);
    }
    G(End)();
    G(Flush)();
    hn = hw_of(IR_SEM_NORMAL, 0);
    hp = hw_of(IR_SEM_POSITION, 0);
    hc = hw_of(IR_SEM_COLOR, 0);
    CHECK(err() == GL_NO_ERROR && hn >= 0 && hp >= 0 && F.draw.n == 3 && !F.draw.oob && !F.draw.off && !F.draw.badfmt);
    for (v = 0; v < 3 && hn >= 0 && hp >= 0 && hc < 0; v++) {   /* the colour is not read: no material tracks it */
        CHECKF(F.draw.attr[v][hn][0] == n3[v][0] && F.draw.attr[v][hn][1] == n3[v][1] && F.draw.attr[v][hn][2] == n3[v][2],
               "vertex %u: normal (%f %f %f)", v, F.draw.attr[v][hn][0], F.draw.attr[v][hn][1], F.draw.attr[v][hn][2]);
        CHECK(F.draw.attr[v][hp][0] == (GLfloat)v && F.draw.attr[v][hp][1] == (GLfloat)(v * v) && F.draw.attr[v][hp][3] == 1.0f);
    }
    /* two-sided lighting: VERTEX_TWO_SIDE_ENABLE with the programs' linkage, back to 0 with the next */
    CHECK(F.last[NV50_SUBCH_3D][NV50_3D_VERTEX_TWO_SIDE_ENABLE / 4] == 0);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 1);
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) G(Vertex4f)((GLfloat)v, (GLfloat)(v * v), -2.0f, 2.0f);
    G(End)();
    G(Flush)();
    hp = hw_of(IR_SEM_POSITION, 0);
    CHECK(F.last[NV50_SUBCH_3D][NV50_3D_VERTEX_TWO_SIDE_ENABLE / 4] == 1 && F.draw.n == 3 && hp >= 0);
    {
        u32 sc = F.last[NV50_SUBCH_3D][NV50_3D_SEMANTIC_COLOR / 4];
        CHECKF((sc & 0xff) != (sc >> 8 & 0xff) && (sc >> 16 & 0xff) == 4, "SEMANTIC_COLOR 0x%x", sc);
    }
    /* and the position's w as given */
    for (v = 0; v < 3 && hp >= 0; v++)
        CHECK(F.draw.attr[v][hp][0] == (GLfloat)v && F.draw.attr[v][hp][2] == -2.0f && F.draw.attr[v][hp][3] == 2.0f);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) G(Vertex3f)((GLfloat)v, (GLfloat)(v * v), -1.0f);
    G(End)();
    G(Flush)();
    CHECK(F.last[NV50_SUBCH_3D][NV50_3D_VERTEX_TWO_SIDE_ENABLE / 4] == 0);
    {
        u32 sc = F.last[NV50_SUBCH_3D][NV50_3D_SEMANTIC_COLOR / 4];
        CHECKF((sc & 0xff) == (sc >> 8 & 0xff), "one-sided SEMANTIC_COLOR 0x%x", sc);
    }
    /* glRect under lighting: the current normal */
    G(Normal3f)(0.0f, 0.0f, -1.0f);
    G(Rectf)(0, 0, 2, 2);
    G(Flush)();
    hn = hw_of(IR_SEM_NORMAL, 0);
    CHECK(F.draw.n == 4 && hn >= 0 && F.draw.attr[3][hn][2] == -1.0f);
    /* no lighting: the compact layout, no normal read */
    G(Disable)(GL_LIGHTING);
    G(Begin)(GL_TRIANGLES);
    for (v = 0; v < 3; v++) G(Vertex3f)((GLfloat)v, 1.0f, -1.0f);
    G(End)();
    G(Flush)();
    CHECK(hw_of(IR_SEM_NORMAL, 0) < 0 && F.draw.n == 3 && !F.draw.badfmt);
    G(Disable)(GL_LIGHT0);
    G(Normal3f)(0.0f, 0.0f, 1.0f);
    CHECK(err() == GL_NO_ERROR);
}

/* normal arrays of every type (2.8, table 2.6's signed conversion), packed
 * and strided; off: the current normal as a constant */
static void light_arrays(void)
{
    static const GLenum types[5] = { GL_BYTE, GL_SHORT, GL_INT, GL_FLOAT, GL_DOUBLE };
    static GLfloat pos[6][3];
    static u8 nb[6 * 40];
    static GLushort idx[6] = { 5, 0, 3, 1, 4, 2 };
    u32 t, pad, v, k;
    for (v = 0; v < 6; v++) {
        pos[v][0] = (GLfloat)v;
        pos[v][1] = (GLfloat)(v % 2);
        pos[v][2] = -2.0f;
    }
    G(Enable)(GL_LIGHTING);
    G(Enable)(GL_LIGHT0);
    G(VertexPointer)(3, GL_FLOAT, 0, pos);
    G(EnableClientState)(GL_VERTEX_ARRAY);
    for (t = 0; t < 5; t++)
        for (pad = 0; pad < 2; pad++) {
            u32 es = types[t] == GL_BYTE ? 1 : types[t] == GL_SHORT ? 2 : types[t] == GL_DOUBLE ? 8 : 4;
            u32 stride = 3 * es + pad * 4;
            s32 hn;
            double want[6][3];
            for (v = 0; v < 6; v++)
                for (k = 0; k < 3; k++) {
                    s32 m = (s32)((v * 7 + k * 5) % 11) - 5;        /* small integers, both signs */
                    u8 *p = nb + v * stride + k * es;
                    switch (types[t]) {
                    case GL_BYTE: { GLbyte x = (GLbyte)(m * 20); memcpy(p, &x, 1); want[v][k] = (2.0 * x + 1) / 255.0; break; }
                    case GL_SHORT: { GLshort x = (GLshort)(m * 5000); memcpy(p, &x, 2); want[v][k] = (2.0 * x + 1) / 65535.0; break; }
                    case GL_INT: { GLint x = m * 300000000; memcpy(p, &x, 4); want[v][k] = (2.0 * x + 1) / 4294967295.0; break; }
                    case GL_FLOAT: { GLfloat x = (GLfloat)m * 0.2f; memcpy(p, &x, 4); want[v][k] = x; break; }
                    default: { GLdouble x = m * 0.2; memcpy(p, &x, 8); want[v][k] = (GLfloat)x; break; }
                    }
                }
            G(NormalPointer)(types[t], pad ? (GLsizei)stride : 0, nb);
            G(EnableClientState)(GL_NORMAL_ARRAY);
            G(DrawElements)(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx);
            G(Flush)();
            hn = hw_of(IR_SEM_NORMAL, 0);
            CHECK(err() == GL_NO_ERROR && hn >= 0 && F.draw.n == 6 && !F.draw.oob && !F.draw.off && !F.draw.badfmt);
            for (v = 0; v < 6 && hn >= 0; v++) {
                u32 e = idx[v];
                for (k = 0; k < 3; k++)
                    if (fabs(F.draw.attr[v][hn][k] - want[e][k]) > 1e-6) {
                        CHECKF(0, "normal type %x pad %u: vertex %u component %u: %f, want %f", types[t], pad, v, k,
                               F.draw.attr[v][hn][k], want[e][k]);
                        v = 6;
                        break;
                    }
            }
            /* glArrayElement takes the same normal (imm.c's wide layout) */
            G(Begin)(GL_POINTS);
            G(ArrayElement)(4);
            G(End)();
            G(Flush)();
            hn = hw_of(IR_SEM_NORMAL, 0);
            CHECK(hn >= 0 && F.draw.n == 1 && fabs(F.draw.attr[0][hn][1] - want[4][1]) < 1e-6);
        }
    /* off: the current normal, a constant */
    G(DisableClientState)(GL_NORMAL_ARRAY);
    G(Normal3f)(0.25f, -0.5f, 0.75f);
    G(DrawArrays)(GL_TRIANGLES, 0, 3);
    G(Flush)();
    {
        s32 hn = hw_of(IR_SEM_NORMAL, 0);
        CHECK(hn >= 0 && F.draw.n == 3 && F.draw.attr[2][hn][0] == 0.25f && F.draw.attr[2][hn][1] == -0.5f &&
              F.draw.attr[2][hn][2] == 0.75f);
    }
    G(DisableClientState)(GL_VERTEX_ARRAY);
    G(Disable)(GL_LIGHT0);
    G(Disable)(GL_LIGHTING);
    G(Normal3f)(0.0f, 0.0f, 1.0f);
    CHECK(err() == GL_NO_ERROR);
}

/* GL_EXT_rescale_normal: refused unless reported or pending; the enable;
 * the same vertex program as without it (the factor is in the normal
 * matrix's constants); lit vertices under a uniform scale (where it is
 * GL_NORMALIZE's result for unit normals) and under a modelview that
 * scales and shears (where it is neither) */
static void light_rescale(void)
{
    struct rs s;
    struct ffvs_key k0, k1;
    struct ffps_key pk;
    u32 t;
    if (!gl_caps_has_ext("GL_EXT_rescale_normal")) {
        G(Enable)(GL_RESCALE_NORMAL_EXT);
        CHECK(err() == GL_INVALID_ENUM);
        G(Disable)(GL_RESCALE_NORMAL_EXT);
        CHECK(err() == GL_INVALID_ENUM);
        CHECK(!G(IsEnabled)(GL_RESCALE_NORMAL_EXT) && err() == GL_INVALID_ENUM);
        return;
    }
    CHECK(!G(IsEnabled)(GL_RESCALE_NORMAL_EXT));
    G(Enable)(GL_RESCALE_NORMAL_EXT);
    CHECK(G(IsEnabled)(GL_RESCALE_NORMAL_EXT) && err() == GL_NO_ERROR);
    G(Disable)(GL_RESCALE_NORMAL_EXT);
    CHECK(!G(IsEnabled)(GL_RESCALE_NORMAL_EXT) && err() == GL_NO_ERROR);
    for (t = 0; t < 3; t++) {
        rs_init(&s);
        rand_light(&s.l[t], (int)t);
        s.mspc[0] = 0.8; s.mspc[1] = 0.6; s.mspc[2] = 0.4;
        s.shin = 9;
        s.mv[0] = s.mv[5] = s.mv[10] = 2.5; s.mv[13] = -0.25;
        s.normalize = 0;
        run_case("a uniform scale, no rescaling", &s, 2e-4);
        gl_ffmap_keys(C, &k0, &pk);
        s.normalize = 2;
        run_case("a uniform scale, GL_RESCALE_NORMAL_EXT", &s, 2e-4);
        gl_ffmap_keys(C, &k1, &pk);
        CHECK(!memcmp(&k0, &k1, sizeof k0) && !k1.normalize);
        s.mv[0] = 1.6; s.mv[5] = 0.7; s.mv[10] = 1.2; s.mv[4] = 0.3; s.mv[9] = -0.4; s.mv[12] = 0.5;
        run_case("a scaling, shearing modelview, GL_RESCALE_NORMAL_EXT", &s, 2e-4);
    }
    G(Disable)(GL_RESCALE_NORMAL_EXT);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ GL 1.2's colour control */

static GLenum color_control(void)
{
    GLint iv[1] = { 99 };
    G(GetIntegerv)(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    return err() == GL_NO_ERROR ? (GLenum)iv[0] : 0;
}

/* GL_LIGHT_MODEL_COLOR_CONTROL (1.2 2.13.1, table 6.11; the number of
 * GL_EXT_separate_specular_color): refused while neither GL 1.2 nor the
 * row is in force; else the four forms, the two names only, nothing inside
 * glBegin, GL_LIGHTING_BIT, a list, and the keys of each choice */
static void sep_state(void)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module m;
    struct sh_diag d;
    GLint iv[1];
    GLfloat f[4];
    GLuint list;
    if (!gl_has_sepspec()) {
        iv[0] = 99;
        G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
        CHECK(err() == GL_INVALID_ENUM && C->st.light_color_control == GL_SINGLE_COLOR);
        G(GetIntegerv)(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
        CHECK(err() == GL_INVALID_ENUM && iv[0] == 99);
        return;
    }
    CHECK(color_control() == GL_SINGLE_COLOR);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    CHECK(color_control() == GL_SEPARATE_SPECULAR_COLOR);
    G(LightModelf)(GL_LIGHT_MODEL_COLOR_CONTROL, (GLfloat)GL_SINGLE_COLOR);
    CHECK(color_control() == GL_SINGLE_COLOR);
    f[0] = (GLfloat)GL_SEPARATE_SPECULAR_COLOR; f[1] = f[2] = f[3] = 0;
    G(LightModelfv)(GL_LIGHT_MODEL_COLOR_CONTROL, f);
    CHECK(color_control() == GL_SEPARATE_SPECULAR_COLOR);
    iv[0] = GL_SINGLE_COLOR;
    G(LightModeliv)(GL_LIGHT_MODEL_COLOR_CONTROL, iv);
    CHECK(color_control() == GL_SINGLE_COLOR);
    G(GetFloatv)(GL_LIGHT_MODEL_COLOR_CONTROL, f);
    CHECK(err() == GL_NO_ERROR && f[0] == (GLfloat)GL_SINGLE_COLOR);
    /* another value is GL_INVALID_ENUM and changes nothing; inside glBegin GL_INVALID_OPERATION */
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, 0); CHECK(err() == GL_INVALID_ENUM);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SPECULAR); CHECK(err() == GL_INVALID_ENUM);
    G(LightModelf)(GL_LIGHT_MODEL_COLOR_CONTROL, (GLfloat)GL_SEPARATE_SPECULAR_COLOR + 0.5f);
    CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION && color_control() == GL_SINGLE_COLOR);
    /* GL_LIGHTING_BIT keeps it (1.2.1 table 6.11), GL_ENABLE_BIT does not */
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    G(PushAttrib)(GL_LIGHTING_BIT);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(PopAttrib)();
    CHECK(color_control() == GL_SEPARATE_SPECULAR_COLOR);
    G(PushAttrib)(GL_ENABLE_BIT);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(PopAttrib)();
    CHECK(color_control() == GL_SINGLE_COLOR);
    /* compiled into a list, executed by glCallList */
    list = G(GenLists)(1);
    G(NewList)(list, GL_COMPILE);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    G(EndList)();
    CHECK(color_control() == GL_SINGLE_COLOR);
    G(CallList)(list);
    CHECK(color_control() == GL_SEPARATE_SPECULAR_COLOR);
    G(DeleteLists)(list, 1);
    /* the keys: no lighting, no secondary colour (2.13.1) */
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == 0 && !pk.specular_add);
    /* lighting without a specular term: the vertex program's COLOR1 is 0, nothing to add */
    G(Enable)(GL_LIGHTING);
    G(Enable)(GL_LIGHT0);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == FFVS_GLL_MODEL && !vk.specular && !pk.specular_add);
    f[0] = f[1] = f[2] = 0.5f; f[3] = 1;
    G(Materialfv)(GL_FRONT, GL_SPECULAR, f);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == FFVS_GLL_MODEL && vk.specular && pk.specular_add);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == (FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC) && vk.specular && !pk.specular_add);
    /* two-sided, a specular term on the back face alone: BCOLOR1 and the sum */
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 1);
    G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    f[0] = f[1] = f[2] = 0;
    G(Materialfv)(GL_FRONT, GL_SPECULAR, f);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_light == (FFVS_GLL_MODEL | FFVS_GLL_TWOSIDE) && vk.gl_back == FFVS_GLB_SPEC && !vk.specular &&
          pk.specular_add);
    if (sh_build_ffvs(&vk, &m, &d) == SH_OK) {
        CHECK(ir_find_output(&m, IR_SEM_COLOR, 1) >= 0 && ir_find_output(&m, IR_SEM_BCOLOR, 1) >= 0);
        ir_module_fini(&m);
    } else {
        CHECKF(0, "ffvs: %s", d.msg);
    }
    if (sh_build_ffps(&pk, &m, &d) == SH_OK) {
        CHECK(ir_find_input(&m, IR_SEM_COLOR, 1) >= 0);            /* the colour sum reads COLOR1 */
        ir_module_fini(&m);
    } else {
        CHECKF(0, "ffps: %s", d.msg);
    }
    G(Materialfv)(GL_BACK, GL_SPECULAR, f);
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.gl_back == 0 && !pk.specular_add);
    /* back to table 6.11 */
    G(LightModeli)(GL_LIGHT_MODEL_TWO_SIDE, 0);
    G(LightModeli)(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    G(Disable)(GL_LIGHT0);
    G(Disable)(GL_LIGHTING);
    CHECK(err() == GL_NO_ERROR);
}

int main(void)
{
    setup_opts = 0;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    light_state();
    sep_state();                        /* refused: neither GL 1.2 nor its row in force */
    light_keys();
    light_vertices();
    light_draws();
    light_arrays();
    light_rescale();
    /* GL_MAX_LIGHTS is a pending row (caps.c, rule 1): not answered yet */
    {
        GLint iv[1] = { 99 };
        G(GetIntegerv)(GL_MAX_LIGHTS, iv);
        CHECK(err() == (gl_caps_limit(GL_MAX_LIGHTS) ? GL_NO_ERROR : GL_INVALID_ENUM));
    }
    CHECK(F.bad_headers == 0);
    teardown();
    setup_opts = GL_OPT_EXT_TEST;       /* as gl-gpu runs it */
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    {
        GLint iv[1] = { 99 };
        G(GetIntegerv)(GL_MAX_LIGHTS, iv);
        CHECK(err() == GL_NO_ERROR && iv[0] == 8);
    }
    /* GL 1.2's separate specular colour (GL_EXT_separate_specular_color's
     * pending row): the state on the new context, and every case of
     * light_vertices again with both colours */
    CHECK(gl_has_sepspec());
    sep_state();
    light_rescale();
    rs_sep = 1;
    light_vertices();
    rs_sep = 0;
    CHECK(nsec > 0);
    teardown();
    printf("test_gl_light: %u lit vertices against GL 1.1 2.13.1 (%u of them with GL 1.2's separate specular colour, "
           "%u secondary colours not 0), %u back colours of them\n", nvert, nvert_sep, nsec, nback);
    return done("test_gl_light");
}
