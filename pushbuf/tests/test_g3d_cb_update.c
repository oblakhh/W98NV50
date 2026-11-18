/* SPDX-License-Identifier: MIT */
/* test_g3d_cb_update.c - g3d_cb_update, the constant upload sent as a
 * difference (2026-11-09): a model of the four buffers runs the CB_ADDR /
 * CB_DATA methods each upload emits, and after every upload of a random
 * sequence (sets that change a little, a lot, not at all, shrink, grow
 * past the old size, zero fills of the bound size) the modelled buffer
 * must hold exactly what g3d_cb_data would have left there: the data,
 * then zeros up to max(words, fill), the rest as before; the shadow must
 * equal the model; nothing else may be emitted. */
#include "pb.h"
#include "g3d.h"
#include "hw/nv50_3d.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fails++; if (fails < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define WORDS 1024u
static u32 ring[1u << 18], ib[64], fence[1024], ctrl[1024];
static u32 model[4][WORDS], want[4][WORDS], shadow[4][WORDS], data[WORDS];

static u32 rng = 4242;
static u32 rnd(void)
{
    rng = rng * 1103515245u + 12345u;
    return rng >> 8;
}

/* run [0, end) of the ring on the model; returns the CB_DATA words seen */
static u32 run(u32 end)
{
    u32 i = 0, addr_buf = 0, addr_off = 0, seen = 0;
    while (i < end) {
        u32 h = ring[i], n = (h >> 18) & 0x7ff, m = h & 0x1ffc, j;
        int ni = (h >> 29) == 2;
        CHECK(((h >> 13) & 7) == NV50_SUBCH_3D);
        for (j = 0; j < n; j++) {
            u32 mt = ni ? m : m + 4 * j, v = ring[i + 1 + j];
            if (mt == NV50_3D_CB_ADDR) {
                addr_buf = v & 0x7f;
                addr_off = v >> 8;
            } else if (mt == NV50_3D_CB_DATA(0)) {
                CHECK(addr_buf < 4 && addr_off < WORDS);
                if (addr_buf < 4 && addr_off < WORDS) model[addr_buf][addr_off] = v;
                addr_off++;
                seen++;
            } else {
                CHECK(!"a method other than CB_ADDR / CB_DATA");
            }
        }
        i += 1 + n;
    }
    return seen;
}

int main(void)
{
    struct pb p;
    u32 round, buf, i;
    unsigned long long sent_sum = 0, full_sum = 0;
    for (buf = 0; buf < 4; buf++)
        for (i = 0; i < WORDS; i++) model[buf][i] = want[buf][i] = shadow[buf][i] = 0xDEAD0000u + i;
    for (round = 0; round < 20000; round++) {
        u32 r = rnd() % 100, words, fill, sent, seen, total, k;
        buf = rnd() % 4;
        words = 1 + rnd() % 400;
        fill = (rnd() & 1) ? 0 : (rnd() % 2 ? 64 : (1 + rnd() % WORDS));
        if (words > WORDS) words = WORDS;
        if (fill > WORDS) fill = WORDS;
        /* the data: the buffer's current contents changed in a few places,
         * changed everywhere, or not at all */
        for (i = 0; i < words; i++) data[i] = want[buf][i];
        if (r < 50)
            for (k = rnd() % 6; k; k--) data[rnd() % words] = rnd();
        else if (r < 70)
            for (i = 0; i < words; i++) data[i] = rnd();
        else if (r < 80)
            for (i = rnd() % words; i < words && i < 40; i++) data[i] = 0;    /* zeros where words were */
        total = fill > words ? fill : words;
        for (i = 0; i < total; i++) want[buf][i] = i < words ? data[i] : 0;
        if (round < 4) {                    /* the first uploads of each buffer: everything (shadow unknown) */
            pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32, (volatile u8 *)ctrl, fence,
                         0x4000000ull, 3);
            g3d_cb_data(&p, buf, 0, data, words, fill);
            run(p.cur);
            for (i = 0; i < total; i++) shadow[buf][i] = want[buf][i];
            continue;
        }
        pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32, (volatile u8 *)ctrl, fence,
                     0x4000000ull, 3);
        sent = g3d_cb_update(&p, buf, shadow[buf], data, words, fill);
        seen = run(p.cur);
        CHECK(sent == seen);
        CHECK(sent <= total);
        sent_sum += sent;
        full_sum += total;
        for (k = 0; k < 4; k++) {
            CHECK(!memcmp(model[k], want[k], sizeof model[k]));
            CHECK(!memcmp(shadow[k], want[k], sizeof shadow[k]) || k != buf);
        }
        if (r >= 80 && r < 90) {            /* the same upload again: nothing to send */
            pb_init_ptrs(&p, ring, 0x2000000ull, sizeof ring, ib, 0x3000000ull, 32, (volatile u8 *)ctrl, fence,
                         0x4000000ull, 3);
            CHECK(g3d_cb_update(&p, buf, shadow[buf], data, words, fill) == 0);
            CHECK(p.cur == 0);
        }
    }
    printf("test_g3d_cb_update: %llu of %llu words sent (%.1f %%)\n", sent_sum, full_sum,
           full_sum ? 100.0 * (double)sent_sum / (double)full_sum : 0.0);
    if (fails) return 1;
    printf("test_g3d_cb_update: ok\n");
    return 0;
}
