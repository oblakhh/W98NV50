/* SPDX-License-Identifier: MIT */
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
 *   os_irq_hook         VPICD, shared line (below); on refusal the core polls
 *   os_lock/os_unlock   pushfd; cli ... popfd with a nesting stack. Single
 *                       CPU (Win9x), and a VPICD handler runs with
 *                       interrupts off, so this is the whole lock.
 *   os_time_us          RDTSC, calibrated against Get_System_Time (ms) at
 *                       open; os_sleep_us spins.
 *   os_int10            not yet: returns -1
 *   os_log              the VxD's log ring (vxd/log.c, with a time stamp)
 *                       and COM1 at 115200 8N1, direct port I/O, set up on
 *                       the first message (docs/architecture.md direction 18: COM1
 *                       is disabled in the guest so VCOMM leaves it alone);
 *                       COM1 only when vxd/log.c says so (LogTo, api.h:
 *                       by default only under QEMU) and the UART is there
 *                       (its line status does not read 0xFF)
 *   os_panic            log, then cli; hlt forever, so the log is complete
 *
 * Build: vxd/Makefile (wcc386 with the VxD flags of tools/gen/watcom_check.py).
 */
#include "os/os.h"
#include "nv50core/core.h"
#include "vmm9x.h"
#include "vxdlog.h"
#include <stdarg.h>

#if !defined(__WATCOMC__) || !defined(__386__)
#error "win9x_vxd.c is nv50core.vxd's OS layer: wcc386 only (vxd/Makefile)"
#endif

/* ------------------------------------------------------------------ log */

#define COM1 0x3F8u

static nv_bool com1_ready, com1_absent;
static enum os_log_level log_level = OS_LOG_INFO;

/* docs/history/plans/display-recovery-plan.md G7 (O3): a UART that is there
 * but whose transmitter never empties costs COM1_SPIN port reads for every
 * character of every line, interrupts off. COM1_STUCK characters in a row
 * like that and COM1 is off for the session, one line in the ring. Belt
 * and braces: on a PC LogTo's automatic setting leaves COM1 alone already
 * (port 0xE9 reads 0xFF there; vxd/log.c), and with the BIOS's serial
 * port off the line status reads 0xFF (com1_init); the phantom COM ports
 * of 2026-11-15 were Windows' device entries, not the UART
 * (docs/hardware.md 4). */
#define COM1_SPIN       100000u
#define COM1_STUCK      16u
static u32 com1_stuck;
static nv_bool com1_gave_up;

static void com1_init(void)
{
    com1_ready = NV_TRUE;
    /* no UART at 0x3F8 (off in the BIOS, none on the board): nothing
     * decodes the port and the line status reads 0xFF; writing would only
     * cost time */
    if (io_in8(COM1 + 5) == 0xFFu) {
        com1_absent = NV_TRUE;
        return;
    }
    io_out8(COM1 + 1, 0x00);      /* no interrupts */
    io_out8(COM1 + 3, 0x80);      /* DLAB */
    io_out8(COM1 + 0, 0x01);      /* divisor 1: 115200 */
    io_out8(COM1 + 1, 0x00);
    io_out8(COM1 + 3, 0x03);      /* 8N1 */
    io_out8(COM1 + 2, 0xC7);      /* FIFO on, cleared */
    io_out8(COM1 + 4, 0x03);      /* DTR, RTS */
}

static void com1_putc(char ch)
{
    u32 spin = 0;
    while (!(io_in8(COM1 + 5) & 0x20) && ++spin < COM1_SPIN)
        ;
    if (spin < COM1_SPIN) {
        com1_stuck = 0;
    } else if (++com1_stuck >= COM1_STUCK) {
        com1_absent = NV_TRUE;
        com1_gave_up = NV_TRUE;
        return;
    }
    io_out8(COM1, (u8)ch);
}

