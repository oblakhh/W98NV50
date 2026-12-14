/* SPDX-License-Identifier: MIT */
/*
 * test_ctxprog.c - checks on the generated NV92 context programs
 * (core/gr_ctxprog_nv92_tpc8.c for the full chip's unit mask, the GTS
 * 250's, core/gr_ctxprog_nv92_tpc7.c for the 8800 GT's without TPC 7) and
 * what they share (core/gr_ctxprog.h). No hardware. The byte-for-byte
 * regeneration check lives in tools/gen/extract-ctxprog.sh --check, which
 * `make test` also runs.
 *
 * Instruction encodings below are from nouveau gr/ctxnv50.c (CP_* defines)
 * and gr/ctxnv40.h (cp_* helpers); hand-derived expected words cite the
 * generator line they come from.
 */
#include "gr_ctxprog_nv92_tpc8.h"
#include "gr_ctxprog_nv92_tpc7.h"
#include <stdio.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* ctxnv50.c */
#define CP_BRA          0x00400000u
#define CP_BRA_IP       0x0001ff00u
#define CP_BRA_IP_SHIFT 8
#define CP_END          0x0060000cu

static void test_parameters(void)
{
    /* the documented generation parameters (docs/hw/ctxprog.md) */
    CHECK(nv92_tpc8_ctxprog_chipset == 0x92);
    CHECK(NV92_TPC8_CTXPROG_CHIPSET == 0x92);
    CHECK(NV50_CTXPROG_UNITS_REG == 0x1540);
    CHECK(nv92_tpc8_ctxprog_units_1540 == 0x030f00ffu);   /* 8 TPs, 4 partitions, 2 MPs */
    CHECK(nv92_tpc8_ctxprog_units_mask == 0x03ff03ffu);   /* TP bits 0-9, partition bits 16-23, MP bits 24-25 */
    CHECK(NV50_CTXPROG_UPLOAD_INDEX == 0x400324);    /* nv50_grctx_init: nvkm_wr32(device, 0x400324, 0) */
    CHECK(NV50_CTXPROG_UPLOAD_DATA == 0x400328);     /* nv50_grctx_init: nvkm_wr32(device, 0x400328, ctxprog[i]) */
}

static void test_units_ok(void)
{
    CHECK(nv92_tpc8_ctxprog_units_ok(0x030f00ffu));
    CHECK(nv92_tpc8_ctxprog_units_ok(0x530f00ffu));       /* bits 28 (UNK28) and 30 (VDEC) are not read */
    CHECK(nv92_tpc8_ctxprog_units_ok(0x0f0ffcffu));       /* nor TP bits 10-15 or MP bits 26-27 */
    CHECK(!nv92_tpc8_ctxprog_units_ok(0x030f007fu));      /* TP 7 disabled (a G92 with 112 shaders) */
    CHECK(!nv92_tpc8_ctxprog_units_ok(0x0307007fu));      /* 3 partitions */
    CHECK(!nv92_tpc8_ctxprog_units_ok(0x010f00ffu));      /* MP 1 disabled */
    CHECK(!nv92_tpc8_ctxprog_units_ok(0x030f01ffu));      /* a ninth TP */
    CHECK(!nv92_tpc8_ctxprog_units_ok(0x00000000u));
}

