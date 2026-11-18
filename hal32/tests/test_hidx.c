/* SPDX-License-Identifier: MIT */
/*
 * test_hidx.c - hal32/d3d/hidx.h, the surface handle table's hash index,
 * against a linear search of the same table (context.c's lookup before
 * 2026-11-09), through random inserts and removals the way context.c
 * makes them: a slot gets a key when it is free, loses it before it is
 * reused; keys repeat across owners; handle 0 never goes in.
 */
#include <stdio.h>
#include <stdlib.h>
#include "d3d/hidx.h"

static struct hidx x;
static u32 owner[HIDX_SLOTS], key[HIDX_SLOTS];     /* key 0: free slot */

static u32 rng = 12345;
static u32 rnd(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

static u32 find_linear(u32 o, u32 k)
{
    u32 i;
    for (i = 0; i < HIDX_SLOTS; i++)
        if (key[i] == k && owner[i] == o) return i;
    return HIDX_END;
}

static u32 find_hash(u32 o, u32 k, u32 *steps)
{
    u32 i, n = 0;
    for (i = hidx_first(&x, o, k); i != HIDX_END; i = hidx_next(&x, i)) {
        n++;
        if (n > HIDX_SLOTS) return 0xDEADu;          /* a loop in a chain */
        if (key[i] == k && owner[i] == o) break;
    }
    *steps = n;
    return i;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

int main(void)
{
    static const u32 owners[4] = { 0x931cd970u, 0x931cd9a0u, 0x00a2ce50u, 0x80001000u };
    u32 op, used = 0, steps_max = 0;
    unsigned long long steps_sum = 0, lookups = 0;
    for (op = 0; op < 400000; op++) {
        u32 r = rnd() % 100, o = owners[rnd() % 4], k = 1 + rnd() % 3000, s, steps;
        if (r < 45) {                                /* a new handle: existing (o, k) keeps its slot */
            if (find_linear(o, k) != HIDX_END) continue;
            if (used >= HIDX_SLOTS * 9 / 10) continue;
            do s = rnd() % HIDX_SLOTS; while (key[s]);
            owner[s] = o;
            key[s] = k;
            hidx_insert(&x, s, o, k);
            used++;
        } else if (r < 85) {                         /* a handle goes */
            s = rnd() % HIDX_SLOTS;
            if (!key[s]) continue;
            CHECK(hidx_remove(&x, s, owner[s], key[s]), "remove slot %u (%x, %u)", s, owner[s], key[s]);
            CHECK(!hidx_remove(&x, s, owner[s], key[s]), "removed twice slot %u", s);
            key[s] = owner[s] = 0;
            used--;
        } else {                                     /* lookups, found and not */
            u32 a = find_linear(o, k), b = find_hash(o, k, &steps);
            CHECK(a == b, "lookup (%x, %u): linear %u, hash %u", o, k, a, b);
            steps_sum += steps;
            lookups++;
            if (steps > steps_max) steps_max = steps;
        }
    }
    /* every live slot is found through the index, and only once */
    {
        u32 i, steps;
        for (i = 0; i < HIDX_SLOTS; i++)
            if (key[i]) CHECK(find_hash(owner[i], key[i], &steps) == i, "slot %u not found", i);
    }
    /* empty again: every chain empty */
    {
        u32 i;
        for (i = 0; i < HIDX_SLOTS; i++)
            if (key[i]) CHECK(hidx_remove(&x, i, owner[i], key[i]), "final remove %u", i);
        for (i = 0; i < HIDX_BUCKETS; i++) CHECK(!x.head[i], "bucket %u not empty", i);
    }
    printf("hidx: %llu lookups, %.2f steps on average, %u at most, %u slots in use at the end\n", lookups,
           lookups ? (double)steps_sum / (double)lookups : 0.0, steps_max, used);
    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
