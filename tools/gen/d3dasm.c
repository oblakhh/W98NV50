/* SPDX-License-Identifier: MIT */
/*
 * d3dasm.c - small D3D shader assembler for the shader tests. See d3dasm.h
 * for the syntax. Linux / test only: uses the C library freely.
 *
 * Build standalone: cc -DD3DASM_MAIN -Icore/include -Ishader -DNV50_HOST_LINUX=1 \
 *                      tools/gen/d3dasm.c -o d3dasm ; ./d3dasm < file.asm
 */
#include "d3dasm.h"
#include "frontend/d3dtok.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct as {
    u32 *out, max, n;
    char *err;
    u32 errsize;
    int line;
    int failed;
    int stage;           /* 0 none yet, 1 vs, 2 ps */
    u32 major, minor;
    int noend;
    int force_len;       /* -1 = automatic */
};

static void fail(struct as *a, const char *fmt, ...)
{
    va_list ap;
    char buf[200];
    if (a->failed) return;
    a->failed = 1;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (a->err && a->errsize) snprintf(a->err, a->errsize, "line %d: %s", a->line, buf);
}

static void emit(struct as *a, u32 t)
{
    if (a->n >= a->max) { fail(a, "output buffer full"); return; }
    a->out[a->n++] = t;
}

/* --------------------------------------------------------- lexing helpers */

static const char *skipws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return p;
}

/* split operands on top-level commas (not inside [ ]) */
static int split_operands(char *s, char **ops, int max)
{
    int n = 0, depth = 0;
    char *start = s, *p;
    if (!*skipws(s)) return 0;
    for (p = s; ; p++) {
        if (*p == '[') depth++;
        if (*p == ']') depth--;
        if ((*p == ',' && depth == 0) || *p == 0) {
            char *e = p, c = *p;
            *e = 0;
            while (e > start && isspace((unsigned char)e[-1])) *--e = 0;
            start = (char *)skipws(start);
            if (n < max) ops[n++] = start;
            if (!c) break;
            start = p + 1;
        }
    }
    return n;
}

static u32 regtok(u32 type, u32 num)
{
    return SM_PARAM_TOKEN_BIT | ((type & 7u) << SM_SP_REGTYPE_SHIFT) | (((type >> 3) & 3u) << 11) | (num & SM_SP_REGNUM_MASK);
}

static int parse_uint(const char **pp, u32 *v)
{
    const char *p = *pp;
    char *e;
    unsigned long x;
    if (!isdigit((unsigned char)*p)) return 0;
    x = strtoul(p, &e, 10);
    *v = (u32)x;
    *pp = e;
    return 1;
}

/* register name at *pp -> type/num; advances. */
static int parse_reg(struct as *a, const char **pp, u32 *type, u32 *num)
{
    const char *p = *pp;
    static const struct { const char *name; u32 type; u32 num; int indexed; } regs[] = {
        { "oPos", SM_SPR_RASTOUT, SM_SRO_POSITION, 0 }, { "oFog", SM_SPR_RASTOUT, SM_SRO_FOG, 0 },
        { "oPts", SM_SPR_RASTOUT, SM_SRO_POINT_SIZE, 0 }, { "oDepth", SM_SPR_DEPTHOUT, 0, 0 },
        { "vPos", SM_SPR_MISCTYPE, SM_SMO_POSITION, 0 }, { "vFace", SM_SPR_MISCTYPE, SM_SMO_FACE, 0 },
        { "aL", SM_SPR_LOOP, 0, 0 },
        { "oD", SM_SPR_ATTROUT, 0, 1 }, { "oT", SM_SPR_TEXCRDOUT, 0, 1 }, { "oC", SM_SPR_COLOROUT, 0, 1 },
        { "o", SM_SPR_OUTPUT, 0, 1 },
        { "r", SM_SPR_TEMP, 0, 1 }, { "v", SM_SPR_INPUT, 0, 1 }, { "c", SM_SPR_CONST, 0, 1 },
        { "a", SM_SPR_ADDR, 0, 1 }, { "t", SM_SPR_TEXTURE, 0, 1 }, { "s", SM_SPR_SAMPLER, 0, 1 },
        { "i", SM_SPR_CONSTINT, 0, 1 }, { "b", SM_SPR_CONSTBOOL, 0, 1 }, { "p", SM_SPR_PREDICATE, 0, 1 },
        { "l", SM_SPR_LABEL, 0, 1 }
    };
    u32 k;
    for (k = 0; k < sizeof regs / sizeof regs[0]; k++) {
        size_t len = strlen(regs[k].name);
        if (strncasecmp(p, regs[k].name, len) != 0) continue;
        if (regs[k].indexed) {
            const char *q = p + len;
            u32 v;
            if (*q == '[') { *type = regs[k].type; *num = 0; *pp = q; return 1; }   /* c[...] */
            if (!parse_uint(&q, &v)) continue;
            *type = regs[k].type; *num = v; *pp = q;
            return 1;
        }
        if (isalnum((unsigned char)p[len])) continue;
        *type = regs[k].type; *num = regs[k].num; *pp = p + len;
        return 1;
    }
    fail(a, "unknown register '%s'", p);
    return 0;
}

