/* SPDX-License-Identifier: MIT */
/*
 * test_asm.c - anchors the test assembler (tools/gen/d3dasm.c) to token
 * streams produced by Microsoft's shader assemblers.
 *
 * The expected token values below are copied from Wine's D3D tests, which
 * quote the bytecode Microsoft's d3dx/fxc assemblers emitted next to the
 * assembly text: dlls/d3d8/tests/visual.c (cnd_test, test_scalar_instructions,
 * fog_with_shader_test, texop tests, test_pointsize), dlls/d3d8/tests/device.c
 * (simple_vs, simple_ps) and dlls/d3d9/tests/device.c (simple_vs with dcl,
 * test_unsupported_shaders ps_2_0_boolint / ps_3_224 / vs_3_0). Token values
 * are interface facts; no Wine code is used.
 */
#include "d3dasm.h"
#include <stdio.h>
#include <string.h>

struct golden { const char *name; const char *text; u32 n; u32 tok[48]; };

static const struct golden goldens[] = {
    { "d3d8 visual cnd_test shader_code_11",
      "ps_1_1\n def c0, 1, 0, 0, 0\n texcoord t0\n mov r0, t0\n dp3 r1, r0, c0\n mov r0.a, r1.a\n cnd r0, r0.a, c1, c2\n",
      24, { 0xffff0101, 0x00000051, 0xa00f0000, 0x3f800000, 0x00000000, 0x00000000, 0x00000000,
            0x00000040, 0xb00f0000, 0x00000001, 0x800f0000, 0xb0e40000, 0x00000008, 0x800f0001, 0x80e40000, 0xa0e40000,
            0x00000001, 0x80080000, 0x80ff0001, 0x00000050, 0x800f0000, 0x80ff0000, 0xa0e40001, 0xa0e40002 } },
    { "d3d8 visual cnd_test shader_code_14",
      "ps_1_4\n def c0, 0, 0, 0, 1\n texcrd r0.xyz, t0\n mov r0.a, c0.a\n cnd r0, r0, c1, c2\n",
      19, { 0xffff0104, 0x00000051, 0xa00f0000, 0x00000000, 0x00000000, 0x00000000, 0x3f800000,
            0x00000040, 0x80070000, 0xb0e40000, 0x00000001, 0x80080000, 0xa0ff0000,
            0x00000050, 0x800f0000, 0x80e40000, 0xa0e40001, 0xa0e40002, 0x0000ffff } },
    { "d3d8 visual cnd_test shader_code_11_coissue (tail)",
      "ps_1_1\n sub r0, r0, c3\n add r1, c0, c0\n mov r0.a, r1.a\n +cnd r0.xyz, r0.a, c1, c2\n",
      18, { 0xffff0101, 0x00000003, 0x800f0000, 0x80e40000, 0xa0e40003, 0x00000002, 0x800f0001, 0xa0e40000, 0xa0e40000,
            0x00000001, 0x80080000, 0x80ff0001, 0x40000050, 0x80070000, 0x80ff0000, 0xa0e40001, 0xa0e40002, 0x0000ffff } },
    { "d3d8 visual test_scalar_instructions exp_test (comment + exp + rcp)",
      "vs_1_1\n !comment 9\n mov oPos, v0\n exp r0, c0\n rcp oD0, r0.x\n",
      21, { 0xfffe0101, 0x0009fffe, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0x00000001, 0xc00f0000, 0x90e40000, 0x0000000e, 0x800f0000, 0xa0e40000, 0x00000006, 0xd00f0000, 0x80000000, 0x0000ffff } },
    { "d3d8 visual test_scalar_instructions logp/expp opcodes",
      "vs_1_1\n expp r0, c0\n logp oD0, c0\n",
      8, { 0xfffe0101, 0x0000004e, 0x800f0000, 0xa0e40000, 0x0000004f, 0xd00f0000, 0xa0e40000, 0x0000ffff } },
    { "d3d8 visual fog_with_shader_test vertex_shader_code2 (vs.1.0, oFog)",
      "vs.1.0\n mov oPos, v0\n mov oD0, v1\n add r0, v0.z, c0.z\n mul oFog, r0.x, c0.x\n",
      16, { 0xfffe0100, 0x00000001, 0xc00f0000, 0x90e40000, 0x00000001, 0xd00f0000, 0x90e40001,
            0x00000002, 0x800f0000, 0x90aa0000, 0xa0aa0000, 0x00000005, 0xc00f0001, 0x80000000, 0xa0000000, 0x0000ffff } },
    { "d3d8 visual texop ps (t# arithmetic, mad)",
      "ps_1_1\n tex t0\n tex t1\n mul t0, c0, t0\n mad r0, c1, t1, t0\n",
      15, { 0xffff0101, 0x00000042, 0xb00f0000, 0x00000042, 0xb00f0001, 0x00000005, 0xb00f0000, 0xa0e40000, 0xb0e40000,
            0x00000004, 0x800f0000, 0xa0e40001, 0xb0e40001, 0xb0e40000, 0x0000ffff } },
    { "d3d8 visual ps with dp3 t1.xyz and coissued mov",
      "ps_1_1\n dp3 t1.xyz, c0, t1\n mul r0.xyz, c1, t1\n mad r0.xyz, c0, t0, r0\n +mov r0.w, c2.z\n",
      17, { 0xffff0101, 0x00000008, 0xb0070001, 0xa0e40000, 0xb0e40001, 0x00000005, 0x80070000, 0xa0e40001, 0xb0e40001,
            0x00000004, 0x80070000, 0xa0e40000, 0xb0e40000, 0x80e40000, 0x40000001, 0x80080000, 0xa0aa0002 } },
    { "d3d8 visual shader_code_alpha (negate, replicate swizzles, cnd)",
      "ps_1_1\n mad r0.rgb, t0.a, c0, c0\n sub r0.a, -t0.a, c0\n cnd r0.a, r0.a, c1.a, c2.a\n",
      15, { 0xffff0101, 0x00000004, 0x80070000, 0xb0ff0000, 0xa0e40000, 0xa0e40000, 0x00000003, 0x80080000, 0xb1ff0000,
            0xa0e40000, 0x00000050, 0x80080000, 0x80ff0000, 0xa0ff0001, 0xa0ff0002 } },
    { "d3d8 visual test_pointsize vshader_psize_code (oPts)",
      "vs_1_1\n mad oPos, v0.w, c3, r0\n mov oPts, v1.x\n",
      9, { 0xfffe0101, 0x00000004, 0xc00f0000, 0x90ff0000, 0xa0e40003, 0x80e40000, 0x00000001, 0xc00f0002, 0x90000001 } },
    { "d3d8 device simple_vs (dp4 with masks)",
      "vs_1_1\n dp4 oPos.x, v0, c0\n dp4 oPos.y, v0, c1\n dp4 oPos.z, v0, c2\n dp4 oPos.w, v0, c3\n",
      18, { 0xfffe0101, 0x00000009, 0xc0010000, 0x90e40000, 0xa0e40000, 0x00000009, 0xc0020000, 0x90e40000, 0xa0e40001,
            0x00000009, 0xc0040000, 0x90e40000, 0xa0e40002, 0x00000009, 0xc0080000, 0x90e40000, 0xa0e40003, 0x0000ffff } },
    { "d3d9 device simple_vs (vs_1_1 dcl_position0, no length field)",
      "vs_1_1\n dcl_position0 v0\n dp4 oPos.x, v0, c0\n",
      9, { 0xfffe0101, 0x0000001f, 0x80000000, 0x900f0000, 0x00000009, 0xc0010000, 0x90e40000, 0xa0e40000, 0x0000ffff } },
    { "d3d9 device vs_3_0 (length field, o0)",
      "vs_3_0\n dcl_position v0\n dcl_position o0\n mov o0, v0\n",
      11, { 0xfffe0300, 0x0200001f, 0x80000000, 0x900f0000, 0x0200001f, 0x80000000, 0xe00f0000, 0x02000001, 0xe00f0000,
            0x90e40000, 0x0000ffff } },
    { "d3d9 device ps_2_0_boolint (defb/defi/rep/if/endif/endrep/oC0)",
      "ps_2_0\n defb b0, true\n defi i0, 1, 1, 1, 1\n rep i0\n if b0\n add r0, r0, v0\n endif\n endrep\n mov oC0, r0\n",
      22, { 0xffff0200, 0x0200002f, 0xe00f0800, 0x00000001, 0x05000030, 0xf00f0000, 0x00000001, 0x00000001, 0x00000001,
            0x00000001, 0x01000026, 0xf0e40000, 0x01000028, 0xe0e40800, 0x03000002, 0x800f0000, 0x80e40000, 0x90e40000,
            0x0000002b, 0x00000027, 0x02000001, 0x800f0800 } },
    { "d3d9 device ps_3_224 (dcl_color0, c224, oC0)",
      "ps_3_0\n dcl_color0 v0\n def c224, 1.0, 1.0, 1.0, 1.0\n add oC0, v0, c224\n",
      15, { 0xffff0300, 0x0200001f, 0x8000000a, 0x900f0000, 0x05000051, 0xa00f00e0, 0x3f800000, 0x3f800000, 0x3f800000,
            0x3f800000, 0x03000002, 0x800f0800, 0x90e40000, 0xa0e400e0, 0x0000ffff } },
    { "d3d9 device dcl_texcoord10_pp (usage index > 9)",
      "ps_3_0\n dcl_texcoord10_pp v9\n",
      4, { 0xffff0300, 0x0200001f, 0x800a0005, 0x902f0009 } }
};

