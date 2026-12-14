/* SPDX-License-Identifier: MIT */
/* fake_os.c - see fake_os.h. Linux host only. */
#include "os/os.h"
#include "fake_os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define BAR0_SIZE (16u << 20)

static struct fake_cfg cfg;
static u32 *bar0;            /* register storage, BAR0_SIZE bytes */
static u32 *writes;          /* write counters per register */
static u32 *wseq;            /* sequence number of the last write per register */
static u8 *wlock;            /* os_lock depth at the last write per register */
static u32 write_seq;
static u32 lock_depth, lock_count;
static u8 *vram, *bar1, *bar3;
static u64 vram_size, bar1_size, bar3_size;
static u64 now_us;
static u64 next_bus = 0x100000000ull;
static os_irq_fn irq_fn;
static u64 bar3_alias = ~0ull;   /* BAR3 offset 0 = this VRAM address, if set */
static u64 bar3_high;            /* end of the highest BAR3 word accessed since the device opened */
static FILE *trace;
static const char *src_tag;
static int quiet;
static enum os_log_level log_level = OS_LOG_WARN;

/* fake_reg_sticky: bits writes do not clear */
#define STICKY_MAX 16
static struct { u32 off, mask; } sticky[STICKY_MAX];
static int pmc_disp_follow;     /* fake_pmc_disp_follow */
static int disp_ack_idles;      /* fake_disp_ack_idles */
static int ptherm_follow;       /* fake_ptherm_follow */

/* fake_log_count: every line since the last clear, NUL-separated */
static char *logbuf;
static size_t log_len, log_cap;

/* trace run-length state: consecutive writes, same bar/value/tag, +4 each */
static struct { int open; char op; int bar; u32 off, val, n; const char *tag; } run;

/* fake_preset: what a previous owner left in the registers, applied when
 * the device is opened (the open makes a blank card otherwise) */
#define FAKE_PRESETS 8
static struct { u32 off, v; } presets[FAKE_PRESETS];
static u32 npresets;
static u32 pci_cfg[64];     /* configuration space: zeros unless a test sets a dword (fake_set_pci) */

void fake_preset(u32 off, u32 v)
{
    if (npresets < FAKE_PRESETS) { presets[npresets].off = off; presets[npresets].v = v; npresets++; }
}

void fake_configure(const struct fake_cfg *c)
{
    npresets = 0;
    memset(pci_cfg, 0, sizeof pci_cfg);
    memset(&cfg, 0, sizeof cfg);
    cfg.boot0 = 0x092a00a2;
    cfg.units = 0x030f00ff;
    cfg.vram_mb = 64;
    cfg.bar1_mb = 256;
    cfg.bar3_mb = 32;
    cfg.irq = 1;
    if (c) {
        if (c->boot0) cfg.boot0 = c->boot0;
        if (c->units) cfg.units = c->units;
        if (c->vram_mb) cfg.vram_mb = c->vram_mb;
        if (c->bar1_mb) cfg.bar1_mb = c->bar1_mb;
        if (c->bar3_mb) cfg.bar3_mb = c->bar3_mb;
        cfg.irq = c->irq;
    }
}

u8 *fake_vram(u64 *size) { if (size) *size = vram_size; return vram; }
u8 *fake_bar1(u64 *size) { if (size) *size = bar1_size; return bar1; }
u8 *fake_bar3(u64 *size) { if (size) *size = bar3_size; return bar3; }
u32 fake_reg(u32 off) { return bar0[off / 4]; }
void fake_set_reg(u32 off, u32 v) { bar0[off / 4] = v; }
u32 fake_reg_writes(u32 off) { return writes[off / 4]; }
u32 fake_reg_write_seq(u32 off) { return wseq[off / 4]; }
u32 fake_reg_write_lock_depth(u32 off) { return writes[off / 4] ? wlock[off / 4] : ~0u; }
void fake_log_quiet(int q) { quiet = q; }