static void test_program(void)
{
    u32 i, nbra = 0;

    CHECK(nv92_tpc8_ctxprog_len == NV92_TPC8_CTXPROG_LEN);
    CHECK(NV50_CTXPROG_MAX == 512);
    CHECK(nv92_tpc8_ctxprog_len > 0 && nv92_tpc8_ctxprog_len <= NV50_CTXPROG_MAX);
    CHECK(nv92_tpc8_ctxprog[nv92_tpc8_ctxprog_len - 1] == CP_END);

    /* first words of nv50_grctx_generate(): cp_set(STATE, RUNNING) =
     * CP_SET | 0x1c | CP_SET_1, cp_set(XFER_SWITCH, ENABLE) = CP_SET | 0x0e | CP_SET_1 */
    CHECK(nv92_tpc8_ctxprog[0] == 0x0070009cu);
    CHECK(nv92_tpc8_ctxprog[1] == 0x0070008eu);

    for (i = 0; i < nv92_tpc8_ctxprog_len; i++) {
        u32 w = nv92_tpc8_ctxprog[i];
        /* instructions are 24 bits; 0xff in the top byte is an unresolved
         * forward label (ctxnv40.h _cp_bra/cp_name) */
        CHECK((w & 0xff000000u) == 0);
        if ((w & 0x00f00000u) == CP_BRA) {
            u32 mod = (w >> 18) & 3;
            CHECK(mod == 0);                                  /* G80 has no call/ret: only cp_bra */
            CHECK(((w & CP_BRA_IP) >> CP_BRA_IP_SHIFT) < nv92_tpc8_ctxprog_len);
            nbra++;
        }
    }
    CHECK(nbra > 0);
}

static void test_values(void)
{
    u32 i;

    CHECK(nv92_tpc8_ctxvals_size == NV92_TPC8_CTXVALS_SIZE);
    CHECK(nv92_tpc8_ctxvals_count == NV92_TPC8_CTXVALS_COUNT);
    CHECK((nv92_tpc8_ctxvals_size & 3) == 0);
    CHECK(nv92_tpc8_ctxvals_size == 0x66700u);
    /* nouveau allocates ALIGN(size, 4 KiB): instmem/nv50.c page 12, fb/ram.c nvkm_ram_get */
    CHECK(NV92_TPC8_CTXVALS_ALLOC_SIZE == 0x67000u);
    CHECK((NV92_TPC8_CTXVALS_ALLOC_SIZE & 0xfffu) == 0);
    CHECK(NV92_TPC8_CTXVALS_ALLOC_SIZE >= NV92_TPC8_CTXVALS_SIZE && NV92_TPC8_CTXVALS_ALLOC_SIZE - NV92_TPC8_CTXVALS_SIZE < 0x1000u);
    CHECK(nv92_tpc8_ctxvals_count > 0);
    for (i = 0; i < nv92_tpc8_ctxvals_count; i++) {
        CHECK((nv92_tpc8_ctxvals[i].off & 3) == 0);
        CHECK(nv92_tpc8_ctxvals[i].off < nv92_tpc8_ctxvals_size);
        CHECK(nv92_tpc8_ctxvals[i].val != 0);
        if (i)
            CHECK(nv92_tpc8_ctxvals[i - 1].off < nv92_tpc8_ctxvals[i].off);
        CHECK(nv92_tpc8_ctxvals_word(nv92_tpc8_ctxvals[i].off) == nv92_tpc8_ctxvals[i].val);
    }

    /* Hand-derived from nv50_grctx_generate / nv50_gr_construct_mmio:
     * cp_pos(0x100/4) puts ctxvals_pos at word 0x40; cp_ctx(0x400808, 7)
     * covers words 0x40-0x46, so gr_def(0x400814, 0x30) lands in word
     * 0x40 + (0x814 - 0x808) / 4 = 0x43 (byte 0x10c). cp_ctx(0x400834, 0x32)
     * starts at word 0x47: 0x400844 -> 0x4b (0x12c) = 2, 0x4008e8 -> 0x74
     * (0x1d0) = 3, 0x4008ec -> 0x75 (0x1d4) = 0x1000. */
    CHECK(nv92_tpc8_ctxvals_word(0x10c) == 0x00000030u);
    CHECK(nv92_tpc8_ctxvals_word(0x12c) == 0x00000002u);
    CHECK(nv92_tpc8_ctxvals_word(0x1d0) == 0x00000003u);
    CHECK(nv92_tpc8_ctxvals_word(0x1d4) == 0x00001000u);
    /* NV92 is not 0x50, so 0x400834..0x400840 keep their zero default */
    CHECK(nv92_tpc8_ctxvals_word(0x11c) == 0);
    CHECK(nv92_tpc8_ctxvals_word(0) == 0);
    CHECK(nv92_tpc8_ctxvals_word(nv92_tpc8_ctxvals_size) == 0);
}

