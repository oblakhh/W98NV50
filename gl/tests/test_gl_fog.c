/* SPDX-License-Identifier: MIT */
/* test_gl_fog.c - fog (GL 1.1 section 3.10; phase 8 step G10) on the host:
 *   - glFog's state, its four forms, the queries and the errors (table
 *     6.8: GL_EXP, density 1, start 0, end 1, colour 0);
 *   - the keys a fogged draw gets (ffmap.c gl_ffmap_keys: the generators'
 *     table fog on GL's eye distance, keys.h ff_fog_distance);
 *   - the fog factor per pixel: the vertex program in the interpreter on
 *     a triangle's vertices under a rotated modelview and a frustum, its
 *     outputs interpolated perspective-correctly to fragments inside, the
 *     pixel program on them, against GL 1.1's formulas (LINEAR (e - z) /
 *     (e - s), EXP e^-(d z), EXP2 e^-(d z)^2, clamped; C = f Cr + (1 - f)
 *     Cf, alpha unchanged) with z = |z_eye| of the fragment's own eye
 *     position, computed here from the matrices gl/ reports; under an
 *     orthographic projection with a triangle across the eye plane (|z|
 *     per fragment); with two texture units before the fog; start == end;
 *   - what a draw sends: the programs' keys with fog and without;
 *   - GL_NV_fog_distance (pending, GL_OPT_EXT_TEST): its state, its
 *     errors, the factor per pixel in each of its three modes, and its
 *     enums refused while caps.c does not report it;
 *   - GL 1.4's fog coordinate (3.10; GL_EXT_fog_coord pending under
 *     GL_OPT_EXT_TEST): GL_FOG_COORDINATE_SOURCE's state, forms, errors and
 *     its refusal while not in force; the keys; the factor per pixel from
 *     the vertices' fog coordinates interpolated as they are (negative
 *     ones, one crossing 0), whatever GL_NV_fog_distance's mode, under a
 *     frustum (perspective-correct) and an orthographic projection. */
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

/* ------------------------------------------------------------ the state */

static void fog_state(void)
{
    GLint iv[4];
    GLfloat fv[4];
    static const GLfloat col[4] = { 0.25f, -0.5f, 1.5f, 0.75f };
    static const GLint icol[4] = { 2147483647, 0, -2147483647 - 1, 1073741823 };
    G(GetIntegerv)(GL_FOG_MODE, iv); CHECK(iv[0] == GL_EXP);
    G(GetFloatv)(GL_FOG_DENSITY, fv); CHECK(fv[0] == 1.0f);
    G(GetFloatv)(GL_FOG_START, fv); CHECK(fv[0] == 0.0f);
    G(GetFloatv)(GL_FOG_END, fv); CHECK(fv[0] == 1.0f);
    G(GetFloatv)(GL_FOG_INDEX, fv); CHECK(fv[0] == 0.0f);
    G(GetFloatv)(GL_FOG_COLOR, fv); CHECK(fv[0] == 0.0f && fv[1] == 0.0f && fv[2] == 0.0f && fv[3] == 0.0f);
    G(GetIntegerv)(GL_FOG_HINT, iv); CHECK(iv[0] == GL_DONT_CARE);
    CHECK(!G(IsEnabled)(GL_FOG) && err() == GL_NO_ERROR);
    /* the four forms */
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(GetIntegerv)(GL_FOG_MODE, iv); CHECK(iv[0] == GL_LINEAR);
    G(Fogf)(GL_FOG_MODE, (GLfloat)GL_EXP2);
    G(GetIntegerv)(GL_FOG_MODE, iv); CHECK(iv[0] == GL_EXP2);
    iv[0] = GL_EXP;
    G(Fogiv)(GL_FOG_MODE, iv);
    G(GetIntegerv)(GL_FOG_MODE, iv); CHECK(iv[0] == GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 0.25f);
    G(Fogi)(GL_FOG_START, 3);
    fv[0] = 40.5f;
    G(Fogfv)(GL_FOG_END, fv);
    G(Fogf)(GL_FOG_INDEX, 7.0f);
    G(GetFloatv)(GL_FOG_DENSITY, fv); CHECK(fv[0] == 0.25f);
    G(GetFloatv)(GL_FOG_START, fv); CHECK(fv[0] == 3.0f);
    G(GetFloatv)(GL_FOG_END, fv); CHECK(fv[0] == 40.5f);
    G(GetFloatv)(GL_FOG_INDEX, fv); CHECK(fv[0] == 7.0f);
    G(Fogf)(GL_FOG_START, -2.5f);       /* any start and end, also below 0 */
    G(GetFloatv)(GL_FOG_START, fv); CHECK(fv[0] == -2.5f);
    G(Fogfv)(GL_FOG_COLOR, col);         /* clamped to [0, 1] as it is kept */
    G(GetFloatv)(GL_FOG_COLOR, fv); CHECK(fv[0] == 0.25f && fv[1] == 0.0f && fv[2] == 1.0f && fv[3] == 0.75f);
    G(Fogiv)(GL_FOG_COLOR, icol);        /* integers onto [-1, 1] (table 2.6), then clamped */
    G(GetFloatv)(GL_FOG_COLOR, fv);
    CHECK(fv[0] == 1.0f && fabsf(fv[1]) < 1e-6f && fv[2] == 0.0f && fabsf(fv[3] - 0.5f) < 1e-6f);
    CHECK(err() == GL_NO_ERROR);
    /* errors leave the state alone */
    G(Fogi)(GL_FOG_MODE, GL_NEAREST); CHECK(err() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_FOG_MODE, iv); CHECK(iv[0] == GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, -0.5f); CHECK(err() == GL_INVALID_VALUE);
    G(GetFloatv)(GL_FOG_DENSITY, fv); CHECK(fv[0] == 0.25f);
    G(Fogf)(GL_FOG_COLOR, 1.0f); CHECK(err() == GL_INVALID_ENUM);   /* a vector: the v forms only */
    G(Fogi)(GL_FOG_COLOR, 1); CHECK(err() == GL_INVALID_ENUM);
    G(Fogf)(0x1234, 1.0f); CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(Fogf)(GL_FOG_START, 9.0f);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(GetFloatv)(GL_FOG_START, fv); CHECK(fv[0] == -2.5f);
    /* GL_FOG: an enable gl/ draws (no "not implemented" line) */
    {
        u32 lines = F.lines;
        G(Enable)(GL_FOG);
        CHECK(G(IsEnabled)(GL_FOG) && F.lines == lines && err() == GL_NO_ERROR);
        G(GetBooleanv)(GL_FOG, (GLboolean *)iv); CHECK(((GLboolean *)iv)[0] == GL_TRUE);
        G(Disable)(GL_FOG);
        CHECK(!G(IsEnabled)(GL_FOG));
    }
    /* back to table 6.8 */
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 1.0f);
    G(Fogf)(GL_FOG_START, 0.0f);
    G(Fogf)(GL_FOG_END, 1.0f);
    G(Fogf)(GL_FOG_INDEX, 0.0f);
    fv[0] = fv[1] = fv[2] = fv[3] = 0.0f;
    G(Fogfv)(GL_FOG_COLOR, fv);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the keys */

