/* SPDX-License-Identifier: MIT */
/*
 * test_ffkeys.c - fixed-function keys: layout (no padding, byte-hashable),
 * canonicalisation (equivalent D3D states give identical keys, different
 * code gives different keys), the DP2 token setters, the hash, and the
 * D3D constant values in keys.h against MinGW-w64's d3d9types.h /
 * d3d8types.h when those headers are installed; OpenGL's attenuated points
 * (gl/ffmap.c: GL 1.4 3.3 through the generators' point scale).
 */
#include "shader.h"
#include "ir/ir.h"
#include "frontend/keys.h"
#include "frontend/ffconst.h"
#include "interp/interp.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ------------------------------------------------------------ layout */

#define FSZ(T, f) sizeof(((struct T *)0)->f)
#define FIELD(T, f) { #f, offsetof(struct T, f), FSZ(T, f) }
struct field { const char *name; size_t off, size; };

static void check_layout(const char *name, const struct field *f, unsigned n, size_t total)
{
    size_t at = 0;
    unsigned i;
    for (i = 0; i < n; i++) {
        CHECK(f[i].off == at, "%s.%s at offset %u, expected %u (padding hole)", name, f[i].name, (unsigned)f[i].off, (unsigned)at);
        at = f[i].off + f[i].size;
    }
    CHECK(at == total, "%s: fields cover %u bytes, sizeof is %u (tail padding)", name, (unsigned)at, (unsigned)total);
    CHECK(total % 4 == 0, "%s: size %u not a multiple of 4", name, (unsigned)total);
}

static void test_layout(void)
{
    static const struct field vs[] = {
        FIELD(ffvs_key, version), FIELD(ffvs_key, xyzrhw), FIELD(ffvs_key, blend_weights), FIELD(ffvs_key, blend_indexed),
        FIELD(ffvs_key, tween), FIELD(ffvs_key, tween_normal), FIELD(ffvs_key, normal), FIELD(ffvs_key, normalize),
        FIELD(ffvs_key, lighting), FIELD(ffvs_key, nlights_dir), FIELD(ffvs_key, nlights_point), FIELD(ffvs_key, nlights_spot),
        FIELD(ffvs_key, specular), FIELD(ffvs_key, local_viewer), FIELD(ffvs_key, diffuse_src), FIELD(ffvs_key, ambient_src),
        FIELD(ffvs_key, specular_src), FIELD(ffvs_key, emissive_src), FIELD(ffvs_key, has_diffuse), FIELD(ffvs_key, has_specular),
        FIELD(ffvs_key, fog), FIELD(ffvs_key, fog_range), FIELD(ffvs_key, point_size), FIELD(ffvs_key, point_per_vertex),
        FIELD(ffvs_key, point_scale), FIELD(ffvs_key, clip_planes), FIELD(ffvs_key, tc_out_mask), FIELD(ffvs_key, fog_eye),
        FIELD(ffvs_key, tc_gen), FIELD(ffvs_key, tc_src), FIELD(ffvs_key, tc_dims), FIELD(ffvs_key, tc_xform), FIELD(ffvs_key, tc_proj),
        FIELD(ffvs_key, gl_light), FIELD(ffvs_key, gl_back), FIELD(ffvs_key, gl_pos_w), FIELD(ffvs_key, gl_pad), FIELD(ffvs_key, tc_glgen)
    };
    static const struct field st[] = {
        FIELD(ffps_stage, cop), FIELD(ffps_stage, carg0), FIELD(ffps_stage, carg1), FIELD(ffps_stage, carg2),
        FIELD(ffps_stage, aop), FIELD(ffps_stage, aarg0), FIELD(ffps_stage, aarg1), FIELD(ffps_stage, aarg2),
        FIELD(ffps_stage, result_temp), FIELD(ffps_stage, tex), FIELD(ffps_stage, proj), FIELD(ffps_stage, bump),
        FIELD(ffps_stage, cshift), FIELD(ffps_stage, ashift), FIELD(ffps_stage, carg3), FIELD(ffps_stage, aarg3),
        FIELD(ffps_stage, shadow), FIELD(ffps_stage, spad)
    };
    static const struct field ps[] = {
        FIELD(ffps_key, version), FIELD(ffps_key, nstages), FIELD(ffps_key, specular_add), FIELD(ffps_key, fog),
        FIELD(ffps_key, fog_pos), FIELD(ffps_key, dither), FIELD(ffps_key, ckey), FIELD(ffps_key, fog_abs),
        FIELD(ffps_key, flat), FIELD(ffps_key, a2c), FIELD(ffps_key, a2c_ref), FIELD(ffps_key, dblend),
        FIELD(ffps_key, st)
    };
    check_layout("ffvs_key", vs, NV_ARRAY_SIZE(vs), sizeof(struct ffvs_key));
    check_layout("ffps_stage", st, NV_ARRAY_SIZE(st), sizeof(struct ffps_stage));
    check_layout("ffps_key", ps, NV_ARRAY_SIZE(ps), sizeof(struct ffps_key));
    CHECK(sizeof(struct ffps_key) == 12 + FF_MAX_STAGES * sizeof(struct ffps_stage), "ffps_key stage array padded");
}

/* ------------------------------------------------------ canonical keys */

static struct ffvs_key VK1, VK2;
static struct ffps_key PK1, PK2;

static void keys(const struct ff_d3d_state *s, struct ffvs_key *vk, struct ffps_key *pk)
{
    memset(vk, 0xA5, sizeof *vk);          /* garbage: the builder must overwrite everything */
    memset(pk, 0x5A, sizeof *pk);
    ff_build_keys(s, vk, pk, NULL);
}

static int same(const struct ff_d3d_state *a, const struct ff_d3d_state *b)
{
    keys(a, &VK1, &PK1);
    keys(b, &VK2, &PK2);
    return !memcmp(&VK1, &VK2, sizeof VK1) && !memcmp(&PK1, &PK2, sizeof PK1) &&
           ff_key_hash(&VK1, sizeof VK1) == ff_key_hash(&VK2, sizeof VK2) &&
           ff_key_hash(&PK1, sizeof PK1) == ff_key_hash(&PK2, sizeof PK2);
}

static int same_ps(const struct ff_d3d_state *a, const struct ff_d3d_state *b)
{
    keys(a, &VK1, &PK1);
    keys(b, &VK2, &PK2);
    return !memcmp(&PK1, &PK2, sizeof PK1);
}

static int same_vs(const struct ff_d3d_state *a, const struct ff_d3d_state *b)
{
    keys(a, &VK1, &PK1);
    keys(b, &VK2, &PK2);
    return !memcmp(&VK1, &VK2, sizeof VK1);
}

static void base(struct ff_d3d_state *s)
{
    ff_state_init(s);
    s->decl = FF_DECL_NORMAL | FF_DECL_DIFFUSE;
    s->decl_tc_dims[0] = 2;
    s->decl_tc_dims[1] = 2;
    s->tex_target[0] = IR_TEX_2D;
}

