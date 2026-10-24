/*
 * sim.c - NV50 shader ISA simulator (see sim.h). Linux test harness only.
 *
 * Decoding follows ref/envytools/envydis/g80.c (envytools f102b82). g80.c
 * matches a 64-bit value (word 0 in bits 0-31, word 1 in bits 32-63)
 * against { value, mask } entries in table order, first match wins; the
 * tables below copy those entries (value, mask and table order) for the
 * opcode groups the backend uses, with the g80.c line of each entry.
 * Bitfield positions are g80.c's (0x20 and up = word 1). Semantics come
 * from the ref/envytools/docs/hw/graph/tesla/cuda .rst files and the comments in
 * g80.c; where those are silent the code says ASSUMPTION.
 */
#include "backend/nv50/sim/sim.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long long ull;

#define BF(pos, len)  ((u32)((insn >> (pos)) & ((1ull << (len)) - 1)))

/* handlers */
enum h {
    H_UNSUP = 0, H_STO, H_ARL, H_MOV, H_LDC, H_SHR, H_INTERP, H_SFU, H_CVT_F2F, H_CVT_F2F_INT,
    H_CVT_F2I, H_CVT_I2F, H_FADD, H_FSET, H_FMAX, H_FMIN, H_PRE, H_FMUL, H_LOGOP, H_FMAD,
    H_TEX, H_NOP
};

struct ent { ull val, mask; u8 h; u8 ptype; const char *name; };

/* g80.c "tabl" (long normal instructions), lines 1255-1488, in order. Only
 * the groups the backend can emit are listed completely; the remaining
 * primary opcodes (4, 5, 6/7, 0xd memory ops, 0xe f64) are listed so that
 * a stray encoding decodes to the same entry envydis would pick. ptype 0 =
 * any program type. */
