/* SPDX-License-Identifier: MIT */
/*
 * test_ff.c - fixed-function generators against an independent reference.
 *
 * Three layers:
 *   1. ref_vs() / ref_ps(): the D3D fixed-function equations written out
 *      in plain C straight from the D3D9 SDK formulas (lighting, fog,
 *      texture coordinate processing, texture stage ops), working on the
 *      raw D3D state (struct ff_d3d_state + the D3D-level scene below), NOT
 *      on keys or constants. Where the documentation is silent the choice
 *      is the one Windows makes according to the results recorded in Wine's
 *      d3d9 visual tests (shader/frontend/design.md lists each).
 *   2. The path under test: ff_build_keys -> sh_build_ffvs/ffps -> IR,
 *      constants filled from the scene the way the HAL will (fill_consts,
 *      the ffconst.h contract), run in the CPU interpreter, VS outputs
 *      linked to PS inputs by semantic.
 *   3. Windows results recorded in Wine's dlls/d3d9/tests/visual.c (the
 *      values Windows drivers produce; ported as data, test code written
 *      here): test_specular_lighting, test_color_vertex, texop_test,
 *      fixed_function_bumpmap_test, test_fog, test_generated_texcoords,
 *      test_texture_transform_flags.
 * Linux only; uses libm.
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "frontend/keys.h"
#include "frontend/ffconst.h"
#include "frontend/dither.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ================================================================ math */

typedef struct { float m[16]; } mat4;           /* m[r*4+c] = D3D _(r+1)(c+1), row-vector convention */

static mat4 ident(void)
{
    mat4 r;
    memset(&r, 0, sizeof r);
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static mat4 mul(const mat4 *a, const mat4 *b)
{
    mat4 r;
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            double s = 0;
            for (k = 0; k < 4; k++) s += (double)a->m[i * 4 + k] * b->m[k * 4 + j];
            r.m[i * 4 + j] = (float)s;
        }
    return r;
}

static void vm4(const float v[4], const mat4 *M, float o[4])
{
    float t[4];
    int c;
    for (c = 0; c < 4; c++)
        t[c] = v[0] * M->m[c] + v[1] * M->m[4 + c] + v[2] * M->m[8 + c] + v[3] * M->m[12 + c];
    memcpy(o, t, sizeof t);
}

static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float len3(const float *a) { return sqrtf(dot3(a, a)); }
static void norm3(float *a) { float l = len3(a); if (l > 0) { a[0] /= l; a[1] /= l; a[2] /= l; } }
static float sat(float x) { return x > 1.0f ? 1.0f : x > 0.0f ? x : 0.0f; }

/* inverse of the upper 3x3, by cofactors */
static void inv3(const mat4 *M, float inv[3][3])
{
    float a[3][3], det;
    int i, j;
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) a[i][j] = M->m[i * 4 + j];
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
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) inv[i][j] /= det;
}

/* 4x4 inverse by Gauss-Jordan with partial pivoting (double); 0 if singular */
static int inv4(const mat4 *M, mat4 *out)
{
    double a[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 8; j++) a[i][j] = j < 4 ? M->m[i * 4 + j] : (j - 4 == i ? 1.0 : 0.0);
    for (i = 0; i < 4; i++) {
        int piv = i;
        for (k = i + 1; k < 4; k++) if (fabs(a[k][i]) > fabs(a[piv][i])) piv = k;
        if (fabs(a[piv][i]) < 1e-12) return 0;
        if (piv != i) for (j = 0; j < 8; j++) { double t = a[i][j]; a[i][j] = a[piv][j]; a[piv][j] = t; }
        for (j = 7; j >= i; j--) a[i][j] /= a[i][i];
        for (k = 0; k < 4; k++)
            if (k != i) { double f = a[k][i]; for (j = i; j < 8; j++) a[k][j] -= f * a[i][j]; }
    }
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) out->m[i * 4 + j] = (float)a[i][j + 4];
    return 1;
}

/* the normal matrix of ffconst.h: transpose of the upper-left 3x3 of the
 * 4x4 inverse; returned as rows of that inverse: n'_c = sum_r n_r inv[c][r] */
static void normal_rows(const mat4 *wv, float inv[3][3])
{
    mat4 iv;
    int i, j;
    if (!inv4(wv, &iv)) iv = *wv;           /* singular: the matrix itself (Wine) */
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) inv[i][j] = iv.m[i * 4 + j];
}

static void col(float (*c)[4], s32 idx, const mat4 *M, int j)
{
    c[idx][0] = M->m[j]; c[idx][1] = M->m[4 + j]; c[idx][2] = M->m[8 + j]; c[idx][3] = M->m[12 + j];
}

static void set4(float *d, float x, float y, float z, float w) { d[0] = x; d[1] = y; d[2] = z; d[3] = w; }
static void argb(float *d, u32 c)
{
    d[0] = ((c >> 16) & 255) / 255.0f; d[1] = ((c >> 8) & 255) / 255.0f;
    d[2] = (c & 255) / 255.0f; d[3] = ((c >> 24) & 255) / 255.0f;
}

/* ============================================================== scene */

struct light {
    u32 type;
    float diffuse[4], specular[4], ambient[4];
    float pos[3], dir[3];
    float range, falloff, att0, att1, att2, theta, phi;
    float gl_cutoff, gl_exponent;   /* OpenGL's spot (radians, exponent), with glv.light FFVS_GLL_MODEL */
};

#define NPAL 256                /* world matrices; fill_consts uploads the first npal */
struct scene {
    struct ff_d3d_state s;
    mat4 world[NPAL], view, proj, tex[8];
    struct light lights[8];
    float mat_diffuse[4], mat_ambient[4], mat_specular[4], mat_emissive[4], power;
    float ambient[4];
    float fog_start, fog_end, fog_density, fog_color[4];
    float point_size, point_min, point_max, ps_a, ps_b, ps_c;
    float vp_x, vp_y, vp_w, vp_h;
    float tween;
    float tfactor[4], tss_const[8][4];
    float ckey[2][4];           /* colour key range of stage 0's texture (lo, hi), with s.tex_ckey */
    float bumpmat[8][4], lscale[8], loffset[8];
    float clipplane[8][4];      /* user clip planes in view space (the HAL transforms them) */
    float zmin, zmax;           /* the viewport's depth range (table fog behind an application VS) */
    u32 fog_distance;           /* OpenGL's eye-space fog distance (keys.h ff_fog_distance, FF_FOGDIST_*) */
    struct ff_gl_vertex glv;    /* OpenGL's vertex rules (keys.h ff_gl_vertex); zero for Direct3D */
    float gl_plane[8][4][4];    /* OpenGL's texgen planes (FFVS_C_TEXGEN; with glv.texgen, npal 1) */
    struct sh_texture texture[8];
    u32 npal;
    float a2c_dx, a2c_dy;       /* the derivatives of the alpha the a2c test patches DSX and DSY to (else 0) */
};

struct vin {
    float pos[4], pos1[3], normal[3], normal1[3], weights[4], indices[4];
    float diffuse[4], specular[4], psize, tc[8][4];
    float fog;                  /* OpenGL 1.4's fog coordinate (FOG0 input, FF_FOGDIST_COORD) */
};

struct vout {
    float pos[4], diffuse[4], specular[4], fog, psize, tc[8][4], clip[8];
};

static void scene_init(struct scene *sc)
{
    int i;
    memset(sc, 0, sizeof *sc);
    ff_state_init(&sc->s);
    for (i = 0; i < NPAL; i++) sc->world[i] = ident();
    sc->npal = 8;
    sc->view = ident();
    sc->proj = ident();
    for (i = 0; i < 8; i++) sc->tex[i] = ident();
    sc->fog_end = 1.0f;
    sc->fog_density = 1.0f;
    sc->point_size = 1.0f; sc->point_min = 0.0f; sc->point_max = 64.0f; sc->ps_a = 1.0f;
    sc->vp_w = 640; sc->vp_h = 480;
    sc->zmin = 0.0f; sc->zmax = 1.0f;
    set4(sc->tfactor, 1, 1, 1, 1);
}

static int proj_affine(const mat4 *p)
{
    return p->m[3] == 0.0f && p->m[7] == 0.0f && p->m[11] == 0.0f && p->m[15] == 1.0f;
}

/* ----------------------------------------- HAL simulation: fill c[] */

static float VSC[FFVS_CONST_COUNT][4], PSC[FFPS_CONST_COUNT][4];
static float BUMPENV[2 * IR_MAX_STAGES][4];

static void fill_consts(const struct scene *sc, const u8 order[8], u32 nl)
{
    u32 i, j;
    memset(VSC, 0, sizeof VSC);
    memset(PSC, 0, sizeof PSC);
    memset(BUMPENV, 0, sizeof BUMPENV);
    for (j = 0; j < 4; j++) col(VSC, FFVS_C_PROJ + (s32)j, &sc->proj, (int)j);
    /* screen -> clip, with the half-pixel shift folded in (ffconst.h) */
    set4(VSC[FFVS_C_SCREEN_SCALE], 2.0f / sc->vp_w, -2.0f / sc->vp_h, 1.0f, 0.0f);
    set4(VSC[FFVS_C_SCREEN_OFFSET], -1.0f - 2.0f * sc->vp_x / sc->vp_w + 1.0f / sc->vp_w,
         1.0f + 2.0f * sc->vp_y / sc->vp_h - 1.0f / sc->vp_h, 0.0f, 0.0f);
    memcpy(VSC[FFVS_C_AMBIENT], sc->ambient, 16);
    memcpy(VSC[FFVS_C_MAT_DIFFUSE], sc->mat_diffuse, 16);
    memcpy(VSC[FFVS_C_MAT_AMBIENT], sc->mat_ambient, 16);
    memcpy(VSC[FFVS_C_MAT_SPECULAR], sc->mat_specular, 16);
    memcpy(VSC[FFVS_C_MAT_EMISSIVE], sc->mat_emissive, 16);
    VSC[FFVS_C_MAT_POWER][0] = sc->power;
    if (sc->fog_start == sc->fog_end) set4(VSC[FFVS_C_FOG], 0, 0, sc->fog_density, 0);
    else set4(VSC[FFVS_C_FOG], sc->fog_end, 1.0f / (sc->fog_end - sc->fog_start), sc->fog_density, 0);
    if (proj_affine(&sc->proj)) set4(VSC[FFVS_C_FOGSEL], 1, 0, 0, 0);
    else set4(VSC[FFVS_C_FOGSEL], 0, 1, 0, 0);
    set4(VSC[FFVS_C_POINT], sc->point_size, sc->point_min, sc->point_max, 0);
    set4(VSC[FFVS_C_POINTSCALE], sc->ps_a, sc->ps_b, sc->ps_c, sc->vp_h);
    VSC[FFVS_C_TWEEN][0] = sc->tween;
    for (i = 0; i < 8; i++) memcpy(VSC[FFVS_C_CLIPPLANE + (s32)i], sc->clipplane[i], 16);
    for (i = 0; i < nl; i++) {
        const struct light *l = &sc->lights[order[i]];
        float p[4], d[4];
        s32 b = FFVS_C_LIGHT((s32)i);
        float ct = cosf(l->theta * 0.5f), cp = cosf(l->phi * 0.5f);
        memcpy(VSC[b + 0], l->diffuse, 16);
        memcpy(VSC[b + 1], l->specular, 16);
        memcpy(VSC[b + 2], l->ambient, 16);
        set4(p, l->pos[0], l->pos[1], l->pos[2], 1.0f);
        vm4(p, &sc->view, p);
        set4(VSC[b + 3], p[0], p[1], p[2], 1.0f);
        set4(d, l->dir[0], l->dir[1], l->dir[2], 0.0f);
        vm4(d, &sc->view, d);
        norm3(d);
        set4(VSC[b + 4], -d[0], -d[1], -d[2], 0.0f);
        if (l->type == FF_D3DLIGHT_PARALLELPOINT) { norm3(p); set4(VSC[b + 4], p[0], p[1], p[2], 0.0f); }
        set4(VSC[b + 5], l->range, l->att0, l->att1, l->att2);
        set4(VSC[b + 6], cp, ct != cp ? 1.0f / (ct - cp) : 1e30f, l->falloff, 0.0f);
        if (sc->glv.light & FFVS_GLL_MODEL) {      /* OpenGL's spot (ffconst.h): no range */
            set4(VSC[b + 5], 0.0f, l->att0, l->att1, l->att2);
            set4(VSC[b + 6], cosf(l->gl_cutoff), 0.0f, l->gl_exponent, 0.0f);
        }
    }
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++) col(VSC, FFVS_C_TEXMAT((s32)i) + (s32)j, &sc->tex[i], (int)j);
    for (i = 0; i < sc->npal; i++) {
        mat4 wv = mul(&sc->world[i], &sc->view);
        float inv[3][3];
        for (j = 0; j < 4; j++) col(VSC, FFVS_C_WV((s32)i) + (s32)j, &wv, (int)j);
        normal_rows(&wv, inv);
        /* normal matrix N = inv^T (upper-left 3x3); column c of N = row c of inv */
        for (j = 0; j < 3; j++) set4(VSC[FFVS_C_WV((s32)i) + 4 + (s32)j], inv[j][0], inv[j][1], inv[j][2], 0.0f);
    }
    /* OpenGL's texgen planes, in the slots of WV(1..4) (ffconst.h) */
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++)
            if (sc->glv.texgen[i][j]) memcpy(VSC[FFVS_C_TEXGEN((s32)i) + (s32)j], sc->gl_plane[i][j], 16);
    memcpy(PSC[FFPS_C_TFACTOR], sc->tfactor, 16);
    set4(PSC[FFPS_C_FOGCOLOR], sc->fog_color[0], sc->fog_color[1], sc->fog_color[2], 0);
    set4(PSC[FFPS_C_FOG], sc->fog_end, sc->fog_end != sc->fog_start ? 1.0f / (sc->fog_end - sc->fog_start) : INFINITY,
         sc->fog_density, 0);
    /* table-fog depth from the fragment position behind an application VS
     * (ffconst.h FFPS_C_FOGSEL): z_clip = z_ndc * w for an affine
     * projection, else w */
    if (proj_affine(&sc->proj)) set4(PSC[FFPS_C_FOGSEL], 1.0f / (sc->zmax - sc->zmin), -sc->zmin / (sc->zmax - sc->zmin), 0, 0);
    else set4(PSC[FFPS_C_FOGSEL], 0, 1, 0, 0);
    for (i = 0; i < 8; i++) memcpy(PSC[FFPS_C_TSSCONST((s32)i)], sc->tss_const[i], 16);
    memcpy(PSC[FFPS_C_CKEY_LO], sc->ckey[0], 16);
    memcpy(PSC[FFPS_C_CKEY_HI], sc->ckey[1], 16);
    for (i = 0; i < 8; i++) {
        memcpy(BUMPENV[2 * i], sc->bumpmat[i], 16);
        set4(BUMPENV[2 * i + 1], sc->lscale[i], sc->loffset[i], 0, 0);
    }
}

/* ===================================================== reference: vertex */

static int ref_tc_dims(const struct scene *sc, u32 set) { return set < 8 ? sc->s.decl_tc_dims[set] : 0; }

static void ref_vs(const struct scene *sc, const struct vin *v, struct vout *o)
{
    const struct ff_d3d_state *s = &sc->s;
    int rhw = (s->decl & FF_DECL_XYZRHW) != 0, has_n = (s->decl & FF_DECL_NORMAL) != 0;
    float P[4], N[3] = { 0, 0, 0 }, E[4] = { 0, 0, 0, 0 }, n[3] = { 0, 0, 0 };
    float diffuse_in[4], specular_in[4];
    int i, k;
    memset(o, 0, sizeof *o);
    if (s->decl & FF_DECL_DIFFUSE) memcpy(diffuse_in, v->diffuse, 16); else set4(diffuse_in, 1, 1, 1, 1);
    if (s->decl & FF_DECL_SPECULAR) memcpy(specular_in, v->specular, 16); else set4(specular_in, 0, 0, 0, 0);

    if (rhw) {
        /* screen position -> clip; D3D pixel centres at integers, hardware at +0.5 */
        float w = v->pos[3] != 0.0f ? 1.0f / v->pos[3] : 1.0f;
        float nx = 2.0f * (v->pos[0] + 0.5f - sc->vp_x) / sc->vp_w - 1.0f;
        float ny = 1.0f - 2.0f * (v->pos[1] + 0.5f - sc->vp_y) / sc->vp_h;
        set4(o->pos, nx * w, ny * w, v->pos[2] * w, w);
        for (k = 0; k < 4; k++) { o->diffuse[k] = sat(diffuse_in[k]); o->specular[k] = sat(specular_in[k]); }
        if (s->fog_enable && s->fog_table_mode >= 1 && s->fog_table_mode <= 3)
            o->fog = fabsf(proj_affine(&sc->proj) ? v->pos[2] : w);
        else
            o->fog = sat(specular_in[3]);
        o->psize = (s->decl & FF_DECL_PSIZE) ? v->psize : sc->point_size;
        o->psize = fminf(fmaxf(o->psize, sc->point_min), sc->point_max);
        for (i = 0; i < 8; i++) {
            u32 set = s->tss[i].texcoordindex & 0xffff;
            int d = ref_tc_dims(sc, set);
            if (d) { set4(o->tc[i], 0, 0, 0, 1); memcpy(o->tc[i], v->tc[set], (size_t)d * 4); }
            /* PROJECTED divides by the last coordinate (no texture matrix) */
            if (d >= 2 && d < 4 && (s->tss[i].ttff & FF_D3DTTFF_PROJECTED)) o->tc[i][3] = o->tc[i][d - 1];
        }
        return;
    }

    /* object space; the input w is ignored (Wine test_ffp_w) */
    set4(P, v->pos[0], v->pos[1], v->pos[2], 1.0f);
    if (has_n) memcpy(N, v->normal, 12);
    if (s->vertex_blend == FF_D3DVBF_TWEENING && (s->decl & FF_DECL_POSITION1)) {
        for (k = 0; k < 3; k++) P[k] = v->pos[k] + sc->tween * (v->pos1[k] - v->pos[k]);
        if (has_n && (s->decl & FF_DECL_NORMAL1)) for (k = 0; k < 3; k++) N[k] = v->normal[k] + sc->tween * (v->normal1[k] - v->normal[k]);
    }
    /* world (blended) then view */
    {
        int nw = (s->vertex_blend >= 1 && s->vertex_blend <= 3) ? (int)s->vertex_blend : 0;
        int indexed = s->indexed_blend && (nw || s->vertex_blend == FF_D3DVBF_0WEIGHTS) &&
                      (s->decl & (FF_DECL_BLENDIDX_UBYTE4 | FF_DECL_BLENDIDX_COLOR));
        float wsum = 0;
        for (i = 0; i <= nw; i++) {
            float wt = i < nw ? v->weights[i] : 1.0f - wsum, pw[4], pe[4], inv[3][3];
            int mi = i;
            mat4 wv;
            if (i < nw) wsum += v->weights[i];
            if (indexed) {
                float idx = v->indices[i];
                if (s->decl & FF_DECL_BLENDIDX_COLOR) idx *= 255.0f;
                mi = (int)floorf(idx + 0.5f);
            }
            vm4(P, &sc->world[mi], pw);
            vm4(pw, &sc->view, pe);
            for (k = 0; k < 4; k++) E[k] += wt * pe[k];
            /* normals: transposed upper-left 3x3 of inverse(world*view) */
            wv = mul(&sc->world[mi], &sc->view);
            normal_rows(&wv, inv);
            for (k = 0; k < 3; k++) n[k] += wt * (N[0] * inv[k][0] + N[1] * inv[k][1] + N[2] * inv[k][2]);
        }
    }
    if (s->normalize_normals) norm3(n);
    vm4(E, &sc->proj, o->pos);
    /* user clip planes: the signed distance in view space */
    for (i = 0; i < 8; i++)
        if (s->clip_plane_enable & (1u << i))
            o->clip[i] = E[0] * sc->clipplane[i][0] + E[1] * sc->clipplane[i][1] + E[2] * sc->clipplane[i][2] +
                         E[3] * sc->clipplane[i][3];

    /* lighting: D3D9 SDK "Mathematics of Lighting" */
    if (s->lighting) {
        float Ca[4], Cd[4], Cs[4], Ce[4], amb[3], dif[3] = { 0, 0, 0 }, spc[4] = { 0, 0, 0, 0 }, vdir[3];
        const float *srcs[3];
        int cv = s->color_vertex != 0;
        /* OpenGL 1.1 2.13.1 (ff_gl_vertex): the viewer at +z, the spot
         * rho^exponent inside its cutoff, no range, max(N.H, 0)^shininess,
         * and with one colour the specular term in the primary colour */
        int glm = (sc->glv.light & FFVS_GLL_MODEL) != 0, gls = (sc->glv.light & FFVS_GLL_SUMSPEC) != 0;
        srcs[0] = NULL; srcs[1] = (s->decl & FF_DECL_DIFFUSE) ? v->diffuse : NULL; srcs[2] = (s->decl & FF_DECL_SPECULAR) ? v->specular : NULL;
#define SRC(dst, rs, mat) memcpy(dst, (cv && (rs) >= 1 && (rs) <= 2 && srcs[rs]) ? srcs[rs] : (mat), 16)
        SRC(Ca, s->ambient_src, sc->mat_ambient);
        SRC(Cd, s->diffuse_src, sc->mat_diffuse);
        SRC(Cs, s->specular_src, sc->mat_specular);
        SRC(Ce, s->emissive_src, sc->mat_emissive);
#undef SRC
        memcpy(amb, sc->ambient, 12);
        if (s->local_viewer) { vdir[0] = -E[0]; vdir[1] = -E[1]; vdir[2] = -E[2]; norm3(vdir); }
        else { vdir[0] = 0; vdir[1] = 0; vdir[2] = glm ? 1.0f : -1.0f; }   /* OpenGL's eye looks down -z */
        for (i = 0; i < (int)s->nlights && i < 8; i++) {
            const struct light *l = &sc->lights[i];
            float L[3], att = 1.0f, spot = 1.0f, nl, lp[4], ld[4];
            if (l->type < 1 || l->type > 4) continue;
            set4(lp, l->pos[0], l->pos[1], l->pos[2], 1); vm4(lp, &sc->view, lp);
            set4(ld, l->dir[0], l->dir[1], l->dir[2], 0); vm4(ld, &sc->view, ld); norm3(ld);
            if (l->type == FF_D3DLIGHT_DIRECTIONAL) {
                L[0] = -ld[0]; L[1] = -ld[1]; L[2] = -ld[2];
            } else if (l->type == FF_D3DLIGHT_PARALLELPOINT) {
                /* DX6: a directional light from the (view-space) position */
                L[0] = lp[0]; L[1] = lp[1]; L[2] = lp[2]; norm3(L);
            } else {
                float d;
                for (k = 0; k < 3; k++) L[k] = lp[k] - E[k];
                d = len3(L);
                norm3(L);
                att = d > l->range && !glm ? 0.0f : 1.0f / (l->att0 + l->att1 * d + l->att2 * d * d);
                if (l->type == FF_D3DLIGHT_SPOT && glm) {
                    float rho = -dot3(ld, L);
                    spot = rho > cosf(l->gl_cutoff) ? powf(rho, l->gl_exponent) : 0.0f;
                } else if (l->type == FF_D3DLIGHT_SPOT) {
                    float rho = -dot3(ld, L), ct = cosf(l->theta * 0.5f), cp = cosf(l->phi * 0.5f);
                    if (rho > ct) spot = 1.0f;
                    else if (rho <= cp) spot = 0.0f;
                    else spot = powf((rho - cp) / (ct - cp), l->falloff);
                }
            }
            for (k = 0; k < 3; k++) amb[k] += l->ambient[k] * att * spot;
            if (!has_n) continue;
            nl = dot3(n, L);
            for (k = 0; k < 3; k++) dif[k] += l->diffuse[k] * (glm ? (nl > 0 ? nl : 0.0f) : sat(nl)) * att * spot;
            if (s->specular_enable) {
                float H[3], nh;
                for (k = 0; k < 3; k++) H[k] = L[k] + vdir[k];
                norm3(H);
                nh = dot3(n, H);
                if (glm && nl > 0) {
                    float p = powf(nh > 0 ? nh : 0.0f, sc->power);
                    for (k = 0; k < 3; k++) spc[k] += l->specular[k] * p * att * spot;
                } else if (nl > 0 && nh > 0) {
                    float p = powf(nh, sc->power);
                    for (k = 0; k < 3; k++) spc[k] += l->specular[k] * p * att * spot;
                }
            }
        }
        for (k = 0; k < 3; k++)
            o->diffuse[k] = sat(Ca[k] * amb[k] + Cd[k] * dif[k] + Ce[k] + (gls && s->specular_enable ? Cs[k] * spc[k] : 0.0f));
        o->diffuse[3] = sat(Cd[3]);
        /* specular alpha = material (source) specular alpha (Windows, Wine ddraw7.c test_specular_lighting) */
        if (gls) for (k = 0; k < 4; k++) o->specular[k] = 0.0f;
        else if (s->specular_enable) { for (k = 0; k < 3; k++) o->specular[k] = sat(Cs[k] * spc[k]); o->specular[3] = sat(Cs[3]); }
        else for (k = 0; k < 4; k++) o->specular[k] = sat(specular_in[k]);
    } else {
        for (k = 0; k < 4; k++) { o->diffuse[k] = sat(diffuse_in[k]); o->specular[k] = sat(specular_in[k]); }
    }

    /* fog (D3D9 SDK "Fog Formulas"; sources per Wine test_fog) */
    if (s->fog_enable) {
        if (s->fog_table_mode >= 1 && s->fog_table_mode <= 3 && sc->fog_distance != FF_FOGDIST_D3D) {
            /* OpenGL 1.1 section 3.10 and GL_NV_fog_distance: the eye-space
             * fog distance, the radial one per vertex (the extension allows
             * it), the planar one signed (EYE_PLANE; EYE_PLANE_ABSOLUTE's
             * absolute value is the fragment's, ref_ps) */
            o->fog = sc->fog_distance == FF_FOGDIST_EYE_RADIAL ? len3(E)
                   : sc->fog_distance == FF_FOGDIST_COORD ? v->fog : E[2];  /* GL 1.4 3.10: as given */
        } else if (s->fog_table_mode >= 1 && s->fog_table_mode <= 3) {
            o->fog = fabsf(proj_affine(&sc->proj) ? o->pos[2] : o->pos[3]);
        } else if (s->fog_vertex_mode >= 1 && s->fog_vertex_mode <= 3) {
            float d = s->range_fog ? len3(E) : fabsf(E[2]), f;
            if (s->fog_vertex_mode == FF_D3DFOG_LINEAR)
                f = sc->fog_end == sc->fog_start ? 0.0f : (sc->fog_end - d) / (sc->fog_end - sc->fog_start);
            else if (s->fog_vertex_mode == FF_D3DFOG_EXP) f = expf(-d * sc->fog_density);
            else f = expf(-(d * sc->fog_density) * (d * sc->fog_density));
            o->fog = sat(f);
        } else {
            o->fog = sat(specular_in[3]);
        }
    }

    /* point size (D3D9 SDK "Point Sprites") */
    o->psize = (s->decl & FF_DECL_PSIZE) ? v->psize : sc->point_size;
    if (s->point_scale_enable) {
        float de = len3(E);
        o->psize = sc->vp_h * o->psize * sqrtf(1.0f / (sc->ps_a + sc->ps_b * de + sc->ps_c * de * de));
    }
    o->psize = fminf(fmaxf(o->psize, sc->point_min), sc->point_max);

    /* texture coordinates (D3D9 SDK "Texture Coordinate Processing"; the
     * padding and count rules are Windows' per Wine test_texture_transform_flags) */
    for (i = 0; i < 8; i++) {
        u32 tci = s->tss[i].texcoordindex, gen = tci >> 16, set = tci & 0xffff, cnt, ttff = s->tss[i].ttff;
        float a[4] = { 0, 0, 0, 0 }, r[4] = { 0, 0, 0, 0 }, I[3], nn;
        int na = 3;
        if (gen > 4) gen = 0;
        I[0] = E[0]; I[1] = E[1]; I[2] = E[2]; norm3(I);
        nn = dot3(n, I);
        switch (gen) {
        case 1: memcpy(a, n, 12); break;
        case 2: memcpy(a, E, 12); break;
        case 3: case 4:
            for (k = 0; k < 3; k++) a[k] = I[k] - 2.0f * nn * (has_n ? n[k] : 0.0f);
            if (gen == 4) {
                float m = 2.0f * sqrtf(a[0] * a[0] + a[1] * a[1] + (a[2] - 1) * (a[2] - 1));
                a[0] = a[0] / m + 0.5f; a[1] = a[1] / m + 0.5f; a[2] = 0.0f;
            }
            break;
        default:
            na = ref_tc_dims(sc, set);
            if (sc->glv.texgen[i][0] | sc->glv.texgen[i][1] | sc->glv.texgen[i][2] | sc->glv.texgen[i][3]) {
                /* OpenGL 1.1 2.10.4 and ARB_texture_cube_map: the set with GL's
                 * (0, 0, 0, 1) where it has no component, the generated ones
                 * replaced; the sphere map's eye looks down -z */
                float R[3], m, ob[4];
                set4(a, 0, 0, 0, 1);
                if (na) memcpy(a, v->tc[set], (size_t)na * 4);
                for (k = 0; k < 3; k++) R[k] = I[k] - 2.0f * nn * (has_n ? n[k] : 0.0f);
                m = 2.0f * sqrtf(R[0] * R[0] + R[1] * R[1] + (R[2] + 1) * (R[2] + 1));
                set4(ob, v->pos[0], v->pos[1], v->pos[2], 1.0f);
                for (k = 0; k < 4; k++) {
                    const float *pl = sc->gl_plane[i][k];
                    switch (sc->glv.texgen[i][k]) {
                    case FFVS_GLGEN_OBJECT: a[k] = pl[0] * ob[0] + pl[1] * ob[1] + pl[2] * ob[2] + pl[3] * ob[3]; break;
                    case FFVS_GLGEN_EYE: a[k] = pl[0] * E[0] + pl[1] * E[1] + pl[2] * E[2] + pl[3] * E[3]; break;
                    case FFVS_GLGEN_SPHERE: a[k] = R[k] / m + 0.5f; break;
                    case FFVS_GLGEN_REFLECTION: a[k] = R[k]; break;
                    case FFVS_GLGEN_NORMAL: a[k] = has_n ? n[k] : 0.0f; break;
                    default: break;
                    }
                }
                na = 4;
                break;
            }
            if (!na) continue;
            memcpy(a, v->tc[set], (size_t)na * 4);
            break;
        }
        cnt = ttff & ~(u32)FF_D3DTTFF_PROJECTED;
        if (cnt >= 2 && cnt <= 4) {
            float b[4] = { 0, 0, 0, 0 };
            memcpy(b, a, (size_t)na * 4);
            if (na < 4) b[na] = 1.0f;
            vm4(b, &sc->tex[i], r);
            for (k = (int)cnt; k < 4; k++) r[k] = 0.0f;
            if ((ttff & FF_D3DTTFF_PROJECTED) && cnt < 4) r[3] = r[cnt - 1];
        } else {
            memcpy(r, a, (size_t)na * 4);
            if (ttff & FF_D3DTTFF_PROJECTED) r[3] = a[na - 1];
        }
        memcpy(o->tc[i], r, 16);
    }
}

