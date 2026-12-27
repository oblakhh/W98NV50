/* SPDX-License-Identifier: MIT */
/* test_shadowfb.c - the shadow framebuffer's bookkeeping (core/shadowfb.c)
 * over a simulated window: page-table entries in an array with the bits a
 * CPU sets, a card, a pool, write-combining buffers that hide what is not
 * drained. Each rule by itself, then a random walk of a program, its flips,
 * the tick, BIOS calls, switches, mode sets and corrupted entries against a
 * model that knows what the program must read.
 *
 * Self-contained: tools/gen/watcom_check.py also builds it with Open Watcom
 * for Linux and runs it. */
#include "shadowfb.h"
#include <stdio.h>
#include <string.h>

static int fails;
static u32 step_no;
#define CHECK(cond) do { if (!(cond)) { fails++; fprintf(stderr, "FAIL %s:%d (step %lu): %s\n", \
                                       __FILE__, __LINE__, (unsigned long)step_no, #cond); } } while (0)
#define CHECK_EQ(a, b) do { unsigned long a_ = (unsigned long)(a), b_ = (unsigned long)(b); \
    if (a_ != b_) { fails++; fprintf(stderr, "FAIL %s:%d (step %lu): %s == %lu, expected %s == %lu\n", \
                                     __FILE__, __LINE__, (unsigned long)step_no, #a, a_, #b, b_); } } while (0)

#define PAGES   NV50_SHADOW_PAGES
#define WORDS   4u                      /* a page's content: enough for two owners of one page */
#define WINDOW  0xFB000000u
#define POOL    0x02000000u             /* pool page k's frame: scattered, POOL + a permutation of k */
#define ATTR    (NV50_PTE_P | NV50_PTE_RW | NV50_PTE_US | 0x080u)       /* LfbWC's PAT bit */
#define DIRECT(p) ((WINDOW + ((p) << 12)) | ATTR)                /* page p's entry as VMM made it */
#define VM1     0xC1000000u
#define VM2     0xC2000000u
#define LFB     0x4103u                 /* clears the memory */
#define KEEP    0xC103u

static struct nv50_shadow sh;
static u32 pte[PAGES], card[PAGES][WORDS], pool[PAGES][WORDS], truth[PAGES][WORDS];
static u32 pool_mapped;                 /* pool pages allocated: a frame past them is freed memory */
static nv_bool wc_window, wc_card;      /* bytes that wait in a write-combining buffer */
static u32 n_card_read, n_card_write, n_zero, n_store, n_report, last_cause, last_page, last_pte;

static u32 pool_frame(u32 k) { return POOL + (((k * 1237u) & (PAGES - 1u)) << 12); }

/* the pool page a frame is, or PAGES */
static u32 pool_index(u32 frame)
{
    static u16 inv[PAGES];
    static nv_bool made;
    u32 k;
    if (!made) {
        for (k = 0; k < PAGES; k++) inv[(pool_frame(k) - POOL) >> 12] = (u16)k;
        made = NV_TRUE;
    }
    if (frame - POOL >= PAGES << 12) return PAGES;
    k = inv[(frame - POOL) >> 12];
    return k < pool_mapped ? k : PAGES;
}

static u32 *mem_of(u32 page)            /* what the program's entry points at; NULL: nowhere good */
{
    u32 k;
    if (!(pte[page] & NV50_PTE_P)) return NULL;
    if ((pte[page] & NV50_PTE_FRAME) == WINDOW + (page << 12)) return card[page];
    k = pool_index(pte[page] & NV50_PTE_FRAME);
    return k < PAGES ? pool[k] : NULL;
}

/* ------------------------------------------------------------ the port */
static u32 p_read(void *c, u32 page) { (void)c; return pte[page]; }
static void p_store(void *c, u32 page, u32 v) { (void)c; n_store++; pte[page] = v; }
static void p_card_read(void *c, u32 page, u32 slot)
{
    (void)c;
    CHECK(!wc_window);                  /* else the read misses the program's last writes */
    CHECK(slot < pool_mapped);
    n_card_read++;
    memcpy(pool[slot], card[page], sizeof pool[slot]);
}
static void p_card_write(void *c, u32 page, u32 slot)
{
    (void)c;
    n_card_write++;
    wc_card = NV_TRUE;
    memcpy(card[page], pool[slot], sizeof card[page]);
}
static void p_zero(void *c, u32 page, u32 slot)
{
    (void)c;
    CHECK(!wc_window);
    CHECK(page >= NV50_SHADOW_VBIOS_PAGES);
    n_zero++;
    wc_card = NV_TRUE;
    memset(card[page], 0, sizeof card[page]);
    memset(pool[slot], 0, sizeof pool[slot]);
}
static void p_drain(void *c) { (void)c; wc_window = wc_card = NV_FALSE; }
static void p_report(void *c, u32 cause, u32 page, u32 v)
{
    (void)c;
    n_report++;
    last_cause = cause;
    last_page = page;
    last_pte = v;
}

/* ------------------------------------------------------------ the program */
static void prog_write(u32 page, u32 w, u32 v)
{
    u32 *m = mem_of(page);
    if (!m) { CHECK(m != NULL); return; }
    pte[page] |= NV50_PTE_A | NV50_PTE_D;
    if (m == card[page]) wc_window = NV_TRUE;
    m[w] = truth[page][w] = v;
}

static void prog_read(u32 page, u32 w)
{
    u32 *m = mem_of(page);
    if (!m) { CHECK(m != NULL); return; }
    pte[page] |= NV50_PTE_A;
    CHECK_EQ(m[w], truth[page][w]);
}

/* the VBIOS or the VDD writes the card itself: every page must be direct */
static void bios_write(u32 page, u32 w, u32 v)
{
    CHECK_EQ(pte[page] & NV50_PTE_FRAME, WINDOW + (page << 12));
    card[page][w] = truth[page][w] = v;
}

/* ------------------------------------------------------------ comparing */
static void view_ok(void)               /* the program reads what it must, everywhere */
{
    u32 page, bad = 0;
    for (page = 0; page < PAGES; page++) {
        u32 *m = mem_of(page);
        if (!m || memcmp(m, truth[page], sizeof truth[page])) bad++;
        /* a clean shadowed page is on the card already */
        else if (m != card[page] && !(pte[page] & NV50_PTE_D) && memcmp(m, card[page], sizeof truth[page])) bad++;
    }
    CHECK_EQ(bad, 0);
}

static void card_ok(u32 first, u32 n)   /* the card has what the program drew */
{
    u32 page, bad = 0;
    CHECK(!wc_card);
    for (page = first; page < first + n; page++)
        if (memcmp(card[page], truth[page], sizeof truth[page])) bad++;
    CHECK_EQ(bad, 0);
}

static void all_direct(void)
{
    u32 page, bad = 0;
    for (page = 0; page < PAGES; page++)
        if ((pte[page] & ~(NV50_PTE_A | NV50_PTE_D)) != DIRECT(page)) bad++;
    CHECK_EQ(bad, 0);
    CHECK_EQ(sh.count, 0);
}

static void sane(void)
{
    const char *why = nv50_shadow_check(&sh);
    if (why) {
        fails++;
        fprintf(stderr, "FAIL (step %lu): %s\n", (unsigned long)step_no, why);
    }
}

/* ------------------------------------------------------------ set-up */
static void reset(u32 limit_kb)
{
    struct nv50_shadow_port port;
    u32 i, w;
    port.ctx = NULL;
    port.pte_read = p_read;
    port.pte_store = p_store;
    port.card_read = p_card_read;
    port.card_write = p_card_write;
    port.zero = p_zero;
    port.drain = p_drain;
    port.report = p_report;
    for (i = 0; i < PAGES; i++) {
        pte[i] = (WINDOW + (i << 12)) | ATTR | (i & 1u ? NV50_PTE_A | NV50_PTE_D : 0);
        for (w = 0; w < WORDS; w++) {
            card[i][w] = truth[i][w] = 0xDE000000u | i << 4 | w;        /* the desktop's leftovers */
            pool[i][w] = 0xBAD00000u | i;
        }
    }
    pool_mapped = 0;
    wc_window = wc_card = NV_FALSE;
    n_card_read = n_card_write = n_zero = n_store = n_report = 0;
    last_cause = last_page = last_pte = 0;
    nv50_shadow_init(&sh, &port, WINDOW, limit_kb);
}

static u32 grow(void)                   /* as the VxD's event does */
{
    u32 f[NV50_SHADOW_PIECE], n = nv50_shadow_pool_want(&sh), i;
    if (!n) return 0;
    for (i = 0; i < n; i++) f[i] = pool_frame(pool_mapped + i);
    CHECK_EQ(nv50_shadow_pool_add(&sh, f, n), n);
    pool_mapped += n;
    return n;
}

static void pool_all(void)
{
    u32 f[NV50_SHADOW_PIECE], i;
    while (pool_mapped < sh.limit) {
        for (i = 0; i < NV50_SHADOW_PIECE; i++) f[i] = pool_frame(pool_mapped + i);
        CHECK_EQ(nv50_shadow_pool_add(&sh, f, NV50_SHADOW_PIECE), NV50_SHADOW_PIECE);
        pool_mapped += NV50_SHADOW_PIECE;
    }
}

static nv_bool release(void)
{
    nv_bool r = nv50_shadow_pool_release(&sh);
    if (r) pool_mapped = 0;             /* a frame of it in an entry is a failure from here on */
    return r;
}

/* A mode set: the hook, the VBIOS (which clears only `vis` pages), function 47. */
static nv_bool set_mode(u32 vm, u32 bx, u32 vis)
{
    u32 i, w;
    nv50_shadow_int10(&sh, vm, 0x4F02u, bx, 0);
    if (!(bx & 0x8000u))
        for (i = 0; i < vis; i++) for (w = 0; w < WORDS; w++) bios_write(i, w, 0);
    return nv50_shadow_mode_done(&sh, vm, NV_TRUE);
}

static u32 take_zero(u32 first, u32 n)  /* the model follows: what was zeroed reads as zero */
{
    u32 i, got = nv50_shadow_take_zero(&sh, first, n);
    for (i = first; i < first + n && i < PAGES; i++)
        if (sh.slot[i] != NV50_SHADOW_DIRECT && !(pte[i] & NV50_PTE_A) && i >= NV50_SHADOW_VBIOS_PAGES)
            memset(truth[i], 0, sizeof truth[i]);
    return got;
}

/* ------------------------------------------------------------ the rules */
static void test_range(void)
{
    u32 f, n;
    nv50_shadow_range(0, 800, 600, &f, &n);             /* 480000 = 117.2 pages */
    CHECK_EQ(f, 0); CHECK_EQ(n, 118);
    nv50_shadow_range(480000, 800, 600, &f, &n);        /* shares page 117 with the one before */
    CHECK_EQ(f, 117); CHECK_EQ(n, 118);
    nv50_shadow_range(6u * 480000u, 800, 600, &f, &n);
    CHECK_EQ(f, 703); CHECK_EQ(f + n, 821);             /* Duke Nukem 3D's seven pages */
    nv50_shadow_range(4096, 1024, 4, &f, &n);
    CHECK_EQ(f, 1); CHECK_EQ(n, 1);
    nv50_shadow_range(4095, 1, 2, &f, &n);
    CHECK_EQ(f, 0); CHECK_EQ(n, 2);
    nv50_shadow_range(12, 832, 600, &f, &n);            /* an odd pitch, a start inside a line */
    CHECK_EQ(f, 0); CHECK_EQ(n, 122);
    nv50_shadow_range((PAGES << 12) - 1024, 1024, 1, &f, &n);
    CHECK_EQ(f, PAGES - 1); CHECK_EQ(n, 1);
    /* implausible: the whole window */
    nv50_shadow_range(0, 0, 600, &f, &n);               CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
    nv50_shadow_range(0, 800, 0, &f, &n);               CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
    nv50_shadow_range(PAGES << 12, 800, 600, &f, &n);   CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
    nv50_shadow_range((PAGES << 12) - 1023, 1024, 1, &f, &n); CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
    nv50_shadow_range(4096, 0xFFFFFFFFu, 2, &f, &n);    CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
    nv50_shadow_range(4096, 0x8000u, 0xFFFFFFFFu, &f, &n); CHECK_EQ(f, 0); CHECK_EQ(n, PAGES);
}

static void test_modes(void)
{
    u32 i;
    reset(16384);
    CHECK(!nv50_shadow_mode_done(&sh, VM1, NV_TRUE));   /* no 4F02h seen before it */
    CHECK_EQ(sh.state, NV50_SHADOW_OFF);
    CHECK(!set_mode(VM1, 0x0103u, 118));                /* banked */
    CHECK(!set_mode(VM1, 0x4013u, 16));                 /* a VGA mode */
    CHECK_EQ(sh.state, NV50_SHADOW_OFF);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    CHECK_EQ(n_store, 0);
    CHECK(set_mode(VM1, LFB, 118));
    CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
    for (i = 0; i < PAGES; i++) if (pte[i] & (NV50_PTE_A | NV50_PTE_D)) break;
    CHECK_EQ(i, PAGES);
    CHECK_EQ(grow(), 64);
    /* the second notice of one mode set drops nothing */
    prog_write(3, 0, 1);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 1);
    CHECK(!nv50_shadow_mode_done(&sh, VM1, NV_TRUE));
    CHECK_EQ(sh.count, 1);
    CHECK(!sh.fresh);
    /* another VM's notice is not ours */
    nv50_shadow_int10(&sh, VM1, 0x4F02u, LFB, 0);
    all_direct();
    CHECK(!nv50_shadow_mode_done(&sh, VM2, NV_TRUE));
    /* the VBIOS refuses: off */
    CHECK(!nv50_shadow_mode_done(&sh, VM1, NV_FALSE));
    CHECK_EQ(sh.state, NV50_SHADOW_OFF);
    /* a text mode while armed */
    CHECK(set_mode(VM1, LFB, 118));
    prog_write(9, 1, 7);
    nv50_shadow_take_used(&sh, 32);
    prog_write(9, 2, 8);
    nv50_shadow_int10(&sh, VM2, 0x0003u, 0, 0);         /* another VM's: not this one's */
    CHECK_EQ(sh.count, 1);
    nv50_shadow_int10(&sh, VM1, 0x0003u, 0, 0);
    CHECK_EQ(sh.state, NV50_SHADOW_OFF);
    all_direct();
    card_ok(0, PAGES);
    CHECK(release());
    CHECK_EQ(n_report, 0);
    sane();
}

static void test_take_clean(void)
{
    u32 i;
    reset(16384);
    set_mode(VM1, KEEP, 118);
    grow();
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);        /* nothing used */
    for (i = 100; i < 140; i++) prog_write(i, i & 3u, i);
    prog_read(200, 1);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 32);       /* a bound a sync point */
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 9);
    CHECK_EQ(n_card_read, 41);
    CHECK_EQ(sh.count, 41);
    CHECK_EQ(pte[100], sh.frame[sh.slot[100]] | (NV50_PTE_P | NV50_PTE_RW | NV50_PTE_US));   /* write-back: no PAT bit */
    view_ok(); sane();
    CHECK_EQ(nv50_shadow_clean(&sh, 0, PAGES), 0);      /* taken is clean */
    /* page 117 belongs to two pictures: copied whole for whichever is shown */
    prog_write(117, 0, 0x11);
    prog_write(117, 3, 0x22);
    prog_write(120, 0, 0x33);
    CHECK_EQ(nv50_shadow_clean(&sh, 0, 118), 1);
    card_ok(0, 118);
    CHECK(card[120][0] != 0x33);
    CHECK_EQ(nv50_shadow_clean(&sh, 117, 118), 1);
    card_ok(0, PAGES);
    CHECK_EQ(nv50_shadow_clean(&sh, 117, 118), 0);      /* shown again, not drawn into */
    CHECK(pte[117] & NV50_PTE_A);
    prog_write(117, 0, 0x44);                           /* the bit comes back */
    CHECK_EQ(nv50_shadow_clean(&sh, 117, 1), 1);
    CHECK_EQ(nv50_shadow_clean(&sh, PAGES - 1, 50), 0); /* cut at the window's end */
    CHECK_EQ(nv50_shadow_clean(&sh, PAGES, 1), 0);
    CHECK_EQ(nv50_shadow_clean(&sh, 0xFFFFFFFFu, 0xFFFFFFFFu), 0);
    CHECK_EQ(n_report, 0);
    /* down and back by use, with what the card has by then */
    prog_write(101, 1, 0x55);
    nv50_shadow_int10(&sh, VM1, 0x0E41u, 0, 0);
    all_direct();
    card_ok(0, PAGES);
    bios_write(101, 2, 0x66);
    prog_read(101, 2);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 1);
    prog_read(101, 1);
    prog_read(101, 2);
    view_ok(); sane();
}

