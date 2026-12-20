/* SPDX-License-Identifier: MIT */
/*
 * os.h - the OS layer the portable core builds on.
 *
 * Two implementations:
 *   linux_vfio.c   user space over /dev/vfio, for bring-up and tests
 *   win9x_vxd.c    ring 0 over VMM/VPICD services, for nv50core.vxd
 *
 * Everything the core needs from the host is here and nowhere else. If a
 * core file wants something that is not in this header, the question is
 * first whether the core should want it at all.
 */
#ifndef NV50_OS_H
#define NV50_OS_H

#include "nv50core/types.h"

/* -------------------------------------------------------------- device */

/* Which PCI BAR. BAR2 is the 64-bit upper half of BAR1 on this card. */
enum os_bar { OS_BAR0_MMIO = 0, OS_BAR1_FB = 1, OS_BAR3_RAMIN = 3 };

struct os_bar_map {
    volatile u8 *cpu;       /* CPU-visible mapping */
    u64 phys;               /* bus address */
    u64 size;
};

/* Opens the single supported device (the GTS 250). Returns 0 on success. */
int  os_device_open(void);
void os_device_close(void);
/* Linux only (linux_vfio.c): the device for the card-information report
 * (nv50tool report, tools/cardinfo): opened without the bus-master enable,
 * BARs mapped for reading only unless `bar_writes` (the report's writing
 * switches), config writes refused unless `cfg_writes` (those and the PROM
 * read's config 0x50). The device's PCI address (domain:bus:dev.fn), NULL
 * on failure. */
const char *os_device_open_report(nv_bool bar_writes, nv_bool cfg_writes);

/* Maps a BAR (whole or prefix). size 0 = whole BAR. */
int  os_bar_map(enum os_bar bar, u64 size, struct os_bar_map *out);
void os_bar_unmap(struct os_bar_map *m);

/* PCI configuration space, 32-bit accesses. */
u32  os_pci_read32(u32 offset);
void os_pci_write32(u32 offset, u32 value);

/* -------------------------------------------------------------- MMIO */

/* All register access goes through these so a debug build can trace it.
 *
 * NV50_OS_MMIO_FUNCS (test builds only: the simgpu build of the core and the
 * trace recorder in core/tests) turns them into extern functions that the
 * OS layer implements (core/os/sim_os.c, core/tests/fake_os.c), so every
 * BAR0/BAR3 access the core makes can be routed to a device model or
 * recorded. The core also marks its register sequences with NV_SRC("nvkm
 * file:line") tags naming the nouveau line they port; in those builds the
 * OS layer receives the tag through os_trace_src() and attaches it to the
 * accesses that follow (core/design.md "Golden traces"). Production
 * builds (VxD, nv50tool over VFIO) keep the inline pointer accesses below
 * and NV_SRC compiles to nothing. */
#if defined(NV50_OS_MMIO_FUNCS)
u32  os_rd32(const struct os_bar_map *m, u32 off);
void os_wr32(const struct os_bar_map *m, u32 off, u32 v);
u8   os_rd08(const struct os_bar_map *m, u32 off);
void os_wr08(const struct os_bar_map *m, u32 off, u8 v);
const char *os_trace_src(const char *where);    /* returns the previous tag */
#define NV_SRC(where) ((void)os_trace_src(where))
/* For helpers called from tagged sequences (flushes, window moves): tag the
 * helper's own accesses, then give the caller its tag back. */
#define NV_SRC_SCOPE(where) const char *nv_src_prev_ = os_trace_src(where)
#define NV_SRC_END() ((void)os_trace_src(nv_src_prev_))
#else
#define NV_SRC(where) ((void)0)
#define NV_SRC_SCOPE(where) int nv_src_prev_ = 0
#define NV_SRC_END() ((void)nv_src_prev_)
static __inline u32 os_rd32(const struct os_bar_map *m, u32 off)
{
    return *(volatile u32 *)(m->cpu + off);
}
static __inline void os_wr32(const struct os_bar_map *m, u32 off, u32 v)
{
    *(volatile u32 *)(m->cpu + off) = v;
}
static __inline u8 os_rd08(const struct os_bar_map *m, u32 off)
{
    return *(volatile u8 *)(m->cpu + off);
}
static __inline void os_wr08(const struct os_bar_map *m, u32 off, u8 v)
{
    *(volatile u8 *)(m->cpu + off) = v;
}
#endif

