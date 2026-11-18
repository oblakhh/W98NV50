/* SPDX-License-Identifier: MIT */
/*
 * sim_os.c - os.h over the simgpu device model (tools/simgpu), so the real
 * core runs unmodified against the model in `make test`.
 *
 * Built only into build/libnv50core_sim.a, together with the core objects
 * compiled with NV50_OS_MMIO_FUNCS (core/os/os.h): every BAR0 access the
 * core makes reaches simgpu_rd32/wr32; BAR1 and BAR3 are the model's host
 * windows, which it remaps as the core programs the BAR VM.
 *
 * Linux test infrastructure only; not portable code (check_portable skips
 * it like linux_vfio.c).
 *
 * Configuration: sim_os_configure() before nv50_core_open(), else the
 * model's defaults. NV50_SIM_LOG=0..3 sets the core's log level (default
 * warnings), SIMGPU_LOG=0..2 the model's.
 */
#include "os/os.h"
#include "os/sim_os.h"
#include "simgpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static struct simgpu *g;
static struct simgpu_config cfg;
static int have_cfg;
static volatile u8 *bar1, *bar3;
static u64 bar1_size, bar3_size;
static u64 next_bus = 0x100000000ull;
static os_irq_fn irq_fn;
static void *irq_ctx;
static int in_irq;
static enum os_log_level log_level = OS_LOG_WARN;
static const char *src_tag;

void sim_os_configure(const struct simgpu_config *c)
{
    if (c) { cfg = *c; have_cfg = 1; }
    else have_cfg = 0;
}

struct simgpu *sim_os_gpu(void) { return g; }

/* ---------------------------------------------------------------- device */

int os_device_open(void)
{
    const char *e;
    if (g) return 0;
    g = simgpu_create(have_cfg ? &cfg : NULL);
    if (!g) { fprintf(stderr, "sim_os: simgpu_create failed\n"); return -1; }
    if ((e = getenv("SIMGPU_LOG")) != NULL) simgpu_set_log(g, atoi(e));
    if ((e = getenv("NV50_SIM_LOG")) != NULL) log_level = (enum os_log_level)atoi(e);
    bar1 = simgpu_bar(g, 1, &bar1_size);
    bar3 = simgpu_bar(g, 3, &bar3_size);
    irq_fn = NULL;
    in_irq = 0;
    return 0;
}

void os_device_close(void)
{
    if (g) simgpu_destroy(g);
    g = NULL;
    bar1 = bar3 = NULL;
}

int os_bar_map(enum os_bar bar, u64 size, struct os_bar_map *out)
{
    (void)size;
    memset(out, 0, sizeof *out);
    if (!g) return -1;
    switch (bar) {
    case OS_BAR0_MMIO:  out->cpu = NULL; out->size = 16u << 20; out->phys = 0xf2000000ull; return 0;   /* through simgpu_rd32 */
    case OS_BAR1_FB:    out->cpu = bar1; out->size = bar1_size; out->phys = 0xe0000000ull; return bar1 ? 0 : -1;
    case OS_BAR3_RAMIN: out->cpu = bar3; out->size = bar3_size; out->phys = 0xf0000000ull; return bar3 ? 0 : -1;
    default: return -1;
    }
}

void os_bar_unmap(struct os_bar_map *m) { m->cpu = NULL; }

u32 os_pci_read32(u32 offset)
{
    if (offset == 0) return 0x061510deu;   /* GTS 250 vendor/device, as docs/environment.md lists it */
    return 0;
}

void os_pci_write32(u32 offset, u32 value) { (void)offset; (void)value; }
void os_wmb(void) { __sync_synchronize(); }

/* ---------------------------------------------------------------- MMIO */

static int is_bar0(const struct os_bar_map *m)
{
    return !m->cpu || (m->cpu != bar1 && m->cpu != bar3);
}

u32 os_rd32(const struct os_bar_map *m, u32 off)
{
    if (is_bar0(m)) return simgpu_rd32(g, off);
    return *(volatile u32 *)(m->cpu + off);
}

void os_wr32(const struct os_bar_map *m, u32 off, u32 v)
{
    if (is_bar0(m)) { simgpu_wr32(g, off, v); return; }
    *(volatile u32 *)(m->cpu + off) = v;
}

u8 os_rd08(const struct os_bar_map *m, u32 off)
{
    if (is_bar0(m)) return simgpu_rd08(g, off);
    return *(volatile u8 *)(m->cpu + off);
}

