/* SPDX-License-Identifier: MIT */
/*
 * test_pcache.c - pushbuf/pcache.h against a plain model: random
 * lookups of more programs than the cache holds, with the sizes a game's
 * programs have. No two programs' code overlaps, every program held is
 * found under its hash and no other, the oldest goes first, and all the
 * room comes back.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pcache.h"

#define KEYS 900u
static struct pcache x;
static u32 key[PCACHE_PLACES], used_at[PCACHE_PLACES], now, fails;  /* key 0: free */
static const u32 limit[2] = { 0x100000u - 0x3000u, 0x80000u - 0x3000u };

#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d, step %u)\n", what, __LINE__, now); fails++; } } while (0)

static u32 rng = 4711;
static u32 rnd(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

static u32 stage_of(u32 k) { return k % 4u == 3u; }
static u32 bytes_of(u32 k) { return stage_of(k) ? 100u + k * 37u % 700u : 300u + k * 7919u % 4600u; }
static u32 hash_of(u32 k) { return k % 5u ? k * 0x9E3779B1u : 77u; }    /* a fifth share one hash */

static u32 find(u32 k)
{
    u32 i, n = 0;
    for (i = pcache_first(&x, hash_of(k)); i != PCACHE_END; i = pcache_next(&x, i)) {
        if (++n > PCACHE_PLACES) { CHECK(0, "a loop in a chain"); return PCACHE_END; }
        CHECK(key[i] != 0, "a free place in a chain");
        if (key[i] == k) return i;
    }
    return PCACHE_END;
}

static void check_all(void)
{
    static u8 taken[2][PCACHE_UNITS];
    u32 i, u, n = 0, bits = 0, units = 0;
    memset(taken, 0, sizeof taken);
    for (i = 0; i < PCACHE_PLACES; i++) {
        if (!key[i]) { CHECK(!x.p[i].units, "a free place with code"); continue; }
        n++;
        CHECK(find(key[i]) == i, "a program is not found");
        CHECK(x.p[i].stage == stage_of(key[i]), "stage");
        CHECK(x.p[i].units * PCACHE_UNIT >= bytes_of(key[i]), "code too short");
        CHECK(pcache_offset(&x, i) + bytes_of(key[i]) <= limit[stage_of(key[i])], "code past the limit");
        for (u = x.p[i].unit; u < (u32)x.p[i].unit + x.p[i].units; u++) {
            CHECK(!taken[x.p[i].stage][u], "two programs overlap");
            taken[x.p[i].stage][u] = 1;
            units++;
        }
    }
    CHECK(n == x.count, "count");
    for (i = 0; i < 2; i++)
        for (u = 0; u < PCACHE_UNITS; u++) bits += x.map[i][u / 32u] >> (u & 31u) & 1u;
    CHECK(bits == units, "units leaked");
}

static u32 drop_oldest(void)
{
    u32 i, v = pcache_oldest(&x);
    if (v == PCACHE_END) return v;
    for (i = 0; i < PCACHE_PLACES; i++)
        CHECK(!key[i] || used_at[i] >= used_at[v], "not the oldest");
    pcache_drop(&x, v);
    key[v] = 0;
    return v;
}

int main(void)
{
    u32 step, i, drops = 0, hits = 0;
    CHECK(pcache_oldest(&x) == PCACHE_END, "an empty cache has an oldest");
    x.clock = 0xFFFFF000u;              /* the clock wraps on the way */
    for (step = 1; step <= 60000; step++) {
        u32 k = 1u + (rnd() % 3u ? rnd() % 300u : rnd() % KEYS);
        now = step;
        if ((i = find(k)) != PCACHE_END) {
            pcache_use(&x, i);
            used_at[i] = step;
            hits++;
            continue;
        }
        while ((i = pcache_place(&x, stage_of(k), hash_of(k), bytes_of(k), limit[stage_of(k)])) == PCACHE_END) {
            if (drop_oldest() == PCACHE_END) { CHECK(0, "an empty cache has no room"); return 1; }
            drops++;
        }
        CHECK(!key[i], "the place was taken");
        key[i] = k;
        used_at[i] = step;
        if (step % 64u == 0) check_all();
    }
    check_all();
    CHECK(drops > 1000 && hits > 10000, "the test reached neither drops nor hits");
    while (drop_oldest() != PCACHE_END) ;
    check_all();
    CHECK(!x.count, "not empty at the end");
    /* the whole segment for one program, and nothing beside it */
    i = pcache_place(&x, 1, 1, limit[1], limit[1]);
    CHECK(i != PCACHE_END && pcache_offset(&x, i) == 0, "the whole segment");
    CHECK(pcache_place(&x, 1, 2, 1, limit[1]) == PCACHE_END, "room in a full segment");
    CHECK(pcache_place(&x, 0, 2, 1, limit[0]) != PCACHE_END, "the other stage has room");
    CHECK(pcache_place(&x, 0, 2, limit[0] + 1u, limit[0]) == PCACHE_END, "larger than the segment");
    printf("pcache: %u hits, %u drops, %u failure(s)\n", hits, drops, fails);
    return fails != 0;
}
