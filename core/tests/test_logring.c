/* SPDX-License-Identifier: MIT */
/* test_logring.c - the VxD's log ring (core/logring.c): stamps, lines in
 * pieces, overwriting whole lines, readers that fall behind or come from
 * another ring, clear, position wrap at 2^32; and the LOG_* layouts of
 * api.h. No hardware.
 *
 * Self-contained (no testcore.h, no fake card): tools/gen/watcom_check.py
 * also builds it with Open Watcom for Linux (wcc386 -bt=linux) and runs
 * it, so the ring is tested as the VxD's compiler builds it. */
#include "logring.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { unsigned long a_ = (unsigned long)(a), b_ = (unsigned long)(b); \
    if (a_ != b_) { fails++; fprintf(stderr, "FAIL %s:%d: %s == %lu, expected %s == %lu\n", \
                                     __FILE__, __LINE__, #a, a_, #b, b_); } } while (0)

static u8 mem[4096];
static char out[8192];

/* everything from *pos into out (NUL-terminated); returns the bytes */
static u32 drain(const struct nv50_logring *r, u32 *pos, u32 *lost)
{
    u32 n = 0, got, l = 0;
    *lost = 0;
    do {
        got = nv50_logring_copy(r, pos, (u8 *)out + n, 7, &l);     /* small pieces, as the VxD's */
        if (l) *lost = l;
        n += got;
    } while (got && n + 7 < sizeof out);
    out[n] = 0;
    return n;
}

static void line(struct nv50_logring *r, u32 ms, const char *s)
{
    u32 bol = 1;
    nv50_logring_text(r, ms, s, (u32)strlen(s), &bol);
    nv50_logring_end(r, &bol);
}

static void test_abi(void)
{
    CHECK_EQ(NV50_IOCTL_LOG_WRITE, 0x60);
    CHECK_EQ(NV50_IOCTL_LOG_READ, 0x61);
    CHECK_EQ(sizeof(struct nv50_log_write_in), 16);
    CHECK_EQ(sizeof(struct nv50_log_write_out), 16);
    CHECK_EQ(sizeof(struct nv50_log_read_in), 8);
    CHECK_EQ(sizeof(struct nv50_log_read_out), 40);
    CHECK_EQ(NV50CORE_API_VERSION, 10);      /* new calls only: no bump */
}

static void test_stamp(void)
{
    char s[16];
    u32 n = nv50_logring_stamp(12345, s);
    s[n] = 0;
    CHECK_EQ(n, NV50_LOG_STAMP_LEN);
    CHECK(strcmp(s, "   12.345 ") == 0);
    n = nv50_logring_stamp(7, s);
    s[n] = 0;
    CHECK(strcmp(s, "    0.007 ") == 0);
    n = nv50_logring_stamp(4294967295u, s);    /* 4294967.295 s: wider, not cut */
    s[n] = 0;
    CHECK(strcmp(s, "4294967.295 ") == 0);
}

static void test_lines(void)
{
    struct nv50_logring r;
    u32 pos = 0, lost = 1, bol = 1, n;
    nv50_logring_init(&r, mem, sizeof mem);
    CHECK_EQ(r.size, 4096);
    CHECK_EQ(nv50_logring_text(&r, 1500, "a\r\nb", 4, &bol), 1);
    CHECK_EQ(bol, 0);
    CHECK_EQ(nv50_logring_text(&r, 1600, "c\nd\n", 4, &bol), 2);   /* "b" continues: no stamp before c */
    CHECK_EQ(bol, 1);
    nv50_logring_end(&r, &bol);                 /* closed already: nothing */
    CHECK_EQ(r.lines, 3);
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, 0);
    CHECK(strcmp(out, "    1.500 a\n    1.500 bc\n    1.600 d\n") == 0);
    CHECK_EQ(n, r.head);
    CHECK_EQ(pos, r.head);
    CHECK_EQ(drain(&r, &pos, &lost), 0);        /* nothing new */
    line(&r, 2000, "no newline");
    CHECK_EQ(drain(&r, &pos, &lost), 21);
    CHECK(strcmp(out, "    2.000 no newline\n") == 0);
    bol = 1;                                    /* NUL bytes are dropped */
    nv50_logring_text(&r, 0, "x\0y\n", 4, &bol);
    drain(&r, &pos, &lost);
    CHECK(strcmp(out, "    0.000 xy\n") == 0);
}

/* A full ring loses whole lines from the front; a reader behind is told. */
static void test_overwrite(void)
{
    struct nv50_logring r;
    u32 pos = 0, lost, i, n;
    char text[32];
    nv50_logring_init(&r, mem, 1000);           /* rounds down to 512 */
    CHECK_EQ(r.size, 512);
    for (i = 0; i < 100; i++) {                 /* 100 lines of 10 + 10 bytes: 2000 bytes */
        sprintf(text, "line %04lu", (unsigned long)i);
        line(&r, i, text);
    }
    CHECK_EQ(r.head, 2000);
    CHECK(r.head - r.oldest <= 512);
    CHECK(r.head - r.oldest > 512 - 20);
    CHECK_EQ(r.oldest % 20, 0);                 /* at a line start */
    CHECK_EQ(r.lines, 100);
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, r.oldest);
    CHECK_EQ(n, r.head - r.oldest);
    CHECK(strncmp(out, "    0.0", 7) == 0);     /* starts with a stamp */
    CHECK(strstr(out, "line 0099\n") != NULL);
    CHECK(strstr(out, "line 0074") == NULL);    /* 25 lines = 500 bytes kept, 512 room */
    CHECK(strstr(out, "line 0075\n") == out + 10);
    /* a line longer than the ring: everything before it goes, the end of
     * it stays (never more than the ring holds) */
    {
        static char big[700];
        memset(big, 'z', sizeof big - 1);
        big[sizeof big - 1] = 0;
        line(&r, 5, big);
        CHECK(r.head - r.oldest <= 512);
    }
}