static int comp_index(char c)
{
    switch (tolower((unsigned char)c)) {
    case 'x': case 'r': return 0;
    case 'y': case 'g': return 1;
    case 'z': case 'b': return 2;
    case 'w': case 'a': return 3;
    default: return -1;
    }
}

/* relative address "[a0.x + 5]" / "[5 + a0.x]" / "[aL]" */
static int parse_rel(struct as *a, const char **pp, u32 *num, u32 *reltype, u32 *relcomp)
{
    const char *p = *pp + 1;
    u32 base = *num, v;
    int have_reg = 0;
    *reltype = 0; *relcomp = 0;
    for (;;) {
        p = skipws(p);
        if (*p == ']') { p++; break; }
        if (*p == '+') { p++; continue; }
        if (parse_uint(&p, &v)) { base += v; continue; }
        if (!strncasecmp(p, "aL", 2)) { *reltype = SM_SPR_LOOP; p += 2; have_reg = 1; continue; }
        if (!strncasecmp(p, "a0", 2)) {
            int c;
            *reltype = SM_SPR_ADDR; p += 2; have_reg = 1;
            if (*p == '.') { c = comp_index(p[1]); if (c < 0) { fail(a, "bad address component"); return 0; } *relcomp = (u32)c; p += 2; }
            continue;
        }
        fail(a, "bad relative address '%s'", *pp);
        return 0;
    }
    if (!have_reg) { fail(a, "relative address without a0/aL"); return 0; }
    *num = base;
    *pp = p;
    return 1;
}

static u32 swizzle_bits(const char *s, int n)
{
    u32 r = 0;
    int k;
    for (k = 0; k < 4; k++) {
        int c = comp_index(s[k < n ? k : n - 1]);
        r |= (u32)c << (2 * k);
    }
    return r;
}

static int parse_swizzle(struct as *a, const char **pp, u32 *swz)
{
    const char *p = *pp + 1;
    int n = 0;
    while (n < 4 && comp_index(p[n]) >= 0) n++;
    if (n == 0) { fail(a, "empty swizzle"); return 0; }
    *swz = swizzle_bits(p, n);
    *pp = p + n;
    return 1;
}

static int is_sm2plus(const struct as *a) { return a->major >= 2; }

/* ------------------------------------------------------------- operands */