/* ====================================================== reference: pixel */

struct pin { float diffuse[4], specular[4], tc[8][4], fog, pos[4]; };   /* pos: window x y z, 1 / w */

static int top_args(u32 op)    /* bit0 arg1, bit1 arg2, bit2 arg0, bit3 arg3 */
{
    if (op == FF_TOP_GL_ADD4 || op == FF_TOP_GL_ADD4SIGNED) return 15;
    if (op == FF_TOP_GL_DOT3RGB) return 3;
    if (op == FF_D3DTOP_SELECTARG1) return 1;
    if (op == FF_D3DTOP_SELECTARG2) return 2;
    if (op == FF_D3DTOP_MULTIPLYADD || op == FF_D3DTOP_LERP) return 7;
    if (op >= FF_D3DTOP_MODULATE && op <= FF_D3DTOP_LERP) return 3;
    return 0;
}

static int uses_tex4(u32 op, u32 a0, u32 a1, u32 a2, u32 a3)
{
    int m = top_args(op);
    if (op == FF_D3DTOP_BLENDTEXTUREALPHA || op == FF_D3DTOP_BLENDTEXTUREALPHAPM ||
        op == FF_D3DTOP_BUMPENVMAP || op == FF_D3DTOP_BUMPENVMAPLUMINANCE) return 1;
    return ((m & 4) && (a0 & 15) == 2) || ((m & 1) && (a1 & 15) == 2) || ((m & 2) && (a2 & 15) == 2) ||
           ((m & 8) && (a3 & 15) == 2);
}

struct pstate {
    const struct scene *sc;
    const struct pin *in;
    float cur[4], temp[4], tex[9][4];
    int sampled[9];
};

static void ref_sample(struct pstate *p, int i, int bump_prev)
{
    const struct scene *sc = p->sc;
    float c[4], co[3];
    int proj, tgt = sc->s.tex_target[i];
    memcpy(c, p->in->tc[i], 16);
    proj = (sc->s.tss[i].ttff & FF_D3DTTFF_PROJECTED) && tgt != IR_TEX_CUBE;
    co[0] = c[0]; co[1] = c[1]; co[2] = c[2];
    if (proj) { co[0] /= c[3]; co[1] /= c[3]; co[2] /= c[3]; }
    if (bump_prev) {
        /* u += du*M00 + dv*M10, v += du*M01 + dv*M11 on the divided coordinate */
        const float *m = sc->bumpmat[i - 1], *d = p->tex[i - 1];
        co[0] += d[0] * m[0] + d[1] * m[2];
        co[1] += d[0] * m[1] + d[1] * m[3];
    }
    if (sc->s.tss[i].gl && sc->s.tss[i].shadow && tgt == IR_TEX_2D && !bump_prev) {
        /* OpenGL 1.4 3.8.14: R = r (divided by q where the stage projects)
         * clamped to [0, 1], compared with each depth texel by the
         * texture's function (keys.h ffps_stage.shadow) */
        float r = sat(co[2]);
        sh_tex_sample_ref(&sc->texture[i], co, &r, p->tex[i]);
        p->sampled[i] = 1;
        return;
    }
    sh_tex_sample(&sc->texture[i], co, p->tex[i]);
    if (bump_prev == 2) {
        float f = sat(p->tex[i - 1][2] * sc->lscale[i - 1] + sc->loffset[i - 1]);
        int k;
        for (k = 0; k < 4; k++) p->tex[i][k] *= f;
    }
    p->sampled[i] = 1;
}

static void ref_arg(struct pstate *p, int i, u32 a, float out[4])
{
    const float *s;
    float t[4];
    int k;
    switch (a & 15) {
    case FF_D3DTA_DIFFUSE: s = p->in->diffuse; break;
    case FF_D3DTA_TEXTURE: if (p->sampled[i]) s = p->tex[i]; else { set4(t, 0, 0, 0, 1); s = t; } break;
    case FF_D3DTA_TFACTOR: s = p->sc->tfactor; break;
    case FF_D3DTA_SPECULAR: s = p->in->specular; break;
    case FF_D3DTA_TEMP: s = p->temp; break;
    case FF_D3DTA_CONSTANT: s = p->sc->tss_const[i]; break;
    case FF_TA_GL_ZERO: set4(t, 0, 0, 0, 0); s = t; break;    /* an OpenGL stage's (ref_ps maps it for Direct3D) */
    case FF_D3DTA_CURRENT: s = p->cur; break;
    default:                            /* an OpenGL stage's: the texture of stage (selector - 8) */
        if (p->sampled[(a & 15) - 8]) s = p->tex[(a & 15) - 8]; else { set4(t, 0, 0, 0, 1); s = t; }
        break;
    }
    memcpy(out, s, 16);
    if (a & FF_D3DTA_ALPHAREPLICATE) out[0] = out[1] = out[2] = out[3];
    if (a & FF_D3DTA_COMPLEMENT) for (k = 0; k < 4; k++) out[k] = 1.0f - out[k];
}

/* OpenGL's scale of the result being computed (ff_tss.colorshift,
 * alphashift): times 2^ref_shift before the saturation; 0 for Direct3D */
static u32 ref_shift;

static float ref_a3[4];           /* the fourth argument of the operation being computed (FF_TOP_GL_ADD4) */

/* D3D9 SDK D3DTEXTUREOP, per component c; the two OpenGL operations from
 * GL_NV_texture_env_combine4's table, GL_DOT3_RGB's from GL 1.3's table 3.24 */
static float ref_top(struct pstate *p, int i, u32 op, int c, const float *a0, const float *a1, const float *a2)
{
    const float *tex = p->sampled[i] ? p->tex[i] : NULL;
    float ta = tex ? tex[3] : 1.0f, r;
    u32 shift = op == FF_D3DTOP_MODULATE2X || op == FF_D3DTOP_MODULATE4X || op == FF_D3DTOP_ADDSIGNED2X ? 0 : ref_shift;
    switch (op) {
    case FF_TOP_GL_ADD4: r = a0[c] * a1[c] + a2[c] * ref_a3[c]; break;
    case FF_TOP_GL_ADD4SIGNED: r = a0[c] * a1[c] + a2[c] * ref_a3[c] - 0.5f; break;
    case FF_D3DTOP_SELECTARG1: r = a1[c]; break;
    case FF_D3DTOP_SELECTARG2: r = a2[c]; break;
    case FF_D3DTOP_MODULATE: r = a1[c] * a2[c]; break;
    case FF_D3DTOP_MODULATE2X: r = 2 * a1[c] * a2[c]; break;
    case FF_D3DTOP_MODULATE4X: r = 4 * a1[c] * a2[c]; break;
    case FF_D3DTOP_ADD: r = a1[c] + a2[c]; break;
    case FF_D3DTOP_ADDSIGNED: r = a1[c] + a2[c] - 0.5f; break;
    case FF_D3DTOP_ADDSIGNED2X: r = 2 * (a1[c] + a2[c] - 0.5f); break;
    case FF_D3DTOP_SUBTRACT: r = a1[c] - a2[c]; break;
    case FF_D3DTOP_ADDSMOOTH: r = a1[c] + a2[c] - a1[c] * a2[c]; break;
    case FF_D3DTOP_BLENDDIFFUSEALPHA: { float al = p->in->diffuse[3]; r = a1[c] * al + a2[c] * (1 - al); break; }
    case FF_D3DTOP_BLENDTEXTUREALPHA: r = a1[c] * ta + a2[c] * (1 - ta); break;
    case FF_D3DTOP_BLENDFACTORALPHA: { float al = p->sc->tfactor[3]; r = a1[c] * al + a2[c] * (1 - al); break; }
    case FF_D3DTOP_BLENDTEXTUREALPHAPM: r = a1[c] + a2[c] * (1 - ta); break;
    case FF_D3DTOP_BLENDCURRENTALPHA: { float al = p->cur[3]; r = a1[c] * al + a2[c] * (1 - al); break; }
    case FF_D3DTOP_PREMODULATE: r = a1[c] * (p->sampled[i + 1] ? p->tex[i + 1][c] : (c == 3 ? 1.0f : 0.0f)); break;
    case FF_D3DTOP_MODULATEALPHA_ADDCOLOR: r = a1[c] + a1[3] * a2[c]; break;
    case FF_D3DTOP_MODULATECOLOR_ADDALPHA: r = a1[c] * a2[c] + a1[3]; break;
    case FF_D3DTOP_MODULATEINVALPHA_ADDCOLOR: r = (1 - a1[3]) * a2[c] + a1[c]; break;
    case FF_D3DTOP_MODULATEINVCOLOR_ADDALPHA: r = (1 - a1[c]) * a2[c] + a1[3]; break;
    case FF_D3DTOP_DOTPRODUCT3:
    case FF_TOP_GL_DOT3RGB:
        r = 4 * ((a1[0] - .5f) * (a2[0] - .5f) + (a1[1] - .5f) * (a2[1] - .5f) + (a1[2] - .5f) * (a2[2] - .5f));
        break;
    case FF_D3DTOP_MULTIPLYADD: r = a1[c] * a2[c] + a0[c]; break;
    case FF_D3DTOP_LERP: r = a0[c] * a1[c] + (1 - a0[c]) * a2[c]; break;
    default: r = 0; break;
    }
    return sat(r * (float)(1u << shift));
}

static int ref_discarded;               /* ref_ps: the colour key discarded the pixel */

static void ref_ps(const struct scene *sc, const struct pin *in, float out[4])
{
    const struct ff_d3d_state *s = &sc->s;
    struct pstate p;
    int i, n, k;
    memset(&p, 0, sizeof p);
    p.sc = sc; p.in = in;
    memcpy(p.cur, in->diffuse, 16);
    ref_discarded = 0;
    /* the cascade ends at the first disabled colour op */
#define LASTOP(t) ((t)->gl ? (u32)FF_TOP_LAST : 26u)     /* an OpenGL stage has three operations more */
    for (n = 0; n < 8; n++) if (s->tss[n].colorop < 2 || s->tss[n].colorop > LASTOP(&s->tss[n])) break;
    /* which stages sample: an op (colour, or alpha unless DOTPRODUCT3/bump own the stage) reads the texture */
    for (i = 0; i < n; i++) {
        const struct ff_tss *t = &s->tss[i];
        int need = uses_tex4(t->colorop, t->colorarg0, t->colorarg1, t->colorarg2, t->colorarg3);
        if (t->colorop != FF_D3DTOP_DOTPRODUCT3 && t->colorop != FF_D3DTOP_BUMPENVMAP &&
            t->colorop != FF_D3DTOP_BUMPENVMAPLUMINANCE && t->alphaop >= 2 && t->alphaop <= LASTOP(t) &&
            t->alphaop != FF_D3DTOP_BUMPENVMAP && t->alphaop != FF_D3DTOP_BUMPENVMAPLUMINANCE &&
            t->alphaop != FF_D3DTOP_PREMODULATE)
            need |= uses_tex4(t->alphaop, t->alphaarg0, t->alphaarg1, t->alphaarg2, t->alphaarg3);
        if (i > 0 && s->tss[i - 1].colorop == FF_D3DTOP_PREMODULATE) need = 1;
        if (need && s->tex_target[i]) {
            /* a bump stage without a texture was turned into SELECTARG1 */
            u32 pop = i > 0 && s->tex_target[i - 1] ? s->tss[i - 1].colorop : 0;
            ref_sample(&p, i, pop == FF_D3DTOP_BUMPENVMAP ? 1 : pop == FF_D3DTOP_BUMPENVMAPLUMINANCE ? 2 : 0);
        }
    }
    /* an OpenGL stage's argument naming another stage's texture has that stage sample */
    for (i = 0; i < n; i++) {
        const struct ff_tss *t = &s->tss[i];
        u32 a[8], m = (u32)top_args(t->colorop), j;
        if (!t->gl) continue;
        if (t->alphaop >= 2 && t->alphaop <= LASTOP(t) && t->colorop != FF_D3DTOP_DOTPRODUCT3)
            m |= (u32)top_args(t->alphaop) << 4;
        if (!s->tex_target[i] && (uses_tex4(t->colorop, t->colorarg0, t->colorarg1, t->colorarg2, t->colorarg3) ||
                                  ((m >> 4) && uses_tex4(t->alphaop, t->alphaarg0, t->alphaarg1, t->alphaarg2, t->alphaarg3))))
            continue;                   /* (as far as the tests go: such a stage is SELECTARG1(CURRENT)) */
        a[0] = t->colorarg1; a[1] = t->colorarg2; a[2] = t->colorarg0; a[3] = t->colorarg3;
        a[4] = t->alphaarg1; a[5] = t->alphaarg2; a[6] = t->alphaarg0; a[7] = t->alphaarg3;
        for (j = 0; j < 8; j++)
            if (((m >> j) & 1) && (a[j] & 15) >= 8 && (int)(a[j] & 15) - 8 < n && s->tex_target[(a[j] & 15) - 8] &&
                !p.sampled[(a[j] & 15) - 8])
                ref_sample(&p, (int)(a[j] & 15) - 8, 0);
    }
    /* D3DRENDERSTATE_COLORKEYENABLE (DX7 docs: texels that match the
     * texture's source colour key are not drawn): stage 0's texel, read
     * for it if nothing else reads it, in the key's range in every channel */
    if (s->colorkey_enable && s->tex_ckey && n > 0 && s->tex_target[0]) {
        if (!p.sampled[0]) ref_sample(&p, 0, 0);
        ref_discarded = 1;
        for (k = 0; k < 4; k++)
            if (!(p.tex[0][k] >= sc->ckey[0][k] && p.tex[0][k] < sc->ckey[1][k])) ref_discarded = 0;
    }
    for (i = 0; i < n; i++) {
        const struct ff_tss *t = &s->tss[i];
        u32 cop = t->colorop, aop = t->alphaop;
        u32 c0 = t->colorarg0, c1 = t->colorarg1, c2 = t->colorarg2, x0 = t->alphaarg0, x1 = t->alphaarg1, x2 = t->alphaarg2;
        u32 c3 = t->colorarg3, x3 = t->alphaarg3;
        float A0[4], A1[4], A2[4], A3[4], B0[4], B1[4], B2[4], B3[4], res[4];
        float *dst = (t->resultarg & 15) == FF_D3DTA_TEMP ? p.temp : p.cur;
        int has_tex = s->tex_target[i] != 0;
        /* an op reading a missing texture is SELECTARG1(CURRENT) (Wine is_invalid_op) */
        if (!has_tex && uses_tex4(cop, c0, c1, c2, c3)) { cop = FF_D3DTOP_SELECTARG1; c1 = FF_D3DTA_CURRENT; }
        if (cop == FF_D3DTOP_BUMPENVMAP || cop == FF_D3DTOP_BUMPENVMAPLUMINANCE) continue;
        if (cop == FF_D3DTOP_DOTPRODUCT3) { aop = cop; x0 = c0; x1 = c1; x2 = c2; }
        if (aop < 1 || aop > LASTOP(t) || aop == FF_D3DTOP_BUMPENVMAP || aop == FF_D3DTOP_BUMPENVMAPLUMINANCE ||
            aop == FF_D3DTOP_PREMODULATE) aop = FF_D3DTOP_DISABLE;
        if (aop != FF_D3DTOP_DISABLE && !has_tex && uses_tex4(aop, x0, x1, x2, x3)) { aop = FF_D3DTOP_SELECTARG1; x1 = FF_D3DTA_CURRENT; }
#define SELA(a) (((a) & 15) > 6 && !t->gl ? (((a) & 0x30) | 1) : (a))
        ref_arg(&p, i, SELA(c0), A0); ref_arg(&p, i, SELA(c1), A1); ref_arg(&p, i, SELA(c2), A2); ref_arg(&p, i, SELA(c3), A3);
        ref_arg(&p, i, SELA(x0), B0); ref_arg(&p, i, SELA(x1), B1); ref_arg(&p, i, SELA(x2), B2); ref_arg(&p, i, SELA(x3), B3);
#undef SELA
        memcpy(ref_a3, A3, 16);
        ref_shift = t->colorshift > 2 ? 2 : t->colorshift;
        for (k = 0; k < 3; k++) res[k] = ref_top(&p, i, cop, k, A0, A1, A2);
        /* DOTPRODUCT3's alpha is the colour's result: at the colour's scale on
         * a Direct3D stage, at GL_ALPHA_SCALE on an OpenGL one (GL_DOT3_RGBA,
         * GL 1.3 3.8.12) */
        if (cop != FF_D3DTOP_DOTPRODUCT3 || t->gl) ref_shift = t->alphashift > 2 ? 2 : t->alphashift;
        if (aop != FF_D3DTOP_DISABLE) {
            /* the alpha pipeline sees the arguments' alpha */
            float b0[4], b1[4], b2[4], b3[4];
            for (k = 0; k < 4; k++) { b0[k] = B0[3]; b1[k] = B1[3]; b2[k] = B2[3]; b3[k] = B3[3]; }
            memcpy(ref_a3, b3, 16);
            if (aop == FF_D3DTOP_DOTPRODUCT3 || aop == FF_TOP_GL_DOT3RGB) res[3] = ref_top(&p, i, aop, 3, B0, B1, B2);
            else res[3] = ref_top(&p, i, aop, 3, b0, b1, b2);
        }
        ref_shift = 0;
        for (k = 0; k < 3; k++) dst[k] = res[k];
        if (aop != FF_D3DTOP_DISABLE) dst[3] = res[3];
    }
#undef LASTOP
    memcpy(out, p.cur, 16);
    if (s->specular_enable) for (k = 0; k < 3; k++) out[k] = sat(out[k] + in->specular[k]);
    if (s->fog_enable) {
        float f, d = in->fog;
        if (!s->vs_is_ff && s->fog_table_mode >= 1 && s->fog_table_mode <= 3) {
            /* behind an application VS the pixel stage takes the depth from
             * the fragment position: z_clip = z_ndc * w (affine projection,
             * NVIDIA: the vertex output z) or w (shader/frontend/design.md
             * section 5) */
            float w = 1.0f / in->pos[3], zn = (in->pos[2] - sc->zmin) / (sc->zmax - sc->zmin);
            d = fabsf(proj_affine(&sc->proj) ? zn * w : w);
        }
        if (sc->fog_distance == FF_FOGDIST_EYE_PLANE_ABS && s->fog_table_mode >= 1 && s->fog_table_mode <= 3)
            d = fabsf(d);           /* OpenGL's |z_eye|, of the fragment's interpolated z_eye */
        if (s->fog_table_mode == FF_D3DFOG_LINEAR) f = (sc->fog_end - d) / (sc->fog_end - sc->fog_start);
        else if (s->fog_table_mode == FF_D3DFOG_EXP) f = expf(-d * sc->fog_density);
        else if (s->fog_table_mode == FF_D3DFOG_EXP2) f = expf(-(d * sc->fog_density) * (d * sc->fog_density));
        else if (s->vs_is_ff || s->vs_writes_fog || !s->vs_writes_specular) f = in->fog;  /* no oFog, no oD1: FOG0 reads 0 */
        else f = in->specular[3];
        f = sat(f);
        for (k = 0; k < 3; k++) out[k] = f * out[k] + (1 - f) * sc->fog_color[k];
    }
    if (s->dither_enable && s->rt_dither >= FFPS_DITHER_565 && s->rt_dither <= FFPS_DITHER_444) {
        /* DITHERENABLE into a 16-bpp target: the ideal ordered dither
         * q = floor(v n + (M + 0.5) / 16) (M: the 4x4 Bayer matrix by
         * window pixel, n = 2^bits - 1), written as the middle of q's
         * 8-bit bucket, which the G92's ROP (an 8-bit value, then its top
         * bits; docs/history/hardware-2026-12-13.md 2026-11-10) maps back to q: 255 c = s q +
         * (s - 1) / 2, s = 2^(8 - bits) */
        static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        int x = (int)floorf(in->pos[0]) & 3, y = (int)floorf(in->pos[1]) & 3;
        float m = ((float)bayer[y][x] + 0.5f) / 16.0f;
        float n[3], sh[3];
        n[0] = n[2] = s->rt_dither == FFPS_DITHER_444 ? 15.0f : 31.0f;
        n[1] = s->rt_dither == FFPS_DITHER_565 ? 63.0f : n[0];
        for (k = 0; k < 3; k++) sh[k] = 256.0f / (n[k] + 1.0f);
        if (s->rt_dblend == FFPS_DBLEND_SRCALPHA) {
            /* a blended draw: the source factor is the program's and the
             * dither comes on the product (dither.c, dither.h) */
            double a = sat(out[3]), t = a * 255.0 / DBLEND_WHOLE, kk;
            if (t > 1.0) t = 1.0;
            for (k = 0; k < 3; k++) {
                double c = sat(out[k]);
                kk = sh[k] * m - DBLEND_ROUND + DBLEND_TIE - 255.0 * c * DBLEND_CUT((double)sh[k], n[k]);
                out[k] = sat((float)(c * a + t * kk / 255.0));
            }
        } else
        for (k = 0; k < 3; k++) out[k] = sat((sh[k] * floorf(out[k] * n[k] + m) + (sh[k] - 1.0f) * 0.5f) / 255.0f);
    }
    if (s->a2c_width) {
        /* transparency antialiasing's sharpened alpha (frontend/a2c.c, core/msaa.h
         * nv50_taa_sharp_*): sat((a - c) k + 128/255), c = (4 P - 1) / 1020,
         * k the width or 1 / max(|dx| + |dy|, 1/1024) */
        double c = (4.0 * s->a2c_ref - 1.0) / 1020.0, k, fw;
        fw = fabs((double)sc->a2c_dx) + fabs((double)sc->a2c_dy);
        k = s->a2c_width != SH_PS_A2C_DERIV ? (double)s->a2c_width : 1.0 / (fw > 1.0 / 1024.0 ? fw : 1.0 / 1024.0);
        out[3] = sat((float)(((double)out[3] - c) * k + 128.0 / 255.0));
    }
}

/* ============================================ path under test: IR + interp */

struct progs {
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module vs, ps;
    int have_vs, have_ps;
};

static int build(const struct scene *sc, struct progs *p)
{
    struct sh_diag d;
    u8 order[8];
    int r;
    memset(p, 0, sizeof *p);
    ff_build_keys(&sc->s, &p->vk, &p->pk, order);
    ff_fog_distance(&p->vk, &p->pk, sc->fog_distance);    /* OpenGL's (gl/ffmap.c); D3D: nothing */
    ff_gl_vertex(&sc->s, &sc->glv, &p->vk, &p->pk);        /* the same */
    fill_consts(sc, order, (u32)p->vk.nlights_dir + p->vk.nlights_point + p->vk.nlights_spot);
    r = sh_build_ffvs(&p->vk, &p->vs, &d);
    if (r) { printf("  ffvs: %s\n", d.msg); return r; }
    p->have_vs = 1;
    r = sh_build_ffps(&p->pk, &p->ps, &d);
    if (r) { printf("  ffps: %s\n", d.msg); return r; }
    p->have_ps = 1;
    return 0;
}

static void unbuild(struct progs *p)
{
    if (p->have_vs) ir_module_fini(&p->vs);
    if (p->have_ps) ir_module_fini(&p->ps);
    p->have_vs = p->have_ps = 0;
}

/*
 * Hooks for tests/test_ff_nv50.c, which includes this file: called with
 * the interpreter's run of the same module and may replace the outputs
 * with those of another implementation (the NV50 backend + simulator).
 * The chain hook gets the whole VS -> PS chain of compare().
 */
static int (*ff_vs_hook)(const struct sh_ir_module *m, struct sh_interp_io *io);
static int (*ff_ps_hook)(const struct sh_ir_module *m, struct sh_interp_io *io);
static void (*ff_chain_hook)(const char *what, const struct scene *sc, const struct progs *p,
                             const struct sh_interp_io *vs_in, const float colour[4], float tol);
static u32 ff_random_n = 10000;      /* test_random iterations; FF_RANDOM overrides */
static int ff_windows_data;          /* set while the recorded-Windows-result cases run */

/* the vertex program's inputs as the HAL's vertex fetch delivers them */
static void vs_inputs(const struct scene *sc, const struct sh_ir_module *m, const struct vin *v, struct sh_interp_io *io)
{
    u32 i;
    sh_interp_io_init(io);
    io->fconst = (const float (*)[4])VSC;
    io->nfconst = FFVS_CONST_COUNT;
    for (i = 0; i < m->ninput; i++) {
        const struct ir_io *s = &m->inputs[i];
        float *x = io->inputs[i];
        set4(x, 0, 0, 0, 1);                   /* vertex fetch defaults */
        switch (s->usage) {
        case IR_SEM_POSITION:
            if (s->usage_index == 0) memcpy(x, v->pos, 16);
            else { memcpy(x, v->pos1, 12); x[3] = 1; }
            break;
        case IR_SEM_POSITIONT: memcpy(x, v->pos, 16); break;
        case IR_SEM_NORMAL: memcpy(x, s->usage_index ? v->normal1 : v->normal, 12); x[3] = 1; break;
        case IR_SEM_BLENDWEIGHT: memcpy(x, v->weights, 16); break;
        case IR_SEM_BLENDINDICES: memcpy(x, v->indices, 16); break;
        case IR_SEM_COLOR: memcpy(x, s->usage_index ? v->specular : v->diffuse, 16); break;
        case IR_SEM_PSIZE: x[0] = v->psize; break;
        case IR_SEM_FOG: x[0] = v->fog; break;          /* OpenGL 1.4's fog coordinate: (c, 0, 0, 1) */
        case IR_SEM_TEXCOORD: {
            /* components beyond the declared ones come from fetch as (0, 0, 0, 1) */
            u32 dims = s->usage_index < 8 ? sc->s.decl_tc_dims[s->usage_index] : 0, k;
            for (k = 0; k < 4; k++) x[k] = k < dims ? v->tc[s->usage_index][k] : (k == 3 ? 1.0f : 0.0f);
            break;
        }
        default: break;
        }
    }
}

static int run_vs(const struct scene *sc, const struct progs *p, const struct vin *v, struct vout *o)
{
    struct sh_interp_io io;
    struct sh_diag d;
    const struct sh_ir_module *m = &p->vs;
    u32 i;
    int r;
    vs_inputs(sc, m, v, &io);
    r = sh_interp_run(m, &io, &d);
    if (r) { printf("  interp vs: %s\n", d.msg); return r; }
    if (ff_vs_hook && ff_vs_hook(m, &io)) return -1;
    memset(o, 0, sizeof *o);
    for (i = 0; i < m->noutput; i++) {
        const struct ir_io *s = &m->outputs[i];
        const float *x = io.outputs[i];
        switch (s->usage) {
        case IR_SEM_POSITION: memcpy(o->pos, x, 16); break;
        case IR_SEM_COLOR: memcpy(s->usage_index ? o->specular : o->diffuse, x, 16); break;
        case IR_SEM_FOG: o->fog = x[0]; break;
        case IR_SEM_PSIZE: o->psize = x[0]; break;
        case IR_SEM_TEXCOORD: memcpy(o->tc[s->usage_index], x, 16); break;
        case IR_SEM_CLIPDIST: if (s->usage_index < 8) o->clip[s->usage_index] = x[0]; break;
        default: break;
        }
    }
    return 0;
}

static int ps_discarded;                /* run_ps: the program discarded the pixel (KIL) */

static int run_ps(const struct scene *sc, const struct progs *p, const struct pin *in, float out[4])
{
    struct sh_interp_io io;
    struct sh_diag d;
    const struct sh_ir_module *m = &p->ps;
    u32 i;
    int r, oc;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])PSC;
    io.nfconst = FFPS_CONST_COUNT;
    memcpy(io.bumpenv, BUMPENV, sizeof BUMPENV);
    for (i = 0; i < 8; i++) io.tex[i] = &sc->texture[i];
    for (i = 0; i < m->ninput; i++) {
        const struct ir_io *s = &m->inputs[i];
        float *x = io.inputs[i];
        switch (s->usage) {
        case IR_SEM_COLOR: memcpy(x, s->usage_index ? in->specular : in->diffuse, 16); break;
        case IR_SEM_TEXCOORD: memcpy(x, in->tc[s->usage_index], 16); break;
        case IR_SEM_FOG: set4(x, in->fog, 0, 0, 0); break;
        case IR_SEM_POSITION: memcpy(x, in->pos, 16); break;
        default: break;
        }
    }
    r = sh_interp_run(m, &io, &d);
    if (r) { printf("  interp ps: %s\n", d.msg); return r; }
    if (ff_ps_hook && ff_ps_hook(m, &io)) return -1;
    ps_discarded = io.discarded;        /* the hook keeps it only where the simulator agrees */
    oc = ir_find_output(m, IR_SEM_COLOR, 0);
    if (oc < 0) return -1;
    memcpy(out, io.outputs[oc], 16);
    return 0;
}

