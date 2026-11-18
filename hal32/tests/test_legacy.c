/* SPDX-License-Identifier: MIT */
/*
 * test_legacy.c - hal32/d3d/legacy.h: the DX5 TEXTUREMAPBLEND values as
 * stage-0 states, run through the fixed-function key builder, the pixel
 * generator and the interpreter against the DX5 SDK's descriptions of
 * each value (texture with and without alpha, and none bound); the
 * MODULATE rule's predicate; TEXTUREMAG/MIN against Wine's table; the
 * classification of the DX5/DX6 render states; and every number against
 * MinGW's d3dtypes.h where it is installed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "d3d/legacy.h"
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 40) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static float sat(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

/* the DX5 SDK's D3DTEXTUREBLEND text, per value; t: the texel as sampled
 * (alpha 1 without an alpha channel), d: the vertex colour */
static void dx5_blend(u32 blend, int has_tex, int tex_alpha, const float *t, const float *d, float *o)
{
    int k;
    if (!has_tex) { memcpy(o, d, 16); return; }    /* handle 0: flat or Gouraud shading */
    switch (blend) {
    case LG_TBLEND_DECAL: case LG_TBLEND_COPY: case LG_TBLEND_DECALMASK:
        memcpy(o, t, 16);                           /* colour and alpha replaced */
        break;
    case LG_TBLEND_MODULATE: case LG_TBLEND_MODULATEMASK:
        for (k = 0; k < 3; k++) o[k] = t[k] * d[k];
        o[3] = tex_alpha ? t[3] : d[3];             /* the texture's alpha if it has one */
        break;
    case LG_TBLEND_MODULATEALPHA:
        for (k = 0; k < 4; k++) o[k] = t[k] * d[k];
        break;
    case LG_TBLEND_DECALALPHA:
        for (k = 0; k < 3; k++) o[k] = t[k] * t[3] + d[k] * (1.0f - t[3]);
        o[3] = d[3];
        break;
    case LG_TBLEND_ADD:
        for (k = 0; k < 3; k++) o[k] = sat(t[k] + d[k]);
        o[3] = d[3];
        break;
    }
}

static void test_blend(void)
{
    static const float texel[4] = { 0.8f, 0.5f, 0.25f, 0.375f }, diffuse[4] = { 0.5f, 0.75f, 0.9f, 0.625f };
    u32 blend, ta, ht;
    for (blend = LG_TBLEND_DECAL; blend <= LG_TBLEND_ADD; blend++)
        for (ht = 0; ht < 2; ht++)
            for (ta = 0; ta < 2; ta++) {
                struct legacy_tss tss[LG_MAX_TSS];
                struct ff_d3d_state s;
                struct ffps_key pk;
                struct sh_ir_module m;
                struct sh_diag d;
                struct sh_interp_io io;
                struct sh_texture tex;
                float tx[4], want[4];
                u32 n, i;
                int oc, k, ok = 1;
                if (!ht && ta) continue;
                n = legacy_blend_tss(blend, (int)ta, tss);
                CHECK(n > 0 && n <= LG_MAX_TSS, "blend %u: %u states", (unsigned)blend, (unsigned)n);
                ff_state_init(&s);
                s.decl = FF_DECL_DIFFUSE;
                s.decl_tc_dims[0] = 2;
                s.tex_target[0] = ht ? IR_TEX_2D : IR_TEX_NONE;
                for (i = 0; i < n; i++) ff_state_set_tss(&s, 0, tss[i].tss, tss[i].value);
                ff_build_keys(&s, NULL, &pk, NULL);
                if (sh_build_ffps(&pk, &m, &d)) { CHECK(0, "blend %u: %s", (unsigned)blend, d.msg); continue; }
                memcpy(tx, texel, 16);
                if (!ta) tx[3] = 1.0f;                  /* no alpha channel: the sampler gives 1 */
                memset(&tex, 0, sizeof tex);
                tex.target = IR_TEX_2D; tex.width = tex.height = 1; tex.texels = tx;
                sh_interp_io_init(&io);
                io.tex[0] = &tex;
                for (i = 0; i < m.ninput; i++) {
                    if (m.inputs[i].usage == IR_SEM_COLOR && m.inputs[i].usage_index == 0) memcpy(io.inputs[i], diffuse, 16);
                    if (m.inputs[i].usage == IR_SEM_TEXCOORD) { io.inputs[i][0] = io.inputs[i][1] = 0.5f; io.inputs[i][3] = 1; }
                }
                if (sh_interp_run(&m, &io, &d)) { CHECK(0, "blend %u: run: %s", (unsigned)blend, d.msg); ir_module_fini(&m); continue; }
                oc = ir_find_output(&m, IR_SEM_COLOR, 0);
                dx5_blend(blend, (int)ht, (int)ta, tx, diffuse, want);
                for (k = 0; k < 4; k++) if (oc < 0 || fabsf(io.outputs[oc][k] - want[k]) > 1e-5f) ok = 0;
                CHECK(ok, "blend %u, %s: got (%g %g %g %g), DX5 says (%g %g %g %g)", (unsigned)blend,
                      !ht ? "no texture" : ta ? "texture with alpha" : "texture without alpha",
                      oc < 0 ? 0.0 : (double)io.outputs[oc][0], oc < 0 ? 0.0 : (double)io.outputs[oc][1],
                      oc < 0 ? 0.0 : (double)io.outputs[oc][2], oc < 0 ? 0.0 : (double)io.outputs[oc][3],
                      (double)want[0], (double)want[1], (double)want[2], (double)want[3]);
                ir_module_fini(&m);
            }
    {
        struct legacy_tss tss[LG_MAX_TSS];
        CHECK(legacy_blend_tss(0, 1, tss) == 0 && legacy_blend_tss(9, 1, tss) == 0, "values 0 and 9 mapped");
    }
}