static int parse_dst(struct as *a, const char *s, u32 *toks, u32 *ntok)
{
    const char *p = skipws(s);
    u32 type, num, mask = 0xF, rt = 0, rc = 0;
    int rel = 0;
    if (!parse_reg(a, &p, &type, &num)) return 0;
    if (*p == '[') { if (!parse_rel(a, &p, &num, &rt, &rc)) return 0; rel = 1; }
    if (*p == '.') {
        int last = -1;
        p++;
        mask = 0;
        while (*p && comp_index(*p) >= 0) {
            int c = comp_index(*p);
            if (c <= last) { fail(a, "write mask components out of order"); return 0; }
            mask |= 1u << c;
            last = c;
            p++;
        }
    }
    p = skipws(p);
    if (*p) { fail(a, "junk after destination: '%s'", p); return 0; }
    toks[0] = regtok(type, num) | (mask << 16) | (rel ? SM_VS_ADDRMODE_RELATIVE : 0);
    *ntok = 1;
    if (rel && is_sm2plus(a)) {
        toks[1] = regtok(rt, 0) | ((rc * 0x55u) << 16);
        *ntok = 2;
    }
    return 1;
}

static int parse_src(struct as *a, const char *s, u32 *toks, u32 *ntok)
{
    const char *p = skipws(s);
    u32 type, num, swz = 0xE4, rt = 0, rc = 0, mod;
    int neg = 0, comp = 0, rel = 0, not_ = 0;
    const char *suffix = NULL;
    size_t suflen = 0;
    if (*p == '-') { neg = 1; p = skipws(p + 1); }
    if (*p == '!') { not_ = 1; p = skipws(p + 1); }
    if (p[0] == '1' && p[1] == '-') { comp = 1; p = skipws(p + 2); }
    if (!parse_reg(a, &p, &type, &num)) return 0;
    if (*p == '[') { if (!parse_rel(a, &p, &num, &rt, &rc)) return 0; rel = 1; }
    while (*p == '_' || *p == '.') {
        if (*p == '.') { if (!parse_swizzle(a, &p, &swz)) return 0; continue; }
        suffix = p + 1;
        p++;
        while (isalnum((unsigned char)*p)) p++;
        suflen = (size_t)(p - suffix);
    }
    p = skipws(p);
    if (*p) { fail(a, "junk after source: '%s'", p); return 0; }

    mod = SM_SPSM_NONE;
    if (suffix) {
        if (suflen == 4 && !strncasecmp(suffix, "bias", 4)) mod = neg ? SM_SPSM_BIASNEG : SM_SPSM_BIAS;
        else if (suflen == 3 && !strncasecmp(suffix, "bx2", 3)) mod = neg ? SM_SPSM_SIGNNEG : SM_SPSM_SIGN;
        else if (suflen == 2 && !strncasecmp(suffix, "x2", 2)) mod = neg ? SM_SPSM_X2NEG : SM_SPSM_X2;
        else if (suflen == 2 && (!strncasecmp(suffix, "dz", 2) || !strncasecmp(suffix, "db", 2))) mod = SM_SPSM_DZ;
        else if (suflen == 2 && (!strncasecmp(suffix, "dw", 2) || !strncasecmp(suffix, "da", 2))) mod = SM_SPSM_DW;
        else if (suflen == 3 && !strncasecmp(suffix, "abs", 3)) mod = neg ? SM_SPSM_ABSNEG : SM_SPSM_ABS;
        else { fail(a, "unknown source modifier '_%.*s'", (int)suflen, suffix); return 0; }
        if (neg && (mod == SM_SPSM_DZ || mod == SM_SPSM_DW)) { fail(a, "negated _dz/_dw"); return 0; }
        if (comp) { fail(a, "1-x combined with another modifier"); return 0; }
    } else if (comp) {
        if (neg) { fail(a, "negated complement"); return 0; }
        mod = SM_SPSM_COMP;
    } else if (not_) {
        mod = SM_SPSM_NOT;
    } else if (neg) {
        mod = SM_SPSM_NEG;
    }
    toks[0] = regtok(type, num) | (swz << 16) | mod | (rel ? SM_VS_ADDRMODE_RELATIVE : 0);
    *ntok = 1;
    if (rel && is_sm2plus(a)) {
        toks[1] = regtok(rt, 0) | ((rc * 0x55u) << 16);
        *ntok = 2;
    }
    return 1;
}

