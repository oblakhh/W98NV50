/* testcore.h - bring a core up over the fake OS layer (fake_os.h). */
#ifndef NV50_TESTCORE_H
#define NV50_TESTCORE_H

#include "nv50core/core.h"
#include "fake_os.h"
#include "hw/nv50_regs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { unsigned long long a_ = (unsigned long long)(a), b_ = (unsigned long long)(b); \
    if (a_ != b_) { fails++; fprintf(stderr, "FAIL %s:%d: %s == %llx, expected %s == %llx\n", \
                                     __FILE__, __LINE__, #a, a_, #b, b_); } } while (0)

/* Up to `upto`: 1 instmem/mmu, 2 bar, 3 fifo, 4 gr. */
static __inline int test_bringup(struct nv50_core *c, const struct fake_cfg *cfg, int upto)
{
    int r;
    fake_configure(cfg);
    fake_log_quiet(1);
    if ((r = nv50_core_open(c)) != NV50_OK) return r;
    if ((r = nv50_intr_init(c)) != NV50_OK) return r;
    nv50_mc_init(c);
    if ((r = nv50_vram_init(c)) != NV50_OK) return r;
    if ((r = nv50_instmem_init(c)) != NV50_OK) return r;
    if ((r = nv50_fb_init(c)) != NV50_OK) return r;
    if ((r = nv50_mmu_init(c)) != NV50_OK) return r;
    fake_bar3_alias(c->im_base);
    if (upto >= 2 && (r = nv50_bar_init(c)) != NV50_OK) return r;
    if (upto >= 3 && (r = nv50_fifo_init(c)) != NV50_OK) return r;
    if (upto >= 4 && (r = nv50_gr_init(c)) != NV50_OK) return r;
    return NV50_OK;
}

static __inline u32 vram32(u64 addr)
{
    u8 *v = fake_vram(NULL);
    return *(u32 *)(v + addr);
}

static __inline u64 vram64(u64 addr)
{
    return (u64)vram32(addr) | ((u64)vram32(addr + 4) << 32);
}

#endif