/* the MODULATE rule: the runtime's translation fits, an application's
 * other stage-0 setup does not */
static void test_fits(void)
{
    struct legacy_tss tss[LG_MAX_TSS];
    u32 n = legacy_blend_tss(LG_TBLEND_MODULATE, 0, tss), i;
    for (i = 0; i < n; i++) CHECK(legacy_fits_modulate(tss[i].tss, tss[i].value), "MODULATE's own state %u does not fit", (unsigned)tss[i].tss);
    CHECK(legacy_fits_modulate(LG_TSS_COLORARG2, FF_D3DTA_DIFFUSE), "COLORARG2 DIFFUSE (Motorhead's runtime) does not fit");
    CHECK(legacy_fits_modulate(LG_TSS_ALPHAOP, FF_D3DTOP_SELECTARG1) && legacy_fits_modulate(LG_TSS_ALPHAOP, FF_D3DTOP_SELECTARG2),
          "SELECTARG1/2 alpha does not fit");
    CHECK(!legacy_fits_modulate(LG_TSS_ALPHAOP, FF_D3DTOP_MODULATE), "ALPHAOP MODULATE fits");
    CHECK(!legacy_fits_modulate(LG_TSS_COLOROP, FF_D3DTOP_ADD), "COLOROP ADD fits");
    CHECK(!legacy_fits_modulate(LG_TSS_COLORARG1, FF_D3DTA_TFACTOR), "COLORARG1 TFACTOR fits");
    CHECK(legacy_fits_modulate(LG_TSS_MAGFILTER, 2), "a sampler state is not neutral");
}

static void test_filters(void)
{
    static const u32 want[7][3] = {     /* value: mag, min, mip (Wine d3d_device3_SetRenderState) */
        { LG_TFG_POINT, LG_TFN_POINT, LG_TFP_NONE },   /* 0: unknown */
        { LG_TFG_POINT, LG_TFN_POINT, LG_TFP_NONE },   /* NEAREST */
        { LG_TFG_LINEAR, LG_TFN_LINEAR, LG_TFP_NONE }, /* LINEAR */
        { LG_TFG_POINT, LG_TFN_POINT, LG_TFP_POINT },  /* MIPNEAREST */
        { LG_TFG_LINEAR, LG_TFN_LINEAR, LG_TFP_POINT },/* MIPLINEAR */
        { LG_TFG_POINT, LG_TFN_POINT, LG_TFP_LINEAR }, /* LINEARMIPNEAREST */
        { LG_TFG_LINEAR, LG_TFN_LINEAR, LG_TFP_LINEAR } /* LINEARMIPLINEAR */
    };
    u32 v, mn, mp;
    for (v = 0; v < 7; v++) {
        legacy_min(v, &mn, &mp);
        CHECK(legacy_mag(v) == want[v][0] && mn == want[v][1] && mp == want[v][2], "filter %u: mag %u min %u mip %u", (unsigned)v,
              (unsigned)legacy_mag(v), (unsigned)mn, (unsigned)mp);
    }
}