static u32 float_bits(struct as *a, const char *s)
{
    char *e;
    float f;
    u32 u;
    double d;
    s = skipws(s);
    d = strtod(s, &e);
    if (e == s || *skipws(e)) { fail(a, "bad number '%s'", s); return 0; }
    f = (float)d;
    memcpy(&u, &f, 4);
    return u;
}

/* ------------------------------------------------------------- mnemonics */

struct mn { const char *name; u32 op; };

static const struct mn mnemonics[] = {
    { "nop", SM_SIO_NOP }, { "mov", SM_SIO_MOV }, { "add", SM_SIO_ADD }, { "sub", SM_SIO_SUB },
    { "mad", SM_SIO_MAD }, { "mul", SM_SIO_MUL }, { "rcp", SM_SIO_RCP }, { "rsq", SM_SIO_RSQ },
    { "dp3", SM_SIO_DP3 }, { "dp4", SM_SIO_DP4 }, { "min", SM_SIO_MIN }, { "max", SM_SIO_MAX },
    { "slt", SM_SIO_SLT }, { "sge", SM_SIO_SGE }, { "exp", SM_SIO_EXP }, { "log", SM_SIO_LOG },
    { "lit", SM_SIO_LIT }, { "dst", SM_SIO_DST }, { "lrp", SM_SIO_LRP }, { "frc", SM_SIO_FRC },
    { "m4x4", SM_SIO_M4x4 }, { "m4x3", SM_SIO_M4x3 }, { "m3x4", SM_SIO_M3x4 }, { "m3x3", SM_SIO_M3x3 },
    { "m3x2", SM_SIO_M3x2 }, { "call", SM_SIO_CALL }, { "callnz", SM_SIO_CALLNZ }, { "loop", SM_SIO_LOOP },
    { "ret", SM_SIO_RET }, { "endloop", SM_SIO_ENDLOOP }, { "label", SM_SIO_LABEL }, { "dcl", SM_SIO_DCL },
    { "pow", SM_SIO_POW }, { "crs", SM_SIO_CRS }, { "sgn", SM_SIO_SGN }, { "abs", SM_SIO_ABS },
    { "nrm", SM_SIO_NRM }, { "sincos", SM_SIO_SINCOS }, { "rep", SM_SIO_REP }, { "endrep", SM_SIO_ENDREP },
    { "if", SM_SIO_IF }, { "else", SM_SIO_ELSE }, { "endif", SM_SIO_ENDIF }, { "break", SM_SIO_BREAK },
    { "mova", SM_SIO_MOVA }, { "defb", SM_SIO_DEFB }, { "defi", SM_SIO_DEFI },
    { "texcoord", SM_SIO_TEXCOORD }, { "texcrd", SM_SIO_TEXCOORD }, { "texkill", SM_SIO_TEXKILL },
    { "tex", SM_SIO_TEX }, { "texld", SM_SIO_TEX }, { "texldp", SM_SIO_TEX }, { "texldb", SM_SIO_TEX },
    { "texbem", SM_SIO_TEXBEM }, { "texbeml", SM_SIO_TEXBEML }, { "texreg2ar", SM_SIO_TEXREG2AR },
    { "texreg2gb", SM_SIO_TEXREG2GB }, { "texm3x2pad", SM_SIO_TEXM3x2PAD }, { "texm3x2tex", SM_SIO_TEXM3x2TEX },
    { "texm3x3pad", SM_SIO_TEXM3x3PAD }, { "texm3x3tex", SM_SIO_TEXM3x3TEX }, { "texm3x3diff", SM_SIO_TEXM3x3DIFF },
    { "texm3x3spec", SM_SIO_TEXM3x3SPEC }, { "texm3x3vspec", SM_SIO_TEXM3x3VSPEC }, { "expp", SM_SIO_EXPP },
    { "logp", SM_SIO_LOGP }, { "cnd", SM_SIO_CND }, { "def", SM_SIO_DEF }, { "texreg2rgb", SM_SIO_TEXREG2RGB },
    { "texdp3tex", SM_SIO_TEXDP3TEX }, { "texm3x2depth", SM_SIO_TEXM3x2DEPTH }, { "texdp3", SM_SIO_TEXDP3 },
    { "texm3x3", SM_SIO_TEXM3x3 }, { "texdepth", SM_SIO_TEXDEPTH }, { "cmp", SM_SIO_CMP }, { "bem", SM_SIO_BEM },
    { "dp2add", SM_SIO_DP2ADD }, { "dsx", SM_SIO_DSX }, { "dsy", SM_SIO_DSY }, { "texldd", SM_SIO_TEXLDD },
    { "setp", SM_SIO_SETP }, { "texldl", SM_SIO_TEXLDL }, { "breakp", SM_SIO_BREAKP }, { "phase", SM_SIO_PHASE }
};