/* The 7-TPC program: the GeForce 8800 GT's mask, TPC 7 fused off
 * (0x1540 = f30f007f on the card, 2026-12-12). */
static void test_tpc7(void)
{
    u32 i, nbra = 0;

    CHECK(nv92_tpc7_ctxprog_chipset == 0x92);
    CHECK(nv92_tpc7_ctxprog_units_1540 == 0x030f007fu);
    CHECK(nv92_tpc7_ctxprog_units_mask == 0x03ff03ffu);
    CHECK(NV92_TPC7_CTXPROG_CHIPSET == NV92_TPC8_CTXPROG_CHIPSET);

    /* each mask is accepted by its own program only */
    CHECK(nv92_tpc7_ctxprog_units_ok(0x030f007fu));
    CHECK(nv92_tpc7_ctxprog_units_ok(0xf30f007fu));   /* the card's live value */
    CHECK(!nv92_tpc7_ctxprog_units_ok(0x030f00ffu));
    CHECK(!nv92_tpc8_ctxprog_units_ok(0xf30f007fu));
    CHECK(!nv92_tpc7_ctxprog_units_ok(0x030f00feu));  /* another TPC fused: another program */
    CHECK(!nv92_tpc7_ctxprog_units_ok(0x0307007fu));  /* 3 partitions */

    /* the sizes of docs/hw/ctxprog.md's table, row "0x92, 7 TPs" */
    CHECK(nv92_tpc7_ctxprog_len == 240);
    CHECK(nv92_tpc7_ctxvals_size == 0x66600u);
    CHECK(nv92_tpc7_ctxvals_count == 2232);
    CHECK(NV92_TPC7_CTXVALS_ALLOC_SIZE == 0x67000u);
    CHECK(nv92_tpc7_ctxprog[nv92_tpc7_ctxprog_len - 1] == CP_END);
    CHECK(nv92_tpc7_ctxprog[0] == nv92_tpc8_ctxprog[0]);
    CHECK(nv92_tpc7_ctxprog[1] == nv92_tpc8_ctxprog[1]);
    for (i = 0; i < nv92_tpc7_ctxprog_len; i++) {
        u32 w = nv92_tpc7_ctxprog[i];
        CHECK((w & 0xff000000u) == 0);
        if ((w & 0x00f00000u) == CP_BRA) {
            CHECK(((w >> 18) & 3) == 0);
            CHECK(((w & CP_BRA_IP) >> CP_BRA_IP_SHIFT) < nv92_tpc7_ctxprog_len);
            nbra++;
        }
    }
    CHECK(nbra > 0);
    for (i = 0; i < nv92_tpc7_ctxvals_count; i++) {
        CHECK((nv92_tpc7_ctxvals[i].off & 3) == 0);
        CHECK(nv92_tpc7_ctxvals[i].off < nv92_tpc7_ctxvals_size);
        CHECK(nv92_tpc7_ctxvals[i].val != 0);
        if (i)
            CHECK(nv92_tpc7_ctxvals[i - 1].off < nv92_tpc7_ctxvals[i].off);
    }
    /* the MMIO state before the per-TP blocks is the same as the full
     * chip's (words 0x40-0x75, hand-derived above) */
    CHECK(nv92_tpc7_ctxvals_word(0x10c) == 0x00000030u);
    CHECK(nv92_tpc7_ctxvals_word(0x12c) == 0x00000002u);
    CHECK(nv92_tpc7_ctxvals_word(0x1d0) == 0x00000003u);
    CHECK(nv92_tpc7_ctxvals_word(0x1d4) == 0x00001000u);
}

int main(void)
{
    test_parameters();
    test_units_ok();
    test_program();
    test_values();
    test_tpc7();
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