static void fog_keys(void)
{
    static const GLenum modes[3] = { GL_LINEAR, GL_EXP, GL_EXP2 };
    static const u32 ps[3] = { FFPS_FOG_LINEAR, FFPS_FOG_EXP, FFPS_FOG_EXP2 };
    struct ffvs_key vk;
    struct ffps_key pk;
    u32 i;
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.fog == FFVS_FOG_NONE && vk.fog_eye == 0 && pk.fog == FFPS_FOG_NONE && pk.fog_abs == 0);
    G(Enable)(GL_FOG);
    for (i = 0; i < 3; i++) {
        G(Fogi)(GL_FOG_MODE, (GLint)modes[i]);
        gl_ffmap_keys(C, &vk, &pk);
        CHECKF(vk.fog == FFVS_FOG_DEPTH && vk.fog_eye == FFVS_FOGEYE_Z && pk.fog == ps[i] && pk.fog_abs == 1 &&
               pk.fog_pos == 0, "mode %x: vs fog %u eye %u, ps fog %u abs %u", modes[i], vk.fog, vk.fog_eye, pk.fog,
               pk.fog_abs);
    }
    /* GL_NV_fog_distance's other modes through the same mapping (its
     * glFog parameter waits for the extension: test_gl_fogdist) */
    C->st.fog_dist = GL_EYE_PLANE;
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.fog_eye == FFVS_FOGEYE_Z && pk.fog_abs == 0);
    C->st.fog_dist = GL_EYE_RADIAL_NV;
    gl_ffmap_keys(C, &vk, &pk);
    CHECK(vk.fog_eye == FFVS_FOGEYE_RADIAL && pk.fog_abs == 0);
    C->st.fog_dist = GL_EYE_PLANE_ABSOLUTE_NV;
    G(Disable)(GL_FOG);
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ the factor per pixel */

/* GL 1.1 3.10, written from the specification (start == end: gl/'s and
 * Mesa's choice, f = 0) */