static void test_kinds(void)
{
    u32 rs, def, nmap = 0;
    for (rs = 0; rs < 256; rs++) {
        u32 k = legacy_kind(rs, &def);
        if (k == LG_MAP) nmap++;
        /* the DX7 states the fixed-function keys and emit_rs read are never legacy */
        if (rs == 7 || rs == 9 || rs == 14 || rs == 15 || (rs >= 19 && rs <= 20) || (rs >= 22 && rs <= 29) ||
            (rs >= 34 && rs <= 38) || rs == LG_RS_COLORKEYENABLE || rs == LG_RS_ZBIAS || rs == 48 || (rs >= 52 && rs <= 60) || rs >= 128)
            CHECK(k == LG_NOT_LEGACY, "render state %u classified %u", (unsigned)rs, (unsigned)k);
    }
    CHECK(nmap == 10, "%u mapped states, expected 10", (unsigned)nmap);
    CHECK(legacy_kind(LG_RS_ROP2, &def) == LG_UNSUPPORTED && def == LG_R2_COPYPEN, "ROP2's default");
    CHECK(legacy_kind(LG_RS_PLANEMASK, &def) == LG_UNSUPPORTED && def == 0xFFFFFFFFu, "PLANEMASK's default");
    CHECK(legacy_kind(LG_RS_STIPPLEPATTERN00 + 7, &def) == LG_IGNORE, "a stipple pattern word");
}

/* ------------------------------------------------ numbers vs MinGW */

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

/* "NAME = value" (enum) or "#define NAME value" */
static long header_value(const char *text, const char *name)
{
    const char *p = text;
    size_t len = strlen(name);
    while ((p = strstr(p, name)) != NULL) {
        const char *q = p + len;
        int ok = (p == text || !(p[-1] == '_' || (p[-1] >= 'A' && p[-1] <= 'Z') || (p[-1] >= '0' && p[-1] <= '9'))) &&
                 !(*q == '_' || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9'));
        p = q;
        if (!ok) continue;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '=') q++;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '(') q++;
        if (*q >= '0' && *q <= '9') return strtol(q, NULL, 0);
    }
    return -1;
}