void vxd_com1_write(const char *s, u32 n)
{
    static const char gave_up[] = "[E] log: COM1's transmitter did not empty for 16 characters in a row: COM1 is off "
                                  "for this session (the ring keeps every line)\n";
    if (!com1_ready) com1_init();
    if (com1_absent) return;
    for (; n && !com1_absent; s++, n--) {
        if (*s == '\r') continue;           /* the HAL's lines end in CR LF already */
        if (*s == '\n') com1_putc('\r');
        com1_putc(*s);
    }
    if (com1_gave_up) {
        com1_gave_up = NV_FALSE;
        vxd_log_put(gave_up, sizeof gave_up - 1);   /* interrupts are off here as in every caller */
    }
}

/* ------------------------------------------------------------------ time stamps (vxd/log.c) */

static u32 tsc_per_us;
static unsigned long long log_tsc0;

void vxd_log_epoch(void)
{
    log_tsc0 = cpu_rdtsc();
}

u32 vxd_log_ms(void)
{
    if (!tsc_per_us) return 0;      /* not os_time_us: its calibration logs */
    return (u32)((cpu_rdtsc() - log_tsc0) / ((unsigned long long)tsc_per_us * 1000u));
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
    vxd_log_put(line, (u32)(b.p - line));
    if (vxd_log_com1()) vxd_com1_write(line, (u32)(b.p - line));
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
 * low halves of 64-bit BARs, docs/history/hardware-2026-12-13.md). */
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

/* IRQ state (os_irq_hook below); BAR0's mapping fills in irq_pmc_intr. */
static os_irq_fn irq_fn;
static void *irq_ctx;
static u32 irq_handle, irq_line, irq_count, irq_result;
static volatile u32 *irq_pmc_intr;              /* BAR0 + 0x100 (PMC_INTR_HOST) */
static volatile u32 *irq_pmc_en;                /* BAR0 + 0x140 (PMC_INTR_EN_HOST) */
static struct vpicd_irq_descriptor irq_vid;

/* ------------------------------------------------------------ write-combining
 * The CPU writes into VRAM through BAR1 (the DIB engine, pushbuffers); kept
 * uncached that runs at about 100 MB/s (docs/history/hardware-2026-12-13.md 2026-11-02).
 *
 * 1. MTRR.VXD (MTRRSetPhysicalCacheTypeRange, FRAMEBUFFERCACHED), what
 *    display drivers use. Windows 98's MTRR.VXD answers STATUS_NOT_SUPPORTED
 *    (c00000bb) on the AMD host of the test VM, and guest MTRRs would not
 *    reach the hardware under AMD nested paging anyway.
 * 2. Otherwise PAT: entry 4 (PTE bit 7 set, PCD = PWT = 0) becomes WC and
 *    BAR1's 4 KB PTEs get bit 7. Windows 98 predates PAT and never sets bit
 *    7 in a 4 KB PTE, so no other mapping changes type. The page tables are
 *    reached by mapping CR3's page directory and the page tables with
 *    _MapPhysToLinear (a few dozen pages of linear space, never released),
 *    and every PTE is checked to point at BAR1's physical page before it is
 *    touched; anything unexpected leaves the mapping uncached. */
static u32 cpu_read_cr3(void);
#pragma aux cpu_read_cr3 = "mov eax, cr3" value [eax] modify exact [eax];
static void cpu_invlpg(u32 lin);
#pragma aux cpu_invlpg = "invlpg [eax]" parm [eax] modify exact [];
static void cpu_cpuid1(u32 *edx_out);
#pragma aux cpu_cpuid1 = "push ebx" "push edi" "mov edi, eax" "mov eax, 1" "cpuid" "mov [edi], edx" "pop edi" "pop ebx" \
    parm [eax] modify exact [eax ecx edx];
static void cpu_rdmsr(u32 msr, u32 *lo, u32 *hi);
#pragma aux cpu_rdmsr = "push esi" "mov esi, edx" "rdmsr" "mov [esi], eax" "mov [ebx], edx" "pop esi" \
    parm [ecx] [edx] [ebx] modify exact [eax edx];
