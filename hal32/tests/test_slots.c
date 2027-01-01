/* SPDX-License-Identifier: MIT */
/*
 * test_slots.c - hal32/slots.h against a whole walk of the table: through
 * random takes and releases, made the way surface.c, texture.c and
 * context.c make them, a new entry gets the lowest free slot, every slot in
 * use lies below `top`, and `top` is the last of them + 1.
 */
#include <stdio.h>
#include "slots.h"

#define N 500u

static unsigned char used[N];
static struct slots s;

static u32 rng = 4711;
static u32 rnd(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

static u32 find(void)
{
    u32 i;
    for (i = s.low; i < s.top && used[i]; i++) ;
    s.low = i;
    return i;
}

int main(void)
{
    u32 op, n = 0, full = 0, empty = 0, peak = 0;
    int fails = 0;
    for (op = 0; op < 200000 && fails < 10; op++) {
        u32 i, first = N, last = 0;
        int fill = (op / 2000) % 2 == 0;            /* fills up, then runs empty */
        for (i = N; i-- > 0;) {
            if (!used[i]) first = i;
            else if (!last) last = i + 1;
        }
        if (s.top != last) { fails++; printf("FAIL op %u: top %u, the last in use + 1 is %u\n", op, s.top, last); }
        if (rnd() % 100 < (fill ? 80u : 20u)) {
            i = find();
            if (i != first) { fails++; printf("FAIL op %u: slot %u, the lowest free is %u\n", op, i, first); }
            if (i == N) { full++; continue; }
            if (rnd() % 10 == 0) continue;          /* the creation failed: nothing taken */
            used[i] = 1;
            slots_took(&s, i);
            if (++n > peak) peak = n;
        } else {
            i = rnd() % N;
            while (n && !used[i]) i = (i + 1) % N;
            if (!n) { empty++; continue; }
            used[i] = 0;
            n--;
            slots_freed(&s, i);
            while (s.top && !used[s.top - 1]) s.top--;
        }
    }
    if (!full || !empty) { fails++; printf("FAIL full %u times, empty %u times: both were to happen\n", full, empty); }
    printf("test_slots: %u steps, full %u times, empty %u times, %d failure(s)\n", op, full, empty, fails);
    return fails != 0;
}
