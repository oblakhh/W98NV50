/* SPDX-License-Identifier: MIT */
/*
 * test_fixtures.c - runs every .txt test case in shader/tests/fixtures:
 * assemble (tools/gen/d3dasm) -> sh_parse_tokens -> sh_interp_run, and
 * compare outputs with hand-computed expectations. Format: see
 * shader/tests/fixtures/README.md.
 *
 *   build/shader/tests/test_fixtures [name-substring]
 *   SHADER_TEST_VERBOSE=1 ... prints the IR of every test
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "d3dasm.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_TEX 8
#define MAX_EXPECT 24

struct expect {
    char name[16];       /* oC0, oPos, ... */
    u32 mask;
    float v[4];
    int line;
};

struct tcase {
    char name[128];
    const char *file;
    int line;
    char asmtext[8192];
    u32 asmlen;
    struct sh_parse_opts opts;
    float consts[256][4];
    u32 nconst;
    struct { char name[16]; float v[4]; } inputs[24];
    u32 ninputs;
    float bumpenv[IR_MAX_AUX][4];
    struct sh_texture tex[MAX_TEX];
    float *texels[MAX_TEX];
    struct expect ex[MAX_EXPECT];
    u32 nex;
    int expect_discard;          /* -1 don't care, 0 no, 1 yes */
    int expect_error;            /* 0 none, else code */
    char error_sub[128];
    char ir_expected[8192];
    u32 irlen;
    int has_ir;
    float tol;
};

static int verbose;
static u32 n_run, n_fail;

