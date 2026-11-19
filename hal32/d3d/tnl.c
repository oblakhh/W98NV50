/* SPDX-License-Identifier: MIT */
/*
 * tnl.c - transform and lighting state (hal32/design.md section 19).
 *
 * The DP2 tokens SETTRANSFORM, CREATELIGHT, SETLIGHT and SETMATERIAL fill
 * the context's shadow; before a draw with untransformed vertices the
 * fixed-function vertex program's constants are computed from it in the
 * layout of shader/frontend/ffconst.h, which is normative for every value
 * written here (matrices as columns, lights in view space, the normal
 * matrix from the 4x4 inverse).
 */
#include "d3d/d3d.h"
#include "frontend/ffconst.h"

/* D3DTRANSFORMSTATE_* (DX7 d3dtypes.h; not every header the HAL sees has
 * the texture ones) */
#define TS_WORLD 1
#define TS_VIEW 2
#define TS_PROJECTION 3
#define TS_WORLD1 4
#define TS_WORLD3 6
#define TS_TEXTURE0 16
#define TS_TEXTURE7 23

static D3DMATRIX identity;

void tnl_init(D3DCTX *c)
{
    DWORD i;
    ZeroMemory(&identity, sizeof identity);
    identity._11 = identity._22 = identity._33 = identity._44 = 1.0f;
    for (i = 0; i < 4; i++) c->world[i] = identity;
    c->view = identity;
    c->proj = identity;
    for (i = 0; i < FF_MAX_STAGES; i++) c->texm[i] = identity;
    ZeroMemory(&c->mat, sizeof c->mat);
    ZeroMemory(c->light, sizeof c->light);
}

/* D3DTRANSFORMSTATETYPE as the DX7 runtime sends it, and the DX8 numbers
 * (D3DTS_WORLDMATRIX(n) = 256 + n) */
void tnl_set_transform(D3DCTX *c, DWORD type, const D3DMATRIX *m)
{
    if (type == TS_WORLD) c->world[0] = *m;
    else if (type == TS_VIEW) c->view = *m;
    else if (type == TS_PROJECTION) c->proj = *m;
    else if (type >= TS_WORLD1 && type <= TS_WORLD3) c->world[type - 3] = *m;
    else if (type >= TS_TEXTURE0 && type <= TS_TEXTURE7) c->texm[type - TS_TEXTURE0] = *m;
    else if (type >= 256 && type < 260) c->world[type - 256] = *m;
    else return;
    c->dirty |= D3DDIRTY_VSCONST;
}

/* MULTIPLYTRANSFORM (DX8): the matrix becomes m * current, as
 * IDirect3DDevice8::MultiplyTransform defines it */
const D3DMATRIX *tnl_transform(const D3DCTX *c, DWORD type)
{
    return type == TS_WORLD ? &c->world[0] : type == TS_VIEW ? &c->view
         : type == TS_PROJECTION ? &c->proj
         : type >= TS_WORLD1 && type <= TS_WORLD3 ? &c->world[type - 3]
         : type >= TS_TEXTURE0 && type <= TS_TEXTURE7 ? &c->texm[type - TS_TEXTURE0]
         : type >= 256 && type < 260 ? &c->world[type - 256] : NULL;
}

/* r = a * b (r may be a or b) */
void tnl_mat_mul(D3DMATRIX *r, const D3DMATRIX *a, const D3DMATRIX *b)
{
    const float *x = &a->_11, *y = &b->_11;
    D3DMATRIX t;
    float *o = &t._11;
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float sum = 0.0f;
            for (k = 0; k < 4; k++) sum += x[i * 4 + k] * y[k * 4 + j];
            o[i * 4 + j] = sum;
        }
    *r = t;
}

void tnl_multiply_transform(D3DCTX *c, DWORD type, const D3DMATRIX *m)
{
    const D3DMATRIX *cur = tnl_transform(c, type);
    D3DMATRIX r;
    if (!cur) return;
    tnl_mat_mul(&r, m, cur);
    tnl_set_transform(c, type, &r);
}

/* the slot of light `index`, made if need be: a free slot, else one whose
 * light is off (its data is lost; logged), else none */
static int light_slot(D3DCTX *c, DWORD index)
{
    static DWORD n_evicted;
    int i, free_ = -1, off = -1;
    for (i = 0; i < D3D_MAX_LIGHTS; i++) {
        if (c->light[i].used && c->light[i].index == index) return i;
        if (!c->light[i].used && free_ < 0) free_ = i;
        if (c->light[i].used && !c->light[i].on && off < 0) off = i;
    }
    if (free_ < 0) {
        if (off < 0) return -1;
        if (n_evicted++ < 8) hal_log("ctx %lu: %d light slots used, light %lu takes the slot of %lu (off)", c->id,
                                     D3D_MAX_LIGHTS, index, c->light[off].index);
        free_ = off;
    }
    ZeroMemory(&c->light[free_], sizeof c->light[free_]);
    c->light[free_].used = 1;
    c->light[free_].index = index;
    return free_;
}

