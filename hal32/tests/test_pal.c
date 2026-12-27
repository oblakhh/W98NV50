/* SPDX-License-Identifier: MIT */
/*
 * test_pal.c - hal32/d3d/paltab.h, the HAL's palettes for P8 textures
 * (docs/history/plans/paletted.md 4.1): entries by DirectDraw local and handle,
 * two locals with the same handle kept apart, updates clamped to 256, the
 * words of the copy with and without alpha, the generation counting each
 * change and only changes, a texture's record seeing a change once, a
 * freed entry not found, a full table, the locals' entries freed at once.
 */
#include <stdio.h>
#include <string.h>
#include "d3d/paltab.h"

static struct paltab t;
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static u32 pe(u32 r, u32 g, u32 b, u32 f) { return r | g << 8 | b << 16 | f << 24; }

int main(void)
{
    u32 e[300], i, gen, seen;
    int a, b, c, k;
    memset(&t, 0, sizeof t);
    CHECK(paltab_find(&t, 0x1000, 1) == -1, "empty table finds nothing");
    CHECK(paltab_get(&t, 0, 1, 7) == -1, "local 0 is no key");
    a = paltab_get(&t, 0x1000, 1, 7);
    b = paltab_get(&t, 0x2000, 1, 7);       /* another DirectDraw object, the same handle */
    CHECK(a >= 0 && b >= 0 && a != b, "two locals, one handle: two entries (%d, %d)", a, b);
    CHECK(paltab_get(&t, 0x1000, 1, 7) == a && paltab_find(&t, 0x2000, 1) == b, "found again");
    CHECK(t.e[a].gen && t.e[b].gen && t.e[a].gen != t.e[b].gen, "new entries have generations of their own");
    CHECK(paltab_words(&t, a)[0] == 0xFFFFFFFFu && paltab_words(&t, a)[255] == 0xFFFFFFFFu, "a palette never written is opaque white");

    /* entries, without alpha: peFlags is not alpha */
    for (i = 0; i < 256; i++) e[i] = pe(i, 255 - i, i ^ 0x5A, 0x80);
    gen = t.e[a].gen;
    paltab_update(&t, a, 0, e, 256);
    CHECK(t.e[a].gen != gen && t.e[a].gen, "an update makes a new generation");
    for (i = 0, k = 0; i < 256; i++)
        if (paltab_words(&t, a)[i] != (0xFF000000u | i << 16 | (255 - i) << 8 | (i ^ 0x5A))) k++;
    CHECK(k == 0, "the words are A8R8G8B8 of the entries, alpha 0xff without DDRAWIPAL_ALPHA (%d wrong)", k);
    CHECK(paltab_words(&t, b)[7] == 0xFFFFFFFFu, "the other local's palette is untouched");
    gen = t.e[a].gen;
    paltab_update(&t, a, 0, e, 256);
    CHECK(t.e[a].gen == gen, "the same entries again: the same generation");

    /* alpha */
    paltab_set_alpha(&t, a, 1);
    CHECK(t.e[a].gen != gen, "alpha on: a new generation");
    CHECK(paltab_words(&t, a)[3] == (0x80000000u | 3u << 16 | 252u << 8 | (3 ^ 0x5A)), "alpha from peFlags (%08x)",
          (unsigned)paltab_words(&t, a)[3]);
    gen = t.e[a].gen;
    paltab_set_alpha(&t, a, 1);
    CHECK(t.e[a].gen == gen, "alpha on again: no change");

    /* ranges: clamped to 256 */
    for (i = 0; i < 300; i++) e[i] = pe(1, 2, 3, 4);
    paltab_update(&t, a, 250, e, 50);
    CHECK(t.e[a].raw[250] == pe(1, 2, 3, 4) && t.e[a].raw[255] == pe(1, 2, 3, 4) && t.e[a].raw[249] != pe(1, 2, 3, 4),
          "250 + 50 entries: 250..255 written");
    CHECK(paltab_words(&t, a)[255] == 0x04010203u, "the word of entry 255 (%08x)", (unsigned)paltab_words(&t, a)[255]);
    gen = t.e[a].gen;
    paltab_update(&t, a, 256, e, 4);
    paltab_update(&t, a, 300, e, 1);
    paltab_update(&t, -1, 0, e, 1);
    paltab_update(&t, (int)PALTAB_N + 3, 0, e, 1);
    CHECK(t.e[a].gen == gen, "updates out of range change nothing");

    /* a texture's record: it sees each change once */
    seen = t.e[a].gen;
    e[0] = pe(9, 9, 9, 9);
    paltab_update(&t, a, 17, e, 1);
    CHECK(seen != t.e[a].gen, "the record sees the change");
    seen = t.e[a].gen;
    CHECK(seen == t.e[a].gen, "and not again");

    /* freed */
    paltab_free(&t, b);
    CHECK(paltab_find(&t, 0x2000, 1) == -1, "a freed entry is not found");
    c = paltab_get(&t, 0x3000, 5, 7);
    CHECK(c == b, "its slot is taken again (%d)", c);
    CHECK(paltab_words(&t, c)[0] == 0xFFFFFFFFu && t.e[c].gen != 0, "fresh: white, a generation");

    /* full */
    memset(&t, 0, sizeof t);
    for (i = 0; i < PALTAB_N; i++) k = paltab_get(&t, 0x4000 + (i & 7), i, 1 + (i & 1));
    CHECK(k == PALTAB_N - 1 && t.used == PALTAB_N, "the table holds %u (%d)", (unsigned)PALTAB_N, k);
    CHECK(paltab_get(&t, 0x9000, 1, 7) == -1 && t.full == 1, "full: -1, counted");
    CHECK(paltab_free_local(&t, 0x4003, 0) == PALTAB_N / 8, "a local's entries freed at once");
    CHECK(paltab_find(&t, 0x4003, 3) == -1 && paltab_find(&t, 0x4004, 4) >= 0, "only that local's");
    CHECK(paltab_get(&t, 0x9000, 1, 7) >= 0, "room again");
    k = (int)paltab_free_local(&t, 0, 2);       /* process instance 2: the odd handles */
    CHECK(k == PALTAB_N / 2 - PALTAB_N / 8, "a process's entries freed at once (%d: the odd handles less local 0x4003's)",
          k);
    CHECK(paltab_find(&t, 0x4001, 1) == -1 && paltab_find(&t, 0x4002, 2) >= 0 && paltab_find(&t, 0x9000, 1) >= 0,
          "only that process's");

    /* two palettes that share a slot of the kept words, in turn */
    memset(&t, 0, sizeof t);
    for (i = 0; i <= (int)PALTAB_WORDS; i++) {
        e[0] = pe(i, 1, 2, 0);
        paltab_update(&t, paltab_get(&t, 0x5000, i, 7), 9, e, 1);
    }
    for (k = 0, i = 0; i < 4; i++) {
        int j = i & 1 ? (int)PALTAB_WORDS : 0;
        if (paltab_words(&t, paltab_find(&t, 0x5000, j))[9] != (0xFF000102u | (u32)j << 16)) k++;
    }
    CHECK(k == 0, "palettes on one slot of the kept words keep their own (%d wrong)", k);

    /* UPDATEPALETTE's payload: one structure and its entries, whatever the count */
    {
        u8 buf[8 + 16 + 8];
        memset(buf, 0, sizeof buf);
        buf[0] = 1;                     /* handle 1 */
        buf[6] = 4;                     /* 4 entries */
        CHECK(paltab_update_end(buf, buf + sizeof buf) == buf + 24, "8 bytes and 4 entries");
        CHECK(paltab_update_end(buf, buf + 23) == 0, "a payload past the buffer: NULL");
        CHECK(paltab_update_end(buf, buf + 7) == 0, "no room for the structure: NULL");
        buf[6] = 0; buf[7] = 1;         /* 256 entries */
        CHECK(paltab_update_end(buf, buf + sizeof buf) == 0, "256 entries in 32 bytes: NULL");
    }

    /* the generations never 0 */
    t.gen = 0xFFFFFFFFu;
    CHECK(paltab_next_gen(&t) == 1, "the generation skips 0");

    printf("test_pal: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