static int find_mnemonic(const char *name, u32 *op)
{
    u32 k;
    for (k = 0; k < sizeof mnemonics / sizeof mnemonics[0]; k++)
        if (!strcasecmp(name, mnemonics[k].name)) { *op = mnemonics[k].op; return 1; }
    return 0;
}

static int cmp_code(const char *s)
{
    static const char *const names[] = { "", "gt", "eq", "ge", "lt", "ne", "le" };
    int k;
    for (k = 1; k < 7; k++) if (!strcasecmp(s, names[k])) return k;
    return 0;
}

static const struct { const char *name; u32 usage; } usages[] = {
    { "position", SM_DECLUSAGE_POSITION }, { "blendweight", SM_DECLUSAGE_BLENDWEIGHT },
    { "blendindices", SM_DECLUSAGE_BLENDINDICES }, { "normal", SM_DECLUSAGE_NORMAL },
    { "psize", SM_DECLUSAGE_PSIZE }, { "texcoord", SM_DECLUSAGE_TEXCOORD }, { "tangent", SM_DECLUSAGE_TANGENT },
    { "binormal", SM_DECLUSAGE_BINORMAL }, { "tessfactor", SM_DECLUSAGE_TESSFACTOR },
    { "positiont", SM_DECLUSAGE_POSITIONT }, { "color", SM_DECLUSAGE_COLOR }, { "fog", SM_DECLUSAGE_FOG },
    { "depth", SM_DECLUSAGE_DEPTH }, { "sample", SM_DECLUSAGE_SAMPLE }
};

/* dcl suffix -> usage token */
static int dcl_usage(struct as *a, const char *suf, u32 *tok)
{
    u32 k;
    if (!suf || !*suf) { *tok = SM_PARAM_TOKEN_BIT; return 1; }
    if (!strcasecmp(suf, "2d")) { *tok = SM_PARAM_TOKEN_BIT | SM_STT_2D; return 1; }
    if (!strcasecmp(suf, "cube")) { *tok = SM_PARAM_TOKEN_BIT | SM_STT_CUBE; return 1; }
    if (!strcasecmp(suf, "volume")) { *tok = SM_PARAM_TOKEN_BIT | SM_STT_VOLUME; return 1; }
    for (k = 0; k < sizeof usages / sizeof usages[0]; k++) {
        size_t len = strlen(usages[k].name);
        if (!strncasecmp(suf, usages[k].name, len)) {
            const char *q = suf + len;
            u32 idx = 0;
            if (*q && !parse_uint(&q, &idx)) continue;
            if (*q) continue;
            *tok = SM_PARAM_TOKEN_BIT | (usages[k].usage << SM_SP_DCL_USAGE_SHIFT) | (idx << SM_SP_DCL_USAGEINDEX_SHIFT);
            return 1;
        }
    }
    fail(a, "unknown dcl usage '%s'", suf);
    return 0;
}