static void cpu_wrmsr(u32 msr, u32 lo, u32 hi);
#pragma aux cpu_wrmsr = "wrmsr" parm [ecx] [eax] [edx] modify exact [];

#define MSR_PAT         0x277u
#define PAT_WC          0x01u
#define PTE_P           0x001u
#define PTE_PWT         0x008u
#define PTE_PCD         0x010u
#define PDE_PS          0x080u
#define PTE_PAT         0x080u          /* in a 4 KB PTE */

static u32 pat_pt_lin[256];             /* page table mappings, per 4 MB of the BAR */

static int bar_pat_write_combine(const char *what, u32 lin, u32 phys, u32 size)
{
    u32 edx = 0, lo = 0, hi = 0, cr3, pd_lin, i, npages = size >> 12, done = 0;
    volatile u32 *pd, *pt = 0;
    u32 pt_index = 0xFFFFFFFFu, first_pde = lin >> 22;

    cpu_cpuid1(&edx);
    if (!(edx & (1u << 16))) {
        os_warn("%s: no PAT on this CPU, it stays uncached", what);
        return -1;
    }
    cr3 = cpu_read_cr3();
    pd_lin = vmm_map_phys_to_linear(cr3 & ~0xFFFu, 4096, 0);
    if (pd_lin == 0xFFFFFFFFu) {
        os_warn("%s: cannot map the page directory (CR3 %08x)", what, cr3);
        return -1;
    }
    pd = (volatile u32 *)pd_lin;
    /* Check every PTE first, change nothing on a surprise. */
    for (i = 0; i < npages; i++) {
        u32 l = lin + (i << 12), pde = pd[l >> 22], pte;
        if (!(pde & PTE_P) || (pde & PDE_PS)) {
            os_warn("%s: PDE %08x for %08x is %s, it stays uncached", what, pde, l,
                    (pde & PTE_P) ? "a 4 MB page" : "not present");
            return -1;
        }
        if ((l >> 22) != pt_index) {
            u32 m = (l >> 22) - first_pde < 256u ? vmm_map_phys_to_linear(pde & ~0xFFFu, 4096, 0) : 0xFFFFFFFFu;
            if (m == 0xFFFFFFFFu) {
                os_warn("%s: cannot map the page table at %08x", what, pde & ~0xFFFu);
                return -1;
            }
            pat_pt_lin[(l >> 22) - first_pde] = m;
            pt = (volatile u32 *)m;
            pt_index = l >> 22;
        }
        pte = pt[(l >> 12) & 0x3FFu];
        if (!(pte & PTE_P) || (pte & ~0xFFFu) != phys + (i << 12)) {
            os_warn("%s: PTE %08x for %08x does not map %08x, it stays uncached", what, pte, l,
                    phys + (i << 12));
            return -1;
        }
    }
    cpu_rdmsr(MSR_PAT, &lo, &hi);
    if ((hi & 0xFFu) != PAT_WC) cpu_wrmsr(MSR_PAT, lo, (hi & ~0xFFu) | PAT_WC);
    for (i = 0; i < npages; i++) {
        u32 l = lin + (i << 12), idx = (l >> 12) & 0x3FFu;
        pt = (volatile u32 *)pat_pt_lin[(l >> 22) - first_pde];
        pt[idx] = (pt[idx] & ~(PTE_PCD | PTE_PWT)) | PTE_PAT;
        cpu_invlpg(l);
        done++;
    }
    os_info("%s: write-combining through PAT entry 4 (PAT %08x%08x -> %08x%08x), %u pages", what, hi, lo,
            (hi & ~0xFFu) | PAT_WC, lo, done);
    return 0;
}

static void bar_write_combine(u32 lin, u32 phys, u32 size)
{
    if (mtrr_get_version()) {
        u32 st = mtrr_set_physical_cache_type_range(phys, 0, size, MTRR_FRAMEBUFFERCACHED);
        if (st == 0) {
            os_info("bar1: write-combining through MTRR.VXD");
            return;
        }
        os_info("bar1: MTRR.VXD refused write-combining (status %08x), trying PAT", st);
    }
    bar_pat_write_combine("bar1", lin, phys, size);
}

