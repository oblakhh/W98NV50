/* SPDX-License-Identifier: MIT */
/*
 * test_sb.c - hal32/d3d/sb.h, the state-block arena: two recordings
 * interleaved token by token equal the two recorded one after the other;
 * compaction during an interleaved recording; a full arena marks only the
 * growing block broken; delete and forget of a recording block; and a
 * random run of begins, appends, deletes and forgets over three contexts
 * against a model of what each block must hold.
 */
#include <stdio.h>
#include <string.h>
#include "d3d/sb.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static u8 mem[1u << 16];
static struct sb_arena A;

static void token(u8 *t, u32 n, u32 seed)
{
    u32 i;
    for (i = 0; i < n; i++) t[i] = (u8)(seed * 31 + i * 7 + 1);
}

static int same(int i, const u8 *want, u32 n)
{
    return A.e[i].live && A.e[i].len == n && !memcmp(A.mem + A.e[i].off, want, n);
}

static void test_interleaved(void)
{
    u8 t[64], w1[2048], w2[2048];
    u32 n1 = 0, n2 = 0, k;
    int a, b;
    sb_init(&A, mem, 4096);
    a = sb_begin(&A, 1, 7);
    b = sb_begin(&A, 2, 7);             /* another context, the same handle */
    CHECK(a >= 0 && b >= 0 && a != b, "two recordings at once");
    for (k = 0; k < 40; k++) {
        u32 n = 8 + (k * 5) % 24;
        token(t, n, k);
        CHECK(sb_append(&A, (k & 1) ? b : a, t, n), "append %u", k);
        if (k & 1) { memcpy(w2 + n2, t, n); n2 += n; }
        else { memcpy(w1 + n1, t, n); n1 += n; }
    }
    CHECK(same(a, w1, n1), "interleaved: block 1 as recorded alone (%u bytes)", n1);
    CHECK(same(b, w2, n2), "interleaved: block 2 as recorded alone (%u bytes)", n2);
    CHECK(sb_find(&A, 1, 7) == a && sb_find(&A, 2, 7) == b && sb_find(&A, 3, 7) < 0, "found by context and handle");
}

static void test_compaction(void)
{
    u8 t[64], w1[512], w2[512];
    u32 n1 = 0, n2 = 0, k;
    int x, y, a, b;
    sb_init(&A, mem, 400);
    x = sb_begin(&A, 9, 1);             /* blocks that go, leaving gaps */
    token(t, 60, 100);
    sb_append(&A, x, t, 60);
    y = sb_begin(&A, 9, 2);
    token(t, 60, 101);
    sb_append(&A, y, t, 60);
    a = sb_begin(&A, 1, 5);
    b = sb_begin(&A, 2, 5);
    sb_delete(&A, x);
    for (k = 0; k < 16; k++) {
        u32 n = 12 + k % 5;
        if (k == 3) sb_delete(&A, y);   /* more room while they record */
        token(t, n, k);
        CHECK(sb_append(&A, (k & 1) ? b : a, t, n), "append %u with compactions (top %u)", k, A.top);
        if (k & 1) { memcpy(w2 + n2, t, n); n2 += n; }
        else { memcpy(w1 + n1, t, n); n1 += n; }
    }
    CHECK(same(a, w1, n1) && !A.e[a].broken, "compaction: block 1 whole");
    CHECK(same(b, w2, n2) && !A.e[b].broken, "compaction: block 2 whole");
    CHECK(A.top <= 400, "within the arena");
}

static void test_full(void)
{
    u8 t[100], w[400];
    u32 n = 0, k;
    int a, b;
    sb_init(&A, mem, 300);
    a = sb_begin(&A, 1, 1);
    for (k = 0; k < 2; k++) {
        token(t, 100, k);
        sb_append(&A, a, t, 100);
        memcpy(w + n, t, 100);
        n += 100;
    }
    b = sb_begin(&A, 2, 1);
    token(t, 90, 9);
    CHECK(sb_append(&A, b, t, 90), "the second block's first 90 bytes fit");
    CHECK(!sb_append(&A, b, t, 90), "the next 90 do not");
    CHECK(A.e[b].broken && A.e[b].len == 90, "the growing block is broken, keeps what it had");
    CHECK(!A.e[a].broken && same(a, w, n), "the other block is untouched");
    CHECK(!sb_append(&A, b, t, 1), "a broken block takes nothing more");
    /* the first block grows again: no room either, only it breaks */
    CHECK(!sb_append(&A, a, t, 50) && A.e[a].broken && A.e[a].len == 200, "the first block broken on its own growth");
}