static void test_canonical(void)
{
    struct ff_d3d_state a, b;
    u8 o1[FF_MAX_LIGHTS], o2[FF_MAX_LIGHTS];

    /* deterministic and fully initialised */
    base(&a); b = a;
    CHECK(same(&a, &b), "same state, different keys");

    /* everything after the first disabled stage is ignored (DX6 rule) */
    base(&a); b = a;
    b.tss[2].colorop = FF_D3DTOP_ADD; b.tss[2].colorarg1 = FF_D3DTA_TFACTOR; b.tex_target[2] = IR_TEX_CUBE;
    b.tss[3].alphaop = FF_D3DTOP_MODULATE;
    CHECK(same_ps(&a, &b), "stages after DISABLE change the pixel key");
    b = a; b.tss[1].alphaop = FF_D3DTOP_MODULATE; b.tss[1].colorarg1 = FF_D3DTA_SPECULAR;   /* stage 1 colour disabled */
    CHECK(same_ps(&a, &b), "alpha state of a colour-disabled stage changes the key");

    /* unused arguments */
    base(&a); a.tss[0].colorop = FF_D3DTOP_SELECTARG1; b = a;
    b.tss[0].colorarg2 = FF_D3DTA_TFACTOR | FF_D3DTA_COMPLEMENT; b.tss[0].colorarg0 = FF_D3DTA_SPECULAR;
    CHECK(same_ps(&a, &b), "unused colour args change the key");
    b = a; a.tss[0].alphaop = FF_D3DTOP_SELECTARG2; b.tss[0].alphaop = FF_D3DTOP_SELECTARG2;
    b.tss[0].alphaarg1 = FF_D3DTA_TFACTOR;
    CHECK(same_ps(&a, &b), "unused alpha arg1 changes the key");

    /* DOTPRODUCT3 replaces the alpha op */
    base(&a); a.tss[0].colorop = FF_D3DTOP_DOTPRODUCT3; b = a;
    b.tss[0].alphaop = FF_D3DTOP_ADD; b.tss[0].alphaarg2 = FF_D3DTA_SPECULAR;
    CHECK(same_ps(&a, &b), "alpha op after DOTPRODUCT3 changes the key");
    CHECK(PK1.st[0].aop == FF_D3DTOP_DOTPRODUCT3, "DOTPRODUCT3 not replicated to alpha");

    /* reading TEXTURE without a texture = SELECTARG1(CURRENT) */
    base(&a); a.tex_target[0] = IR_TEX_NONE; b = a;
    b.tss[0].colorop = FF_D3DTOP_SELECTARG1; b.tss[0].colorarg1 = FF_D3DTA_CURRENT;
    b.tss[0].alphaop = FF_D3DTOP_SELECTARG1; b.tss[0].alphaarg1 = FF_D3DTA_CURRENT;
    CHECK(same_ps(&a, &b), "untextured texture op not canonicalised");
    /* but a stage that does not sample does not depend on the texture type */
    base(&a); a.tss[0].colorop = FF_D3DTOP_SELECTARG1; a.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;
    a.tss[0].alphaarg1 = FF_D3DTA_DIFFUSE; b = a; b.tex_target[0] = IR_TEX_3D;
    CHECK(same(&a, &b), "unsampled texture type changes a key");
    /* no texture coordinates are written for a stage that does not sample */
    CHECK(VK1.tc_out_mask == 0, "tc_out_mask %#x for an unsampled stage", VK1.tc_out_mask);

    /* texture type does matter when sampled, and projection only for 2D/3D */
    base(&a); b = a; b.tex_target[0] = IR_TEX_CUBE;
    CHECK(!same_ps(&a, &b), "texture type ignored");
    base(&a); a.tex_target[0] = IR_TEX_CUBE; b = a; b.tss[0].ttff = FF_D3DTTFF_PROJECTED;
    CHECK(same_ps(&a, &b), "PROJECTED on a cube stage changes the pixel key");

    /* lighting off: material sources, light types, specular, local viewer do not matter */
    base(&a); a.lighting = 0; b = a;
    b.diffuse_src = FF_D3DMCS_MATERIAL; b.ambient_src = FF_D3DMCS_COLOR2; b.nlights = 3;
    b.light_type[0] = FF_D3DLIGHT_SPOT; b.local_viewer = 0; b.normalize_normals = 1;
    CHECK(same_vs(&a, &b), "lighting-off state changes the vertex key");
    CHECK(VK1.normal == 0, "normal kept although nothing reads it");

    /* light order does not matter, the order table follows the sort */
    base(&a); a.nlights = 3;
    a.light_type[0] = FF_D3DLIGHT_SPOT; a.light_type[1] = FF_D3DLIGHT_DIRECTIONAL; a.light_type[2] = FF_D3DLIGHT_POINT;
    b = a;
    b.light_type[0] = FF_D3DLIGHT_POINT; b.light_type[1] = FF_D3DLIGHT_SPOT; b.light_type[2] = FF_D3DLIGHT_DIRECTIONAL;
    CHECK(same_vs(&a, &b), "light order changes the vertex key");
    ff_build_keys(&a, &VK1, NULL, o1);
    ff_build_keys(&b, &VK2, NULL, o2);
    CHECK(o1[0] == 1 && o1[1] == 2 && o1[2] == 0, "light order a: %u %u %u", o1[0], o1[1], o1[2]);
    CHECK(o2[0] == 2 && o2[1] == 0 && o2[2] == 1, "light order b: %u %u %u", o2[0], o2[1], o2[2]);
    CHECK(VK1.nlights_dir == 1 && VK1.nlights_point == 1 && VK1.nlights_spot == 1, "light counts");

    /* material source validation: COLOR1 without diffuse = MATERIAL */
    base(&a); a.decl &= ~FF_DECL_DIFFUSE; b = a; b.diffuse_src = FF_D3DMCS_MATERIAL;
    CHECK(same_vs(&a, &b), "COLOR1 source without COLOR0 not canonicalised");
    base(&a); a.color_vertex = 0; b = a; b.ambient_src = FF_D3DMCS_COLOR1; b.emissive_src = FF_D3DMCS_COLOR2;
    CHECK(same_vs(&a, &b), "COLORVERTEX off: sources still matter");
    base(&a); b = a; b.specular_src = FF_D3DMCS_MATERIAL;      /* specular off */
    CHECK(same_vs(&a, &b), "specular source matters with SPECULARENABLE off");

    /* fog: table mode wins over vertex mode and range fog */
    base(&a); a.fog_enable = 1; a.fog_table_mode = FF_D3DFOG_EXP; b = a;
    b.fog_vertex_mode = FF_D3DFOG_LINEAR; b.range_fog = 1;
    CHECK(same(&a, &b), "vertex fog state matters under table fog");
    base(&a); b = a; b.fog_table_mode = FF_D3DFOG_EXP2; b.fog_vertex_mode = FF_D3DFOG_LINEAR;
    CHECK(same(&a, &b), "fog modes matter with FOGENABLE off");
    base(&a); a.fog_enable = 1; a.fog_vertex_mode = FF_D3DFOG_LINEAR; a.decl |= FF_DECL_XYZRHW; b = a;
    b.fog_vertex_mode = FF_D3DFOG_NONE;
    CHECK(same(&a, &b), "XYZRHW: vertex fog mode matters (always specular alpha)");

    /* texture transform: COUNT1 is no transform; RHW ignores the transform
     * (PROJECTED still divides there: not part of this check) */
    base(&a); b = a; b.tss[0].ttff = FF_D3DTTFF_COUNT1;
    CHECK(same_vs(&a, &b), "COUNT1 differs from DISABLE");
    b.tss[0].ttff = 0xfffffe03u;
    CHECK(same_vs(&a, &b), "invalid count differs from DISABLE");
    base(&a); a.decl |= FF_DECL_XYZRHW; b = a; b.tss[0].ttff = FF_D3DTTFF_COUNT3;
    b.tss[0].texcoordindex = FF_D3DTSS_TCI_CAMERASPACENORMAL;
    CHECK(same_vs(&a, &b), "XYZRHW: transform or texgen changes the vertex key");

    /* XYZRHW ignores lighting and blending */
    base(&a); a.decl |= FF_DECL_XYZRHW; b = a; b.lighting = 0; b.vertex_blend = 2; b.nlights = 1;
    CHECK(same_vs(&a, &b), "XYZRHW: lighting state changes the vertex key");

    /* points */
    base(&a); b = a; b.point_scale_enable = 1; b.decl |= FF_DECL_PSIZE;
    CHECK(same_vs(&a, &b), "point state matters for non-point draws");

    /* the alpha state of a bump stage does not exist (the stage only perturbs) */
    base(&a); a.tex_target[1] = IR_TEX_2D;
    a.tss[0].colorop = FF_D3DTOP_BUMPENVMAP; a.tss[1].colorop = FF_D3DTOP_SELECTARG1; b = a;
    b.tss[0].alphaop = FF_D3DTOP_MODULATE; b.tss[0].alphaarg1 = FF_D3DTA_TFACTOR; b.tss[0].alphaarg2 = FF_D3DTA_SPECULAR;
    b.tss[0].colorarg0 = FF_D3DTA_TEMP;
    CHECK(same_ps(&a, &b), "bump-stage alpha op / args change the pixel key");
    CHECK(PK1.st[0].aop == 0 && PK1.st[0].aarg1 == 0 && PK1.st[1].bump == FFPS_BUMP_ENV, "bump stage not canonical");

    /* PROJECTED with COUNT4 is COUNT4 (w is already the 4th component) */
    base(&a); a.tss[0].ttff = FF_D3DTTFF_COUNT4; b = a; b.tss[0].ttff = FF_D3DTTFF_COUNT4 | FF_D3DTTFF_PROJECTED;
    CHECK(same_vs(&a, &b), "PROJECTED changes the vertex key with COUNT4");

    /* tweening needs POSITION1 in the declaration */
    base(&a); b = a; b.vertex_blend = FF_D3DVBF_TWEENING;
    CHECK(same_vs(&a, &b), "tweening without POSITION1 differs from no blending");
    b.decl |= FF_DECL_POSITION1;
    CHECK(!same_vs(&a, &b), "tweening with POSITION1 ignored");

    /* DX6 parallel point lights are directional lights */
    base(&a); a.nlights = 3;
    a.light_type[0] = FF_D3DLIGHT_POINT; a.light_type[1] = FF_D3DLIGHT_PARALLELPOINT; a.light_type[2] = FF_D3DLIGHT_DIRECTIONAL;
    b = a; b.light_type[1] = FF_D3DLIGHT_DIRECTIONAL;
    CHECK(same_vs(&a, &b), "parallel point differs from directional in the key");
    ff_build_keys(&a, &VK1, NULL, o1);
    CHECK(VK1.nlights_dir == 2 && VK1.nlights_point == 1 && o1[0] == 1 && o1[1] == 2 && o1[2] == 0,
          "parallel point slots: dir %u point %u order %u %u %u", VK1.nlights_dir, VK1.nlights_point, o1[0], o1[1], o1[2]);

    /* table fog behind a programmable VS: the depth comes from the
     * fragment position (fog_pos), not from oFog */
    base(&a); a.fog_enable = 1; a.fog_table_mode = FF_D3DFOG_EXP; a.vs_is_ff = 0; a.vs_writes_fog = 1;
    keys(&a, &VK1, &PK1);
    CHECK(PK1.fog == FFPS_FOG_EXP && PK1.fog_pos == 1, "table fog with an app VS: fog %u pos %u", PK1.fog, PK1.fog_pos);
    CHECK(ff_state_unsupported(&a) == 0, "table fog with an app VS reported unsupported (fog_pos generates it)");
    CHECK(ff_fog_mode(&a) == FFPS_FOG_EXP, "ff_fog_mode table");
    a.vs_is_ff = 1;
    keys(&a, &VK1, &PK1);
    CHECK(PK1.fog == FFPS_FOG_EXP && PK1.fog_pos == 0, "FF VS table fog: fog %u pos %u", PK1.fog, PK1.fog_pos);
    CHECK(ff_state_unsupported(&a) == 0, "FF VS table fog reported unsupported");
    /* vertex fog behind a programmable VS: oFog, else oD1.w, else FOG0 (0: fully fogged) */
    a.fog_table_mode = FF_D3DFOG_NONE; a.fog_vertex_mode = FF_D3DFOG_LINEAR; a.vs_is_ff = 0;
    a.vs_writes_fog = 1; a.vs_writes_specular = 1;
    keys(&a, &VK1, &PK1);
    CHECK(PK1.fog == FFPS_FOG_FACTOR && !PK1.fog_pos, "app VS with oFog: fog %u", PK1.fog);
    a.vs_writes_fog = 0;
    keys(&a, &VK1, &PK1);
    CHECK(PK1.fog == FFPS_FOG_SPECALPHA, "app VS with oD1 only: fog %u", PK1.fog);
    a.vs_writes_specular = 0;
    keys(&a, &VK1, &PK1);
    CHECK(PK1.fog == FFPS_FOG_FACTOR, "app VS without oFog and oD1: fog %u (FOG0 reads 0)", PK1.fog);
    CHECK(ff_fog_mode(&a) == FFPS_FOG_FACTOR, "ff_fog_mode vertex");
    a.vs_is_ff = 1;
    a.clip_plane_enable = 5;
    CHECK(ff_state_unsupported(&a) == 0, "clip planes reported unsupported (they are generated)");
    keys(&a, &VK1, &PK1);
    CHECK(VK1.clip_planes == 5, "clip planes not in the vertex key (%u)", VK1.clip_planes);
    a.decl |= FF_DECL_XYZRHW;
    keys(&a, &VK1, &PK1);
    CHECK(VK1.clip_planes == 0, "clip planes in an XYZRHW key (%u)", VK1.clip_planes);
    a.decl &= ~FF_DECL_XYZRHW;
    a.vs_is_ff = 0; a.fog_enable = 0;
    CHECK(ff_state_unsupported(&a) == 0, "clip planes with an app VS reported (the shader clips)");

    /* real differences must show */
    base(&a); b = a; b.tss[0].colorop = FF_D3DTOP_ADD;
    CHECK(!same_ps(&a, &b), "different colour op, same key");
    base(&a); b = a; b.tss[0].resultarg = FF_D3DTA_TEMP;
    CHECK(!same_ps(&a, &b), "RESULTARG ignored");
    base(&a); b = a; b.specular_enable = 1;
    CHECK(!same(&a, &b), "SPECULARENABLE ignored");
    base(&a); b = a; b.tss[0].texcoordindex = 1;
    CHECK(!same_vs(&a, &b), "TEXCOORDINDEX ignored");
}

/* --------------------------------------------------- setters and hash */

static void test_setters(void)
{
    struct ff_d3d_state a, b;
    ff_state_init(&a);
    b = a;
    ff_state_set_rs(&a, FF_D3DRS_LIGHTING, 0);            b.lighting = 0;
    ff_state_set_rs(&a, FF_D3DRS_FOGTABLEMODE, 3);        b.fog_table_mode = 3;
    ff_state_set_rs(&a, FF_D3DRS_VERTEXBLEND, 255);       b.vertex_blend = 255;
    ff_state_set_rs(&a, FF_D3DRS_EMISSIVEMATERIALSOURCE, 2); b.emissive_src = 2;
    ff_state_set_rs(&a, FF_D3DRS_DITHERENABLE, 1);        b.dither_enable = 1;
    ff_state_set_rs(&a, FF_D3DRS_COLORKEYENABLE, 1);      b.colorkey_enable = 1;
    ff_state_set_rs(&a, FF_D3DRS_FOGSTART, 0x3f800000u);  /* constant-only: ignored */
    ff_state_set_tss(&a, 3, FF_D3DTSS_COLOROP, FF_D3DTOP_LERP); b.tss[3].colorop = FF_D3DTOP_LERP;
    ff_state_set_tss(&a, 3, FF_D3DTSS_ALPHAARG0, 5);      b.tss[3].alphaarg0 = 5;
    ff_state_set_tss(&a, 7, FF_D3DTSS_TEXTURETRANSFORMFLAGS, 0x102); b.tss[7].ttff = 0x102;
    ff_state_set_tss(&a, 8, FF_D3DTSS_COLOROP, 2);        /* out of range stage: ignored */
    ff_state_set_tss(&a, 0, FF_D3DTSS_BUMPENVMAT00, 7);   /* constant-only: ignored */
    CHECK(!memcmp(&a, &b, sizeof a), "DP2 setters disagree with the fields");

    CHECK(ff_key_hash("", 0) == 2166136261u, "FNV-1a offset basis");
    CHECK(ff_key_hash("a", 1) == 0xe40c292cu, "FNV-1a of 'a' = %#x", ff_key_hash("a", 1));
}

/* Many random states: keys build, every generated program validates, and
 * different keys of the sample hash apart (a sanity check of the hash). */
static u32 rng = 12345;
static u32 rnd(u32 n) { rng = rng * 1103515245u + 12345u; return (rng >> 8) % n; }

