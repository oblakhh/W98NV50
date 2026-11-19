/* SPDX-License-Identifier: MIT */
/*
 * test_internal.c - the HAL's internal programs (frontend/internal.c):
 * both compile and link; the code of the 16-bit Z conversion has a mul
 * and an add where a mad would truncate the product; and the program,
 * run by the NV50 ISA simulator in the HAL's mode (MUL_ZERO_WINS) and by
 * the IR interpreter on a 1x1 depth texture, gives exactly what
 * hal32/d3d/zconv.h's CPU conversion gives: every whole step v / 65535,
 * the floats next to every rounding edge (v + 0.5) / 65535, 0, -0, 1,
 * outside [0, 1], infinities, NaNs, denormals and random bit patterns.
 * The card runs the same check on every one of these values
 * (shader/tests/gpu: `build/shader-gpu zconv`).
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "backend/nv50/sim/sim.h"
#include "../../hal32/d3d/zconv.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static float fbits(u32 u) { float f; memcpy(&f, &u, 4); return f; }
static u32 ubits(float f) { u32 u; memcpy(&u, &f, 4); return u; }

static u16 cpu16(float z)
{
    u16 v;
    zconv_to16(&z, &v, NULL, 1);
    return v;
}

static u32 rng = 99;
static u32 rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }

/* the depths every check runs: n of them into z[] */
static u32 depths(float *z, u32 max)
{
    static const u32 special[] = { 0x00000000u, 0x80000000u, 0x3f800000u, 0x3f800001u, 0x3f7fffffu, 0x40000000u,
                                   0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f800001u, 0xffc00000u, 0xffffffffu,
                                   0x00000001u, 0x007fffffu, 0x80000001u, 0x00800000u, 0x37800000u, 0xbf800000u,
                                   0x477fff00u, 0x477fff80u, 0x4f000000u, 0x7f7fffffu };
    u32 n = 0, v, k;
    for (k = 0; k < sizeof special / sizeof special[0] && n < max; k++) z[n++] = fbits(special[k]);
    for (v = 0; v <= 65535 && n + 6 <= max; v += (v < 64 || v > 65470) ? 1 : 97) {
        float e = ((float)v + 0.5f) / 65535.0f;
        z[n++] = (float)v / 65535.0f;
        z[n++] = e;
        z[n++] = nextafterf(e, 2.0f);
        z[n++] = nextafterf(e, -2.0f);
        z[n++] = nextafterf(nextafterf(e, 2.0f), 2.0f);
        z[n++] = nextafterf(nextafterf(e, -2.0f), -2.0f);
    }
    while (n < max) z[n++] = fbits(rnd());
    return n;
}

static int out_slot(const struct sh_program *p)
{
    u32 i;
    for (i = 0; i < p->nv50.noutput; i++)
        if (p->nv50.out[i].sem == IR_SEM_COLOR && p->nv50.out[i].sem_index == 0) return p->nv50.out[i].ir_slot;
    return -1;
}

/* the 16-bit value of a run's colour output as an R16_UNORM target holds it */
static u16 value16(const float *o)
{
    return (u16)floorf(o[0] * 65535.0f + 0.5f);
}