/* Memory barrier between CPU writes and a GPU doorbell. */
void os_wmb(void);

/* -------------------------------------------------------------- memory */

/* Pinned system memory the GPU can reach. On Linux this is IOMMU-mapped
 * through VFIO at bus address == the returned `bus`; on Win9x it is
 * _PageAllocate'd, locked, and the physical pages are reported. */
struct os_pinned {
    void *cpu;              /* CPU address (ring-3 visible on Win9x) */
    u64   bus;              /* bus address of the first page */
    u64   size;
    void *os_private;
    nv_bool contiguous;     /* all pages physically contiguous */
};

int  os_pinned_alloc(u64 size, nv_bool contiguous, struct os_pinned *out);
void os_pinned_free(struct os_pinned *p);

/* Plain host memory for core bookkeeping (not GPU visible). */
void *os_malloc(u32 size);
void  os_free(void *p);
void  os_memset(void *p, int c, u32 n);
void  os_memcpy(void *d, const void *s, u32 n);

/* -------------------------------------------------------------- IRQ */

typedef void (*os_irq_fn)(void *ctx);

/* Hooks the device's legacy INTx. The handler runs with the line masked;
 * the core must clear PMC_INTR sources before returning, then the OS layer
 * unmasks. */
int  os_irq_hook(os_irq_fn fn, void *ctx);
void os_irq_unhook(void);

/* -------------------------------------------------------------- lock */

/* One lock serialises the core between the interrupt handler and everything
 * else: the handler and the main path both do read-modify-write sequences
 * on the same registers (0x2500, 0x2600 + id * 4 via nv50_chan_kill,
 * 0x100c90) and read c->chans[]. The core takes it in nv50_intr and in its
 * entry points (init/fini, channel create/destroy/submit/kill, BO
 * alloc/free/reap, hang dump); it must be recursive, because those nest
 * (nv50_chan_destroy services interrupts while it drains). It is never
 * held across os_irq_unhook(). Linux: a recursive pthread mutex; VxD:
 * pushfd/cli ... popfd (see win9x_vxd.c). */
void os_lock(void);
void os_unlock(void);
/* Linux only (linux_vfio.c): the longest outermost hold of the lock since
 * the last call, in microseconds, and how many holds there were (*holds);
 * both start over. nv50tool's hold-probe (docs/testing.md 2.3). */
u64  os_lock_hold_take(u32 *holds);

/* -------------------------------------------------------------- time */

u64  os_time_us(void);            /* monotonic microseconds */
void os_sleep_us(u32 us);         /* may spin for small values */

/* -------------------------------------------------------------- INT 10h */

/* Real-mode BIOS call for VBE. Only the registers VBE uses. Returns 0 if
 * the call was made (check ax for the VBE status). On Linux this is only
 * available inside the VM path and returns -1 otherwise. */
struct os_int10_regs {
    u16 ax, bx, cx, dx, di, es;
    u32 buf_lin;            /* low-memory buffer for ES:DI, allocated by the OS layer */
    u32 buf_size;
};
int os_int10(struct os_int10_regs *r);

/* -------------------------------------------------------------- log */

enum os_log_level { OS_LOG_ERR = 0, OS_LOG_WARN = 1, OS_LOG_INFO = 2, OS_LOG_DBG = 3 };

/* printf-subset: %s %d %u %x %08x %llx %llu %p. u32 arguments are 32 bits
 * on every target that implements this (VxD: wcc386, Linux); pass u64 as
 * unsigned long long with %llx/%llu (bar.c and bo.c do). */
void os_log(enum os_log_level lvl, const char *fmt, ...);
void os_log_set_level(enum os_log_level lvl);

#define os_err(...)  os_log(OS_LOG_ERR,  __VA_ARGS__)
#define os_warn(...) os_log(OS_LOG_WARN, __VA_ARGS__)
#define os_info(...) os_log(OS_LOG_INFO, __VA_ARGS__)
#define os_dbg(...)  os_log(OS_LOG_DBG,  __VA_ARGS__)

/* Fatal: logs and stops. Linux aborts; the VxD logs to COM1 and spins so
 * the serial log is complete. */
void os_panic(const char *why);

#endif /* NV50_OS_H */