static void test_many(void)
{
    u32 it, i, nvs = 0, nps = 0, coll = 0, distinct = 0;
    static u32 hashes[2000];
    static struct ffps_key seen[2000];
    for (it = 0; it < 2000; it++) {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        struct sh_ir_module m;
        struct sh_diag d;
        u32 h, j;
        int r;
        ff_state_init(&s);
        s.decl = rnd(512);
        for (i = 0; i < FF_MAX_STAGES; i++) {
            s.decl_tc_dims[i] = (u8)rnd(5);
            s.tex_target[i] = (u8)(rnd(4) == 0 ? 0 : 2 + rnd(3));
            s.tss[i].colorop = 1 + rnd(26);
            s.tss[i].alphaop = 1 + rnd(26);
            s.tss[i].colorarg0 = rnd(64); s.tss[i].colorarg1 = rnd(64); s.tss[i].colorarg2 = rnd(64);
            s.tss[i].alphaarg0 = rnd(64); s.tss[i].alphaarg1 = rnd(64); s.tss[i].alphaarg2 = rnd(64);
            s.tss[i].resultarg = rnd(8);
            s.tss[i].texcoordindex = (rnd(6) << 16) | rnd(9);
            s.tss[i].ttff = rnd(6) | (rnd(2) << 8);
        }
        s.lighting = rnd(2); s.specular_enable = rnd(2); s.local_viewer = rnd(2); s.color_vertex = rnd(2);
        s.diffuse_src = rnd(4); s.ambient_src = rnd(4); s.specular_src = rnd(4); s.emissive_src = rnd(4);
        s.vertex_blend = rnd(5) == 4 ? (rnd(2) ? 255 : 256) : rnd(4);
        s.indexed_blend = rnd(2); s.normalize_normals = rnd(2);
        s.fog_enable = rnd(2); s.fog_table_mode = rnd(5); s.fog_vertex_mode = rnd(5); s.range_fog = rnd(2);
        s.draw_points = rnd(4) == 0; s.point_scale_enable = rnd(2);
        s.nlights = rnd(10);
        for (i = 0; i < FF_MAX_LIGHTS; i++) s.light_type[i] = rnd(5);
        s.ps_is_ff = rnd(5) != 0;
        s.vs_is_ff = 1;
        ff_build_keys(&s, &vk, &pk, NULL);
        r = sh_build_ffvs(&vk, &m, &d);
        CHECK(r == SH_OK, "random state %u: ffvs: %s", it, d.msg);
        if (!r) { nvs++; ir_module_fini(&m); }
        r = sh_build_ffps(&pk, &m, &d);
        CHECK(r == SH_OK, "random state %u: ffps: %s", it, d.msg);
        if (!r) { nps++; ir_module_fini(&m); }
        h = ff_key_hash(&pk, sizeof pk);
        for (j = 0; j < distinct; j++) {
            if (hashes[j] != h) continue;
            if (memcmp(&seen[j], &pk, sizeof pk)) coll++;
            break;
        }
        if (j == distinct) { hashes[distinct] = h; seen[distinct] = pk; distinct++; }
    }
    CHECK(coll == 0, "%u hash collisions between different pixel keys", coll);
    printf("  %u vertex and %u pixel programs validated, %u distinct pixel keys\n", nvs, nps, distinct);
}

/* What Direct3D's states compile to, as one digest: the NV50 code and the
 * metadata of the vertex and the pixel program of every state of a fixed
 * sample (random states as test_many's, every fog combination the HAL can
 * set, behind and without an application vertex shader), through
 * ff_build_keys and sh_compile_ffvs/ffps. A change of the shared
 * generators that is not meant to change Direct3D's programs (one for
 * OpenGL's state only, ff_d3d_state fields the HAL leaves 0) must keep it;
 * one that is meant to records the new digest here, with the reason.
 * Recorded 2026-11-16 from the generators before phase 8 G10. */
#define D3D_DIGEST 0x1db68e48u
static u32 dg_rng = 777;
static u32 dg_rnd(u32 n) { dg_rng = dg_rng * 1103515245u + 12345u; return (dg_rng >> 8) % n; }

static u32 fnv(u32 h, const void *p, u32 n)
{
    const u8 *b = (const u8 *)p;
    u32 i;
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static u32 digest_prog(u32 h, int r, const struct sh_program *p)
{
    h = fnv(h, &r, sizeof r);
    if (r) return h;
    h = fnv(h, &p->code_words, sizeof p->code_words);
    h = fnv(h, p->code, p->code_words * 4);
    h = fnv(h, &p->gpr_count, sizeof p->gpr_count);
    h = fnv(h, &p->sampler_mask, sizeof p->sampler_mask);
    h = fnv(h, &p->flags, sizeof p->flags);
    h = fnv(h, &p->nv50.ninput, sizeof p->nv50.ninput);
    h = fnv(h, &p->nv50.user_cb_vec4, sizeof p->nv50.user_cb_vec4);
    return h;
}

static void test_d3d_digest(void)
{
    u32 it, i, h = 2166136261u, nvs = 0, nps = 0, n = 0, bad_gl = 0;
    for (it = 0; it < 4000 + 2 * 5 * 5 * 2 * 2; it++) {
        struct ff_d3d_state s;
        struct ffvs_key vk;
        struct ffps_key pk;
        struct sh_program vp, fp;
        struct sh_diag d;
        int r;
        ff_state_init(&s);
        if (it < 4000) {
            s.decl = dg_rnd(512);
            for (i = 0; i < FF_MAX_STAGES; i++) {
                s.decl_tc_dims[i] = (u8)dg_rnd(5);
                s.tex_target[i] = (u8)(dg_rnd(4) == 0 ? 0 : 2 + dg_rnd(3));
                s.tss[i].colorop = 1 + dg_rnd(26);
                s.tss[i].alphaop = 1 + dg_rnd(26);
                s.tss[i].colorarg0 = dg_rnd(64); s.tss[i].colorarg1 = dg_rnd(64); s.tss[i].colorarg2 = dg_rnd(64);
                s.tss[i].alphaarg0 = dg_rnd(64); s.tss[i].alphaarg1 = dg_rnd(64); s.tss[i].alphaarg2 = dg_rnd(64);
                s.tss[i].resultarg = dg_rnd(8);
                s.tss[i].texcoordindex = (dg_rnd(6) << 16) | dg_rnd(9);
                s.tss[i].ttff = dg_rnd(6) | (dg_rnd(2) << 8);
            }
            s.lighting = dg_rnd(2); s.specular_enable = dg_rnd(2); s.local_viewer = dg_rnd(2); s.color_vertex = dg_rnd(2);
            s.diffuse_src = dg_rnd(4); s.ambient_src = dg_rnd(4); s.specular_src = dg_rnd(4); s.emissive_src = dg_rnd(4);
            s.vertex_blend = dg_rnd(5) == 4 ? (dg_rnd(2) ? 255 : 256) : dg_rnd(4);
            s.indexed_blend = dg_rnd(2); s.normalize_normals = dg_rnd(2);
            s.fog_enable = dg_rnd(2); s.fog_table_mode = dg_rnd(5); s.fog_vertex_mode = dg_rnd(5); s.range_fog = dg_rnd(2);
            s.draw_points = dg_rnd(4) == 0; s.point_scale_enable = dg_rnd(2);
            s.nlights = dg_rnd(10);
            for (i = 0; i < FF_MAX_LIGHTS; i++) s.light_type[i] = dg_rnd(5);
            s.clip_plane_enable = dg_rnd(4) ? 0 : dg_rnd(256);
            s.dither_enable = dg_rnd(2); s.rt_dither = dg_rnd(4);
            s.colorkey_enable = dg_rnd(2); s.tex_ckey = dg_rnd(2);
            s.ps_is_ff = dg_rnd(5) != 0;
        } else {
            /* every fog combination: table and vertex mode, range, XYZRHW,
             * behind an application vertex shader (with oFog / oD1) */
            u32 k = it - 4000;
            s.decl = FF_DECL_DIFFUSE | FF_DECL_SPECULAR | ((k & 1) ? FF_DECL_XYZRHW : 0);
            s.decl_tc_dims[0] = 2;
            s.tex_target[0] = IR_TEX_2D;
            s.lighting = 0;
            s.fog_enable = 1;
            s.fog_table_mode = (k >> 1) % 5;
            s.fog_vertex_mode = (k / 10) % 5;
            s.range_fog = (k / 50) & 1;
            s.vs_is_ff = !((k / 100) & 1);
            s.vs_writes_fog = (k / 50) & 1;
            s.vs_writes_specular = (k >> 1) & 1;
        }
        /* ff_tss.shadow is OpenGL's: on a Direct3D stage (gl 0) it changes
         * nothing, the key's shadow and pad stay 0 and the digest holds */
        for (i = 0; i < FF_MAX_STAGES; i++) s.tss[i].shadow = 1;
        ff_build_keys(&s, &vk, &pk, NULL);
        for (i = 0; i < FF_MAX_STAGES; i++)
            if (pk.st[i].shadow || pk.st[i].spad[0] || pk.st[i].spad[1] || pk.st[i].spad[2]) bad_gl++;
        if (s.vs_is_ff) {
            r = sh_compile_ffvs(&vk, &vp, &d);
            h = digest_prog(h, r, &vp);
            if (!r) { nvs++; sh_program_free(&vp); }
        }
        if (s.ps_is_ff) {
            r = sh_compile_ffps(&pk, &fp, &d);
            h = digest_prog(h, r, &fp);
            if (!r) { nps++; sh_program_free(&fp); }
        }
        n++;
    }
    printf("  Direct3D's programs: %u states, %u vertex and %u pixel programs compiled, digest %08x (recorded %08x)\n", n,
           nvs, nps, h, D3D_DIGEST);
    CHECK(h == D3D_DIGEST, "the generators changed what Direct3D's states compile to: digest %08x, recorded %08x", h,
          D3D_DIGEST);
    CHECK(bad_gl == 0, "%u Direct3D pixel keys with ffps_stage.shadow or spad set", bad_gl);
}

/* malformed keys are rejected, not crashed on */
static void test_bad_keys(void)
{
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_ir_module m;
    struct sh_diag d;
    memset(&vk, 0, sizeof vk);
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "version 0 vertex key accepted");
    vk.version = FF_KEY_VERSION; vk.fog = 99;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad fog accepted");
    vk.fog = 0; vk.tc_xform[3] = 1;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "xform 1 accepted");
    memset(&pk, 0, sizeof pk);
    pk.version = FF_KEY_VERSION; pk.nstages = 1; pk.st[0].cop = FF_D3DTOP_DISABLE;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "DISABLE inside nstages accepted");
    pk.st[0].cop = FF_D3DTOP_ADD; pk.st[0].tex = 9;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad texture target accepted");
    CHECK(sh_build_ffps(NULL, &m, &d) == SH_ERR_ARG, "NULL key accepted");
    pk.st[0].tex = 0; pk.dither = FFPS_DITHER_444 + 1;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad dither accepted");
    pk.dither = FFPS_DITHER_565; pk.dblend = FFPS_DBLEND_SRCALPHA + 1;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad dblend accepted");
    pk.dither = 0; pk.dblend = FFPS_DBLEND_SRCALPHA;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "dblend without dither accepted");
    pk.dblend = 0; pk.ckey = 1;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "colour key without a stage-0 texture accepted");
    pk.st[0].tex = IR_TEX_2D; pk.ckey = 2;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad ckey accepted");
    /* OpenGL's fog distance: only with table fog from FOG0 */
    pk.ckey = 0; pk.fog = FFPS_FOG_FACTOR; pk.fog_abs = 1;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "fog_abs with vertex fog accepted");
    pk.fog = FFPS_FOG_LINEAR; pk.fog_pos = 1;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "fog_abs behind an application vertex shader accepted");
    pk.fog_pos = 0; pk.fog_abs = 2;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad fog_abs accepted");
    /* the depth compare: a 2D lookup that is not bumped only */
    pk.fog_abs = 0; pk.fog = 0; pk.st[0].tex = IR_TEX_2D; pk.st[0].shadow = 2;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "bad shadow accepted");
    pk.st[0].shadow = 1; pk.st[0].tex = IR_TEX_CUBE;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "shadow on a cube map accepted");
    pk.st[0].tex = 0;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "shadow on a stage that does not sample accepted");
    pk.st[0].tex = IR_TEX_2D;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_OK, "shadow on a 2D lookup refused");
    ir_module_fini(&m);
    pk.nstages = 2; pk.st[1] = pk.st[0]; pk.st[1].bump = FFPS_BUMP_ENV; pk.st[0].shadow = 0;
    CHECK(sh_build_ffps(&pk, &m, &d) == SH_ERR_ARG, "shadow on a bumped stage accepted");
    memset(&vk, 0, sizeof vk);
    vk.version = FF_KEY_VERSION; vk.fog = FFVS_FOG_LINEAR; vk.fog_eye = FFVS_FOGEYE_Z;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "fog_eye with vertex fog accepted");
    vk.fog = FFVS_FOG_DEPTH; vk.xyzrhw = 1;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "fog_eye for pre-transformed vertices accepted");
    vk.xyzrhw = 0; vk.fog_eye = FFVS_FOGEYE_COORD + 1;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad fog_eye accepted");
    vk.fog = FFVS_FOG_LINEAR; vk.fog_eye = FFVS_FOGEYE_COORD;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "the fog coordinate with vertex fog accepted");
}

/* ff_fog_distance (OpenGL's eye-space fog distance and GL 1.4's fog
 * coordinate): only table fog with the fixed-function vertex program
 * changes; Direct3D's mode changes nothing; the keys compile; the fog
 * coordinate's program reads the FOG0 input and passes its x to FOG0 */