static const struct ent tabl[] = {
    /* 0 */
    { 0x0420000000000000ull, 0xe4200000f0000000ull, H_UNSUP, 1 | 2, "ld a[]" },          /* 1258 */
    { 0x2000000000000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "mov $r $c" },           /* 1260 */
    { 0x4000000000000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "mov $r $a" },           /* 1261 */
    { 0x6000000000000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "mov $r $sr" },          /* 1262 */
    { 0x80c0000000000000ull, 0xe0c00000f0000000ull, H_STO,   0, "st b32 o[]" },          /* 1263 */
    { 0xa000000000000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "mov $c $r" },           /* 1264 */
    { 0xc000000000000000ull, 0xe0000000f0000000ull, H_ARL,   0, "shl $a" },              /* 1265 */
    { 0xe040000000000000ull, 0xe0400000f0000000ull, H_UNSUP, 8, "st b8 s[]" },           /* 1268 */
    { 0xe000000000000000ull, 0xe4400000f0000000ull, H_UNSUP, 8, "st b16 s[]" },          /* 1269 */
    { 0xe400000000000000ull, 0xe4400000f0000000ull, H_UNSUP, 8, "st b32 s[]" },          /* 1270 */
    /* 1 */
    { 0x0000000010000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "mov b16" },             /* 1274 */
    { 0x0400000010000000ull, 0xe4000000f0000000ull, H_MOV,   0, "mov b32" },             /* 1275 */
    { 0x2000000010000000ull, 0xe0000000f0000000ull, H_LDC,   0, "ld c[]" },              /* 1278 */
    { 0x4000000010000000ull, 0xe000c000f0000000ull, H_UNSUP, 8, "ld u8 s[]" },           /* 1280 */
    { 0x4000400010000000ull, 0xe000c000f0000000ull, H_UNSUP, 8, "ld u16 s[]" },
    { 0x4000800010000000ull, 0xe000c000f0000000ull, H_UNSUP, 8, "ld s16 s[]" },
    { 0x4000c00010000000ull, 0xe080c000f0000000ull, H_UNSUP, 8, "ld b32 s[]" },
    { 0x4080c00010000000ull, 0xe080c000f0000000ull, H_UNSUP, 8, "ld lock s[]" },         /* 1284 */
    { 0x6000000010000200ull, 0xe0000000f0000600ull, H_UNSUP, 0, "vote any" },            /* 1286 */
    { 0x6000000010000400ull, 0xe0000000f0000600ull, H_UNSUP, 0, "vote all" },
    /* 2 and 3 */
    { 0x0000000020000000ull, 0xe4000000e0000000ull, H_UNSUP, 0, "add b16" },             /* 1291 */
    { 0x0400000020000000ull, 0xe4000000e0000000ull, H_UNSUP, 0, "add b32" },
    { 0x6000000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "set b16" },             /* 1294 */
    { 0x6400000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "set b32" },
    { 0x8000000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "max b16" },
    { 0x8400000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "max b32" },
    { 0xa000000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "min b16" },
    { 0xa400000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "min b32" },
    { 0xc000000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "shl b16" },
    { 0xc400000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "shl b32" },
    { 0xe000000030000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "shr b16" },             /* 1306 */
    { 0xe400000030000000ull, 0xe4000000f0000000ull, H_SHR,   0, "shr b32" },             /* 1307 */
    /* 4, 5, 6, 7 */
    { 0x0000000040000000ull, 0xe0010000f0000000ull, H_UNSUP, 0, "mul int" },             /* 1310 */
    { 0x0001000040000000ull, 0xe0010000f0000000ull, H_UNSUP, 0, "mul int" },
    { 0x0000000050000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "sad" },
    { 0x0400000050000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "sad" },
    { 0x0000000060000000ull, 0x00000000f0000000ull, H_UNSUP, 0, "mad int" },             /* 1318-1325 */
    { 0x0000000070000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "mad int" },             /* 1326 */
    /* 8 */
    { 0x0000000080000000ull, 0x00070000f0000000ull, H_INTERP, 4, "interp" },             /* 1330 */
    { 0x0001000080000000ull, 0x00070000f0000000ull, H_INTERP, 4, "interp cent" },
    { 0x0002000080000000ull, 0x00070000f0000000ull, H_INTERP, 4, "interp persp" },
    { 0x0003000080000000ull, 0x00070000f0000000ull, H_INTERP, 4, "interp cent persp" },
    { 0x0004000080000000ull, 0x00070000f0000000ull, H_INTERP, 4, "interp flat" },        /* 1334 */
    /* 9 */
    { 0x0000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "rcp" },                   /* 1337 */
    { 0x4000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "rsqrt" },
    { 0x6000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "lg2" },
    { 0x8000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "sin" },
    { 0xa000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "cos" },
    { 0xc000000090000000ull, 0xe0000000f0000000ull, H_SFU, 0, "ex2" },                   /* 1342 */
    /* a */
    { 0xc0000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt f16 f16" },         /* 1345 */
    { 0xc8000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt rint f16 f16" },
    { 0xc0004000a0000000ull, 0xc4404000f0000000ull, H_UNSUP, 0, "cvt f16 f32" },
    { 0xc4004000a0000000ull, 0xcc404000f0000000ull, H_CVT_F2F, 0, "cvt f32 f32" },       /* 1348 */
    { 0xcc004000a0000000ull, 0xcc404000f0000000ull, H_CVT_F2F_INT, 0, "cvt rint f32 f32" }, /* 1349 */
    { 0xc4000000a0000000ull, 0xc4404000f0000000ull, H_UNSUP, 0, "cvt f32 f16" },
    { 0xc0404000a0000000ull, 0xc4404000f0000000ull, H_UNSUP, 0, "cvt f32 f64" },         /* 1352 */
    { 0xc4404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt f64 f64" },
    { 0xcc404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt rint f64 f64" },
    { 0xc4400000a0000000ull, 0xc4404000f0000000ull, H_UNSUP, 0, "cvt f64 f32" },
    { 0x80000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u16 f16" },         /* 1357 */
    { 0x80004000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u16 f32" },
    { 0x88000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s16 f16" },
    { 0x88004000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s16 f32" },
    { 0x84000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u32 f16" },
    { 0x84004000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u32 f32" },
    { 0x8c000000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s32 f16" },
    { 0x8c004000a0000000ull, 0xcc404000f0000000ull, H_CVT_F2I, 0, "cvt s32 f32" },       /* 1364 */
    { 0x80404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u32 f64" },
    { 0x88404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s32 f64" },
    { 0x84400000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u64 f32" },
    { 0x84404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt u64 f64" },
    { 0x8c400000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s64 f32" },
    { 0x8c404000a0000000ull, 0xcc404000f0000000ull, H_UNSUP, 0, "cvt s64 f64" },         /* 1371 */
    { 0x40000000a0000000ull, 0xc4400000f0000000ull, H_UNSUP, 0, "cvt f16 int" },         /* 1373 */
    { 0x44000000a0000000ull, 0xc4400000f0000000ull, H_CVT_I2F, 0, "cvt f32 int" },       /* 1374 */
    { 0x00000000a0000000ull, 0x00000000f0000000ull, H_UNSUP, 0, "cvt (other)" },         /* 1376-1390 */
    /* b */
    { 0x00000000b0000000ull, 0xc0000000f0000000ull, H_FADD, 0, "add f32" },              /* 1394 */
    { 0x60000000b0000000ull, 0xe0000000f0000000ull, H_FSET, 0, "set f32" },              /* 1396 */
    { 0x80000000b0000000ull, 0xe0000000f0000000ull, H_FMAX, 0, "max f32" },              /* 1398 */
    { 0xa0000000b0000000ull, 0xe0000000f0000000ull, H_FMIN, 0, "min f32" },              /* 1400 */
    { 0xc0000000b0000000ull, 0xe0004000f0000000ull, H_PRE, 0, "presin" },                /* 1402 */
    { 0xc0004000b0000000ull, 0xe0004000f0000000ull, H_PRE, 0, "preex2" },                /* 1403 */
    /* c */
    { 0x00000000c0000000ull, 0xe0000000f0000000ull, H_FMUL, 0, "mul f32" },              /* 1413 */
    { 0x40000000c0000000ull, 0xc0000000f0000000ull, H_UNSUP, 0, "slct" },                /* 1415 */
    { 0x80000000c0000000ull, 0xe0000000f0000000ull, H_UNSUP, 0, "quadop" },              /* 1417 */
    /* d */
    { 0x00000000d0000000ull, 0xe4000000f0000000ull, H_UNSUP, 0, "logop b16" },           /* 1421 */
    { 0x04000000d0000000ull, 0xe4000000f0000000ull, H_LOGOP, 0, "logop b32" },           /* 1422 */
    { 0x20000000d0000000ull, 0x00000000f0000000ull, H_UNSUP, 0, "add $a / ld st l[] g[]" }, /* 1424-1433 */
    /* e */
    { 0x00000000e0000000ull, 0xc0000000f0000000ull, H_FMAD, 0, "mad f32" },              /* 1436 */
    { 0x40000000e0000000ull, 0x00000000f0000000ull, H_UNSUP, 0, "f64" },                 /* 1438-1443 */
    /* f */
    { 0x00000000f0000000ull, 0xf0000000f9000000ull, H_TEX, 0, "texauto" },               /* 1447 */
    { 0x00000000f8000000ull, 0xf0000000f9000000ull, H_TEX, 0, "texauto cube" },          /* 1448 */
    { 0x00000000f1000000ull, 0xf0000000f1000000ull, H_UNSUP, 0, "texfetch" },            /* 1451 */
    { 0x20000000f0000000ull, 0xf0000000f8000000ull, H_TEX, 0, "texbias" },               /* 1454 */
    { 0x20000000f8000000ull, 0xf0000000f8000000ull, H_TEX, 0, "texbias cube" },
    { 0x40000000f0000000ull, 0xf0000000f8000000ull, H_TEX, 0, "texlod" },                /* 1458 */
    { 0x40000000f8000000ull, 0xf0000000f8000000ull, H_TEX, 0, "texlod cube" },
    { 0x60000000f0000000ull, 0xf00f0000f0000000ull, H_UNSUP, 0, "texsize" },             /* 1462 */
    { 0x60010000f8000000ull, 0xf00f0000f8000000ull, H_UNSUP, 0, "texprep" },
    { 0x60020000f0000000ull, 0xf00f0000f8000000ull, H_UNSUP, 0, "texquerylod" },
    { 0x60020000f8000000ull, 0xf00f0000f8000000ull, H_UNSUP, 0, "texquerylod cube" },
    { 0x80000000f0000000ull, 0xf0000000f1000000ull, H_UNSUP, 0, "texcsaa" },
    { 0x80000000f1000000ull, 0xf0000000f9000000ull, H_UNSUP, 0, "texgather" },
    { 0x80000000f9000000ull, 0xf0000000f9000000ull, H_UNSUP, 0, "texgather cube" },
    { 0xc0000000f0000200ull, 0xe0000000f0000600ull, H_UNSUP, 2, "emit" },
    { 0xc0000000f0000400ull, 0xe0000000f0000600ull, H_UNSUP, 2, "restart" },
    { 0xe0000000f0000000ull, 0xe0000004f0000000ull, H_NOP, 0, "nop" },                   /* 1480 */
    { 0xe0000004f0000000ull, 0xe0000004f0000000ull, H_UNSUP, 0, "pmevent" },             /* 1481 */
};

static int fail(struct nv50_sim *s, u32 pc, const char *fmt, const char *a)
{
    char b[200];
    snprintf(b, sizeof b, fmt, a ? a : "");
    snprintf(s->err, sizeof s->err, "word %u: %s", (unsigned)pc, b);
    return -1;
}

static float f_of(u32 b) { float f; memcpy(&f, &b, 4); return f; }
static u32 b_of(float f) { u32 b; memcpy(&b, &f, 4); return b; }

static u32 rd(const struct nv50_sim *s, u32 r) { return r < s->gpr_limit && r < 128 ? s->r[r] : 0u; }
static void wr(struct nv50_sim *s, u32 r, u32 v) { if (r < s->gpr_limit && r < 128) s->r[r] = v; }

void nv50_sim_init(struct nv50_sim *s, int ptype)
{
    memset(s, 0, sizeof *s);
    s->ptype = ptype;
    s->gpr_limit = 128;
    s->max_steps = 1u << 16;
}

/* [isa] "Predicates" table: condition formulas over $c = Z S C O */
static int pred_true(u32 cc, u8 f)
{
    int Z = f & 1, S = (f >> 1) & 1, C = (f >> 2) & 1, O = (f >> 3) & 1;
    switch (cc) {
    case 0x00: return 0;
    case 0x01: return (S & (!Z)) ^ O;
    case 0x02: return Z & (!S);
    case 0x03: return S ^ (Z | O);
    case 0x04: return (!Z) & (!(S ^ O));
    case 0x05: return !Z;
    case 0x06: return !(S ^ O);
    case 0x07: return (!Z) | (!S);
    case 0x08: return Z & S;
    case 0x09: return S ^ O;
    case 0x0a: return Z;
    case 0x0b: return Z | (S ^ O);
    case 0x0c: return (!S) ^ (Z | O);
    case 0x0d: return (!Z) | S;
    case 0x0e: return ((!S) | Z) ^ O;
    case 0x0f: return 1;
    case 0x10: return O;
    case 0x11: return C;
    case 0x12: return (!Z) & C;
    case 0x13: return S;
    case 0x1c: return !S;
    case 0x1d: return Z | (!C);
    case 0x1e: return !C;
    case 0x1f: return !O;
    default: return -1;                 /* 0x14-0x1b: no entry in tabp */
    }
}

/* fset comparison, [g80] tabsetf; ordered conditions are false for NaN,
 * "u" variants true ([isa] predicate descriptions applied to the compare) */
static int fcmp(u32 cc, float a, float b)
{
    int un = (a != a) || (b != b);
    int lt = !un && a < b, eq = !un && a == b, gt = !un && a > b;
    switch (cc & 15) {
    case 0x0: return 0;
    case 0x1: return lt;
    case 0x2: return eq;
    case 0x3: return lt || eq;
    case 0x4: return gt;
    case 0x5: return lt || gt;
    case 0x6: return gt || eq;
    case 0x7: return !un;
    case 0x8: return un;
    case 0x9: return un || lt;
    case 0xa: return un || eq;
    case 0xb: return un || lt || eq;
    case 0xc: return un || gt;
    case 0xd: return un || lt || gt;
    case 0xe: return un || gt || eq;
    default:  return 1;
    }
}

/* Saturate. ASSUMPTION: add.sat / mad.sat flush NaN to +0 - the PTX ISA
 * definition of .sat on add/mul/mad ("NaN results are flushed to +0.0f",
 * as remembered; PTX maps these to the hardware modifier). cvt.sat and
 * ex2.sat leave NaN unchanged: g80.c section 2, "cvt.sat to f32 doesn't
 * convert NaNs to 0. max.f32 with 0 to finish it off" (said for cvt only;
 * assumed for ex2, which the backend does not saturate). */
static float satf(float x)
{
    /* ASSUMPTION: -0 saturates to +0 (clamp written as x > 0 ? min(x, 1) : +0) */
    if (x != x) return x;
    return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f;
}
static float satf_flush(float x)
{
    if (x != x) return 0.0f;
    return satf(x);
}

/* fmin/fmax: "If one operand is NaN, DST is set to the non-NaN operand"
 * (float.rst). ASSUMPTION: for equal operands (+0 / -0) the first one is
 * returned (glibc fminf/fmaxf do the same; the hardware is undocumented). */
static float fminx(float a, float b) { if (a != a) return b; if (b != b) return a; return a <= b ? a : b; }
static float fmaxx(float a, float b) { if (a != a) return b; if (b != b) return a; return a >= b ? a : b; }

/* SFU error model (sim.h). Worst-case bounds from the PTX ISA manual's
 * descriptions of the .approx.f32 instructions (rcp: 1 ulp, rsqrt:
 * relative 2^-22.9, ex2: relative 2^-22.5, lg2: absolute 2^-22.6,
 * sin/cos: absolute 2^-20.9), as remembered - the manual is not in ref/.
 * These are the PTX-level guarantees for the Tesla SFU instructions,
 * unverified on hardware. */
static float rel_err(const struct nv50_sim *s, float v, double e)
{
    if (!s->sfu_err || v != v || isinf(v)) return v;
    return (float)((double)v * (1.0 + (double)s->sfu_err * e));
}
static float abs_err(const struct nv50_sim *s, float v, double e)
{
    if (!s->sfu_err || v != v || isinf(v)) return v;
    return (float)((double)v + (double)s->sfu_err * e);
}

/* preex2 output format, g80.c comment at line 1404: "0-0x3fffffff: 7.23
 * fixed-point number, 0x40000000: +nan, 0x40800000: +infinity, flip bit
 * 0x80000000 in any of the above for negative numbers". */
static u32 pre_encode(float x)
{
    u32 sign = (b_of(x) & 0x80000000u);
    double m = fabs((double)x);
    if (x != x) return 0x40000000u;
    /* ASSUMPTION: magnitudes >= 128 (not representable in 7.23) encode as
     * infinity; ex2 of them overflows / underflows anyway. Truncation to
     * the fixed-point grid is also assumed. */
    if (m >= 128.0) return sign | 0x40800000u;
    return sign | (u32)(m * 8388608.0);
}

static int pre_decode(u32 v, double *out, int *inf, int *nan)
{
    u32 mag = v & 0x7fffffffu;
    int neg = (v >> 31) & 1;
    *inf = 0; *nan = 0;
    if (mag == 0x40000000u) { *nan = 1; return 0; }
    if (mag == 0x40800000u) { *inf = neg ? -1 : 1; return 0; }
    if (mag > 0x3fffffffu) return -1;
    *out = (neg ? -1.0 : 1.0) * (double)mag / 8388608.0;
    return 0;
}

static const double PI_2 = 1.57079632679489661923;

/* source operand decoders, g80.c helper tables */

/* lsw (tablsw, line 829): word 0 bits 23-24 and word 1 bit 21 */
static int src_lsw(struct nv50_sim *s, ull insn, u32 pc, u32 *v)
{
    u32 t = BF(23, 2), sh = BF(0x35, 1);
    if (t == 3) return fail(s, pc, "lsw: p[] operand (geometry only)%s", NULL);
    if (!sh) { *v = rd(s, BF(9, 7)); return 0; }
    /* tabrealls (line 622): VP|GP: LATTR = a[] { {9,7}, factor 4 }; the s[]
     * entries are CP only; nothing matches for FP */
    if (s->ptype != NV50_SIM_VP) return fail(s, pc, "lsw: a[]/s[] operand outside a vertex program%s", NULL);
    if (BF(9, 7) >= 128) return fail(s, pc, "a[] offset%s", NULL);
    *v = s->attr[BF(9, 7)];
    return 0;
}

/* lc2w (tablc2w, line 854), for VP/GP/FP */
static int src_lc2w(struct nv50_sim *s, ull insn, u32 pc, u32 *v)
{
    u32 t = BF(23, 2);
    if (t == 0 || t == 2) { *v = rd(s, BF(0x10, 7)); return 0; }
    return fail(s, pc, "lc2w: c[] operand in source 2 (not used by the backend)%s", NULL);
}

/* lc3w (tablc3w, line 880): bits 23-24 = 00 or 01 -> LSRC3 */
static int src_lc3w(struct nv50_sim *s, ull insn, u32 pc, u32 *v)
{
    u32 t = BF(23, 2);
    if (t == 0 || t == 1) { *v = rd(s, BF(0x2e, 7)); return 0; }
    return fail(s, pc, "lc3w: c[] operand in source 3 (not used by the backend)%s", NULL);
}

/* LLDST (tablldst, line 893) */
static int dst_lldst(struct nv50_sim *s, ull insn, u32 pc, u32 v)
{
    u32 d = BF(2, 7);
    if (!BF(0x23, 1)) { wr(s, d, v); return 0; }
    if (d == 127) return 0;                               /* DISCARD */
    if (s->ptype != NV50_SIM_VP) return fail(s, pc, "o[] destination outside a vertex program%s", NULL);
    s->out[d] = v;                                        /* OUT32: offset field * 4 */
    s->out_written[d] = 1;
    return 0;
}

/* MCDST: $c write enable bit 0x26, register cdst_bf {0x24,2}. Only set
 * writes $c in the backend. */
static int no_cdst(struct nv50_sim *s, ull insn, u32 pc)
{
    if (BF(0x26, 1)) return fail(s, pc, "$c output on an instruction the simulator does not model flags for%s", NULL);
    return 0;
}

static void sample(const struct sh_texture *t, const float *crd, u32 n, float res[4])
{
    float c[3];
    c[0] = crd[0]; c[1] = n > 1 ? crd[1] : 0.0f; c[2] = n > 2 ? crd[2] : 0.0f;
    sh_tex_sample(t, c, res);
}

int nv50_sim_exec(struct nv50_sim *s, const u32 *code, u32 nwords)
{
    u32 pc = 0;
    s->a[0] = 0;
    while (1) {
        ull insn;
        u32 w0, w1, i, n, exit_after = 0;
        const struct ent *e = NULL;
        if (pc >= nwords) return fail(s, pc, "ran off the end of the program (no exit)%s", NULL);
        if (++s->steps > s->max_steps) return fail(s, pc, "step limit%s", NULL);
        w0 = code[pc];
        if ((w0 & 1u) == 0) return fail(s, pc, "short instruction (backend emits long forms only)%s", NULL);
        if (pc + 1 >= nwords) return fail(s, pc, "truncated long instruction%s", NULL);
        if (pc & 1) return fail(s, pc, "long instruction at an odd word (UNALIGNED_LONG_INSTRUCTION)%s", NULL);
        w1 = code[pc + 1];
        insn = (ull)w0 | ((ull)w1 << 32);

        /* tabroot (line 1544) */
        if ((w0 & 3u) == 3u) {
            /* long control, tabc (line 1525): opcode word 0 bits 28-31 */
            u32 op = w0 >> 28, cc = BF(0x27, 5);
            int p = pred_true(cc, s->c[BF(0x2c, 2)]);
            if (p < 0) return fail(s, pc, "invalid predicate%s", NULL);
            if (op == 0) {                               /* discard, FP only */
                if (s->ptype != NV50_SIM_FP) return fail(s, pc, "discard outside a fragment program%s", NULL);
                if (w0 & 0x0ffffffcu) return fail(s, pc, "discard with unexpected bits%s", NULL);
                if (p) { s->discarded = 1; return 0; }   /* the thread is dead */
                pc += 2;
                continue;
            }
            return fail(s, pc, "control instruction not modelled%s", NULL);
        }
        if ((w1 & 3u) == 3u) {
            /* long immediate, tabi (line 778) via tabroot entry
             * { 0x0000000300000001, 0x0000000300000003, OP8B, T(i) }: no
             * predicate */
            if ((w0 & 0xf0008000u) == 0x10008000u) {
                u32 imm = BF(0x10, 6) | (BF(0x22, 26) << 6);   /* immbf { 0x10,6, 0x22,26 } */
                if (w1 & 0x10000000u) return fail(s, pc, "immediate: bit 0x3c set%s", NULL);
                wr(s, BF(2, 7), imm);                          /* LDST */
                pc += 2;
                continue;
            }
            return fail(s, pc, "long immediate instruction not modelled%s", NULL);
        }
        if ((w1 & 3u) == 2u) return fail(s, pc, "join not modelled%s", NULL);
        if ((w1 & 3u) == 1u) exit_after = 1;

        for (i = 0; i < sizeof tabl / sizeof tabl[0]; i++) {
            if ((insn & tabl[i].mask) != tabl[i].val) continue;
            if (tabl[i].ptype && !(tabl[i].ptype & (u32)s->ptype)) continue;
            e = &tabl[i];
            break;
        }
        if (!e) return fail(s, pc, "unknown instruction%s", NULL);
        if (e->h == H_UNSUP) return fail(s, pc, "instruction '%s' not modelled", e->name);

        /* predicate, tabp (line 1493) */
        {
            int p = pred_true(BF(0x27, 5), s->c[BF(0x2c, 2)]);
            if (p < 0) return fail(s, pc, "invalid predicate%s", NULL);
            if (!p) {
                /* ASSUMPTION: an exit attached to a skipped instruction is
                 * also skipped (the backend never emits that combination) */
                pc += 2;
                continue;
            }
        }
        switch (e->h) {
        case H_STO: {
            /* st b32 FOUT32 LSRC3: fomem32 { {9,14} words, lareg } */
            u32 a = s->a[BF(0x1a, 2) | (BF(0x22, 1) << 2)] & 0xffffu;
            u32 addr = (a + BF(9, 14) * 4) & 0xffffu;
            if (s->ptype != NV50_SIM_VP) return fail(s, pc, "st o[] outside a vertex program%s", NULL);
            if (addr / 4 >= 128) return fail(s, pc, "o[] address%s", NULL);
            s->out[addr / 4] = rd(s, BF(0x2e, 7));
            s->out_written[addr / 4] = 1;
            break;
        }
        case H_ARL: {
            /* shl ADST (adst_bf {2,3}) lsw HSHCNT ({0x10,4}) */
            u32 v, ad = BF(2, 3);
            if (src_lsw(s, insn, pc, &v)) return -1;
            if (ad == 0) break;                          /* $a0 is zero */
            if (ad > 4) return fail(s, pc, "shl to $a5..$a7%s", NULL);
            s->a[ad] = (v << BF(0x10, 4)) & 0xffffu;     /* 16-bit address registers */
            break;
        }
        case H_MOV: {
            /* lane, mov, lsfu (0x39), b32, LLDST, lsw */
            u32 v;
            if (BF(0x2e, 4) != 0xf) return fail(s, pc, "mov with a partial lane mask%s", NULL);
            if (BF(0x39, 1)) return fail(s, pc, "mov sfu not modelled%s", NULL);
            if (src_lsw(s, insn, pc, &v)) return -1;
            if (dst_lldst(s, insn, pc, v)) return -1;
            break;
        }
        case H_LDC: {
            /* ld csldreg (0x3a: 1 = LLDST) fcon (tabfcon line 1164) */
            u32 a, addr, space, off, v = 0;
            if (!BF(0x3a, 1)) return fail(s, pc, "ld c[] to a 16-bit register%s", NULL);
            if (BF(0x2e, 2) != 3 || BF(25, 1)) return fail(s, pc, "ld c[]: only b32 without postincrement is modelled%s", NULL);
            if (no_cdst(s, insn, pc)) return -1;
            space = BF(0x36, 4);                         /* lcmem_idx */
            off = BF(9, 14) * 4;                         /* fmem32_imm */
            a = s->a[BF(0x1a, 2) | (BF(0x22, 1) << 2)] & 0xffffu;
            /* 16-bit address arithmetic ([isa] "c0[]-c15[]: 16-bit
             * byte-oriented addressing"). ASSUMPTION: reads at or beyond
             * the bound size return 0 (D3D10 rule; not documented). */
            addr = (a + off) & 0xffffu;
            if (addr & 3u) return fail(s, pc, "unaligned c[] read%s", NULL);
            if (s->cb[space] && addr + 4 <= s->cb_bytes[space]) v = b_of(s->cb[space][addr / 4]);
            if (dst_lldst(s, insn, pc, v)) return -1;
            break;
        }
        case H_SHR: {
            /* shr lm2us32 (0x3b) MCDST LLDST lsw shcnt (0x34 -> SHCNT {0x10,7}) */
            u32 v, cnt;
            if (no_cdst(s, insn, pc)) return -1;
            if (src_lsw(s, insn, pc, &v)) return -1;
            if (BF(0x34, 1)) cnt = BF(0x10, 7);
            else if (src_lc2w(s, insn, pc, &cnt)) return -1;
            cnt &= 0x7fu;
            if (BF(0x3b, 1)) v = cnt >= 32 ? (u32)((s32)v >> 31) : (u32)((s32)v >> cnt);
            else v = cnt >= 32 ? 0u : v >> cnt;
            if (dst_lldst(s, insn, pc, v)) return -1;
            break;
        }
        case H_INTERP: {
            /* interp LDST LVAR (vmem { {0x10,8} words, lareg }); mode word 1 bits 16-18 */
            u32 mode = BF(0x30, 3), a, addr;
            float v;
            if (BF(0x23, 1)) return fail(s, pc, "interp with the destination type bit%s", NULL);
            a = s->a[BF(0x1a, 2) | (BF(0x22, 1) << 2)] & 0xffffu;
            addr = (a + BF(0x10, 8) * 4) & 0xffffu;
            if (addr / 4 >= 256) return fail(s, pc, "v[] address%s", NULL);
            v = s->vary[addr / 4];
            if (mode == 2 || mode == 3) {
                /* perspective: the interpolated value times src (m1neg,
                 * LSRC). Model from Mesa's use: OP_PINTERP with src1 =
                 * rcp(interp(position.w)). */
                float m = f_of(rd(s, BF(9, 7)));
                if (BF(0x3a, 1)) m = -m;
                v = v * m;
            } else if (BF(9, 7) || BF(0x3a, 1)) {
                return fail(s, pc, "interp: source bits set without perspective mode%s", NULL);
            }
            wr(s, BF(2, 7), b_of(v));
            break;
        }
        case H_SFU: {
            u32 sub = BF(0x3d, 3), x = rd(s, BF(9, 7));
            float f = f_of(x), r = 0.0f;
            double pv;
            int inf, nan;
            if (sub == 0 || sub == 2 || sub == 3) {          /* lfm1: neg 0x3a, abs 0x34 */
                if (BF(0x34, 1)) f = fabsf(f);
                if (BF(0x3a, 1)) f = -f;
            } else if (BF(0x3a, 1) || BF(0x34, 1)) {
                return fail(s, pc, "sin/cos/ex2 with source modifiers%s", NULL);
            }
            if (sub != 6 && BF(0x3b, 1)) return fail(s, pc, "sat on an SFU op other than ex2%s", NULL);
            switch (sub) {
            case 0: r = rel_err(s, 1.0f / f, ldexp(1.0, -23)); break;
            case 2: r = rel_err(s, 1.0f / sqrtf(f), pow(2.0, -22.9)); break;
            case 3: r = abs_err(s, log2f(f), pow(2.0, -22.6)); break;
            case 4: case 5:
                if (pre_decode(x, &pv, &inf, &nan)) return fail(s, pc, "sin/cos operand is not a presin result%s", NULL);
                if (nan || inf) r = NAN;
                else r = abs_err(s, (float)(sub == 4 ? sin(pv * PI_2) : cos(pv * PI_2)), pow(2.0, -20.9));
                break;
            case 6:
                if (pre_decode(x, &pv, &inf, &nan)) return fail(s, pc, "ex2 operand is not a preex2 result%s", NULL);
                if (nan) r = NAN;
                else if (inf) r = inf > 0 ? INFINITY : 0.0f;
                else r = rel_err(s, (float)exp2(pv), pow(2.0, -22.5));
                if (BF(0x3b, 1)) r = satf(r);
                break;
            default:
                return fail(s, pc, "SFU sub-opcode%s", NULL);
            }
            if (getenv("NV50_SIM_TRACE"))
                printf("sim: word %u sfu %u in 0x%08x (%g) -> %g\n", (unsigned)pc, (unsigned)sub, (unsigned)x, (double)f, (double)r);
            if (dst_lldst(s, insn, pc, b_of(r))) return -1;
            break;
        }
        case H_PRE: {
            float f = f_of(rd(s, BF(9, 7)));
            u32 r;
            if (BF(23, 2) || BF(0x35, 1)) return fail(s, pc, "pre-op with a memory source%s", NULL);
            if (BF(0x34, 1)) f = fabsf(f);
            if (BF(0x3a, 1)) f = -f;
            if (BF(0x2e, 1)) r = pre_encode(f);           /* preex2 */
            else {
                /* presin: "divides by pi/2, mods with 4 [or with 2*pi,
                 * pre-div], then does preex2" (g80.c line 1410) */
                double q = fmod(fabs((double)f) / PI_2, 4.0);
                if (f != f || isinf(f)) r = 0x40000000u;
                else r = pre_encode((float)(f < 0 ? -q : q));
            }
            if (dst_lldst(s, insn, pc, r)) return -1;
            break;
        }
        case H_CVT_F2F: case H_CVT_F2F_INT: case H_CVT_F2I: case H_CVT_I2F: {
            /* cvtmod: o0neg (0x3d), s36abs (0x34); s35sat (0x33); rounding
             * word 1 bits 17-18 (tabcvtrnd / tabcvtrint); order "abs, neg,
             * convert+round, sat" (g80.c section 2) */
            u32 v, rnd = BF(0x31, 2), out = 0;
            int neg = (int)BF(0x3d, 1), ab = (int)BF(0x34, 1), sat = (int)BF(0x33, 1);
            if (no_cdst(s, insn, pc)) return -1;
            if (src_lsw(s, insn, pc, &v)) return -1;
            if (e->h == H_CVT_I2F) {
                u32 st = BF(0x2e, 3);                     /* tabcvtiisrc */
                double d;
                if (st == 1) d = (double)v;               /* u32 */
                else if (st == 5) d = (double)(s32)v;     /* s32 */
                else return fail(s, pc, "cvt from a 16/8-bit integer%s", NULL);
                if (ab) d = fabs(d);
                if (neg) d = -d;
                if (rnd) return fail(s, pc, "cvt int->f32 with a directed rounding mode%s", NULL);
                out = b_of((float)d);
                if (sat) out = b_of(satf(f_of(out)));
            } else {
                float f = f_of(v);
                if (ab) f = fabsf(f);
                if (neg) f = -f;
                if (e->h == H_CVT_F2F) {
                    if (rnd) return fail(s, pc, "cvt f32 f32 with rounding bits%s", NULL);
                    if (sat) f = satf(f);
                    out = b_of(f);
                } else if (e->h == H_CVT_F2F_INT) {
                    f = rnd == 0 ? nearbyintf(f) : rnd == 1 ? floorf(f) : rnd == 2 ? ceilf(f) : truncf(f);
                    if (sat) f = satf(f);
                    out = b_of(f);
                } else {
                    double d = rnd == 0 ? nearbyint((double)f) : rnd == 1 ? floor((double)f) : rnd == 2 ? ceil((double)f) : trunc((double)f);
                    if (sat) return fail(s, pc, "cvt s32 sat%s", NULL);
                    /* "cvt to integer types always saturates" (g80.c
                     * section 2). ASSUMPTION: NaN converts to 0. */
                    if (d != d) d = 0.0;
                    if (d > 2147483647.0) d = 2147483647.0;
                    if (d < -2147483648.0) d = -2147483648.0;
                    out = (u32)(s32)d;
                }
            }
            if (dst_lldst(s, insn, pc, out)) return -1;
            break;
        }
        case H_FADD: {
            /* add o0sat af32r f32 MCDST LLDST m1neg lsw m2neg lc3w */
            u32 x, y;
            float a, b, r;
            if (no_cdst(s, insn, pc)) return -1;
            if (BF(0x10, 2) != 0) return fail(s, pc, "add with round-toward-zero%s", NULL);
            if (src_lsw(s, insn, pc, &x) || src_lc3w(s, insn, pc, &y)) return -1;
            a = f_of(x); b = f_of(y);
            if (BF(0x3a, 1)) a = -a;
            if (BF(0x3b, 1)) b = -b;
            r = a + b;
            if (BF(0x3d, 1)) r = satf_flush(r);
            if (dst_lldst(s, insn, pc, b_of(r))) return -1;
            break;
        }
        case H_FMUL: {
            /* mul s36satg200 (G200 only: not decoded on G84..) mf32r m1neg lsw m2neg lc2w */
            u32 x, y;
            float a, b;
            if (no_cdst(s, insn, pc)) return -1;
            if (BF(0x34, 1)) return fail(s, pc, "mul sat exists only from G200 (F_SM12)%s", NULL);
            if (BF(0x2e, 2) != 0) return fail(s, pc, "mul with round-toward-zero%s", NULL);
            if (src_lsw(s, insn, pc, &x) || src_lc2w(s, insn, pc, &y)) return -1;
            a = f_of(x); b = f_of(y);
            if (BF(0x3a, 1)) a = -a;
            if (BF(0x3b, 1)) b = -b;
            if (dst_lldst(s, insn, pc, b_of(a * b))) return -1;
            break;
        }
        case H_FMAD: {
            /* add o0sat f32 MCDST LLDST m1neg (mul lsw lc2w) m2neg lc3w:
             * "multiply, round, add, round" (g80.c line 1436) */
            u32 x, y, z;
            float p, c, r;
            if (no_cdst(s, insn, pc)) return -1;
            if (src_lsw(s, insn, pc, &x) || src_lc2w(s, insn, pc, &y) || src_lc3w(s, insn, pc, &z)) return -1;
            p = f_of(x) * f_of(y);
            if (BF(0x3a, 1)) p = -p;
            c = f_of(z);
            if (BF(0x3b, 1)) c = -c;
            r = p + c;
            if (BF(0x3d, 1)) r = satf_flush(r);
            if (dst_lldst(s, insn, pc, b_of(r))) return -1;
            break;
        }
        case H_FMAX: case H_FMIN: case H_FSET: {
            /* lfm1 (m1neg 0x3a, s36abs 0x34) lsw lfm2 (m2neg 0x3b, s35abs 0x33) lc2w */
            u32 x, y;
            float a, b;
            if (src_lsw(s, insn, pc, &x) || src_lc2w(s, insn, pc, &y)) return -1;
            a = f_of(x); b = f_of(y);
            if (BF(0x34, 1)) a = fabsf(a);
            if (BF(0x3a, 1)) a = -a;
            if (BF(0x33, 1)) b = fabsf(b);
            if (BF(0x3b, 1)) b = -b;
            if (e->h == H_FSET) {
                u32 r = fcmp(BF(0x2e, 4), a, b) ? 0xffffffffu : 0u;   /* tabsetf */
                if (BF(0x26, 1)) {
                    /* "if used, CDST.SZ are set according to DST" (float.rst).
                     * ASSUMPTION: as for integer results (Z = DST == 0, S =
                     * DST bit 31), which is what Mesa relies on when it
                     * predicates movs on CC_NE / CC_EQ after a set to flags
                     * (NV50LoweringPreSSA::handleSLCT). */
                    s->c[BF(0x24, 2)] = (u8)((r == 0 ? 1 : 0) | ((r >> 31) << 1));
                }
                if (dst_lldst(s, insn, pc, r)) return -1;
            } else {
                if (no_cdst(s, insn, pc)) return -1;
                if (dst_lldst(s, insn, pc, b_of(e->h == H_FMAX ? fmaxx(a, b) : fminx(a, b)))) return -1;
            }
            break;
        }
        case H_LOGOP: {
            /* logop (tablogop 0x2e,2) b32 MCDST LLDST s32not lsw s33not lc2w */
            u32 x, y, r;
            if (no_cdst(s, insn, pc)) return -1;
            if (src_lsw(s, insn, pc, &x) || src_lc2w(s, insn, pc, &y)) return -1;
            if (BF(0x30, 1)) x = ~x;
            if (BF(0x31, 1)) y = ~y;
            switch (BF(0x2e, 2)) {
            case 0: r = x & y; break;
            case 1: r = x | y; break;
            case 2: r = x ^ y; break;
            default: return fail(s, pc, "logop mov2%s", NULL);
            }
            if (dst_lldst(s, insn, pc, r)) return -1;
            break;
        }
        case H_TEX: {
            /* LTDST: base {2,7}, mask { 0x19,2, 0x2e,2 }; TEX {9,8}; SAMP
             * {0x11,5}; LTSRC count { 0x16,2 } + 1 from the same base;
             * cube = word 0 bit 27; texbias / texlod: word 1 bits 29-31 = 1 / 2 */
            u32 base = BF(2, 7), mask = BF(0x19, 2) | (BF(0x2e, 2) << 2), unit = BF(9, 8);
            u32 argc = BF(0x16, 2) + 1, kind = BF(0x3d, 3), cube = BF(27, 1), ncoord, k, j;
            float crd[4], res[4];
            const struct sh_texture *t;
            if (s->ptype != NV50_SIM_FP) return fail(s, pc, "implicit-LOD texture outside a fragment program%s", NULL);
            if (!cube && (BF(0x30, 4) || BF(0x34, 4) || BF(0x38, 4))) return fail(s, pc, "texel offsets not modelled%s", NULL);
            if (BF(0x11, 5) != unit) return fail(s, pc, "sampler index differs from texture index (HAL contract: TIC = TSC = stage)%s", NULL);
            if (unit >= 32) return fail(s, pc, "texture unit%s", NULL);
            t = s->tex[unit];
            ncoord = !t ? (cube ? 3u : 2u) : (t->target == IR_TEX_CUBE || t->target == IR_TEX_3D) ? 3u : 2u;
            if (t && ((t->target == IR_TEX_CUBE) != (cube != 0))) return fail(s, pc, "cube flag does not match the bound texture%s", NULL);
            if (argc != ncoord + (kind == 1 || kind == 2 ? 1u : 0u)) return fail(s, pc, "texture argument count does not match the target%s", NULL);
            for (k = 0; k < argc; k++) crd[k] = f_of(rd(s, base + k));
            if (getenv("NV50_SIM_TRACE"))
                printf("sim: tex unit %u argc %u coords %g %g %g %g\n", (unsigned)unit, (unsigned)argc,
                       (double)crd[0], (double)crd[1], (double)(argc > 2 ? crd[2] : 0.0f), (double)(argc > 3 ? crd[3] : 0.0f));
            if (cube) {
                /* ASSUMPTION: the hardware wants the major axis at +-1 (Mesa
                 * normalises before texauto cube); a direction is scale
                 * invariant for the software sampler, so check it here. */
                float m = fmaxx(fabsf(crd[0]), fmaxx(fabsf(crd[1]), fabsf(crd[2])));
                if (isfinite(m) && m != 0.0f && fabsf(m - 1.0f) > 1e-5f) return fail(s, pc, "cube coordinates not normalised to the major axis%s", NULL);
            }
            sample(t, crd, ncoord, res);
            for (k = 0, j = 0; k < 4; k++) if (mask & (1u << k)) wr(s, base + j++, b_of(res[k]));
            break;
        }
        case H_NOP:
            break;
        default:
            return fail(s, pc, "internal: handler%s", NULL);
        }
        n = 2;
        pc += n;
        if (exit_after) return 0;
    }
}

/* ------------------------------------------------------------ harness */

int nv50_sim_run_program(const struct sh_program *p, struct nv50_sim_io *io, char *err, size_t errlen)
{
    struct nv50_sim *s;
    const struct sh_nv50_info *info = &p->nv50;
    static float ucb[4096][4], acb[16][4];
    u32 k, c, n;
    int r;
    s = (struct nv50_sim *)malloc(sizeof *s);
    if (!s) { snprintf(err, errlen, "out of memory"); return -1; }
    nv50_sim_init(s, p->stage == SH_STAGE_VERTEX ? NV50_SIM_VP : NV50_SIM_FP);
    s->gpr_limit = info->gpr_count;
    s->sfu_err = io->sfu_err;
    /* poison registers: programs must not read what they did not write */
    for (k = 0; k < 128; k++) s->r[k] = 0x7fc0dead;

    /* constants per the README contract */
    sh_nv50_build_user_cb(p, io->consts, io->nconst, ucb, info->user_cb_vec4);
    s->cb[info->cb_user] = &ucb[0][0];
    s->cb_bytes[info->cb_user] = info->user_cb_vec4 * 16;
    sh_nv50_build_aux_cb(p, (const float (*)[4])io->bumpenv, acb, 16);
    s->cb[info->cb_aux] = &acb[0][0];
    s->cb_bytes[info->cb_aux] = 16 * 16;
    for (k = 0; k < 16; k++) s->tex[k] = io->tex[k];

    if (p->stage == SH_STAGE_VERTEX) {
        /* a[]: enabled components of attributes 0..15 packed in order
         * (VP_ATTR_EN), the hardware vertex fetch layout Mesa assumes */
        u32 word = 0, attr;
        for (attr = 0; attr < 16; attr++) {
            u32 en = (info->vp_attr_en[attr / 8] >> ((attr % 8) * 4)) & 15u;
            const float *val = NULL;
            for (k = 0; k < info->ninput; k++) if (info->in[k].hw == attr) val = io->inputs[info->in[k].ir_slot];
            for (c = 0; c < 4; c++) {
                if (!(en & (1u << c))) continue;
                s->attr[word] = val ? b_of(val[c]) : 0u;
                for (k = 0; k < info->ninput; k++)
                    if (info->in[k].hw == attr && (info->in[k].mask & (1u << c)) && info->in[k].slot[c] != word) {
                        snprintf(err, errlen, "metadata: input slot of attribute %u.%c is not its packed position", (unsigned)attr, "xyzw"[c]);
                        free(s);
                        return -1;
                    }
                word++;
            }
        }
    } else {
        /* v[]: the position components selected by UMASK first (only w),
         * then the inputs in order, enabled components packed */
        float w = io->w != 0.0f ? io->w : 2.0f;
        u32 slot = 0;
        if (!(info->fp_interp & 0x08000000u)) { snprintf(err, errlen, "FP_INTERPOLANT_CTRL without position.w"); free(s); return -1; }
        s->vary[slot++] = 1.0f / w;
        for (k = 0; k < info->ninput; k++) {
            const struct sh_nv50_varying *v = &info->in[k];
            for (c = 0; c < 4; c++) {
                float x;
                if (!(v->mask & (1u << c))) continue;
                if (v->slot[c] != slot) { snprintf(err, errlen, "metadata: interpolant order"); free(s); return -1; }
                x = io->inputs[v->ir_slot][c];
                s->vary[slot++] = (v->flat || v->linear) ? x : x / w;
            }
        }
        if ((info->fp_interp & 0xff) != slot - 1) { snprintf(err, errlen, "FP_INTERPOLANT_CTRL COUNT %u, layout has %u", (unsigned)(info->fp_interp & 0xff), (unsigned)(slot - 1)); free(s); return -1; }
    }

    r = nv50_sim_exec(s, p->code, p->code_words);
    io->steps = s->steps;
    io->discarded = s->discarded;
    memset(io->written, 0, sizeof io->written);
    if (r) { snprintf(err, errlen, "%s", s->err); free(s); return -1; }
    if (!s->discarded) {
        for (k = 0; k < info->noutput; k++) {
            const struct sh_nv50_varying *v = &info->out[k];
            for (c = 0; c < 4; c++) {
                u32 bits;
                if (!(v->mask & (1u << c)) || v->slot[c] == SH_NV50_SLOT_NONE) continue;
                n = v->slot[c];
                if (p->stage == SH_STAGE_VERTEX) {
                    if (n >= info->vp_result_count || !s->out_written[n]) continue;
                    bits = s->out[n];
                } else {
                    if (n >= info->fp_result_count) continue;
                    bits = rd(s, n);
                }
                io->outputs[v->ir_slot][c] = f_of(bits);
                io->written[v->ir_slot] |= (u8)(1u << c);
            }
        }
    }
    free(s);
    return 0;
}
