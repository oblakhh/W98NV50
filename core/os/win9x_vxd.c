/*
 * win9x_vxd.c - OS layer for nv50core.vxd (Open Watcom wcc386, ring 0, flat).
 *
 *   os_device_open      PCI configuration mechanism 1 (ports 0xCF8/0xCFC):
 *                       first function with vendor 0x10DE and base class 3.
 *                       Turns on memory decode and bus mastering.
 *   os_bar_map          size by the usual all-ones probe (interrupts off,
 *                       decode off for the instant), then _MapPhysToLinear.
 *                       The mapping is permanent (VMM has no unmap); it is
 *                       in the system arena, ring-3 readable everywhere.
 *   os_pinned_alloc     _PageAllocate(PG_SYS, PAGEFIXED | PAGEZEROINIT |
 *                       PAGEUSEALIGN | PAGECONTIG) below 4 GB; contiguous is
 *                       tried even when not asked for, since the core maps
 *                       only contiguous sysmem (bo.c).
 *   os_malloc/os_free   _HeapAllocate(HEAPZEROINIT) / _HeapFree
 *   os_irq_hook         not yet: returns -1, the core polls (intr.c)
 *   os_lock/os_unlock   pushfd; cli ... popfd with a nesting stack. Single
 *                       CPU (Win9x), and a VPICD handler runs with
 *                       interrupts off, so this is the whole lock.
 *   os_time_us          RDTSC, calibrated against Get_System_Time (ms) at
 *                       open; os_sleep_us spins.
 *   os_int10            not yet: returns -1
 *   os_log              COM1 at 115200 8N1, direct port I/O, set up on the
 *                       first message (DESIGN.md direction 18: COM1 is
 *                       disabled in the guest so VCOMM leaves it alone)
 *   os_panic            log, then cli; hlt forever, so the log is complete
 *
 * Build: vxd/Makefile (wcc386 with the VxD flags of tools/gen/watcom_check.py).
 */
#include "os/os.h"
#include "vmm9x.h"
#include <stdarg.h>

#if !defined(__WATCOMC__) || !defined(__386__)
#error "win9x_vxd.c is nv50core.vxd's OS layer: wcc386 only (vxd/Makefile)"
#endif

/* ------------------------------------------------------------------ log */

#define COM1 0x3F8u

static nv_bool com1_ready;
static enum os_log_level log_level = OS_LOG_INFO;

static void com1_init(void)
{
    io_out8(COM1 + 1, 0x00);      /* no interrupts */
    io_out8(COM1 + 3, 0x80);      /* DLAB */
    io_out8(COM1 + 0, 0x01);      /* divisor 1: 115200 */
    io_out8(COM1 + 1, 0x00);
    io_out8(COM1 + 3, 0x03);      /* 8N1 */
    io_out8(COM1 + 2, 0xC7);      /* FIFO on, cleared */
    io_out8(COM1 + 4, 0x03);      /* DTR, RTS */
    com1_ready = NV_TRUE;
}

static void com1_putc(char ch)
{
    u32 spin = 0;
    while (!(io_in8(COM1 + 5) & 0x20) && ++spin < 100000u)
        ;
    io_out8(COM1, (u8)ch);
}

static void com1_puts(const char *s)
{
    if (!com1_ready) com1_init();
    for (; *s; s++) {
        if (*s == '\n') com1_putc('\r');
        com1_putc(*s);
    }
}

struct fmt_buf { char *p, *end; };

static void fb_put(struct fmt_buf *b, char ch)
{
    if (b->p < b->end) *b->p++ = ch;
}

static void fb_num(struct fmt_buf *b, unsigned long long v, u32 base, nv_bool neg, u32 width, char pad, nv_bool upper)
{
    char tmp[24];
    u32 n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = digits[(u32)(v % base)];
        v /= base;
    } while (v && n < sizeof tmp);
    if (neg) {
        if (pad == '0') { fb_put(b, '-'); if (width) width--; }
        else tmp[n++] = '-';
    }
    while (width > n) { fb_put(b, pad); width--; }
    while (n) fb_put(b, tmp[--n]);
}

