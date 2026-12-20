/* SPDX-License-Identifier: MIT */
/*
 * regdecode.c - a package's registers decoded by the driver's core on the
 * fake card (core/tests/fake_os.c), for tools/cardinfo/check step 4.
 *
 *   regdecode REGS.TXT
 *
 * REGS.TXT's "aaaaaa vvvvvvvv" lines are loaded into the fake card, then
 * the core runs what it runs on a real one before it writes anything that
 * matters: nv50_core_open_any (BOOT0, VRAM, any chip), the card gate nv50_core_check
 * (the chipset, then the context program generated for 0x1540 and what
 * the core refuses of it, core/gr.c) and nv50_clk_read. One "key value" line each, for check to compare with
 * REPORT.TXT: a second decoder that is the driver's own code, not the
 * report's. The file is untrusted: lines that do not parse are counted
 * and skipped. check builds it with the sanitizers.
 */
#include "nv50core/core.h"
#include "fake_os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_REGS 100000u

static struct { u32 off, v; } regs[MAX_REGS];
static u32 nregs;

static int find(u32 off, u32 *v)
{
    u32 i;
    for (i = 0; i < nregs; i++)
        if (regs[i].off == off) { *v = regs[i].v; return 1; }
    return 0;
}

static int hexfield(const char *s, u32 digits, u32 *out)
{
    u32 i, v = 0;
    for (i = 0; i < digits; i++) {
        char ch = s[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= (u32)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= (u32)(ch - 'a' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

int main(int argc, char **argv)
{
    static char line[256];
    struct fake_cfg fc;
    struct nv50_core c;
    struct nv50_info info;
    struct nv50_clocks k;
    u32 bad = 0, boot0 = 0, units = 0, mem = 0, i;
    u64 vram;
    FILE *f;
    int r;

    if (argc != 2) { fprintf(stderr, "usage: regdecode REGS.TXT\n"); return 2; }
    if (!(f = fopen(argv[1], "r"))) { perror(argv[1]); return 2; }
    while (fgets(line, sizeof line, f)) {
        u32 off, v;
        if (line[0] == '#') continue;
        if (strlen(line) != 16 || line[6] != ' ' || line[15] != '\n' || hexfield(line, 6, &off) ||
            hexfield(line + 7, 8, &v) || (off & 3u) || nregs == MAX_REGS) { bad++; continue; }
        regs[nregs].off = off;
        regs[nregs].v = v;
        nregs++;
    }
    fclose(f);
    printf("registers %u\nbad_lines %u\n", nregs, bad);
    if (!find(0, &boot0) || boot0 == 0 || boot0 == 0xffffffffu) { printf("boot0 none\n"); return 0; }
    find(0x001540, &units);
    find(0x10020c, &mem);
    vram = (u64)(mem & 0xffffff00u) | (u64)(mem & 0xffu) << 32;
    memset(&fc, 0, sizeof fc);
    fc.boot0 = boot0;
    fc.units = units;
    /* the fake answers 0x10020c from vram_mb in nouveau's encoding and
     * allocates that much host memory (untouched pages) */
    fc.vram_mb = (vram >> 20) >= 1 && (vram >> 20) <= 4096 ? (u32)(vram >> 20) : 64;
    fake_configure(&fc);
    fake_log_quiet(1);
    memset(&c, 0, sizeof c);
    if (nv50_core_open_any(&c) != NV50_OK) { printf("open refused\n"); return 0; }
    for (i = 0; i < nregs; i++)
        if (regs[i].off != 0 && regs[i].off != 0x001540 && regs[i].off != 0x10020c && regs[i].off < 0x700000u)
            fake_set_reg(regs[i].off, regs[i].v);
    printf("chipset %02x\n", c.chipset);
    nv50_core_get_info(&c, &info);
    printf("vram_mib %u\n", (u32)(info.vram_size >> 20));
    printf("units %08x\n", units);
    r = nv50_core_check(&c);
    printf("gate %s\n", r == NV50_OK ? "accepts" : "refuses");
    if (c.ctxgen.prog) {
        printf("ctxprog_words %u\n", c.ctxgen.len);
        printf("ctxprog_context %x\n", c.ctxgen.size);
        printf("ctxprog_values %u\n", c.ctxgen.count);
        printf("ctxprog_confirmed %s\n", c.ctxgen.confirmed ? c.ctxgen.confirmed : "no");
    } else if (c.ctxgen.refused) {
        printf("ctxprog_refused %s\n", c.ctxgen.refused);
    }
    nv50_clk_read(&c, &k);
    printf("crystal_khz %u\n", k.crystal);
    if (k.flags) {
        printf("core_khz %u\nshader_khz %u\nmemory_khz %u\nvdec_khz %u\nhost_khz %u\n", k.core, k.shader, k.memory,
               k.vdec, k.host);
    } else {
        printf("clocks none\n");
    }
    nv50_core_close(&c);
    return 0;
}