static void test_zero(void)
{
    u32 n;
    reset(16384);
    /* the VBIOS clears the picture only: the rest is the desktop's until the driver zeroes it */
    set_mode(VM1, LFB, 118);
    pool_all();
    CHECK_EQ(card[500][0], 0xDE000000u | 500u << 4);
    prog_write(300, 1, 0x77);                           /* used before: never zeroed */
    n = take_zero(0, 821);
    CHECK_EQ(n, 821 - 64 - 1);
    CHECK_EQ(n_card_read, 0);
    CHECK_EQ(n_zero, n);
    CHECK_EQ(sh.slot[63], NV50_SHADOW_DIRECT);
    CHECK_EQ(sh.slot[300], NV50_SHADOW_DIRECT);
    CHECK_EQ(card[500][0], 0);
    CHECK(!wc_card);
    prog_read(300, 1);
    CHECK_EQ(nv50_shadow_take_read(&sh, 0, 64), 64);
    CHECK_EQ(n_card_read, 64);
    CHECK_EQ(nv50_shadow_clean(&sh, 0, 821), 0);
    view_ok(); card_ok(0, PAGES); sane();
    /* once anything has run it is too late */
    set_mode(VM1, LFB, 118);
    nv50_shadow_take_used(&sh, 8);
    CHECK_EQ(nv50_shadow_take_zero(&sh, 0, PAGES), 0);
    set_mode(VM1, LFB, 118);
    nv50_shadow_clean(&sh, 0, 1);
    CHECK_EQ(nv50_shadow_take_zero(&sh, 0, PAGES), 0);
    set_mode(VM1, LFB, 118);
    nv50_shadow_int10(&sh, VM1, 0x0E41u, 0, 0);
    CHECK_EQ(nv50_shadow_take_zero(&sh, 0, PAGES), 0);
    set_mode(VM1, LFB, 118);
    nv50_shadow_pause(&sh);
    nv50_shadow_resume(&sh);
    CHECK_EQ(nv50_shadow_take_zero(&sh, 0, PAGES), 0);
    /* bit 15: the memory is kept */
    set_mode(VM1, KEEP, 118);
    CHECK_EQ(nv50_shadow_take_zero(&sh, 0, PAGES), 0);
    CHECK_EQ(sh.count, 0);
    view_ok(); sane();
}