/* the vertex outputs as the pixel program sees them at the vertex itself;
 * the fragment position is the clip position after the division and the
 * viewport's depth range (x, y are not read by any program) */
static void vout_to_pin(const struct scene *sc, const struct vout *o, struct pin *p)
{
    float w = o->pos[3] != 0.0f ? o->pos[3] : 1.0f;
    memcpy(p->diffuse, o->diffuse, 16);
    memcpy(p->specular, o->specular, 16);
    memcpy(p->tc, o->tc, sizeof p->tc);
    p->fog = o->fog;
    set4(p->pos, o->pos[0] / w, o->pos[1] / w, o->pos[2] / w * (sc->zmax - sc->zmin) + sc->zmin, 1.0f / w);
}

static int close4(const float *a, const float *b, float tol)
{
    int k;
    for (k = 0; k < 4; k++) if (!sh_float_close(a[k], b[k], tol)) return 0;
    return 1;
}

#define V4 "(%.6g %.6g %.6g %.6g)"
#define A4(v) (double)(v)[0], (double)(v)[1], (double)(v)[2], (double)(v)[3]

/* Full comparison of one vertex through VS and PS against the reference. */
static int compare(const char *what, const struct scene *sc, const struct vin *v, float tol)
{
    struct progs p;
    struct vout ro, go;
    struct pin rin, gin;
    float rc[4], gc[4];
    int ok = 1, i;
    if (build(sc, &p)) { CHECK(0, "%s: build failed", what); unbuild(&p); return 0; }
    ref_vs(sc, v, &ro);
    if (run_vs(sc, &p, v, &go)) { CHECK(0, "%s: vs run failed", what); unbuild(&p); return 0; }
#define CMP(cond, ...) do { checks++; if (!(cond)) { if (ok) printf("FAIL %s:\n", what); printf("    "); printf(__VA_ARGS__); printf("\n"); ok = 0; } } while (0)
    CMP(close4(ro.pos, go.pos, tol), "position ref " V4 " got " V4, A4(ro.pos), A4(go.pos));
    CMP(close4(ro.diffuse, go.diffuse, tol), "diffuse ref " V4 " got " V4, A4(ro.diffuse), A4(go.diffuse));
    CMP(close4(ro.specular, go.specular, tol), "specular ref " V4 " got " V4, A4(ro.specular), A4(go.specular));
    if (p.vk.fog) CMP(sh_float_close(ro.fog, go.fog, tol), "fog ref %.6g got %.6g", (double)ro.fog, (double)go.fog);
    if (p.vk.point_size) CMP(sh_float_close(ro.psize, go.psize, tol), "psize ref %.6g got %.6g", (double)ro.psize, (double)go.psize);
    for (i = 0; i < 8; i++)
        if (p.vk.tc_out_mask & (1u << i))
            CMP(close4(ro.tc[i], go.tc[i], tol), "tc%d ref " V4 " got " V4, i, A4(ro.tc[i]), A4(go.tc[i]));
    for (i = 0; i < 8; i++)
        if (p.vk.clip_planes & (1u << i))
            CMP(sh_float_close(ro.clip[i], go.clip[i], tol), "clip%d ref %.6g got %.6g", i, (double)ro.clip[i],
                (double)go.clip[i]);
    if (sc->s.ps_is_ff) {
        vout_to_pin(sc, &ro, &rin);
        vout_to_pin(sc, &go, &gin);
        ref_ps(sc, &rin, rc);
        if (run_ps(sc, &p, &gin, gc)) CMP(0, "ps run failed");
        else CMP(close4(rc, gc, tol), "colour ref " V4 " got " V4, A4(rc), A4(gc));
        if (ff_chain_hook) {
            struct sh_interp_io vin_io;
            vs_inputs(sc, &p.vs, v, &vin_io);
            ff_chain_hook(what, sc, &p, &vin_io, gc, tol);
        }
    }
#undef CMP
    if (!ok && getenv("FF_DEBUG")) {
        const struct ff_d3d_state *st = &sc->s;
        int i2;
        printf("    decl %#x light %u spec %u fog %u/%u/%u nl %u ps_ff %u\n", st->decl, st->lighting, st->specular_enable,
               st->fog_enable, st->fog_table_mode, st->fog_vertex_mode, st->nlights, st->ps_is_ff);
        for (i2 = 0; i2 < 8; i2++)
            printf("    st%d tex %u c %u(%#x %#x %#x) a %u(%#x %#x %#x) res %u tci %#x ttff %#x dims %u\n", i2, st->tex_target[i2],
                   st->tss[i2].colorop, st->tss[i2].colorarg0, st->tss[i2].colorarg1, st->tss[i2].colorarg2,
                   st->tss[i2].alphaop, st->tss[i2].alphaarg0, st->tss[i2].alphaarg1, st->tss[i2].alphaarg2,
                   st->tss[i2].resultarg, st->tss[i2].texcoordindex, st->tss[i2].ttff, st->decl_tc_dims[i2]);
    }
    if (!ok) fails++;
    unbuild(&p);
    return ok;
}

/* ============================================================ textures */

static float TEXELS[8][4 * 4 * 6 * 4];
static u32 rng = 2463534242u;
static u32 rnd(u32 n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }
static float frnd(float lo, float hi) { return lo + (hi - lo) * (float)rnd(1000001) / 1000000.0f; }

static void make_tex(struct scene *sc, int i, u32 target, int is_signed)
{
    struct sh_texture *t = &sc->texture[i];
    u32 k, n = 4 * 4 * (target == IR_TEX_CUBE ? 6 : target == IR_TEX_3D ? 4 : 1);
    for (k = 0; k < n * 4; k++) TEXELS[i][k] = is_signed ? frnd(-1, 1) : frnd(0, 1);
    memset(t, 0, sizeof *t);
    t->target = target;
    t->width = t->height = 4;
    t->depth = target == IR_TEX_3D ? 4 : 1;
    t->texels = TEXELS[i];
    t->filter = SH_FILTER_LINEAR;
    sc->s.tex_target[i] = (u8)target;
}

static void const_tex(struct scene *sc, int i, u32 argbv)
{
    struct sh_texture *t = &sc->texture[i];
    argb(TEXELS[i], argbv);
    memset(t, 0, sizeof *t);
    t->target = IR_TEX_2D; t->width = t->height = 1; t->texels = TEXELS[i];
    sc->s.tex_target[i] = IR_TEX_2D;
}

/* ======================================== Windows results (Wine visual.c) */

/* test_specular_lighting: 5x5 grid of vertices in [-1,1]^2 at z = 1, normal
 * (0,0,-1), identity transforms, material specular 1 and the given power.
 * The sampled pixels are at grid vertices, so the colour is the vertex colour. */
static void test_windows_specular(void)
{
    static const struct { int type; int local; float power; u32 c[9]; } t[] = {
        { 3, 0, 30, { 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff } },
        { 3, 1, 30, { 0x3c3c3c, 0x717171, 0x3c3c3c, 0x717171, 0xffffff, 0x717171, 0x3c3c3c, 0x717171, 0x3c3c3c } },
        { 1, 0, 30, { 0x282828, 0x5a5a5a, 0x282828, 0x5a5a5a, 0xffffff, 0x5a5a5a, 0x282828, 0x5a5a5a, 0x282828 } },
        { 1, 1, 30, { 0x000000, 0x070707, 0x000000, 0x070707, 0xffffff, 0x070707, 0x000000, 0x070707, 0x000000 } },
        { 2, 0, 30, { 0x000000, 0x141414, 0x000000, 0x141414, 0xffffff, 0x141414, 0x000000, 0x141414, 0x000000 } },
        { 2, 1, 30, { 0x000000, 0x020202, 0x000000, 0x020202, 0xffffff, 0x020202, 0x000000, 0x020202, 0x000000 } },
        { 4, 0, 30, { 0x000000, 0x5a5a5a, 0x000000, 0x5a5a5a, 0xffffff, 0x5a5a5a, 0x000000, 0x5a5a5a, 0x000000 } },
        { 5, 1, 0,  { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 } },
        { 3, 0, 0,  { 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff } },
        { 3, 1, 0,  { 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff } },
        { 1, 0, 0,  { 0xaaaaaa, 0xcccccc, 0xaaaaaa, 0xcccccc, 0xffffff, 0xcccccc, 0xaaaaaa, 0xcccccc, 0xaaaaaa } },
        { 1, 1, 0,  { 0xaaaaaa, 0xcccccc, 0xaaaaaa, 0xcccccc, 0xffffff, 0xcccccc, 0xaaaaaa, 0xcccccc, 0xaaaaaa } },
        { 2, 0, 0,  { 0x000000, 0x2e2e2e, 0x000000, 0x2e2e2e, 0xffffff, 0x2e2e2e, 0x000000, 0x2e2e2e, 0x000000 } },
        { 2, 1, 0,  { 0x000000, 0x2e2e2e, 0x000000, 0x2e2e2e, 0xffffff, 0x2e2e2e, 0x000000, 0x2e2e2e, 0x000000 } },
        { 4, 0, 0,  { 0x000000, 0xcccccc, 0x000000, 0xcccccc, 0xffffff, 0xcccccc, 0x000000, 0xcccccc, 0x000000 } },
    };
    static const int px[3] = { 160, 320, 480 }, py[3] = { 120, 240, 360 };
    u32 i, j, worst = 0;
    for (i = 0; i < NV_ARRAY_SIZE(t); i++) {
        struct scene sc;
        struct progs p;
        struct light *l = &sc.lights[0];
        scene_init(&sc);
        sc.s.decl = FF_DECL_NORMAL;
        sc.s.specular_enable = 1;
        sc.s.local_viewer = (u32)t[i].local;
        sc.s.nlights = 1;
        sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;  /* no texture */
        set4(sc.mat_specular, 1, 1, 1, 1);
        sc.power = t[i].power;
        memset(l, 0, sizeof *l);
        set4(l->specular, 1, 1, 1, 0);
        l->range = 100.0f; l->att0 = 0; l->att1 = 0; l->att2 = 1;
        switch (t[i].type) {
        case 3: l->type = 3; l->dir[2] = 1; break;                          /* directional */
        case 1: l->type = 1; break;                                         /* point at origin */
        case 2: l->type = 2; l->dir[2] = 1; l->falloff = 1; l->theta = (float)M_PI / 12; l->phi = (float)M_PI / 3; break;
        case 4: l->type = 1; l->range = 1.2f; break;                        /* point_range */
        case 5: l->type = 1; l->pos[0] = -1.1f; l->pos[2] = 1.1f; break;    /* point_side */
        }
        sc.s.light_type[0] = l->type;
        if (build(&sc, &p)) { CHECK(0, "specular case %u: build", i); unbuild(&p); continue; }
        for (j = 0; j < 9; j++) {
            struct vin v;
            struct vout o;
            float exp[4], c[4];
            struct pin pin;
            int k;
            memset(&v, 0, sizeof v);
            v.pos[0] = (px[j % 3] - 320) / 320.0f;          /* screen x -> ndc */
            v.pos[1] = (240 - py[j / 3]) / 240.0f;
            v.pos[2] = 1.0f; v.pos[3] = 1.0f;
            v.normal[2] = -1.0f;
            run_vs(&sc, &p, &v, &o);
            vout_to_pin(&sc, &o, &pin);
            run_ps(&sc, &p, &pin, c);           /* diffuse 0 + specular add */
            argb(exp, t[i].c[j]);
            for (k = 0; k < 3; k++) {
                u32 diff = (u32)fabsf(c[k] * 255.0f - exp[k] * 255.0f);
                if (diff > worst) worst = diff;
                CHECK(fabsf(c[k] - exp[k]) <= 1.5f / 255.0f, "specular case %u point %u: got %.4f expected %.4f (Windows)",
                      i, j, (double)c[k], (double)exp[k]);
            }
        }
        unbuild(&p);
    }
    printf("  specular lighting: 15 Windows cases, max diff %u/255\n", worst);
}

/* test_color_vertex: global ambient white, material ambient (0,0,.5),
 * emissive (0,0,.25); colour = Ca + Ce. Without D3DFVF_DIFFUSE the first
 * colour in the vertex is the specular one (red). */
static void test_windows_color_vertex(void)
{
    static const struct { u32 fvf_d, fvf_s, cv, amb, emi, res; } t[] = {
        { 1, 1, 0, 1, 2, 0x0000c0 },
        { 1, 1, 1, 1, 2, 0xffff00 }, { 1, 1, 1, 0, 2, 0x00ff80 }, { 1, 1, 1, 1, 0, 0xff0040 },
        { 1, 1, 1, 1, 1, 0xff0000 }, { 1, 1, 1, 2, 2, 0x00ff00 },
        { 0, 1, 1, 1, 2, 0xff0080 }, { 0, 1, 1, 1, 0, 0x0000c0 }, { 0, 1, 1, 0, 2, 0xff0080 },
        { 1, 0, 1, 1, 2, 0xff0040 }, { 1, 0, 1, 1, 0, 0xff0040 }, { 1, 0, 1, 2, 0, 0x0000c0 },
        { 0, 0, 1, 1, 2, 0x0000c0 },
    };
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(t); i++) {
        struct scene sc;
        struct progs p;
        struct vin v;
        struct vout o;
        struct pin pin;
        float c[4], e[4];
        int k;
        scene_init(&sc);
        sc.s.decl = (t[i].fvf_d ? FF_DECL_DIFFUSE : 0) | (t[i].fvf_s ? FF_DECL_SPECULAR : 0);
        sc.s.color_vertex = t[i].cv;
        sc.s.ambient_src = t[i].amb;
        sc.s.emissive_src = t[i].emi;
        sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;
        set4(sc.ambient, 1, 1, 1, 1);
        set4(sc.mat_ambient, 0, 0, 0.5f, 0);
        set4(sc.mat_emissive, 0, 0, 0.25f, 0);
        memset(&v, 0, sizeof v);
        v.pos[3] = 1;
        if (t[i].fvf_d) { argb(v.diffuse, 0xffff0000); argb(v.specular, 0xff00ff00); }
        else argb(v.specular, 0xffff0000);
        if (build(&sc, &p)) { CHECK(0, "color_vertex %u: build", i); unbuild(&p); continue; }
        run_vs(&sc, &p, &v, &o);
        vout_to_pin(&sc, &o, &pin);
        run_ps(&sc, &p, &pin, c);
        argb(e, t[i].res);
        for (k = 0; k < 3; k++)
            CHECK(fabsf(c[k] - e[k]) <= 1.5f / 255, "color_vertex case %u: got " V4 " expected %06x (Windows)", i, A4(c), t[i].res);
        unbuild(&p);
    }
    printf("  colour vertex: %u Windows cases\n", (u32)NV_ARRAY_SIZE(t));
}

/* texop_test: arg0 diffuse 0x55ff0000, arg1 texture 0x9900ff00, arg2
 * tfactor 0xdd333333, stage 1 disabled; rgb of the result. */
static void test_windows_texop(void)
{
    static const struct { u32 op; u32 res; } t[] = {
        { FF_D3DTOP_SELECTARG1, 0x00ff00 }, { FF_D3DTOP_SELECTARG2, 0x333333 }, { FF_D3DTOP_MODULATE, 0x003300 },
        { FF_D3DTOP_MODULATE2X, 0x006600 }, { FF_D3DTOP_MODULATE4X, 0x00cc00 }, { FF_D3DTOP_ADD, 0x33ff33 },
        { FF_D3DTOP_ADDSIGNED, 0x00b200 }, { FF_D3DTOP_ADDSIGNED2X, 0x00ff00 }, { FF_D3DTOP_SUBTRACT, 0x00cc00 },
        { FF_D3DTOP_ADDSMOOTH, 0x33ff33 }, { FF_D3DTOP_BLENDDIFFUSEALPHA, 0x227722 },
        { FF_D3DTOP_BLENDTEXTUREALPHA, 0x14ad14 }, { FF_D3DTOP_BLENDFACTORALPHA, 0x07e407 },
        { FF_D3DTOP_BLENDTEXTUREALPHAPM, 0x14ff14 }, { FF_D3DTOP_BLENDCURRENTALPHA, 0x227722 },
        { FF_D3DTOP_MODULATEALPHA_ADDCOLOR, 0x1fff1f }, { FF_D3DTOP_MODULATECOLOR_ADDALPHA, 0x99cc99 },
        { FF_D3DTOP_MODULATEINVALPHA_ADDCOLOR, 0x14ff14 }, { FF_D3DTOP_MODULATEINVCOLOR_ADDALPHA, 0xcc99cc },
        { FF_D3DTOP_DOTPRODUCT3, 0x999999 }, { FF_D3DTOP_MULTIPLYADD, 0xff3300 }, { FF_D3DTOP_LERP, 0x003333 },
    };
    u32 i, worst = 0;
    for (i = 0; i < NV_ARRAY_SIZE(t); i++) {
        struct scene sc;
        struct vin v;
        struct progs p;
        struct vout o;
        struct pin pin;
        float c[4], e[4], r[4];
        int k;
        scene_init(&sc);
        sc.s.lighting = 0;
        sc.s.decl = FF_DECL_DIFFUSE;
        sc.s.decl_tc_dims[0] = 2;
        const_tex(&sc, 0, 0x9900ff00);
        argb(sc.tfactor, 0xdd333333);
        sc.s.tss[0].colorop = t[i].op;
        sc.s.tss[0].colorarg0 = FF_D3DTA_DIFFUSE;
        sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE;
        sc.s.tss[0].colorarg2 = FF_D3DTA_TFACTOR;
        memset(&v, 0, sizeof v);
        v.pos[3] = 1;
        argb(v.diffuse, 0x55ff0000);
        if (build(&sc, &p)) { CHECK(0, "texop %u: build", i); unbuild(&p); continue; }
        run_vs(&sc, &p, &v, &o);
        vout_to_pin(&sc, &o, &pin);
        run_ps(&sc, &p, &pin, c);
        ref_ps(&sc, &pin, r);
        argb(e, t[i].res);
        for (k = 0; k < 3; k++) {
            u32 diff = (u32)(fabsf(c[k] - e[k]) * 255.0f + 0.5f);
            if (diff > worst) worst = diff;
            CHECK(fabsf(c[k] - e[k]) <= 1.5f / 255, "texop %u: got " V4 " Windows %06x", t[i].op, A4(c), t[i].res);
            CHECK(fabsf(r[k] - e[k]) <= 1.5f / 255, "texop %u: reference " V4 " Windows %06x", t[i].op, A4(r), t[i].res);
        }
        unbuild(&p);
    }
    printf("  texture ops: %u Windows cases, max diff %u/255\n", (u32)NV_ARRAY_SIZE(t), worst);
}

/* fixed_function_bumpmap_test: 128x128 V8U8 bump map pointing away from the
 * centre, bump matrix (0, .5, -.5, 0), stage 1 samples an A8R8G8B8 ramp
 * (2x, 2y) with point filtering and clamp; then BUMPENVMAPLUMINANCE. */
static float BUMPTEX[128 * 128 * 4], RAMPTEX[128 * 128 * 4];
static void test_windows_bump(void)
{
    static const struct { int x, y; u32 c; } pts[] = {
        { 240, 60, 0x5ea000 }, { 400, 60, 0x9ea000 }, { 80, 180, 0x5ea000 }, { 560, 180, 0x9ea000 },
        { 80, 300, 0x5e6000 }, { 560, 300, 0x9e6000 }, { 240, 420, 0x5e6000 }, { 400, 420, 0x9e6000 },
    };
    static const struct { float scale, offset; u32 c; } lum[] = {
        { 2.0f, 0.1f, 0x994c72 }, { 10.0f, 10.0f, 0xff80c0 }, { 1000.0f, -1.0f, 0xff80c0 },
    };
    struct scene sc;
    struct progs p;
    int x, y;
    u32 i;
    for (y = 0; y < 128; y++)
        for (x = 0; x < 128; x++) {
            float *b = &BUMPTEX[(y * 128 + x) * 4], *r = &RAMPTEX[(y * 128 + x) * 4];
            float du = 0, dv = 0;
            /* V8U8: 0x40 = 64/127, 0xc0 = -64/127 (signed bytes / 127) */
            if (abs(x - 64) > abs(y - 64)) dv = x < 64 ? -64.0f / 127 : 64.0f / 127;
            else du = y < 64 ? 64.0f / 127 : -64.0f / 127;
            set4(b, du, dv, 1, 1);
            set4(r, (x * 2) / 255.0f, (y * 2) / 255.0f, 0, 1);
        }
    scene_init(&sc);
    sc.s.lighting = 0;
    sc.s.decl_tc_dims[0] = sc.s.decl_tc_dims[1] = 2;
    sc.s.tss[1].texcoordindex = 1;
    sc.s.tss[0].colorop = FF_D3DTOP_BUMPENVMAP; sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[0].colorarg2 = FF_D3DTA_CURRENT;
    sc.s.tss[1].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[1].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[1].colorarg2 = FF_D3DTA_CURRENT;
    set4(sc.bumpmat[0], 0.0f, 0.5f, -0.5f, 0.0f);
    sc.texture[0].target = IR_TEX_2D; sc.texture[0].width = sc.texture[0].height = 128; sc.texture[0].texels = BUMPTEX;
    sc.texture[0].address[0] = sc.texture[0].address[1] = SH_ADDR_CLAMP;
    sc.texture[1] = sc.texture[0]; sc.texture[1].texels = RAMPTEX;
    sc.s.tex_target[0] = sc.s.tex_target[1] = IR_TEX_2D;
    if (build(&sc, &p)) { CHECK(0, "bump: build"); unbuild(&p); return; }
    for (i = 0; i < NV_ARRAY_SIZE(pts); i++) {
        struct vin v;
        struct vout o;
        struct pin pin;
        float c[4], e[4], r[4], u = (pts[i].x + 0.5f) / 640.0f, vv = 1.0f - (pts[i].y + 0.5f) / 480.0f;
        int k;
        memset(&v, 0, sizeof v);
        v.pos[3] = 1;
        set4(v.tc[0], u, vv, 0, 0); set4(v.tc[1], u, vv, 0, 0);   /* the quad's interpolated coordinates */
        run_vs(&sc, &p, &v, &o);
        vout_to_pin(&sc, &o, &pin);
        run_ps(&sc, &p, &pin, c);
        ref_ps(&sc, &pin, r);
        argb(e, pts[i].c);
        for (k = 0; k < 3; k++) {
            CHECK(fabsf(c[k] - e[k]) <= 4.5f / 255, "bumpenv point (%d,%d): got " V4 " Windows %06x", pts[i].x, pts[i].y, A4(c), pts[i].c);
            CHECK(fabsf(c[k] - r[k]) <= 1e-5f, "bumpenv point (%d,%d): reference " V4 " got " V4, pts[i].x, pts[i].y, A4(r), A4(c));
        }
    }
    unbuild(&p);

    /* luminance: L6V5U5 texel L = 0.25, (du, dv) = 0, X8R8G8B8 0x00ff80c0 */
    for (i = 0; i < NV_ARRAY_SIZE(lum); i++) {
        struct vin v;
        struct vout o;
        struct pin pin;
        float c[4], e[4];
        int k;
        static float l6[4], x8[4];
        set4(l6, 0, 0, 0.25f, 1);
        argb(x8, 0xffff80c0);
        sc.s.tss[0].colorop = FF_D3DTOP_BUMPENVMAPLUMINANCE;
        sc.lscale[0] = lum[i].scale; sc.loffset[0] = lum[i].offset;
        sc.texture[0].width = sc.texture[0].height = 1; sc.texture[0].texels = l6;
        sc.texture[1].width = sc.texture[1].height = 1; sc.texture[1].texels = x8;
        if (build(&sc, &p)) { CHECK(0, "bump lum: build"); unbuild(&p); return; }
        memset(&v, 0, sizeof v);
        v.pos[3] = 1;
        set4(v.tc[0], 0.5f, 0.5f, 0, 0); set4(v.tc[1], 0.5f, 0.5f, 0, 0);
        run_vs(&sc, &p, &v, &o);
        vout_to_pin(&sc, &o, &pin);
        run_ps(&sc, &p, &pin, c);
        argb(e, lum[i].c);
        for (k = 0; k < 3; k++)
            CHECK(fabsf(c[k] - e[k]) <= 2.5f / 255, "bumpenv luminance %u: got " V4 " Windows %06x", i, A4(c), lum[i].c);
        unbuild(&p);
    }
    printf("  bump mapping: 8 + 3 Windows cases\n");
}

/* test_fog: 4 triangles each with constant z, w and specular alpha; fog
 * start 0, end 10, density 1; view _33 = 3, _44 = 2; projection identity,
 * _44 = 1.01 unless "ortho". Expected value is the fog amount 1 - f. */
static void test_windows_fog(void)
{
    static const float vz[4] = { 0.2f, 0.2f, 0.5f, 0.5f }, vw[4] = { 0.5f, 0.9f, 0.5f, 0.9f };
    static const u32 vspec[4] = { 0xc0000000, 0x40000000, 0x40000000, 0x40000000 };
    static const u32 modes[4] = { FF_D3DFOG_NONE, FF_D3DFOG_LINEAR, FF_D3DFOG_EXP, FF_D3DFOG_EXP2 };
    u32 pm, vm, rhw, ortho, i, n = 0;
    for (pm = 0; pm < 4; pm++)
        for (vm = 0; vm < 4; vm++)
            for (rhw = 0; rhw < 2; rhw++)
                for (ortho = 0; ortho < 2; ortho++) {
                    struct scene sc;
                    struct progs p;
                    scene_init(&sc);
                    sc.s.lighting = 0;
                    sc.s.fog_enable = 1;
                    sc.s.fog_vertex_mode = modes[vm];
                    sc.s.fog_table_mode = modes[pm];
                    sc.s.decl = FF_DECL_DIFFUSE | FF_DECL_SPECULAR | (rhw ? FF_DECL_XYZRHW : 0);
                    sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;
                    sc.fog_start = 0; sc.fog_end = 10; sc.fog_density = 1;
                    set4(sc.fog_color, 0, 1, 1, 1);
                    sc.proj.m[15] = ortho ? 1.0f : 1.01f;
                    sc.view.m[10] = 3.0f; sc.view.m[15] = 2.0f;
                    if (build(&sc, &p)) { CHECK(0, "fog: build"); unbuild(&p); continue; }
                    for (i = 0; i < 4; i++) {
                        struct vin v;
                        struct vout o;
                        struct pin pin;
                        float c[4], src, expect;
                        memset(&v, 0, sizeof v);
                        set4(v.pos, rhw ? 320.0f : 0.0f, rhw ? 240.0f : 0.0f, vz[i], vw[i]);
                        argb(v.diffuse, 0xff0000ff);
                        argb(v.specular, vspec[i]);
                        if (modes[pm] == FF_D3DFOG_NONE) src = vz[i] * 3.0f;
                        else if (!ortho) src = rhw ? 1.0f / vw[i] : 1.01f * 2.0f;
                        else src = rhw ? vz[i] : vz[i] * 3.0f;          /* NVIDIA: vertex output z */
                        {
                            u32 mode = modes[pm] != FF_D3DFOG_NONE ? modes[pm] : modes[vm];
                            if (modes[pm] == FF_D3DFOG_NONE && (modes[vm] == FF_D3DFOG_NONE || rhw))
                                expect = 1.0f - ((vspec[i] >> 24) / 255.0f);
                            else if (mode == FF_D3DFOG_LINEAR) expect = src / 10.0f;
                            else if (mode == FF_D3DFOG_EXP) expect = 1.0f - expf(-src);
                            else expect = 1.0f - expf(-src * src);
                        }
                        run_vs(&sc, &p, &v, &o);
                        vout_to_pin(&sc, &o, &pin);
                        run_ps(&sc, &p, &pin, c);
                        /* colour = f * blue + (1 - f) * (0, 1, 1): green = 1 - f */
                        CHECK(fabsf(c[1] - expect) <= 1e-4f && fabsf(c[0]) <= 1e-6f && fabsf(c[2] - 1) <= 1e-6f,
                              "fog table %u vertex %u rhw %u ortho %u tri %u: green %.5f, Windows %.5f",
                              modes[pm], modes[vm], rhw, ortho, i, (double)c[1], (double)expect);
                        n++;
                    }
                    unbuild(&p);
                }
    printf("  fog: %u Windows cases (table x vertex mode x RHW x ortho)\n", n);
}

/* test_generated_texcoords: triangle, world = view = translate (.2, .2, 0),
 * read back the saturated texcoord (ps_1_1 texcoord) at the screen centre. */