static void test_fog_distance(void)
{
    static const u32 tm[3] = { FF_D3DFOG_LINEAR, FF_D3DFOG_EXP, FF_D3DFOG_EXP2 };
    struct ff_d3d_state s;
    struct ffvs_key vk, vk0;
    struct ffps_key pk, pk0;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 i, mode;
    for (i = 0; i < 3; i++)
        for (mode = FF_FOGDIST_D3D; mode <= FF_FOGDIST_COORD + 1; mode++) {
            base(&s);
            s.lighting = 0;
            s.fog_enable = 1;
            s.fog_table_mode = tm[i];
            keys(&s, &vk0, &pk0);
            keys(&s, &vk, &pk);
            ff_fog_distance(&vk, &pk, mode);
            if (mode == FF_FOGDIST_D3D || mode > FF_FOGDIST_COORD) {
                CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "fog distance %u changed the keys", mode);
                continue;
            }
            CHECK(vk.fog == FFVS_FOG_DEPTH &&
                  vk.fog_eye == (mode == FF_FOGDIST_EYE_RADIAL ? FFVS_FOGEYE_RADIAL
                                 : mode == FF_FOGDIST_COORD ? FFVS_FOGEYE_COORD : FFVS_FOGEYE_Z),
                  "table fog %u, distance %u: vertex key fog %u eye %u", tm[i], mode, vk.fog, vk.fog_eye);
            CHECK(pk.fog == pk0.fog && pk.fog_abs == (mode == FF_FOGDIST_EYE_PLANE_ABS),
                  "table fog %u, distance %u: pixel key fog %u abs %u", tm[i], mode, pk.fog, pk.fog_abs);
            vk0.fog_eye = vk.fog_eye;
            pk0.fog_abs = pk.fog_abs;
            CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "distance %u: other fields changed", mode);
            CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "distance %u: ffvs: %s", mode, d.msg);
            /* the fog coordinate: an input FOG0 read for its x alone, which
             * FOG0 is (the interpreter, both signs); the other distances
             * read no FOG0 input */
            {
                s32 fi = ir_find_input(&m, IR_SEM_FOG, 0), fo = ir_find_output(&m, IR_SEM_FOG, 0);
                CHECK((fi >= 0) == (mode == FF_FOGDIST_COORD) && fo >= 0, "distance %u: FOG0 input %d output %d", mode,
                      fi, fo);
                if (fi >= 0 && fo >= 0) {
                    static const float cv[3] = { 0.375f, -2.5f, 1e6f };
                    u32 j, q;
                    CHECK(m.inputs[fi].mask == 1, "the fog coordinate input's mask %x", m.inputs[fi].mask);
                    for (j = 0; j < 3; j++) {
                        struct sh_interp_io io;
                        static float cb[256][4];
                        sh_interp_io_init(&io);
                        io.fconst = (const float (*)[4])cb;
                        io.nfconst = 256;
                        for (q = 0; q < m.ninput; q++) {
                            io.inputs[q][0] = io.inputs[q][1] = io.inputs[q][2] = 0.5f;
                            io.inputs[q][3] = 1.0f;
                        }
                        io.inputs[fi][0] = cv[j];
                        io.inputs[fi][1] = 7.0f;    /* not read */
                        CHECK(sh_interp_run(&m, &io, &d) == SH_OK && io.outputs[fo][0] == cv[j],
                              "the fog coordinate %g: FOG0 %g", (double)cv[j], (double)io.outputs[fo][0]);
                    }
                }
            }
            ir_module_fini(&m);
            CHECK(sh_build_ffps(&pk, &m, &d) == SH_OK, "distance %u: ffps: %s", mode, d.msg);
            ir_module_fini(&m);
        }
    /* vertex fog, pre-transformed vertices, an application vertex shader: unchanged */
    base(&s);
    s.fog_enable = 1;
    s.fog_vertex_mode = FF_D3DFOG_EXP;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_fog_distance(&vk, &pk, FF_FOGDIST_EYE_PLANE_ABS);
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "vertex fog changed by a fog distance");
    s.fog_table_mode = FF_D3DFOG_LINEAR;
    s.decl |= FF_DECL_XYZRHW;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_fog_distance(&vk, &pk, FF_FOGDIST_EYE_RADIAL);
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "XYZRHW table fog changed by a fog distance");
    s.decl &= ~FF_DECL_XYZRHW;
    s.vs_is_ff = 0;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_fog_distance(NULL, &pk, FF_FOGDIST_EYE_PLANE_ABS);
    CHECK(pk.fog_pos == 1 && !memcmp(&pk, &pk0, sizeof pk), "table fog behind a vertex shader changed by a fog distance");
}

/* ff_gl_vertex's lighting rules (OpenGL): gl_light only where the vertex
 * program lights, the pixel key's specular add gone with the single
 * colour, nothing else changed; the keys compile, and differently from
 * Direct3D's where the rules differ */
static void test_gl_vertex_light(void)
{
    struct ff_d3d_state s;
    struct ffvs_key vk, vk0;
    struct ffps_key pk, pk0;
    struct ff_gl_vertex g;
    struct sh_program a, b;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 f, spec;
    memset(&g, 0, sizeof g);
    for (spec = 0; spec < 2; spec++)
        for (f = 0; f <= FFVS_GLL_ALL; f++) {
            u32 ef = (f & FFVS_GLL_MODEL) ? f : f & ~FFVS_GLL_TWOSIDE;     /* two sides: GL's model only */
            base(&s);
            s.lighting = 1;
            s.specular_enable = spec;
            s.decl |= FF_DECL_NORMAL;
            s.nlights = 3;
            s.light_type[0] = FF_D3DLIGHT_DIRECTIONAL;
            s.light_type[1] = FF_D3DLIGHT_POINT;
            s.light_type[2] = FF_D3DLIGHT_SPOT;
            keys(&s, &vk0, &pk0);
            keys(&s, &vk, &pk);
            g.light = (u8)f;
            ff_gl_vertex(&s, &g, &vk, &pk);
            CHECK(vk.gl_light == ef && pk.specular_add == ((f & FFVS_GLL_SUMSPEC) ? 0 : spec),
                  "flags %u, specular %u: gl_light %u specular_add %u", f, spec, vk.gl_light, pk.specular_add);
            vk0.gl_light = vk.gl_light;
            pk0.specular_add = pk.specular_add;
            CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "flags %u: other fields changed", f);
            CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "flags %u: ffvs: %s", f, d.msg);
            ir_module_fini(&m);
            if (ef == 0 || (ef == FFVS_GLL_SUMSPEC && !spec)) continue;   /* no specular term to sum */
            /* the GL model's program is not Direct3D's */
            CHECK(sh_compile_ffvs(&vk, &a, &d) == SH_OK, "flags %u: compile: %s", f, d.msg);
            vk.gl_light = 0;
            CHECK(sh_compile_ffvs(&vk, &b, &d) == SH_OK, "flags %u: compile D3D: %s", f, d.msg);
            CHECK(a.code_words != b.code_words || memcmp(a.code, b.code, a.code_words * 4),
                  "flags %u, specular %u: the same program as Direct3D's", f, spec);
            sh_program_free(&a);
            sh_program_free(&b);
        }
    /* unlit, pre-transformed, behind an application vertex shader: nothing */
    g.light = FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC;
    base(&s);
    s.lighting = 0;
    s.specular_enable = 1;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "unlit keys changed by the GL lighting rules");
    s.lighting = 1;
    s.decl |= FF_DECL_XYZRHW;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "XYZRHW keys changed by the GL lighting rules");
    s.decl &= ~FF_DECL_XYZRHW;
    s.vs_is_ff = 0;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, NULL, &pk);
    CHECK(!memcmp(&pk, &pk0, sizeof pk), "a pixel key behind a vertex shader changed by the GL lighting rules");
    /* bad keys */
    base(&s);
    keys(&s, &vk, &pk);
    vk.lighting = 0;
    vk.gl_light = FFVS_GLL_MODEL;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "gl_light without lighting accepted");
    vk.lighting = 1;
    vk.gl_light = FFVS_GLL_TWOSIDE;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "two sides without GL's model accepted");
    vk.gl_light = 8;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad gl_light accepted");
    vk.gl_light = 0;
    vk.gl_pad = 1;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "gl_pad not 0 accepted");
}

static u32 map_entry(const struct sh_nv50_linkage *lk, u32 i)
{
    return (lk->result_map[i / 4] >> (8 * (i % 4))) & 0xffu;
}

/* ff_gl_vertex's two-sided lighting and position w (OpenGL): the back
 * face's key bits canonical, the back colours as outputs of their own,
 * the backend's linkage of them (Mesa nv50_fp_linkage_validate with
 * light_twoside): after the clip distances, named by BFC0_ID, the front
 * colours by FFC0_ID where the pixel program has them, flat ones too */