static void version(struct as *a, const char *s)
{
    char kind[3];
    const char *p = s;
    u32 major, minor;
    kind[0] = (char)tolower((unsigned char)p[0]); kind[1] = (char)tolower((unsigned char)p[1]); kind[2] = 0;
    p += 2;
    if (*p != '_' && *p != '.') { fail(a, "bad version '%s'", s); return; }
    p++;
    if (!parse_uint(&p, &major) || (*p != '_' && *p != '.')) { fail(a, "bad version '%s'", s); return; }
    p++;
    if (tolower((unsigned char)*p) == 'x') { minor = 1; p++; }      /* vs_2_x / ps_2_x */
    else if (!parse_uint(&p, &minor)) { fail(a, "bad version '%s'", s); return; }
    if (*skipws(p)) { fail(a, "junk after version"); return; }
    a->major = major; a->minor = minor;
    if (!strcmp(kind, "vs")) { a->stage = 1; emit(a, SM_VS_VERSION(major, minor)); }
    else { a->stage = 2; emit(a, SM_PS_VERSION(major, minor)); }
}

static void directive(struct as *a, char *s)
{
    char *p = s + 1, *e;
    if (!strncasecmp(p, "raw", 3)) {
        p += 3;
        for (;;) {
            unsigned long v;
            p = (char *)skipws(p);
            if (!*p) break;
            v = strtoul(p, &e, 0);
            if (e == p) { fail(a, "bad !raw value '%s'", p); return; }
            emit(a, (u32)v);
            p = e;
        }
    } else if (!strncasecmp(p, "comment", 7)) {
        unsigned long n = strtoul(p + 7, &e, 0), k;
        emit(a, SM_COMMENT(n));
        for (k = 0; k < n; k++) emit(a, 0x54584554u + (u32)k);
    } else if (!strncasecmp(p, "noend", 5)) {
        a->noend = 1;
    } else if (!strncasecmp(p, "len", 3)) {
        a->force_len = (int)strtol(p + 3, &e, 0);
    } else {
        fail(a, "unknown directive '%s'", s);
    }
}