/* ---------------------------------------------------------------- trace */

static void run_flush(void)
{
    if (!run.open || !trace) { run.open = 0; return; }
    fprintf(trace, "%c%d %08x %08x", run.op, run.bar, run.off, run.val);
    if (run.n > 1) fprintf(trace, " x%u", run.n);
    if (run.tag) fprintf(trace, " # %s", run.tag);
    fputc('\n', trace);
    run.open = 0;
}

static void rec(char op, int bar, u32 off, u32 val)
{
    if (!trace) return;
    if (op == 'W' && run.open && run.op == 'W' && run.bar == bar && run.val == val &&
        run.tag == src_tag && off == run.off + run.n * 4) {
        run.n++;
        return;
    }
    run_flush();
    run.open = 1; run.op = op; run.bar = bar; run.off = off; run.val = val; run.n = 1; run.tag = src_tag;
    if (op == 'R') run_flush();
}

void fake_trace_open(FILE *f) { run_flush(); trace = f; src_tag = NULL; }
void fake_trace_close(void) { run_flush(); trace = NULL; }
void fake_trace_note(const char *what) { run_flush(); if (trace) fprintf(trace, "# %s\n", what); }
const char *os_trace_src(const char *where) { const char *p = src_tag; src_tag = where; return p; }

/* ---------------------------------------------------------------- BAR0 */

static u32 bar0_read(u32 off)
{
    u32 v = bar0[off / 4];
    switch (off) {
    case 0x000000: return cfg.boot0;
    case 0x001540: return cfg.units;
    case 0x10020c: return (u32)(vram_size & 0xffffff00u) | (u32)((vram_size >> 32) & 0xff);
    case 0x070000: return v & ~3u;
    case 0x647008:                          /* the cursor PIO channels' FREE counts (heads 0, 1): 4 unless a test sets them */
    case 0x648008: return v ? v : 4;
    case 0x100c80: return v & ~1u;
    case 0x0032ec: return v & ~0x100u;
    case 0x000100:                          /* PMC_INTR_HOST: the PDISPLAY bit follows the engine (fake_pmc_disp_follow) */
        if (pmc_disp_follow && ((bar0[0x610020 / 4] & bar0[0x610028 / 4]) || (bar0[0x610024 / 4] & bar0[0x61002c / 4])))
            return v | 0x04000000u;
        return v;
    default: break;
    }
    if (off >= 0x700000 && off < 0x800000) {
        u64 a = ((u64)bar0[0x1700 / 4] << 16) + (off - 0x700000);
        u32 r = 0;
        if (a + 4 <= vram_size) memcpy(&r, vram + a, 4);
        return r;
    }
    return v;
}

