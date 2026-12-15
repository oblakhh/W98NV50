/* SPDX-License-Identifier: MIT */
/* pkg.c - see pkg.h. */
#include "pkg.h"
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- buffer */

void ci_buf_init(struct ci_buf *b)
{
    b->p = NULL;
    b->len = b->cap = 0;
    b->oom = 0;
}

void ci_buf_free(struct ci_buf *b)
{
    free(b->p);
    ci_buf_init(b);
}

void ci_put(struct ci_buf *b, const void *data, u32 len)
{
    if (b->oom || !len) return;
    if (b->len + len < b->len) { b->oom = 1; return; }
    if (b->len + len > b->cap) {
        u32 cap = b->cap ? b->cap : 4096u;
        char *np;
        while (cap < b->len + len) {
            if (cap > 0x7fffffffu) { b->oom = 1; return; }
            cap *= 2u;
        }
        np = (char *)realloc(b->p, cap);
        if (!np) { b->oom = 1; return; }
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->len, data, len);
    b->len += len;
}

void ci_puts(struct ci_buf *b, const char *s)
{
    ci_put(b, s, (u32)strlen(s));
}

static void pad(struct ci_buf *b, char c, u32 n)
{
    while (n--) ci_put(b, &c, 1);
}

void ci_wrap(struct ci_buf *b, const char *s, u32 len, u32 width)
{
    u32 i = 0;
    if (width < 8u) width = 8u;
    while (i < len) {
        u32 e = i, ind = 0, at, room;
        while (e < len && s[e] != '\n') e++;
        while (i + ind < e && s[i + ind] == ' ') ind++;
        ind += 2u;
        if (ind > width / 2u) ind = width / 2u;
        room = width;
        at = i;
        while (e - at > room) {
            /* s[cut] is the first character that does not fit: the last
             * space up to it ends the line, a word longer than the room
             * is cut */
            u32 cut = at + room, k = cut, next = cut;
            while (k > at && s[k] != ' ') k--;
            if (k > at) {
                next = k;
                while (k > at && s[k - 1u] == ' ') k--;
            }
            if (k == at) { k = cut; next = cut; }
            ci_put(b, s + at, k - at);
            ci_puts(b, "\n");
            while (next < e && s[next] == ' ') next++;
            pad(b, ' ', ind);
            at = next;
            room = width - ind;
        }
        ci_put(b, s + at, e - at);
        if (e < len) ci_puts(b, "\n");
        i = e + 1u;
    }
}

/* one converted field: right-aligned in `width` unless `left` */
static void field(struct ci_buf *b, const char *s, u32 len, u32 width, int left, char padc)
{
    if (!left && len < width) pad(b, padc, width - len);
    ci_put(b, s, len);
    if (left && len < width) pad(b, ' ', width - len);
}

void ci_vprintf(struct ci_buf *b, const char *fmt, va_list ap)
{
    static const char hex[] = "0123456789abcdef";
    while (*fmt) {
        const char *q = fmt;
        char num[16];
        u32 width = 0, n, v;
        int left = 0;
        char padc = ' ';
        while (*q && *q != '%') q++;
        ci_put(b, fmt, (u32)(q - fmt));
        if (!*q) break;
        q++;
        if (*q == '-') { left = 1; q++; }
        if (*q == '0') { padc = '0'; q++; }
        while (*q >= '0' && *q <= '9') width = width * 10u + (u32)(*q++ - '0');
        n = 0;
        switch (*q) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            field(b, s, (u32)strlen(s), width, left, ' ');
            break;
        }
        case 'c':
            num[0] = (char)va_arg(ap, int);
            field(b, num, 1, width, left, ' ');
            break;
        case 'u':
        case 'x':
            v = va_arg(ap, u32);
            do {
                num[sizeof num - 1 - n++] = *q == 'x' ? hex[v & 15u] : (char)('0' + v % 10u);
                v = *q == 'x' ? v >> 4 : v / 10u;
            } while (v);
            field(b, num + sizeof num - n, n, width, left, padc);
            break;
        case 'd': {
            s32 sv = va_arg(ap, s32);
            v = sv < 0 ? 0u - (u32)sv : (u32)sv;
            do { num[sizeof num - 1 - n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
            if (sv < 0) num[sizeof num - 1 - n++] = '-';
            field(b, num + sizeof num - n, n, width, left, padc);
            break;
        }
        case '%':
            ci_put(b, "%", 1);
            break;
        default:                        /* not in the subset: shown as it is */
            ci_put(b, "%", 1);
            if (!*q) return;
            ci_put(b, q, 1);
            break;
        }
        fmt = q + 1;
    }
}

void ci_printf(struct ci_buf *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ci_vprintf(b, fmt, ap);
    va_end(ap);
}

/* ---------------------------------------------------------------- CRC-32 */

u32 ci_crc32(u32 crc, const u8 *p, u32 len)
{
    static u32 table[256];
    static int ready;
    u32 i;
    if (!ready) {
        for (i = 0; i < 256u; i++) {
            u32 c = i, k;
            for (k = 0; k < 8u; k++) c = (c & 1u) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    crc = ~crc;
    for (i = 0; i < len; i++) crc = table[(crc ^ p[i]) & 0xffu] ^ (crc >> 8);
    return ~crc;
}

/* ---------------------------------------------------------------- SHA-256 */

static const u32 sha_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32u - (n))))