/* The VBIOS's VBE modes give a DOS program its linear framebuffer at BAR3
 * + NV50_BAR3_VBE_OFFSET (16 MiB of BAR3's upper half, an alias of VRAM
 * from 0: docs/hw/display.md "Framebuffer address"), which the program
 * maps itself (DPMI 0800h); uncached, a game that draws its pixels there
 * one byte at a time needs a whole frame's time for an 800x600 picture
 * (Duke Nukem 3D on the test PC, 2026-11-19). BAR3's lower half is
 * instance memory and stays uncached.
 *  1. MTRR.VXD, as for BAR1. It refuses where the firmware's own ranges
 *     overlap there (the test PC: status c0000001, an uncached range over
 *     f0000000-ffffffff), and in the VM.
 *  2. Otherwise PAT on the driver's own mapping of those 16 MiB: VMM maps
 *     a physical range once (_MapPhysToLinear hands the same linear
 *     address out again), so the DOS program's mapping is these PTEs, and
 *     PAT write-combining holds under an uncached MTRR (Intel SDM, the
 *     table of effective memory types).
 * `LfbWC` 0 in the settings key: neither. */
static void lfb_write_combine(u32 bar3_lin, u32 bar3_phys, u32 bar3_size)
{
    u32 on = 1, st = 0, base = bar3_phys + (u32)NV50_BAR3_VBE_OFFSET, size = bar3_size - (u32)NV50_BAR3_VBE_OFFSET;
    if (bar3_size <= NV50_BAR3_VBE_OFFSET || (size & (size - 1)) || (base & (size - 1))) return;
    if (!vxd_reg_number("LfbWC", &on) && !on) {
        os_warn("bar3: LfbWC 0: the VBE modes' linear framebuffer (%08x, %u MB) stays uncached", base, size >> 20);
        return;
    }
    if (mtrr_get_version()) {
        st = mtrr_set_physical_cache_type_range(base, 0, size, MTRR_FRAMEBUFFERCACHED);
        if (st == 0) {
            os_info("bar3: the VBE modes' linear framebuffer (%08x, %u MB) write-combining through MTRR.VXD", base, size >> 20);
            return;
        }
    }
    os_info("bar3: the VBE modes' linear framebuffer (%08x, %u MB): MTRR.VXD %s (status %08x), trying PAT on the mapping at %08x",
            base, size >> 20, mtrr_get_version() ? "refused write-combining" : "is not there", st,
            bar3_lin + (u32)NV50_BAR3_VBE_OFFSET);
    bar_pat_write_combine("bar3: the VBE modes' linear framebuffer", bar3_lin + (u32)NV50_BAR3_VBE_OFFSET, base, size);
}

/* The memory types as the CPU has them, after the calls above: the
 * default, and every variable range in use (types: 0 uncached, 1
 * write-combining, 4 write-through, 5 write-protected, 6 write-back). Only
 * on a CPU that says it has MTRRs (CPUID.1 EDX bit 12). */
