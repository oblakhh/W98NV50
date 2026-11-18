/* SPDX-License-Identifier: MIT */
/*
 * test_owner.c - the buffers of a destroyed process (core/owner.c, BO_OWN
 * and BO_STATS in api.h; the VxD's Destroy_Process in vxd/process.c), no
 * hardware.
 *
 * What is checked is ours, not nouveau's (nouveau frees a client's
 * objects when its file closes): BO_OWN takes only a client BO without
 * an owner; a release makes the owner's BOs orphans and frees them only
 * while PGRAPH is not busy and no channel has work queued (here PGRAPH's
 * STATUS register, which the fake keeps as plain storage); BOs of other
 * owners and of nobody stay; a disowned BO is never reclaimed; a late
 * BO_FREE of a reclaimed handle finds nothing, one of a waiting orphan
 * frees it and the count follows.
 */
#include "testcore.h"
#include "hw/nv50_regs.h"

static struct nv50_core core;

static u32 alloc(u64 size)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out o;
    memset(&in, 0, sizeof in);
    memset(&o, 0, sizeof o);
    in.size = size;
    in.domain = NV50_BO_DOMAIN_VRAM;
    in.layout = NV50_BO_LAYOUT_PITCH;
    CHECK_EQ(nv50_bo_alloc(&core, &in, 0, &o), NV50_OK);
    return o.handle;
}

static void stats(struct nv50_bo_stats_out *s)
{
    nv50_bo_stats(&core, s);
}

int main(void)
{
    struct nv50_bo_stats_out s0, s;
    struct nv50_bo *k;
    u32 a, b, c, d;
    CHECK(test_bringup(&core, NULL, 2) == NV50_OK);
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    stats(&s0);

    a = alloc(0x10000);
    b = alloc(0x3000);                  /* 12 KiB */
    c = alloc(0x1000);
    k = nv50_bo_new_kernel(&core, 0x1000, 0);
    CHECK(a && b && c && k);

    /* BO_OWN: a client BO without an owner, a non-zero owner */
    CHECK_EQ(nv50_bo_own(&core, a, 0x1234), NV50_OK);
    CHECK_EQ(nv50_bo_own(&core, a, 0x1234), NV50_ERR_INVAL);   /* owned already */
    CHECK_EQ(nv50_bo_own(&core, a, 0x5678), NV50_ERR_INVAL);
    CHECK_EQ(nv50_bo_own(&core, k->handle, 0x1234), NV50_ERR_INVAL);
    CHECK_EQ(nv50_bo_own(&core, 0xdead, 0x1234), NV50_ERR_INVAL);
    CHECK_EQ(nv50_bo_own(&core, b, 0), NV50_ERR_INVAL);
    CHECK_EQ(nv50_bo_own(&core, b, 0x1234), NV50_OK);
    stats(&s);
    CHECK_EQ(s.count, s0.count + 4);
    CHECK_EQ(s.owned, 2);
    CHECK_EQ(s.owned_kb, 64 + 12);
    CHECK_EQ(s.waiting, 0);

    /* nobody's: nothing happens */
    CHECK_EQ(nv50_owner_release_all(&core, 0, 0), 0);
    CHECK_EQ(nv50_owner_release_all(&core, 0x9999, 0), 0);

    /* PGRAPH busy: the two become orphans and wait, through a BO_ALLOC too */
    fake_set_reg(NV_PGRAPH_STATUS, NV_PGRAPH_STATUS_ALL);
    CHECK_EQ(nv50_owner_release_all(&core, 0x1234, 5), 2);
    CHECK(nv50_bo_lookup(&core, a) != NULL);
    CHECK(nv50_bo_lookup(&core, b) != NULL);
    d = alloc(0x1000);
    CHECK(nv50_bo_lookup(&core, a) != NULL);
    stats(&s);
    CHECK_EQ(s.waiting, 2);
    CHECK_EQ(s.waiting_kb, 64 + 12);
    CHECK_EQ(s.owned, 0);
    CHECK_EQ(s.reclaimed, 0);
    CHECK_EQ(nv50_bo_own(&core, a, 0x1234), NV50_ERR_INVAL);   /* an orphan takes no new owner */

    /* idle: freed at the next look (BO_STATS), the others stay */
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    stats(&s);
    CHECK(nv50_bo_lookup(&core, a) == NULL);
    CHECK(nv50_bo_lookup(&core, b) == NULL);
    CHECK(nv50_bo_lookup(&core, c) != NULL);
    CHECK(nv50_bo_lookup(&core, d) != NULL);
    CHECK(nv50_bo_lookup(&core, k->handle) == k);
    CHECK_EQ(s.waiting, 0);
    CHECK_EQ(s.reclaimed, 2);
    CHECK_EQ(s.reclaimed_kb, 64 + 12);
    CHECK_EQ(core.n_orphans, 0);
    CHECK_EQ(s.count, s0.count + 3);
    /* DirectDraw's own cleanup after the reclaim: nothing there */
    CHECK_EQ(nv50_bo_free_client(&core, a, 0, 0), NV50_ERR_INVAL);

    /* idle at the release: freed there */
    CHECK_EQ(nv50_bo_own(&core, c, 0x2222), NV50_OK);
    CHECK_EQ(nv50_owner_release_all(&core, 0x2222, 5), 1);
    CHECK(nv50_bo_lookup(&core, c) == NULL);

    /* disowned (a pid created again without its Destroy_Process): never reclaimed */
    CHECK_EQ(nv50_bo_own(&core, d, 0x3333), NV50_OK);
    CHECK_EQ(nv50_owner_disown_all(&core, 0x3333), 1);
    CHECK_EQ(nv50_owner_release_all(&core, 0x3333, 5), 0);
    CHECK(nv50_bo_lookup(&core, d) != NULL);

    /* a waiting orphan freed by a late BO_FREE first: the count follows */
    CHECK_EQ(nv50_bo_own(&core, d, 0x4444), NV50_OK);
    fake_set_reg(NV_PGRAPH_STATUS, NV_PGRAPH_STATUS_ALL);
    CHECK_EQ(nv50_owner_release_all(&core, 0x4444, 0), 1);
    CHECK_EQ(core.n_orphans, 1);
    CHECK_EQ(nv50_bo_free_client(&core, d, 0, 0), NV50_OK);
    CHECK_EQ(core.n_orphans, 0);
    fake_set_reg(NV_PGRAPH_STATUS, 0);
    stats(&s);
    CHECK_EQ(s.count, s0.count + 1);    /* the kernel BO */
    CHECK_EQ(s.reclaimed, 3);

    nv50_core_close(&core);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