static double ref_f(GLenum mode, double z, double s, double e, double d)
{
    double f;
    if (mode == GL_LINEAR) f = e != s ? (e - z) / (e - s) : 0.0;
    else if (mode == GL_EXP) f = exp(-d * z);
    else f = exp(-(d * z) * (d * z));
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

struct pp {
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs, ps;
    GLfloat vc[256][4], pc[16][4];
};

static int pp_build(struct pp *p)
{
    struct sh_diag d;
    gl_ffmap_keys(C, &p->vk, &p->pk);
    if (sh_build_ffvs(&p->vk, &p->vs, &d) != SH_OK) {
        CHECKF(0, "ffvs: %s", d.msg);
        return 1;
    }
    if (sh_build_ffps(&p->pk, &p->ps, &d) != SH_OK) {
        CHECKF(0, "ffps: %s", d.msg);
        ir_module_fini(&p->vs);
        return 1;
    }
    gl_ffmap_vs_constants(C, p->vc, 256);
    gl_ffmap_ps_constants(C, p->pc, 16);
    return 0;
}

static void pp_free(struct pp *p)
{
    ir_module_fini(&p->vs);
    ir_module_fini(&p->ps);
}

/* a vertex's outputs: clip position, colour, fog, the two coordinates */
struct vo { float pos[4], col[4], fog, tc[2][4]; };

static float vs_fogcoord;               /* the vertex's fog coordinate run_vs gives the program (GL 1.4) */

static int run_vs(struct pp *p, const double o[3], const float col[4], struct vo *out)
{
    struct sh_interp_io io;
    struct sh_diag d;
    u32 i;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])p->vc;
    io.nfconst = 256;
    for (i = 0; i < p->vs.ninput; i++) {
        const struct ir_io *s = &p->vs.inputs[i];
        if (s->usage == IR_SEM_POSITION) {
            io.inputs[i][0] = (float)o[0]; io.inputs[i][1] = (float)o[1]; io.inputs[i][2] = (float)o[2];
            io.inputs[i][3] = 1.0f;
        } else if (s->usage == IR_SEM_COLOR) {
            memcpy(io.inputs[i], col, 16);
        } else if (s->usage == IR_SEM_TEXCOORD) {
            io.inputs[i][0] = io.inputs[i][1] = 0.5f;
            io.inputs[i][3] = 1.0f;
        } else if (s->usage == IR_SEM_FOG) {
            io.inputs[i][0] = vs_fogcoord;
            io.inputs[i][3] = 1.0f;
        }
    }
    if (sh_interp_run(&p->vs, &io, &d) != SH_OK) {
        CHECKF(0, "vs: %s", d.msg);
        return 1;
    }
    memset(out, 0, sizeof *out);
    for (i = 0; i < p->vs.noutput; i++) {
        const struct ir_io *s = &p->vs.outputs[i];
        if (s->usage == IR_SEM_POSITION) memcpy(out->pos, io.outputs[i], 16);
        else if (s->usage == IR_SEM_COLOR && s->usage_index == 0) memcpy(out->col, io.outputs[i], 16);
        else if (s->usage == IR_SEM_FOG) out->fog = io.outputs[i][0];
        else if (s->usage == IR_SEM_TEXCOORD && s->usage_index < 2) memcpy(out->tc[s->usage_index], io.outputs[i], 16);
    }
    return 0;
}

static int run_ps(struct pp *p, const struct vo *in, const struct sh_texture *tex0, const struct sh_texture *tex1,
                  float out[4])
{
    struct sh_interp_io io;
    struct sh_diag d;
    u32 i;
    s32 oc;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])p->pc;
    io.nfconst = 16;
    io.tex[0] = tex0;
    io.tex[1] = tex1;
    for (i = 0; i < p->ps.ninput; i++) {
        const struct ir_io *s = &p->ps.inputs[i];
        if (s->usage == IR_SEM_COLOR && s->usage_index == 0) memcpy(io.inputs[i], in->col, 16);
        else if (s->usage == IR_SEM_FOG) io.inputs[i][0] = in->fog;
        else if (s->usage == IR_SEM_TEXCOORD && s->usage_index < 2) memcpy(io.inputs[i], in->tc[s->usage_index], 16);
    }
    if (sh_interp_run(&p->ps, &io, &d) != SH_OK || (oc = ir_find_output(&p->ps, IR_SEM_COLOR, 0)) < 0) {
        CHECKF(0, "ps: %s", d.msg);
        return 1;
    }
    memcpy(out, io.outputs[oc], 16);
    return 0;
}

static void eye_of(const double *mv, const double o[3], double e[4])
{
    u32 r;
    for (r = 0; r < 4; r++) e[r] = mv[r] * o[0] + mv[4 + r] * o[1] + mv[8 + r] * o[2] + mv[12 + r];
}

static u32 nfrag;
static int tri_fog_signed;              /* the reference takes z_eye as it is (GL_EYE_PLANE) */

/* triangle (ov) under the current matrices: fragments at barycentric
 * points (screen space), their inputs interpolated with the clip w's as
 * the rasteriser does, the pixel program against GL's fog of the
 * fragment's eye position; `env`: the colour before the fog from the
 * fragment's colour (two units), NULL: the colour itself */