static void test_windows_texgen(void)
{
    static const struct { u32 tci, c; } t[] = {
        { FF_D3DTSS_TCI_CAMERASPACEPOSITION, 0x00001a }, { FF_D3DTSS_TCI_CAMERASPACENORMAL, 0xcc00b2 },
        { FF_D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR, 0x00000f }, { FF_D3DTSS_TCI_SPHEREMAP, 0x836900 },
    };
    static const float tri[3][3] = { { 2, -2, 0.1f }, { -2, -2, 0.1f }, { 0, 2, 0.1f } };
    u32 i, j, k;
    for (i = 0; i < NV_ARRAY_SIZE(t); i++) {
        struct scene sc;
        struct progs p;
        float b[3], acc[4] = { 0, 0, 0, 0 }, e[4], cam[3][2], det;
        scene_init(&sc);
        sc.s.lighting = 0;
        sc.s.decl = FF_DECL_NORMAL;
        sc.s.ps_is_ff = 0;                       /* a ps_1_1 shader reads t0 */
        sc.s.tss[0].texcoordindex = t[i].tci;
        sc.world[0].m[12] = sc.world[0].m[13] = 0.2f;
        sc.view = sc.world[0];
        if (build(&sc, &p)) { CHECK(0, "texgen: build"); unbuild(&p); continue; }
        /* barycentrics of the screen centre (clip xy = 0; projection identity) */
        for (j = 0; j < 3; j++) { cam[j][0] = tri[j][0] + 0.4f; cam[j][1] = tri[j][1] + 0.4f; }
        det = (cam[1][1] - cam[2][1]) * (cam[0][0] - cam[2][0]) + (cam[2][0] - cam[1][0]) * (cam[0][1] - cam[2][1]);
        b[0] = ((cam[1][1] - cam[2][1]) * (0 - cam[2][0]) + (cam[2][0] - cam[1][0]) * (0 - cam[2][1])) / det;
        b[1] = ((cam[2][1] - cam[0][1]) * (0 - cam[2][0]) + (cam[0][0] - cam[2][0]) * (0 - cam[2][1])) / det;
        b[2] = 1 - b[0] - b[1];
        for (j = 0; j < 3; j++) {
            struct vin v;
            struct vout o;
            memset(&v, 0, sizeof v);
            set4(v.pos, tri[j][0], tri[j][1], tri[j][2], 1);
            v.normal[0] = 0.8f; v.normal[2] = 0.7f;
            run_vs(&sc, &p, &v, &o);
            for (k = 0; k < 4; k++) acc[k] += b[j] * o.tc[0][k];
        }
        argb(e, t[i].c);
        for (k = 0; k < 3; k++)
            CHECK(fabsf(sat(acc[k]) - e[k]) <= 1.5f / 255, "texgen %#x: got " V4 " Windows %06x", t[i].tci, A4(acc), t[i].c);
        unbuild(&p);
    }
    printf("  generated texcoords: 4 Windows cases\n");
}

/* test_texture_transform_flags, FFP and FFP+CAMERASPACENORMAL vertex
 * modes with a ps_2_0 shader that outputs t0: the swapped identity matrix
 * reverses the components. Expected values as recorded from Windows. */
static void test_windows_ttff(void)
{
    static const u32 flags[] = { 0, 1, 2, 3, 4, 0x100, 0x101, 0x102, 0x103, 0x104, 0xffffffffu & ~0x100u, 0xffffffffu, 0xffffff03u };
    static const float tc[4] = { 0.8f, 0.2f, 0.4f, 0.5f }, nrm[3] = { 0.1f, 0.3f, 0.6f };
    u32 cnt, mode, i, n = 0;
    for (cnt = 1; cnt <= 4; cnt++)
        for (mode = 0; mode < 2; mode++)
            for (i = 0; i < NV_ARRAY_SIZE(flags); i++) {
                struct scene sc;
                struct progs p;
                struct vin v;
                struct vout o;
                float expect[4] = { 0, 0, 0, 0 };
                u32 f = flags[i], c = f & ~0x100u, k;
                scene_init(&sc);
                sc.s.lighting = 0;
                sc.s.decl = FF_DECL_NORMAL;
                sc.s.decl_tc_dims[0] = (u8)cnt;
                sc.s.ps_is_ff = 0;
                sc.s.tss[0].ttff = f;
                sc.s.tss[0].texcoordindex = mode ? FF_D3DTSS_TCI_CAMERASPACENORMAL : 0;
                memset(&sc.tex[0], 0, sizeof sc.tex[0]);
                sc.tex[0].m[3] = sc.tex[0].m[6] = sc.tex[0].m[9] = sc.tex[0].m[12] = 1.0f;
                if (c >= 2 && c <= 4) {
                    float attr[4] = { 0, 0, 0, 0 };
                    u32 na = mode ? 3 : cnt;
                    memcpy(attr, mode ? nrm : tc, na * sizeof(float));
                    if (na < 4) attr[na] = 1.0f;
                    for (k = 0; k < c; k++) expect[k] = attr[3 - k];
                    if (f == 0x102) expect[3] = expect[1];
                    else if (f == 0x103) expect[3] = expect[2];
                } else {
                    memcpy(expect, mode ? nrm : tc, (mode ? 3 : cnt) * sizeof(float));
                    if (f & 0x100) expect[3] = mode ? nrm[2] : tc[cnt - 1];
                }
                if (build(&sc, &p)) { CHECK(0, "ttff: build"); unbuild(&p); continue; }
                memset(&v, 0, sizeof v);
                set4(v.pos, 0, 0, 0.5f, 1);
                memcpy(v.normal, nrm, sizeof nrm);
                memcpy(v.tc[0], tc, sizeof tc);
                run_vs(&sc, &p, &v, &o);
                CHECK(close4(o.tc[0], expect, 1e-6f), "ttff %#x attr %u %s: got " V4 " Windows " V4,
                      f, cnt, mode ? "normal" : "texcoord", A4(o.tc[0]), A4(expect));
                unbuild(&p);
                n++;
            }
    printf("  texture transform flags: %u Windows cases\n", n);
}

/* ================================================== reference-only cases */

static void basic_scene(struct scene *sc)
{
    int i;
    scene_init(sc);
    /* a rotated, scaled world and a rigid view, perspective projection */
    sc->world[0].m[0] = 0.8f; sc->world[0].m[1] = 0.3f; sc->world[0].m[4] = -0.3f; sc->world[0].m[5] = 0.9f;
    sc->world[0].m[10] = 1.2f; sc->world[0].m[12] = 0.5f; sc->world[0].m[13] = -0.2f; sc->world[0].m[14] = 3.0f;
    sc->view.m[0] = 0.6f; sc->view.m[2] = -0.8f; sc->view.m[8] = 0.8f; sc->view.m[10] = 0.6f; sc->view.m[14] = 2.0f;
    sc->proj.m[0] = 1.5f; sc->proj.m[5] = 2.0f; sc->proj.m[10] = 1.01f; sc->proj.m[11] = 1.0f;
    sc->proj.m[14] = -0.1f; sc->proj.m[15] = 0.0f;
    for (i = 1; i < NPAL; i++) {
        sc->world[i] = sc->world[0];
        sc->world[i].m[12] += 0.3f * i; sc->world[i].m[0] += 0.1f * i; sc->world[i].m[9] = 0.05f * i;
    }
    set4(sc->ambient, 0.1f, 0.15f, 0.2f, 1);
    set4(sc->mat_diffuse, 0.8f, 0.6f, 0.4f, 0.7f);
    set4(sc->mat_ambient, 0.3f, 0.3f, 0.5f, 1);
    set4(sc->mat_specular, 0.9f, 0.9f, 0.7f, 0.5f);
    set4(sc->mat_emissive, 0.05f, 0, 0.1f, 0);
    sc->power = 12.0f;
    sc->s.decl = FF_DECL_NORMAL | FF_DECL_DIFFUSE | FF_DECL_SPECULAR;
    sc->s.decl_tc_dims[0] = 2; sc->s.decl_tc_dims[1] = 3;
}

static void basic_vertex(struct vin *v)
{
    memset(v, 0, sizeof *v);
    set4(v->pos, 0.3f, -0.4f, 0.5f, 0.37f);        /* w must be ignored */
    v->normal[0] = 0.2f; v->normal[1] = 0.5f; v->normal[2] = -0.8f;
    set4(v->diffuse, 0.9f, 0.5f, 0.2f, 0.6f);
    set4(v->specular, 0.1f, 0.4f, 0.3f, 0.8f);
    set4(v->tc[0], 0.25f, 0.75f, 0, 0);
    set4(v->tc[1], 0.4f, -0.3f, 0.6f, 0);
    set4(v->tc[2], 0.1f, 0.2f, 0.3f, 0.4f);
    set4(v->weights, 0.3f, 0.25f, 0.15f, 0);
    set4(v->indices, 5, 2, 7, 1);
    v->psize = 6.0f;
}

static void set_light(struct light *l, u32 type, float x, float y, float z, float dx, float dy, float dz)
{
    memset(l, 0, sizeof *l);
    l->type = type;
    set4(l->diffuse, 0.9f, 0.8f, 0.7f, 1); set4(l->specular, 0.6f, 0.7f, 0.8f, 0.5f); set4(l->ambient, 0.1f, 0.2f, 0.05f, 1);
    l->pos[0] = x; l->pos[1] = y; l->pos[2] = z;
    l->dir[0] = dx; l->dir[1] = dy; l->dir[2] = dz;
    l->range = 50; l->att0 = 0.5f; l->att1 = 0.1f; l->att2 = 0.02f;
    l->falloff = 1.7f; l->theta = 0.6f; l->phi = 1.6f;
}

static void test_lights(void)
{
    static const char *names[4] = { "", "point", "spot", "directional" };
    u32 type, local, spec, mcs, n = 0;
    for (type = 1; type <= 3; type++)
        for (local = 0; local < 2; local++)
            for (spec = 0; spec < 2; spec++)
                for (mcs = 0; mcs < 3; mcs++) {
                    struct scene sc;
                    struct vin v;
                    char what[96];
                    basic_scene(&sc);
                    basic_vertex(&v);
                    sc.s.nlights = 2;
                    set_light(&sc.lights[0], type, 1.0f, 1.5f, -1.0f, -0.3f, -0.4f, 1.0f);
                    set_light(&sc.lights[1], type, -2.0f, 0.5f, 0.0f, 0.5f, -0.2f, 0.9f);
                    sc.s.light_type[0] = sc.s.light_type[1] = type;
                    sc.s.local_viewer = local;
                    sc.s.specular_enable = spec;
                    sc.s.diffuse_src = sc.s.ambient_src = sc.s.specular_src = sc.s.emissive_src = mcs;
                    sc.s.normalize_normals = local;
                    snprintf(what, sizeof what, "%s light, local %u, specular %u, sources %u", names[type], local, spec, mcs);
                    compare(what, &sc, &v, 2e-4f);
                    n++;
                }
    /* out of range point light, spot cone edges, mixed light types */
    {
        struct scene sc;
        struct vin v;
        basic_scene(&sc); basic_vertex(&v);
        sc.s.nlights = 1; sc.s.light_type[0] = 1; sc.s.specular_enable = 1;
        set_light(&sc.lights[0], 1, 1, 1, 1, 0, 0, 1);
        sc.lights[0].range = 0.5f;
        compare("point light out of range", &sc, &v, 2e-4f);
        set_light(&sc.lights[0], 2, 0, 0, -5, 0, 0, 1);
        sc.lights[0].theta = 0.01f; sc.lights[0].phi = 0.02f; sc.s.light_type[0] = 2;
        compare("spot outside the cone", &sc, &v, 2e-4f);
        sc.lights[0].theta = 3.0f; sc.lights[0].phi = 3.1f;
        compare("spot inside the cone", &sc, &v, 2e-4f);
        sc.lights[0].falloff = 0.0f; sc.lights[0].theta = 0.2f;
        compare("spot penumbra, falloff 0", &sc, &v, 2e-4f);
        sc.s.nlights = 8;
        for (n = 0; n < 8; n++) {
            set_light(&sc.lights[n], 1 + n % 3, 0.3f * n, 1.0f - 0.2f * n, -0.5f, 0.1f * n, -0.3f, 0.8f);
            sc.s.light_type[n] = 1 + n % 3;
        }
        compare("8 mixed lights", &sc, &v, 3e-4f);
        sc.s.decl &= ~FF_DECL_NORMAL;
        compare("8 lights without normals (ambient only)", &sc, &v, 3e-4f);
        /* DX6 parallel point lights: directional from the position */
        sc.s.decl |= FF_DECL_NORMAL;
        sc.s.specular_enable = 1;
        sc.s.nlights = 3;
        set_light(&sc.lights[0], FF_D3DLIGHT_PARALLELPOINT, 2, 3, -4, 0, 0, 0);
        set_light(&sc.lights[1], FF_D3DLIGHT_SPOT, 0, 0, -5, 0, 0, 1);
        set_light(&sc.lights[2], FF_D3DLIGHT_PARALLELPOINT, -1, 0.5f, -2, 0, 0, 0);
        sc.lights[0].range = 0.001f;           /* no attenuation, no range */
        sc.s.light_type[0] = sc.s.light_type[2] = FF_D3DLIGHT_PARALLELPOINT;
        sc.s.light_type[1] = FF_D3DLIGHT_SPOT;
        compare("parallel point lights", &sc, &v, 3e-4f);
    }
}

static void test_blend(void)
{
    static const u32 vb[] = { 0, 1, 2, 3, FF_D3DVBF_0WEIGHTS, FF_D3DVBF_TWEENING };
    u32 i, idx;
    for (i = 0; i < NV_ARRAY_SIZE(vb); i++)
        for (idx = 0; idx < 3; idx++) {
            struct scene sc;
            struct vin v;
            char what[64];
            basic_scene(&sc); basic_vertex(&v);
            sc.s.nlights = 1; sc.s.light_type[0] = 3; sc.s.specular_enable = 1;
            set_light(&sc.lights[0], 3, 0, 0, 0, 0.2f, -0.5f, 1);
            sc.s.vertex_blend = vb[i];
            sc.s.indexed_blend = idx != 0;
            if (idx == 1) sc.s.decl |= FF_DECL_BLENDIDX_UBYTE4;
            if (idx == 2) { sc.s.decl |= FF_DECL_BLENDIDX_COLOR; set4(v.indices, 5 / 255.0f, 2 / 255.0f, 7 / 255.0f, 1 / 255.0f); }
            if (vb[i] == FF_D3DVBF_TWEENING) {
                sc.s.decl |= FF_DECL_POSITION1 | FF_DECL_NORMAL1;
                sc.tween = 0.35f;
                v.pos1[0] = -0.2f; v.pos1[1] = 0.6f; v.pos1[2] = 0.9f;
                v.normal1[0] = 0.7f; v.normal1[1] = -0.1f; v.normal1[2] = 0.3f;
            }
            snprintf(what, sizeof what, "vertex blend %u indexed %u", vb[i], idx);
            compare(what, &sc, &v, 2e-4f);
            if (vb[i] == FF_D3DVBF_TWEENING) {
                /* tweening needs POSITION1 in the declaration: without it no tween */
                sc.s.decl &= ~(FF_DECL_POSITION1 | FF_DECL_NORMAL1);
                snprintf(what, sizeof what, "tweening without POSITION1, indexed %u", idx);
                compare(what, &sc, &v, 2e-4f);
            }
        }
}

static void test_fog_modes(void)
{
    u32 tm, vm, range, rhw, aff;
    for (tm = 0; tm < 4; tm++)
        for (vm = 0; vm < 4; vm++)
            for (range = 0; range < 2; range++)
                for (rhw = 0; rhw < 2; rhw++)
                    for (aff = 0; aff < 2; aff++) {
                        struct scene sc;
                        struct vin v;
                        char what[96];
                        basic_scene(&sc); basic_vertex(&v);
                        sc.s.fog_enable = 1; sc.s.fog_table_mode = tm; sc.s.fog_vertex_mode = vm; sc.s.range_fog = range;
                        if (rhw) { sc.s.decl |= FF_DECL_XYZRHW; set4(v.pos, 100, 50, 0.3f, 0.25f); }
                        if (aff) { sc.proj = ident(); sc.proj.m[10] = 0.5f; sc.proj.m[14] = 0.1f; }
                        sc.fog_start = 0.5f; sc.fog_end = 6.0f; sc.fog_density = 0.4f;
                        set4(sc.fog_color, 0.3f, 0.6f, 0.9f, 1);
                        snprintf(what, sizeof what, "fog table %u vertex %u range %u rhw %u affine %u", tm, vm, range, rhw, aff);
                        compare(what, &sc, &v, 2e-4f);
                    }
    {   /* start == end: vertex fog fogs everything */
        struct scene sc;
        struct vin v;
        basic_scene(&sc); basic_vertex(&v);
        sc.s.fog_enable = 1; sc.s.fog_vertex_mode = FF_D3DFOG_LINEAR;
        sc.fog_start = sc.fog_end = 2.0f;
        set4(sc.fog_color, 0.3f, 0.6f, 0.9f, 1);
        compare("linear vertex fog, start == end", &sc, &v, 2e-4f);
    }
}

/* OpenGL's fog (GL 1.1 section 3.10, GL_NV_fog_distance, GL 1.4's fog
 * coordinate; keys.h ff_fog_distance) on Direct3D's table-fog formulas: the
 * three modes by the three distance modes and the fog coordinate at eye
 * positions in front of the eye, behind it, to the side, under a GL-style
 * frustum (w_clip = -z_eye) and an orthographic projection (the fog
 * coordinate negative, 0 and beyond the end among them); then the
 * fragments between a vertex behind the eye plane and one in front of it
 * (a floor the eye stands on, clipped by the near plane: the clipper's new
 * vertex and every fragment take the attributes interpolated), against the
 * distance of the interpolated eye position: |z| taken per fragment, not
 * interpolated from per-vertex |z|; the fog coordinate interpolated as it
 * is, through 0 (no absolute value). */
static void gl_fog_scene(struct scene *sc, u32 tm, u32 dist, int ortho)
{
    basic_scene(sc);
    sc->proj = ident();
    if (ortho) {                /* glOrtho(-4, 4, -3, 3, -10, 10) as a D3D (row-vector) matrix */
        sc->proj.m[0] = 0.25f; sc->proj.m[5] = 1.0f / 3.0f; sc->proj.m[10] = -0.1f;
    } else {                    /* glFrustum(-1, 1, -0.75, 0.75, 1, 50) transposed: w = -z_eye */
        sc->proj.m[0] = 1.0f; sc->proj.m[5] = 1.0f / 0.75f; sc->proj.m[10] = -51.0f / 49.0f; sc->proj.m[11] = -1.0f;
        sc->proj.m[14] = -100.0f / 49.0f; sc->proj.m[15] = 0.0f;
    }
    sc->s.lighting = 0;
    sc->s.fog_enable = 1;
    sc->s.fog_table_mode = tm;
    sc->fog_distance = dist;
    sc->fog_start = 1.5f; sc->fog_end = 9.0f; sc->fog_density = 0.35f;
    set4(sc->fog_color, 0.25f, 0.5f, 1.0f, 1);
}

static void test_gl_fog(void)
{
    static const u32 tms[3] = { FF_D3DFOG_LINEAR, FF_D3DFOG_EXP, FF_D3DFOG_EXP2 };
    static const u32 dists[4] = { FF_FOGDIST_EYE_PLANE_ABS, FF_FOGDIST_EYE_PLANE, FF_FOGDIST_EYE_RADIAL,
                                  FF_FOGDIST_COORD };
    static const float eye[6][3] = { { 0.3f, -0.2f, -4.0f }, { 2.5f, 1.5f, -7.5f }, { -6.0f, 0.5f, -2.0f },
                                     { 0.1f, 0.2f, 3.0f }, { 0.0f, 0.0f, -0.5f }, { 1.0f, -3.0f, -20.0f } };
    static const float coord[6] = { 3.25f, -2.0f, 0.0f, 12.5f, 1.5f, -0.75f };
    u32 i, j, k, ortho, n = 0, nf = 0;
    for (i = 0; i < 3; i++)
        for (j = 0; j < 4; j++)
            for (ortho = 0; ortho < 2; ortho++)
                for (k = 0; k < 6; k++) {
                    struct scene sc;
                    struct vin v;
                    char what[96];
                    gl_fog_scene(&sc, tms[i], dists[j], (int)ortho);
                    /* world and view the identity: the object position is the eye position */
                    sc.world[0] = ident();
                    sc.view = ident();
                    basic_vertex(&v);
                    set4(v.pos, eye[k][0], eye[k][1], eye[k][2], 1);
                    v.fog = coord[k];
                    snprintf(what, sizeof what, "GL fog: table %u, distance %u, %s, eye (%g %g %g)", tms[i], dists[j],
                             ortho ? "ortho" : "frustum", (double)eye[k][0], (double)eye[k][1], (double)eye[k][2]);
                    compare(what, &sc, &v, 2e-4f);
                    n++;
                }
    /* fragments between a vertex behind the eye plane (z_eye +2) and one in
     * front of it (-6): the vertex outputs interpolated linearly, as the
     * clipper and the rasteriser do (z_eye is affine in eye space, so the
     * interpolated value is the fragment's) */
    for (i = 0; i < 3; i++)
        for (j = 0; j < 4; j++) {
            struct scene sc;
            struct progs p;
            struct vin a, b;
            struct vout oa, ob;
            float t;
            gl_fog_scene(&sc, tms[i], dists[j], 0);
            sc.world[0] = ident();
            sc.view = ident();
            basic_vertex(&a);
            basic_vertex(&b);
            set4(a.pos, 1.0f, -1.5f, 2.0f, 1);
            set4(b.pos, -0.5f, -1.5f, -6.0f, 1);
            a.fog = -3.0f;              /* the fog coordinate through 0: as it is per fragment */
            b.fog = 7.0f;
            if (build(&sc, &p)) { CHECK(0, "GL fog across the eye plane: build"); unbuild(&p); continue; }
            CHECK(p.vk.fog == FFVS_FOG_DEPTH &&
                  p.vk.fog_eye == (dists[j] == FF_FOGDIST_EYE_RADIAL ? FFVS_FOGEYE_RADIAL
                                   : dists[j] == FF_FOGDIST_COORD ? FFVS_FOGEYE_COORD : FFVS_FOGEYE_Z) &&
                  p.pk.fog_abs == (dists[j] == FF_FOGDIST_EYE_PLANE_ABS),
                  "GL fog keys: table %u distance %u: vs fog %u eye %u, ps abs %u", tms[i], dists[j], p.vk.fog,
                  p.vk.fog_eye, p.pk.fog_abs);
            if (run_vs(&sc, &p, &a, &oa) || run_vs(&sc, &p, &b, &ob)) {
                CHECK(0, "GL fog across the eye plane: vs run");
                unbuild(&p);
                continue;
            }
            for (t = 0.05f; t < 1.0f; t += 0.1f) {
                struct vout ro, rb;
                struct pin in;
                float got[4], want[4], ze = (1 - t) * 2.0f + t * -6.0f, d;
                u32 c;
                memset(&in, 0, sizeof in);
                for (c = 0; c < 4; c++) in.diffuse[c] = (1 - t) * oa.diffuse[c] + t * ob.diffuse[c];
                in.fog = (1 - t) * oa.fog + t * ob.fog;
                if (run_ps(&sc, &p, &in, got)) { CHECK(0, "GL fog across the eye plane: ps run"); break; }
                /* the reference: GL's distance of the fragment */
                ref_vs(&sc, &a, &ro);
                ref_vs(&sc, &b, &rb);
                if (dists[j] == FF_FOGDIST_EYE_RADIAL) d = (1 - t) * ro.fog + t * rb.fog;   /* per vertex, interpolated */
                else if (dists[j] == FF_FOGDIST_COORD) d = (1 - t) * a.fog + t * b.fog;     /* GL 1.4: as it is */
                else d = dists[j] == FF_FOGDIST_EYE_PLANE_ABS ? fabsf(ze) : ze;
                {
                    float f = tms[i] == FF_D3DFOG_LINEAR ? (sc.fog_end - d) / (sc.fog_end - sc.fog_start)
                            : tms[i] == FF_D3DFOG_EXP ? expf(-d * sc.fog_density)
                            : expf(-(d * sc.fog_density) * (d * sc.fog_density));
                    f = sat(f);
                    for (c = 0; c < 3; c++) want[c] = f * in.diffuse[c] + (1 - f) * sc.fog_color[c];
                    want[3] = in.diffuse[3];
                }
                checks++;
                if (!close4(want, got, 2e-4f)) {
                    printf("FAIL GL fog across the eye plane: table %u distance %u t %.2f: colour ref " V4 " got " V4 "\n",
                           tms[i], dists[j], (double)t, A4(want), A4(got));
                    fails++;
                }
                nf++;
            }
            unbuild(&p);
        }
    printf("  GL fog: %u vertices (3 modes x 4 sources x frustum/ortho), %u fragments across the eye plane\n", n, nf);
}

/* OpenGL's lighting (GL 1.1 section 2.13.1; keys.h ff_gl_vertex, the
 * key's gl_light) on Direct3D's light types as gl/ffmap.c maps GL's
 * lights: directional (w = 0), point, spot (a cutoff other than 180); the
 * eye space is the view space (modelview = world, view the identity),
 * under a GL frustum. Every light type with and without a local viewer,
 * specular, the single colour (GLL_SUMSPEC), the colour material on every
 * source; spot cutoffs and exponents around the cone's edge; shininess 0
 * where N.H < 0 (0^0 = 1); attenuation far away (no range). */
static void gl_light_scene(struct scene *sc, u32 flags)
{
    basic_scene(sc);
    sc->view = ident();
    sc->proj = ident();
    sc->proj.m[0] = 1.0f; sc->proj.m[5] = 1.0f / 0.75f; sc->proj.m[10] = -51.0f / 49.0f; sc->proj.m[11] = -1.0f;
    sc->proj.m[14] = -100.0f / 49.0f; sc->proj.m[15] = 0.0f;
    sc->world[0].m[14] = -6.0f;                         /* in front of the eye */
    sc->glv.light = (u8)flags;
    sc->s.lighting = 1;
    sc->s.decl = FF_DECL_NORMAL | FF_DECL_DIFFUSE;      /* gl/ has no second colour */
    sc->s.ambient_src = sc->s.diffuse_src = sc->s.specular_src = sc->s.emissive_src = FF_D3DMCS_MATERIAL;
}

static void gl_set_light(struct light *l, u32 type, float x, float y, float z, float dx, float dy, float dz,
                         float cutoff, float exponent)
{
    set_light(l, type, x, y, z, dx, dy, dz);
    l->range = 0.0f;            /* none in GL: must not matter */
    l->gl_cutoff = cutoff;
    l->gl_exponent = exponent;
}

static void test_gl_lighting(void)
{
    static const char *names[4] = { "", "point", "spot", "directional" };
    static const u32 flags[3] = { FFVS_GLL_MODEL, FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC, FFVS_GLL_SUMSPEC };
    u32 type, local, spec, mcs, f, n = 0;
    for (f = 0; f < 3; f++)
        for (type = 1; type <= 3; type++)
            for (local = 0; local < 2; local++)
                for (spec = 0; spec < 2; spec++)
                    for (mcs = 0; mcs < 2; mcs++) {
                        struct scene sc;
                        struct vin v;
                        char what[128];
                        gl_light_scene(&sc, flags[f]);
                        basic_vertex(&v);
                        sc.s.nlights = 2;
                        gl_set_light(&sc.lights[0], type, 1.0f, 1.5f, -3.0f, -0.3f, -0.4f, -1.0f, 1.2f, 3.0f);
                        gl_set_light(&sc.lights[1], type, -2.0f, 0.5f, 1.0f, 0.5f, -0.2f, -0.9f, 0.9f, 0.0f);
                        sc.s.light_type[0] = sc.s.light_type[1] = type;
                        sc.s.local_viewer = local;
                        sc.s.specular_enable = spec;
                        if (mcs) sc.s.ambient_src = sc.s.diffuse_src = sc.s.specular_src = sc.s.emissive_src = FF_D3DMCS_COLOR1;
                        sc.s.normalize_normals = local;
                        snprintf(what, sizeof what, "GL lighting %u: %s light, local %u, specular %u, colour material %u",
                                 flags[f], names[type], local, spec, mcs);
                        compare(what, &sc, &v, 2e-4f);
                        n++;
                    }
    /* the spot's cone: rho against cos(cutoff) on both sides, exponent 0 and 128 */
    {
        static const float cut[4] = { 0.05f, 0.4f, 1.0f, 1.5f }, ex[3] = { 0.0f, 1.0f, 128.0f };
        u32 i, j;
        for (i = 0; i < 4; i++)
            for (j = 0; j < 3; j++) {
                struct scene sc;
                struct vin v;
                char what[96];
                gl_light_scene(&sc, FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC);
                basic_vertex(&v);
                sc.s.nlights = 1;
                sc.s.specular_enable = 1;
                sc.s.light_type[0] = FF_D3DLIGHT_SPOT;
                gl_set_light(&sc.lights[0], FF_D3DLIGHT_SPOT, 0.0f, 0.0f, 0.0f, 0.1f, -0.1f, -1.0f, cut[i], ex[j]);
                snprintf(what, sizeof what, "GL spot: cutoff %.2f, exponent %g", (double)cut[i], (double)ex[j]);
                compare(what, &sc, &v, 2e-4f);
                n++;
            }
    }
    /* shininess 0 with N.H < 0 and N.L > 0: GL's 0^0 = 1 */
    {
        struct scene sc;
        struct vin v;
        gl_light_scene(&sc, FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC);
        basic_vertex(&v);
        sc.world[0] = ident();
        sc.world[0].m[14] = -6.0f;
        v.normal[0] = 0.0f; v.normal[1] = 0.0f; v.normal[2] = -1.0f;     /* facing away from the viewer */
        sc.s.nlights = 1;
        sc.s.specular_enable = 1;
        sc.power = 0.0f;
        sc.s.light_type[0] = FF_D3DLIGHT_DIRECTIONAL;
        gl_set_light(&sc.lights[0], FF_D3DLIGHT_DIRECTIONAL, 0, 0, 0, 0.6f, 0.0f, 0.8f, 0, 0);   /* L = (-0.6, 0, -0.8) */
        compare("GL lighting: shininess 0 where N.H < 0", &sc, &v, 2e-4f);
        /* a point light far away: no range in GL */
        sc.power = 10.0f;
        sc.s.light_type[0] = FF_D3DLIGHT_POINT;
        gl_set_light(&sc.lights[0], FF_D3DLIGHT_POINT, 300.0f, 20.0f, -400.0f, 0, 0, 0, 0, 0);
        sc.lights[0].att0 = 0.0f; sc.lights[0].att1 = 0.002f; sc.lights[0].att2 = 0.0f;
        v.normal[0] = 0.5f; v.normal[2] = 0.5f;
        compare("GL lighting: a point light 500 units away", &sc, &v, 2e-4f);
        /* a normal of length 2.5 without normalisation: N.L above 1 lights more in GL */
        sc.s.light_type[0] = FF_D3DLIGHT_DIRECTIONAL;
        gl_set_light(&sc.lights[0], FF_D3DLIGHT_DIRECTIONAL, 0, 0, 0, 0.0f, 0.0f, -1.0f, 0, 0);
        set4(sc.lights[0].diffuse, 0.2f, 0.3f, 0.1f, 1);
        v.normal[0] = 0.0f; v.normal[1] = 0.0f; v.normal[2] = 2.5f;
        sc.s.normalize_normals = 0;
        compare("GL lighting: a long normal, N.L 2.5", &sc, &v, 2e-4f);
        n++;
        /* eight lights of every type */
        sc.s.nlights = 8;
        for (type = 0; type < 8; type++) {
            u32 t = 1 + type % 3;
            gl_set_light(&sc.lights[type], t, 0.3f * type, 1.0f - 0.2f * type, -2.0f, 0.1f * type, -0.3f, -0.8f,
                         0.3f + 0.1f * type, (float)type);
            sc.s.light_type[type] = t;
        }
        sc.s.local_viewer = 1;
        compare("GL lighting: 8 lights", &sc, &v, 3e-4f);
        n += 3;
    }
    printf("  GL lighting: %u vertices against GL 1.1 2.13.1\n", n);
}