/* light `index` as it is now, without making a slot; FALSE: not known */
BOOL tnl_light_get(const D3DCTX *c, DWORD index, BYTE *on, D3DLIGHT7 *l)
{
    int i;
    for (i = 0; i < D3D_MAX_LIGHTS; i++)
        if (c->light[i].used && c->light[i].index == index) {
            *on = c->light[i].on;
            *l = c->light[i].l;
            return TRUE;
        }
    return FALSE;
}

void tnl_create_light(D3DCTX *c, DWORD index)
{
    light_slot(c, index);
}

void tnl_set_light(D3DCTX *c, DWORD index, DWORD what, const D3DLIGHT7 *l)
{
    int k = light_slot(c, index);
    if (k < 0) return;
    if (what == D3DHAL_SETLIGHT_ENABLE) c->light[k].on = 1;
    else if (what == D3DHAL_SETLIGHT_DISABLE) c->light[k].on = 0;
    else if (what == D3DHAL_SETLIGHT_DATA && l) c->light[k].l = *l;
    c->dirty |= D3DDIRTY_VSCONST;
}

/* SETCLIPPLANE: the plane in world space (fixed function) */
void tnl_set_clip_plane(D3DCTX *c, DWORD index, const float *plane)
{
    if (index >= 8) return;
    CopyMemory(c->clipplane[index], plane, 4 * sizeof(float));
    c->dirty |= D3DDIRTY_VSCONST;
}

void tnl_set_material(D3DCTX *c, const D3DMATERIAL7 *m)
{
    c->mat = *m;
    c->dirty |= D3DDIRTY_VSCONST;
}

/* the enabled lights into the key state, in index order; at most 8 */
void tnl_lights(D3DCTX *c)
{
    DWORD i, n = 0;
    for (i = 0; i < D3D_MAX_LIGHTS && n < FF_MAX_LIGHTS; i++)
        if (c->light[i].used && c->light[i].on) {
            c->light_map[n] = (BYTE)i;
            c->ff.light_type[n] = c->light[i].l.dltType;
            n++;
        }
    c->ff.nlights = n;
}

/* ------------------------------------------------------------ matrices */

static void mul(D3DMATRIX *out, const D3DMATRIX *a, const D3DMATRIX *b)
{
    const float *x = &a->_11, *y = &b->_11;
    float r[16];
    DWORD i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float s = 0.0f;
            for (k = 0; k < 4; k++) s += x[i * 4 + k] * y[k * 4 + j];
            r[i * 4 + j] = s;
        }
    CopyMemory(&out->_11, r, sizeof r);
}

/* 4x4 inverse by cofactors; FALSE if singular */
static BOOL invert(D3DMATRIX *out, const D3DMATRIX *in)
{
    const float *m = &in->_11;
    float inv[16], det;
    DWORD i;
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det == 0.0f) return FALSE;
    det = 1.0f / det;
    for (i = 0; i < 16; i++) (&out->_11)[i] = inv[i] * det;
    return TRUE;
}

/* a matrix as columns: c[j] = (_1j, _2j, _3j, _4j) */
static void columns(float (*k)[4], const D3DMATRIX *m)
{
    const float *x = &m->_11;
    DWORD i, j;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 4; i++) k[j][i] = x[i * 4 + j];
}

static void color4(float *k, const D3DCOLORVALUE *c)
{
    k[0] = c->r;
    k[1] = c->g;
    k[2] = c->b;
    k[3] = c->a;
}

/* (x, y, z, w) * m */
static void xform(float *out, const float *v, const D3DMATRIX *m)
{
    const float *x = &m->_11;
    DWORD j;
    for (j = 0; j < 4; j++) out[j] = v[0] * x[j] + v[1] * x[4 + j] + v[2] * x[8 + j] + v[3] * x[12 + j];
}

static float rsqrt_len(const float *v)
{
    float l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    /* no libm here: Newton's square root, enough for unit vectors */
    float s = l > 1.0f ? l : 1.0f;
    DWORD i;
    if (l <= 0.0f) return 0.0f;
    for (i = 0; i < 40; i++) s = 0.5f * (s + l / s);
    return 1.0f / s;
}

/* cos(x/2) for a spot cone angle in radians, without libm */
static float cos_half(float x)
{
    float h = x * 0.5f, h2, r;
    while (h > 3.14159265f) h -= 6.28318531f;
    while (h < -3.14159265f) h += 6.28318531f;
    h2 = h * h;
    r = 1.0f - h2 / 2.0f * (1.0f - h2 / 12.0f * (1.0f - h2 / 30.0f * (1.0f - h2 / 56.0f * (1.0f - h2 / 90.0f *
        (1.0f - h2 / 132.0f)))));
    return r;
}

/* the constants of the fixed-function vertex program that come from T&L
 * state; order[k] is ff_build_keys' light order (slot -> enabled light) */