static void tri_fog(const char *what, const double (*ov)[3], GLenum mode, double s, double e, double dens, int radial,
                    const struct sh_texture *t0, const struct sh_texture *t1,
                    void (*env)(const float *in, double *out))
{
    static const float cols[3][4] = { { 1.0f, 0.2f, 0.4f, 0.5f }, { 0.1f, 0.9f, 0.3f, 1.0f }, { 0.6f, 0.5f, 1.0f, 0.25f } };
    struct pp p;
    struct vo v[3];
    double mv[16], eye[3][4];
    GLfloat f[16];
    u32 i, a, b, bad = 0, n = 0;
    if (pp_build(&p)) return;
    G(GetFloatv)(GL_MODELVIEW_MATRIX, f);
    for (i = 0; i < 16; i++) mv[i] = f[i];
    for (i = 0; i < 3; i++) {
        eye_of(mv, ov[i], eye[i]);
        if (run_vs(&p, ov[i], cols[i], &v[i])) { pp_free(&p); return; }
    }
    for (a = 0; a <= 8; a++)
        for (b = 0; a + b <= 8; b++) {
            double l[3], w[3], sw = 0, ez[3] = { 0, 0, 0 }, z, fr, cr[4], want[4];
            struct vo in;
            float got[4];
            u32 k, j;
            l[0] = a / 8.0; l[1] = b / 8.0; l[2] = 1 - l[0] - l[1];
            for (k = 0; k < 3; k++) { w[k] = l[k] / v[k].pos[3]; sw += w[k]; }
            for (k = 0; k < 3; k++) w[k] /= sw;             /* perspective-correct weights */
            memset(&in, 0, sizeof in);
            for (k = 0; k < 3; k++) {
                in.fog += (float)(w[k] * v[k].fog);
                for (j = 0; j < 4; j++) {
                    in.col[j] += (float)(w[k] * v[k].col[j]);
                    in.tc[0][j] += (float)(w[k] * v[k].tc[0][j]);
                    in.tc[1][j] += (float)(w[k] * v[k].tc[1][j]);
                }
                for (j = 0; j < 3; j++) ez[j] += w[k] * eye[k][j];
            }
            if (run_ps(&p, &in, t0, t1, got)) { pp_free(&p); return; }
            /* GL: the fragment's eye distance (|z_eye|; the radial one per
             * vertex and interpolated, as GL_NV_fog_distance allows) */
            if (radial) {
                z = 0;
                for (k = 0; k < 3; k++) z += w[k] * sqrt(eye[k][0] * eye[k][0] + eye[k][1] * eye[k][1] + eye[k][2] * eye[k][2]);
            } else {
                z = tri_fog_signed ? ez[2] : fabs(ez[2]);
            }
            fr = ref_f(mode, z, s, e, dens);
            if (env) env(in.col, cr);
            else for (k = 0; k < 4; k++) cr[k] = in.col[k];
            for (k = 0; k < 3; k++) want[k] = fr * cr[k] + (1 - fr) * C->st.fog_color[k];
            want[3] = cr[3];
            for (k = 0; k < 4; k++)
                if (fabs(got[k] - want[k]) > 2e-4) {
                    if (bad++ < 3)
                        fprintf(stderr, "  %s: mode %x at (%u, %u)/8: z %.4f f %.4f, component %u is %.5f, GL says %.5f\n",
                                what, mode, a, b, z, fr, k, got[k], want[k]);
                }
            n++;
        }
    CHECKF(bad == 0, "%s: mode %x: %u of %u fragments off", what, mode, bad, n);
    nfrag += n;
    pp_free(&p);
}

/* two units before the fog: unit 0 MODULATE with an RGBA texel, unit 1
 * ADD (GL_EXT_texture_env_add) with an RGB one (table 3.11 twice) */
static const float tx0[4] = { 0.5f, 0.75f, 1.0f, 0.5f }, tx1[4] = { 0.25f, 0.0f, 0.125f, 1.0f };
static void env2(const float *in, double *o)
{
    u32 k;
    for (k = 0; k < 4; k++) o[k] = in[k] * tx0[k];
    for (k = 0; k < 3; k++) { o[k] += tx1[k]; if (o[k] > 1) o[k] = 1; }
}