static void sha_block(u32 h[8], const u8 *p)
{
    u32 w[64], a, bb, c, d, e, f, g, hh, i;
    for (i = 0; i < 16u; i++)
        w[i] = (u32)p[i * 4] << 24 | (u32)p[i * 4 + 1] << 16 | (u32)p[i * 4 + 2] << 8 | (u32)p[i * 4 + 3];
    for (i = 16; i < 64u; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; bb = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (i = 0; i < 64u; i++) {
        u32 t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

void ci_sha256(const u8 *p, u32 len, u8 out[32])
{
    u32 h[8], i, rest;
    u8 last[128];
    h[0] = 0x6a09e667u; h[1] = 0xbb67ae85u; h[2] = 0x3c6ef372u; h[3] = 0xa54ff53au;
    h[4] = 0x510e527fu; h[5] = 0x9b05688cu; h[6] = 0x1f83d9abu; h[7] = 0x5be0cd19u;
    for (i = 0; i + 64u <= len; i += 64u) sha_block(h, p + i);
    rest = len - i;
    memset(last, 0, sizeof last);
    if (rest) memcpy(last, p + i, rest);
    last[rest] = 0x80;
    {
        u32 n = rest + 1u + 8u <= 64u ? 64u : 128u;
        /* the length in bits, big-endian, in the last 8 bytes: len < 2^32 bytes */
        last[n - 5] = (u8)(len >> 29);
        last[n - 4] = (u8)(len >> 21);
        last[n - 3] = (u8)(len >> 13);
        last[n - 2] = (u8)(len >> 5);
        last[n - 1] = (u8)(len << 3);
        sha_block(h, last);
        if (n == 128u) sha_block(h, last + 64);
    }
    for (i = 0; i < 8u; i++) {
        out[i * 4] = (u8)(h[i] >> 24);
        out[i * 4 + 1] = (u8)(h[i] >> 16);
        out[i * 4 + 2] = (u8)(h[i] >> 8);
        out[i * 4 + 3] = (u8)h[i];
    }
}

void ci_sha256_hex(const u8 *p, u32 len, char out[65])
{
    static const char hex[] = "0123456789abcdef";
    u8 d[32];
    u32 i;
    ci_sha256(p, len, d);
    for (i = 0; i < 32u; i++) {
        out[i * 2] = hex[d[i] >> 4];
        out[i * 2 + 1] = hex[d[i] & 15u];
    }
    out[64] = 0;
}

/* ---------------------------------------------------------------- ZIP (PKWARE APPNOTE 6.3, stored) */

static void le16(struct ci_buf *b, u32 v)
{
    u8 x[2];
    x[0] = (u8)v; x[1] = (u8)(v >> 8);
    ci_put(b, x, 2);
}

static void le32(struct ci_buf *b, u32 v)
{
    le16(b, v & 0xffffu);
    le16(b, v >> 16);
}

u16 ci_dos_date(u32 year, u32 month, u32 day)
{
    if (year < 1980u || year > 2107u || month < 1u || month > 12u || day < 1u || day > 31u) return 0x21;
    return (u16)(((year - 1980u) << 9) | (month << 5) | day);
}

u16 ci_dos_time(u32 hour, u32 minute, u32 second)
{
    if (hour > 23u || minute > 59u || second > 59u) return 0;
    return (u16)((hour << 11) | (minute << 5) | (second / 2u));
}

int ci_zip(struct ci_buf *out, const struct ci_zip_entry *e, u32 n, u16 dos_time, u16 dos_date)
{
    u32 base = out->len, i, cd_start, cd_size, *offs, *crcs;
    if (n > 0xfffeu) return -1;
    offs = (u32 *)malloc((n ? n : 1u) * sizeof(u32) * 2u);
    if (!offs) { out->oom = 1; return -1; }
    crcs = offs + n;
    for (i = 0; i < n; i++) {
        u32 nl = (u32)strlen(e[i].name);
        if (nl > 0xffffu || e[i].len > 0x7fffffffu) { free(offs); return -1; }
        offs[i] = out->len - base;
        crcs[i] = ci_crc32(0, e[i].data, e[i].len);
        le32(out, 0x04034b50u);         /* local file header */
        le16(out, 10);                  /* version needed: 1.0 */
        le16(out, 0);                   /* flags */
        le16(out, 0);                   /* stored */
        le16(out, dos_time);
        le16(out, dos_date);
        le32(out, crcs[i]);
        le32(out, e[i].len);            /* compressed size */
        le32(out, e[i].len);            /* uncompressed size */
        le16(out, nl);
        le16(out, 0);                   /* extra field length */
        ci_put(out, e[i].name, nl);
        ci_put(out, e[i].data, e[i].len);
    }
    cd_start = out->len - base;
    for (i = 0; i < n; i++) {
        u32 nl = (u32)strlen(e[i].name);
        le32(out, 0x02014b50u);         /* central directory header */
        le16(out, 10);                  /* made by: MS-DOS, 1.0 */
        le16(out, 10);
        le16(out, 0);
        le16(out, 0);
        le16(out, dos_time);
        le16(out, dos_date);
        le32(out, crcs[i]);
        le32(out, e[i].len);
        le32(out, e[i].len);
        le16(out, nl);
        le16(out, 0);                   /* extra */
        le16(out, 0);                   /* comment */
        le16(out, 0);                   /* disk number start */
        le16(out, 0);                   /* internal attributes */
        le32(out, 0);                   /* external attributes */
        le32(out, offs[i]);
        ci_put(out, e[i].name, nl);
    }
    cd_size = out->len - base - cd_start;
    le32(out, 0x06054b50u);             /* end of central directory */
    le16(out, 0);
    le16(out, 0);
    le16(out, n);
    le16(out, n);
    le32(out, cd_size);
    le32(out, cd_start);
    le16(out, 0);                       /* comment length */
    free(offs);
    return out->oom ? -1 : 0;
}