static void mtrr_log(void)
{
    u32 edx = 0, lo, hi, cap, i, n;
    cpu_cpuid1(&edx);
    if (!(edx & (1u << 12))) {
        os_info("mtrr: the CPU has none (CPUID.1 EDX %08x)", edx);
        return;
    }
    cpu_rdmsr(0xFEu, &cap, &hi);
    cpu_rdmsr(0x2FFu, &lo, &hi);
    n = cap & 0xffu;
    os_info("mtrr: %u variable ranges, write-combining %s, default type %u, %s (cap %08x, def %08x)", n,
            cap & 0x400u ? "supported" : "NOT supported", lo & 0xffu, lo & 0x800u ? "enabled" : "DISABLED", cap, lo);
    if (n > 16u) n = 16u;
    for (i = 0; i < n; i++) {
        u32 blo, bhi, mlo, mhi;
        cpu_rdmsr(0x200u + 2u * i, &blo, &bhi);
        cpu_rdmsr(0x201u + 2u * i, &mlo, &mhi);
        if (mlo & 0x800u)
            os_info("mtrr: range %u: base %x%08x mask %x%08x type %u", i, bhi, blo & 0xfffff000u, mhi, mlo & 0xfffff000u,
                    blo & 0xffu);
    }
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
    /* Readers are unaffected (WC reads are uncached too); pb.c's locked
     * barrier and the uncached IB_PUT store drain the write-combining
     * buffers before each kick (Intel SDM 11.3.1). */
    if (bar == OS_BAR1_FB) bar_write_combine(lin, (u32)phys, (u32)size);
    if (bar == OS_BAR3_RAMIN) {
        lfb_write_combine(lin, (u32)phys, (u32)size);
        mtrr_log();
    }
    if (bar == OS_BAR0_MMIO) {
        irq_pmc_intr = (volatile u32 *)(lin + 0x100u);  /* PMC_INTR_HOST */
        irq_pmc_en = (volatile u32 *)(lin + 0x140u);    /* PMC_INTR_EN_HOST */
    }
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

/* ------------------------------------------------------------------ IRQ
 * The card's INTx (PCI config 0x3C) through VPICD, shared: VDD or another
 * driver may sit on the same line. The hardware interrupt procedure
 * claims the interrupt only when PMC_INTR (BAR0 0x100) shows a source,
 * lets the core service it (nv50_intr clears the sources and rearms),
 * then EOIs; otherwise it returns with carry set and VPICD asks the next
 * handler. If VPICD refuses (the line taken without sharing), the core
 * keeps polling from its waits (intr.c). */

static u32 irq_service(void)
{
    /* ours only while the core has the card's interrupts armed: after an
     * unhandled source (intr.c) it leaves them off, the stray bit stays in
     * PMC_INTR_HOST, and claiming every interrupt on the shared line would
     * starve the other device (review 2026-11-06) */
    if (!irq_fn || !irq_pmc_intr || !*irq_pmc_intr || !irq_pmc_en || !*irq_pmc_en) return 0;
    irq_fn(irq_ctx);
    vpicd_phys_eoi(irq_handle);
    irq_count++;
    return 1;
}

__declspec(naked) static void irq_hw_entry(void)
{
    _asm {
        pushad
        call    irq_service
        mov     irq_result, eax
        popad
        cmp     irq_result, 1           ; carry = not ours
        ret
    }
}

int os_irq_hook(os_irq_fn fn, void *ctx)
{
    irq_line = pci_found ? (cfg_read(pci_bdf, 0x3C) & 0xFFu) : 0;
    if (!irq_line || irq_line >= 16 || !irq_pmc_intr) {
        os_warn("irq: no usable line (%u)", irq_line);
        return -1;
    }
    irq_fn = fn;
    irq_ctx = ctx;
    os_memset(&irq_vid, 0, sizeof irq_vid);
    irq_vid.irq_number = (u16)irq_line;
    irq_vid.options = VPICD_OPT_CAN_SHARE;
    irq_vid.hw_int_proc = (u32)irq_hw_entry;
    irq_vid.iret_time_out = 500;
    irq_handle = vpicd_virtualize_irq(&irq_vid);
    if (!irq_handle) {
        os_warn("irq %u: VPICD_Virtualize_IRQ refused (line taken without sharing?)", irq_line);
        irq_fn = 0;
        return -1;
    }
    vpicd_physically_unmask(irq_handle);
    os_info("irq %u: hooked through VPICD, handle %08x", irq_line, irq_handle);
    return 0;
}

void os_irq_unhook(void)
{
    if (!irq_handle) return;
    vpicd_force_default_behavior(irq_handle);
    os_info("irq %u: released after %u interrupts", irq_line, irq_count);
    irq_handle = 0;
    irq_fn = 0;
}

int os_int10(struct os_int10_regs *r)
{
    (void)r;
    return -1;
}