static void fog_pixels(void)
{
    static const GLenum modes[3] = { GL_LINEAR, GL_EXP, GL_EXP2 };
    /* a floor from 1.5 to 40 units ahead, and a wall at the side */
    static const double floor_[2][3][3] = { { { -6, -2, -1.5 }, { 6, -2, -1.5 }, { 6, -2, -40 } },
                                            { { -3, -3, -4 }, { -3, 4, -25 }, { -3, 4, -4 } } };
    /* across the eye plane under glOrtho(-4, 4, -3, 3, -10, 10) */
    static const double across[3][3] = { { -3, -2, 3 }, { 3, -2, -3 }, { 0, 2.5, -1 } };
    static const GLfloat fc[4] = { 0.25f, 0.5f, 0.75f, 0.0f };
    struct sh_texture t0, t1;
    u32 i, j;
    G(Disable)(GL_DITHER);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Frustum)(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Rotatef)(12.0f, 0.3f, 1.0f, 0.1f);
    G(Translatef)(0.5f, -0.25f, -1.0f);
    G(Enable)(GL_FOG);
    G(Fogfv)(GL_FOG_COLOR, fc);
    G(Fogf)(GL_FOG_START, 2.0f);
    G(Fogf)(GL_FOG_END, 30.0f);
    for (i = 0; i < 3; i++) {
        G(Fogi)(GL_FOG_MODE, (GLint)modes[i]);
        G(Fogf)(GL_FOG_DENSITY, modes[i] == GL_EXP ? 0.12f : 0.06f);
        for (j = 0; j < 2; j++)
            tri_fog(j ? "a wall" : "a floor", floor_[j], modes[i], 2.0, 30.0, modes[i] == GL_EXP ? 0.12 : 0.06, 0, NULL,
                    NULL, NULL);
    }
    CHECK(err() == GL_NO_ERROR);
    /* GL_NV_fog_distance's radial mode, set directly (its glFog waits for the extension) */
    C->st.fog_dist = GL_EYE_RADIAL_NV;
    C->dirty |= GL_D_PROG;
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    tri_fog("a floor, radial", floor_[0], GL_LINEAR, 2.0, 30.0, 0.06, 1, NULL, NULL, NULL);
    C->st.fog_dist = GL_EYE_PLANE_ABSOLUTE_NV;
    /* two texture units, then the fog (3.10: after texturing) */
    memset(&t0, 0, sizeof t0);
    t0.target = IR_TEX_2D; t0.width = t0.height = t0.depth = 1; t0.texels = tx0;
    t1 = t0;
    t1.texels = tx1;
    C->unit_on[0] = C->unit_on[1] = 1;
    C->unit_base[0] = GL_BASE_RGBA;
    C->unit_base[1] = GL_BASE_RGB;
    C->env_mode[0] = GL_MODULATE;
    C->env_mode[1] = GL_ADD;
    for (i = 0; i < 3; i++) {
        G(Fogi)(GL_FOG_MODE, (GLint)modes[i]);
        G(Fogf)(GL_FOG_DENSITY, 0.1f);
        tri_fog("two units", floor_[0], modes[i], 2.0, 30.0, 0.1, 0, &t0, &t1, env2);
    }
    {
        struct ffvs_key vk;
        struct ffps_key pk;
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(pk.nstages == 2 && pk.st[0].tex && pk.st[1].tex && pk.fog == FFPS_FOG_EXP2 && vk.tc_out_mask == 3);
    }
    C->unit_on[0] = C->unit_on[1] = 0;
    C->env_mode[1] = GL_MODULATE;
    /* start == end: everything fogged */
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(Fogf)(GL_FOG_START, 5.0f);
    G(Fogf)(GL_FOG_END, 5.0f);
    tri_fog("start == end", floor_[0], GL_LINEAR, 5.0, 5.0, 0.1, 0, NULL, NULL, NULL);
    /* density 0: no fog */
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 0.0f);
    tri_fog("density 0", floor_[0], GL_EXP, 5.0, 5.0, 0.0, 0, NULL, NULL, NULL);
    /* across the eye plane, orthographic: |z_eye| of each fragment, not
     * the interpolation of the vertices' |z| (3, 3, 1 there) */
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Ortho)(-4.0, 4.0, -3.0, 3.0, -10.0, 10.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Fogf)(GL_FOG_DENSITY, 0.8f);
    for (i = 0; i < 3; i++) {
        G(Fogi)(GL_FOG_MODE, (GLint)modes[i]);
        G(Fogf)(GL_FOG_START, 0.0f);
        G(Fogf)(GL_FOG_END, 3.5f);
        tri_fog("across the eye plane", across, modes[i], 0.0, 3.5, 0.8, 0, NULL, NULL, NULL);
    }
    G(Disable)(GL_FOG);
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 1.0f);
    G(Fogf)(GL_FOG_START, 0.0f);
    G(Fogf)(GL_FOG_END, 1.0f);
    G(LoadIdentity)();
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ GL_NV_fog_distance */

/* the extension's state through glFog and glGet (pending: GL_OPT_EXT_TEST)
 * and the factor per pixel in each of its modes */
