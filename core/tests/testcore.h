/* SPDX-License-Identifier: MIT */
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
/* Expected failures: a check written for a gap a later step of a plan
 * closes (docs/history/plans/display-recovery-plan.md section 14) runs with
 * xfail_mode set; it fails as XFAIL, counted in xfails, and the test
 * still passes. The step that closes the gap drops the marking. */
static int xfails, xfail_mode;
#define CHECK_FAILED() do { if (xfail_mode) xfails++; else fails++; } while (0)
#define CHECK(cond) do { if (!(cond)) { CHECK_FAILED(); fprintf(stderr, "%s %s:%d: %s\n", xfail_mode ? "XFAIL" : "FAIL", \
                                                         __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { unsigned long long a_ = (unsigned long long)(a), b_ = (unsigned long long)(b); \
    if (a_ != b_) { CHECK_FAILED(); fprintf(stderr, "%s %s:%d: %s == %llx, expected %s == %llx\n", xfail_mode ? "XFAIL" : "FAIL", \
                                     __FILE__, __LINE__, #a, a_, #b, b_); } } while (0)

/* A file in the VM directory, where the card ROMs are kept: $VM_DIR/name,
 * VM_DIR defaulting to $HOME/win98 as in tools/vm/vm.conf. */
static __inline const char *test_vm_file(char *buf, size_t n, const char *name)
{
    const char *dir = getenv("VM_DIR"), *home = getenv("HOME");
    if (dir && *dir) snprintf(buf, n, "%s/%s", dir, name);
    else snprintf(buf, n, "%s/win98/%s", home ? home : ".", name);
    return buf;
}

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