/* The os.h subset: %s %c %d %u %x %X %p, the ll length, a 0 flag and a
 * width. Anything else is copied through. */
static void fmt(struct fmt_buf *b, const char *f, va_list ap)
{
    for (; *f; f++) {
        u32 width = 0;
        char pad = ' ';
        nv_bool ll = NV_FALSE;
        if (*f != '%') { fb_put(b, *f); continue; }
        f++;
        if (*f == '0') { pad = '0'; f++; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (u32)(*f++ - '0');
        if (f[0] == 'l' && f[1] == 'l') { ll = NV_TRUE; f += 2; }
        else if (*f == 'l') f++;
        switch (*f) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            u32 n = 0;
            const char *q;
            if (!s) s = "(null)";
            for (q = s; *q; q++) n++;
            while (width > n) { fb_put(b, ' '); width--; }
            while (*s) fb_put(b, *s++);
            break;
        }
        case 'c': fb_put(b, (char)va_arg(ap, int)); break;
        case 'd': {
            long long v = ll ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            fb_num(b, v < 0 ? (unsigned long long)-v : (unsigned long long)v, 10, v < 0, width, pad, NV_FALSE);
            break;
        }
        case 'u':
            fb_num(b, ll ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned int), 10, NV_FALSE, width, pad, NV_FALSE);
            break;
        case 'x': case 'X':
            fb_num(b, ll ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned int), 16, NV_FALSE, width, pad, *f == 'X');
            break;
        case 'p':
            fb_num(b, (u32)va_arg(ap, void *), 16, NV_FALSE, 8, '0', NV_FALSE);
            break;
        case '%': fb_put(b, '%'); break;
        case 0: f--; break;
        default: fb_put(b, '%'); fb_put(b, *f); break;
        }
    }
}

void os_log_set_level(enum os_log_level lvl) { log_level = lvl; }

void os_log(enum os_log_level lvl, const char *f, ...)
{
    static const char tag[] = "EWID";
    char line[256];
    struct fmt_buf b;
    va_list ap;
    u32 flags;
    if (lvl > log_level) return;
    b.p = line;
    b.end = line + sizeof line - 2;
    fb_put(&b, '[');
    fb_put(&b, tag[lvl & 3]);
    fb_put(&b, ']');
    fb_put(&b, ' ');
    va_start(ap, f);
    fmt(&b, f, ap);
    va_end(ap);
    *b.p++ = '\n';
    *b.p = 0;
    flags = cpu_save_flags_cli();     /* whole lines, also from an IRQ later */
    com1_puts(line);
    cpu_restore_flags(flags);
}

void os_panic(const char *why)
{
    os_err("PANIC: %s", why);
    cpu_halt_forever();
}

/* ------------------------------------------------------------------ lock */

static u32 lock_flags[32];
static u32 lock_depth;

void os_lock(void)
{
    u32 f = cpu_save_flags_cli();
    if (lock_depth >= sizeof lock_flags / sizeof lock_flags[0]) os_panic("os_lock nested too deep");
    lock_flags[lock_depth++] = f;
}

void os_unlock(void)
{
    if (!lock_depth) os_panic("os_unlock without os_lock");
    cpu_restore_flags(lock_flags[--lock_depth]);
}

static void cpu_serialize_stores(void);
#pragma aux cpu_serialize_stores = "lock add dword ptr [esp], 0" modify exact [];

/* A locked RMW orders all earlier stores (incl. write-combined BAR1/BAR3
 * writes) before the doorbell; works on every CPU Win98 runs on. */
void os_wmb(void) { cpu_serialize_stores(); }

/* ------------------------------------------------------------------ time */

static u32 tsc_per_us;