static void bar0_write(u32 off, u32 v)
{
    if (off >= 0x700000 && off < 0x800000) {
        u64 a = ((u64)bar0[0x1700 / 4] << 16) + (off - 0x700000);
        if (a + 4 <= vram_size) memcpy(vram + a, &v, 4);
        else fprintf(stderr, "fake_os: PRAMIN write beyond VRAM: %llx\n", (unsigned long long)a);
        return;
    }
    /* PDISPLAY SUPERVISOR (0x610030): the ack (bit 31 written) clears the
     * request, PENDING and the stage bits; any other value is stored (a
     * test raising a request) */
    if (off == 0x610030 && (v & 0x80000000u)) {
        v = 0;
        if (disp_ack_idles) {
            int i;
            u32 keep = 0;
            for (i = 0; i < STICKY_MAX; i++) if (sticky[i].mask && sticky[i].off == 0x610200) keep = sticky[i].mask;
            bar0[0x610200 / 4] &= ~(0x80000000u & ~keep);
        }
    }
    /* PDISPLAY INTR_0/INTR_1: write-one-to-clear status, as on the card */
    if (off == 0x610020 || off == 0x610024) v = bar0[off / 4] & ~v;
    /* PDISPLAY core channel control: disabling the channel (bits 1:0 off)
     * ends its busy state (bit 31), as the card does (0x49000008 after a
     * deactivation, docs/history/hardware-2026-12-13.md 2026-11-08) */
    if (off == 0x610200 && !(v & 3)) v &= ~0x80000000u;
    /* PTHERM_INPUT (0xe1f4): the 8800 GT's thermal divider follows input 1
     * after its polarity, STATE_1 (bit 5) XOR NEG_1 (bit 4), while 0x20004
     * enables the input (docs/hw/8800gt.md "The halved core clock") */
    if (off == 0xe1f4 && ptherm_follow)
        bar0[0x20048 / 4] = ((bar0[0x20004 / 4] & 2) && (((v >> 5) ^ (v >> 4)) & 1)) ? 0x00011800u : 0x000000ffu;
    /* PDISPLAY cursor PIO channel control (0x610270, chid 7): the state
     * field 17:16 follows the enable, as nv50_disp_pioc_init/fini wait for
     * it (0x2000 -> state 0, 1 -> state 1, bit 0 off -> state 0) */
    if (off == 0x610270 || off == 0x610280) v = (v & 1) ? (v | 0x00010000u) : (v & ~0x00030000u);   /* chid 7, 8 */
    /* the IOR power words (nv50_{dac,sor,pior}_power): the pending bit 31
     * the write sets is clear at once, the change done */
    if (off == 0x61a004 || off == 0x61a804 || off == 0x61b004 || off == 0x61c004 || off == 0x61c804 ||
        off == 0x61e004 || off == 0x61e804 || off == 0x61f004)
        v &= ~0x80000000u;
    {
        int i;
        for (i = 0; i < STICKY_MAX; i++)
            if (sticky[i].mask && sticky[i].off == off) v |= bar0[off / 4] & sticky[i].mask;
    }
    bar0[off / 4] = v;
    writes[off / 4]++;
    wseq[off / 4] = ++write_seq;
    wlock[off / 4] = (u8)(lock_depth > 255 ? 255 : lock_depth);
}

static int which(const struct os_bar_map *m)
{
    if (m->cpu == (volatile u8 *)bar0) return 0;
    if (m->cpu == (volatile u8 *)bar1) return 1;
    return 3;
}

static volatile u32 *mem32(const struct os_bar_map *m, int b, u32 off)
{
    if (b == 3 && (u64)off + 4 > bar3_high) bar3_high = (u64)off + 4;
    if (b == 3 && bar3_alias != ~0ull && bar3_alias + off + 4 <= vram_size)
        return (volatile u32 *)(vram + bar3_alias + off);
    return (volatile u32 *)(m->cpu + off);
}

void fake_bar3_alias(u64 vram_addr) { bar3_alias = vram_addr; }
u64 fake_bar3_high(void) { return bar3_high; }

u32 os_rd32(const struct os_bar_map *m, u32 off)
{
    int b = which(m);
    u32 v;
    if (b == 0) v = bar0_read(off);
    else v = *mem32(m, b, off);
    now_us++;
    rec('R', b, off, v);
    return v;
}

void os_wr32(const struct os_bar_map *m, u32 off, u32 v)
{
    int b = which(m);
    if (b == 0) bar0_write(off, v);
    else *mem32(m, b, off) = v;
    rec('W', b, off, v);
}

u8 os_rd08(const struct os_bar_map *m, u32 off)
{
    if (which(m) == 0) return (u8)(bar0_read(off & ~3u) >> ((off & 3) * 8));
    return *(volatile u8 *)(m->cpu + off);
}

