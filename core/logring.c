/* SPDX-License-Identifier: MIT */
/*
 * logring.c - the VxD's log ring (logring.h).
 */
#include "logring.h"

void nv50_logring_init(struct nv50_logring *r, void *buf, u32 size)
{
    u32 p = 64;
    r->buf = NULL;
    r->size = r->head = r->oldest = r->lines = r->cleared = 0;
    if (!buf || size < 64) return;
    while (p <= size / 2) p <<= 1;
    r->buf = (u8 *)buf;
    r->size = p;
}

/* "before": a is behind b (modulo 2^32, the distance below 2^31) */
static nv_bool behind(u32 a, u32 b)
{
    u32 d = b - a;
    return d != 0 && d < 0x80000000u;
}

/* Room for one more byte: the oldest line goes when the ring is full. The
 * scan stops at the line's '\n' or at head (a line as long as the ring:
 * then everything goes). */
static void make_room(struct nv50_logring *r)
{
    u32 mask = r->size - 1;
    if (r->head - r->oldest < r->size) return;
    while (r->oldest != r->head) {
        u8 c = r->buf[r->oldest & mask];
        r->oldest++;
        if (c == '\n') break;
    }
}

static void put(struct nv50_logring *r, u8 c)
{
    make_room(r);
    r->buf[r->head & (r->size - 1)] = c;
    r->head++;
    if (c == '\n') r->lines++;
}

u32 nv50_logring_stamp(u32 ms, char *out)
{
    char tmp[16];
    u32 n = 0, len = 0, s = ms / 1000u, f = ms % 1000u;
    tmp[n++] = (char)('0' + f % 10u);
    tmp[n++] = (char)('0' + f / 10u % 10u);
    tmp[n++] = (char)('0' + f / 100u);
    tmp[n++] = '.';
    do {
        tmp[n++] = (char)('0' + s % 10u);
        s /= 10u;
    } while (s);
    while (n + len < NV50_LOG_STAMP_LEN - 1u) out[len++] = ' ';
    while (n) out[len++] = tmp[--n];
    out[len++] = ' ';
    return len;
}

u32 nv50_logring_text(struct nv50_logring *r, u32 ms, const char *text, u32 n, u32 *bol)
{
    u32 i, j, lines = 0, slen = 0;
    char stamp[16];
    if (!r->buf) return 0;
    for (i = 0; i < n; i++) {
        u8 c = (u8)text[i];
        if (c == '\r' || c == 0) continue;
        if (*bol) {
            if (!slen) slen = nv50_logring_stamp(ms, stamp);
            for (j = 0; j < slen; j++) put(r, (u8)stamp[j]);
            *bol = 0;
        }
        put(r, c);
        if (c == '\n') {
            *bol = 1;
            lines++;
        }
    }
    return lines;
}

void nv50_logring_end(struct nv50_logring *r, u32 *bol)
{
    if (!r->buf || *bol) return;
    put(r, '\n');
    *bol = 1;
}

void nv50_logring_raw(struct nv50_logring *r, const char *s, u32 n)
{
    u32 i;
    if (!r->buf) return;
    for (i = 0; i < n; i++) put(r, (u8)s[i]);
}

u32 nv50_logring_copy(const struct nv50_logring *r, u32 *pos, u8 *dst, u32 max, u32 *lost)
{
    u32 p = *pos, n = 0, mask;
    *lost = 0;
    if (!r->buf) return 0;
    if (behind(p, r->oldest)) {
        *lost = r->oldest - p;
        p = r->oldest;
    } else if (behind(r->head, p)) {
        *lost = NV50_LOG_LOST_RESET;
        p = r->oldest;
    }
    mask = r->size - 1;
    while (n < max && p != r->head) dst[n++] = r->buf[p++ & mask];
    *pos = p;
    return n;
}

void nv50_logring_clear(struct nv50_logring *r)
{
    r->oldest = r->head;
    r->cleared++;
}