static void time_calibrate(void)
{
    u32 t0, t1, ms;
    unsigned long long c0, c1;
    u32 spin = 0;
    t0 = vmm_get_system_time();
    while ((t1 = vmm_get_system_time()) == t0 && ++spin < 100000000u)
        ;
    c0 = cpu_rdtsc();
    while (vmm_get_system_time() - t1 < 50u && ++spin < 400000000u)
        ;
    c1 = cpu_rdtsc();
    ms = vmm_get_system_time() - t1;
    tsc_per_us = ms ? (u32)((c1 - c0) / ((unsigned long long)ms * 1000u)) : 0;
    if (!tsc_per_us) {
        tsc_per_us = 1000;
        os_warn("time: Get_System_Time did not advance (%u ms); assuming 1 GHz TSC", ms);
    } else {
        os_info("time: TSC %u MHz (calibrated over %u ms)", tsc_per_us, ms);
    }
}

u64 os_time_us(void)
{
    if (!tsc_per_us) time_calibrate();
    return cpu_rdtsc() / tsc_per_us;
}

void os_sleep_us(u32 us)
{
    u64 end = os_time_us() + us;
    while (os_time_us() < end)
        ;
}

/* ------------------------------------------------------------------ PCI */

static u32 pci_bdf;          /* bus << 16 | dev << 11 | fn << 8 */
static nv_bool pci_found;

static u32 cfg_read(u32 bdf, u32 off)
{
    u32 f = cpu_save_flags_cli(), v;
    io_out32(0xCF8, 0x80000000u | bdf | (off & 0xFCu));
    v = io_in32(0xCFC);
    cpu_restore_flags(f);
    return v;
}

static void cfg_write(u32 bdf, u32 off, u32 v)
{
    u32 f = cpu_save_flags_cli();
    io_out32(0xCF8, 0x80000000u | bdf | (off & 0xFCu));
    io_out32(0xCFC, v);
    cpu_restore_flags(f);
}

u32 os_pci_read32(u32 offset) { return cfg_read(pci_bdf, offset); }
void os_pci_write32(u32 offset, u32 value) { cfg_write(pci_bdf, offset, value); }

int os_device_open(void)
{
    u32 bus, dev, fn, id, cls, cmd;
    if (!tsc_per_us) time_calibrate();
    for (bus = 0; bus < 256 && !pci_found; bus++)
        for (dev = 0; dev < 32 && !pci_found; dev++)
            for (fn = 0; fn < 8; fn++) {
                u32 bdf = bus << 16 | dev << 11 | fn << 8;
                id = cfg_read(bdf, 0x00);
                if ((id & 0xFFFFu) == 0xFFFFu) { if (fn == 0) break; continue; }
                cls = cfg_read(bdf, 0x08);
                if ((id & 0xFFFFu) == 0x10DEu && (cls >> 24) == 0x03u) {
                    pci_bdf = bdf;
                    pci_found = NV_TRUE;
                    break;
                }
                if (fn == 0 && !(cfg_read(bdf, 0x0C) & 0x00800000u)) break;   /* single-function */
            }
    if (!pci_found) {
        os_err("pci: no NVIDIA display controller found");
        return -1;
    }
    id = cfg_read(pci_bdf, 0x00);
    cmd = cfg_read(pci_bdf, 0x04);
    os_info("pci: %02x:%02x.%u %04x:%04x, command %04x, irq line %u", pci_bdf >> 16, (pci_bdf >> 11) & 31,
            (pci_bdf >> 8) & 7, id & 0xFFFFu, id >> 16, cmd & 0xFFFFu, cfg_read(pci_bdf, 0x3C) & 0xFFu);
    if ((cmd & 0x6u) != 0x6u) {
        cfg_write(pci_bdf, 0x04, (cmd & 0xFFFFu) | 0x6u);   /* memory decode, bus master */
        os_info("pci: command %04x -> %04x", cmd & 0xFFFFu, cfg_read(pci_bdf, 0x04) & 0xFFFFu);
    }
    return 0;
}

void os_device_close(void) { }

/* BAR n lives at 0x10 + 4 n for the three we use (BAR1 and BAR3 are the
 * low halves of 64-bit BARs, docs/hw/STATUS.md). */