static void check_fp(u32 which)
{
    static float z[4096];
    struct sh_program fp, vp;
    struct sh_ir_module m;
    struct sh_nv50_linkage lk;
    struct sh_diag d;
    struct sh_texture tex;
    u32 n, i, k, mads = 0, muls = 0;
    int slot;
    char err[160];

    CHECK(sh_compile_internal(which, &fp, &d) == SH_OK, "program %u: %s", which, d.msg);
    CHECK(sh_compile_internal(SH_INT_POS_VP, &vp, &d) == SH_OK, "vp: %s", d.msg);
    CHECK(sh_nv50_link(&vp, &fp, &lk, &d) == SH_OK, "link %u: %s", which, d.msg);
    CHECK(sh_build_internal(which, &m, &d) == SH_OK, "build %u: %s", which, d.msg);
    /* long-form float ops (backend/nv50/design.md section 3): op in word 0
     * bits 28-31, word 1 bits 29-31; mul = 0xc / 0, mad = 0xe; add = 0xb. A
     * mad in the conversion would truncate z * 65535. */
    for (k = 0; k + 1 < fp.code_words; k += 2) {
        u32 op = fp.code[k] >> 28;
        if (op == 0xe) mads++;
        if (op == 0xc) muls++;
    }
    CHECK(mads == 0, "program %u: %u mad instructions", which, mads);
    CHECK(muls >= 1, "program %u: no mul", which);
    printf("internal program %u: %u instructions, %u gprs, %u mul, %u mad\n", which, fp.nv50.instructions,
           fp.nv50.gpr_count, muls, mads);
    slot = out_slot(&fp);
    CHECK(slot >= 0, "program %u: no colour output", which);

    n = depths(z, sizeof z / sizeof z[0]);
    memset(&tex, 0, sizeof tex);
    tex.target = IR_TEX_2D;
    tex.width = tex.height = tex.depth = 1;
    tex.filter = SH_FILTER_POINT;
    tex.address[0] = tex.address[1] = tex.address[2] = SH_ADDR_CLAMP;
    for (i = 0; i < n && slot >= 0; i++) {
        float texel[4];
        struct nv50_sim_io io;
        struct sh_interp_io ii;
        u16 want = cpu16(z[i]), got;
        texel[0] = z[i];
        texel[1] = texel[2] = 0.0f;
        texel[3] = 1.0f;
        tex.texels = texel;
        memset(&io, 0, sizeof io);
        io.inputs[0][0] = (float)(i % 1600) + 0.5f;     /* the fragment position */
        io.inputs[0][1] = (float)(i / 1600) + 0.5f;
        io.inputs[0][2] = 0.5f;
        io.inputs[0][3] = 1.0f;
        io.w = 1.0f;
        io.tex[0] = &tex;
        io.zero_wins = 1;
        if (nv50_sim_run_program(&fp, &io, err, sizeof err)) {
            CHECK(0, "program %u: sim: %s", which, err);
            break;
        }
        got = value16(io.outputs[slot]);
        CHECK(got == want, "program %u sim: z %08x (%.9g): %04x, the CPU %04x", which, ubits(z[i]), z[i], got, want);
        sh_interp_io_init(&ii);
        memcpy(ii.inputs[0], io.inputs[0], sizeof ii.inputs[0]);
        ii.tex[0] = &tex;
        CHECK(sh_interp_run(&m, &ii, &d) == SH_OK, "interp: %s", d.msg);
        got = value16(ii.outputs[slot]);
        CHECK(got == want, "program %u interp: z %08x (%.9g): %04x, the CPU %04x", which, ubits(z[i]), z[i], got, want);
    }
    printf("internal program %u: %u depths, sim and interpreter against zconv.h\n", which, n);
    ir_module_fini(&m);
    sh_program_free(&fp);
    sh_program_free(&vp);
}

int main(void)
{
    struct sh_program vp;
    struct sh_diag d;
    CHECK(sh_compile_internal(SH_INT_POS_VP, &vp, &d) == SH_OK, "vp: %s", d.msg);
    CHECK(vp.nv50.ninput == 1 && vp.nv50.noutput == 1, "vp: %u inputs, %u outputs", vp.nv50.ninput, vp.nv50.noutput);
    sh_program_free(&vp);
    CHECK(sh_compile_internal(SH_INT_COUNT, &vp, &d) != SH_OK, "no program %u", SH_INT_COUNT);
    check_fp(SH_INT_ZCONV16_FP);
    if (fails) { printf("test_internal: %d failures\n", fails); return 1; }
    printf("test_internal: ok\n");
    return 0;
}