void os_wr08(const struct os_bar_map *m, u32 off, u8 v)
{
    if (is_bar0(m)) { simgpu_wr08(g, off, v); return; }
    *(volatile u8 *)(m->cpu + off) = v;
}

const char *os_trace_src(const char *where)
{
    const char *p = src_tag;
    src_tag = where;
    return p;
}

const char *sim_os_trace_src(void) { return src_tag; }

/* ---------------------------------------------------------------- memory */

int os_pinned_alloc(u64 size, nv_bool contiguous, struct os_pinned *out)
{
    void *p = NULL;
    (void)contiguous;
    size = NV_ALIGN(size, 4096);
    if (posix_memalign(&p, 4096, size)) return -1;
    memset(p, 0, size);
    if (simgpu_sysmem_add(g, next_bus, p, size)) { free(p); return -1; }
    out->cpu = p;
    out->bus = next_bus;
    out->size = size;
    out->os_private = NULL;
    out->contiguous = NV_TRUE;
    next_bus += size + 0x10000;   /* a gap, so a stray access past the end is not another buffer */
    return 0;
}

void os_pinned_free(struct os_pinned *p)
{
    if (!p->cpu) return;
    if (g) simgpu_sysmem_remove(g, p->bus);
    free(p->cpu);
    p->cpu = NULL;
}

void *os_malloc(u32 size) { return calloc(1, size); }
void  os_free(void *p) { free(p); }
void  os_memset(void *p, int c, u32 n) { memset(p, c, n); }
void  os_memcpy(void *d, const void *s, u32 n) { memcpy(d, s, n); }

/* ---------------------------------------------------------------- IRQ */

/* The model's INTx level is polled from the time functions, which every
 * core wait loop calls; a level-triggered line is delivered once per poll
 * while it is asserted, as VFIO's masked INTx would redeliver it. */
/* os_lock: single-threaded here, so a depth count. The model's interrupt
 * is delivered only while the lock is free, as linux_vfio.c's IRQ thread
 * would block on it: code under the lock that waits for an interrupt
 * must service it itself (fifo.c chan_drain does). */
static u32 lock_depth;

static void poll_irq(void)
{
    if (!g || !irq_fn || in_irq || lock_depth) return;
    if (!simgpu_irq_line(g)) return;
    in_irq = 1;
    irq_fn(irq_ctx);
    in_irq = 0;
}

void os_lock(void)
{
    lock_depth++;
}

void os_unlock(void)
{
    if (!lock_depth) os_panic("sim_os: os_unlock without os_lock");
    if (--lock_depth == 0) poll_irq();   /* the IRQ thread gets the lock now */
}

int os_irq_hook(os_irq_fn fn, void *ctx)
{
    if (irq_fn) return -1;
    irq_fn = fn;
    irq_ctx = ctx;
    return 0;
}

void os_irq_unhook(void) { irq_fn = NULL; }

/* ---------------------------------------------------------------- time */

u64 os_time_us(void)
{
    if (!g) return 0;
    simgpu_advance(g, 1000);   /* a CPU-only poll (fence page) still sees time pass */
    poll_irq();
    return simgpu_time_ns(g) / 1000;
}

void os_sleep_us(u32 us)
{
    if (!g) return;
    simgpu_step(g, 4096);
    simgpu_advance(g, (u64)us * 1000);
    poll_irq();
}

int os_int10(struct os_int10_regs *r) { (void)r; return -1; }

/* ---------------------------------------------------------------- log */

void os_log_set_level(enum os_log_level lvl) { log_level = lvl; }

static char *cap_buf;
static u32 cap_size, cap_len;

void sim_os_log_capture(char *buf, u32 size)
{
    cap_buf = buf;
    cap_size = size;
    cap_len = 0;
    if (buf && size) buf[0] = 0;
}

void os_log(enum os_log_level lvl, const char *fmt, ...)
{
    static const char *tag[] = { "E", "W", "I", "D" };
    va_list ap;
    if (cap_buf && cap_len + 1 < cap_size && lvl <= OS_LOG_WARN) {
        int n;
        va_start(ap, fmt);
        n = vsnprintf(cap_buf + cap_len, cap_size - cap_len, fmt, ap);
        va_end(ap);
        if (n > 0) cap_len += (u32)n < cap_size - cap_len ? (u32)n : cap_size - cap_len - 1;
        if (cap_len + 1 < cap_size) { cap_buf[cap_len++] = '\n'; cap_buf[cap_len] = 0; }
    }
    if (lvl > log_level) return;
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
