/*
 * assume_gpu.c - one card micro-test per model ASSUMPTION of the ISA
 * simulator (sim.c marks them; README.md S4):
 *
 *   exit      an exit flag on an instruction whose predicate is false
 *   cbound    ld c[] at and beyond the bound size of the constant buffer
 *   cube      texauto cube with the major axis not at +-1
 *   zerowins  mul and mad with 0 * inf / 0 * NaN, MUL_ZERO_WINS on and off,
 *             vertex and pixel programs
 *
 * Each test compiles a small program, edits its code where the backend
 * never emits what is tested (gpu_stage_patch), runs it on the card and in
 * the simulator, and prints what the card does next to what the simulator
 * assumes. The instruction words are checked with envydis (comments).
 */
#include "gpu_stage.h"
#include "assume_gpu.h"
#include "d3dasm.h"
#include "hw/nv50_3d.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NWORDS(p) ((p)->code_words / 2u)

static u32 fb(float f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static float bf(u32 u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

/* out = op(c0, c1, c2) as COLOR0 (pixel) or TEXCOORD0 (vertex; HPOS = c3) */
static int const_prog(struct sh_ir_module *m, enum sh_stage stage, u16 op, s32 *res)
{
    struct sh_diag d;
    struct ir_inst *in;
    s32 o;
    u32 k;
    if (ir_module_init(m, stage)) return 1;
    if (stage == SH_STAGE_VERTEX) {
        o = ir_output_slot(m, IR_SEM_POSITION, 0);
        in = ir_emit(m, IR_OP_MOV);
        in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 0xf);
        in->src[0] = ir_src_reg(IR_FILE_CONST, 3);
        o = ir_output_slot(m, IR_SEM_TEXCOORD, 0);
    } else
        o = ir_output_slot(m, IR_SEM_COLOR, 0);
    in = ir_emit(m, op);
    in->dst = ir_dst_reg(IR_FILE_OUTPUT, o, 0xf);
    for (k = 0; k < in->nsrc; k++) in->src[k] = ir_src_reg(IR_FILE_CONST, (s32)k);
    ir_compute_usage(m);
    *res = o;
    if (ir_validate(m, &d)) {
        printf("assume: program: %s\n", d.msg);
        ir_module_fini(m);
        return 1;
    }
    return 0;
}

static void run(const struct sh_ir_module *m, const float (*c)[4], u32 nc, struct sh_interp_io *io,
                struct gpu_stage_result *r)
{
    struct sh_diag d;
    sh_interp_io_init(io);
    io->fconst = c;
    io->nfconst = nc;
    sh_interp_run(m, io, &d);
    gpu_run_stage(m, io, 1.0f / 16384.0f, r);
}

static int prepend(struct sh_program *p, u32 w0, u32 w1)
{
    u32 *c = (u32 *)realloc(p->code, (p->code_words + 2u) * 4u);
    if (!c) return 1;
    memmove(c + 2, c, p->code_words * 4u);
    c[0] = w0;
    c[1] = w1;
    p->code = c;
    p->code_words += 2;
    p->nv50.instructions++;
    return 0;
}

/* ------------------------------------------------------------------ exit */

enum { EXIT_NEVER, EXIT_ALWAYS, EXIT_ON };
static int exit_kind;
static u32 exit_at;

static void patch_exit(struct sh_program *p)
{
    if (exit_kind == EXIT_NEVER) prepend(p, 0xf0000001u, 0xe0000001u);        /* exit (never) nop */
    else if (exit_kind == EXIT_ALWAYS) prepend(p, 0xf0000001u, 0xe0000781u);  /* exit nop */
    else p->code[2 * exit_at + 1] |= 1u;                                       /* exit on instruction exit_at */
}

static u32 cond_of(u32 w1) { return (w1 >> 7) & 0x1fu; }    /* g80.c pred: {0x27, 5} */

static void test_exit(void)
{
    /* values no other test leaves in registers (cbound's c0 is 0.25 0.5 0.75 1) */
    static const float c[4][4] = { { 1, -1, 1, -1 }, { 11, 12, 13, 14 }, { -2, -3, -4, -5 }, { 0, 0, 0, 1 } };
    struct sh_ir_module m;
    struct sh_interp_io io;
    struct gpu_stage_result r0, r;
    struct sh_program p;
    struct sh_diag d;
    s32 o;
    u32 k, n, taken = 0, taken_ok = 0, j, never = 0, never_ended = 0;

    /* an exit (never) nop, then an exit nop, in front of out = c1; before
     * each, the same program unpatched with other constants, so the
     * registers hold known values (the "poison") if the program ends at
     * once: a register keeps what the last program left there */
    if (const_prog(&m, SH_STAGE_PIXEL, IR_OP_MOV, &o)) return;
    for (k = 0; k < 6; k++) {
        float poison[1][4];
        poison[0][0] = poison[0][1] = poison[0][2] = poison[0][3] = (float)(k + 3);
        gpu_stage_patch = NULL;
        run(&m, (const float (*)[4])poison, 1, &io, &r);
        gpu_stage_patch = patch_exit;
        exit_kind = (k & 1) ? EXIT_ALWAYS : EXIT_NEVER;
        run(&m, (const float (*)[4])&c[1], 3, &io, &r);
        if (!(k & 1)) {
            never++;
            never_ended += memcmp(r.out[o], c[1], 16) != 0;
        }
        printf("assume: exit: registers left at %u: ", (unsigned)(k + 3));
        printf("'%s' first: card %g %g %g %g%s, simulator %s %g %g %g %g\n",
               (k & 1) ? "exit nop" : "exit (never) nop", (double)r.out[o][0], (double)r.out[o][1], (double)r.out[o][2],
               (double)r.out[o][3], r.nonuniform ? " (pixels differ)" : "", r.sim_ran ? "" : r.sim_err, (double)r.sim_out[o][0], (double)r.sim_out[o][1],
               (double)r.sim_out[o][2], (double)r.sim_out[o][3]);
    }
    gpu_stage_patch = NULL;
    ir_module_fini(&m);
    printf("assume: exit: 'exit (never) nop' first: %u of %u runs ended at once (output not c1)\n", (unsigned)never_ended,
           (unsigned)never);

    /* cmp: per component a set to $c0, then two movs predicated on it,
     * one of them false; an exit on each predicated mov in turn. The
     * simulator ends the program at an exit whatever the predicate (as
     * measured above); the card must agree on every component written
     * before it (the others hold whatever the registers held: NaN in the
     * simulator). A mov whose predicate is false shows as its component
     * keeping the other mov's value with the later components unwritten. */
    if (const_prog(&m, SH_STAGE_PIXEL, IR_OP_CMP, &o)) return;
    run(&m, c, 4, &io, &r0);
    if (sh_nv50_compile(&m, &p, &d)) { printf("assume: exit: %s\n", d.msg); ir_module_fini(&m); return; }
    n = NWORDS(&p);
    gpu_stage_patch = patch_exit;
    exit_kind = EXIT_ON;
    for (k = 0; k + 1 < n; k++) {
        u32 w1 = p.code[2 * k + 1], cc = cond_of(w1), same_card = 1;
        if (!(p.code[2 * k] & 1u) || (w1 & 3u) || cc == 0 || cc == 0xf) continue;
        exit_at = k;
        run(&m, c, 4, &io, &r);
        for (j = 0; j < 4; j++)
            if (r.sim_out[o][j] == r.sim_out[o][j] && fb(r.out[o][j]) != fb(r.sim_out[o][j])) same_card = 0;
        if (!r.sim_ran) same_card = 0;
        taken++;
        taken_ok += same_card;
        printf("assume: exit: on instruction %u (%08x %08x, condition 0x%x): card %g %g %g %g, simulator %g %g %g %g%s%s\n",
               (unsigned)k, (unsigned)p.code[2 * k], (unsigned)w1, (unsigned)cc, (double)r.out[o][0], (double)r.out[o][1],
               (double)r.out[o][2], (double)r.out[o][3], (double)r.sim_out[o][0], (double)r.sim_out[o][1],
               (double)r.sim_out[o][2], (double)r.sim_out[o][3], r.nonuniform ? " (pixels differ)" : "",
               same_card ? "" : "  DIFFERENT");
    }
    gpu_stage_patch = NULL;
    printf("assume: exit: cmp program (full result %g %g %g %g), an exit on each of %u predicated instructions: the card "
           "ends where the simulator does in %u\n", (double)r0.out[o][0], (double)r0.out[o][1], (double)r0.out[o][2],
           (double)r0.out[o][3], (unsigned)taken, (unsigned)taken_ok);
    sh_program_free(&p);
    ir_module_fini(&m);
}

/* ---------------------------------------------------------------- cbound */

#define CB_MARK 777.0f
static u32 cb_add;

static void patch_cb(struct sh_program *p)
{
    u32 k;
    for (k = 0; k < NWORDS(p); k++) {
        u32 w0 = p->code[2 * k], w1 = p->code[2 * k + 1];
        /* ld b32 c0[imm]: 10000019 2400c780 (g80.c ld c[]: fmem32 offset in
         * words at {9, 14}, space at {0x36, 4} = 0) */
        if ((w0 >> 28) == 1u && (w0 & 1u) && (w1 >> 29) == 1u && ((w1 >> 22) & 0xfu) == 0u) {
            u32 off = ((w0 >> 9) & 0x3fffu) + cb_add;
            p->code[2 * k] = (w0 & ~(0x3fffu << 9)) | (off & 0x3fffu) << 9;
        }
    }
}

static void fill_cb(struct gpu3d *g)
{
    static float mk[1024][4];
    u32 i;
    for (i = 0; i < 1024; i++) mk[i][0] = mk[i][1] = mk[i][2] = mk[i][3] = CB_MARK;
    gpu3d_constants(g, 1, SH_NV50_CB_USER, (const float (*)[4])mk, 1024);    /* 16 KiB, then the program's 256 B bound */
}

static struct gpu3d *G;

static void test_cbound(void)
{
    static const float c[1][4] = { { 0.25f, 0.5f, 0.75f, 1 } };
    static const u32 adds[] = { 0, 4, 60, 64, 65, 1020, 4092, 16380 };
    struct sh_ir_module m;
    struct sh_interp_io io;
    struct gpu_stage_result r;
    s32 o;
    u32 k, zero_beyond = 0, beyond = 0;
    if (const_prog(&m, SH_STAGE_PIXEL, IR_OP_MOV, &o)) return;
    gpu_stage_patch = patch_cb;
    gpu_stage_pre_constants = fill_cb;
    for (k = 0; k < sizeof adds / sizeof adds[0]; k++) {
        const char *what;
        cb_add = adds[k];
        run(&m, c, 1, &io, &r);
        if (!memcmp(r.out[o], c[0], 16)) what = "the constant";
        else if (r.out[o][0] == 0 && r.out[o][1] == 0 && r.out[o][2] == 0 && r.out[o][3] == 0) what = "0";
        else if (r.out[o][0] == CB_MARK) what = "the memory beyond the bound";
        else what = "something else";
        if (adds[k] >= 64) {
            beyond++;
            zero_beyond += r.out[o][0] == 0 && r.out[o][1] == 0 && r.out[o][2] == 0 && r.out[o][3] == 0;
        }
        printf("assume: cbound: c0[%u] (bound 256 B = word 64): card %g %g %g %g (%s), memory there %g, simulator %g %g %g %g\n",
               (unsigned)adds[k], (double)r.out[o][0], (double)r.out[o][1], (double)r.out[o][2], (double)r.out[o][3],
               what, (double)gpu3d_cb_word(G, 1, SH_NV50_CB_USER, adds[k]), (double)r.sim_out[o][0],
               (double)r.sim_out[o][1], (double)r.sim_out[o][2], (double)r.sim_out[o][3]);
    }
    gpu_stage_patch = NULL;
    gpu_stage_pre_constants = NULL;
    printf("assume: cbound: %u of %u reads at or beyond the bound give 0\n", (unsigned)zero_beyond, (unsigned)beyond);
    ir_module_fini(&m);
}

/* ------------------------------------------------------------------ cube */

static void patch_cube(struct sh_program *p)
{
    u32 k, tex = NWORDS(p), rcp = NWORDS(p);
    for (k = 0; k < NWORDS(p); k++)
        if ((p->code[2 * k] >> 28) == 0xfu && (p->code[2 * k + 1] >> 29) == 0u) { tex = k; break; }   /* texauto */
    for (k = 0; k < tex; k++)
        if ((p->code[2 * k] >> 28) == 9u && (p->code[2 * k] & 1u) && (p->code[2 * k + 1] >> 29) == 0u) rcp = k;  /* rcp f32 */
    if (rcp >= tex) { printf("assume: cube: no rcp before texauto cube\n"); return; }
    /* the normalisation's 1 / max(|x|,|y|,|z|) becomes c0.w:
     * 10000001 | dst << 2 | 3 << 9, 2400c780 = ld $rdst b32 c0[0xc] */
    p->code[2 * rcp] = 0x10000001u | (p->code[2 * rcp] & (0x7fu << 2)) | 3u << 9;
    p->code[2 * rcp + 1] = 0x2400c780u;
}

static void test_cube(void)
{
    static const char ps[] = "ps_1_1\n tex t0\n mul r0, t0, c0\n";
    static const float scales[] = { 0.5f, 1.0f, 0.25f, 1.0f / 64.0f };
    static float tc[6 * 16][4];
    u32 toks[256], n, f, x, y, s;
    char err[200];
    struct sh_parse_opts po;
    struct sh_ir_module m;
    struct sh_diag d;
    struct sh_interp_io io;
    struct sh_texture t;
    struct gpu_stage_result r;
    s32 in_slot, o;
    for (f = 0; f < 6; f++)
        for (y = 0; y < 4; y++)
            for (x = 0; x < 4; x++) {
                float *q = tc[(f * 4 + y) * 4 + x];
                q[0] = (float)(f + 1) / 8.0f;
                q[1] = ((float)x + 0.5f) / 4.0f;
                q[2] = ((float)y + 0.5f) / 4.0f;
                q[3] = 1.0f;
            }
    if (d3dasm(ps, toks, 256, &n, err, sizeof err)) { printf("assume: cube: %s\n", err); return; }
    sh_parse_opts_init(&po);
    po.ps1_tex_target[0] = IR_TEX_CUBE;
    if (sh_parse_tokens(toks, n, &po, &m, &d)) { printf("assume: cube: %s\n", d.msg); return; }
    in_slot = ir_find_input(&m, IR_SEM_TEXCOORD, 0);
    o = ir_find_output(&m, IR_SEM_COLOR, 0);
    memset(&t, 0, sizeof t);
    t.target = IR_TEX_CUBE;
    t.width = t.height = 4;
    t.depth = 1;
    t.texels = &tc[0][0];
    t.filter = SH_FILTER_POINT;
    t.address[0] = t.address[1] = t.address[2] = SH_ADDR_CLAMP;
    gpu_stage_patch = patch_cube;
    for (s = 0; s < sizeof scales / sizeof scales[0]; s++) {
        float cst[1][4];
        u32 same = 0, shown = 0;
        cst[0][0] = cst[0][1] = cst[0][2] = 1.0f;
        cst[0][3] = scales[s];
        for (f = 0; f < 6; f++)
            for (y = 0; y < 4; y++)
                for (x = 0; x < 4; x++) {
                    /* the texel centre's direction with the major axis at +-2 */
                    float sc = ((float)x + 0.5f) / 2.0f - 1.0f, tcv = ((float)y + 0.5f) / 2.0f - 1.0f, dir[3] = { 0, 0, 0 };
                    switch (f) {
                    case 0: dir[0] = 1; dir[2] = -sc; dir[1] = -tcv; break;
                    case 1: dir[0] = -1; dir[2] = sc; dir[1] = -tcv; break;
                    case 2: dir[1] = 1; dir[0] = sc; dir[2] = tcv; break;
                    case 3: dir[1] = -1; dir[0] = sc; dir[2] = -tcv; break;
                    case 4: dir[2] = 1; dir[0] = sc; dir[1] = -tcv; break;
                    default: dir[2] = -1; dir[0] = -sc; dir[1] = -tcv; break;
                    }
                    sh_interp_io_init(&io);
                    io.fconst = (const float (*)[4])cst;
                    io.nfconst = 1;
                    io.tex[0] = &t;
                    io.inputs[in_slot][0] = 2.0f * dir[0];
                    io.inputs[in_slot][1] = 2.0f * dir[1];
                    io.inputs[in_slot][2] = 2.0f * dir[2];
                    sh_interp_run(&m, &io, &d);
                    gpu_run_stage(&m, &io, 1.0f / 16384.0f, &r);
                    if (fb(r.out[o][0]) == fb(io.outputs[o][0]) && fb(r.out[o][1]) == fb(io.outputs[o][1]) &&
                        fb(r.out[o][2]) == fb(io.outputs[o][2]))
                        same++;
                    else if (shown++ < 4)
                        printf("assume: cube: scale %g: direction (%g %g %g) at major axis %g: card face %d texel "
                               "(%d,%d), expected face %u texel (%u,%u)\n", (double)scales[s], (double)dir[0],
                               (double)dir[1], (double)dir[2], (double)(2.0f * scales[s]),
                               (int)(r.out[o][0] * 8.0f + 0.5f) - 1, (int)(r.out[o][1] * 4.0f), (int)(r.out[o][2] * 4.0f),
                               (unsigned)f, (unsigned)x, (unsigned)y);
                }
        printf("assume: cube: the major axis at %g%s: %u of 96 texel centres sampled as with a normalised direction\n",
               (double)(2.0f * scales[s]), s ? "" : " (normalised, the control)", (unsigned)same);
    }
    gpu_stage_patch = NULL;
    ir_module_fini(&m);
}

/* -------------------------------------------------------------- zerowins */

static void test_zerowins(void)
{
    static const float sets[2][4][4] = {
        { { 0, -0.0f, 0, INFINITY }, { INFINITY, INFINITY, NAN, -0.0f }, { 1, -1, 0, -0.0f }, { 1, 1, 0, 1 } },
        { { -0.0f, 0, NAN, -INFINITY }, { -INFINITY, -INFINITY, 0, 0 }, { -0.0f, 0, -0.0f, 2 }, { 1, 1, 0, 1 } },
    };
    static const u16 ops[2] = { IR_OP_MUL, IR_OP_MAD };
    u32 st, op, zw, s, j, cases = 0, exact = 0;
    for (zw = 0; zw < 2; zw++) {
        gpu_stage_zero_wins(zw == 0);
        for (st = 0; st < 2; st++)
            for (op = 0; op < 2; op++) {
                struct sh_ir_module m;
                struct sh_interp_io io;
                struct gpu_stage_result r;
                s32 o;
                if (const_prog(&m, st ? SH_STAGE_PIXEL : SH_STAGE_VERTEX, ops[op], &o)) continue;
                for (s = 0; s < 2; s++) {
                    int same = 1;
                    run(&m, sets[s], 4, &io, &r);
                    for (j = 0; j < 4; j++)
                        if (!r.sim_ran || fb(r.out[o][j]) != fb(r.sim_out[o][j])) same = 0;
                    cases++;
                    exact += (u32)same;
                    printf("assume: zerowins: %s %s, MUL_ZERO_WINS %s, set %u: card %08x %08x %08x %08x, simulator "
                           "%08x %08x %08x %08x%s\n", st ? "pixel" : "vertex", op ? "mad" : "mul", zw ? "off" : "on",
                           (unsigned)s, (unsigned)fb(r.out[o][0]), (unsigned)fb(r.out[o][1]), (unsigned)fb(r.out[o][2]),
                           (unsigned)fb(r.out[o][3]), (unsigned)fb(r.sim_out[o][0]), (unsigned)fb(r.sim_out[o][1]),
                           (unsigned)fb(r.sim_out[o][2]), (unsigned)fb(r.sim_out[o][3]), same ? "" : "  DIFFERENT");
                }
                ir_module_fini(&m);
            }
    }
    gpu_stage_zero_wins(1);
    printf("assume: zerowins: %u of %u runs equal the simulator bit for bit\n", (unsigned)exact, (unsigned)cases);
    (void)bf;
}

int gpu_assume(struct gpu3d *g, const char *which)
{
    G = g;
    gpu_stage_init(g);
    if (!which || !strcmp(which, "exit")) test_exit();
    if (!which || !strcmp(which, "cbound")) test_cbound();
    if (!which || !strcmp(which, "cube")) test_cube();
    if (!which || !strcmp(which, "zerowins")) test_zerowins();
    return 0;
}