static void fail(const struct tcase *t, int line, const char *fmt, const char *a, const char *b)
{
    printf("FAIL %s:%d [%s]: ", t->file, line ? line : t->line, t->name);
    printf(fmt, a ? a : "", b ? b : "");
    printf("\n");
    n_fail++;
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static int parse_num(const char *s, float *out)
{
    char *e;
    double a, b;
    if (!strncasecmp(s, "nan", 3)) { *out = NAN; return 3; }
    if (!strncasecmp(s, "inf", 3)) { *out = INFINITY; return 3; }
    if (!strncasecmp(s, "-inf", 4)) { *out = -INFINITY; return 4; }
    if (!strncasecmp(s, "+inf", 4)) { *out = INFINITY; return 4; }
    a = strtod(s, &e);
    if (e == s) return 0;
    if (*e == '/') {
        const char *q = e + 1;
        b = strtod(q, &e);
        if (e == q) return 0;
        a /= b;
    }
    *out = (float)a;
    return (int)(e - s);
}

/* parse up to max numbers separated by spaces / commas / '|' */
static int parse_list(const char *s, float *v, int max)
{
    int n = 0;
    while (*s) {
        int k;
        while (*s == ' ' || *s == '\t' || *s == ',' || *s == '|') s++;
        if (!*s) break;
        if (n >= max) return -1;
        k = parse_num(s, &v[n]);
        if (!k) return -1;
        s += k;
        n++;
    }
    return n;
}

static u32 parse_mask(const char *s)
{
    u32 m = 0;
    for (; *s; s++) {
        switch (*s) {
        case 'x': case 'r': m |= 1; break;
        case 'y': case 'g': m |= 2; break;
        case 'z': case 'b': m |= 4; break;
        case 'w': case 'a': m |= 8; break;
        default: return 0;
        }
    }
    return m;
}

static int err_code(const char *s)
{
    static const struct { const char *n; int c; } codes[] = {
        { "NOMEM", SH_ERR_NOMEM }, { "ARG", SH_ERR_ARG }, { "TRUNCATED", SH_ERR_TRUNCATED },
        { "VERSION", SH_ERR_VERSION }, { "LEVEL", SH_ERR_LEVEL }, { "OPCODE", SH_ERR_OPCODE },
        { "PARAM", SH_ERR_PARAM }, { "REGISTER", SH_ERR_REGISTER }, { "MODIFIER", SH_ERR_MODIFIER },
        { "RULE", SH_ERR_RULE }, { "LIMIT", SH_ERR_LIMIT }, { "UNSUPPORTED", SH_ERR_UNSUPPORTED }, { "IR", SH_ERR_IR }
    };
    u32 k;
    for (k = 0; k < sizeof codes / sizeof codes[0]; k++) if (!strcasecmp(s, codes[k].n)) return codes[k].c;
    return 0;
}

/* map a D3D output name to the module's output slot */
static s32 out_slot(const struct sh_ir_module *m, const char *name)
{
    u32 n = 0;
    if (!strcasecmp(name, "oPos")) return ir_find_output(m, IR_SEM_POSITION, 0);
    if (!strcasecmp(name, "oFog")) return ir_find_output(m, IR_SEM_FOG, 0);
    if (!strcasecmp(name, "oPts")) return ir_find_output(m, IR_SEM_PSIZE, 0);
    if (!strcasecmp(name, "oDepth")) return ir_find_output(m, IR_SEM_DEPTH, 0);
    if (!strncasecmp(name, "oClip", 5)) { n = (u32)atoi(name + 5); return ir_find_output(m, IR_SEM_CLIPDIST, n); }
    if (!strncasecmp(name, "oD", 2)) { n = (u32)atoi(name + 2); return ir_find_output(m, IR_SEM_COLOR, n); }
    if (!strncasecmp(name, "oC", 2)) { n = (u32)atoi(name + 2); return ir_find_output(m, IR_SEM_COLOR, n); }
    if (!strncasecmp(name, "oT", 2)) { n = (u32)atoi(name + 2); return ir_find_output(m, IR_SEM_TEXCOORD, n); }
    return -2;
}

/* inputs the epilogues add have no D3D register: "fog" = FOG0 (the vertex
 * fog factor), "pos" = POSITION0 (fragment window x y z, 1 / w) */
static s32 in_slot(const struct sh_ir_module *m, const char *name)
{
    u32 k, n = (u32)atoi(name + 1);
    u32 reg = (name[0] == 't' || name[0] == 'T') ? IR_D3D_T : IR_D3D_V;
    if (!strcasecmp(name, "fog")) return ir_find_input(m, IR_SEM_FOG, 0);
    if (!strcasecmp(name, "pos")) return ir_find_input(m, IR_SEM_POSITION, 0);
    for (k = 0; k < m->ninput; k++)
        if (m->inputs[k].d3d_reg == reg && m->inputs[k].d3d_index == n) return (s32)k;
    return -1;
}

static void print_line(const char *line, void *ctx)
{
    (void)ctx;
    printf("    %s\n", line);
}

struct sbuf { char *p; u32 len, size; };
static void cat_line(const char *line, void *ctx)
{
    struct sbuf *b = (struct sbuf *)ctx;
    size_t l = strlen(line);
    if (b->len + l + 2 > b->size) return;
    memcpy(b->p + b->len, line, l);
    b->len += (u32)l;
    b->p[b->len++] = '\n';
    b->p[b->len] = 0;
}

#ifdef FIXTURE_BACKEND_HOOK
/* test_nv50_fixtures.c includes this file and runs every case through
 * the NV50 backend and simulator as well */
static void FIXTURE_BACKEND_HOOK(struct tcase *t, const struct sh_ir_module *m, const struct sh_interp_io *io);
static void FIXTURE_BACKEND_SUMMARY(void);
#endif

static void run_case(struct tcase *t)
{
    u32 toks[4096], ntok, k;
    char err[256];
    struct sh_ir_module m;
    struct sh_diag diag;
    struct sh_interp_io io;
    int r;

    n_run++;
    if (d3dasm(t->asmtext, toks, 4096, &ntok, err, sizeof err)) { fail(t, 0, "assembler: %s%s", err, NULL); return; }
    r = sh_parse_tokens(toks, ntok, &t->opts, &m, &diag);
    if (t->expect_error) {
        if (r == SH_OK) { fail(t, 0, "expected error %s, parse succeeded%s", t->error_sub, NULL); ir_module_fini(&m); return; }
        if (r != t->expect_error || !strstr(diag.msg, t->error_sub)) {
            char code[32];
            snprintf(code, sizeof code, "%d", r);
            fail(t, 0, "wrong error (code %s): %s", code, diag.msg);
        } else if (verbose) {
            printf("  %s: error as expected: %s\n", t->name, diag.msg);
        }
        if (!diag.msg[0]) fail(t, 0, "error without message%s%s", NULL, NULL);
        return;
    }
    if (r) { fail(t, 0, "parse failed: %s%s", diag.msg, NULL); return; }
    if (verbose) { printf("  %s:\n", t->name); ir_print(&m, print_line, NULL); }
    if (t->has_ir) {
        static char got[16384];
        struct sbuf b;
        b.p = got; b.len = 0; b.size = sizeof got; got[0] = 0;
        ir_print(&m, cat_line, &b);
        if (strcmp(got, t->ir_expected)) {
            fail(t, 0, "IR differs.\n--- expected\n%s--- got\n%s", t->ir_expected, got);
        }
    }

    sh_interp_io_init(&io);
    io.fconst = (const float (*)[4])t->consts;
    io.nfconst = 256;
    memcpy(io.bumpenv, t->bumpenv, sizeof io.bumpenv);
    for (k = 0; k < MAX_TEX; k++) if (t->texels[k]) io.tex[k] = &t->tex[k];
    for (k = 0; k < t->ninputs; k++) {
        s32 s = in_slot(&m, t->inputs[k].name);
        if (s >= 0) memcpy(io.inputs[s], t->inputs[k].v, 16);
    }
    r = sh_interp_run(&m, &io, &diag);
    if (r) { fail(t, 0, "interpreter: %s%s", diag.msg, NULL); ir_module_fini(&m); return; }
    if (t->expect_discard >= 0 && io.discarded != t->expect_discard)
        fail(t, 0, "discard %s, expected %s", io.discarded ? "fired" : "did not fire", t->expect_discard ? "fire" : "no fire");
    for (k = 0; k < t->nex; k++) {
        const struct expect *e = &t->ex[k];
        s32 s = out_slot(&m, e->name);
        u32 c;
        if (s < 0) { fail(t, e->line, "output %s not written by the shader%s", e->name, NULL); continue; }
        for (c = 0; c < 4; c++) {
            if (!(e->mask & (1u << c))) continue;
            if (!sh_float_close(io.outputs[s][c], e->v[c], t->tol)) {
                char a[64], b[96];
                snprintf(a, sizeof a, "%s.%c", e->name, "xyzw"[c]);
                snprintf(b, sizeof b, "%.9g, expected %.9g", (double)io.outputs[s][c], (double)e->v[c]);
                fail(t, e->line, "%s = %s", a, b);
                if (!verbose) ir_print(&m, print_line, NULL);
                break;
            }
        }
    }
#ifdef FIXTURE_BACKEND_HOOK
    FIXTURE_BACKEND_HOOK(t, &m, &io);
#endif
    ir_module_fini(&m);
}

static void reset_case(struct tcase *t)
{
    u32 k;
    for (k = 0; k < MAX_TEX; k++) free(t->texels[k]);
    memset(t, 0, sizeof *t);
    sh_parse_opts_init(&t->opts);
    t->expect_discard = -1;
    t->tol = 1e-5f;
}

/* "tex 0 2d 2x2 point wrap = ..." */
static int parse_tex(struct tcase *t, char *s, int line)
{
    char kind[16], size[32], filt[16], addrs[16], *eq;
    u32 unit, w = 1, h = 1, d = 1, faces = 1, n;
    int got;
    eq = strchr(s, '=');
    if (!eq) return -1;
    *eq = 0;
    if (sscanf(s, "%u %15s %31s %15s %15s", &unit, kind, size, filt, addrs) != 5 || unit >= MAX_TEX) return -1;
    got = sscanf(size, "%ux%ux%u", &w, &h, &d);
    if (got < 2) return -1;
    if (got == 2) d = 1;
    memset(&t->tex[unit], 0, sizeof t->tex[unit]);
    if (!strcasecmp(kind, "2d")) t->tex[unit].target = IR_TEX_2D;
    else if (!strcasecmp(kind, "cube")) { t->tex[unit].target = IR_TEX_CUBE; faces = 6; }
    else if (!strcasecmp(kind, "3d")) t->tex[unit].target = IR_TEX_3D;
    else return -1;
    t->tex[unit].width = w; t->tex[unit].height = h; t->tex[unit].depth = d;
    t->tex[unit].filter = !strcasecmp(filt, "linear") ? SH_FILTER_LINEAR : SH_FILTER_POINT;
    for (n = 0; n < 3; n++) {
        u32 mode = SH_ADDR_WRAP;
        if (!strcasecmp(addrs, "clamp")) mode = SH_ADDR_CLAMP;
        else if (!strcasecmp(addrs, "mirror")) mode = SH_ADDR_MIRROR;
        else if (!strcasecmp(addrs, "border")) mode = SH_ADDR_BORDER;
        t->tex[unit].address[n] = mode;
    }
    n = w * h * d * faces * 4;
    free(t->texels[unit]);
    t->texels[unit] = (float *)calloc(n, sizeof(float));
    if ((u32)parse_list(eq + 1, t->texels[unit], (int)n) != n) {
        fprintf(stderr, "%s:%d: texture needs %u values\n", t->file, line, n);
        return -1;
    }
    t->tex[unit].texels = t->texels[unit];
    return 0;
}

static int run_file(const char *path, const char *filter)
{
    FILE *f = fopen(path, "r");
    static char linebuf[8192];
    static struct tcase tc;
    struct tcase *t = &tc;
    int line = 0, in_case = 0, mode = 0;   /* mode 1 = asm block, 2 = ir block */
    if (!f) { printf("FAIL: cannot open %s\n", path); n_fail++; return -1; }
    reset_case(t);
    while (fgets(linebuf, sizeof linebuf, f)) {
        char *s;
        line++;
        if (mode) {
            char tmpl[16];
            memcpy(tmpl, linebuf, sizeof tmpl - 1);
            tmpl[sizeof tmpl - 1] = 0;
            if (!strcmp(trim(tmpl), ".")) { mode = 0; continue; }
            if (mode == 1) {
                size_t l = strlen(linebuf);
                if (t->asmlen + l + 1 < sizeof t->asmtext) { memcpy(t->asmtext + t->asmlen, linebuf, l); t->asmlen += (u32)l; t->asmtext[t->asmlen] = 0; }
            } else {
                /* IR lines are compared after trimming the left margin of 4 */
                char *p = linebuf;
                size_t l;
                if (!strncmp(p, "    ", 4)) p += 4;
                l = strlen(p);
                while (l && (p[l - 1] == '\n' || p[l - 1] == '\r')) l--;
                if (t->irlen + l + 2 < sizeof t->ir_expected) { memcpy(t->ir_expected + t->irlen, p, l); t->irlen += (u32)l; t->ir_expected[t->irlen++] = '\n'; t->ir_expected[t->irlen] = 0; }
            }
            continue;
        }
        s = trim(linebuf);
        if (!*s || *s == '#') continue;
        if (!strncmp(s, "===", 3)) {
            if (in_case && (!filter || strstr(t->name, filter))) run_case(t);
            reset_case(t);
            in_case = 1;
            snprintf(t->name, sizeof t->name, "%s", trim(s + 3));
            t->file = path;
            t->line = line;
            continue;
        }
        if (!in_case) { printf("FAIL %s:%d: statement outside a test\n", path, line); n_fail++; continue; }
        if (!strcmp(s, "asm:")) { mode = 1; continue; }
        if (!strcmp(s, "expect ir")) { mode = 2; t->has_ir = 1; continue; }
        if (!strncmp(s, "expect ", 7)) {
            char *why = strchr(s, ';'), *body = s + 7;
            if (!why || !*trim(why + 1)) { printf("FAIL %s:%d: expectation without '; justification'\n", path, line); n_fail++; }
            if (why) *why = 0;
            body = trim(body);
            if (!strcmp(body, "discard")) t->expect_discard = 1;
            else if (!strcmp(body, "nodiscard")) t->expect_discard = 0;
            else if (!strncmp(body, "error ", 6)) {
                char code[32], *q = body + 6, *sub;
                sscanf(q, "%31s", code);
                t->expect_error = err_code(code);
                sub = strchr(q, '"');
                if (sub) { char *e2 = strchr(sub + 1, '"'); if (e2) *e2 = 0; snprintf(t->error_sub, sizeof t->error_sub, "%s", sub + 1); }
                if (!t->expect_error) { printf("FAIL %s:%d: unknown error code %s\n", path, line, code); n_fail++; }
            } else {
                char *eq = strchr(body, '='), *dot;
                struct expect *e;
                float v[4];
                int n;
                if (!eq || t->nex >= MAX_EXPECT) { printf("FAIL %s:%d: bad expect\n", path, line); n_fail++; continue; }
                *eq = 0;
                e = &t->ex[t->nex];
                memset(e, 0, sizeof *e);
                e->line = line;
                body = trim(body);
                dot = strchr(body, '.');
                e->mask = 15;
                if (dot) { *dot = 0; e->mask = parse_mask(dot + 1); }
                snprintf(e->name, sizeof e->name, "%s", body);
                n = parse_list(eq + 1, v, 4);
                if (n < 1 || !e->mask) { printf("FAIL %s:%d: bad expect values\n", path, line); n_fail++; continue; }
                {
                    /* values are given for the masked components in order */
                    u32 c, j = 0;
                    for (c = 0; c < 4; c++) if (e->mask & (1u << c)) { e->v[c] = v[j < (u32)n ? j : (u32)n - 1]; j++; }
                }
                t->nex++;
            }
            continue;
        }
        if (!strncmp(s, "tol ", 4)) { t->tol = (float)atof(s + 4); continue; }
        if (!strncmp(s, "opt ", 4)) {
            char key[32], val[32];
            u32 a = 0;
            if (sscanf(s + 4, "%31s %31s", key, val) < 1) { n_fail++; continue; }
            if (!strcmp(key, "projected")) t->opts.ps1_projected |= 1u << atoi(val);
            else if (!strcmp(key, "maxvalue")) t->opts.ps1_max_value = (float)atof(val);
            else if (!strcmp(key, "level")) t->opts.level = (u32)atoi(val);
            else if (!strcmp(key, "vsconst")) t->opts.vs_max_const = (u32)atoi(val);
            else if (!strcmp(key, "clip")) t->opts.vs_clip_mask = (u32)strtoul(val, NULL, 0);
            else if (!strcmp(key, "psize")) t->opts.vs_psize_clamp = (u32)strtoul(val, NULL, 0);
            else if (!strcmp(key, "fog")) {
                static const char *const modes[] = { "none", "factor", "specalpha", "linear", "exp", "exp2" };
                u32 i, found = 0;
                for (i = 0; i < 6; i++) if (!strcmp(val, modes[i])) { t->opts.ps_fog = i; found = 1; }
                if (!found) { printf("FAIL %s:%d: unknown fog mode %s\n", path, line, val); n_fail++; }
            }
            else if (!strcmp(key, "dither")) {
                static const char *const modes[] = { "none", "565", "555", "444" };
                u32 i, found = 0;
                for (i = 0; i < 4; i++) if (!strcmp(val, modes[i])) { t->opts.ps_dither = i; found = 1; }
                if (!found) { printf("FAIL %s:%d: unknown dither mode %s\n", path, line, val); n_fail++; }
            }
            else if (!strcmp(key, "dblend")) {
                if (!strcmp(val, "srcalpha")) t->opts.ps_dblend = SH_PS_DBLEND_SRCALPHA;
                else if (strcmp(val, "none")) { printf("FAIL %s:%d: unknown blend form %s\n", path, line, val); n_fail++; }
            }
            else if (!strcmp(key, "a2c")) {
                /* opt a2c <width 1..254 | deriv> <the smallest 8-bit alpha the test passes> */
                char ref[16];
                if (sscanf(s + 4, "%*s %*s %15s", ref) != 1) {
                    printf("FAIL %s:%d: opt a2c <width|deriv> <pass8>\n", path, line);
                    n_fail++;
                } else {
                    t->opts.ps_a2c = !strcmp(val, "deriv") ? SH_PS_A2C_DERIV : (u32)atoi(val);
                    t->opts.ps_a2c_ref = (u32)atoi(ref);
                }
            }
            else if (!strcmp(key, "textype")) {
                char kind[16];
                if (sscanf(s + 4, "%*s %u %15s", &a, kind) == 2 && a < 8)
                    t->opts.ps1_tex_target[a] = (u8)(!strcmp(kind, "cube") ? IR_TEX_CUBE : !strcmp(kind, "3d") ? IR_TEX_3D : IR_TEX_2D);
            } else { printf("FAIL %s:%d: unknown option %s\n", path, line, key); n_fail++; }
            continue;
        }
        if (!strncmp(s, "tex ", 4)) {
            if (parse_tex(t, s + 4, line)) { printf("FAIL %s:%d: bad texture\n", path, line); n_fail++; }
            continue;
        }
        if (!strncmp(s, "aux ", 4)) {          /* an aux c-space entry as is (ir.h IR_AUX_*) */
            float v[4] = { 0, 0, 0, 0 };
            char *eq = strchr(s, '=');
            u32 i = (u32)atoi(s + 4);
            int n;
            if (!eq || i >= IR_MAX_AUX || (n = parse_list(eq + 1, v, 4)) < 1) { printf("FAIL %s:%d: bad aux\n", path, line); n_fail++; continue; }
            while (n < 4) { v[n] = v[n - 1]; n++; }
            memcpy(t->bumpenv[i], v, 16);
            continue;
        }
        if (!strncmp(s, "bumpenv ", 8)) {
            float v[6] = { 0, 0, 0, 0, 0, 0 };
            char *eq = strchr(s, '=');
            u32 st = (u32)atoi(s + 8);
            if (!eq || st >= 8 || parse_list(eq + 1, v, 6) < 4) { printf("FAIL %s:%d: bad bumpenv\n", path, line); n_fail++; continue; }
            memcpy(t->bumpenv[2 * st], v, 16);
            t->bumpenv[2 * st + 1][0] = v[4]; t->bumpenv[2 * st + 1][1] = v[5];
            continue;
        }
        {
            /* register assignment: c5 = ..., v0 = ..., t2 = ... */
            char *eq = strchr(s, '=');
            char reg[16];
            float v[4] = { 0, 0, 0, 0 };
            int n;
            if (!eq) { printf("FAIL %s:%d: cannot parse '%s'\n", path, line, s); n_fail++; continue; }
            *eq = 0;
            snprintf(reg, sizeof reg, "%s", trim(s));
            n = parse_list(eq + 1, v, 4);
            if (n < 1) { printf("FAIL %s:%d: bad values\n", path, line); n_fail++; continue; }
            if (n < 4) { int k; for (k = n; k < 4; k++) v[k] = v[n - 1]; }
            if (reg[0] == 'c' && reg[1] >= '0' && reg[1] <= '9') {
                u32 i = (u32)atoi(reg + 1);
                if (i < 256) memcpy(t->consts[i], v, 16);
            } else if ((reg[0] == 'v' || reg[0] == 't' || !strcmp(reg, "fog") || !strcmp(reg, "pos")) && t->ninputs < 24) {
                snprintf(t->inputs[t->ninputs].name, sizeof t->inputs[0].name, "%s", reg);
                memcpy(t->inputs[t->ninputs].v, v, 16);
                t->ninputs++;
            } else {
                printf("FAIL %s:%d: unknown register %s\n", path, line, reg); n_fail++;
            }
        }
    }
    if (in_case && (!filter || strstr(t->name, filter))) run_case(t);
    reset_case(t);
    fclose(f);
    return 0;
}

static int cmpstr(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

int main(int argc, char **argv)
{
    const char *dir = "shader/tests/fixtures";
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[256];
    u32 n = 0, k;
    verbose = getenv("SHADER_TEST_VERBOSE") != NULL;
    if (!d) { printf("FAIL: cannot open %s (run from the repository root)\n", dir); return 1; }
    while ((e = readdir(d)) && n < 256) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcmp(e->d_name + l - 4, ".txt")) {
            names[n] = (char *)malloc(strlen(dir) + l + 2);
            sprintf(names[n], "%s/%s", dir, e->d_name);
            n++;
        }
    }
    closedir(d);
    qsort(names, n, sizeof names[0], cmpstr);
    for (k = 0; k < n; k++) { run_file(names[k], argc > 1 ? argv[1] : NULL); free(names[k]); }
    printf("%u fixture tests, %u failures\n", n_run, n_fail);
#ifdef FIXTURE_BACKEND_SUMMARY
    FIXTURE_BACKEND_SUMMARY();
#endif
    if (n_fail || !n_run) return 1;
    printf("ok\n");
    return 0;
}
