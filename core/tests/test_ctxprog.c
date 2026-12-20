/* SPDX-License-Identifier: MIT */
/*
 * test_ctxprog.c - the core's context program generator (core/grctx_nv50.c,
 * the port of nouveau's ctxnv50.c, and core/grctx.c) against nouveau's own,
 * with no hardware and no ref/ (docs/hw/ctxprog.md "Cross-checks"):
 *
 * - the program, the context size and the whole default image for the two
 *   confirmed masks, 030f00ff (the GeForce GTS 250) and 030f007f (the
 *   GeForce 8800 GT), equal the reference programs nouveau's generator
 *   made through tools/gen/ctxprog/harness.c (gr_ctxprog_nv92_tpc8.c,
 *   gr_ctxprog_nv92_tpc7.c) byte for byte, and nv50_grctx_vals lists
 *   exactly their non-zero words;
 * - every line of the golden digests core/tests/ctxprog/digests.txt
 *   (nouveau's generator over every chipset it knows, made by
 *   tools/gen/extract-ctxprog.sh --digests): the same length, size,
 *   non-zero count and SHA-256 of program and image;
 * - the errors (a program over its bound, an image too small), what the
 *   core refuses, the confirmed masks, and a few words derived by hand.
 *
 * make test runs it built with GCC, make watcom-check built with Open
 * Watcom (wcc386, the VxD's compiler) from the repository's root. It prints
 * the two confirmed masks' digests: both builds must print the same.
 */
#include "grctx.h"
#include "ctxprog/gr_ctxprog_nv92_tpc8.h"
#include "ctxprog/gr_ctxprog_nv92_tpc7.h"
#include "pkg.h"           /* ci_sha256_hex (tools/cardinfo/pkg.c) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define DIGESTS "core/tests/ctxprog/digests.txt"

/* ctxnv50.c */
#define CP_BRA          0x00400000u
#define CP_BRA_IP       0x0001ff00u
#define CP_BRA_IP_SHIFT 8
#define CP_END          0x0060000cu

/* the references' code RAM is the generator's; nouveau allocates 4 KiB pages
 * (docs/hw/ctxprog.md "Per channel") */
typedef char test_ctxprog_max[(NV50_CTXPROG_MAX == NV50_GRCTX_PROG_MAX) ? 1 : -1];
typedef char test_ctxprog_alloc[(NV92_TPC8_CTXVALS_ALLOC_SIZE == 0x67000u && NV92_TPC7_CTXVALS_ALLOC_SIZE == 0x67000u) ? 1 : -1];

static u32 prog[NV50_GRCTX_PROG_MAX + 8];
static u32 *image, *ref;
#define IMAGE_MAX  NV50_GRCTX_SIZE_MAX

/* SHA-256 of n words as 32-bit little-endian, the digests' encoding */
static void sha_words(const u32 *w, u32 n, char out[65])
{
    u8 *b = (u8 *)malloc(n * 4u + 1u);
    u32 i;
    if (!b) { fprintf(stderr, "out of memory\n"); exit(2); }
    for (i = 0; i < n; i++) {
        b[i * 4] = (u8)w[i];
        b[i * 4 + 1] = (u8)(w[i] >> 8);
        b[i * 4 + 2] = (u8)(w[i] >> 16);
        b[i * 4 + 3] = (u8)(w[i] >> 24);
    }
    ci_sha256_hex(b, n * 4u, out);
    free(b);
}

/* both calls, as core/gr.c makes them; NV50_GRCTX_OK or the error */
static int generate(u32 chipset, u32 units, u32 ram, u32 *len, u32 *size)
{
    struct nv50_grctx_dev dev;
    int r;
    dev.chipset = chipset;
    dev.units = units;
    dev.ram_type = ram;
    r = nv50_grctx_init(&dev, prog, NV50_GRCTX_PROG_MAX, len, size);
    if (r != NV50_GRCTX_OK) return r;
    if (*size > IMAGE_MAX) return -1;
    return nv50_grctx_fill(&dev, image, *size);
}

/* the program's encoding (ctxnv40.h): 24-bit words, branch targets inside,
 * no unresolved label, CP_END last */