static void test_gl_vertex_twoside(void)
{
    struct ff_d3d_state s;
    struct ffvs_key vk, vk0;
    struct ffps_key pk, pk0;
    struct ff_gl_vertex g;
    struct sh_program vp, vp1, fp;
    struct sh_nv50_linkage lk, lk1;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 flat, i, c;
    memset(&g, 0, sizeof g);
    g.light = FFVS_GLL_ALL;
    g.back = FFVS_GLB_ALL;
    base(&s);
    s.lighting = 1;
    s.nlights = 1;
    s.light_type[0] = FF_D3DLIGHT_POINT;
    s.local_viewer = 1;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.gl_light == FFVS_GLL_ALL && vk.gl_back == FFVS_GLB_ALL && vk.has_diffuse == 1 && vk.gl_pos_w == 0,
          "two sides: gl_light %u gl_back 0x%x has_diffuse %u", vk.gl_light, vk.gl_back, vk.has_diffuse);
    CHECK(vk.local_viewer == 1 && vk0.local_viewer == 0, "the back face's specular term without the local viewer");
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "two sides: %s", d.msg);
    CHECK(ir_find_output(&m, IR_SEM_BCOLOR, 0) >= 0 && ir_find_output(&m, IR_SEM_BCOLOR, 1) >= 0, "no back colour outputs");
    ir_module_fini(&m);
    /* a tracked specular colour only with the term; no colour in the declaration: nothing tracked */
    g.back = FFVS_GLB_SPECULAR | FFVS_GLB_AMBIENT;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.gl_back == FFVS_GLB_AMBIENT, "gl_back 0x%x", vk.gl_back);
    g.back = FFVS_GLB_ALL;
    s.decl &= ~FF_DECL_DIFFUSE;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.gl_back == FFVS_GLB_SPEC && vk.has_diffuse == 0, "no colour declared: gl_back 0x%x", vk.gl_back);
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "two sides without a colour: %s", d.msg);
    ir_module_fini(&m);
    s.decl |= FF_DECL_DIFFUSE;
    /* one side: no back colours, no back bits */
    g.light = FFVS_GLL_MODEL | FFVS_GLL_SUMSPEC;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.gl_back == 0, "one side: gl_back 0x%x", vk.gl_back);
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "one side: %s", d.msg);
    CHECK(ir_find_output(&m, IR_SEM_BCOLOR, 0) < 0 && ir_find_output(&m, IR_SEM_BCOLOR, 1) < 0, "one side: back colour outputs");
    ir_module_fini(&m);
    /* unlit: nothing of it; the position's w is its own */
    g.light = FFVS_GLL_ALL;
    g.pos_w = 1;
    s.lighting = 0;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.gl_pos_w == 1 && vk.gl_light == 0 && vk.gl_back == 0, "unlit: gl_light %u gl_back %u pos_w %u", vk.gl_light,
          vk.gl_back, vk.gl_pos_w);
    vk0.gl_pos_w = 1;
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "unlit: other fields changed");
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "position w: %s", d.msg);
    i = (u32)ir_find_input(&m, IR_SEM_POSITION, 0);
    CHECK((m.inputs[i].mask & 15u) == 15u, "position w: the input's mask is 0x%x", m.inputs[i].mask);
    ir_module_fini(&m);
    s.decl |= FF_DECL_XYZRHW;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!memcmp(&vk, &vk0, sizeof vk), "XYZRHW key changed by the position w");
    /* bad keys */
    base(&s);
    s.lighting = 1;
    keys(&s, &vk, &pk);
    vk.gl_light = FFVS_GLL_MODEL;
    vk.gl_back = FFVS_GLB_SPEC;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "gl_back without two sides accepted");
    vk.gl_light = FFVS_GLL_MODEL | FFVS_GLL_TWOSIDE;
    vk.gl_back = FFVS_GLB_SPECULAR;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "a tracked back specular colour without the term accepted");
    vk.gl_back = FFVS_GLB_DIFFUSE;
    vk.has_diffuse = 0;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "a tracked back colour without the colour accepted");
    vk.gl_back = 0x20;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad gl_back accepted");
    vk.gl_back = 0;
    vk.gl_pos_w = 2;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad gl_pos_w accepted");
    vk.gl_pos_w = 1;
    vk.xyzrhw = 1;
    vk.gl_light = 0;
    vk.lighting = 0;
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "gl_pos_w with XYZRHW accepted");

    /* the linkage, smooth and flat, with two clip planes before the colours */
    for (flat = 0; flat < 2; flat++) {
        u32 bfc, ffc, nr, fin = ~0u, bout = ~0u, fout = ~0u;
        base(&s);
        s.lighting = 1;
        s.nlights = 1;
        s.light_type[0] = FF_D3DLIGHT_DIRECTIONAL;
        s.clip_plane_enable = 5;
        s.shade_mode = flat ? FF_D3DSHADE_FLAT : FF_D3DSHADE_GOURAUD;
        g.light = FFVS_GLL_ALL;
        g.back = 0;
        g.pos_w = 1;
        keys(&s, &vk, &pk);
        ff_gl_vertex(&s, &g, &vk, &pk);
        if (sh_compile_ffvs(&vk, &vp, &d) != SH_OK) { CHECK(0, "two-sided vertex program: %s", d.msg); return; }
        vk.gl_light &= (u8)~FFVS_GLL_TWOSIDE;
        if (sh_compile_ffvs(&vk, &vp1, &d) != SH_OK) { CHECK(0, "one-sided vertex program: %s", d.msg); return; }
        if (sh_compile_ffps(&pk, &fp, &d) != SH_OK) { CHECK(0, "pixel program: %s", d.msg); return; }
        CHECK(sh_nv50_link(&vp, &fp, &lk, &d) == SH_OK, "link: %s", d.msg);
        CHECK(sh_nv50_link(&vp1, &fp, &lk1, &d) == SH_OK, "link: %s", d.msg);
        for (i = 0; i < fp.nv50.ninput; i++)
            if (fp.nv50.in[i].sem == IR_SEM_COLOR && fp.nv50.in[i].sem_index == 0) fin = i;
        for (i = 0; i < vp.nv50.noutput; i++) {
            if (vp.nv50.out[i].sem == IR_SEM_BCOLOR && vp.nv50.out[i].sem_index == 0) bout = i;
            if (vp.nv50.out[i].sem == IR_SEM_COLOR && vp.nv50.out[i].sem_index == 0) fout = i;
        }
        if (fin == ~0u || bout == ~0u || fout == ~0u) { CHECK(0, "flat %u: no colour input or output", flat); return; }
        CHECK(fp.nv50.in[fin].flat == flat, "flat %u: the colour input's flat is %u", flat, fp.nv50.in[fin].flat);
        bfc = lk.semantic_color >> 8 & 0xff;
        ffc = lk.semantic_color & 0xff;
        nr = lk.semantic_color >> 16 & 0xff;
        CHECK(lk.two_side == 1 && lk1.two_side == 0, "flat %u: two_side %u, one-sided %u", flat, lk.two_side, lk1.two_side);
        /* HPOS, the planes 0..2 (plane 1 not written), the back colour, the inputs */
        CHECK(bfc == 7 && nr == 4 && ffc >= 11 && lk.result_map_size == lk1.result_map_size + 4,
              "flat %u: BFC0_ID %u FFC0_ID %u COLR_NR %u, map %u (one-sided %u)", flat, bfc, ffc, nr, lk.result_map_size,
              lk1.result_map_size);
        CHECK((lk.fp_interp >> 8 & 0xff) == 11 && (lk1.fp_interp >> 8 & 0xff) == 7, "flat %u: the inputs' offsets %u, %u", flat,
              lk.fp_interp >> 8 & 0xff, lk1.fp_interp >> 8 & 0xff);
        CHECK(flat ? ffc + 4 == lk.result_map_size : ffc == 11, "flat %u: FFC0_ID %u of %u", flat, ffc, lk.result_map_size);
        for (c = 0; c < 4; c++) {
            CHECK(map_entry(&lk, bfc + c) == vp.nv50.out[bout].slot[c], "flat %u: back colour entry %u is %u", flat, c,
                  map_entry(&lk, bfc + c));
            CHECK(map_entry(&lk, ffc + c) == vp.nv50.out[fout].slot[c], "flat %u: front colour entry %u is %u", flat, c,
                  map_entry(&lk, ffc + c));
        }
        /* one-sided: as it was, BFC0_ID = FFC0_ID where the inputs begin */
        CHECK((lk1.semantic_color & 0xff) == 7 && (lk1.semantic_color >> 8 & 0xff) == 7 &&
              (lk1.semantic_color >> 16 & 0xff) == (flat ? 0u : 4u), "flat %u: one-sided SEMANTIC_COLOR 0x%x", flat,
              lk1.semantic_color);
        sh_program_free(&vp);
        sh_program_free(&vp1);
        sh_program_free(&fp);
    }
}

/* ff_gl_vertex's coordinate generation (OpenGL): only on the stages the
 * program writes, only the modes a component may have, the normal read
 * where a mode needs it; every mode compiles; bad keys refused */
static void test_gl_vertex_texgen(void)
{
    struct ff_d3d_state s;
    struct ffvs_key vk, vk0;
    struct ffps_key pk, pk0;
    struct ff_gl_vertex g;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 mode, c, i;
    for (mode = FFVS_GLGEN_NONE; mode <= FFVS_GLGEN_NORMAL; mode++)
        for (c = 0; c < 4; c++) {
            int ok = mode == FFVS_GLGEN_NONE || mode <= FFVS_GLGEN_EYE || (mode == FFVS_GLGEN_SPHERE && c < 2) ||
                     (mode > FFVS_GLGEN_SPHERE && c < 3);
            base(&s);
            s.lighting = 0;
            s.normalize_normals = 1;
            s.decl_tc_dims[0] = 4;
            memset(&g, 0, sizeof g);
            g.texgen[0][c] = (u8)mode;
            g.texgen[1][c] = (u8)mode;     /* stage 1 samples nothing: no coordinates written */
            keys(&s, &vk0, &pk0);
            keys(&s, &vk, &pk);
            ff_gl_vertex(&s, &g, &vk, &pk);
            CHECK(vk.tc_glgen[0][c] == (ok ? mode : 0) && !vk.tc_glgen[1][c], "mode %u of component %u: %u", mode, c,
                  vk.tc_glgen[0][c]);
            CHECK(vk.normal == (ok && mode >= FFVS_GLGEN_SPHERE) && vk.normalize == vk.normal,
                  "mode %u of component %u: normal %u normalize %u", mode, c, vk.normal, vk.normalize);
            vk0.tc_glgen[0][c] = vk.tc_glgen[0][c];
            vk0.normal = vk.normal;
            vk0.normalize = vk.normalize;
            CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "mode %u: other fields changed", mode);
            CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "mode %u of component %u: ffvs: %s", mode, c, d.msg);
            ir_module_fini(&m);
        }
    /* every mode at once, with a texture matrix, on two stages; without a source set */
    base(&s);
    s.lighting = 0;
    s.decl_tc_dims[0] = 0;
    s.tex_target[1] = IR_TEX_CUBE;
    s.tss[1].colorop = FF_D3DTOP_MODULATE;
    s.tss[1].ttff = FF_D3DTTFF_COUNT4;
    memset(&g, 0, sizeof g);
    g.texgen[0][0] = FFVS_GLGEN_SPHERE; g.texgen[0][1] = FFVS_GLGEN_OBJECT; g.texgen[0][3] = FFVS_GLGEN_EYE;
    g.texgen[1][0] = FFVS_GLGEN_REFLECTION; g.texgen[1][1] = FFVS_GLGEN_NORMAL; g.texgen[1][2] = FFVS_GLGEN_EYE;
    g.texgen[1][3] = FFVS_GLGEN_OBJECT;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.tc_out_mask == 3 && vk.tc_glgen[0][0] == FFVS_GLGEN_SPHERE && vk.tc_glgen[1][3] == FFVS_GLGEN_OBJECT &&
          vk.tc_xform[1] == 4 && vk.normal, "two stages: mask %u", vk.tc_out_mask);
    CHECK(sh_build_ffvs(&vk, &m, &d) == SH_OK, "every mode: ffvs: %s", d.msg);
    ir_module_fini(&m);
    /* without a normal in the declaration: none read (the modes read 0) */
    s.decl &= ~FF_DECL_NORMAL;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!vk.normal, "a normal read that the declaration lacks");
    /* pre-transformed vertices, an application vertex shader, a Direct3D texgen: nothing */
    s.decl |= FF_DECL_NORMAL | FF_DECL_XYZRHW;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!memcmp(&vk, &vk0, sizeof vk), "XYZRHW keys changed by GL texgen");
    s.decl &= ~FF_DECL_XYZRHW;
    s.tss[0].texcoordindex = FF_D3DTSS_TCI_CAMERASPACEPOSITION;
    keys(&s, &vk0, &pk0);
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    for (c = 0; c < 4; c++) CHECK(!vk.tc_glgen[0][c], "GL texgen on a Direct3D texgen stage");
    /* bad keys */
    base(&s);
    s.lighting = 0;
    keys(&s, &vk0, &pk0);
    for (i = 0; i < 5; i++) {
        vk = vk0;
        switch (i) {
        case 0: vk.tc_glgen[0][2] = FFVS_GLGEN_SPHERE; break;
        case 1: vk.tc_glgen[0][3] = FFVS_GLGEN_REFLECTION; break;
        case 2: vk.tc_glgen[0][0] = FFVS_GLGEN_NORMAL + 1; break;
        case 3: vk.tc_glgen[0][0] = FFVS_GLGEN_EYE; vk.tc_gen[0] = FFVS_TCG_POSITION; break;
        default: vk.tc_glgen[0][0] = FFVS_GLGEN_EYE; vk.xyzrhw = 1; break;
        }
        CHECK(sh_build_ffvs(&vk, &m, &d) == SH_ERR_ARG, "bad GL texgen key %u accepted", i);
    }
}

/* D3DRS_COLORKEYENABLE: in the key only with a keyed stage-0 texture; a
 * key without it compiles to exactly the program of before, with it a
 * few instructions more and the texture sampled even when no argument
 * reads it */
static void test_colorkey(void)
{
    struct ff_d3d_state s;
    struct ffps_key pk, p0;
    struct sh_program a, b;
    struct sh_diag d;
    base(&s);
    ff_build_keys(&s, NULL, &p0, NULL);
    CHECK(!p0.ckey, "colour key without COLORKEYENABLE");
    s.tex_ckey = 1;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!memcmp(&pk, &p0, sizeof pk), "keyed texture without COLORKEYENABLE: key changed");
    s.tex_ckey = 0;
    ff_state_set_rs(&s, FF_D3DRS_COLORKEYENABLE, 1);
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!memcmp(&pk, &p0, sizeof pk), "COLORKEYENABLE with an unkeyed texture: key changed");
    s.tex_ckey = 1;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(pk.ckey == 1, "COLORKEYENABLE with a keyed texture: ckey %u", pk.ckey);
    CHECK(sh_compile_ffps(&p0, &a, &d) == SH_OK, "unkeyed program: %s", d.msg);
    if (sh_compile_ffps(&pk, &b, &d) == SH_OK) {
        if (a.code)
            printf("  colour key: %u -> %u instructions (%u -> %u gprs) for the default stage 0 program\n",
                   (unsigned)a.nv50.instructions, (unsigned)b.nv50.instructions, (unsigned)a.gpr_count, (unsigned)b.gpr_count);
        CHECK(b.nv50.instructions > a.nv50.instructions && b.nv50.user_cb_vec4 >= FFPS_C_CKEY_HI + 1,
              "colour key added nothing (c-space %u)", (unsigned)b.nv50.user_cb_vec4);
        sh_program_free(&b);
    } else {
        CHECK(0, "keyed program: %s", d.msg);
    }
    /* unkeyed: identical code to the key with ckey 0 built by hand */
    pk.ckey = 0;
    if (a.code && sh_compile_ffps(&pk, &b, &d) == SH_OK) {
        CHECK(a.code_words == b.code_words && !memcmp(a.code, b.code, a.code_words * 4), "ckey 0 changed the code");
        sh_program_free(&b);
    }
    if (a.code) sh_program_free(&a);
    /* stage 0 SELECTARG1 DIFFUSE: the key alone makes it sample */
    s.tss[0].colorop = FF_D3DTOP_SELECTARG1; s.tss[0].colorarg1 = FF_D3DTA_DIFFUSE;
    s.tss[0].alphaop = FF_D3DTOP_SELECTARG1; s.tss[0].alphaarg1 = FF_D3DTA_DIFFUSE;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(pk.ckey && pk.st[0].tex == IR_TEX_2D, "keyed texture no argument reads: ckey %u, tex %u", pk.ckey, pk.st[0].tex);
    s.colorkey_enable = 0;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!pk.ckey && !pk.st[0].tex, "unkeyed: texture not read (tex %u)", pk.st[0].tex);
    /* no texture on stage 0, or stage 0 disabled: no key */
    s.colorkey_enable = 1;
    s.tex_target[0] = 0;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!pk.ckey, "keyed but no texture on stage 0");
    /* the state number against DX7's d3dtypes.h (D3D8/9 dropped the state) */
    {
        FILE *f = fopen("/usr/share/mingw-w64/include/d3dtypes.h", "rb");
        if (!f) f = fopen("/usr/i686-w64-mingw32/include/d3dtypes.h", "rb");
        if (f) {
            static char t[256 * 1024];
            size_t n = fread(t, 1, sizeof t - 1, f);
            const char *p;
            t[n] = 0;
            fclose(f);
            p = strstr(t, "D3DRENDERSTATE_COLORKEYENABLE");
            while (p && *p && *p != '=') p++;
            CHECK(p && *p == '=' && strtol(p + 1, NULL, 0) == FF_D3DRS_COLORKEYENABLE,
                  "FF_D3DRS_COLORKEYENABLE %d against d3dtypes.h", FF_D3DRS_COLORKEYENABLE);
        }
    }
}