static void test_header(void)
{
    static const char *const paths[] = { "/usr/i686-w64-mingw32/include/d3dtypes.h", "/usr/share/mingw-w64/include/d3dtypes.h" };
    static const struct { const char *name; long v; } vals[] = {
        { "D3DRENDERSTATE_TEXTUREHANDLE", LG_RS_TEXTUREHANDLE }, { "D3DRENDERSTATE_ANTIALIAS", LG_RS_ANTIALIAS },
        { "D3DRENDERSTATE_TEXTUREADDRESS", LG_RS_TEXTUREADDRESS }, { "D3DRENDERSTATE_TEXTUREPERSPECTIVE", LG_RS_TEXTUREPERSPECTIVE },
        { "D3DRENDERSTATE_WRAPU", LG_RS_WRAPU }, { "D3DRENDERSTATE_WRAPV", LG_RS_WRAPV },
        { "D3DRENDERSTATE_LINEPATTERN", LG_RS_LINEPATTERN }, { "D3DRENDERSTATE_MONOENABLE", LG_RS_MONOENABLE },
        { "D3DRENDERSTATE_ROP2", LG_RS_ROP2 }, { "D3DRENDERSTATE_PLANEMASK", LG_RS_PLANEMASK },
        { "D3DRENDERSTATE_TEXTUREMAG", LG_RS_TEXTUREMAG }, { "D3DRENDERSTATE_TEXTUREMIN", LG_RS_TEXTUREMIN },
        { "D3DRENDERSTATE_TEXTUREMAPBLEND", LG_RS_TEXTUREMAPBLEND }, { "D3DRENDERSTATE_ZVISIBLE", LG_RS_ZVISIBLE },
        { "D3DRENDERSTATE_SUBPIXEL", LG_RS_SUBPIXEL }, { "D3DRENDERSTATE_SUBPIXELX", LG_RS_SUBPIXELX },
        { "D3DRENDERSTATE_STIPPLEDALPHA", LG_RS_STIPPLEDALPHA }, { "D3DRENDERSTATE_STIPPLEENABLE", LG_RS_STIPPLEENABLE },
        { "D3DRENDERSTATE_EDGEANTIALIAS", LG_RS_EDGEANTIALIAS }, { "D3DRENDERSTATE_COLORKEYENABLE", LG_RS_COLORKEYENABLE },
        { "D3DRENDERSTATE_BORDERCOLOR", LG_RS_BORDERCOLOR }, { "D3DRENDERSTATE_TEXTUREADDRESSU", LG_RS_TEXTUREADDRESSU },
        { "D3DRENDERSTATE_TEXTUREADDRESSV", LG_RS_TEXTUREADDRESSV }, { "D3DRENDERSTATE_MIPMAPLODBIAS", LG_RS_MIPMAPLODBIAS },
        { "D3DRENDERSTATE_ZBIAS", LG_RS_ZBIAS }, { "D3DRENDERSTATE_ANISOTROPY", LG_RS_ANISOTROPY },
        { "D3DRENDERSTATE_FLUSHBATCH", LG_RS_FLUSHBATCH },
        { "D3DRENDERSTATE_TRANSLUCENTSORTINDEPENDENT", LG_RS_TRANSLUCENTSORTINDEPENDENT },
        { "D3DRENDERSTATE_STIPPLEPATTERN00", LG_RS_STIPPLEPATTERN00 }, { "D3DRENDERSTATE_STIPPLEPATTERN31", LG_RS_STIPPLEPATTERN31 },
        { "D3DTSS_COLOROP", LG_TSS_COLOROP }, { "D3DTSS_COLORARG1", LG_TSS_COLORARG1 }, { "D3DTSS_COLORARG2", LG_TSS_COLORARG2 },
        { "D3DTSS_ALPHAOP", LG_TSS_ALPHAOP }, { "D3DTSS_ALPHAARG1", LG_TSS_ALPHAARG1 }, { "D3DTSS_ALPHAARG2", LG_TSS_ALPHAARG2 },
        { "D3DTSS_ADDRESSU", LG_TSS_ADDRESSU }, { "D3DTSS_ADDRESSV", LG_TSS_ADDRESSV }, { "D3DTSS_BORDERCOLOR", LG_TSS_BORDERCOLOR },
        { "D3DTSS_MAGFILTER", LG_TSS_MAGFILTER }, { "D3DTSS_MINFILTER", LG_TSS_MINFILTER }, { "D3DTSS_MIPFILTER", LG_TSS_MIPFILTER },
        { "D3DTSS_MIPMAPLODBIAS", LG_TSS_MIPMAPLODBIAS }, { "D3DTSS_MAXANISOTROPY", LG_TSS_MAXANISOTROPY },
        { "D3DTBLEND_DECAL", LG_TBLEND_DECAL }, { "D3DTBLEND_MODULATE", LG_TBLEND_MODULATE },
        { "D3DTBLEND_DECALALPHA", LG_TBLEND_DECALALPHA }, { "D3DTBLEND_MODULATEALPHA", LG_TBLEND_MODULATEALPHA },
        { "D3DTBLEND_DECALMASK", LG_TBLEND_DECALMASK }, { "D3DTBLEND_MODULATEMASK", LG_TBLEND_MODULATEMASK },
        { "D3DTBLEND_COPY", LG_TBLEND_COPY }, { "D3DTBLEND_ADD", LG_TBLEND_ADD },
        { "D3DFILTER_NEAREST", LG_FILTER_NEAREST }, { "D3DFILTER_LINEAR", LG_FILTER_LINEAR },
        { "D3DFILTER_MIPNEAREST", LG_FILTER_MIPNEAREST }, { "D3DFILTER_MIPLINEAR", LG_FILTER_MIPLINEAR },
        { "D3DFILTER_LINEARMIPNEAREST", LG_FILTER_LINEARMIPNEAREST }, { "D3DFILTER_LINEARMIPLINEAR", LG_FILTER_LINEARMIPLINEAR },
        { "D3DTFG_POINT", LG_TFG_POINT }, { "D3DTFG_LINEAR", LG_TFG_LINEAR }, { "D3DTFN_POINT", LG_TFN_POINT },
        { "D3DTFN_LINEAR", LG_TFN_LINEAR }, { "D3DTFP_NONE", LG_TFP_NONE }, { "D3DTFP_POINT", LG_TFP_POINT },
        { "D3DTFP_LINEAR", LG_TFP_LINEAR }
    };
    char *text = NULL;
    u32 i, n = 0;
    for (i = 0; i < 2 && !text; i++) text = slurp(paths[i]);
    if (!text) { printf("  d3dtypes.h not installed: numbers not compared\n"); return; }
    for (i = 0; i < sizeof vals / sizeof vals[0]; i++) {
        long v = header_value(text, vals[i].name);
        CHECK(v == vals[i].v, "%s: header %ld, legacy.h %ld", vals[i].name, v, vals[i].v);
        n++;
    }
    printf("  %u D3D numbers match MinGW d3dtypes.h\n", (unsigned)n);
    free(text);
}

int main(void)
{
    test_blend();
    test_fits();
    test_filters();
    test_kinds();
    test_header();
    if (fails) { printf("test_legacy: %d failures in %d checks\n", fails, checks); return 1; }
    printf("test_legacy: ok (%d checks)\n", checks);
    return 0;
}