void os_wr08(const struct os_bar_map *m, u32 off, u8 v)
{
    if (which(m) == 0) {
        u32 w = bar0[(off & ~3u) / 4];
        /* The GTS 250's VGA CRTC mirror takes whole dwords: a byte write
         * leaves the other three bytes at whatever else was on the bus
         * (docs/history/hardware-2026-12-13.md 2026-11-02). Junk here, so code that writes
         * a byte there fails its test. */
        if (off >= 0x619400u && off < 0x619500u) w = 0x38073807u;
        w &= ~(0xffu << ((off & 3) * 8));
        w |= (u32)v << ((off & 3) * 8);
        bar0_write(off & ~3u, w);
        return;
    }
    *(volatile u8 *)(m->cpu + off) = v;
}

/* ---------------------------------------------------------------- device */

int os_device_open(void)
{
    if (!cfg.vram_mb) fake_configure(NULL);
    free(bar0); free(writes); free(wseq); free(wlock); free(vram); free(bar1); free(bar3);
    bar0 = calloc(1, BAR0_SIZE);
    writes = calloc(1, BAR0_SIZE);
    wseq = calloc(1, BAR0_SIZE);
    wlock = calloc(1, BAR0_SIZE / 4);
    write_seq = 0;
    vram_size = (u64)cfg.vram_mb << 20;
    bar3_size = (u64)cfg.bar3_mb << 20;
    bar1_size = (u64)cfg.bar1_mb << 20;
    bar1 = calloc(1, bar1_size);
    vram = calloc(1, vram_size);
    bar3 = calloc(1, bar3_size);
    now_us = 0;
    irq_fn = NULL;
    bar3_alias = ~0ull;
    bar3_high = 0;
    memset(sticky, 0, sizeof sticky);
    pmc_disp_follow = 0;
    disp_ack_idles = 0;
    ptherm_follow = 0;
    log_len = 0;
    if (bar0) {
        u32 i;
        for (i = 0; i < npresets; i++) bar0[presets[i].off / 4] = presets[i].v;
    }
    return (bar0 && writes && wseq && wlock && vram && bar1 && bar3) ? 0 : -1;
}

void os_device_close(void) {}

int os_bar_map(enum os_bar bar, u64 size, struct os_bar_map *out)
{
    (void)size;
    memset(out, 0, sizeof *out);
    switch (bar) {
    case OS_BAR0_MMIO:  out->cpu = (volatile u8 *)bar0; out->size = BAR0_SIZE; out->phys = 0xf2000000ull; break;
    case OS_BAR1_FB:    out->cpu = (volatile u8 *)bar1; out->size = bar1_size; out->phys = 0xe0000000ull; break;
    case OS_BAR3_RAMIN: out->cpu = (volatile u8 *)bar3; out->size = bar3_size; out->phys = 0xf0000000ull; break;
    default: return -1;
    }
    return 0;
}

void os_bar_unmap(struct os_bar_map *m) { m->cpu = NULL; }
void fake_set_pci(u32 offset, u32 v) { if (offset < sizeof pci_cfg) pci_cfg[offset / 4] = v; }
u32  os_pci_read32(u32 offset) { return offset < sizeof pci_cfg ? pci_cfg[offset / 4] : 0; }
void os_pci_write32(u32 offset, u32 value) { (void)offset; (void)value; }
void os_wmb(void) {}

static u64 lock_t0, lock_max_us;     /* the outermost hold, on the fake's clock */
void os_lock(void) { if (lock_depth++ == 0) lock_t0 = now_us; lock_count++; }
void os_unlock(void)
{
    if (!lock_depth) { fprintf(stderr, "fake_os: os_unlock without os_lock\n"); abort(); }
    if (--lock_depth == 0 && now_us - lock_t0 > lock_max_us) lock_max_us = now_us - lock_t0;
}
u32 fake_lock_depth(void) { return lock_depth; }
u64 fake_lock_hold_take(void) { u64 m = lock_max_us; lock_max_us = 0; return m; }
u32 fake_lock_count(void) { return lock_count; }