static void test_pool(void)
{
    u32 i, f[2];
    reset(600);                                         /* 150 pages */
    CHECK_EQ(sh.limit, 150);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);            /* not armed */
    set_mode(VM1, KEEP, 118);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);        /* no pool: direct */
    CHECK_EQ(grow(), 64);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);            /* 64 free */
    for (i = 0; i < 200; i++) prog_write(i, 0, i);
    CHECK_EQ(nv50_shadow_take_used(&sh, 1), 1);
    CHECK_EQ(grow(), 64);
    CHECK_EQ(nv50_shadow_take_used(&sh, 100), 100);
    CHECK_EQ(grow(), 22);                               /* up to the limit */
    CHECK_EQ(nv50_shadow_take_used(&sh, 100), 49);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    CHECK_EQ(nv50_shadow_take_used(&sh, 100), 0);       /* the rest stays direct, and right */
    for (i = 0; i < 200; i++) prog_write(i, 1, i);
    view_ok(); sane();
    CHECK(!release());                                  /* 150 entries hold its pages */
    f[0] = pool_frame(150);
    CHECK_EQ(nv50_shadow_pool_add(&sh, f, 1), 0);       /* past the limit */
    nv50_shadow_disarm(&sh, NV_FALSE);
    all_direct(); card_ok(0, PAGES);
    CHECK(release());
    CHECK(release());                                   /* nothing left: fine */
    /* an allocation that fails: no more until the next mode set */
    set_mode(VM1, KEEP, 118);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 64);
    nv50_shadow_pool_none(&sh);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    set_mode(VM1, KEEP, 118);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 64);
    /* frames that cannot be */
    f[0] = 0;                    CHECK_EQ(nv50_shadow_pool_add(&sh, f, 1), 0);
    f[0] = 0x01000004u;          CHECK_EQ(nv50_shadow_pool_add(&sh, f, 1), 0);
    f[0] = POOL; f[1] = WINDOW + 0x5000u; CHECK_EQ(nv50_shadow_pool_add(&sh, f, 2), 0);
    CHECK_EQ(sh.pool, 0);
    reset(0);
    set_mode(VM1, LFB, 118);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    reset(0xFFFFFFFFu);
    CHECK_EQ(sh.limit, PAGES);
    CHECK_EQ(n_report, 0);
}