static void check_program(const u32 *p, u32 len)
{
    u32 i, nbra = 0;
    CHECK(len > 0 && len <= NV50_GRCTX_PROG_MAX);
    CHECK(p[len - 1] == CP_END);
    /* nv50_grctx_generate: cp_set(STATE, RUNNING), cp_set(XFER_SWITCH, ENABLE) */
    CHECK(p[0] == 0x0070009cu);
    CHECK(p[1] == 0x0070008eu);
    for (i = 0; i < len; i++) {
        CHECK((p[i] & 0xff000000u) == 0);
        if ((p[i] & 0x00f00000u) == CP_BRA) {
            CHECK(((p[i] >> 18) & 3) == 0);              /* G80 has no call/ret: only cp_bra */
            CHECK(((p[i] & CP_BRA_IP) >> CP_BRA_IP_SHIFT) < len);
            nbra++;
        }
    }
    CHECK(nbra > 0);
}

/* The core's generator against one reference program, byte for byte */
static void check_reference(const char *name, u32 units, const u32 *rprog, u32 rlen, u32 rsize,
                            const struct nv50_ctxval *rvals, u32 rcount)
{
    static struct nv50_grctx_val vals[4096];
    char hp[65], hi[65];
    u32 len = 0, size = 0, i, n, bad = 0;

    CHECK(generate(0x92, units, NV50_GRCTX_RAM_UNKNOWN, &len, &size) == NV50_GRCTX_OK);
    CHECK(len == rlen);
    CHECK(size == rsize);
    if (len != rlen || size != rsize || size > IMAGE_MAX) return;
    CHECK(memcmp(prog, rprog, len * 4u) == 0);
    check_program(prog, len);
    /* the whole image: the reference's pairs, zero everywhere else */
    memset(ref, 0, size);
    for (i = 0; i < rcount; i++) ref[rvals[i].off / 4u] = rvals[i].val;
    CHECK(memcmp(image, ref, size) == 0);
    /* what the core keeps of it: exactly the reference's pairs */
    n = nv50_grctx_vals(image, size, vals, 4096);
    CHECK(n == rcount);
    CHECK(nv50_grctx_vals(image, size, NULL, 0) == n);
    for (i = 0; i < n && i < rcount && i < 4096; i++)
        if (vals[i].off != rvals[i].off || vals[i].val != rvals[i].val) bad++;
    CHECK(bad == 0);
    sha_words(prog, len, hp);
    sha_words(image, size / 4u, hi);
    printf("%s: 0x92 %08x: %u words, context 0x%x bytes, %u non-zero words, equal to the reference;\n"
           "  program %s\n  image   %s\n", name, (unsigned)units, (unsigned)len, (unsigned)size, (unsigned)n, hp, hi);
}

static u32 ram_type(const char *s)
{
    static const char *const names[] = {
        "unknown", "stolen", "sgram", "sdram", "ddr1", "ddr2", "ddr3", "gddr2", "gddr3", "gddr4", "gddr5"
    };
    u32 i;
    for (i = 0; i < (u32)(sizeof names / sizeof names[0]); i++)
        if (!strcmp(s, names[i])) return i;
    return 0xffffffffu;
}

/* Every golden digest of nouveau's generator, from the core's */
static void test_digests(void)
{
    static char line[512];
    char hp[65], hi[65];
    u32 lines = 0, chips = 0, last = 0, bad = 0;
    FILE *f = fopen(DIGESTS, "r");
    CHECK(f != NULL);
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char cs[16], us[16], rs[16], ss[16], dp[80], di[80];
        unsigned long chipset, units, size;
        unsigned w, nz;
        u32 len = 0, gsize = 0, ram, n;
        if (line[0] == '#') continue;
        if (sscanf(line, "%15s %15s %15s %u %15s %u %79s %79s", cs, us, rs, &w, ss, &nz, dp, di) != 8) {
            fprintf(stderr, "FAIL: %s: a line that does not parse: %s", DIGESTS, line);
            fails++;
            continue;
        }
        chipset = strtoul(cs, NULL, 16);
        units = strtoul(us, NULL, 16);
        size = strtoul(ss, NULL, 16);
        ram = ram_type(rs);
        CHECK(ram != 0xffffffffu);
        CHECK(nv50_grctx_known((u32)chipset));
        if (generate((u32)chipset, (u32)units, ram, &len, &gsize) != NV50_GRCTX_OK || len != w || gsize != size) {
            fprintf(stderr, "FAIL: %02lx %08lx %s: the core generates %u words, 0x%x bytes; nouveau %u, 0x%lx\n", chipset,
                    units, rs, (unsigned)len, (unsigned)gsize, w, size);
            fails++;
            continue;
        }
        n = nv50_grctx_vals(image, gsize, NULL, 0);
        sha_words(prog, len, hp);
        sha_words(image, gsize / 4u, hi);
        if (n != nz || strcmp(hp, dp) || strcmp(hi, di)) {
            fprintf(stderr, "FAIL: %02lx %08lx %s: %u non-zero words (nouveau %u), program %s, image %s\n", chipset, units,
                    rs, (unsigned)n, nz, strcmp(hp, dp) ? "DIFFERS" : "equal", strcmp(hi, di) ? "DIFFERS" : "equal");
            bad++;
        }
        if (chipset != last) chips++;
        last = (u32)chipset;
        lines++;
    }
    fclose(f);
    CHECK(bad == 0);
    CHECK(chips == 14);    /* every chipset ctxnv50.c knows */
    printf("digests: %u inputs over %u chipsets, the core's generator equals nouveau's in %u\n", (unsigned)lines,
           (unsigned)chips, (unsigned)(lines - bad));
}