int main(void)
{
    u32 i, k, fails = 0;
    for (i = 0; i < sizeof goldens / sizeof goldens[0]; i++) {
        const struct golden *g = &goldens[i];
        u32 out[256], n;
        char err[256];
        if (d3dasm(g->text, out, 256, &n, err, sizeof err)) {
            printf("FAIL %s: %s\n", g->name, err);
            fails++;
            continue;
        }
        /* the token list may be a prefix of the stream (some goldens omit END) */
        if (n < g->n) { printf("FAIL %s: %u tokens, expected at least %u\n", g->name, n, g->n); fails++; continue; }
        for (k = 0; k < g->n; k++) {
            /* comment payload words are free-form */
            if (g->tok[0] == 0xfffe0101 && i == 3 && k >= 2 && k <= 10) continue;
            if (out[k] != g->tok[k]) {
                printf("FAIL %s: token %u is 0x%08x, expected 0x%08x\n", g->name, k, out[k], g->tok[k]);
                fails++;
                break;
            }
        }
    }

    /* syntax errors are reported, not crashed on */
    {
        static const char *const bad[] = {
            "mov r0, r1\n", "ps_1_1\n frob r0, r1\n", "ps_1_1\n mov r0, q1\n", "ps_1_1\n mov r0.zx, r1\n",
            "ps_1_1\n mov r0, r1.\n", "ps_1_1\n mov r0, r1_qq\n", "vs_1_1\n mov r0, c[b0]\n", "ps_1_1\n def c0, 1, 2\n",
            "ps_1_1\n mov_x5 r0, r1\n", "zz_1_1\n"
        };
        for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            u32 out[64], n;
            char err[256];
            if (!d3dasm(bad[i], out, 64, &n, err, sizeof err) || !err[0]) {
                printf("FAIL: bad input %u accepted: %s", i, bad[i]);
                fails++;
            }
        }
    }
    /* relative addressing: 1.x sets bit 13 only, 2.0+ adds an a0 token */
    {
        u32 out[64], n;
        char err[256];
        if (d3dasm("vs_1_1\n mov r0, c[a0.x + 5]\n", out, 64, &n, err, sizeof err) || n != 5 || out[3] != 0xa0e42005u) {
            printf("FAIL: vs_1_1 relative c[a0.x+5] -> 0x%08x (n=%u) %s\n", out[3], n, err);
            fails++;
        }
        if (d3dasm("vs_2_0\n mov r0, c[a0.y + 5]\n", out, 64, &n, err, sizeof err) || n != 6 ||
            out[1] != 0x03000001u || out[3] != 0xa0e42005u || out[4] != 0xb0550000u) {
            printf("FAIL: vs_2_0 relative c[a0.y+5] (n=%u) %s\n", n, err);
            fails++;
        }
    }
    if (fails) { printf("%u failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