static void arm_with(u32 n)             /* n shadowed dirty pages from page 0 */
{
    u32 i;
    reset(16384);
    set_mode(VM1, KEEP, 118);
    pool_all();
    for (i = 0; i < n; i++) prog_write(i, 0, 0x100u + i);
    CHECK_EQ(nv50_shadow_take_used(&sh, n), n);
    for (i = 0; i < n; i++) prog_write(i, 1, 0x200u + i);
}

static void test_switch(void)
{
    u32 i;
    arm_with(20);
    nv50_shadow_pause(&sh);
    all_direct(); card_ok(0, PAGES);                    /* the VDD's save finds the hidden pages */
    prog_read(5, 0);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);
    CHECK_EQ(nv50_shadow_take_read(&sh, 0, 32), 0);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    nv50_shadow_int10(&sh, VM1, 0x4F05u, 0, 0);         /* the VDD's own bank calls */
    CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
    for (i = 0; i < 20; i++) bios_write(i, 0, 0x900u + i);
    nv50_shadow_resume(&sh);
    CHECK_EQ(n_report, 0);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);        /* the VDD's accesses are not the program's */
    prog_read(5, 0);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 1);
    nv50_shadow_pause(&sh);                             /* a mode set ends a pause */
    set_mode(VM1, KEEP, 118);
    prog_read(5, 0);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 1);
    /* resume without pause: the card is the newer one, said aloud */
    prog_write(5, 0, 1);
    bios_write(6, 0, 2);
    truth[5][0] = card[5][0];
    i = n_card_write;
    nv50_shadow_resume(&sh);
    CHECK_EQ(n_card_write, i);
    CHECK_EQ(n_report, 1);
    CHECK_EQ(last_cause, NV50_SHADOW_C_RESTORE);
    CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
    all_direct(); view_ok(); sane();
    /* the VM dies after it lost the display: nothing is written */
    arm_with(20);
    i = n_card_write;
    nv50_shadow_disarm(&sh, NV_TRUE);
    CHECK_EQ(n_card_write, i);
    all_direct();
    CHECK(release());
}