void tnl_constants(D3DCTX *c, float (*k)[4], const BYTE *order, DWORD nvec)
{
    DWORD n, s;
    const D3DMATRIX *p = &c->proj;
    columns(&k[FFVS_C_PROJ], p);
    /* table fog depth: z for an affine projection, else w */
    if (p->_14 == 0.0f && p->_24 == 0.0f && p->_34 == 0.0f && p->_44 == 1.0f) {
        k[FFVS_C_FOGSEL][0] = 1.0f;
        k[FFVS_C_FOGSEL][1] = 0.0f;
    } else {
        k[FFVS_C_FOGSEL][0] = 0.0f;
        k[FFVS_C_FOGSEL][1] = 1.0f;
    }
    color4(k[FFVS_C_MAT_DIFFUSE], &c->mat.dcvDiffuse);
    color4(k[FFVS_C_MAT_AMBIENT], &c->mat.dcvAmbient);
    color4(k[FFVS_C_MAT_SPECULAR], &c->mat.dcvSpecular);
    color4(k[FFVS_C_MAT_EMISSIVE], &c->mat.dcvEmissive);
    k[FFVS_C_MAT_POWER][0] = c->mat.dvPower;
    for (n = 0; n < 4; n++) {           /* WORLD(n) * VIEW and its normal matrix */
        D3DMATRIX wv, inv;
        DWORD j;
        /* WORLD1..3 sit past what a program without vertex blending reads
         * (FFVS_C_WV(1) = 127): not sent, so not computed */
        if (n && FFVS_C_WV(n) >= nvec) break;
        mul(&wv, &c->world[n], &c->view);
        columns(&k[FFVS_C_WV(n)], &wv);
        if (!invert(&inv, &wv)) inv = wv;
        /* column j of N = row j of the inverse (first three components) */
        for (j = 0; j < 3; j++) {
            const float *row = &inv._11 + j * 4;
            k[FFVS_C_WV(n) + 4 + j][0] = row[0];
            k[FFVS_C_WV(n) + 4 + j][1] = row[1];
            k[FFVS_C_WV(n) + 4 + j][2] = row[2];
            k[FFVS_C_WV(n) + 4 + j][3] = 0.0f;
        }
    }
    for (s = 0; s < FF_MAX_STAGES; s++) columns(&k[FFVS_C_TEXMAT(s)], &c->texm[s]);
    /* user clip planes to view space: a point x (row vector) is inside if
     * x_world . p >= 0; x_world = x_view * inverse(VIEW), so the view-space
     * plane is inverse(VIEW) * p (p as a column) */
    {
        D3DMATRIX iv;
        if (!invert(&iv, &c->view)) iv = c->view;
        for (n = 0; n < 8; n++) {
            const float *p = c->clipplane[n], *m = &iv._11;
            DWORD i;
            for (i = 0; i < 4; i++)
                k[FFVS_C_CLIPPLANE + n][i] = m[i * 4] * p[0] + m[i * 4 + 1] * p[1] + m[i * 4 + 2] * p[2] + m[i * 4 + 3] * p[3];
        }
    }
    for (s = 0; s < c->ff.nlights; s++) {
        const D3DLIGHT7 *l = &c->light[c->light_map[order ? order[s] : s]].l;
        float *L = k[FFVS_C_LIGHT(s)], v[4], d[4], r;
        color4(L, &l->dcvDiffuse);
        color4(L + 4, &l->dcvSpecular);
        color4(L + 8, &l->dcvAmbient);
        v[0] = l->dvPosition.x; v[1] = l->dvPosition.y; v[2] = l->dvPosition.z; v[3] = 1.0f;
        xform(L + 12, v, &c->view);
        L[15] = 1.0f;
        if (l->dltType == 4) {          /* D3DLIGHT_PARALLELPOINT (DX6) */     /* DX6: direction from the position */
            r = rsqrt_len(L + 12);
            L[16] = L[12] * r; L[17] = L[13] * r; L[18] = L[14] * r; L[19] = 0.0f;
        } else {
            v[0] = l->dvDirection.x; v[1] = l->dvDirection.y; v[2] = l->dvDirection.z; v[3] = 0.0f;
            xform(d, v, &c->view);
            r = rsqrt_len(d);
            L[16] = -d[0] * r; L[17] = -d[1] * r; L[18] = -d[2] * r; L[19] = 0.0f;
        }
        L[20] = l->dvRange;
        L[21] = l->dvAttenuation0;
        L[22] = l->dvAttenuation1;
        L[23] = l->dvAttenuation2;
        if (l->dltType == D3DLIGHT_SPOT) {
            float cp = cos_half(l->dvPhi), ct = cos_half(l->dvTheta);
            L[24] = cp;
            L[25] = ct - cp > 0.0f ? 1.0f / (ct - cp) : 1e30f;
            L[26] = l->dvFalloff;
            L[27] = 0.0f;
        }
    }
}