/* D3DRS_DITHERENABLE: in the key only with a 16-bpp target; a key
 * without it compiles to exactly the program of before (the same code
 * words as a key that never knew the field), with it a few instructions
 * more and the fragment position read */
static void test_dither(void)
{
    struct ff_d3d_state s;
    struct ffps_key pk, p0;
    struct sh_program a, b;
    struct sh_diag d;
    u32 mode, i, pos;
    base(&s);
    ff_build_keys(&s, NULL, &p0, NULL);
    CHECK(p0.dither == FFPS_DITHER_NONE, "dither without DITHERENABLE");
    s.rt_dither = FFPS_DITHER_565;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(pk.dither == FFPS_DITHER_NONE && !memcmp(&pk, &p0, sizeof pk), "16-bpp target without DITHERENABLE: key changed");
    s.rt_dither = FFPS_DITHER_NONE;
    ff_state_set_rs(&s, FF_D3DRS_DITHERENABLE, 1);
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!memcmp(&pk, &p0, sizeof pk), "DITHERENABLE on a 32-bpp target: key changed");
    CHECK(sh_compile_ffps(&p0, &a, &d) == SH_OK, "undithered program: %s", d.msg);
    for (mode = FFPS_DITHER_565; mode <= FFPS_DITHER_444; mode++) {
        s.rt_dither = mode;
        ff_build_keys(&s, NULL, &pk, NULL);
        CHECK(pk.dither == mode, "dither %u: key has %u", (unsigned)mode, (unsigned)pk.dither);
        if (sh_compile_ffps(&pk, &b, &d) != SH_OK) { CHECK(0, "dithered program %u: %s", (unsigned)mode, d.msg); continue; }
        for (pos = 0, i = 0; i < b.nv50.ninput; i++) if (b.nv50.in[i].sem == IR_SEM_POSITION) pos = b.nv50.in[i].mask;
        CHECK((pos & 3u) == 3u, "dithered program %u reads position x y (mask %x)", (unsigned)mode, (unsigned)pos);
        if (mode == FFPS_DITHER_565 && a.code)
            printf("  dither: %u -> %u instructions (%u -> %u gprs) for the default stage 0 program\n",
                   (unsigned)a.nv50.instructions, (unsigned)b.nv50.instructions, (unsigned)a.gpr_count, (unsigned)b.gpr_count);
        CHECK(b.nv50.instructions > a.nv50.instructions, "dither added nothing");
        sh_program_free(&b);
    }
    /* undithered: identical code to the key with dither 0 built by hand */
    p0.dither = 0;
    if (a.code && sh_compile_ffps(&p0, &b, &d) == SH_OK) {
        CHECK(a.code_words == b.code_words && !memcmp(a.code, b.code, a.code_words * 4), "dither 0 changed the code");
        sh_program_free(&b);
    }
    if (a.code) sh_program_free(&a);
}

/* the dither of a blended draw (ffps_key.dblend): in the key only beside a
 * dither, and its programs are others than the plain dither's, which stay
 * what they were (test_d3d_digest) */
static void test_dblend(void)
{
    struct ff_d3d_state s;
    struct ffps_key pk, p0;
    struct sh_program a, b;
    struct sh_diag d;
    u32 mode;
    base(&s);
    ff_build_keys(&s, NULL, &p0, NULL);
    s.rt_dblend = FFPS_DBLEND_SRCALPHA;
    s.rt_dither = FFPS_DITHER_565;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!memcmp(&pk, &p0, sizeof pk), "a blend form without DITHERENABLE: key changed");
    s.rt_dither = FFPS_DITHER_NONE;
    ff_state_set_rs(&s, FF_D3DRS_DITHERENABLE, 1);
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!memcmp(&pk, &p0, sizeof pk), "a blend form on a 32-bpp target: key changed");
    for (mode = FFPS_DITHER_565; mode <= FFPS_DITHER_444; mode++) {
        s.rt_dither = mode;
        s.rt_dblend = FFPS_DBLEND_NONE;
        ff_build_keys(&s, NULL, &p0, NULL);
        s.rt_dblend = FFPS_DBLEND_SRCALPHA;
        ff_build_keys(&s, NULL, &pk, NULL);
        CHECK(pk.dither == mode && pk.dblend == FFPS_DBLEND_SRCALPHA && !p0.dblend, "dither %u: key has dither %u, form %u",
              (unsigned)mode, (unsigned)pk.dither, (unsigned)pk.dblend);
        if (sh_compile_ffps(&p0, &a, &d) != SH_OK) { CHECK(0, "dithered program %u: %s", (unsigned)mode, d.msg); continue; }
        if (sh_compile_ffps(&pk, &b, &d) != SH_OK) { CHECK(0, "blend form %u: %s", (unsigned)mode, d.msg); continue; }
        if (mode == FFPS_DITHER_565)
            printf("  dither of a blended draw: %u instructions (%u gprs), the plain one %u (%u)\n", (unsigned)b.nv50.instructions,
                   (unsigned)b.gpr_count, (unsigned)a.nv50.instructions, (unsigned)a.gpr_count);
        CHECK(a.code_words != b.code_words || memcmp(a.code, b.code, a.code_words * 4), "the blend form changed nothing");
        sh_program_free(&a);
        sh_program_free(&b);
    }
    s.rt_dblend = FFPS_DBLEND_SRCALPHA + 1;
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(!pk.dblend, "an unknown blend form reached the key");
}

/* D3DRS_SHADEMODE FLAT: the pixel key's `flat`; the program's colour
 * inputs are then flat inputs, which the backend places after the others
 * and counts out of FP_INTERPOLANT_CTRL's non-flat count and out of
 * SEMANTIC_COLOR's COLR_NR (SHADE_MODEL FLAT has nothing to hold); the
 * code differs only in how the colour is read */
static void test_flat(void)
{
    struct ff_d3d_state s;
    struct ffps_key pk, p0;
    struct sh_program a, b;
    struct sh_diag d;
    u32 i, ncol = 0, last = 0;
    base(&s);
    ff_build_keys(&s, NULL, &p0, NULL);
    CHECK(p0.flat == 0, "flat without SHADEMODE FLAT");
    ff_state_set_rs(&s, FF_D3DRS_SHADEMODE, FF_D3DSHADE_FLAT);
    CHECK(ff_flat_mode(&s) == 1, "ff_flat_mode");
    ff_build_keys(&s, NULL, &pk, NULL);
    CHECK(pk.flat == 1, "SHADEMODE FLAT: key has %u", (unsigned)pk.flat);
    pk.flat = 0;
    CHECK(!memcmp(&pk, &p0, sizeof pk), "SHADEMODE FLAT changed more than `flat`");
    pk.flat = 1;
    ff_state_set_rs(&s, FF_D3DRS_SHADEMODE, 3);            /* D3DSHADE_PHONG: Gouraud */
    CHECK(ff_flat_mode(&s) == 0, "D3DSHADE_PHONG is not flat");
    /* stage 0 MODULATE(texture, diffuse) on a 2D texture: reads COLOR0 and TEXCOORD0 */
    p0.st[0].tex = pk.st[0].tex = IR_TEX_2D;
    if (sh_compile_ffps(&p0, &a, &d) != SH_OK) { CHECK(0, "smooth program: %s", d.msg); return; }
    if (sh_compile_ffps(&pk, &b, &d) != SH_OK) { CHECK(0, "flat program: %s", d.msg); sh_program_free(&a); return; }
    for (i = 0; i < a.nv50.ninput; i++)
        if (a.nv50.in[i].sem == IR_SEM_COLOR) CHECK(!a.nv50.in[i].flat && a.nv50.in[i].hw == 1, "smooth: COLOR0 not first after w");
    CHECK((a.nv50.fp_semantic_color >> 16 & 0xff) == 4, "smooth: COLR_NR %u", (unsigned)(a.nv50.fp_semantic_color >> 16 & 0xff));
    CHECK((a.nv50.fp_interp >> 16 & 0xff) == (a.nv50.fp_interp & 0xff), "smooth: flat interpolants counted");
    for (i = 0; i < b.nv50.ninput; i++)
        if (b.nv50.in[i].sem == IR_SEM_COLOR) {
            ncol++;
            last = i == b.nv50.ninput - 1;
            CHECK(b.nv50.in[i].flat, "flat: COLOR%u is not a flat input", (unsigned)b.nv50.in[i].sem_index);
        }
    CHECK(ncol == 1 && last, "flat: the colour input is not the last input");
    CHECK((b.nv50.fp_semantic_color >> 16 & 0xff) == 0, "flat: COLR_NR %u", (unsigned)(b.nv50.fp_semantic_color >> 16 & 0xff));
    CHECK((b.nv50.fp_interp & 0xff) - (b.nv50.fp_interp >> 16 & 0xff) == 4, "flat: %u flat interpolants, not 4",
          (unsigned)((b.nv50.fp_interp & 0xff) - (b.nv50.fp_interp >> 16 & 0xff)));
    CHECK((b.nv50.fp_interp & 0xff) == (a.nv50.fp_interp & 0xff), "flat: another interpolant count");
    sh_program_free(&a);
    sh_program_free(&b);
}

/* -------------------------------------------- D3D numbers vs MinGW headers */

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