static void instruction(struct as *a, char *s)
{
    char *ops[8], name[64], *mods[8], *p, *q;
    int nops, nmods = 0, k, coissue = 0;
    u32 op, inst, toks[32], nt = 0, sat = 0, shift = 0, pp = 0, centroid = 0, ctrl = 0;
    char *dclsuf = NULL;

    p = (char *)skipws(s);
    if (*p == '+') { coissue = 1; p = (char *)skipws(p + 1); }
    q = p;
    while (*q && !isspace((unsigned char)*q)) q++;
    if ((size_t)(q - p) >= sizeof name) { fail(a, "mnemonic too long"); return; }
    memcpy(name, p, (size_t)(q - p));
    name[q - p] = 0;
    nops = split_operands(q, ops, 8);

    /* split name on '_' into base + modifiers */
    mods[0] = NULL;
    for (p = name; *p; p++) {
        if (*p == '_') {
            *p = 0;
            if (nmods < 8) mods[nmods++] = p + 1;
        }
    }
    if (!find_mnemonic(name, &op)) { fail(a, "unknown instruction '%s'", name); return; }
    if (!strcasecmp(name, "texldp")) ctrl = SM_SI_TEXLD_PROJECT;
    if (!strcasecmp(name, "texldb")) ctrl = SM_SI_TEXLD_BIAS;
    for (k = 0; k < nmods; k++) {
        const char *m = mods[k];
        int c;
        if (op == SM_SIO_DCL && k == 0) { dclsuf = mods[k]; continue; }
        if ((op == SM_SIO_IF || op == SM_SIO_BREAK || op == SM_SIO_SETP) && (c = cmp_code(m)) != 0) {
            if (op == SM_SIO_IF) op = SM_SIO_IFC;
            if (op == SM_SIO_BREAK) op = SM_SIO_BREAKC;
            ctrl = (u32)c << SM_SP_OPCODESPECIFICCONTROL_SHIFT;
            continue;
        }
        if (!strcasecmp(m, "sat")) sat = 1;
        else if (!strcasecmp(m, "pp")) pp = 1;
        else if (!strcasecmp(m, "centroid")) centroid = 1;
        else if (!strcasecmp(m, "x2")) shift = 1;
        else if (!strcasecmp(m, "x4")) shift = 2;
        else if (!strcasecmp(m, "x8")) shift = 3;
        else if (!strcasecmp(m, "d2")) shift = 15;
        else if (!strcasecmp(m, "d4")) shift = 14;
        else if (!strcasecmp(m, "d8")) shift = 13;
        else { fail(a, "unknown instruction modifier '_%s'", m); return; }
    }

    if (op == SM_SIO_DEF || op == SM_SIO_DEFI || op == SM_SIO_DEFB) {
        u32 n;
        if (op == SM_SIO_DEFB ? nops != 2 : nops != 5) { fail(a, "%s needs %d operands", name, op == SM_SIO_DEFB ? 2 : 5); return; }
        if (!parse_dst(a, ops[0], toks, &n)) return;
        nt = 1;
        for (k = 1; k < nops; k++) {
            if (op == SM_SIO_DEF) toks[nt++] = float_bits(a, ops[k]);
            else if (op == SM_SIO_DEFI) toks[nt++] = (u32)strtol(ops[k], NULL, 0);
            else toks[nt++] = (!strcasecmp(ops[k], "true") || !strcmp(ops[k], "1")) ? 1u : 0u;
        }
    } else if (op == SM_SIO_DCL) {
        u32 n;
        if (nops != 1) { fail(a, "dcl needs one operand"); return; }
        if (!dcl_usage(a, dclsuf, &toks[0])) return;
        if (!parse_dst(a, ops[0], toks + 1, &n)) return;
        toks[1] |= (pp ? SM_SPDM_PARTIALPRECISION : 0) | (centroid ? SM_SPDM_MSAMPCENTROID : 0);
        nt = 1 + n;
    } else {
        for (k = 0; k < nops; k++) {
            u32 n;
            int is_dst = 0;
            /* first operand is the destination for every instruction that has one */
            if (k == 0 && op != SM_SIO_IF && op != SM_SIO_IFC && op != SM_SIO_BREAKC && op != SM_SIO_REP &&
                op != SM_SIO_CALL && op != SM_SIO_CALLNZ && op != SM_SIO_LOOP && op != SM_SIO_LABEL &&
                op != SM_SIO_BREAKP)
                is_dst = 1;
            /* ps 1.x texkill / texdepth: the operand is a destination-format token */
            if (is_dst) {
                if (!parse_dst(a, ops[k], toks + nt, &n)) return;
                toks[nt] |= (sat ? SM_SPDM_SATURATE : 0) | (pp ? SM_SPDM_PARTIALPRECISION : 0) |
                            (centroid ? SM_SPDM_MSAMPCENTROID : 0) | (shift << SM_SP_DSTSHIFT_SHIFT);
            } else {
                if (!parse_src(a, ops[k], toks + nt, &n)) return;
            }
            nt += n;
            if (nt > 24) { fail(a, "too many operand tokens"); return; }
        }
        if (nops == 0 && (sat || shift || pp)) { fail(a, "modifiers without operands"); return; }
    }

    inst = op | ctrl | (coissue ? SM_SI_COISSUE : 0);
    if (a->force_len >= 0) { inst |= ((u32)a->force_len & 0xF) << SM_SI_INSTLENGTH_SHIFT; a->force_len = -1; }
    else if (is_sm2plus(a)) inst |= (nt & 0xF) << SM_SI_INSTLENGTH_SHIFT;
    emit(a, inst);
    for (k = 0; k < (int)nt; k++) emit(a, toks[k]);
}

int d3dasm(const char *text, u32 *out, u32 max, u32 *nout, char *err, u32 errsize)
{
    struct as a;
    const char *p = text;
    char line[512];
    memset(&a, 0, sizeof a);
    a.out = out; a.max = max; a.err = err; a.errsize = errsize; a.force_len = -1;
    if (err && errsize) err[0] = 0;
    while (*p && !a.failed) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char *c, *s;
        a.line++;
        if (len >= sizeof line) { fail(&a, "line too long"); break; }
        memcpy(line, p, len);
        line[len] = 0;
        p += len + (e ? 1 : 0);
        if ((c = strchr(line, ';'))) *c = 0;
        if ((c = strstr(line, "//"))) *c = 0;
        s = (char *)skipws(line);
        c = s + strlen(s);
        while (c > s && isspace((unsigned char)c[-1])) *--c = 0;
        if (!*s) continue;
        if (*s == '!') { directive(&a, s); continue; }
        if (!a.stage) {
            if (!strncasecmp(s, "vs", 2) || !strncasecmp(s, "ps", 2)) { version(&a, s); continue; }
            fail(&a, "expected a version (vs_1_1, ps_1_4, ...) first");
            break;
        }
        instruction(&a, s);
    }
    if (!a.failed && !a.stage) fail(&a, "no version statement");
    if (!a.failed && !a.noend) emit(&a, SM_END_TOKEN);
    *nout = a.n;
    return a.failed ? -1 : 0;
}