static void test_errors(void)
{
    struct nv50_grctx_dev dev;
    u32 len = 0, size = 0, i;

    dev.chipset = 0x92;
    dev.units = 0x030f00ffu;
    dev.ram_type = NV50_GRCTX_RAM_UNKNOWN;
    /* a code RAM of 100 words: cp_out's BUG_ON, here an error; nothing
     * written past the bound, and the length says what the program needs */
    for (i = 0; i < NV50_GRCTX_PROG_MAX + 8; i++) prog[i] = 0xdeadbeefu;
    CHECK(nv50_grctx_init(&dev, prog, 100, &len, &size) == NV50_GRCTX_ERR_PROG);
    CHECK(len == NV92_TPC8_CTXPROG_LEN);
    CHECK(size == NV92_TPC8_CTXVALS_SIZE);
    CHECK(prog[99] != 0xdeadbeefu && prog[100] == 0xdeadbeefu);
    /* the full bound: no error, nothing past the program */
    for (i = 0; i < NV50_GRCTX_PROG_MAX + 8; i++) prog[i] = 0xdeadbeefu;
    CHECK(nv50_grctx_init(&dev, prog, NV50_GRCTX_PROG_MAX, &len, &size) == NV50_GRCTX_OK);
    CHECK(prog[len - 1] == CP_END && prog[len] == 0xdeadbeefu && prog[NV50_GRCTX_PROG_MAX] == 0xdeadbeefu);
    /* an image too small: the values past it are an error, not a write */
    image[0x1000] = 0x12345678u;
    CHECK(nv50_grctx_fill(&dev, image, 0x4000) == NV50_GRCTX_ERR_VALS);
    CHECK(image[0x1000] == 0x12345678u);
    CHECK(image[0x40 + 3] == 0x00000030u);   /* the values inside it are there */
    /* the fill zeroes the image first */
    for (i = 0; i < size / 4u; i++) image[i] = 0xffffffffu;
    CHECK(nv50_grctx_fill(&dev, image, size) == NV50_GRCTX_OK);
    CHECK(nv50_grctx_vals(image, size, NULL, 0) == NV92_TPC8_CTXVALS_COUNT);

    /* what the core refuses */
    CHECK(nv50_grctx_refuse(0xf30f00ffu, 259, 0x66700) == NULL);
    CHECK(nv50_grctx_refuse(0x030f0000u, 259, 0x66700) != NULL);   /* no TPC */
    CHECK(nv50_grctx_refuse(0x030ffc00u, 259, 0x66700) != NULL);   /* TPC bits 15:10 only: none the generator reads */
    CHECK(nv50_grctx_refuse(0x030000ffu, 259, 0x66700) != NULL);   /* no partition */
    CHECK(nv50_grctx_refuse(0x030f00ffu, 0, 0x66700) != NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 513, 0x66700) != NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 512, 0x66700) == NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 259, 0) != NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 259, 0x66704) != NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 259, NV50_GRCTX_SIZE_MAX + 0x100u) != NULL);
    CHECK(nv50_grctx_refuse(0x030f00ffu, 259, NV50_GRCTX_SIZE_MIN - 0x100u) != NULL);

    /* the confirmed masks, in the generator's bits */
    CHECK(nv50_grctx_confirmed(0x92, 0xf30f00ffu) != NULL);
    CHECK(nv50_grctx_confirmed(0x92, 0xf30f007fu) != NULL);
    CHECK(nv50_grctx_confirmed(0x92, 0x030f00ffu) != nv50_grctx_confirmed(0x92, 0x030f007fu));
    CHECK(nv50_grctx_confirmed(0x92, 0x030ffcffu) != NULL);   /* bits 15:10 are not read */
    CHECK(nv50_grctx_confirmed(0x92, 0x030f00bfu) == NULL);   /* TPC 6 off: another program */
    CHECK(nv50_grctx_confirmed(0x92, 0x0307007fu) == NULL);
    CHECK(nv50_grctx_confirmed(0x94, 0x030f00ffu) == NULL);
    CHECK(nv50_grctx_units_mask(0x92) == 0x03ff03ffu);
    CHECK(nv50_grctx_units_mask(0xa0) == 0x0fff03ffu);
    CHECK(nv50_grctx_known(0x92) && nv50_grctx_known(0xaf) && !nv50_grctx_known(0x90) && !nv50_grctx_known(0xc0));
}