/* OpenGL's texture coordinate generation (GL 1.1 2.10.4,
 * ARB_texture_cube_map; keys.h ff_gl_vertex, the key's tc_glgen): every
 * mode on every component it may have, mixtures, a 2D stage and a cube
 * stage, with GL's texture matrix (COUNT4) and its projection (PROJECTED
 * divides by q), with and without the normal normalised, a source set of
 * 2 and of 4 components; against the reference from the specification. */
static void test_gl_texgen(void)
{
    static const u8 sets[][2][4] = {
        { { 1, 1, 1, 1 }, { 1, 1, 1, 1 } },     /* all OBJECT_LINEAR */
        { { 2, 2, 2, 2 }, { 2, 2, 2, 2 } },     /* all EYE_LINEAR */
        { { 3, 3, 0, 0 }, { 4, 4, 4, 0 } },     /* sphere map; reflection map */
        { { 5, 5, 5, 0 }, { 5, 5, 5, 2 } },     /* normal map; with q eye linear */
        { { 3, 1, 2, 0 }, { 4, 5, 1, 2 } },     /* mixtures */
        { { 0, 2, 0, 1 }, { 0, 0, 4, 0 } },     /* single components */
    };
    static const float pl[4][4] = { { 0.5f, 0.1f, -0.2f, 0.3f }, { -0.1f, 0.4f, 0.25f, 0.6f },
                                    { 0.2f, -0.3f, 0.15f, 0.1f }, { 0.05f, 0.02f, -0.1f, 1.2f } };
    u32 s, x, nz, dims, n = 0;
    for (s = 0; s < NV_ARRAY_SIZE(sets); s++)
        for (x = 0; x < 3; x++)
            for (nz = 0; nz < 2; nz++)
                for (dims = 2; dims <= 4; dims += 2) {
                    struct scene sc;
                    struct vin v;
                    char what[96];
                    u32 i, c;
                    gl_light_scene(&sc, 0);
                    sc.s.lighting = 0;
                    sc.npal = 1;
                    sc.world[0].m[12] = 0.4f;
                    basic_vertex(&v);
                    set4(v.tc[0], 0.25f, 0.75f, -0.5f, 2.0f);
                    set4(v.tc[1], 0.4f, -0.3f, 0.6f, 0.5f);
                    sc.s.decl_tc_dims[0] = sc.s.decl_tc_dims[1] = (u8)dims;
                    sc.s.normalize_normals = nz;
                    make_tex(&sc, 0, IR_TEX_2D, 0);
                    make_tex(&sc, 1, IR_TEX_CUBE, 0);
                    sc.s.tss[1].colorop = FF_D3DTOP_MODULATE;
                    sc.s.tss[1].colorarg1 = FF_D3DTA_TEXTURE;
                    sc.s.tss[1].colorarg2 = FF_D3DTA_CURRENT;
                    for (i = 0; i < 2; i++) {
                        for (c = 0; c < 4; c++) {
                            sc.glv.texgen[i][c] = sets[s][i][c];
                            memcpy(sc.gl_plane[i][c], pl[(c + i) % 4], 16);
                        }
                        /* GL's texture matrix: none, an affine one, a projective one */
                        if (x) {
                            sc.tex[i].m[0] = 0.8f; sc.tex[i].m[1] = 0.2f; sc.tex[i].m[4] = -0.3f; sc.tex[i].m[5] = 1.1f;
                            sc.tex[i].m[12] = 0.25f; sc.tex[i].m[13] = -0.5f; sc.tex[i].m[14] = 0.1f;
                            if (x == 2) { sc.tex[i].m[3] = 0.3f; sc.tex[i].m[7] = -0.2f; sc.tex[i].m[15] = 1.5f; }
                            sc.s.tss[i].ttff = FF_D3DTTFF_COUNT4 | (x == 2 ? FF_D3DTTFF_PROJECTED : 0);
                        }
                    }
                    snprintf(what, sizeof what, "GL texgen set %u, matrix %u, normalised %u, %u components", s, x, nz,
                             dims);
                    compare(what, &sc, &v, 3e-4f);
                    n++;
                }
    printf("  GL texgen: %u vertices against GL 1.1 2.10.4 and ARB_texture_cube_map\n", n);
}

/* The fixed-function pixel program behind an application vertex shader:
 * table fog takes the depth from the fragment position (key fog_pos,
 * FFPS_C_FOGSEL), vertex fog the factor from oFog, else oD1.w, else 0.
 * No FF vertex program: the pixel inputs are given directly. */
/* D3DRS_DITHERENABLE into a 16-bpp target (frontend/dither.c): every
 * pixel of an 8x8 block against ref_ps's table, with and without fog,
 * pixel centres at x + 0.5 and at x; then what the G92's ROP makes of it
 * (an 8-bit value, its top bits; docs/history/hardware-2026-12-13.md 2026-11-10), both as exact
 * rounding to 8 bits and as the measured near-half-way behaviour
 * (truncation to 12 bits first): every
 * 8-bit value of every channel at every 4x4 position is the ideal
 * floor(v n + (M + 0.5) / 16), so a value the target holds exactly
 * stays, any other one averages to itself within 1/32 step over each
 * 4x4 block, and only the two nearest steps appear. */
static void test_dither(void)
{
    static const float cols[][4] = {
        { 0.5f, 0.5f, 0.5f, 0.3f }, { 0.1f, 0.2f, 0.3f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 0.0f },
        { 10.0f / 31.0f, 21.0f / 63.0f, 7.0f / 15.0f, 0.5f }
    };
    u32 mode, fog, ci, x, y, centre, k, g;
    for (mode = FFPS_DITHER_565; mode <= FFPS_DITHER_444; mode++)
        for (fog = 0; fog < 2; fog++) {
            struct scene sc;
            struct progs p;
            struct sh_diag d;
            u8 order[8];
            char what[96];
            float n[3];
            basic_scene(&sc);
            sc.s.lighting = 0;
            sc.s.dither_enable = 1;
            sc.s.rt_dither = mode;
            if (fog) { sc.s.fog_enable = 1; set4(sc.fog_color, 0.3f, 0.6f, 0.9f, 1); }
            n[0] = n[2] = mode == FFPS_DITHER_444 ? 15.0f : 31.0f;
            n[1] = mode == FFPS_DITHER_565 ? 63.0f : n[0];
            snprintf(what, sizeof what, "dither %u, fog %u", (unsigned)mode, (unsigned)fog);
            memset(&p, 0, sizeof p);
            ff_build_keys(&sc.s, NULL, &p.pk, order);
            fill_consts(&sc, order, 0);
            CHECK(p.pk.dither == mode, "%s: key dither %u", what, p.pk.dither);
            if (sh_build_ffps(&p.pk, &p.ps, &d)) { CHECK(0, "%s: ffps: %s", what, d.msg); continue; }
            p.have_ps = 1;
            CHECK(ir_find_input(&p.ps, IR_SEM_POSITION, 0) >= 0, "%s: no position input", what);
            for (ci = 0; ci < NV_ARRAY_SIZE(cols); ci++)
                for (centre = 0; centre < 2; centre++)
                    for (y = 0; y < 8; y++)
                        for (x = 0; x < 8; x++) {
                            struct pin in;
                            float c[4], r[4];
                            memset(&in, 0, sizeof in);
                            memcpy(in.diffuse, cols[ci], 16);
                            in.fog = 0.75f;
                            set4(in.pos, (float)x + (centre ? 0.5f : 0.0f), (float)y + (centre ? 0.5f : 0.0f), 0.5f, 1.0f);
                            if (run_ps(&sc, &p, &in, c)) { CHECK(0, "%s: ps run", what); continue; }
                            ref_ps(&sc, &in, r);
                            checks++;
                            if (!close4(c, r, 1e-5f)) {
                                fails++;
                                printf("FAIL %s, colour %u, pixel (%u, %u)%s: ref " V4 " got " V4 "\n", what, (unsigned)ci,
                                       (unsigned)x, (unsigned)y, centre ? "" : " at the integer", A4(r), A4(c));
                            }
                        }
            /* the ROP's view: a gradient of 256 values per channel over 4x4 blocks */
            if (!fog)
                for (g = 0; g < 256; g++) {
                    float v = (float)g / 255.0f, sum[3] = { 0, 0, 0 };
                    u32 lo[3], hi[3];
                    for (k = 0; k < 3; k++) { lo[k] = 1000; hi[k] = 0; }
                    for (y = 0; y < 4; y++)
                        for (x = 0; x < 4; x++) {
                            struct pin in;
                            float c[4];
                            memset(&in, 0, sizeof in);
                            set4(in.diffuse, v, v, v, 1);
                            set4(in.pos, (float)x + 0.5f, (float)y + 0.5f, 0.5f, 1.0f);
                            if (run_ps(&sc, &p, &in, c)) { CHECK(0, "%s: ps run", what); continue; }
                            for (k = 0; k < 3; k++) {
                                static const int bm[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
                                float r8 = floorf(sat(c[k]) * 255.0f + 0.5f);
                                float r12 = floorf(floorf(sat(c[k]) * 4096.0f) / 4096.0f * 255.0f + 0.5f);
                                u32 sh8 = n[k] == 15.0f ? 4 : n[k] == 31.0f ? 3 : 2;
                                u32 q = (u32)r8 >> sh8;
                                u32 ideal = (u32)floorf(v * n[k] + ((float)bm[y][x] + 0.5f) / 16.0f);
                                checks++;
                                if (q != ideal || ((u32)r12 >> sh8) != ideal) {
                                    fails++;
                                    printf("FAIL %s: value %u/255 channel %u at (%u, %u): the ROP writes %u (255 c = %.4f), "
                                           "ideal %u\n", what, (unsigned)g, (unsigned)k, (unsigned)x, (unsigned)y,
                                           (unsigned)q, (double)(c[k] * 255.0f), (unsigned)ideal);
                                }
                                sum[k] += (float)q;
                                if (q < lo[k]) lo[k] = q;
                                if (q > hi[k]) hi[k] = q;
                            }
                        }
                    for (k = 0; k < 3; k++) {
                        float want = v * n[k], avg = sum[k] / 16.0f, fl = floorf(want + 1e-4f);
                        int exact = fabsf(want - floorf(want + 0.5f)) < 1e-4f;
                        checks++;
                        if (exact ? (lo[k] != hi[k] || (float)lo[k] != floorf(want + 0.5f))
                                  : (fabsf(avg - want) > 1.0f / 32.0f + 1e-3f || (float)lo[k] < fl || (float)hi[k] > fl + 1.0f)) {
                            fails++;
                            printf("FAIL %s: value %u/255 channel %u: steps %u..%u, average %.4f for %.4f\n", what, (unsigned)g,
                                   (unsigned)k, (unsigned)lo[k], (unsigned)hi[k], (double)avg, (double)want);
                        }
                    }
                }
            unbuild(&p);
        }
}

/*
 * The dither of a blended draw (ffps_key.dblend, frontend/dither.c): the
 * program's output against ref_ps's formula, then what the card makes of
 * it with ONE, INVSRCALPHA. db_store is the card's rule as dither.h has
 * it: the source cut to 12 bits and rounded to 8, the sum rounded to 8,
 * the top bits kept. The card reads the stored level back with its bits
 * repeated. What is asked below holds for q / n too (rep 0).
 * In levels of the channel, over a background dithered itself:
 *
 *   alpha 0    changes no level, whatever the colour and the place
 *   alpha 1    is the ideal dither at 99 % of the values or more
 *   any alpha  each 4x4 block is within 0.4 + 0.9 d of the exact blend,
 *              d the distance of the layer from the result (0..1): the
 *              program does not know what it is drawn over
 *   a step     of 1/100 in alpha moves the block by no more than the
 *              exact blend does plus 0.35 (5 bits) or 0.5 (6) between
 *              colours of 10 to 140, and 0.5 or 0.6 elsewhere
 */
struct dbprog {
    struct scene sc;
    struct progs p;
};

static int db_build(struct dbprog *b, u32 mode, u32 fog)
{
    struct sh_diag d;
    u8 order[8];
    memset(&b->p, 0, sizeof b->p);
    basic_scene(&b->sc);
    b->sc.s.lighting = 0;
    b->sc.s.dither_enable = 1;
    b->sc.s.rt_dither = mode;
    b->sc.s.rt_dblend = FFPS_DBLEND_SRCALPHA;
    if (fog) { b->sc.s.fog_enable = 1; set4(b->sc.fog_color, 0.3f, 0.6f, 0.9f, 1); }
    ff_build_keys(&b->sc.s, NULL, &b->p.pk, order);
    fill_consts(&b->sc, order, 0);
    CHECK(b->p.pk.dither == mode && b->p.pk.dblend == FFPS_DBLEND_SRCALPHA, "blend form %u: key %u %u", (unsigned)mode,
          b->p.pk.dither, b->p.pk.dblend);
    if (sh_build_ffps(&b->p.pk, &b->p.ps, &d)) { CHECK(0, "blend form %u: ffps: %s", (unsigned)mode, d.msg); return 0; }
    b->p.have_ps = 1;
    return 1;
}

/* the program's output at the 16 places for one colour (0..1) and alpha */
static void db_run(struct dbprog *b, float c, float a, float out[16][4])
{
    u32 i;
    for (i = 0; i < 16; i++) {
        struct pin in;
        memset(&in, 0, sizeof in);
        set4(in.diffuse, c, c, c, a);
        set4(in.pos, (float)(i & 3) + 0.5f, (float)(i >> 2) + 0.5f, 0.5f, 1.0f);
        if (run_ps(&b->sc, &b->p, &in, out[i])) CHECK(0, "blend form: ps run");
        checks++;
        if (out[i][3] != a) { fails++; printf("FAIL blend form: alpha %.5f left as %.5f\n", (double)a, (double)out[i][3]); }
    }
}

static double db_back(u32 q, u32 bits, int rep)
{
    return rep ? (double)((q << (8 - bits)) | (q >> (2 * bits - 8))) : q * 255.0 / ((1u << bits) - 1u);
}

/* src: what the program writes (0..1), back: the stored level times its factor (0..255) */
static u32 db_store(double src, double back, u32 bits)
{
    double v = floor(floor(src * DBLEND_SRC) * 255.0 / DBLEND_SRC + DBLEND_ROUND);
    v = floor(v + back + DBLEND_ROUND);
    return (u32)(v < 0 ? 0 : v > 255 ? 255 : v) >> (8 - bits);
}

static const int db_bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static u32 db_ideal(double v8, u32 bits, u32 i)     /* a colour (0..255) the plain dither writes */
{
    return (u32)floor(v8 * ((1u << bits) - 1u) / 255.0 + (db_bayer[i] + 0.5) / 16.0);
}

/* a layer's output over background b (0..255): the block's mean level */
static double db_mean(float out[16][4], double a, double b, u32 ch, u32 bits, int rep)
{
    u32 i, sum = 0;
    for (i = 0; i < 16; i++) sum += db_store(out[i][ch], db_back(db_ideal(b, bits, i), bits, rep) * (1.0 - a), bits);
    return sum / 16.0;
}

static void test_dblend(void)
{
    static const float cols[][4] = {
        { 0.5f, 0.5f, 0.5f, 0.3f }, { 0.1f, 0.2f, 0.3f, 1.0f }, { 1.0f, 1.0f, 1.0f, 0.01f }, { 0.0f, 0.0f, 0.0f, 0.5f },
        { 10.0f / 31.0f, 21.0f / 63.0f, 7.0f / 15.0f, 0.02f }, { 0.9f, 0.4f, 0.7f, 0.0f }
    };
    static float out[16][4];
    u32 mode, fog, ci, i, c, a, ch, q;
    for (mode = FFPS_DITHER_565; mode <= FFPS_DITHER_444; mode++)
        for (fog = 0; fog < 2; fog++) {
            struct dbprog b;
            if (!db_build(&b, mode, fog)) continue;
            for (ci = 0; ci < NV_ARRAY_SIZE(cols); ci++)
                for (i = 0; i < 64; i++) {
                    struct pin in;
                    float o[4], r[4];
                    memset(&in, 0, sizeof in);
                    memcpy(in.diffuse, cols[ci], 16);
                    in.fog = 0.75f;
                    set4(in.pos, (float)(i & 7) + 0.5f, (float)(i >> 3) + 0.5f, 0.5f, 1.0f);
                    if (run_ps(&b.sc, &b.p, &in, o)) { CHECK(0, "blend form: ps run"); continue; }
                    ref_ps(&b.sc, &in, r);
                    checks++;
                    if (!close4(o, r, 1e-5f)) {
                        fails++;
                        printf("FAIL blend form %u, fog %u, colour %u, pixel (%u, %u): ref " V4 " got " V4 "\n", (unsigned)mode,
                               (unsigned)fog, (unsigned)ci, (unsigned)(i & 7), (unsigned)(i >> 3), A4(r), A4(o));
                    }
                }
            unbuild(&b.p);
        }
    /* what the card makes of it: red is the 5-bit channel, green the 6-bit one */
    {
        static const struct { int c0, c1, cs, b0, b1, bs; double jump[2]; const char *what; } set[] = {
            { 10, 140, 13, 10, 140, 13, { 0.35, 0.5 }, "10..140 over 10..140" },
            { 250, 255, 5, 10, 70, 10, { 0.5, 0.6 }, "white over dark" },
            { 0, 20, 10, 170, 250, 20, { 0.5, 0.6 }, "dark over bright" },
            { 0, 255, 15, 0, 255, 15, { 0.5, 0.6 }, "any over any" }
        };
        struct dbprog b;
        u32 changed[2] = { 0, 0 }, off[2] = { 0, 0 }, k;
        double margin[2] = { -9, -9 };
        if (!db_build(&b, FFPS_DITHER_565, 0)) return;
        for (c = 0; c < 256; c++)
            for (a = 0; a < 64; a++) {
                float al = (float)(a * 255 / 63) / 255.0f;
                db_run(&b, (float)c / 255.0f, al, out);
                for (ch = 0; ch < 2; ch++) {
                    u32 bits = 5 + ch, n = (1u << bits) - 1, rep;
                    if (a == 0)
                        for (rep = 0; rep < 2; rep++)
                            for (q = 0; q <= n; q++)
                                for (i = 0; i < 16; i++)
                                    changed[ch] += db_store(out[i][ch], db_back(q, bits, (int)rep), bits) != q;
                    if (a == 63)
                        for (i = 0; i < 16; i++) off[ch] += db_store(out[i][ch], 0.0, bits) != db_ideal(c, bits, i);
                    for (rep = 0; rep < 2; rep++)
                        for (q = 0; q < 256; q += 51) {
                            double v = q * (1.0 - al) + c * (double)al, e, dist = fabs(c - v) / 255.0;
                            e = fabs(db_mean(out, al, q, ch, bits, (int)rep) - v * n / 255.0) - 0.9 * dist;
                            if (e > margin[ch]) margin[ch] = e;
                        }
                }
            }
        for (ch = 0; ch < 2; ch++) {
            CHECK(!changed[ch], "blend form, %u bits: alpha 0 changes %u levels", (unsigned)(5 + ch), (unsigned)changed[ch]);
            CHECK(off[ch] * 100 <= 4096, "blend form, %u bits: alpha 1 is off the ideal dither at %u of 4096 values",
                  (unsigned)(5 + ch), (unsigned)off[ch]);
            CHECK(margin[ch] <= 0.4, "blend form, %u bits: a block %.3f of a level beyond 0.9 d from the exact blend",
                  (unsigned)(5 + ch), margin[ch]);
            printf("  dither of a blended draw, %u bits: alpha 1 off the ideal at %u of 4096, blocks within %.2f + 0.9 d\n",
                   (unsigned)(5 + ch), (unsigned)off[ch], margin[ch]);
        }
        for (k = 0; k < NV_ARRAY_SIZE(set); k++) {
            double worst[2] = { 0, 0 };
            int cc, bb;
            for (cc = set[k].c0; cc <= set[k].c1; cc += set[k].cs) {
                static float run[41][16][4];
                for (a = 0; a < 41; a++) db_run(&b, (float)cc / 255.0f, (float)a / 100.0f, run[a]);
                for (bb = set[k].b0; bb <= set[k].b1; bb += set[k].bs)
                    for (ch = 0; ch < 2; ch++)
                        for (q = 0; q < 2; q++) {
                            double last = 0, lastv = 0;
                            for (a = 0; a < 41; a++) {
                                double al = a / 100.0, m = db_mean(run[a], al, bb, ch, 5 + ch, (int)q);
                                double v = (bb * (1.0 - al) + cc * al) * ((1u << (5 + ch)) - 1u) / 255.0, j;
                                if (a && (j = fabs(m - last) - fabs(v - lastv)) > worst[ch]) worst[ch] = j;
                                last = m;
                                lastv = v;
                            }
                        }
            }
            for (ch = 0; ch < 2; ch++)
                CHECK(worst[ch] <= set[k].jump[ch], "blend form, %u bits, %s: a jump of %.3f of a level at a step of 1/100 in alpha",
                      (unsigned)(5 + ch), set[k].what, worst[ch]);
            printf("  dither of a blended draw, %s: largest jump %.2f of a level on 5 bits, %.2f on 6\n", set[k].what, worst[0],
                   worst[1]);
        }
        unbuild(&b.p);
    }
}

/* Transparency antialiasing's sharpened alpha (frontend/a2c.c, core/msaa.h
 * nv50_taa_sharp_*; docs/history/plans/transparency-aa-plan.md TA5b): the key's
 * a2c fields from the state, then every 8-bit alpha of the diffuse colour
 * through the program against ref_ps, for the constant widths 4, 8 and 3
 * and the derivatives' width, the smallest passing alphas 64, 128, 129 and
 * 192, one case behind the 16-bpp dither. The interpreter and the
 * simulator see one pixel (derivative 0, k = 1024); the derivatives' cases
 * also run with DSX and DSY patched to given values (the card's quads:
 * gl-gpu's taa scenes). Width 0 leaves the code as it was. */
static void a2c_patch(struct sh_ir_module *m, float dx, float dy)
{
    u32 i;
    for (i = 0; i < m->ninst; i++) {
        struct ir_inst *in = &m->insts[i];
        if (in->op != IR_OP_DSX && in->op != IR_OP_DSY) continue;
        in->src[0] = ir_src_imm(in->op == IR_OP_DSX ? dx : dy, in->op == IR_OP_DSX ? dx : dy,
                                in->op == IR_OP_DSX ? dx : dy, in->op == IR_OP_DSX ? dx : dy);
        in->op = IR_OP_MOV;
    }
}

static void test_a2c(void)
{
    static const u32 widths[4] = { 4, 8, 3, SH_PS_A2C_DERIV };
    static const u32 refs[4] = { 64, 128, 129, 192 };
    static const float der[4][2] = { { 0, 0 }, { 1.0f / 255.0f, 16.0f / 255.0f }, { -0.03f, 0.01f }, { 0.5f, 0 } };
    u32 w, r, d, a, dith, nder;
    for (w = 0; w < 4; w++)
        for (r = 0; r < 4; r++)
                for (dith = 0; dith < (w == 0 && r == 1 ? 2u : 1u); dith++) {
                    nder = widths[w] == SH_PS_A2C_DERIV ? 4u : 1u;
                    for (d = 0; d < nder; d++) {
                        struct scene sc;
                        struct progs p;
                        struct sh_diag dg;
                        u8 order[8];
                        char what[96];
                        u32 ndsx = 0, i;
                        basic_scene(&sc);
                        sc.s.lighting = 0;
                        sc.s.a2c_width = widths[w];
                        sc.s.a2c_ref = refs[r];
                        if (dith) { sc.s.dither_enable = 1; sc.s.rt_dither = FFPS_DITHER_565; }
                        sc.a2c_dx = der[d][0];
                        sc.a2c_dy = der[d][1];
                        snprintf(what, sizeof what, "a2c width %u, passing from %u%s, d (%g, %g)", (unsigned)widths[w],
                                 (unsigned)refs[r], dith ? ", dither 565" : "",
                                 (double)der[d][0], (double)der[d][1]);
                        memset(&p, 0, sizeof p);
                        ff_build_keys(&sc.s, NULL, &p.pk, order);
                        fill_consts(&sc, order, 0);
                        CHECK(p.pk.a2c == widths[w] && p.pk.a2c_ref == refs[r] && !p.pk.dblend, "%s: key %u %u", what,
                              p.pk.a2c, p.pk.a2c_ref);
                        if (sh_build_ffps(&p.pk, &p.ps, &dg)) { CHECK(0, "%s: ffps: %s", what, dg.msg); continue; }
                        p.have_ps = 1;
                        for (i = 0; i < p.ps.ninst; i++) ndsx += p.ps.insts[i].op == IR_OP_DSX || p.ps.insts[i].op == IR_OP_DSY;
                        CHECK(ndsx == (widths[w] == SH_PS_A2C_DERIV ? 2u : 0u), "%s: %u derivative instructions", what,
                              (unsigned)ndsx);
                        if (d) a2c_patch(&p.ps, der[d][0], der[d][1]);
                        for (a = 0; a < 256; a++) {
                            struct pin in;
                            float c[4], rf[4];
                            memset(&in, 0, sizeof in);
                            set4(in.diffuse, 0.25f, 0.5f, 0.75f, (float)a / 255.0f);
                            set4(in.pos, 0.5f, 0.5f, 0.5f, 1.0f);
                            if (run_ps(&sc, &p, &in, c)) { CHECK(0, "%s: ps run", what); continue; }
                            ref_ps(&sc, &in, rf);
                            checks++;
                            if (!close4(c, rf, 2e-5f)) {
                                fails++;
                                printf("FAIL %s, alpha %u/255: ref " V4 " got " V4 "\n", what, (unsigned)a, A4(rf), A4(c));
                            }
                        }
                        unbuild(&p);
                    }
                }
    /* width 0: the key and the code as without it */
    {
        struct scene sc;
        struct ffps_key k0, k1;
        u8 order[8];
        basic_scene(&sc);
        ff_build_keys(&sc.s, NULL, &k0, order);
        sc.s.a2c_ref = 128;                 /* read only with a width */
        ff_build_keys(&sc.s, NULL, &k1, order);
        checks++;
        if (memcmp(&k0, &k1, sizeof k0) || k0.a2c || k0.a2c_ref || k0.dblend) {
            fails++;
            printf("FAIL a2c width 0: the key changed\n");
        }
    }
}

/* D3DRENDERSTATE_COLORKEYENABLE with a keyed stage-0 texture
 * (shader/frontend/design.md "Colour keying"): a 1x1 texture whose texel runs
 * through every value of one channel (the others at the key), in formats with
 * 4..8 bits a channel, with and without alpha; the pixel is discarded exactly
 * when the texel is the key (or in its range), against ref_ps; the key's range
 * is the HAL's (ffconst.h: value / (2^bits - 1) -+ half a step, a missing
 * channel (-1, 2)). Also: a key range, the texture read for the key
 * alone (SELECTARG1 DIFFUSE), and the colour of a kept pixel. */
static void ck_range(struct scene *sc, const u32 bits[4], const u32 lo[4], const u32 hi[4])
{
    u32 c;
    for (c = 0; c < 4; c++) {
        float m = (float)((1u << bits[c]) - 1u);
        if (!bits[c]) { sc->ckey[0][c] = -1.0f; sc->ckey[1][c] = 2.0f; continue; }
        sc->ckey[0][c] = ((float)lo[c] - 0.5f) / m;
        sc->ckey[1][c] = ((float)hi[c] + 0.5f) / m;
    }
}

static void test_colorkey(void)
{
    static const struct { const char *name; u32 bits[4]; } f[] = {
        { "R5G6B5", { 5, 6, 5, 0 } }, { "X8R8G8B8", { 8, 8, 8, 0 } }, { "A8R8G8B8", { 8, 8, 8, 8 } },
        { "A1R5G5B5", { 5, 5, 5, 1 } }, { "A4R4G4B4", { 4, 4, 4, 4 } }
    };
    u32 fi, c, v, mode, nkill = 0, nkeep = 0;
    for (fi = 0; fi < NV_ARRAY_SIZE(f); fi++)
        for (mode = 0; mode < 3; mode++) {      /* 0 the key, 1 a range (key .. key + 2), 2 texture read for the key only */
            struct scene sc;
            struct progs p;
            struct sh_diag d;
            u8 order[8];
            char what[96];
            u32 key[4], khi[4];
            basic_scene(&sc);
            sc.s.lighting = 0;
            sc.s.colorkey_enable = 1;
            sc.s.tex_ckey = 1;
            if (mode == 2) { sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;
                             sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].alphaarg1 = FF_D3DTA_DIFFUSE; }
            for (c = 0; c < 4; c++) {
                u32 m = f[fi].bits[c] ? (1u << f[fi].bits[c]) - 1u : 0;
                key[c] = m ? (m * (c + 1)) / 5 : 0;
                khi[c] = mode == 1 && m > 2 ? key[c] + 2 : key[c];
            }
            ck_range(&sc, f[fi].bits, key, khi);
            const_tex(&sc, 0, 0);
            snprintf(what, sizeof what, "colour key %s, %s", f[fi].name, mode == 0 ? "key" : mode == 1 ? "range" : "texture not read");
            memset(&p, 0, sizeof p);
            ff_build_keys(&sc.s, NULL, &p.pk, order);
            fill_consts(&sc, order, 0);
            CHECK(p.pk.ckey == 1 && p.pk.st[0].tex == IR_TEX_2D, "%s: key ckey %u, stage 0 texture %u", what, p.pk.ckey,
                  p.pk.st[0].tex);
            if (sh_build_ffps(&p.pk, &p.ps, &d)) { CHECK(0, "%s: ffps: %s", what, d.msg); continue; }
            p.have_ps = 1;
            for (c = 0; c < 4; c++) {
                u32 m = f[fi].bits[c] ? (1u << f[fi].bits[c]) - 1u : 0;
                if (!m && c < 3) continue;
                for (v = 0; v <= (m ? m : 0); v++) {
                    struct pin in;
                    float col[4], ref[4];
                    u32 k;
                    int want;
                    for (k = 0; k < 4; k++) {
                        u32 mk = f[fi].bits[k] ? (1u << f[fi].bits[k]) - 1u : 0;
                        TEXELS[0][k] = mk ? (float)(k == c ? v : key[k]) / (float)mk : 1.0f;   /* missing alpha reads 1 */
                    }
                    /* const_tex's texel is ARGB-ordered rgba in TEXELS (r g b a) */
                    want = 1;
                    for (k = 0; k < 4; k++) {
                        u32 mk = f[fi].bits[k] ? (1u << f[fi].bits[k]) - 1u : 0;
                        u32 val = k == c ? v : key[k];
                        if (mk && (val < key[k] || val > khi[k])) want = 0;
                    }
                    memset(&in, 0, sizeof in);
                    set4(in.diffuse, 0.25f, 0.5f, 0.75f, 1.0f);
                    set4(in.tc[0], 0.5f, 0.5f, 0, 1);
                    set4(in.pos, 3.5f, 2.5f, 0.5f, 1.0f);
                    if (run_ps(&sc, &p, &in, col)) { CHECK(0, "%s: ps run", what); continue; }
                    ref_ps(&sc, &in, ref);
                    checks++;
                    if (ps_discarded != want || ref_discarded != want) {
                        fails++;
                        printf("FAIL %s: channel %u value %u (key %u..%u): program %s, reference %s, want %s\n", what,
                               (unsigned)c, (unsigned)v, (unsigned)key[c], (unsigned)khi[c], ps_discarded ? "discards" : "keeps",
                               ref_discarded ? "discards" : "keeps", want ? "discard" : "keep");
                    } else if (!want) {
                        checks++;
                        if (!close4(col, ref, 1e-5f)) {
                            fails++;
                            printf("FAIL %s: channel %u value %u kept: ref " V4 " got " V4 "\n", what, (unsigned)c,
                                   (unsigned)v, A4(ref), A4(col));
                        }
                    }
                    if (want) nkill++; else nkeep++;
                }
            }
            unbuild(&p);
        }
    /* off: COLORKEYENABLE without a keyed texture, a keyed texture without
     * COLORKEYENABLE, or stage 0 disabled: no key in the program */
    {
        struct scene sc;
        struct ffps_key pk;
        u8 order[8];
        basic_scene(&sc);
        const_tex(&sc, 0, 0xFF00FF00);
        sc.s.colorkey_enable = 1;
        ff_build_keys(&sc.s, NULL, &pk, order);
        CHECK(!pk.ckey, "COLORKEYENABLE with an unkeyed texture: key ckey %u", pk.ckey);
        sc.s.colorkey_enable = 0;
        sc.s.tex_ckey = 1;
        ff_build_keys(&sc.s, NULL, &pk, order);
        CHECK(!pk.ckey, "a keyed texture without COLORKEYENABLE: key ckey %u", pk.ckey);
        sc.s.colorkey_enable = 1;
        sc.s.tss[0].colorop = FF_D3DTOP_DISABLE;
        ff_build_keys(&sc.s, NULL, &pk, order);
        CHECK(!pk.ckey && !pk.nstages, "stage 0 disabled: key ckey %u", pk.ckey);
    }
    printf("  colour key: %u texels discarded, %u kept, as the reference\n", (unsigned)nkill, (unsigned)nkeep);
}