static void fog_dist(void)
{
    static const GLenum modes[3] = { GL_EYE_RADIAL_NV, GL_EYE_PLANE, GL_EYE_PLANE_ABSOLUTE_NV };
    static const double floor_[3][3] = { { -6, -2, -1.5 }, { 6, -2, -1.5 }, { 6, -2, -40 } };
    static const double across[3][3] = { { -3, -2, 3 }, { 3, -2, -3 }, { 0, 2.5, -1 } };
    GLint iv[1];
    u32 i;
    G(GetIntegerv)(GL_FOG_DISTANCE_MODE_NV, iv);
    CHECK(err() == GL_NO_ERROR && iv[0] == GL_EYE_PLANE_ABSOLUTE_NV);
    for (i = 0; i < 3; i++) {
        struct ffvs_key vk;
        struct ffps_key pk;
        G(Fogi)(GL_FOG_DISTANCE_MODE_NV, (GLint)modes[i]);
        G(GetIntegerv)(GL_FOG_DISTANCE_MODE_NV, iv);
        CHECK(err() == GL_NO_ERROR && iv[0] == (GLint)modes[i]);
        G(Enable)(GL_FOG);
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(vk.fog_eye == (i == 0 ? FFVS_FOGEYE_RADIAL : FFVS_FOGEYE_Z) && pk.fog_abs == (i == 2));
        G(Disable)(GL_FOG);
    }
    G(Fogf)(GL_FOG_DISTANCE_MODE_NV, (GLfloat)GL_EYE_RADIAL_NV);
    G(GetIntegerv)(GL_FOG_DISTANCE_MODE_NV, iv);
    CHECK(iv[0] == GL_EYE_RADIAL_NV);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_LINEAR); CHECK(err() == GL_INVALID_ENUM);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, 0x2400 /* GL_EYE_LINEAR */); CHECK(err() == GL_INVALID_ENUM);
    G(GetIntegerv)(GL_FOG_DISTANCE_MODE_NV, iv);
    CHECK(iv[0] == GL_EYE_RADIAL_NV);
    /* the factor: radial on the floor, the signed plane (in front of the
     * eye z < 0: no fog for LINEAR from 2 and for EXP), across the eye
     * plane (signed z: fog only behind the eye) */
    G(Disable)(GL_DITHER);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Frustum)(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Rotatef)(-20.0f, 0.0f, 1.0f, 0.0f);
    G(Enable)(GL_FOG);
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(Fogf)(GL_FOG_START, 2.0f);
    G(Fogf)(GL_FOG_END, 30.0f);
    tri_fog("radial (glFog)", floor_, GL_LINEAR, 2.0, 30.0, 1.0, 1, NULL, NULL, NULL);
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE);
    tri_fog_signed = 1;
    tri_fog("eye plane, signed", floor_, GL_LINEAR, 2.0, 30.0, 1.0, 0, NULL, NULL, NULL);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Ortho)(-4.0, 4.0, -3.0, 3.0, -10.0, 10.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Fogi)(GL_FOG_MODE, GL_EXP);     /* EXP: e^-(d z) of a signed z is no fog in front, fog behind */
    G(Fogf)(GL_FOG_DENSITY, 0.8f);
    tri_fog("eye plane, signed, across", across, GL_EXP, 2.0, 30.0, 0.8, 0, NULL, NULL, NULL);
    tri_fog_signed = 0;
    G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_PLANE_ABSOLUTE_NV);
    G(Disable)(GL_FOG);
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 1.0f);
    G(Fogf)(GL_FOG_START, 0.0f);
    G(Fogf)(GL_FOG_END, 1.0f);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ GL 1.4's fog coordinate */

/* triangle ov with fog coordinates fcv under the current matrices: the
 * pixel program on the fragments' interpolated inputs against GL's fog of
 * the interpolated coordinate as it is (3.10) */
static void tri_fogcoord(const char *what, const double (*ov)[3], const double *fcv, GLenum mode, double s, double e,
                         double dens)
{
    static const float col[4] = { 0.9f, 0.3f, 0.6f, 0.75f };
    struct pp p;
    struct vo v[3];
    u32 i, a, b, bad = 0, n = 0;
    if (pp_build(&p)) return;
    CHECKF(p.vk.fog == FFVS_FOG_DEPTH && p.vk.fog_eye == FFVS_FOGEYE_COORD && p.pk.fog_abs == 0 &&
           ir_find_input(&p.vs, IR_SEM_FOG, 0) >= 0, "%s: the keys", what);
    for (i = 0; i < 3; i++) {
        vs_fogcoord = (float)fcv[i];
        if (run_vs(&p, ov[i], col, &v[i])) { pp_free(&p); return; }
        CHECKF(v[i].fog == (float)fcv[i], "%s: FOG0 of vertex %u: %f", what, i, v[i].fog);
    }
    vs_fogcoord = 0;
    for (a = 0; a <= 8; a++)
        for (b = 0; a + b <= 8; b++) {
            double l[3], w[3], sw = 0, c = 0, fr, want[4];
            struct vo in;
            float got[4];
            u32 k;
            l[0] = a / 8.0; l[1] = b / 8.0; l[2] = 1 - l[0] - l[1];
            for (k = 0; k < 3; k++) { w[k] = l[k] / v[k].pos[3]; sw += w[k]; }
            for (k = 0; k < 3; k++) w[k] /= sw;
            memset(&in, 0, sizeof in);
            for (k = 0; k < 3; k++) {
                in.fog += (float)(w[k] * v[k].fog);
                c += w[k] * fcv[k];
            }
            memcpy(in.col, v[0].col, sizeof in.col);
            if (run_ps(&p, &in, NULL, NULL, got)) { pp_free(&p); return; }
            fr = ref_f(mode, c, s, e, dens);
            for (k = 0; k < 3; k++) want[k] = fr * in.col[k] + (1 - fr) * C->st.fog_color[k];
            want[3] = in.col[3];
            for (k = 0; k < 4; k++)
                if (fabs(got[k] - want[k]) > 2e-4) {
                    if (bad++ < 3)
                        fprintf(stderr, "  %s: mode %x at (%u, %u)/8: c %.4f f %.4f, component %u is %.5f, GL says %.5f\n",
                                what, mode, a, b, c, fr, k, got[k], want[k]);
                }
            n++;
        }
    CHECKF(bad == 0, "%s: mode %x: %u of %u fragments off", what, mode, bad, n);
    nfrag += n;
    pp_free(&p);
}