#ifdef D3DASM_MAIN
/* One shader of a "-h" file (from a "=== name" line to the next) as a C
 * array: the source echoed in a comment, the tokens 6 to a line. The
 * element type is D3DASM_WORD, which the including file defines (DWORD in
 * the Win32 tests). */
static int header_shader(const char *name, const char *text, const char *file)
{
    static u32 toks[1 << 12];
    char err[256];
    u32 nt, k;
    const char *p;
    if (d3dasm(text, toks, sizeof toks / sizeof toks[0], &nt, err, sizeof err)) {
        fprintf(stderr, "%s: shader %s: %s\n", file, name, err);
        return 1;
    }
    printf("/* %s:\n", name);
    for (p = text; *p; ) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p), blank = strspn(p, " \t\r") >= len;
        if (!blank && memchr(p, '*', len) == NULL) printf(" *   %.*s\n", (int)len, p);
        else if (!blank) printf(" *   (line with '*' omitted)\n");
        p += len + (e ? 1 : 0);
    }
    printf(" */\nstatic const D3DASM_WORD %s[] = {\n", name);
    for (k = 0; k < nt; k++) printf("%s0x%08lx%s", k % 6 ? "" : "    ", (unsigned long)toks[k],
                                    k + 1 == nt ? "\n" : (k % 6 == 5 ? ",\n" : ", "));
    printf("};\n\n");
    return 0;
}

/* d3dasm < shader.asm: the tokens of one shader.
 * d3dasm -h [sourcename] < shaders.asm: a C header with one array per
 * shader; shaders start at "=== name" lines, '#' lines are file comments
 * (';' and "//" comments stay with the shader). Used for the Win98 tests,
 * which have no assembler of their own (tools/win98/d3d8test). */
int main(int argc, char **argv)
{
    static char buf[1 << 20];
    static u32 toks[1 << 16];
    size_t n = fread(buf, 1, sizeof buf - 1, stdin);
    u32 nt, k;
    char err[256];
    buf[n] = 0;
    if (argc >= 2 && !strcmp(argv[1], "-h")) {
        const char *file = argc >= 3 ? argv[2] : "stdin";
        char *p = buf, *name = NULL, *text = NULL;
        int bad = 0;
        printf("/* Generated by tools/gen/d3dasm -h from %s. Do not edit; edit the source. */\n\n", file);
        while (p) {
            char *line = p, *e = strchr(p, '\n');
            if (e) *e = 0;
            p = e ? e + 1 : NULL;
            if (!strncmp(line, "===", 3)) {
                if (name) { *line = 0; bad |= header_shader(name, text, file); }
                name = (char *)skipws(line + 3);
                e = name + strcspn(name, " \t;");
                *e = 0;
                text = p;
                if (!text) text = e;
            } else if (line[0] == '#') {
                memset(line, ' ', strlen(line));    /* keep the line numbers */
            } else if (e) *e = '\n';                /* part of the current shader */
        }
        if (name && text) bad |= header_shader(name, text, file);
        return bad;
    }
    if (d3dasm(buf, toks, 1 << 16, &nt, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 1; }
    for (k = 0; k < nt; k++) printf("0x%08lx%s", (unsigned long)toks[k], (k % 6 == 5 || k + 1 == nt) ? "\n" : ", ");
    return 0;
}
#endif