static void test_delete_forget(void)
{
    u8 t[32];
    int a, b, c, d;
    sb_init(&A, mem, 1000);
    a = sb_begin(&A, 1, 3);
    token(t, 32, 1);
    sb_append(&A, a, t, 32);
    b = sb_begin(&A, 2, 3);
    sb_append(&A, b, t, 32);
    sb_delete(&A, a);                   /* a recording block deleted (STATESETDELETE of the one recording) */
    CHECK(!A.e[a].live && sb_find(&A, 1, 3) < 0, "deleted");
    c = sb_begin(&A, 1, 4);
    CHECK(c == a, "its entry is free again");
    sb_append(&A, c, t, 16);
    d = sb_begin(&A, 1, 5);
    sb_forget_ctx(&A, 1);
    CHECK(!A.e[c].live && !A.e[d].live && A.e[b].live, "forget: the context's blocks go, the other's stay");
    sb_append(&A, b, t, 32);
    CHECK(A.e[b].len == 64, "the other recording goes on");
}

/* random operations against a model */
#define RN 12
static u8 model[RN][4096];
static u32 mlen[RN];
static int midx[RN];                    /* arena entry, -1: none */
static u8 mbroken[RN];

static void test_random(void)
{
    u32 seed = 12345, step;
    int j;
    u8 t[200];
    sb_init(&A, mem, 3000);
    for (j = 0; j < RN; j++) midx[j] = -1;
    for (step = 0; step < 200000 && !fails; step++) {
        u32 r, n;
        seed = seed * 1103515245u + 12345u;
        r = seed >> 8;
        j = (int)(r % RN);
        switch ((r >> 4) % 8) {
        case 0:                         /* begin */
            if (midx[j] >= 0) sb_delete(&A, midx[j]);
            midx[j] = sb_begin(&A, (u32)(j % 3) + 1, (u32)j);
            mlen[j] = 0;
            mbroken[j] = 0;
            break;
        case 1:                         /* delete */
            if (midx[j] >= 0) sb_delete(&A, midx[j]);
            midx[j] = -1;
            break;
        default:                        /* append */
            if (midx[j] < 0 || mbroken[j]) break;
            n = 4 + (r >> 10) % 120;
            token(t, n, step);
            if (sb_append(&A, midx[j], t, n)) {
                memcpy(model[j] + mlen[j], t, n);
                mlen[j] += n;
                if (mlen[j] > 2000) {   /* keep it below the arena: done, a new one next time */
                    sb_delete(&A, midx[j]);
                    midx[j] = -1;
                }
            } else {
                mbroken[j] = 1;
            }
            break;
        }
        if ((r >> 12) % 997 == 0) {     /* a context goes */
            int c = (int)((r >> 20) % 3) + 1, k;
            sb_forget_ctx(&A, (u32)c);
            for (k = 0; k < RN; k++)
                if (k % 3 + 1 == c) midx[k] = -1;
        }
        for (j = 0; j < RN; j++)
            if (midx[j] >= 0)
                CHECK(A.e[midx[j]].len == mlen[j] && A.e[midx[j]].broken == mbroken[j] &&
                          !memcmp(A.mem + A.e[midx[j]].off, model[j], mlen[j]),
                      "random step %u: block %d (len %u, want %u)", step, j, A.e[midx[j]].len, mlen[j]);
        CHECK(A.top <= A.size, "random step %u: top %u", step, A.top);
    }
}

int main(void)
{
    test_interleaved();
    test_compaction();
    test_full();
    test_delete_forget();
    test_random();
    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