static void test_fog_behind_vs(void)
{
    static const struct { float z, w; } px[] = { { 0.25f, 1.0f }, { 0.6f, 0.5f }, { 0.9f, 8.0f }, { 0.05f, 0.125f } };
    u32 tm, aff, zr, i, mode;
    for (tm = FF_D3DFOG_EXP; tm <= FF_D3DFOG_LINEAR; tm++)
        for (aff = 0; aff < 2; aff++)
            for (zr = 0; zr < 2; zr++) {
                struct scene sc;
                struct progs p;
                struct sh_diag d;
                u8 order[8];
                char what[96];
                basic_scene(&sc);
                sc.s.lighting = 0;
                sc.s.vs_is_ff = 0;
                sc.s.fog_enable = 1; sc.s.fog_table_mode = tm;
                sc.fog_start = 0.2f; sc.fog_end = 3.0f; sc.fog_density = 0.7f;
                set4(sc.fog_color, 0.3f, 0.6f, 0.9f, 1);
                if (aff) { sc.proj = ident(); sc.proj.m[10] = 0.5f; sc.proj.m[14] = 0.1f; }
                if (zr) { sc.zmin = 0.2f; sc.zmax = 0.8f; }
                snprintf(what, sizeof what, "table fog %u behind a vs, affine %u, zrange %u", tm, aff, zr);
                memset(&p, 0, sizeof p);
                ff_build_keys(&sc.s, NULL, &p.pk, order);
                fill_consts(&sc, order, 0);
                CHECK(p.pk.fog == (tm == FF_D3DFOG_LINEAR ? FFPS_FOG_LINEAR : tm == FF_D3DFOG_EXP ? FFPS_FOG_EXP : FFPS_FOG_EXP2) &&
                      p.pk.fog_pos == 1, "%s: key fog %u pos %u", what, p.pk.fog, p.pk.fog_pos);
                if (sh_build_ffps(&p.pk, &p.ps, &d)) { CHECK(0, "%s: ffps: %s", what, d.msg); continue; }
                p.have_ps = 1;
                CHECK(ir_find_input(&p.ps, IR_SEM_POSITION, 0) >= 0, "%s: no position input", what);
                CHECK(ir_find_input(&p.ps, IR_SEM_FOG, 0) < 0, "%s: reads FOG0", what);
                for (i = 0; i < NV_ARRAY_SIZE(px); i++) {
                    struct pin in;
                    float c[4], r[4];
                    memset(&in, 0, sizeof in);
                    set4(in.diffuse, 0.8f, 0.4f, 0.2f, 0.7f);
                    set4(in.pos, 100.5f, 20.5f, px[i].z, 1.0f / px[i].w);
                    if (run_ps(&sc, &p, &in, c)) { CHECK(0, "%s: ps run", what); continue; }
                    ref_ps(&sc, &in, r);
                    checks++;
                    if (!close4(c, r, 2e-4f)) { fails++; printf("FAIL %s, z %g w %g: ref " V4 " got " V4 "\n", what, (double)px[i].z, (double)px[i].w, A4(r), A4(c)); }
                }
                unbuild(&p);
            }
    /* vertex fog behind a vs: oFog is the factor; without it oD1.w; without both 0 */
    for (mode = 0; mode < 3; mode++) {
        struct scene sc;
        struct progs p;
        struct sh_diag d;
        struct pin in;
        float c[4], r[4];
        u8 order[8];
        basic_scene(&sc);
        sc.s.lighting = 0;
        sc.s.vs_is_ff = 0;
        sc.s.vs_writes_fog = mode == 0;
        sc.s.vs_writes_specular = mode == 1;
        sc.s.fog_enable = 1; sc.s.fog_vertex_mode = FF_D3DFOG_EXP;   /* the mode does not matter with a vs */
        set4(sc.fog_color, 0.3f, 0.6f, 0.9f, 1);
        memset(&p, 0, sizeof p);
        ff_build_keys(&sc.s, NULL, &p.pk, order);
        fill_consts(&sc, order, 0);
        CHECK(p.pk.fog == (mode == 1 ? FFPS_FOG_SPECALPHA : FFPS_FOG_FACTOR) && !p.pk.fog_pos, "vertex fog behind a vs %u: key fog %u", mode, p.pk.fog);
        if (sh_build_ffps(&p.pk, &p.ps, &d)) { CHECK(0, "vertex fog behind a vs %u: ffps: %s", mode, d.msg); continue; }
        p.have_ps = 1;
        memset(&in, 0, sizeof in);
        set4(in.diffuse, 0.8f, 0.4f, 0.2f, 0.7f);
        set4(in.specular, 0.1f, 0.1f, 0.1f, 0.25f);
        in.fog = mode == 0 ? 0.5f : 0.0f;                         /* unwritten oFog reads 0 */
        if (run_ps(&sc, &p, &in, c)) { CHECK(0, "vertex fog behind a vs %u: ps run", mode); unbuild(&p); continue; }
        ref_ps(&sc, &in, r);
        checks++;
        if (!close4(c, r, 2e-4f)) { fails++; printf("FAIL vertex fog behind a vs %u: ref " V4 " got " V4 "\n", mode, A4(r), A4(c)); }
        checks++;
        if (mode == 2 && !(sh_float_close(c[0], sc.fog_color[0], 2e-4f) && sh_float_close(c[1], sc.fog_color[1], 2e-4f) &&
                           sh_float_close(c[2], sc.fog_color[2], 2e-4f) && c[3] == in.diffuse[3])) {
            fails++; printf("FAIL vs without oFog and oD1: not fully fogged " V4 "\n", A4(c));
        }
        unbuild(&p);
    }
}

static void test_texgen_xform(void)
{
    u32 gen, ttff, proj, n = 0;
    for (gen = 0; gen < 5; gen++)
        for (ttff = 0; ttff <= 4; ttff++)
            for (proj = 0; proj < 2; proj++) {
                struct scene sc;
                struct vin v;
                char what[64];
                int i, j;
                basic_scene(&sc); basic_vertex(&v);
                sc.s.ps_is_ff = 0;            /* compare all eight coordinate outputs */
                for (i = 0; i < 8; i++) {
                    sc.s.tss[i].texcoordindex = (gen << 16) | (u32)(i % 3);
                    sc.s.tss[i].ttff = ttff | (proj ? FF_D3DTTFF_PROJECTED : 0);
                    for (j = 0; j < 16; j++) sc.tex[i].m[j] = 0.1f * (float)((j * 7 + i) % 11) - 0.4f;
                }
                sc.s.decl_tc_dims[2] = 4;
                snprintf(what, sizeof what, "texgen %u ttff %u proj %u", gen, ttff, proj);
                compare(what, &sc, &v, 2e-4f);
                n++;
            }
    {   /* texture coordinates from a set the declaration lacks are 0 */
        struct scene sc;
        struct vin v;
        basic_scene(&sc); basic_vertex(&v);
        sc.s.ps_is_ff = 0;
        sc.s.tss[0].texcoordindex = 5;
        sc.s.decl_tc_dims[5] = 0;
        sc.s.tss[1].texcoordindex = 1;
        compare("missing texcoord set", &sc, &v, 1e-6f);
    }
}

static void test_points(void)
{
    u32 pv, scale, rhw;
    for (pv = 0; pv < 2; pv++)
        for (scale = 0; scale < 2; scale++)
            for (rhw = 0; rhw < 2; rhw++) {
                struct scene sc;
                struct vin v;
                char what[64];
                basic_scene(&sc); basic_vertex(&v);
                sc.s.draw_points = 1; sc.s.point_scale_enable = scale;
                if (pv) sc.s.decl |= FF_DECL_PSIZE;
                if (rhw) { sc.s.decl |= FF_DECL_XYZRHW; set4(v.pos, 10, 20, 0.5f, 2); }
                sc.point_size = 3.0f; sc.point_min = 1.0f; sc.point_max = 40.0f;
                sc.ps_a = 0.2f; sc.ps_b = 0.3f; sc.ps_c = 0.1f;
                snprintf(what, sizeof what, "points per-vertex %u scale %u rhw %u", pv, scale, rhw);
                compare(what, &sc, &v, 2e-4f);
                sc.point_max = 2.0f;
                compare("points clamped to max", &sc, &v, 2e-4f);
            }
}

/* every TOP, as colour and alpha op, with varied arguments and modifiers */
static void test_texops(void)
{
    static const u32 sels[7] = { FF_D3DTA_DIFFUSE, FF_D3DTA_CURRENT, FF_D3DTA_TEXTURE, FF_D3DTA_TFACTOR,
                                 FF_D3DTA_SPECULAR, FF_D3DTA_TEMP, FF_D3DTA_CONSTANT };
    u32 op, a, mods, n = 0;
    for (op = FF_D3DTOP_SELECTARG1; op <= FF_D3DTOP_LERP; op++)
        for (a = 0; a < 7; a++)
            for (mods = 0; mods < 4; mods++) {
                struct scene sc;
                struct vin v;
                char what[80];
                u32 m = (mods & 1 ? FF_D3DTA_COMPLEMENT : 0) | (mods & 2 ? FF_D3DTA_ALPHAREPLICATE : 0);
                basic_scene(&sc); basic_vertex(&v);
                sc.s.lighting = 0;
                make_tex(&sc, 0, IR_TEX_2D, 0);
                make_tex(&sc, 1, IR_TEX_2D, 0);
                make_tex(&sc, 2, IR_TEX_2D, 0);
                set4(sc.tfactor, 0.3f, 0.7f, 0.2f, 0.45f);
                set4(sc.tss_const[0], 0.6f, 0.1f, 0.9f, 0.3f);
                set4(sc.tss_const[1], 0.2f, 0.4f, 0.8f, 0.65f);
                /* stage 0 fills temp, stage 1 is the op under test */
                sc.s.tss[0].colorop = FF_D3DTOP_MODULATE;
                sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
                sc.s.tss[0].alphaop = FF_D3DTOP_ADD;
                sc.s.tss[0].alphaarg1 = FF_D3DTA_TEXTURE | FF_D3DTA_COMPLEMENT; sc.s.tss[0].alphaarg2 = FF_D3DTA_SPECULAR;
                sc.s.tss[0].resultarg = FF_D3DTA_TEMP;
                sc.s.tss[1].colorop = op;
                sc.s.tss[1].colorarg1 = sels[a] | m;
                sc.s.tss[1].colorarg2 = sels[(a + 2) % 7];
                sc.s.tss[1].colorarg0 = sels[(a + 4) % 7] | (m ^ FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].alphaop = op;
                sc.s.tss[1].alphaarg1 = sels[(a + 1) % 7];
                sc.s.tss[1].alphaarg2 = sels[a] | m;
                sc.s.tss[1].alphaarg0 = sels[(a + 3) % 7];
                sc.s.tss[1].texcoordindex = 1;
                sc.s.tss[2].colorop = FF_D3DTOP_ADD;     /* for PREMODULATE and the cascade */
                sc.s.tss[2].colorarg1 = FF_D3DTA_CURRENT; sc.s.tss[2].colorarg2 = FF_D3DTA_TEMP;
                sc.s.tss[2].texcoordindex = 0;
                sc.s.specular_enable = mods == 3;
                snprintf(what, sizeof what, "top %u arg %u mods %#x", op, sels[a], m);
                compare(what, &sc, &v, 2e-5f);
                n++;
            }
    printf("  %u texture-op cases against the reference\n", n);
}

/* OpenGL's result scale (keys.h ffps_stage.cshift, ashift; gl/ffmap.c for
 * GL_RGB_SCALE and GL_ALPHA_SCALE of GL_EXT_texture_env_combine): every
 * operation with every pair of colour and alpha shifts, on stage 0 and on a
 * stage after it, the result times 2^shift before the stage saturates it.
 * The texels and colours are small enough that the unscaled results stay
 * below 1 in most cases, so that the scale is seen and not the clamp */
static void test_gl_scale(void)
{
    static const u32 sels[5] = { FF_D3DTA_TEXTURE, FF_D3DTA_CURRENT, FF_D3DTA_CONSTANT, FF_D3DTA_DIFFUSE, FF_D3DTA_TFACTOR };
    u32 op, cs, as, a, n = 0;
    for (op = FF_D3DTOP_SELECTARG1; op <= FF_TOP_LAST; op++)
        for (cs = 0; cs < 3; cs++)
            for (as = 0; as < 3; as++)
                for (a = 0; a < 5; a++) {
                    struct scene sc;
                    struct vin v;
                    struct progs p;
                    char what[80];
                    u32 m = a & 1 ? FF_D3DTA_COMPLEMENT : 0, st = a & 1, k;
                    int own = op == FF_D3DTOP_MODULATE2X || op == FF_D3DTOP_MODULATE4X || op == FF_D3DTOP_ADDSIGNED2X;
                    if (op == FF_D3DTOP_BUMPENVMAP || op == FF_D3DTOP_BUMPENVMAPLUMINANCE) continue;
                    basic_scene(&sc); basic_vertex(&v);
                    sc.s.lighting = 0;
                    const_tex(&sc, 0, 0x30402818u);
                    const_tex(&sc, 1, 0x50183020u);
                    set4(v.diffuse, 0.2f, 0.35f, 0.1f, 0.3f);
                    set4(sc.tfactor, 0.3f, 0.15f, 0.2f, 0.25f);
                    set4(sc.tss_const[0], 0.1f, 0.3f, 0.25f, 0.2f);
                    set4(sc.tss_const[1], 0.2f, 0.4f, 0.15f, 0.35f);
                    if (st) {                       /* stage 0 a plain modulate, the scaled one after it */
                        sc.s.tss[0].colorop = sc.s.tss[0].alphaop = FF_D3DTOP_MODULATE;
                        sc.s.tss[0].colorarg1 = sc.s.tss[0].alphaarg1 = FF_D3DTA_TEXTURE;
                        sc.s.tss[0].colorarg2 = sc.s.tss[0].alphaarg2 = FF_D3DTA_DIFFUSE;
                    }
                    sc.s.tss[st].colorop = sc.s.tss[st].alphaop = op;
                    sc.s.tss[st].colorarg1 = sels[a];
                    sc.s.tss[st].colorarg2 = sels[(a + 1) % 5] | m;
                    sc.s.tss[st].colorarg0 = sels[(a + 2) % 5] | (a == 2 ? FF_D3DTA_ALPHAREPLICATE : 0);
                    sc.s.tss[st].alphaarg1 = sels[(a + 3) % 5] | m;
                    sc.s.tss[st].alphaarg2 = sels[a];
                    sc.s.tss[st].alphaarg0 = sels[(a + 1) % 5];
                    sc.s.tss[st].gl = op > FF_D3DTOP_LERP;
                    sc.s.tss[st].colorarg3 = sels[(a + 3) % 5] | m;
                    sc.s.tss[st].alphaarg3 = sels[(a + 2) % 5] | (m ^ FF_D3DTA_COMPLEMENT);
                    sc.s.tss[st].colorshift = cs;
                    sc.s.tss[st].alphashift = as;
                    sc.s.tss[st].texcoordindex = st;
                    sc.s.tss[st + 1].colorop = FF_D3DTOP_DISABLE;
                    snprintf(what, sizeof what, "top %u shifts %u %u args %u", op, cs, as, a);
                    compare(what, &sc, &v, 2e-5f);
                    /* the key: the shifts as given, an alpha shift only with an alpha operation,
                     * DOTPRODUCT3's alpha (the colour operation's result) with the colour's */
                    ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
                    for (k = 0; k < p.pk.nstages; k++)
                        CHECK(p.pk.st[k].cshift == (k == st && !own ? cs : 0) &&
                              p.pk.st[k].ashift == (k != st || own ? 0 : op == FF_D3DTOP_DOTPRODUCT3 ? cs :
                                                    op == FF_D3DTOP_PREMODULATE ? 0 : as),
                              "%s: stage %u's key has shifts %u %u", what, k, p.pk.st[k].cshift, p.pk.st[k].ashift);
                    n++;
                }
    {
        /* beyond 2: the key holds 2; a key with more is refused */
        struct scene sc;
        struct progs p;
        struct sh_ir_module mod;
        struct sh_diag d;
        basic_scene(&sc);
        sc.s.tss[0].colorshift = 7;
        sc.s.tss[0].alphashift = 3;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.st[0].cshift == 2 && p.pk.st[0].ashift == 2, "shifts beyond 2 are 2 in the key");
        p.pk.st[0].cshift = 3;
        CHECK(sh_build_ffps(&p.pk, &mod, &d) == SH_ERR_ARG, "a key with a colour shift of 3 is refused");
        p.pk.st[0].cshift = 0; p.pk.st[0].ashift = 3;
        CHECK(sh_build_ffps(&p.pk, &mod, &d) == SH_ERR_ARG, "a key with an alpha shift of 3 is refused");
    }
    printf("  %u scaled texture-op cases against the reference\n", n);
}

/* The two operations and the selector an OpenGL stage has beyond
 * Direct3D's (keys.h FF_TOP_GL_ADD4, FF_TOP_GL_ADD4SIGNED, FF_TA_GL_ZERO;
 * GL_NV_texture_env_combine4): arg0 * arg1 + arg2 * arg3 (- 0.5) over
 * every selector in every position with the modifiers, 0 and its
 * complement 1; and that a Direct3D stage (gl 0) with the same numbers is
 * what it was: the cascade ends at operation 27, selector 7 is CURRENT */
static void test_gl_ops(void)
{
    static const u32 sels[11] = { FF_D3DTA_DIFFUSE, FF_D3DTA_CURRENT, FF_D3DTA_TEXTURE, FF_D3DTA_TFACTOR,
                                  FF_D3DTA_SPECULAR, FF_D3DTA_TEMP, FF_D3DTA_CONSTANT, FF_TA_GL_ZERO,
                                  FF_TA_GL_TEX0, FF_TA_GL_TEX0 + 2, FF_TA_GL_TEX0 + 5 };
    u32 op, a, mods, n = 0;
    for (op = FF_TOP_GL_ADD4; op <= FF_TOP_GL_ADD4SIGNED; op++)
        for (a = 0; a < 11; a++)
            for (mods = 0; mods < 4; mods++) {
                struct scene sc;
                struct vin v;
                char what[80];
                u32 m = (mods & 1 ? FF_D3DTA_COMPLEMENT : 0) | (mods & 2 ? FF_D3DTA_ALPHAREPLICATE : 0);
                basic_scene(&sc); basic_vertex(&v);
                sc.s.lighting = 0;
                make_tex(&sc, 0, IR_TEX_2D, 0);
                make_tex(&sc, 1, IR_TEX_2D, 0);
                set4(sc.tfactor, 0.3f, 0.7f, 0.2f, 0.45f);
                set4(sc.tss_const[0], 0.6f, 0.1f, 0.9f, 0.3f);
                set4(sc.tss_const[1], 0.2f, 0.4f, 0.8f, 0.65f);
                sc.s.tss[0].colorop = FF_D3DTOP_MODULATE;
                sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
                sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG1;
                sc.s.tss[0].alphaarg1 = FF_D3DTA_TEXTURE;
                sc.s.tss[1].gl = 1;
                sc.s.tss[1].colorop = op;
                sc.s.tss[1].colorarg0 = sels[a] | m;
                sc.s.tss[1].colorarg1 = sels[(a + 3) % 11];
                sc.s.tss[1].colorarg2 = sels[(a + 5) % 11] | (m ^ FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].colorarg3 = sels[(a + 6) % 11] | (mods & 1 ? FF_D3DTA_ALPHAREPLICATE : 0);
                sc.s.tss[1].alphaop = mods == 3 ? FF_D3DTOP_MODULATE : op;
                sc.s.tss[1].alphaarg0 = sels[(a + 1) % 11];
                sc.s.tss[1].alphaarg1 = sels[(a + 7) % 11] | (m & FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].alphaarg2 = sels[(a + 2) % 11];
                sc.s.tss[1].alphaarg3 = sels[a] | (m ^ FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].colorshift = a % 3;
                sc.s.tss[1].texcoordindex = 1;
                /* stage 0 reads no texture of its own in half the cases (it samples
                 * only for stage 1's FF_TA_GL_TEX0); stage 2 has a texture nobody but
                 * FF_TA_GL_TEX0 + 2 reads; stage 5 lies behind the end: (0, 0, 0, 1) */
                if (a & 1) {
                    sc.s.tss[0].colorop = sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG2;
                    sc.s.tss[0].colorarg2 = sc.s.tss[0].alphaarg2 = FF_D3DTA_DIFFUSE;
                }
                make_tex(&sc, 2, IR_TEX_2D, 0);
                sc.s.tss[2].colorop = FF_D3DTOP_SELECTARG2;
                sc.s.tss[2].colorarg2 = FF_D3DTA_CURRENT;
                sc.s.tss[2].alphaop = FF_D3DTOP_SELECTARG2;
                sc.s.tss[2].alphaarg2 = FF_D3DTA_CURRENT;
                sc.s.tss[2].texcoordindex = 0;
                sc.s.tss[3].colorop = FF_D3DTOP_DISABLE;
                snprintf(what, sizeof what, "OpenGL top %u arg %u mods %#x", op, sels[a], m);
                compare(what, &sc, &v, 2e-5f);
                n++;
            }
    {
        struct scene sc;
        struct progs p, q;
        basic_scene(&sc);
        make_tex(&sc, 0, IR_TEX_2D, 0);
        make_tex(&sc, 1, IR_TEX_2D, 0);
        sc.s.tss[1].colorop = FF_TOP_GL_ADD4;           /* Direct3D: no such operation, the cascade ends */
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.nstages == 1, "operation 27 on a Direct3D stage ends the cascade (%u stages)", p.pk.nstages);
        sc.s.tss[1].gl = 1;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.nstages == 2 && p.pk.st[1].cop == FF_TOP_GL_ADD4, "... on an OpenGL stage it is taken");
        sc.s.tss[1].gl = 0;
        sc.s.tss[1].colorop = FF_D3DTOP_MODULATE;
        sc.s.tss[1].colorarg1 = FF_TA_GL_ZERO | FF_D3DTA_COMPLEMENT;
        sc.s.tss[1].colorarg2 = FF_D3DTA_DIFFUSE;
        sc.s.tss[1].colorarg3 = FF_D3DTA_TEXTURE;       /* not read by MODULATE: not in the key */
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.st[1].carg1 == (FF_D3DTA_CURRENT | FF_D3DTA_COMPLEMENT) && p.pk.st[1].carg3 == 0,
              "selector 7 on a Direct3D stage is CURRENT (%#x)", p.pk.st[1].carg1);
        sc.s.tss[1].gl = 1;
        ff_build_keys(&sc.s, &q.vk, &q.pk, NULL);
        CHECK(q.pk.st[1].carg1 == (FF_TA_GL_ZERO | FF_D3DTA_COMPLEMENT), "... on an OpenGL stage it is ZERO");
    }
    printf("  %u OpenGL texture-op cases against the reference\n", n);
}

/* GL 1.3's dot3 functions on an OpenGL stage (keys.h FF_TOP_GL_DOT3RGB;
 * GL 1.3 3.8.12, table 3.24: 4 ((Arg0r - 0.5)(Arg1r - 0.5) + ...)):
 * GL_DOT3_RGB as FF_TOP_GL_DOT3RGB, the colour only, under every alpha
 * operation and each pair of scales; GL_DOT3_RGBA as DOTPRODUCT3, the dot
 * product in alpha too at the alpha's scale; over the selectors with the
 * modifiers. A Direct3D stage with the number 29 ends the cascade, and
 * its DOTPRODUCT3's alpha keeps the colour's scale */