static void fog_coord(void)
{
    static const GLenum modes[3] = { GL_LINEAR, GL_EXP, GL_EXP2 };
    static const double tri[3][3] = { { -6, -2, -1.5 }, { 6, -2, -1.5 }, { 6, -2, -40 } };
    static const double fc[4][3] = { { 1.0, 12.0, 30.0 }, { -8.0, 2.5, 6.0 }, { -3.0, -0.5, -9.0 }, { 40.0, 0.0, 4.0 } };
    static const GLfloat fcol[4] = { 0.25f, 0.5f, 0.75f, 0.0f };
    GLint iv[2];
    GLfloat fv[2];
    u32 i, j;
    /* the state (1.4 table 6.9): GL_FRAGMENT_DEPTH at first, the four forms, glGet */
    G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
    CHECK(err() == GL_NO_ERROR && iv[0] == GL_FRAGMENT_DEPTH);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
    CHECK(iv[0] == GL_FOG_COORDINATE);
    G(Fogf)(GL_FOG_COORDINATE_SOURCE, (GLfloat)GL_FRAGMENT_DEPTH);
    G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
    CHECK(iv[0] == GL_FRAGMENT_DEPTH);
    iv[0] = GL_FOG_COORDINATE;
    G(Fogiv)(GL_FOG_COORDINATE_SOURCE, iv);
    G(GetFloatv)(GL_FOG_COORDINATE_SOURCE, fv);
    CHECK(fv[0] == (GLfloat)GL_FOG_COORDINATE);
    fv[0] = (GLfloat)GL_FRAGMENT_DEPTH;
    G(Fogfv)(GL_FOG_COORDINATE_SOURCE, fv);
    G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
    CHECK(err() == GL_NO_ERROR && iv[0] == GL_FRAGMENT_DEPTH);
    /* other values, inside glBegin: refused, the state kept */
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_EYE_PLANE);
    CHECK(err() == GL_INVALID_ENUM);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, 0);
    CHECK(err() == GL_INVALID_ENUM);
    G(Begin)(GL_POINTS);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    G(End)();
    CHECK(err() == GL_INVALID_OPERATION);
    G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
    CHECK(iv[0] == GL_FRAGMENT_DEPTH);
    /* the factor per pixel: a floor's fog coordinates, increasing, negative
     * ones, crossing 0, beyond the end; a frustum, the source set */
    G(Disable)(GL_DITHER);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Frustum)(-1.0, 1.0, -0.75, 0.75, 1.0, 60.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(LoadIdentity)();
    G(Enable)(GL_FOG);
    G(Fogfv)(GL_FOG_COLOR, fcol);
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
    for (i = 0; i < 3; i++) {
        G(Fogi)(GL_FOG_MODE, (GLint)modes[i]);
        G(Fogf)(GL_FOG_START, i == 0 ? -10.0f : 2.0f);    /* LINEAR from -10: negative coordinates fog less */
        G(Fogf)(GL_FOG_END, 30.0f);
        G(Fogf)(GL_FOG_DENSITY, modes[i] == GL_EXP ? 0.12f : 0.06f);
        for (j = 0; j < 4; j++)
            tri_fogcoord("the fog coordinate", tri, fc[j], modes[i], i == 0 ? -10.0 : 2.0, 30.0,
                         modes[i] == GL_EXP ? 0.12 : 0.06);
    }
    /* GL_NV_fog_distance's mode plays no part (the fragment depth's) */
    C->st.fog_dist = GL_EYE_RADIAL_NV;
    C->dirty |= GL_D_PROG;
    tri_fogcoord("the fog coordinate, radial distance mode", tri, fc[1], GL_EXP2, 2.0, 30.0, 0.06);
    C->st.fog_dist = GL_EYE_PLANE;
    tri_fogcoord("the fog coordinate, plane distance mode", tri, fc[2], GL_EXP2, 2.0, 30.0, 0.06);
    C->st.fog_dist = GL_EYE_PLANE_ABSOLUTE_NV;
    /* orthographic: the same */
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(Ortho)(-8.0, 8.0, -6.0, 6.0, -50.0, 50.0);
    G(MatrixMode)(GL_MODELVIEW);
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(Fogf)(GL_FOG_START, -10.0f);
    tri_fogcoord("the fog coordinate, orthographic", tri, fc[1], GL_LINEAR, -10.0, 30.0, 0.06);
    {
        struct ffvs_key vk;
        struct ffps_key pk;
        G(Disable)(GL_FOG);
        gl_ffmap_keys(C, &vk, &pk);
        CHECK(vk.fog == FFVS_FOG_NONE && vk.fog_eye == 0 && pk.fog == FFPS_FOG_NONE);   /* fog off: nothing */
    }
    G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
    G(Fogi)(GL_FOG_MODE, GL_EXP);
    G(Fogf)(GL_FOG_DENSITY, 1.0f);
    G(Fogf)(GL_FOG_START, 0.0f);
    G(Fogf)(GL_FOG_END, 1.0f);
    G(MatrixMode)(GL_PROJECTION);
    G(LoadIdentity)();
    G(MatrixMode)(GL_MODELVIEW);
    CHECK(err() == GL_NO_ERROR);
}