static void test_readers(void)
{
    struct nv50_logring r;
    u32 pos, lost, n;
    nv50_logring_init(&r, mem, 256);
    line(&r, 1, "one");
    line(&r, 2, "two");
    /* a position after head: another ring (the VxD reloaded) */
    pos = r.head + 100;
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, NV50_LOG_LOST_RESET);
    CHECK_EQ(n, r.head);
    CHECK_EQ(pos, r.head);
    /* clear: what was held goes; a reader from before is told it lost it */
    pos = 0;
    nv50_logring_clear(&r);
    CHECK_EQ(r.oldest, r.head);
    CHECK_EQ(r.cleared, 1);
    line(&r, 3, "three");
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, 28);
    CHECK(strcmp(out, "    0.003 three\n") == 0);
    /* no ring: every call does nothing */
    nv50_logring_init(&r, NULL, 4096);
    line(&r, 1, "lost");
    pos = 0;
    CHECK_EQ(drain(&r, &pos, &lost), 0);
    nv50_logring_init(&r, mem, 63);
    CHECK(r.buf == NULL);
}

/* Positions wrap at 2^32: reading across the wrap, behind and ahead. */
static void test_wrap(void)
{
    struct nv50_logring r;
    u32 pos, lost, n;
    nv50_logring_init(&r, mem, 256);
    r.head = r.oldest = 0xFFFFFFF0u;
    line(&r, 1, "across the wrap");
    CHECK(r.head < 0x100);
    pos = 0xFFFFFFF0u;
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, 0);
    CHECK_EQ(n, 26);
    CHECK(strcmp(out, "    0.001 across the wrap\n") == 0);
    CHECK_EQ(pos, r.head);
    pos = 0xFFFFFF00u;                          /* behind oldest across the wrap */
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, 0xF0);
    CHECK_EQ(n, 26);
}

/* The VxD's early ring (static, before _PageAllocate) moved into the big
 * one: what it held arrives unchanged, lines and stamps counted once. */
static void test_move(void)
{
    static u8 small[128];
    struct nv50_logring e, r;
    u32 pos, lost, n, got;
    char tmp[64];
    nv50_logring_init(&e, small, sizeof small);
    line(&e, 0, "control: first message 00");
    line(&e, 0, "control: first message 1b");
    line(&e, 0, "control: first message 22");
    line(&e, 0, "control: first message 02");           /* 4 x 37 > 128: the first is gone */
    CHECK_EQ(e.lines, 4);
    nv50_logring_init(&r, mem, sizeof mem);
    pos = e.oldest;
    while ((got = nv50_logring_copy(&e, &pos, (u8 *)tmp, sizeof tmp, &lost)) != 0)
        nv50_logring_raw(&r, tmp, got);
    CHECK_EQ(r.lines, 3);
    line(&r, 1234, "log: ring of 4 KB");
    pos = 0;
    n = drain(&r, &pos, &lost);
    CHECK_EQ(lost, 0);
    CHECK(strcmp(out, "    0.000 control: first message 1b\n    0.000 control: first message 22\n"
                      "    0.000 control: first message 02\n    1.234 log: ring of 4 KB\n") == 0);
    CHECK_EQ(n, r.head);
}

int main(void)
{
    test_abi();
    test_stamp();
    test_lines();
    test_overwrite();
    test_readers();
    test_wrap();
    test_move();
    if (fails) {
        fprintf(stderr, "test_logring: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_logring: ok\n");
    return 0;
}