/* value of "NAME = v" (enum) or "#define NAME v" in the header text; -1 if absent */
static long header_value(const char *text, const char *name)
{
    const char *p = text;
    size_t n = strlen(name);
    while ((p = strstr(p, name)) != NULL) {
        const char *q = p + n;
        char c = p > text ? p[-1] : ' ';
        if ((c == '_' || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ||
            (*q == '_' || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9'))) { p = q; continue; }
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '=') q++;
        while (*q == ' ' || *q == '\t') q++;
        if ((*q >= '0' && *q <= '9')) return strtol(q, NULL, 0);
        p = q;
    }
    return -1;
}

static void test_header_values(void)
{
    static const char *const paths[] = {
        "/usr/i686-w64-mingw32/include/d3d9types.h", "/usr/share/mingw-w64/include/d3d9types.h"
    };
    static const struct { const char *name; long v; } vals[] = {
        { "D3DRS_FOGENABLE", FF_D3DRS_FOGENABLE }, { "D3DRS_SPECULARENABLE", FF_D3DRS_SPECULARENABLE },
        { "D3DRS_FOGCOLOR", FF_D3DRS_FOGCOLOR }, { "D3DRS_FOGTABLEMODE", FF_D3DRS_FOGTABLEMODE },
        { "D3DRS_FOGSTART", FF_D3DRS_FOGSTART }, { "D3DRS_FOGEND", FF_D3DRS_FOGEND },
        { "D3DRS_FOGDENSITY", FF_D3DRS_FOGDENSITY }, { "D3DRS_RANGEFOGENABLE", FF_D3DRS_RANGEFOGENABLE },
        { "D3DRS_TEXTUREFACTOR", FF_D3DRS_TEXTUREFACTOR }, { "D3DRS_LIGHTING", FF_D3DRS_LIGHTING },
        { "D3DRS_AMBIENT", FF_D3DRS_AMBIENT }, { "D3DRS_FOGVERTEXMODE", FF_D3DRS_FOGVERTEXMODE },
        { "D3DRS_COLORVERTEX", FF_D3DRS_COLORVERTEX }, { "D3DRS_LOCALVIEWER", FF_D3DRS_LOCALVIEWER },
        { "D3DRS_NORMALIZENORMALS", FF_D3DRS_NORMALIZENORMALS },
        { "D3DRS_DIFFUSEMATERIALSOURCE", FF_D3DRS_DIFFUSEMATERIALSOURCE },
        { "D3DRS_SPECULARMATERIALSOURCE", FF_D3DRS_SPECULARMATERIALSOURCE },
        { "D3DRS_AMBIENTMATERIALSOURCE", FF_D3DRS_AMBIENTMATERIALSOURCE },
        { "D3DRS_EMISSIVEMATERIALSOURCE", FF_D3DRS_EMISSIVEMATERIALSOURCE },
        { "D3DRS_VERTEXBLEND", FF_D3DRS_VERTEXBLEND }, { "D3DRS_CLIPPLANEENABLE", FF_D3DRS_CLIPPLANEENABLE },
        { "D3DRS_POINTSIZE", FF_D3DRS_POINTSIZE }, { "D3DRS_POINTSIZE_MIN", FF_D3DRS_POINTSIZE_MIN },
        { "D3DRS_POINTSPRITEENABLE", FF_D3DRS_POINTSPRITEENABLE }, { "D3DRS_POINTSCALEENABLE", FF_D3DRS_POINTSCALEENABLE },
        { "D3DRS_POINTSCALE_A", FF_D3DRS_POINTSCALE_A }, { "D3DRS_POINTSCALE_B", FF_D3DRS_POINTSCALE_B },
        { "D3DRS_POINTSCALE_C", FF_D3DRS_POINTSCALE_C }, { "D3DRS_POINTSIZE_MAX", FF_D3DRS_POINTSIZE_MAX },
        { "D3DRS_INDEXEDVERTEXBLENDENABLE", FF_D3DRS_INDEXEDVERTEXBLENDENABLE },
        { "D3DRS_TWEENFACTOR", FF_D3DRS_TWEENFACTOR }, { "D3DRS_SHADEMODE", FF_D3DRS_SHADEMODE },
        { "D3DRS_DITHERENABLE", FF_D3DRS_DITHERENABLE },
        { "D3DTSS_COLOROP", FF_D3DTSS_COLOROP }, { "D3DTSS_COLORARG1", FF_D3DTSS_COLORARG1 },
        { "D3DTSS_COLORARG2", FF_D3DTSS_COLORARG2 }, { "D3DTSS_ALPHAOP", FF_D3DTSS_ALPHAOP },
        { "D3DTSS_ALPHAARG1", FF_D3DTSS_ALPHAARG1 }, { "D3DTSS_ALPHAARG2", FF_D3DTSS_ALPHAARG2 },
        { "D3DTSS_BUMPENVMAT00", FF_D3DTSS_BUMPENVMAT00 }, { "D3DTSS_BUMPENVMAT01", FF_D3DTSS_BUMPENVMAT01 },
        { "D3DTSS_BUMPENVMAT10", FF_D3DTSS_BUMPENVMAT10 }, { "D3DTSS_BUMPENVMAT11", FF_D3DTSS_BUMPENVMAT11 },
        { "D3DTSS_TEXCOORDINDEX", FF_D3DTSS_TEXCOORDINDEX }, { "D3DTSS_BUMPENVLSCALE", FF_D3DTSS_BUMPENVLSCALE },
        { "D3DTSS_BUMPENVLOFFSET", FF_D3DTSS_BUMPENVLOFFSET },
        { "D3DTSS_TEXTURETRANSFORMFLAGS", FF_D3DTSS_TEXTURETRANSFORMFLAGS },
        { "D3DTSS_COLORARG0", FF_D3DTSS_COLORARG0 }, { "D3DTSS_ALPHAARG0", FF_D3DTSS_ALPHAARG0 },
        { "D3DTSS_RESULTARG", FF_D3DTSS_RESULTARG }, { "D3DTSS_CONSTANT", FF_D3DTSS_CONSTANT },
        { "D3DTOP_DISABLE", FF_D3DTOP_DISABLE }, { "D3DTOP_SELECTARG1", FF_D3DTOP_SELECTARG1 },
        { "D3DTOP_SELECTARG2", FF_D3DTOP_SELECTARG2 }, { "D3DTOP_MODULATE", FF_D3DTOP_MODULATE },
        { "D3DTOP_MODULATE2X", FF_D3DTOP_MODULATE2X }, { "D3DTOP_MODULATE4X", FF_D3DTOP_MODULATE4X },
        { "D3DTOP_ADD", FF_D3DTOP_ADD }, { "D3DTOP_ADDSIGNED", FF_D3DTOP_ADDSIGNED },
        { "D3DTOP_ADDSIGNED2X", FF_D3DTOP_ADDSIGNED2X }, { "D3DTOP_SUBTRACT", FF_D3DTOP_SUBTRACT },
        { "D3DTOP_ADDSMOOTH", FF_D3DTOP_ADDSMOOTH }, { "D3DTOP_BLENDDIFFUSEALPHA", FF_D3DTOP_BLENDDIFFUSEALPHA },
        { "D3DTOP_BLENDTEXTUREALPHA", FF_D3DTOP_BLENDTEXTUREALPHA }, { "D3DTOP_BLENDFACTORALPHA", FF_D3DTOP_BLENDFACTORALPHA },
        { "D3DTOP_BLENDTEXTUREALPHAPM", FF_D3DTOP_BLENDTEXTUREALPHAPM },
        { "D3DTOP_BLENDCURRENTALPHA", FF_D3DTOP_BLENDCURRENTALPHA }, { "D3DTOP_PREMODULATE", FF_D3DTOP_PREMODULATE },
        { "D3DTOP_MODULATEALPHA_ADDCOLOR", FF_D3DTOP_MODULATEALPHA_ADDCOLOR },
        { "D3DTOP_MODULATECOLOR_ADDALPHA", FF_D3DTOP_MODULATECOLOR_ADDALPHA },
        { "D3DTOP_MODULATEINVALPHA_ADDCOLOR", FF_D3DTOP_MODULATEINVALPHA_ADDCOLOR },
        { "D3DTOP_MODULATEINVCOLOR_ADDALPHA", FF_D3DTOP_MODULATEINVCOLOR_ADDALPHA },
        { "D3DTOP_BUMPENVMAP", FF_D3DTOP_BUMPENVMAP }, { "D3DTOP_BUMPENVMAPLUMINANCE", FF_D3DTOP_BUMPENVMAPLUMINANCE },
        { "D3DTOP_DOTPRODUCT3", FF_D3DTOP_DOTPRODUCT3 }, { "D3DTOP_MULTIPLYADD", FF_D3DTOP_MULTIPLYADD },
        { "D3DTOP_LERP", FF_D3DTOP_LERP },
        { "D3DTA_SELECTMASK", FF_D3DTA_SELECTMASK }, { "D3DTA_DIFFUSE", FF_D3DTA_DIFFUSE },
        { "D3DTA_CURRENT", FF_D3DTA_CURRENT }, { "D3DTA_TEXTURE", FF_D3DTA_TEXTURE },
        { "D3DTA_TFACTOR", FF_D3DTA_TFACTOR }, { "D3DTA_SPECULAR", FF_D3DTA_SPECULAR },
        { "D3DTA_TEMP", FF_D3DTA_TEMP }, { "D3DTA_CONSTANT", FF_D3DTA_CONSTANT },
        { "D3DTA_COMPLEMENT", FF_D3DTA_COMPLEMENT }, { "D3DTA_ALPHAREPLICATE", FF_D3DTA_ALPHAREPLICATE },
        { "D3DMCS_MATERIAL", FF_D3DMCS_MATERIAL }, { "D3DMCS_COLOR1", FF_D3DMCS_COLOR1 }, { "D3DMCS_COLOR2", FF_D3DMCS_COLOR2 },
        { "D3DFOG_NONE", FF_D3DFOG_NONE }, { "D3DFOG_EXP", FF_D3DFOG_EXP }, { "D3DFOG_EXP2", FF_D3DFOG_EXP2 },
        { "D3DFOG_LINEAR", FF_D3DFOG_LINEAR },
        { "D3DVBF_DISABLE", FF_D3DVBF_DISABLE }, { "D3DVBF_1WEIGHTS", FF_D3DVBF_1WEIGHTS },
        { "D3DVBF_2WEIGHTS", FF_D3DVBF_2WEIGHTS }, { "D3DVBF_3WEIGHTS", FF_D3DVBF_3WEIGHTS },
        { "D3DVBF_TWEENING", FF_D3DVBF_TWEENING }, { "D3DVBF_0WEIGHTS", FF_D3DVBF_0WEIGHTS },
        { "D3DTTFF_DISABLE", FF_D3DTTFF_DISABLE }, { "D3DTTFF_COUNT1", FF_D3DTTFF_COUNT1 },
        { "D3DTTFF_COUNT2", FF_D3DTTFF_COUNT2 }, { "D3DTTFF_COUNT3", FF_D3DTTFF_COUNT3 },
        { "D3DTTFF_COUNT4", FF_D3DTTFF_COUNT4 }, { "D3DTTFF_PROJECTED", FF_D3DTTFF_PROJECTED },
        { "D3DTSS_TCI_PASSTHRU", FF_D3DTSS_TCI_PASSTHRU }, { "D3DTSS_TCI_CAMERASPACENORMAL", FF_D3DTSS_TCI_CAMERASPACENORMAL },
        { "D3DTSS_TCI_CAMERASPACEPOSITION", FF_D3DTSS_TCI_CAMERASPACEPOSITION },
        { "D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR", FF_D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR },
        { "D3DTSS_TCI_SPHEREMAP", FF_D3DTSS_TCI_SPHEREMAP },
        { "D3DLIGHT_POINT", FF_D3DLIGHT_POINT }, { "D3DLIGHT_SPOT", FF_D3DLIGHT_SPOT },
        { "D3DLIGHT_DIRECTIONAL", FF_D3DLIGHT_DIRECTIONAL }
    };
    char *t = NULL;
    unsigned i, checked = 0;
    for (i = 0; i < NV_ARRAY_SIZE(paths) && !t; i++) t = slurp(paths[i]);
    if (!t) { printf("  skip: MinGW d3d9types.h not installed\n"); return; }
    for (i = 0; i < NV_ARRAY_SIZE(vals); i++) {
        long v = header_value(t, vals[i].name);
        CHECK(v == vals[i].v, "%s: keys.h %ld, d3d9types.h %ld", vals[i].name, vals[i].v, v);
        checked++;
    }
    free(t);
    printf("  %u D3D constants match MinGW d3d9types.h\n", checked);
}

/* the public entry points: key -> IR -> NV50 program */
static void test_compile_api(void)
{
    struct ff_d3d_state s;
    struct ffvs_key vk;
    struct ffps_key pk;
    struct sh_program vp, fp;
    struct sh_diag d;
    int r;
    base(&s);
    s.nlights = 1; s.light_type[0] = FF_D3DLIGHT_SPOT; s.specular_enable = 1;
    s.fog_enable = 1; s.fog_table_mode = FF_D3DFOG_LINEAR;
    ff_build_keys(&s, &vk, &pk, NULL);
    r = sh_compile_ffvs(&vk, &vp, &d);
    CHECK(r == SH_OK, "sh_compile_ffvs: %s", d.msg);
    if (!r) {
        CHECK(vp.stage == SH_STAGE_VERTEX && vp.code_words >= 2 && (vp.code_words & 1) == 0 && vp.gpr_count >= 4,
              "vertex program shape");
        CHECK(vp.nv50.user_cb_vec4 >= FFVS_C_LIGHT(1) && !vp.nv50.const_rel, "vertex program c-space %u", (unsigned)vp.nv50.user_cb_vec4);
        sh_program_free(&vp);
    }
    r = sh_compile_ffps(&pk, &fp, &d);
    CHECK(r == SH_OK, "sh_compile_ffps: %s", d.msg);
    if (!r) {
        CHECK(fp.stage == SH_STAGE_PIXEL && fp.code_words >= 2 && (fp.sampler_mask & 1u), "pixel program shape");
        CHECK(fp.nv50.user_cb_vec4 == FFPS_C_FOG + 1, "pixel program c-space %u", (unsigned)fp.nv50.user_cb_vec4);
        sh_program_free(&fp);
    }
    /* indexed blending: the palette range is bound */
    s.vertex_blend = FF_D3DVBF_2WEIGHTS; s.indexed_blend = 1; s.decl |= FF_DECL_BLENDIDX_UBYTE4;
    ff_build_keys(&s, &vk, NULL, NULL);
    r = sh_compile_ffvs(&vk, &vp, &d);
    CHECK(r == SH_OK && vp.nv50.const_rel && vp.nv50.user_cb_vec4 == FFVS_CONST_COUNT,
          "indexed blending program binds %u vec4", r ? 0u : (unsigned)vp.nv50.user_cb_vec4);
    if (!r) sh_program_free(&vp);
    /* errors: bad key (NULL diag allowed), NULL output */
    vk.version = 99;
    CHECK(sh_compile_ffvs(&vk, &vp, NULL) == SH_ERR_ARG && vp.code == NULL, "bad vertex key accepted");
    pk.version = 99;
    CHECK(sh_compile_ffps(&pk, &fp, NULL) == SH_ERR_ARG && fp.code == NULL, "bad pixel key accepted");
    CHECK(sh_compile_ffps(&pk, NULL, &d) == SH_ERR_ARG, "NULL output accepted");
}

/* GL 1.4's depth compare (ffps_stage.shadow from ff_tss.shadow): in the
 * key only for an OpenGL stage that samples a 2D texture and is not
 * bumped; the program's lookup carries IR_INSTF_TEX_SHADOW with the
 * reference saturated in .z, divided by q itself where the stage projects
 * (no IR_INSTF_TEX_PROJ) */
static void test_shadow(void)
{
    struct ff_d3d_state s, b;
    struct ffps_key pk, p0;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 pr, i;
    base(&s);
    s.tss[0].colorop = FF_D3DTOP_MODULATE;
    s.tss[0].colorarg1 = FF_D3DTA_TEXTURE;
    s.tss[0].colorarg2 = FF_D3DTA_DIFFUSE;
    s.tss[0].gl = 1;
    ff_build_keys(&s, NULL, &p0, NULL);
    CHECK(p0.st[0].tex == IR_TEX_2D && !p0.st[0].shadow, "no shadow by default");
    b = s; b.tss[0].shadow = 1;
    ff_build_keys(&b, NULL, &pk, NULL);
    CHECK(pk.st[0].shadow == 1, "shadow on an OpenGL stage sampling a 2D texture");
    pk.st[0].shadow = 0;
    CHECK(!memcmp(&pk, &p0, sizeof pk), "the shadow changed more than ffps_stage.shadow");
    b.tss[0].gl = 0;
    ff_build_keys(&b, NULL, &pk, NULL);
    CHECK(!pk.st[0].shadow, "shadow on a Direct3D stage");
    b.tss[0].gl = 1; b.tex_target[0] = IR_TEX_3D;
    ff_build_keys(&b, NULL, &pk, NULL);
    CHECK(pk.st[0].tex == IR_TEX_3D && !pk.st[0].shadow, "shadow on a 3D texture");
    b.tex_target[0] = IR_TEX_2D; b.tss[0].colorarg1 = FF_D3DTA_TFACTOR; b.tss[0].alphaarg1 = FF_D3DTA_DIFFUSE;
    ff_build_keys(&b, NULL, &pk, NULL);
    CHECK(!pk.st[0].tex && !pk.st[0].shadow, "shadow on a stage that does not sample");
    b = s;                              /* stage 0 bumps stage 1 */
    b.tss[0].colorop = FF_D3DTOP_BUMPENVMAP; b.tss[0].gl = 0;
    b.tss[1] = s.tss[0]; b.tss[1].shadow = 1; b.tex_target[1] = IR_TEX_2D;
    ff_build_keys(&b, NULL, &pk, NULL);
    CHECK(pk.st[1].bump == FFPS_BUMP_ENV && !pk.st[1].shadow, "shadow on a bumped stage");
    for (pr = 0; pr < 2; pr++) {
        u32 tex = 0, sat = 0, rcp = 0;
        b = s; b.tss[0].shadow = 1;
        if (pr) b.tss[0].ttff = FF_D3DTTFF_PROJECTED;
        ff_build_keys(&b, NULL, &pk, NULL);
        CHECK(pk.st[0].proj == pr, "proj %u", pr);
        if (sh_build_ffps(&pk, &m, &d) != SH_OK) { CHECK(0, "shadow program: %s", d.msg); continue; }
        for (i = 0; i < m.ninst; i++) {
            const struct ir_inst *in = &m.insts[i];
            if (in->op == IR_OP_TEX) {
                tex++;
                CHECK((in->flags & IR_INSTF_TEX_SHADOW) && !(in->flags & IR_INSTF_TEX_PROJ),
                      "the lookup's flags %#x", (unsigned)in->flags);
            }
            if (in->dst.sat && in->dst.mask == IR_MASK_Z) sat++;
            if (in->op == IR_OP_RCP) rcp++;
        }
        CHECK(tex == 1 && sat == 1 && rcp == pr, "proj %u: %u lookups, %u saturates of .z, %u rcp", pr, tex, sat, rcp);
        ir_module_fini(&m);
    }
}

/* OpenGL's attenuated points (GL 1.4 3.3; gl/ffmap.c, docs/history/plans/gl14-plan.md
 * D3): a point draw with the point scale and gl_pos_w has the size, the
 * scale and the position's w in its key, nothing else changes; the
 * program's PSIZE through the interpreter is clamp(size * sqrt(1 / (a + b
 * d + c d^2))) with d the length of the eye point (eye coordinates / w)
 * and the viewport-height constant 1; a maximum below the minimum wins
 * (the larger of size and min, then the smaller of that and max); no PSIZE
 * for a draw that is not points */
static float gl_point_size(const struct sh_ir_module *m, const float *pos, float size, float lo, float hi,
                           const float *abc)
{
    static float k[FFVS_C_WV0 + 8][4];
    struct sh_interp_io io;
    struct sh_diag d;
    u32 i, j;
    memset(k, 0, sizeof k);
    for (j = 0; j < 4; j++) {           /* identity projection and world-view */
        k[FFVS_C_PROJ + j][j] = 1.0f;
        k[FFVS_C_WV0 + j][j] = 1.0f;
    }
    k[FFVS_C_POINT][0] = size;
    k[FFVS_C_POINT][1] = lo;
    k[FFVS_C_POINT][2] = hi;
    k[FFVS_C_POINTSCALE][0] = abc[0];
    k[FFVS_C_POINTSCALE][1] = abc[1];
    k[FFVS_C_POINTSCALE][2] = abc[2];
    k[FFVS_C_POINTSCALE][3] = 1.0f;
    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])k;
    io.nfconst = FFVS_C_WV0 + 8;
    for (i = 0; i < m->ninput; i++) {
        io.inputs[i][3] = 1.0f;
        if (m->inputs[i].usage == IR_SEM_POSITION) memcpy(io.inputs[i], pos, 16);
    }
    if (sh_interp_run(m, &io, &d) != SH_OK) {
        CHECK(0, "gl point: interp: %s", d.msg);
        return -1.0f;
    }
    for (i = 0; i < m->noutput; i++)
        if (m->outputs[i].usage == IR_SEM_PSIZE) return io.outputs[i][0];
    return -2.0f;
}