/* ------------------------------------------------------------ a draw */

static void fog_draw(void)
{
    const struct ffps_key *pk;
    const struct ffvs_key *vk;
    G(Enable)(GL_FOG);
    G(Fogi)(GL_FOG_MODE, GL_LINEAR);
    G(Begin)(GL_TRIANGLES);
    G(Vertex3f)(0, 0, -0.5f);
    G(Vertex3f)(1, 0, -0.5f);
    G(Vertex3f)(1, 1, -0.5f);
    G(End)();
    G(Flush)();
    CHECK(err() == GL_NO_ERROR && gl_scr.fp && gl_scr.vp);
    pk = (const struct ffps_key *)gl_scr.fp->key;
    vk = (const struct ffvs_key *)gl_scr.vp->key;
    CHECK(pk->fog == FFPS_FOG_LINEAR && pk->fog_abs == 1 && vk->fog == FFVS_FOG_DEPTH && vk->fog_eye == FFVS_FOGEYE_Z);
    G(Disable)(GL_FOG);
    G(Begin)(GL_TRIANGLES);
    G(Vertex3f)(0, 0, -0.5f);
    G(Vertex3f)(1, 0, -0.5f);
    G(Vertex3f)(1, 1, -0.5f);
    G(End)();
    G(Flush)();
    pk = (const struct ffps_key *)gl_scr.fp->key;
    vk = (const struct ffvs_key *)gl_scr.vp->key;
    CHECK(pk->fog == FFPS_FOG_NONE && vk->fog == FFVS_FOG_NONE && err() == GL_NO_ERROR);
    G(Fogi)(GL_FOG_MODE, GL_EXP);
}

int main(void)
{
    GLint iv[1] = { 9 };
    setup_opts = 0;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    fog_state();
    fog_keys();
    fog_pixels();
    fog_draw();
    /* GL 1.4's fog source only while its row or version is in force (none at 1.3: refused) */
    {
        int fcd = gl_has_fogcoord();
        iv[0] = 9;
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
        CHECK(err() == (fcd ? GL_NO_ERROR : GL_INVALID_ENUM));
        G(GetIntegerv)(GL_FOG_COORDINATE_SOURCE, iv);
        CHECK(fcd ? err() == GL_NO_ERROR && iv[0] == GL_FOG_COORDINATE : err() == GL_INVALID_ENUM && iv[0] == 9);
        G(Fogi)(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
        (void)err();
        iv[0] = 9;
    }
    /* GL_NV_fog_distance's enums only while caps.c reports it (rule 1) */
    {
        int nv = gl_caps_has_ext("GL_NV_fog_distance");
        G(Fogi)(GL_FOG_DISTANCE_MODE_NV, GL_EYE_RADIAL_NV);
        CHECK(err() == (nv ? GL_NO_ERROR : GL_INVALID_ENUM));
        G(GetIntegerv)(GL_FOG_DISTANCE_MODE_NV, iv);
        CHECK(nv ? err() == GL_NO_ERROR && iv[0] == GL_EYE_RADIAL_NV : err() == GL_INVALID_ENUM && iv[0] == 9);
    }
    CHECK(F.bad_headers == 0);
    teardown();
    /* the pending extension (GL_OPT_EXT_TEST, as gl-gpu runs it) */
    setup_opts = GL_OPT_EXT_TEST;
    CHECK(setup(32, 32, GL_DRV_COLOR_BGRA8, 24, 8) == 0);
    fog_dist();
    fog_coord();
    CHECK(F.bad_headers == 0);
    teardown();
    printf("test_gl_fog: %u fragments against GL 1.1's fog, GL_NV_fog_distance's and GL 1.4's fog coordinate\n", nfrag);
    return done("test_gl_fog");
}