static int bar_info(enum os_bar bar, u64 *phys, u64 *size)
{
    u32 reg = 0x10u + 4u * (u32)bar, lo, hi = 0, f, cmd, probe;
    lo = cfg_read(pci_bdf, reg);
    if (lo & 1u) return -1;                               /* I/O BAR */
    if ((lo & 6u) == 4u) hi = cfg_read(pci_bdf, reg + 4);
    f = cpu_save_flags_cli();
    cmd = cfg_read(pci_bdf, 0x04);
    cfg_write(pci_bdf, 0x04, cmd & ~0x3u);
    cfg_write(pci_bdf, reg, 0xFFFFFFFFu);
    probe = cfg_read(pci_bdf, reg);
    cfg_write(pci_bdf, reg, lo);
    cfg_write(pci_bdf, 0x04, cmd);
    cpu_restore_flags(f);
    *phys = (u64)hi << 32 | (lo & ~0xFu);
    *size = (u64)(~(probe & ~0xFu) + 1u);
    return 0;
}

int os_bar_map(enum os_bar bar, u64 size, struct os_bar_map *out)
{
    u64 phys, full;
    u32 lin;
    os_memset(out, 0, sizeof *out);
    if (!pci_found || bar_info(bar, &phys, &full)) return -1;
    if (!size || size > full) size = full;
    if (phys >> 32 || !size || size > 0x40000000ull) {
        os_err("bar%u: %llx size %llx cannot be mapped", (u32)bar, (unsigned long long)phys, (unsigned long long)size);
        return -1;
    }
    lin = vmm_map_phys_to_linear((u32)phys, (u32)size, 0);
    if (lin == 0xFFFFFFFFu) {
        os_err("bar%u: _MapPhysToLinear(%08x, %08x) failed", (u32)bar, (u32)phys, (u32)size);
        return -1;
    }
    out->cpu = (volatile u8 *)lin;
    out->phys = phys;
    out->size = size;
    os_info("bar%u: phys %08x size %u MB -> linear %08x", (u32)bar, (u32)phys, (u32)(size >> 20), lin);
    return 0;
}

void os_bar_unmap(struct os_bar_map *m)
{
    os_memset(m, 0, sizeof *m);     /* _MapPhysToLinear has no inverse */
}

/* ------------------------------------------------------------------ memory */

void *os_malloc(u32 size)
{
    return (void *)vmm_heap_allocate(size ? size : 1, HEAPZEROINIT);
}

void os_free(void *p)
{
    if (p) vmm_heap_free((u32)p, 0);
}

void os_memset(void *p, int c, u32 n)
{
    u8 *d = (u8 *)p;
    while (n--) *d++ = (u8)c;
}

void os_memcpy(void *dst, const void *src, u32 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
}

int os_pinned_alloc(u64 size, nv_bool contiguous, struct os_pinned *out)
{
    u32 pages, phys = 0;
    unsigned long long r;
    (void)contiguous;
    os_memset(out, 0, sizeof *out);
    if (!size || size > 0x10000000ull) return -1;
    pages = (u32)((size + 4095u) >> 12);
    r = vmm_page_allocate(pages, PG_SYS, 0, 0, 0, 0x000FFFFFu, &phys,
                          PAGEFIXED | PAGEZEROINIT | PAGEUSEALIGN | PAGECONTIG);
    if (!(u32)r) {
        os_err("pinned: _PageAllocate(%u pages, contiguous) failed", pages);
        return -1;
    }
    out->os_private = (void *)(u32)r;              /* handle */
    out->cpu = (void *)(u32)(r >> 32);             /* linear address */
    out->bus = phys;
    out->size = (u64)pages << 12;
    out->contiguous = NV_TRUE;
    return 0;
}

void os_pinned_free(struct os_pinned *p)
{
    if (p->os_private) vmm_page_free((u32)p->os_private, 0);
    os_memset(p, 0, sizeof *p);
}

/* ------------------------------------------------------------------ IRQ, INT 10h (phase 2, later) */

int os_irq_hook(os_irq_fn fn, void *ctx)
{
    (void)fn; (void)ctx;
    return -1;
}

void os_irq_unhook(void) { }

int os_int10(struct os_int10_regs *r)
{
    (void)r;
    return -1;
}