static void test_gl_dot3(void)
{
    static const u32 sels[9] = { FF_D3DTA_DIFFUSE, FF_D3DTA_CURRENT, FF_D3DTA_TEXTURE, FF_D3DTA_TFACTOR,
                                 FF_D3DTA_CONSTANT, FF_TA_GL_ZERO, FF_TA_GL_TEX0, FF_TA_GL_TEX0 + 2, FF_D3DTA_SPECULAR };
    static const u32 aops[6] = { FF_D3DTOP_SELECTARG1, FF_D3DTOP_MODULATE, FF_D3DTOP_ADD, FF_D3DTOP_ADDSIGNED,
                                 FF_D3DTOP_LERP, FF_D3DTOP_SUBTRACT };
    u32 v, a, sh, n = 0;
    for (v = 0; v < 2; v++)
        for (a = 0; a < 9 * 6; a++)
            for (sh = 0; sh < 9; sh++) {
                struct scene sc;
                struct vin vi;
                struct progs p;
                char what[96];
                u32 m = (a & 1 ? FF_D3DTA_COMPLEMENT : 0) | (a & 2 ? FF_D3DTA_ALPHAREPLICATE : 0), k = a % 9;
                basic_scene(&sc); basic_vertex(&vi);
                sc.s.lighting = 0;
                make_tex(&sc, 0, IR_TEX_2D, 0);
                make_tex(&sc, 1, IR_TEX_2D, 0);
                make_tex(&sc, 2, IR_TEX_2D, 0);
                set4(sc.tfactor, 0.3f, 0.7f, 0.2f, 0.45f);
                set4(sc.tss_const[1], 0.6f, 0.35f, 0.8f, 0.65f);
                sc.s.tss[0].colorop = FF_D3DTOP_MODULATE;
                sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
                sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG1;
                sc.s.tss[0].alphaarg1 = FF_D3DTA_TEXTURE;
                sc.s.tss[1].gl = 1;
                sc.s.tss[1].colorop = v ? FF_D3DTOP_DOTPRODUCT3 : FF_TOP_GL_DOT3RGB;
                sc.s.tss[1].colorarg1 = sels[k] | m;
                sc.s.tss[1].colorarg2 = sels[(k + 4) % 9] | (m ^ FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].colorarg0 = sels[(k + 2) % 9];
                sc.s.tss[1].alphaop = aops[a / 9];
                sc.s.tss[1].alphaarg0 = sels[(k + 1) % 9];
                sc.s.tss[1].alphaarg1 = sels[(k + 3) % 9] | (m & FF_D3DTA_COMPLEMENT);
                sc.s.tss[1].alphaarg2 = sels[(k + 6) % 9];
                sc.s.tss[1].colorshift = sh % 3;
                sc.s.tss[1].alphashift = sh / 3;
                sc.s.tss[1].texcoordindex = 1;
                sc.s.tss[2].colorop = FF_D3DTOP_SELECTARG2;
                sc.s.tss[2].colorarg2 = FF_D3DTA_CURRENT;
                sc.s.tss[2].alphaop = FF_D3DTOP_SELECTARG2;
                sc.s.tss[2].alphaarg2 = FF_D3DTA_CURRENT;
                sc.s.tss[2].texcoordindex = 0;
                sc.s.tss[3].colorop = FF_D3DTOP_DISABLE;
                snprintf(what, sizeof what, "OpenGL %s arg %u mods %#x alpha op %u shifts %u %u",
                         v ? "DOT3_RGBA" : "DOT3_RGB", sels[k], m, aops[a / 9], sh % 3, sh / 3);
                compare(what, &sc, &vi, 2e-5f);
                ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
                if (v)
                    CHECK(p.pk.st[1].cop == FF_D3DTOP_DOTPRODUCT3 && p.pk.st[1].aop == FF_D3DTOP_DOTPRODUCT3 &&
                          p.pk.st[1].aarg1 == p.pk.st[1].carg1 && p.pk.st[1].aarg2 == p.pk.st[1].carg2 &&
                          p.pk.st[1].cshift == sh % 3 && p.pk.st[1].ashift == sh / 3,
                          "%s: the key's stage 1 %u %u shifts %u %u", what, p.pk.st[1].cop, p.pk.st[1].aop,
                          p.pk.st[1].cshift, p.pk.st[1].ashift);
                else
                    CHECK(p.pk.st[1].cop == FF_TOP_GL_DOT3RGB && p.pk.st[1].aop == aops[a / 9] &&
                          p.pk.st[1].cshift == sh % 3,
                          "%s: the key's stage 1 %u %u shift %u", what, p.pk.st[1].cop, p.pk.st[1].aop,
                          p.pk.st[1].cshift);
                n++;
            }
    {
        struct scene sc;
        struct progs p, q;
        basic_scene(&sc);
        make_tex(&sc, 0, IR_TEX_2D, 0);
        make_tex(&sc, 1, IR_TEX_2D, 0);
        sc.s.tss[1].colorop = FF_TOP_GL_DOT3RGB;        /* Direct3D: no such operation, the cascade ends */
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.nstages == 1, "operation 29 on a Direct3D stage ends the cascade (%u stages)", p.pk.nstages);
        sc.s.tss[1].gl = 1;
        sc.s.tss[1].alphaop = FF_TOP_GL_DOT3RGB;        /* as an alpha operation it is DOTPRODUCT3's */
        sc.s.tss[1].alphaarg1 = FF_D3DTA_TEXTURE;
        sc.s.tss[1].alphaarg2 = FF_D3DTA_CURRENT;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.nstages == 2 && p.pk.st[1].cop == FF_TOP_GL_DOT3RGB && p.pk.st[1].aop == FF_D3DTOP_DOTPRODUCT3,
              "... on an OpenGL stage it is taken (%u %u)", p.pk.st[1].cop, p.pk.st[1].aop);
        sc.s.tss[1].gl = 0;
        sc.s.tss[1].colorop = FF_D3DTOP_DOTPRODUCT3;
        sc.s.tss[1].colorshift = 1;
        sc.s.tss[1].alphashift = 2;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        sc.s.tss[1].gl = 1;
        ff_build_keys(&sc.s, &q.vk, &q.pk, NULL);
        CHECK(p.pk.st[1].ashift == 1 && q.pk.st[1].ashift == 2,
              "DOTPRODUCT3's alpha shift: %u on a Direct3D stage (the colour's), %u on an OpenGL one (the alpha's)",
              p.pk.st[1].ashift, q.pk.st[1].ashift);
    }
    printf("  %u OpenGL dot3 cases against the reference\n", n);
}

/* GL 1.4's depth compare on an OpenGL stage (keys.h ffps_stage.shadow,
 * 3.8.14): a 4 x 4 depth texture of each mode with GL_LEQUAL, GL_GEQUAL or
 * no compare, nearest and linear, the coordinates (s, t, r, q) projected
 * or not, on stage 0 or on stage 1 behind a colour texture, modulated by
 * the diffuse colour; against ref_sample's model (r / q clamped to [0, 1],
 * each texel compared before the weights) */
static float DEPTHS[4 * 4 * 4];

static void depth_tex(struct scene *sc, int i, u32 mode, u32 cmp, u32 filter)
{
    struct sh_texture *t = &sc->texture[i];
    u32 k;
    for (k = 0; k < 16; k++) {
        DEPTHS[4 * k] = frnd(0, 1);
        DEPTHS[4 * k + 1] = DEPTHS[4 * k + 2] = DEPTHS[4 * k + 3] = 0.5f;
    }
    memset(t, 0, sizeof *t);
    t->target = IR_TEX_2D;
    t->width = t->height = 4;
    t->texels = DEPTHS;
    t->filter = filter;
    t->address[0] = t->address[1] = SH_ADDR_CLAMP;
    t->depth_mode = mode;
    t->compare = cmp;
    sc->s.tex_target[i] = IR_TEX_2D;
}

static void test_gl_shadow(void)
{
    static const u32 modes[3] = { SH_DEPTH_LUMINANCE, SH_DEPTH_INTENSITY, SH_DEPTH_ALPHA };
    static const u32 cmps[3] = { IR_CMP_LE, IR_CMP_GE, IR_CMP_NONE };
    u32 mo, cm, fl, pr, unit, k, n = 0;
    for (mo = 0; mo < 3; mo++)
        for (cm = 0; cm < 3; cm++)
            for (fl = 0; fl < 2; fl++)
                for (pr = 0; pr < 2; pr++)
                    for (unit = 0; unit < 2; unit++)
                        for (k = 0; k < 6; k++) {
                            struct scene sc;
                            struct vin v;
                            struct ff_tss *t;
                            char what[120];
                            float q = pr ? 0.6f + frnd(0, 1.5f) : 1.0f, r = frnd(-0.3f, 1.3f);
                            basic_scene(&sc); basic_vertex(&v);
                            sc.s.lighting = 0;
                            sc.s.decl_tc_dims[0] = 4;
                            sc.s.decl_tc_dims[1] = 4;
                            if (unit) {
                                make_tex(&sc, 0, IR_TEX_2D, 0);
                                sc.s.tss[0].colorop = FF_D3DTOP_MODULATE;
                                sc.s.tss[0].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
                                sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG2;
                                sc.s.tss[0].alphaarg2 = FF_D3DTA_DIFFUSE;
                            }
                            depth_tex(&sc, (int)unit, modes[mo], cmps[cm], fl ? SH_FILTER_LINEAR : SH_FILTER_POINT);
                            t = &sc.s.tss[unit];
                            t->gl = 1;
                            t->shadow = 1;
                            t->colorop = FF_D3DTOP_MODULATE;
                            t->colorarg1 = FF_D3DTA_TEXTURE; t->colorarg2 = unit ? FF_D3DTA_CURRENT : FF_D3DTA_DIFFUSE;
                            t->alphaop = FF_D3DTOP_MODULATE;
                            t->alphaarg1 = FF_D3DTA_TEXTURE; t->alphaarg2 = unit ? FF_D3DTA_CURRENT : FF_D3DTA_DIFFUSE;
                            t->texcoordindex = unit;
                            if (pr) t->ttff = FF_D3DTTFF_PROJECTED;
                            sc.s.tss[unit + 1].colorop = FF_D3DTOP_DISABLE;
                            set4(v.tc[unit], frnd(0, 1) * q, frnd(0, 1) * q, r * q, q);
                            snprintf(what, sizeof what, "OpenGL shadow mode %u cmp %u %s%s unit %u #%u", modes[mo], cmps[cm],
                                     fl ? "linear" : "nearest", pr ? " projected" : "", unit, k);
                            compare(what, &sc, &v, 2e-5f);
                            n++;
                        }
    {
        /* the key's rules: an OpenGL stage that samples a 2D texture only */
        struct scene sc;
        struct progs p;
        basic_scene(&sc);
        make_tex(&sc, 0, IR_TEX_2D, 0);
        sc.s.tss[0].shadow = 1;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(!p.pk.st[0].shadow, "shadow on a Direct3D stage: not in the key");
        sc.s.tss[0].gl = 1;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(p.pk.st[0].shadow == 1, "shadow on an OpenGL stage sampling a 2D texture");
        make_tex(&sc, 0, IR_TEX_CUBE, 0);
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(!p.pk.st[0].shadow, "shadow on a cube map: not in the key");
        make_tex(&sc, 0, IR_TEX_2D, 0);
        sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG2;
        sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
        sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG2;
        sc.s.tss[0].alphaarg2 = FF_D3DTA_DIFFUSE;
        ff_build_keys(&sc.s, &p.vk, &p.pk, NULL);
        CHECK(!p.pk.st[0].tex && !p.pk.st[0].shadow, "shadow on a stage that does not sample: not in the key");
    }
    printf("  %u OpenGL depth-compare cases against the reference\n", n);
}

/* the cascade ends at the first disabled stage; RESULTARG temp; bump; projected and 3D/cube lookups */
static void test_stage_rules(void)
{
    struct scene sc;
    struct vin v;
    u32 t;
    basic_scene(&sc); basic_vertex(&v);
    sc.s.lighting = 0;
    make_tex(&sc, 0, IR_TEX_2D, 0); make_tex(&sc, 1, IR_TEX_2D, 0); make_tex(&sc, 2, IR_TEX_2D, 0);
    sc.s.tss[1].colorop = FF_D3DTOP_DISABLE;
    sc.s.tss[2].colorop = FF_D3DTOP_ADD; sc.s.tss[2].colorarg1 = FF_D3DTA_TEXTURE;
    compare("stage 2 after a disabled stage 1 is ignored", &sc, &v, 1e-6f);
    sc.s.tss[1].colorop = FF_D3DTOP_SUBTRACT; sc.s.tss[1].alphaop = FF_D3DTOP_DISABLE;
    compare("alpha disabled on stage 1 keeps the alpha", &sc, &v, 1e-6f);
    sc.s.tex_target[1] = IR_TEX_NONE;
    compare("stage 1 reads a missing texture", &sc, &v, 1e-6f);
    for (t = IR_TEX_2D; t <= IR_TEX_3D; t++) {
        basic_scene(&sc); basic_vertex(&v);
        sc.s.lighting = 0;
        make_tex(&sc, 0, t, 0);
        sc.s.tss[0].texcoordindex = 2;
        sc.s.decl_tc_dims[2] = 4;
        sc.s.tss[0].ttff = FF_D3DTTFF_PROJECTED;
        set4(v.tc[2], 0.3f, 0.6f, -0.4f, 1.7f);
        compare(t == IR_TEX_2D ? "projected 2D" : t == IR_TEX_CUBE ? "cube (never projected)" : "projected volume", &sc, &v, 2e-5f);
    }
    /* bump env and luminance, also with projection on the perturbed stage */
    for (t = 0; t < 4; t++) {
        basic_scene(&sc); basic_vertex(&v);
        sc.s.lighting = 0;
        make_tex(&sc, 0, IR_TEX_2D, 0);
        make_tex(&sc, 1, IR_TEX_2D, 1);
        make_tex(&sc, 2, IR_TEX_2D, 0);
        sc.s.tss[0].colorop = FF_D3DTOP_MODULATE;
        sc.s.tss[1].colorop = t & 1 ? FF_D3DTOP_BUMPENVMAPLUMINANCE : FF_D3DTOP_BUMPENVMAP;
        sc.s.tss[1].texcoordindex = 1;
        sc.s.tss[2].colorop = FF_D3DTOP_ADD; sc.s.tss[2].colorarg1 = FF_D3DTA_TEXTURE;
        sc.s.tss[2].texcoordindex = 2; sc.s.decl_tc_dims[2] = 4;
        if (t & 2) { sc.s.tss[2].ttff = FF_D3DTTFF_PROJECTED; set4(v.tc[2], 0.2f, 0.5f, 0, 1.4f); }
        set4(sc.bumpmat[1], 0.4f, -0.2f, 0.3f, 0.6f);
        sc.lscale[1] = 0.8f; sc.loffset[1] = 0.1f;
        compare(t & 1 ? "bumpenv luminance" : "bumpenv", &sc, &v, 2e-5f);
    }
}

/* realistic game-like state combinations */
static void test_games(void)
{
    struct scene sc;
    struct vin v;
    mat4 inv_view_rot;
    float iv[3][3];
    int i, j;

    /* Quake 3: base texture, lightmap on set 1 with MODULATE2X, no lighting */
    basic_scene(&sc); basic_vertex(&v);
    sc.s.lighting = 0;
    make_tex(&sc, 0, IR_TEX_2D, 0); make_tex(&sc, 1, IR_TEX_2D, 0);
    sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1;
    sc.s.tss[1].colorop = FF_D3DTOP_MODULATE2X; sc.s.tss[1].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[1].colorarg2 = FF_D3DTA_CURRENT;
    sc.s.tss[1].texcoordindex = 1;
    compare("Quake 3 lightmap MODULATE2X", &sc, &v, 2e-5f);
    sc.s.fog_enable = 1; sc.s.fog_table_mode = FF_D3DFOG_LINEAR; sc.fog_start = 1; sc.fog_end = 9;
    set4(sc.fog_color, 0.5f, 0.5f, 0.6f, 1);
    compare("Quake 3 lightmap with linear table fog", &sc, &v, 2e-5f);

    /* DX7 SDK BumpEarth: earth MODULATE diffuse, bump map BUMPENVMAP, environment map ADD */
    basic_scene(&sc); basic_vertex(&v);
    sc.s.nlights = 1; sc.s.light_type[0] = 3;
    set_light(&sc.lights[0], 3, 0, 0, 0, 0.3f, -0.3f, 1);
    make_tex(&sc, 0, IR_TEX_2D, 0); make_tex(&sc, 1, IR_TEX_2D, 1); make_tex(&sc, 2, IR_TEX_2D, 0);
    sc.s.tss[0].colorop = FF_D3DTOP_MODULATE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
    sc.s.tss[1].colorop = FF_D3DTOP_BUMPENVMAP; sc.s.tss[1].texcoordindex = 0;
    sc.s.tss[2].colorop = FF_D3DTOP_ADD; sc.s.tss[2].colorarg1 = FF_D3DTA_TEXTURE; sc.s.tss[2].colorarg2 = FF_D3DTA_CURRENT;
    sc.s.tss[2].texcoordindex = 1;
    set4(sc.bumpmat[1], 0.5f, 0.0f, 0.0f, 0.5f);
    compare("DX7 BumpEarth", &sc, &v, 2e-5f);

    /* cube map reflection: CAMERASPACEREFLECTIONVECTOR, COUNT3 transform by the inverse view rotation */
    basic_scene(&sc); basic_vertex(&v);
    sc.s.nlights = 1; sc.s.light_type[0] = 1; sc.s.specular_enable = 1;
    set_light(&sc.lights[0], 1, 1, 2, -2, 0, 0, 1);
    make_tex(&sc, 0, IR_TEX_CUBE, 0);
    sc.s.tss[0].colorop = FF_D3DTOP_MODULATE; sc.s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
    sc.s.tss[0].texcoordindex = FF_D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
    sc.s.tss[0].ttff = FF_D3DTTFF_COUNT3;
    inv3(&sc.view, iv);
    inv_view_rot = ident();
    for (i = 0; i < 3; i++) for (j = 0; j < 3; j++) inv_view_rot.m[i * 4 + j] = iv[i][j];
    sc.tex[0] = inv_view_rot;
    sc.s.normalize_normals = 1;
    compare("cube map reflection with texture transform", &sc, &v, 2e-5f);

    /* DX6-style pre-transformed sprites with alpha from texture and vertex fog factor */
    basic_scene(&sc); basic_vertex(&v);
    sc.s.decl = FF_DECL_XYZRHW | FF_DECL_DIFFUSE | FF_DECL_SPECULAR;
    set4(v.pos, 200.5f, 100.25f, 0.4f, 0.5f);
    make_tex(&sc, 0, IR_TEX_2D, 0);
    sc.s.tss[0].alphaop = FF_D3DTOP_MODULATE; sc.s.tss[0].alphaarg2 = FF_D3DTA_DIFFUSE;
    sc.s.fog_enable = 1;
    set4(sc.fog_color, 0.2f, 0.1f, 0.0f, 1);
    compare("XYZRHW sprite, specular-alpha fog", &sc, &v, 2e-5f);
    sc.s.specular_enable = 1;
    compare("XYZRHW sprite, specular add", &sc, &v, 2e-5f);
}

/* random states and data against the reference */
static void random_scene(struct scene *sc, struct vin *v)
{
    int i, j;
    basic_scene(sc);
    basic_vertex(v);
    sc->s.decl = FF_DECL_NORMAL | (rnd(4) ? FF_DECL_DIFFUSE : 0) | (rnd(4) ? FF_DECL_SPECULAR : 0) |
                 (rnd(4) == 0 ? FF_DECL_PSIZE : 0);
    if (rnd(8) == 0) { sc->s.decl |= FF_DECL_XYZRHW; set4(v->pos, frnd(0, 640), frnd(0, 480), frnd(0, 1), frnd(0.1f, 2)); }
    if (rnd(8) == 0) sc->s.decl &= ~FF_DECL_NORMAL;
    for (i = 0; i < 8; i++) {
        sc->s.decl_tc_dims[i] = (u8)rnd(5);
        for (j = 0; j < 4; j++) v->tc[i][j] = frnd(-1, 1.5f);
        for (j = 0; j < 16; j++) sc->tex[i].m[j] = frnd(-1, 1);
    }
    v->tc[2][3] = frnd(0.5f, 2);
    sc->s.lighting = rnd(4) != 0;
    sc->s.specular_enable = rnd(2);
    sc->s.local_viewer = rnd(2);
    sc->s.normalize_normals = rnd(2);
    sc->s.color_vertex = rnd(3) != 0;
    sc->s.diffuse_src = rnd(3); sc->s.ambient_src = rnd(3); sc->s.specular_src = rnd(3); sc->s.emissive_src = rnd(3);
    sc->s.nlights = rnd(9);
    for (i = 0; i < (int)sc->s.nlights; i++) {
        u32 t = 1 + rnd(3);
        set_light(&sc->lights[i], t, frnd(-3, 3), frnd(-3, 3), frnd(-3, 3), frnd(-1, 1), frnd(-1, 1), frnd(0.2f, 1));
        sc->lights[i].theta = frnd(0.1f, 1.0f); sc->lights[i].phi = sc->lights[i].theta + frnd(0.1f, 1.5f);
        sc->lights[i].falloff = frnd(0, 3);
        sc->s.light_type[i] = t;
    }
    sc->power = frnd(0, 40);
    {
        static const u32 vb[] = { 0, 1, 2, 3, FF_D3DVBF_0WEIGHTS, FF_D3DVBF_TWEENING };
        sc->s.vertex_blend = vb[rnd(6)];
    }
    sc->s.indexed_blend = rnd(3) == 0;
    if (sc->s.indexed_blend) sc->s.decl |= FF_DECL_BLENDIDX_UBYTE4;
    if (sc->s.vertex_blend == FF_D3DVBF_TWEENING) {
        sc->s.decl |= FF_DECL_POSITION1 | (rnd(2) ? FF_DECL_NORMAL1 : 0);
        sc->tween = frnd(0, 1);
        v->pos1[0] = frnd(-1, 1); v->pos1[1] = frnd(-1, 1); v->pos1[2] = frnd(-1, 1);
        v->normal1[0] = frnd(-1, 1); v->normal1[1] = frnd(-1, 1); v->normal1[2] = frnd(-1, 1);
    }
    sc->s.fog_enable = rnd(2);
    sc->s.fog_table_mode = rnd(4); sc->s.fog_vertex_mode = rnd(4); sc->s.range_fog = rnd(2);
    sc->fog_start = frnd(0, 2); sc->fog_end = sc->fog_start + frnd(0.5f, 8); sc->fog_density = frnd(0.05f, 1);
    set4(sc->fog_color, frnd(0, 1), frnd(0, 1), frnd(0, 1), 1);
    sc->s.draw_points = rnd(6) == 0; sc->s.point_scale_enable = rnd(2);
    sc->s.clip_plane_enable = rnd(3) == 0 ? rnd(256) : 0;
    for (i = 0; i < 8; i++) set4(sc->clipplane[i], frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), frnd(-3, 3));
    sc->ps_a = frnd(0.1f, 1); sc->ps_b = frnd(0, 1); sc->ps_c = frnd(0, 1);
    sc->point_min = frnd(0, 2); sc->point_max = sc->point_min + frnd(1, 30);
    set4(sc->tfactor, frnd(0, 1), frnd(0, 1), frnd(0, 1), frnd(0, 1));
    for (i = 0; i < 8; i++) {
        struct ff_tss *t = &sc->s.tss[i];
        static const u32 tt[4] = { 0, IR_TEX_2D, IR_TEX_CUBE, IR_TEX_3D };
        u32 tgt = tt[rnd(4)];
        if (tgt) make_tex(sc, i, tgt, rnd(3) == 0); else sc->s.tex_target[i] = 0;
        t->colorop = rnd(10) == 0 ? FF_D3DTOP_DISABLE : 2 + rnd(25);
        t->alphaop = rnd(6) == 0 ? FF_D3DTOP_DISABLE : 2 + rnd(25);
        t->colorarg0 = rnd(7) | (rnd(4) << 4); t->colorarg1 = rnd(7) | (rnd(4) << 4); t->colorarg2 = rnd(7) | (rnd(4) << 4);
        t->alphaarg0 = rnd(7) | (rnd(4) << 4); t->alphaarg1 = rnd(7) | (rnd(4) << 4); t->alphaarg2 = rnd(7) | (rnd(4) << 4);
        t->resultarg = rnd(3) == 0 ? FF_D3DTA_TEMP : FF_D3DTA_CURRENT;
        t->texcoordindex = (rnd(3) == 0 ? (rnd(5) << 16) : 0) | rnd(8);
        t->ttff = rnd(6) | (rnd(3) == 0 ? FF_D3DTTFF_PROJECTED : 0);
        set4(sc->tss_const[i], frnd(0, 1), frnd(0, 1), frnd(0, 1), frnd(0, 1));
        for (j = 0; j < 4; j++) sc->bumpmat[i][j] = frnd(-1, 1);
        sc->lscale[i] = frnd(0, 2); sc->loffset[i] = frnd(-0.5f, 0.5f);
    }
    sc->s.ps_is_ff = rnd(6) != 0;
    v->psize = frnd(0, 20);
    for (j = 0; j < 3; j++) v->weights[j] = frnd(0, 0.4f);
    for (j = 0; j < 4; j++) v->indices[j] = (float)rnd(sc->npal);
    for (j = 0; j < 4; j++) { v->diffuse[j] = frnd(0, 1); v->specular[j] = frnd(0, 1); }
    for (j = 0; j < 3; j++) v->normal[j] = frnd(-1, 1);
}

/* ============================ more Windows results (ported by the review)
 *
 * Ported from Wine's dlls/d3d9/tests/visual.c by the independent review of
 * the FF generators (recorded Windows values carried over as data, set-up
 * re-written): test_lighting_matrices, test_texture_blending,
 * texop_range_test, dp3_alpha_test, alphareplicate_test, test_table_fog_zw
 * (incl. rhw == 0 -> w = 1), test_negative_fixedfunction_fog (abs() of the
 * vertex and table fog depth, GeForce 8+ variant), test_pointsize,
 * test_texcoordindex. */

/* screen-space barycentric interpolation of a triangle at pixel centre */
static void bary(const float sx[3], const float sy[3], float px, float py, float b[3])
{
    float det = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2]);
    b[0] = ((sy[1] - sy[2]) * (px - sx[2]) + (sx[2] - sx[1]) * (py - sy[2])) / det;
    b[1] = ((sy[2] - sy[0]) * (px - sx[2]) + (sx[0] - sx[2]) * (py - sy[2])) / det;
    b[2] = 1.0f - b[0] - b[1];
}

static u32 to_argb(const float c[4])
{
    u32 r = (u32)(c[0] * 255.0f + 0.5f), g = (u32)(c[1] * 255.0f + 0.5f), b = (u32)(c[2] * 255.0f + 0.5f);
    return (r << 16) | (g << 8) | b;
}

static int match(const float c[4], u32 exp, int tol)
{
    int k;
    float e[4];
    argb(e, exp);
    for (k = 0; k < 3; k++) if (fabsf(c[k] - e[k]) * 255.0f > tol + 0.5f) return 0;
    return 1;
}

/* ------------------------------------------------- test_lighting_matrices */
static void test_wine_lighting_matrices(void)
{
    static const float tri[3][3] = { { 2, -2, .5f }, { -2, -2, .5f }, { 0, 2, .5f } };
    static const float tri2[3][3] = { { 1, -3, .5f }, { -3, -3, .5f }, { -1, 1, .5f } };
    static const float nrm[3][3] = { { -.3f, -.4f, .4f }, { -1, .4f, .4f }, { 0, -.4f, .4f } };
    static const int px[4][2] = { { 320, 240 }, { 10, 430 }, { 320, 10 }, { 630, 430 } };
    static const u32 exp1[4] = { 0x939100, 0x040400, 0xb5a600, 0xeafb00 };
    static const u32 exp2[4] = { 0x1d1c00, 0x000000, 0x3f3d00, 0x000000 };
    u32 pass, i, j, k;
    for (pass = 0; pass < 2; pass++) {
        struct scene sc;
        struct progs p;
        struct vout o[3];
        float sx[3], sy[3];
        scene_init(&sc);
        sc.s.decl = FF_DECL_NORMAL | FF_DECL_DIFFUSE | FF_DECL_SPECULAR;
        sc.s.specular_enable = 1;
        sc.power = 1.0f;
        sc.s.nlights = 1; sc.s.light_type[0] = FF_D3DLIGHT_SPOT;
        memset(&sc.lights[0], 0, sizeof sc.lights[0]);
        sc.lights[0].type = FF_D3DLIGHT_SPOT;
        set4(sc.lights[0].diffuse, 1, 1, 1, 1); set4(sc.lights[0].specular, 1, 1, 1, 1);
        sc.lights[0].pos[0] = 2; sc.lights[0].pos[1] = -2; sc.lights[0].pos[2] = 2;
        sc.lights[0].dir[0] = 1; sc.lights[0].dir[1] = 1; sc.lights[0].dir[2] = -.5f;
        sc.lights[0].range = 1000; sc.lights[0].falloff = 1; sc.lights[0].att1 = .1f;
        sc.lights[0].theta = 1; sc.lights[0].phi = 3;
        sc.world[0] = ident(); sc.world[0].m[0] = sc.world[0].m[5] = sc.world[0].m[10] = .5f; sc.world[0].m[13] = .2f;
        if (pass) { sc.view = ident(); sc.view.m[12] = sc.view.m[13] = .5f; }
        if (build(&sc, &p)) { CHECK(0, "lighting_matrices: build"); unbuild(&p); return; }
        for (j = 0; j < 3; j++) {
            struct vin v;
            memset(&v, 0, sizeof v);
            memcpy(v.pos, pass ? tri2[j] : tri[j], 12); v.pos[3] = 1;
            memcpy(v.normal, nrm[j], 12);
            argb(v.diffuse, 0x00ff0000); argb(v.specular, 0x0000ff00);
            run_vs(&sc, &p, &v, &o[j]);
            sx[j] = (o[j].pos[0] / o[j].pos[3] + 1) * 320.0f;
            sy[j] = (1 - o[j].pos[1] / o[j].pos[3]) * 240.0f;
        }
        for (i = 0; i < 4; i++) {
            struct pin pin;
            float b[3], c[4];
            memset(&pin, 0, sizeof pin);
            bary(sx, sy, px[i][0] + .5f, px[i][1] + .5f, b);
            for (j = 0; j < 3; j++) for (k = 0; k < 4; k++) {
                pin.diffuse[k] += b[j] * o[j].diffuse[k];
                pin.specular[k] += b[j] * o[j].specular[k];
            }
            run_ps(&sc, &p, &pin, c);
            CHECK(match(c, pass ? exp2[i] : exp1[i], 1), "lighting_matrices pass %u pixel (%d,%d): got %06x Windows %06x",
                  pass, px[i][0], px[i][1], to_argb(c), pass ? exp2[i] : exp1[i]);
        }
        unbuild(&p);
    }
    printf("  lighting_matrices: 8 Windows pixels\n");
}

/* ------------------------------------------------- test_texture_blending */
struct tbs { u32 name, value; };
#define END { 0xffffffffu, 0xffffffffu }
#define TNONE 1
#define TBUMP 2
#define TRED 3
struct tbstage { int texture; struct tbs st[12]; };
struct tbcase { u32 expected; struct tbstage stage[8]; };