static void test_bios(void)
{
    static const u16 pass[] = { 0x0100, 0x0200, 0x0300, 0x0F00, 0x1000, 0x1202, 0x1A00, 0x4F00, 0x4F01, 0x4F03, 0x4F04,
                                0x4F07, 0x4F08, 0x4F09, 0x4F0A };
    static const u16 draw[] = { 0x0400, 0x0500, 0x0600, 0x0700, 0x0800, 0x0900, 0x0A00, 0x0B00, 0x0C00, 0x0D00, 0x0E41,
                                0x1100, 0x1300, 0x1B00, 0x4F06, 0x4F0B, 0x4F15, 0x6F00, 0xFF00 };
    u32 i;
    arm_with(4);
    for (i = 0; i < NV_ARRAY_SIZE(pass); i++) nv50_shadow_int10(&sh, VM1, pass[i], 0, 0);
    CHECK_EQ(sh.count, 4);
    nv50_shadow_int10(&sh, VM2, 0x0E41u, 0, 0);
    nv50_shadow_int10(&sh, VM2, 0x4F05u, 0, 0);
    CHECK_EQ(sh.count, 4);
    for (i = 0; i < NV_ARRAY_SIZE(draw); i++) {
        prog_write(1, 2, i);
        nv50_shadow_take_used(&sh, 32);
        prog_write(1, 3, i);
        nv50_shadow_int10(&sh, VM1, 0xABCD0000u | draw[i], 0, i * 1000u);       /* EAX's high half does not count */
        all_direct(); card_ok(0, PAGES);
        CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
    }
    /* 8 a second are paid for, the 9th holds it off; the clock wraps */
    for (i = 0; i < 9; i++) {
        CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
        prog_write(2, 0, i);
        CHECK_EQ(nv50_shadow_take_used(&sh, 32), 1);
        nv50_shadow_int10(&sh, VM1, 0x0E41u, 0, 0xFFFFFF00u + i * 100u);
        nv50_shadow_int10(&sh, VM1, 0x0E41u, 0, 0xFFFFFF00u + i * 100u);        /* nothing to give back: free */
    }
    CHECK_EQ(sh.state, NV50_SHADOW_HELD);
    CHECK_EQ(last_cause, NV50_SHADOW_C_BIOS);
    CHECK_EQ(n_report, 1);
    prog_write(2, 0, 1);
    CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);
    CHECK_EQ(nv50_shadow_clean(&sh, 0, PAGES), 0);
    CHECK_EQ(nv50_shadow_pool_want(&sh), 0);
    CHECK(set_mode(VM1, KEEP, 118));                    /* until its next mode set */
    CHECK_EQ(sh.state, NV50_SHADOW_ARMED);
    /* the bank window */
    prog_write(2, 0, 1);
    nv50_shadow_take_used(&sh, 32);
    prog_write(2, 1, 2);
    nv50_shadow_int10(&sh, VM1, 0x4F05u, 0, 0);
    CHECK_EQ(sh.state, NV50_SHADOW_HELD);
    CHECK_EQ(sh.cause, NV50_SHADOW_C_BANK);
    all_direct(); card_ok(0, PAGES);
    CHECK(release());
    sane();
}