static void test_gl_point(void)
{
    static const float abc[3][3] = { { 0.0f, 0.25f, 0.0f }, { 1.0f, 0.0f, 0.01f }, { 0.5f, 0.1f, 0.02f } };
    static const float eye[4][3] = { { 0, 0, -4 }, { 3, -4, -12 }, { 0.5f, 0.25f, -30 }, { -20, 10, -5 } };
    struct ff_d3d_state s;
    struct ffvs_key vk, vk0;
    struct ffps_key pk, pk0;
    struct ff_gl_vertex g;
    struct sh_ir_module m;
    struct sh_diag d;
    u32 a, p, w, i, psize;
    memset(&g, 0, sizeof g);
    g.pos_w = 1;
    base(&s);
    s.lighting = 0;
    keys(&s, &vk0, &pk0);
    ff_gl_vertex(&s, &g, &vk0, &pk0);
    s.draw_points = 1;
    s.point_scale_enable = 1;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(vk.point_size == 1 && vk.point_scale == 1 && !vk.point_per_vertex && vk.gl_pos_w == 1,
          "gl point key: size %u scale %u per-vertex %u pos_w %u", vk.point_size, vk.point_scale, vk.point_per_vertex,
          vk.gl_pos_w);
    vk0.point_size = vk.point_size;
    vk0.point_scale = vk.point_scale;
    CHECK(!memcmp(&vk, &vk0, sizeof vk) && !memcmp(&pk, &pk0, sizeof pk), "gl point: other fields changed");
    if (sh_build_ffvs(&vk, &m, &d) != SH_OK) {
        CHECK(0, "gl point: ffvs: %s", d.msg);
        return;
    }
    for (i = 0, psize = 0; i < m.noutput; i++)
        if (m.outputs[i].usage == IR_SEM_PSIZE) psize++;
    CHECK(psize == 1, "gl point: %u PSIZE outputs", psize);
    for (a = 0; a < 3; a++)
        for (p = 0; p < 4; p++)
            for (w = 1; w <= 2; w++) {
                float pos[4], got, want, dd;
                double q;
                pos[0] = eye[p][0] * (float)w;
                pos[1] = eye[p][1] * (float)w;
                pos[2] = eye[p][2] * (float)w;
                pos[3] = (float)w;
                dd = sqrtf(eye[p][0] * eye[p][0] + eye[p][1] * eye[p][1] + eye[p][2] * eye[p][2]);
                q = abc[a][0] + abc[a][1] * dd + abc[a][2] * dd * dd;
                want = (float)(12.0 * sqrt(1.0 / q));
                if (want < 1.0f) want = 1.0f;
                if (want > 64.0f) want = 64.0f;
                got = gl_point_size(&m, pos, 12.0f, 1.0f, 64.0f, abc[a]);
                CHECK(fabsf(got - want) <= want * 2e-6f + 1e-6f, "gl point: attenuation %u, eye point %u, w %u: %.7g, "
                      "3.3's %.7g", a, p, w, (double)got, (double)want);
            }
    {   /* the bounds: within [5, 9]; a maximum below the minimum wins */
        static const float pos1[4] = { 0, 0, -4, 1 }, pos2[4] = { 0, 0, -400, 1 };
        CHECK(gl_point_size(&m, pos1, 12.0f, 5.0f, 9.0f, abc[0]) == 9.0f, "gl point: max 9");
        CHECK(gl_point_size(&m, pos2, 12.0f, 5.0f, 9.0f, abc[0]) == 5.0f, "gl point: min 5");
        CHECK(gl_point_size(&m, pos1, 12.0f, 9.0f, 5.0f, abc[0]) == 5.0f, "gl point: min 9 above max 5");
    }
    ir_module_fini(&m);
    /* Direct3D's (no gl_pos_w): the view position's length, w 1 (as before) */
    vk.gl_pos_w = 0;
    if (sh_build_ffvs(&vk, &m, &d) == SH_OK) {
        static const float pos[4] = { 3, -4, -12, 1 };
        float got = gl_point_size(&m, pos, 13.0f, 1.0f, 64.0f, abc[1]);
        CHECK(fabsf(got - 13.0f / sqrtf(1.0f + 0.01f * 169.0f)) < 1e-5f, "d3d point scale: %.7g", (double)got);
        ir_module_fini(&m);
    } else {
        CHECK(0, "d3d point: ffvs: %s", d.msg);
    }
    /* not points: no size */
    s.draw_points = 0;
    keys(&s, &vk, &pk);
    ff_gl_vertex(&s, &g, &vk, &pk);
    CHECK(!vk.point_size && !vk.point_scale, "gl point scale without a point draw: size %u scale %u", vk.point_size,
          vk.point_scale);
}

int main(void)
{
    test_layout();
    test_canonical();
    test_setters();
    test_bad_keys();
    test_shadow();
    test_fog_distance();
    test_gl_vertex_light();
    test_gl_vertex_twoside();
    test_gl_vertex_texgen();
    test_gl_point();
    test_dither();
    test_dblend();
    test_flat();
    test_colorkey();
    test_compile_api();
    test_many();
    test_d3d_digest();
    test_header_values();
    if (fails) { printf("test_ffkeys: %d failures\n", fails); return 1; }
    printf("test_ffkeys: ok\n");
    return 0;
}