static float BUMP1[4], RED1[4];
static void test_wine_texture_blending(void)
{
    static const float bm[4] = { 1, 1, 0, 0 };
    static const struct tbcase tests[] = {
        { 0x80ffff02, { { TNONE, { END } } } },
        { 0x80ffff02, { { TNONE, { { 1, 2 }, { 2, 1 }, END } }, { 0 } } },
        { 0x80ffff02, { { TNONE, { { 1, 2 }, { 2, 1 }, { 4, 2 }, { 5, 1 }, END } } } },
        { 0x80ffff02, { { TNONE, { { 1, 2 }, { 2, 0 }, { 4, 2 }, { 5, 0 }, END } } } },
        { 0x00000000, { { TNONE, { { 1, 2 }, { 2, 5 }, { 4, 2 }, { 5, 5 }, END } } } },
        { 0x80f0f000, { { TNONE, { { 1, 2 }, { 2, 1 }, END } },
                        { TNONE, { { 1, 10 }, { 2, 1 }, { 3, 6 }, { 32, 0x0f0f0f0f }, END } }, { 0 } } },
        { 0x71f0f000, { { TNONE, { { 1, 2 }, { 2, 1 }, { 4, 2 }, { 5, 1 }, END } },
                        { TNONE, { { 1, 10 }, { 2, 1 }, { 3, 6 }, { 4, 10 }, { 5, 1 }, { 6, 6 }, { 32, 0x0f0f0f0f }, END } }, { 0 } } },
        /* bump stage alpha op is ignored */
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 2 }, END } }, { TRED, { { 1, 4 }, END } }, { 0 } } },
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 0 }, END } }, { TRED, { { 1, 4 }, END } }, { 0 } } },
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, END } }, { TRED, { { 1, 4 }, { 4, 2 }, { 5, 1 }, END } }, { 0 } } },
        { 0x00ff0000, { { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, END } }, { TRED, { { 1, 4 }, { 2, 2 }, { 3, 1 }, { 4, 2 }, { 5, 5 }, END } }, { 0 } } },
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 1 }, END } }, { TRED, { { 1, 4 }, { 2, 2 }, { 3, 1 }, { 4, 2 }, { 5, 1 }, END } }, { 0 } } },
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 7 }, { 5, 0 }, { 6, 6 }, { 32, 0x0fffffff }, END } },
                        { TRED, { { 1, 4 }, { 2, 2 }, { 3, 1 }, { 4, 2 }, { 5, 1 }, END } }, { 0 } } },
        { 0x80ff0000, { { TBUMP, { { 1, 22 }, { 4, 5 }, { 5, 0 }, { 6, 6 }, { 32, 0x01ffffff }, END } },
                        { TRED, { { 1, 4 }, { 2, 2 }, { 3, 1 }, { 4, 2 }, { 5, 1 }, END } }, { 0 } } },
        { 0x80ffff00, { { TBUMP, { { 1, 22 }, { 4, 5 }, { 5, 1 }, { 6, 6 }, { 32, 0x01ffffff }, END } },
                        { TRED, { { 1, 4 }, { 2, 1 }, { 3, 1 }, { 4, 2 }, { 5, 1 }, { 6, 6 }, { 27, 6 }, END } }, { 0 } } },
        /* TEMP across a bump stage, 4 stages */
        { 0x01234567, { { TNONE, { { 1, 2 }, { 2, 6 }, { 4, 2 }, { 5, 6 }, { 28, 5 }, { 32, 0x01234567 }, END } },
                        { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, { 28, 5 }, END } },
                        { TRED, { { 1, 2 }, { 2, 2 }, { 4, 2 }, { 5, 2 }, END } },
                        { TNONE, { { 1, 2 }, { 2, 5 }, { 4, 2 }, { 5, 5 }, END } }, { 0 } } },
        { 0x00234567, { { TNONE, { { 1, 2 }, { 2, 6 }, { 4, 2 }, { 5, 6 }, { 28, 5 }, { 32, 0x01234567 }, END } },
                        { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, END } },
                        { TRED, { { 1, 2 }, { 2, 2 }, { 4, 2 }, { 5, 2 }, END } },
                        { TNONE, { { 1, 2 }, { 2, 5 }, END } }, { 0 } } },
        { 0x01234567, { { TNONE, { { 1, 2 }, { 2, 6 }, { 4, 2 }, { 5, 6 }, { 28, 5 }, { 32, 0x01234567 }, END } },
                        { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, { 28, 5 }, END } },
                        { TRED, { { 1, 2 }, { 2, 2 }, { 4, 2 }, { 5, 2 }, END } },
                        { TNONE, { { 1, 2 }, { 2, 5 }, { 4, 2 }, { 5, 5 }, END } }, { 0 } } },
        { 0x01234567, { { TNONE, { { 1, 2 }, { 2, 6 }, { 4, 2 }, { 5, 6 }, { 28, 1 }, { 32, 0x01234567 }, END } },
                        { TBUMP, { { 1, 22 }, { 4, 2 }, { 5, 5 }, { 28, 5 }, END } },
                        { TRED, { { 1, 2 }, { 2, 2 }, { 4, 2 }, { 5, 2 }, { 28, 5 }, END } },
                        { TNONE, { { 1, 2 }, { 2, 1 }, { 4, 2 }, { 5, 1 }, { 28, 1 }, END } }, { 0 } } },
    };
    u32 i, j, k;
    set4(BUMP1, 0.0f, -1.0f / 127.0f, 1, 1);       /* V8U8 0xff00: U = 0, V = -1 */
    argb(RED1, 0x00ff0000);
    for (i = 0; i < NV_ARRAY_SIZE(tests); i++) {
        struct scene sc;
        struct progs p;
        struct vin v;
        struct vout o;
        struct pin pin;
        float c[4];
        scene_init(&sc);
        sc.s.lighting = 0;
        sc.s.decl = FF_DECL_DIFFUSE;
        for (j = 0; j < 8; j++) {
            struct ff_tss *t = &sc.s.tss[j];
            /* default_stage_state */
            t->colorop = FF_D3DTOP_DISABLE; t->colorarg1 = 2; t->colorarg2 = 1;
            t->alphaop = FF_D3DTOP_DISABLE; t->alphaarg1 = 2; t->alphaarg2 = 1;
            t->colorarg0 = t->alphaarg0 = 1; t->resultarg = 1; t->ttff = 0;
            set4(sc.tss_const[j], 0, 0, 0, 0);
            set4(sc.bumpmat[j], 0, 0, 0, 0); sc.lscale[j] = sc.loffset[j] = 0;
            sc.s.tex_target[j] = 0;
            if (!tests[i].stage[j].texture) continue;
            for (k = 0; tests[i].stage[j].st[k].name != 0xffffffffu; k++) {
                u32 n = tests[i].stage[j].st[k].name, val = tests[i].stage[j].st[k].value;
                if (n == 32) { argb(sc.tss_const[j], val); continue; }
                ff_state_set_tss(&sc.s, j, n, val);
            }
            memcpy(sc.bumpmat[j], bm, 16);
            if (tests[i].stage[j].texture == TBUMP || tests[i].stage[j].texture == TRED) {
                struct sh_texture *t2 = &sc.texture[j];
                memset(t2, 0, sizeof *t2);
                t2->target = IR_TEX_2D; t2->width = t2->height = 1;
                t2->texels = tests[i].stage[j].texture == TBUMP ? BUMP1 : RED1;
                sc.s.tex_target[j] = IR_TEX_2D;
            }
        }
        if (build(&sc, &p)) { CHECK(0, "texture_blending %u: build", i); unbuild(&p); continue; }
        memset(&v, 0, sizeof v);
        v.pos[3] = 1;
        argb(v.diffuse, 0x80ffff02);
        run_vs(&sc, &p, &v, &o);
        vout_to_pin(&sc, &o, &pin);
        run_ps(&sc, &p, &pin, c);
        CHECK(match(c, tests[i].expected & 0xffffff, 1) && fabsf(c[3] - ((tests[i].expected >> 24) / 255.0f)) * 255.0f <= 1.5f,
              "texture_blending case %u: got %02x%06x Windows %08x", i, (u32)(c[3] * 255.0f + 0.5f), to_argb(c), tests[i].expected);
        unbuild(&p);
    }
    printf("  texture_blending: %u Windows cases\n", (u32)NV_ARRAY_SIZE(tests));
}

/* --------------------------- texop_range_test, dp3_alpha_test, alphareplicate */
static void test_wine_small_ps_cases(void)
{
    struct scene sc;
    struct progs p;
    struct vin v;
    struct vout o;
    struct pin pin;
    float c[4];

    /* texop_range: (diffuse + diffuse) sat - tfactor(.5) = .5 */
    scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_DIFFUSE;
    argb(sc.tfactor, 0x80808080);
    sc.s.tss[0].colorop = FF_D3DTOP_ADD; sc.s.tss[0].colorarg1 = 0; sc.s.tss[0].colorarg2 = 0;
    sc.s.tss[1].colorop = FF_D3DTOP_SUBTRACT; sc.s.tss[1].colorarg1 = 1; sc.s.tss[1].colorarg2 = 3;
    memset(&v, 0, sizeof v); v.pos[3] = 1; argb(v.diffuse, 0xffffffff);
    if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
        CHECK(match(c, 0x808080, 1), "texop_range >1: got %06x Windows 808080", to_argb(c)); }
    unbuild(&p);
    /* (texture 0 - tfactor .5) sat + diffuse 1 = 1 */
    const_tex(&sc, 0, 0x00000000);
    sc.s.tss[0].colorop = FF_D3DTOP_SUBTRACT; sc.s.tss[0].colorarg1 = 2; sc.s.tss[0].colorarg2 = 3;
    sc.s.tss[1].colorop = FF_D3DTOP_ADD; sc.s.tss[1].colorarg1 = 1; sc.s.tss[1].colorarg2 = 0;
    if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
        CHECK(match(c, 0xffffff, 1), "texop_range <0: got %06x Windows ffffff", to_argb(c)); }
    unbuild(&p);

    /* dp3_alpha: DOTPRODUCT3 replaces the alpha op; stage 1 replicates alpha */
    scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_DIFFUSE;
    set4(sc.tfactor, 1, 1, 1, 1);
    sc.s.tss[0].colorop = FF_D3DTOP_DOTPRODUCT3; sc.s.tss[0].colorarg1 = 0; sc.s.tss[0].colorarg2 = 3;
    sc.s.tss[0].alphaop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].alphaarg1 = 0;
    sc.s.tss[1].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[1].colorarg1 = 1 | FF_D3DTA_ALPHAREPLICATE;
    sc.s.tss[1].alphaop = FF_D3DTOP_DISABLE;
    memset(&v, 0, sizeof v); v.pos[3] = 1; argb(v.diffuse, 0x408080c0);
    if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
        CHECK(match(c, 0x808080, 4), "dp3_alpha: got %06x Windows 808080", to_argb(c)); }
    unbuild(&p);

    /* alphareplicate: SELECTARG1(DIFFUSE | ALPHAREPLICATE) */
    scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_DIFFUSE;
    sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = 0 | FF_D3DTA_ALPHAREPLICATE;
    memset(&v, 0, sizeof v); v.pos[3] = 1; argb(v.diffuse, 0x80ff00ff);
    if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
        CHECK(match(c, 0x808080, 1), "alphareplicate: got %06x Windows 808080", to_argb(c)); }
    unbuild(&p);
    printf("  texop_range / dp3_alpha / alphareplicate: 4 Windows cases\n");
}

/* ------------------------------------- table fog z/w, negative fog, abs() */
static void test_wine_fog_cases(void)
{
    static const struct { float z, w; u32 c; } zw[] = {
        { .7f, 0, 0x4cb200 }, { .7f, .3f, 0x4cb200 }, { .7f, 3, 0x4cb200 }, { .3f, 0, 0xb24c00 },
    };
    u32 i;
    for (i = 0; i < NV_ARRAY_SIZE(zw); i++) {
        struct scene sc; struct progs p; struct vin v; struct vout o; struct pin pin; float c[4];
        scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_XYZRHW | FF_DECL_DIFFUSE;
        sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = 0;
        sc.s.fog_enable = 1; sc.s.fog_table_mode = FF_D3DFOG_LINEAR; sc.fog_start = 0; sc.fog_end = 1;
        argb(sc.fog_color, 0x0000ff00);
        memset(&v, 0, sizeof v); set4(v.pos, 320, 240, zw[i].z, zw[i].w); argb(v.diffuse, 0xffff0000);
        if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
            CHECK(match(c, zw[i].c, 2), "table_fog_zw %u: got %06x Windows %06x", i, to_argb(c), zw[i].c); }
        unbuild(&p);
    }
    /* negative fog: vertex LINEAR on |z| = .5 with proj _33 = 0, start/end (0,1) -> half; (-1,0) -> full; EXP -> 9b6400 */
    {
        static const struct { float start, end; u32 vmode, c; } nf[] = {
            { 0, 1, FF_D3DFOG_LINEAR, 0x808000 }, { -1, 0, FF_D3DFOG_LINEAR, 0x00ff00 }, { 0, 1, FF_D3DFOG_EXP, 0x9b6400 },
        };
        for (i = 0; i < NV_ARRAY_SIZE(nf); i++) {
            struct scene sc; struct progs p; struct vin v; struct vout o; struct pin pin; float c[4];
            scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_DIFFUSE;
            sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = 0;
            sc.s.fog_enable = 1; sc.s.fog_vertex_mode = nf[i].vmode; sc.fog_start = nf[i].start; sc.fog_end = nf[i].end;
            sc.fog_density = 1.0f;
            argb(sc.fog_color, 0x0000ff00);
            sc.proj = ident(); sc.proj.m[10] = 0.0f;
            memset(&v, 0, sizeof v); set4(v.pos, 0, 0, -.5f, 1); argb(v.diffuse, 0xffff0000);
            if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
                CHECK(match(c, nf[i].c, 2), "negative vertex fog %u: got %06x Windows %06x", i, to_argb(c), nf[i].c); }
            unbuild(&p);
        }
        /* XYZRHW table fog on z = -.5: GeForce 8+ abs() -> start 0 end 1: 808000; start -1 end 0: 00ff00 */
        for (i = 0; i < 2; i++) {
            struct scene sc; struct progs p; struct vin v; struct vout o; struct pin pin; float c[4];
            u32 exp = i ? 0x00ff00 : 0x808000;
            scene_init(&sc); sc.s.lighting = 0; sc.s.decl = FF_DECL_XYZRHW | FF_DECL_DIFFUSE;
            sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = 0;
            sc.s.fog_enable = 1; sc.s.fog_table_mode = FF_D3DFOG_LINEAR;
            sc.fog_start = i ? -1.0f : 0.0f; sc.fog_end = i ? 0.0f : 1.0f;
            argb(sc.fog_color, 0x0000ff00);
            memset(&v, 0, sizeof v); set4(v.pos, 320, 240, -.5f, 1); argb(v.diffuse, 0xffff0000);
            if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o); vout_to_pin(&sc, &o, &pin); run_ps(&sc, &p, &pin, c);
                CHECK(match(c, exp, 2), "negative table fog (GeForce8+ abs) %u: got %06x Windows %06x", i, to_argb(c), exp); }
            unbuild(&p);
        }
    }
    printf("  fog: table z/w (4), negative (5) Windows cases\n");
}

/* --------------------------------------------------------- test_pointsize */
static void test_wine_pointsize(void)
{
    static const struct { int pv; float size; u32 exp; } t[] = { { 0, 32, 45 }, { 1, 24, 33 } };
    u32 i;
    for (i = 0; i < 2; i++) {
        struct scene sc; struct progs p; struct vin v; struct vout o;
        scene_init(&sc); sc.s.lighting = 0; sc.s.decl = t[i].pv ? FF_DECL_PSIZE : 0;
        sc.s.draw_points = 1; sc.s.point_scale_enable = 1;
        sc.ps_a = sc.ps_b = sc.ps_c = 1.0f; sc.point_size = 32.0f; sc.point_min = 1.0f; sc.point_max = 256.0f;
        sc.vp_w = sc.vp_h = 128;
        memset(&v, 0, sizeof v); set4(v.pos, 64, 64, .1f, 1); v.psize = t[i].size;
        if (!build(&sc, &p)) { run_vs(&sc, &p, &v, &o);
            CHECK((u32)o.psize == t[i].exp, "pointsize scaled %u: got %.3f Windows %u", i, (double)o.psize, t[i].exp); }
        unbuild(&p);
    }
    printf("  pointsize: 2 Windows cases\n");
}

/* ------------------------------------------------------ test_texcoordindex */
static float T1[16], T2[16];
static void test_wine_texcoordindex(void)
{
    static const u32 t1[4] = { 0xff000000, 0xff00ff00, 0xff0000ff, 0xff00ffff }, t2[4] = { 0xff000000, 0xff0000ff, 0xffff0000, 0xffff00ff };
    /* quad corners: tc1, tc2, tc3 per vertex; pixel quadrant centres */
    static const float q[4][3][2] = { { { 0, 1 }, { 0, 0 }, { 1, 1 } }, { { 0, 0 }, { 0, 1 }, { 1, 0 } },
                                      { { 1, 1 }, { 1, 0 }, { 0, 1 } }, { { 1, 0 }, { 1, 1 }, { 0, 0 } } };
    static const u32 exp[3][4] = { { 0x0000ff, 0x00ffff, 0xff0000, 0xffffff }, { 0x0000ff, 0x00ffff, 0x000000, 0x00ffff },
                                   { 0x0000ff, 0x00ffff, 0xff00ff, 0xffff00 } };
    static const float pix[4][2] = { { 160, 120 }, { 480, 120 }, { 160, 360 }, { 480, 360 } };
    u32 pass, i, j, k;
    for (i = 0; i < 4; i++) { argb(&T1[4 * i], t1[i]); argb(&T2[4 * i], t2[i]); }
    for (pass = 0; pass < 3; pass++) {
        struct scene sc; struct progs p; struct vout o[4];
        scene_init(&sc); sc.s.lighting = 0; sc.s.decl = 0;
        sc.s.decl_tc_dims[0] = sc.s.decl_tc_dims[1] = sc.s.decl_tc_dims[2] = 2;
        for (i = 0; i < 2; i++) {
            struct sh_texture *t = &sc.texture[i];
            memset(t, 0, sizeof *t); t->target = IR_TEX_2D; t->width = t->height = 2; t->texels = i ? T2 : T1;
            t->filter = SH_FILTER_POINT; sc.s.tex_target[i] = IR_TEX_2D;
        }
        sc.s.tss[0].colorop = FF_D3DTOP_SELECTARG1; sc.s.tss[0].colorarg1 = 2;
        sc.s.tss[1].colorop = FF_D3DTOP_ADD; sc.s.tss[1].colorarg1 = 2; sc.s.tss[1].colorarg2 = 1;
        sc.s.tss[0].texcoordindex = 1; sc.s.tss[1].texcoordindex = 0;
        if (pass == 1) { sc.s.tss[1].ttff = FF_D3DTTFF_COUNT2; memset(&sc.tex[1], 0, sizeof sc.tex[1]); sc.tex[1].m[0] = 1; }
        if (pass == 2) sc.s.tss[1].texcoordindex = 2;
        if (build(&sc, &p)) { CHECK(0, "texcoordindex: build"); unbuild(&p); continue; }
        for (j = 0; j < 4; j++) {
            struct vin v;
            memset(&v, 0, sizeof v);
            set4(v.pos, j < 2 ? -1 : 1, j & 1 ? 1 : -1, 0, 1);
            for (k = 0; k < 3; k++) { v.tc[k][0] = q[j][k][0]; v.tc[k][1] = q[j][k][1]; }
            run_vs(&sc, &p, &v, &o[j]);
        }
        for (i = 0; i < 4; i++) {
            /* bilinear interpolation of the quad (two triangles, but the attributes are affine) */
            struct pin pin; float c[4];
            float fx = pix[i][0] / 640.0f, fy = 1.0f - pix[i][1] / 480.0f;   /* 0..1 across the quad */
            memset(&pin, 0, sizeof pin);
            for (k = 0; k < 8; k++) {
                int c2;
                for (c2 = 0; c2 < 4; c2++)
                    pin.tc[k][c2] = (1 - fx) * ((1 - fy) * o[0].tc[k][c2] + fy * o[1].tc[k][c2]) + fx * ((1 - fy) * o[2].tc[k][c2] + fy * o[3].tc[k][c2]);
            }
            set4(pin.diffuse, 1, 1, 1, 1);
            run_ps(&sc, &p, &pin, c);
            CHECK(match(c, exp[pass][i], 2), "texcoordindex pass %u pixel %u: got %06x Windows %06x", pass, i, to_argb(c), exp[pass][i]);
        }
        unbuild(&p);
    }
    printf("  texcoordindex: 12 Windows pixels\n");
}

/* Windows results from Wine's dlls/ddraw/tests/ddraw7.c (IDirect3DDevice7,
 * non-legacy lighting), ProcessVertices output of vertex 0:
 *   test_specular_lighting: material specular alpha 0.5, lights' specular
 *     alpha 0 -> the specular colour's alpha is 0x80 for every light type;
 *   test_lighting: default light (directional, diffuse 1, direction
 *     (0,0,1)), vertex colour from COLOR1, identity / rotation+translation /
 *     non-affine world, and 1-weight blending with the vertex's w as weight. */
static void test_windows_ddraw7(void)
{
    static const mat4 transf = { { 0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 10, 10, 10, 1 } };
    static const mat4 nonaffine = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 10, 10, 10, 0 } };
    static const struct { int world; float pos[3], w, nrm[3]; u32 diffuse; const char *what; } lt[] = {
        { 0, { -1, -1, 0 }, 1, { 0, 0, -1 }, 0xff0000ff, "lit quad with light" },
        { 1, { -10, -11, 11 }, 1, { -1, 0, 0 }, 0xff0000ff, "lit quad with transformation matrix" },
        { 2, { -11, -11, -10 }, 1, { 0, 0, -1 }, 0xff000000, "lit quad with non-affine matrix" },
        { 3, { -11, -11, -10 }, 0.2f, { 0, 0, -1 }, 0xff0000cc, "lit quad with vertex blending" },
    };
    u32 type, i, k;
    for (type = 1; type <= 3; type++) {
        struct scene sc;
        struct progs p;
        struct vin v;
        struct vout o;
        scene_init(&sc);
        sc.s.decl = FF_DECL_NORMAL;
        sc.s.specular_enable = 1;
        sc.s.nlights = 1; sc.s.light_type[0] = type;
        set4(sc.mat_specular, 1, 1, 1, 0.5f);
        sc.power = 30.0f;
        memset(&sc.lights[0], 0, sizeof sc.lights[0]);
        sc.lights[0].type = type;
        set4(sc.lights[0].specular, 1, 1, 1, 0);
        sc.lights[0].range = 100; sc.lights[0].att2 = 1; sc.lights[0].dir[2] = 1;
        sc.lights[0].falloff = 1; sc.lights[0].theta = (float)M_PI / 12; sc.lights[0].phi = (float)M_PI / 3;
        if (build(&sc, &p)) { CHECK(0, "ddraw7 specular alpha: build"); unbuild(&p); continue; }
        for (i = 0; i < 3; i++) {
            memset(&v, 0, sizeof v);
            set4(v.pos, 0.5f * (float)i - 0.5f, 0.25f * (float)i, 1, 1);
            v.normal[2] = -1;
            run_vs(&sc, &p, &v, &o);
            CHECK(fabsf(o.specular[3] - 128.0f / 255.0f) <= 1.0f / 255.0f,
                  "ddraw7 specular alpha, light type %u vertex %u: %.4f, Windows 0x80", type, i, (double)o.specular[3]);
        }
        unbuild(&p);
    }
    for (i = 0; i < NV_ARRAY_SIZE(lt); i++) {
        struct scene sc;
        struct progs p;
        struct vin v;
        struct vout o;
        float e[4];
        scene_init(&sc);
        sc.s.decl = FF_DECL_NORMAL | FF_DECL_DIFFUSE;
        sc.s.nlights = 1; sc.s.light_type[0] = FF_D3DLIGHT_DIRECTIONAL;
        memset(&sc.lights[0], 0, sizeof sc.lights[0]);
        sc.lights[0].type = FF_D3DLIGHT_DIRECTIONAL;
        set4(sc.lights[0].diffuse, 1, 1, 1, 0);
        sc.lights[0].dir[2] = 1;
        if (lt[i].world == 1) sc.world[0] = transf;
        if (lt[i].world == 2) sc.world[0] = nonaffine;
        if (lt[i].world == 3) { sc.world[0] = transf; sc.s.vertex_blend = FF_D3DVBF_1WEIGHTS; }
        if (build(&sc, &p)) { CHECK(0, "ddraw7 lighting: build"); unbuild(&p); continue; }
        memset(&v, 0, sizeof v);
        set4(v.pos, lt[i].pos[0], lt[i].pos[1], lt[i].pos[2], 1);
        memcpy(v.normal, lt[i].nrm, sizeof lt[i].nrm);
        v.weights[0] = lt[i].w;                 /* D3DFVF_XYZB1: the vertex's beta */
        argb(v.diffuse, 0xff0000ff);
        run_vs(&sc, &p, &v, &o);
        argb(e, lt[i].diffuse);
        for (k = 0; k < 4; k++)
            CHECK(fabsf(o.diffuse[k] - e[k]) <= 1.5f / 255.0f, "ddraw7 %s: diffuse " V4 ", Windows %08x",
                  lt[i].what, A4(o.diffuse), lt[i].diffuse);
        unbuild(&p);
    }
    printf("  ddraw7: specular alpha (9) and lighting matrices (4) Windows cases\n");
}

/* indexed blending with matrix indices up to 255: the relatively addressed
 * palette reaches c[2167] (the backend must bind const_rel_range) */
static void test_palette(void)
{
    u32 vb, col;
    for (vb = 0; vb < 2; vb++)
        for (col = 0; col < 2; col++) {
            struct scene sc;
            struct vin v;
            char what[64];
            int i;
            basic_scene(&sc); basic_vertex(&v);
            sc.npal = NPAL;
            for (i = 1; i < NPAL; i++) {
                sc.world[i] = sc.world[0];
                sc.world[i].m[12] += 0.01f * (float)i; sc.world[i].m[1] += 0.002f * (float)i;
                sc.world[i].m[10] -= 0.001f * (float)i;
            }
            sc.s.nlights = 1; sc.s.light_type[0] = 3;
            set_light(&sc.lights[0], 3, 0, 0, 0, 0.2f, -0.5f, 1);
            sc.s.vertex_blend = vb ? FF_D3DVBF_0WEIGHTS : FF_D3DVBF_3WEIGHTS;
            sc.s.indexed_blend = 1;
            sc.s.decl |= col ? FF_DECL_BLENDIDX_COLOR : FF_DECL_BLENDIDX_UBYTE4;
            set4(v.indices, 255, 130, 17, 254);
            if (col) for (i = 0; i < 4; i++) v.indices[i] /= 255.0f;
            compare("palette, exact indices", &sc, &v, 2e-4f);
            /* not exactly integral: rounds to the nearest matrix (catches
             * floor rounding and rounding after the stride multiply) */
            set4(v.indices, 254.7f, 129.6f, 17.3f, 253.8f);
            if (col) for (i = 0; i < 4; i++) v.indices[i] /= 255.0f;
            snprintf(what, sizeof what, "palette indices up to 255, %s, %s", vb ? "0WEIGHTS" : "3 weights", col ? "D3DCOLOR" : "UBYTE4");
            compare(what, &sc, &v, 2e-4f);
        }
}

static void test_random(void)
{
    u32 it, bad = 0, n = ff_random_n;
    if (getenv("FF_RANDOM")) n = (u32)strtoul(getenv("FF_RANDOM"), NULL, 0);
    for (it = 0; it < n; it++) {
        struct scene sc;
        struct vin v;
        char what[48];
        random_scene(&sc, &v);
        snprintf(what, sizeof what, "random state %u", it);
        if (!compare(what, &sc, &v, 1e-3f)) bad++;
    }
    printf("  %u random states against the reference, %u mismatches\n", n, bad);
}

/* every program the generators produce validates; print sizes of a few */
static void test_sizes(void)
{
    struct scene sc;
    struct vin v;
    struct progs p;
    basic_scene(&sc); basic_vertex(&v);
    sc.s.nlights = 8;
    {
        int i;
        for (i = 0; i < 8; i++) { set_light(&sc.lights[i], 2, 0, 0, 0, 0, 0, 1); sc.s.light_type[i] = 2; }
    }
    sc.s.specular_enable = 1; sc.s.vertex_blend = 3; sc.s.fog_enable = 1; sc.s.fog_vertex_mode = 3;
    if (!build(&sc, &p)) printf("  worst-case vertex program (3 weights, 8 spots, specular, fog): %u IR instructions\n", p.vs.ninst);
    unbuild(&p);
    basic_scene(&sc);
    sc.s.lighting = 0;
    if (!build(&sc, &p)) printf("  simplest program pair (unlit, MODULATE): vs %u, ps %u IR instructions\n", p.vs.ninst, p.ps.ninst);
    unbuild(&p);
}

static int ff_run_all(const char *name)
{
    ff_windows_data = 1;
    test_windows_specular();
    test_windows_color_vertex();
    test_windows_texop();
    test_windows_bump();
    test_windows_fog();
    test_windows_texgen();
    test_windows_ttff();
    ff_windows_data = 0;
    test_lights();
    test_blend();
    test_fog_modes();
    test_gl_fog();
    test_gl_lighting();
    test_gl_texgen();
    test_fog_behind_vs();
    test_dither();
    test_dblend();
    test_a2c();
    test_colorkey();
    test_texgen_xform();
    test_points();
    test_texops();
    test_gl_scale();
    test_gl_ops();
    test_gl_dot3();
    test_gl_shadow();
    test_stage_rules();
    test_games();
    ff_windows_data = 1;
    test_wine_lighting_matrices();
    test_wine_texture_blending();
    test_wine_small_ps_cases();
    test_wine_fog_cases();
    test_wine_pointsize();
    test_wine_texcoordindex();
    test_windows_ddraw7();
    ff_windows_data = 0;
    test_palette();
    test_random();
    test_sizes();
    if (fails) { printf("%s: %d failures in %d checks\n", name, fails, checks); return 1; }
    printf("%s: ok (%d checks)\n", name, checks);
    return 0;
}

#ifndef FF_NO_MAIN
int main(void)
{
    return ff_run_all("test_ff");
}
#endif