void fake_reg_sticky(u32 off, u32 mask)
{
    int i, free_ = -1;
    for (i = 0; i < STICKY_MAX; i++) {
        if (sticky[i].mask && sticky[i].off == off) { sticky[i].mask = mask; return; }
        if (!sticky[i].mask && free_ < 0) free_ = i;
    }
    if (!mask) return;
    if (free_ < 0) { fprintf(stderr, "fake_os: more than %d sticky registers\n", STICKY_MAX); abort(); }
    sticky[free_].off = off;
    sticky[free_].mask = mask;
}

void fake_pmc_disp_follow(int on) { pmc_disp_follow = on; }
void fake_disp_ack_idles(int on) { disp_ack_idles = on; }
void fake_ptherm_follow(int on) { ptherm_follow = on; }

void fake_log_clear(void) { log_len = 0; }

u32 fake_log_count(const char *substr)
{
    size_t pos = 0;
    u32 n = 0;
    while (pos < log_len) {
        const char *line = logbuf + pos;
        size_t len = strlen(line);
        if (strstr(line, substr)) n++;
        pos += len + 1;
    }
    return n;
}

static void log_keep(const char *fmt, va_list ap)
{
    char line[1024];
    size_t len;
    vsnprintf(line, sizeof line, fmt, ap);
    len = strlen(line) + 1;
    if (log_len + len > log_cap) {
        size_t cap = log_cap ? log_cap * 2 : 1u << 16;
        char *nb;
        while (cap < log_len + len) cap *= 2;
        nb = realloc(logbuf, cap);
        if (!nb) return;
        logbuf = nb;
        log_cap = cap;
    }
    memcpy(logbuf + log_len, line, len);
    log_len += len;
}

/* ---------------------------------------------------------------- memory */

int os_pinned_alloc(u64 size, nv_bool contiguous, struct os_pinned *out)
{
    void *p = NULL;
    (void)contiguous;
    size = NV_ALIGN(size, 4096);
    if (posix_memalign(&p, 4096, size)) return -1;
    memset(p, 0, size);
    out->cpu = p;
    out->bus = next_bus;
    out->size = size;
    out->os_private = NULL;
    out->contiguous = NV_TRUE;
    next_bus += size;
    return 0;
}

void os_pinned_free(struct os_pinned *p) { free(p->cpu); p->cpu = NULL; }
void *os_malloc(u32 size) { return calloc(1, size); }
void  os_free(void *p) { free(p); }
void  os_memset(void *p, int c, u32 n) { memset(p, c, n); }
void  os_memcpy(void *d, const void *s, u32 n) { memcpy(d, s, n); }

int os_irq_hook(os_irq_fn fn, void *ctx) { (void)ctx; if (!cfg.irq) return -1; irq_fn = fn; return 0; }
void os_irq_unhook(void) { irq_fn = NULL; }

u64  os_time_us(void) { return ++now_us; }
void os_sleep_us(u32 us) { now_us += us; }
int  os_int10(struct os_int10_regs *r) { (void)r; return -1; }

void os_log_set_level(enum os_log_level lvl) { log_level = lvl; }

void os_log(enum os_log_level lvl, const char *fmt, ...)
{
    static const char *tag[] = { "E", "W", "I", "D" };
    va_list ap;
    if (lvl < OS_LOG_DBG) {
        va_start(ap, fmt);
        log_keep(fmt, ap);
        va_end(ap);
    }
    {
        /* NV50_TEST_LOG=1: every line up to INFO on stderr, quiet or not */
        static int env = -1;
        if (env < 0) env = getenv("NV50_TEST_LOG") != NULL;
        if (env && lvl <= OS_LOG_INFO) quiet = 0, log_level = OS_LOG_INFO;
    }
    if (quiet || lvl > log_level) return;
    va_start(ap, fmt);
    fprintf(stderr, "[%s] ", tag[lvl]);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

void os_panic(const char *why)
{
    fprintf(stderr, "PANIC: %s\n", why);
    abort();
}