static void test_fail(void)
{
    static const u32 held[] = { NV50_SHADOW_C_BANK, NV50_SHADOW_C_BIOS, NV50_SHADOW_C_TIMER };
    static const u32 dead[] = { NV50_SHADOW_C_CARD, NV50_SHADOW_C_MAPPING, NV50_SHADOW_C_STOP };
    u32 i, w, bad, op;
    for (i = 0; i < 3; i++) {
        arm_with(10);
        nv50_shadow_fail(&sh, held[i]);
        CHECK_EQ(sh.state, NV50_SHADOW_HELD);
        CHECK_EQ(n_report, 1); CHECK_EQ(last_cause, held[i]);
        nv50_shadow_fail(&sh, held[i]);
        CHECK_EQ(n_report, 1);                          /* said once */
        all_direct(); card_ok(0, PAGES); sane();
    }
    for (i = 0; i < 3; i++) {
        arm_with(10);
        w = n_card_write;
        nv50_shadow_fail(&sh, dead[i]);
        CHECK_EQ(sh.state, NV50_SHADOW_DEAD);
        CHECK_EQ(n_card_write - w, dead[i] == NV50_SHADOW_C_MAPPING ? 10 : 0);
        all_direct(); sane();
        CHECK(!set_mode(VM1, LFB, 118));                /* until the restart */
        nv50_shadow_disarm(&sh, NV_FALSE);
        CHECK_EQ(sh.state, NV50_SHADOW_DEAD);
        CHECK_EQ(n_report, 1);
        CHECK_EQ(release(), dead[i] != NV50_SHADOW_C_STOP);
    }
    /* a changed entry of a shadowed page, met by each path. bad: not
     * present, a foreign frame, the window's own frame */
    for (bad = 0; bad < 3; bad++) for (op = 0; op < 6; op++) {
        u32 v, keep = 0;
        arm_with(10);
        v = bad == 0 ? pte[4] & ~NV50_PTE_P : bad == 1 ? (0x07654000u | ATTR) : DIRECT(4u);
        pte[4] = v;
        if (bad == 2) keep = card[4][1];
        switch (op) {
        case 0: nv50_shadow_clean(&sh, 0, 118); break;
        case 1: nv50_shadow_pause(&sh); break;
        case 2: nv50_shadow_disarm(&sh, NV_FALSE); break;
        case 3: nv50_shadow_int10(&sh, VM1, 0x0E41u, 0, 0); break;
        case 4: nv50_shadow_int10(&sh, VM1, 0x4F02u, LFB, 0); break;
        default: nv50_shadow_fail(&sh, NV50_SHADOW_C_BANK); break;
        }
        CHECK_EQ(sh.state, NV50_SHADOW_DEAD);
        CHECK_EQ(n_report, 1); CHECK_EQ(last_cause, NV50_SHADOW_C_PTE);
        CHECK_EQ(last_page, 4); CHECK_EQ(last_pte, v);
        CHECK_EQ(pte[4], v);                            /* not touched */
        CHECK_EQ(sh.count, 0);
        CHECK(!release());                              /* its page may be in use */
        if (bad == 2) { CHECK_EQ(card[4][1], keep); truth[4][1] = keep; }
        pte[4] = DIRECT(4u);
        all_direct(); card_ok(0, PAGES);                /* the others are out, on the card */
    }
    /* a direct page's entry: at arming, taking, cleaning, freeing */
    for (op = 0; op < 5; op++) {
        arm_with(10);
        if (op == 4) nv50_shadow_disarm(&sh, NV_FALSE);
        pte[50] = 0x07654000u | ATTR | NV50_PTE_A;
        if (op == 0) CHECK(!set_mode(VM1, KEEP, 118));
        if (op == 1) CHECK_EQ(nv50_shadow_take_used(&sh, 32), 0);
        if (op == 2) nv50_shadow_clean(&sh, 0, 118);
        if (op == 3) CHECK_EQ(nv50_shadow_take_read(&sh, 45, 20), 5);
        if (op == 4) CHECK(!release());
        CHECK_EQ(sh.state, NV50_SHADOW_DEAD);
        CHECK_EQ(n_report, 1); CHECK_EQ(last_page, 50);
        pte[50] = DIRECT(50u);
        all_direct(); card_ok(0, PAGES);
    }
}