/* The reference programs' own data, and words derived by hand from the
 * generator (nv50_grctx_generate, nv50_gr_construct_mmio) */
static void test_hand(void)
{
    u32 len = 0, size = 0;
    CHECK(nv92_tpc8_ctxprog_chipset == 0x92 && nv92_tpc7_ctxprog_chipset == 0x92);
    CHECK(nv92_tpc8_ctxprog_units_1540 == 0x030f00ffu && nv92_tpc7_ctxprog_units_1540 == 0x030f007fu);
    CHECK(nv92_tpc8_ctxprog_units_mask == nv50_grctx_units_mask(0x92));
    CHECK(nv92_tpc7_ctxprog_units_mask == nv50_grctx_units_mask(0x92));

    CHECK(generate(0x92, 0xf30f00ffu, NV50_GRCTX_RAM_UNKNOWN, &len, &size) == NV50_GRCTX_OK);
    /* cp_pos(0x100/4) puts ctxvals_pos at word 0x40; cp_ctx(0x400808, 7)
     * covers words 0x40-0x46, so gr_def(0x400814, 0x30) lands in word
     * 0x40 + (0x814 - 0x808) / 4 = 0x43. cp_ctx(0x400834, 0x32) starts at
     * word 0x47: 0x400844 -> 0x4b = 2, 0x4008e8 -> 0x74 = 3, 0x4008ec ->
     * 0x75 = 0x1000. NV92 is not 0x50: 0x400834..0x400840 stay zero. */
    CHECK(image[0x43] == 0x00000030u);
    CHECK(image[0x4b] == 0x00000002u);
    CHECK(image[0x74] == 0x00000003u);
    CHECK(image[0x75] == 0x00001000u);
    CHECK(image[0x47] == 0);
    CHECK(image[0] == 0);
    /* the 0x400 words of padding at the end (ctxvals_pos += 0x400) */
    CHECK(nv50_grctx_vals(image + (size / 4u - 0x400u), 0x1000u, NULL, 0) == 0);
}

int main(void)
{
    image = (u32 *)malloc(IMAGE_MAX);
    ref = (u32 *)malloc(IMAGE_MAX);
    if (!image || !ref) { fprintf(stderr, "out of memory\n"); return 2; }
    check_reference("nv92_tpc8 (the GeForce GTS 250)", 0x030f00ffu, nv92_tpc8_ctxprog, NV92_TPC8_CTXPROG_LEN,
                    NV92_TPC8_CTXVALS_SIZE, nv92_tpc8_ctxvals, NV92_TPC8_CTXVALS_COUNT);
    check_reference("nv92_tpc7 (the GeForce 8800 GT)", 0x030f007fu, nv92_tpc7_ctxprog, NV92_TPC7_CTXPROG_LEN,
                    NV92_TPC7_CTXVALS_SIZE, nv92_tpc7_ctxvals, NV92_TPC7_CTXVALS_COUNT);
    test_digests();
    test_errors();
    test_hand();
    free(image);
    free(ref);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