/* ------------------------------------------------------------ the random walk */
static u32 seed;
static u32 rnd(u32 n)                   /* xorshift32: the same walk with both compilers */
{
    seed ^= seed << 13; seed &= 0xFFFFFFFFu;
    seed ^= seed >> 17;
    seed ^= seed << 5;  seed &= 0xFFFFFFFFu;
    return seed % n;
}

static u32 walk_seen[16];

static void walk(u32 start_seed, u32 steps)
{
    static const u32 pitches[] = { 640, 800, 832, 1024, 1600, 801 }, heights[] = { 400, 480, 600, 768 };
    static const u16 calls[] = { 0x0E41, 0x1300, 0x0600, 0x4F07, 0x0F00, 0x4F06 };
    u32 k, i, pitch = 800, height = 600, npages = 7, shown = 0, first = 0, n = 118, ms = 0, owner = 0;
    seed = start_seed;
    reset(rnd(3) ? 16384u : 1000u + rnd(3000));
    for (k = 0; k < steps && !fails; k++) {
        u32 op = rnd(1000), was = sh.state;
        nv_bool lfb = sh.state == NV50_SHADOW_ARMED || sh.state == NV50_SHADOW_HELD ? NV_TRUE : NV_FALSE;
        step_no++;
        ms += rnd(40);
        if (!lfb && op >= 40u) op = rnd(40);            /* no program in a linear mode: set one */
        if (op < 6u || (op < 40u && !lfb)) {            /* a mode set */
            u32 vm = rnd(8) ? VM1 : VM2, bx = rnd(4) ? LFB : KEEP;
            nv_bool on;
            pitch = pitches[rnd(6)];
            height = heights[rnd(4)];
            npages = 1u + rnd(7);
            shown = 0;
            nv50_shadow_range(0, pitch, height, &first, &n);
            on = set_mode(vm, bx, n);
            CHECK(on || was == NV50_SHADOW_DEAD);
            all_direct();
            owner = vm;
            if (on && rnd(4)) {                         /* sometimes the program draws first */
                if (!rnd(3)) prog_write(rnd(PAGES), rnd(WORDS), rnd(0xFFFFFFu));
                while (grow()) if (take_zero(0, PAGES)) walk_seen[0]++;
                nv50_shadow_take_read(&sh, 0, NV50_SHADOW_VBIOS_PAGES);
            }
            nv50_shadow_mode_done(&sh, vm, NV_TRUE);    /* the second notice */
        } else if (op < 640u) {                         /* the program draws a piece of a page, or reads */
            u32 at = rnd(npages) * pitch * height + rnd(pitch * height), len = 1u + rnd(12), page = at >> 12;
            for (i = 0; i < len && page + i < PAGES; i++) {
                if (rnd(5)) prog_write(page + i, rnd(WORDS), rnd(0xFFFFFFu));
                else prog_read(page + i, rnd(WORDS));
            }
            if (!rnd(50)) prog_write(rnd(PAGES), rnd(WORDS), k);
        } else if (op < 800u) {                         /* a flip: the copy, then the start */
            shown = rnd(npages);
            nv50_shadow_range(shown * pitch * height + (rnd(8) ? 0 : rnd(pitch) & ~3u), pitch, height, &first, &n);
            nv50_shadow_clean(&sh, first, n);
            p_drain(NULL);                              /* the CRTC access empties the buffers */
            card_ok(first, n);
            walk_seen[1]++;
        } else if (op < 940u) {                         /* the tick, wherever in the frame */
            nv50_shadow_clean(&sh, first, n);
            nv50_shadow_take_used(&sh, 1u + rnd(32));
            p_drain(NULL);
            card_ok(first, n);
            if (rnd(20)) grow(); else nv50_shadow_pool_none(&sh);
        } else if (op < 960u) {                         /* a BIOS call */
            u32 ax = calls[rnd(6)];
            nv50_shadow_int10(&sh, owner, ax, 0, ms);
            if (ax < 0x4F00u && ax != 0x0F00u) {
                all_direct(); card_ok(0, PAGES);
                for (i = 0; i < 5; i++) bios_write(first + rnd(n), rnd(WORDS), rnd(0xFFFFFFu));
            }
            if (sh.state == NV50_SHADOW_HELD) walk_seen[2]++;
        } else if (op < 970u) {                         /* away and back: save, the desktop, restore */
            nv50_shadow_pause(&sh);
            all_direct(); card_ok(0, PAGES);
            if (rnd(4)) {
                nv50_shadow_take_used(&sh, 32);         /* ticks go on */
                nv50_shadow_clean(&sh, first, n);
                if (rnd(2)) nv50_shadow_int10(&sh, owner, 0x4F05u, 0, ms);
                nv50_shadow_resume(&sh);
                for (i = 0; i < PAGES; i++) card[i][0] = 0x20072007u;
                nv50_shadow_int10(&sh, owner, 0x4F02u, KEEP, ms);
                nv50_shadow_mode_done(&sh, owner, NV_TRUE);
                nv50_shadow_pause(&sh);
                for (i = 0; i < PAGES; i++) card[i][0] = truth[i][0];
            }
            nv50_shadow_resume(&sh);
            walk_seen[3]++;
        } else if (op < 974u) {                         /* it uses the bank window */
            nv50_shadow_int10(&sh, owner, 0x4F05u, 0, ms);
            all_direct(); card_ok(0, PAGES);
        } else if (op < 978u) {                         /* a text mode, or the program ends */
            if (rnd(2)) nv50_shadow_int10(&sh, owner, 0x0003u, 0, ms);
            else nv50_shadow_disarm(&sh, NV_FALSE);
            all_direct(); card_ok(0, PAGES);
            CHECK(release());
            walk_seen[4]++;
        } else if (op < 980u) {                         /* it dies after the display went: its drawing is lost */
            nv50_shadow_disarm(&sh, NV_TRUE);
            all_direct();
            memcpy(truth, card, sizeof truth);
            CHECK(release());
        } else if (op < 981u) {                         /* somebody changes an entry */
            u32 page = rnd(PAGES), v, reports = n_report;
            nv_bool shadowed = sh.slot[page] != NV50_SHADOW_DIRECT ? NV_TRUE : NV_FALSE;
            v = rnd(2) ? pte[page] & ~NV50_PTE_P : ((0x07000000u + (rnd(4096) << 12)) | ATTR);
            pte[page] = v;
            nv50_shadow_clean(&sh, page, 1);
            if (was == NV50_SHADOW_ARMED) {
                CHECK_EQ(sh.state, NV50_SHADOW_DEAD);
                CHECK_EQ(n_report, reports + 1u);
            } else {
                CHECK(!release());                      /* found before the pool is freed, or it had none */
                if (!pool_mapped) CHECK_EQ(sh.pool, 0);
            }
            CHECK_EQ(pte[page], v);
            pte[page] = DIRECT(page);
            all_direct(); card_ok(0, PAGES); view_ok();
            if (shadowed) CHECK(!release());
            walk_seen[5]++;
            reset(rnd(3) ? 16384u : 1000u + rnd(3000)); /* the restart */
            continue;
        }
        view_ok();
        sane();
        if (sh.state == NV50_SHADOW_ARMED && sh.count) walk_seen[6]++;
    }
}

static void test_walk(void)
{
    u32 i;
    for (i = 0; i < 40 && !fails; i++) walk(0x98000001u + i * 0x9E3779B9u, 1500);
    step_no = 0;
    for (i = 0; i < 7; i++) CHECK(walk_seen[i] > 20);   /* it went everywhere */
}

int main(void)
{
    test_range();
    test_modes();
    test_take_clean();
    test_zero();
    test_pool();
    test_switch();
    test_bios();
    test_fail();
    test_walk();
    if (fails) {
        fprintf(stderr, "test_shadowfb: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_shadowfb: ok\n");
    return 0;
}
