/* SPDX-License-Identifier: MIT */
/*
 * linux_vfio.c - OS layer over VFIO for Linux user-space bring-up.
 *
 * Preconditions (see docs/environment.md):
 *   - intel_iommu=on, the card bound to vfio-pci (driverctl set-override)
 *   - the user can open /dev/vfio/vfio and /dev/vfio/<group>
 *   - RLIMIT_MEMLOCK large enough for the pinned allocations
 *
 * Device selection: $NV50_PCI (e.g. 0000:01:00.0), else the first NVIDIA
 * VGA device bound to vfio-pci.
 */
#include "os/os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <sys/time.h>
#include <linux/vfio.h>

struct vfio_state {
    char  bdf[32];
    int   container;
    int   group;
    int   device;
    struct vfio_region_info cfg;
    struct vfio_region_info bar[6];
    /* IRQ */
    int   irq_efd;
    pthread_t irq_thread;
    volatile int irq_running;
    os_irq_fn irq_fn;
    void *irq_ctx;
    /* DMA iova allocator: bump pointer in a window the core never uses for VRAM */
    u64   iova_next;
    /* os_device_open_report: no bus-master enable; without `bar_wr` the
     * BARs are mapped for reading only, without `cfg_wr` config writes are
     * refused */
    int   report, bar_wr, cfg_wr;
};

static struct vfio_state vs;
static enum os_log_level log_level = OS_LOG_INFO;

/* Bus addresses handed to the GPU for pinned memory. Anything works with an
 * IOMMU; keep it away from 0 and from where VRAM-offset arithmetic might
 * accidentally land. */
#define VFIO_IOVA_BASE  0x100000000ull

/* -------------------------------------------------------------- helpers */

static int read_sysfs_hex(const char *path, unsigned *out)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int r = fscanf(f, "%x", out);
    fclose(f);
    return r == 1 ? 0 : -1;
}

static int find_device(char *bdf, size_t n)
{
    const char *env = getenv("NV50_PCI");
    if (env && *env) {
        snprintf(bdf, n, "%s", env);
        return 0;
    }
    DIR *d = opendir("/sys/bus/pci/devices");
    if (!d) return -1;
    struct dirent *e;
    int found = -1;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[300];
        unsigned vendor = 0, cls = 0;
        snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/vendor", e->d_name);
        if (read_sysfs_hex(p, &vendor) || vendor != 0x10de) continue;
        snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/class", e->d_name);
        if (read_sysfs_hex(p, &cls) || (cls >> 16) != 0x03) continue;
        /* must be bound to vfio-pci */
        char link[300], target[300];
        snprintf(link, sizeof link, "/sys/bus/pci/devices/%s/driver", e->d_name);
        ssize_t l = readlink(link, target, sizeof target - 1);
        if (l <= 0) continue;
        target[l] = 0;
        if (!strstr(target, "vfio-pci")) continue;
        snprintf(bdf, n, "%.31s", e->d_name);
        found = 0;
        break;
    }
    closedir(d);
    return found;
}

static int group_of(const char *bdf)
{
    char link[300], target[300];
    snprintf(link, sizeof link, "/sys/bus/pci/devices/%s/iommu_group", bdf);
    ssize_t l = readlink(link, target, sizeof target - 1);
    if (l <= 0) return -1;
    target[l] = 0;
    const char *slash = strrchr(target, '/');
    return slash ? atoi(slash + 1) : -1;
}

/* -------------------------------------------------------------- device */

static void vs_reset(void)
{
    memset(&vs, 0, sizeof vs);
    vs.container = vs.group = vs.device = -1;
}

static int device_open(void);

int os_device_open(void)
{
    static int inited;
    if (!inited) { vs_reset(); inited = 1; }
    if (vs.device >= 0) return 0;
    return device_open();
}

const char *os_device_open_report(nv_bool bar_writes, nv_bool cfg_writes)
{
    vs_reset();
    vs.report = 1;
    vs.bar_wr = bar_writes ? 1 : 0;
    vs.cfg_wr = cfg_writes ? 1 : 0;
    return device_open() ? NULL : vs.bdf;
}

static int device_open(void)
{

    if (find_device(vs.bdf, sizeof vs.bdf)) {
        os_err("vfio: no NVIDIA VGA device bound to vfio-pci (set NV50_PCI or run tools/vm/switch-gpu.sh vfio)");
        return -1;
    }
    int grp = group_of(vs.bdf);
    if (grp < 0) {
        os_err("vfio: %s has no iommu_group; is intel_iommu=on?", vs.bdf);
        return -1;
    }

    vs.container = open("/dev/vfio/vfio", O_RDWR);
    if (vs.container < 0) { os_err("vfio: open /dev/vfio/vfio: %s", strerror(errno)); return -1; }
    if (ioctl(vs.container, VFIO_GET_API_VERSION) != VFIO_API_VERSION) {
        os_err("vfio: API version mismatch"); goto fail;
    }
    if (!ioctl(vs.container, VFIO_CHECK_EXTENSION, VFIO_TYPE1v2_IOMMU)) {
        os_err("vfio: Type1v2 IOMMU not supported"); goto fail;
    }

    char gpath[64];
    snprintf(gpath, sizeof gpath, "/dev/vfio/%d", grp);
    vs.group = open(gpath, O_RDWR);
    if (vs.group < 0) { os_err("vfio: open %s: %s", gpath, strerror(errno)); goto fail; }

    struct vfio_group_status gs = { .argsz = sizeof gs };
    if (ioctl(vs.group, VFIO_GROUP_GET_STATUS, &gs) || !(gs.flags & VFIO_GROUP_FLAGS_VIABLE)) {
        os_err("vfio: group %d not viable (another device in the group still bound to a host driver?)", grp);
        goto fail;
    }
    if (ioctl(vs.group, VFIO_GROUP_SET_CONTAINER, &vs.container)) {
        os_err("vfio: SET_CONTAINER: %s", strerror(errno)); goto fail;
    }
    if (ioctl(vs.container, VFIO_SET_IOMMU, VFIO_TYPE1v2_IOMMU)) {
        os_err("vfio: SET_IOMMU: %s", strerror(errno)); goto fail;
    }

    vs.device = ioctl(vs.group, VFIO_GROUP_GET_DEVICE_FD, vs.bdf);
    if (vs.device < 0) { os_err("vfio: GET_DEVICE_FD %s: %s", vs.bdf, strerror(errno)); goto fail; }

    struct vfio_device_info di = { .argsz = sizeof di };
    if (ioctl(vs.device, VFIO_DEVICE_GET_INFO, &di)) { os_err("vfio: DEVICE_GET_INFO"); goto fail; }
    if (!(di.flags & VFIO_DEVICE_FLAGS_PCI)) { os_err("vfio: not a PCI device"); goto fail; }

    vs.cfg.argsz = sizeof vs.cfg;
    vs.cfg.index = VFIO_PCI_CONFIG_REGION_INDEX;
    if (ioctl(vs.device, VFIO_DEVICE_GET_REGION_INFO, &vs.cfg)) { os_err("vfio: config region"); goto fail; }

    for (int i = 0; i < 6; i++) {
        vs.bar[i].argsz = sizeof vs.bar[i];
        vs.bar[i].index = VFIO_PCI_BAR0_REGION_INDEX + i;
        if (ioctl(vs.device, VFIO_DEVICE_GET_REGION_INFO, &vs.bar[i]))
            vs.bar[i].size = 0;
    }

    /* Bus mastering must be on for DMA from pushbuffers in sysmem. The
     * report reads only and never needs it. */
    if (!vs.report) {
        u32 cmd = os_pci_read32(0x04);
        if (!(cmd & 0x4)) os_pci_write32(0x04, cmd | 0x4);
    }

    vs.iova_next = VFIO_IOVA_BASE;
    os_info("vfio: opened %s (group %d), BAR0 %llu MB, BAR1 %llu MB, BAR3 %llu MB",
            vs.bdf, grp,
            (unsigned long long)(vs.bar[0].size >> 20),
            (unsigned long long)(vs.bar[1].size >> 20),
            (unsigned long long)(vs.bar[3].size >> 20));
    return 0;

fail:
    os_device_close();
    return -1;
}

void os_device_close(void)
{
    os_irq_unhook();
    if (vs.device >= 0)    close(vs.device);
    if (vs.group >= 0)     close(vs.group);
    if (vs.container >= 0) close(vs.container);
    vs.device = vs.group = vs.container = -1;
}

int os_bar_map(enum os_bar bar, u64 size, struct os_bar_map *out)
{
    int i = (int)bar;
    if (vs.device < 0 || i < 0 || i > 5 || vs.bar[i].size == 0) return -1;
    if (!(vs.bar[i].flags & VFIO_REGION_INFO_FLAG_MMAP)) {
        os_err("vfio: BAR%d not mmap-able", i);
        return -1;
    }
    if (size == 0 || size > vs.bar[i].size) size = vs.bar[i].size;
    int prot = (vs.report && !vs.bar_wr) ? PROT_READ : PROT_READ | PROT_WRITE;
    void *p = mmap(NULL, size, prot, MAP_SHARED, vs.device, vs.bar[i].offset);
    if (p == MAP_FAILED) { os_err("vfio: mmap BAR%d: %s", i, strerror(errno)); return -1; }

    /* Bus address from config space for completeness (the GPU never needs it on Linux). */
    u32 lo = os_pci_read32(0x10 + 4 * i);
    u64 phys = lo & ~0xfull;
    if ((lo & 0x6) == 0x4) phys |= (u64)os_pci_read32(0x14 + 4 * i) << 32;

    out->cpu = p;
    out->phys = phys;
    out->size = size;
    return 0;
}

void os_bar_unmap(struct os_bar_map *m)
{
    if (m->cpu) munmap((void *)m->cpu, m->size);
    m->cpu = NULL;
}

u32 os_pci_read32(u32 offset)
{
    u32 v = 0xffffffffu;
    if (pread(vs.device, &v, 4, vs.cfg.offset + offset) != 4)
        os_warn("vfio: config read @%x failed", offset);
    return v;
}

void os_pci_write32(u32 offset, u32 value)
{
    if (vs.report && !vs.cfg_wr) {
        os_err("vfio: config write @%x refused: the device is open for reading only", offset);
        return;
    }
    if (pwrite(vs.device, &value, 4, vs.cfg.offset + offset) != 4)
        os_warn("vfio: config write @%x failed", offset);
}

/* ---------------------------------------------------------------- lock */

static pthread_mutex_t core_lock;
static pthread_once_t core_lock_once = PTHREAD_ONCE_INIT;

static void core_lock_init(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&core_lock, &a);
    pthread_mutexattr_destroy(&a);
}

/* the outermost hold's length (os_lock_hold_take); only the holder
 * touches these */
static u32 lock_depth, lock_holds;
static u64 lock_t0, lock_max_us;

void os_lock(void)
{
    pthread_once(&core_lock_once, core_lock_init);
    pthread_mutex_lock(&core_lock);
    if (lock_depth++ == 0) lock_t0 = os_time_us();
}

void os_unlock(void)
{
    if (lock_depth && --lock_depth == 0) {
        u64 d = os_time_us() - lock_t0;
        if (d > lock_max_us) lock_max_us = d;
        lock_holds++;
    }
    pthread_mutex_unlock(&core_lock);
}

u64 os_lock_hold_take(u32 *holds)
{
    u64 m;
    pthread_once(&core_lock_once, core_lock_init);
    pthread_mutex_lock(&core_lock);     /* not os_lock: this is no hold of the core's */
    m = lock_max_us;
    if (holds) *holds = lock_holds;
    lock_max_us = 0;
    lock_holds = 0;
    pthread_mutex_unlock(&core_lock);
    return m;
}

void os_wmb(void)
{
    __sync_synchronize();
}

/* -------------------------------------------------------------- memory */

int os_pinned_alloc(u64 size, nv_bool contiguous, struct os_pinned *out)
{
    size = NV_ALIGN(size, 4096);
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_LOCKED | MAP_POPULATE, -1, 0);
    if (p == MAP_FAILED) { os_err("pinned: mmap %llu: %s", (unsigned long long)size, strerror(errno)); return -1; }
    memset(p, 0, size);

    struct vfio_iommu_type1_dma_map dm = {
        .argsz = sizeof dm,
        .flags = VFIO_DMA_MAP_FLAG_READ | VFIO_DMA_MAP_FLAG_WRITE,
        .vaddr = (u64)(uptr)p,
        .iova  = vs.iova_next,
        .size  = size,
    };
    if (ioctl(vs.container, VFIO_IOMMU_MAP_DMA, &dm)) {
        os_err("pinned: MAP_DMA: %s (RLIMIT_MEMLOCK?)", strerror(errno));
        munmap(p, size);
        return -1;
    }
    out->cpu = p;
    out->bus = vs.iova_next;
    out->size = size;
    out->os_private = NULL;
    out->contiguous = NV_TRUE;   /* contiguous in IOVA space, which is what the GPU sees */
    vs.iova_next += size;
    return 0;
}

void os_pinned_free(struct os_pinned *p)
{
    if (!p->cpu) return;
    struct vfio_iommu_type1_dma_unmap du = { .argsz = sizeof du, .iova = p->bus, .size = p->size };
    ioctl(vs.container, VFIO_IOMMU_UNMAP_DMA, &du);
    munmap(p->cpu, p->size);
    p->cpu = NULL;
}

void *os_malloc(u32 size)            { return calloc(1, size); }
void  os_free(void *p)               { free(p); }
void  os_memset(void *p, int c, u32 n) { memset(p, c, n); }
void  os_memcpy(void *d, const void *s, u32 n) { memcpy(d, s, n); }

/* -------------------------------------------------------------- IRQ */

static int set_irqs(u32 flags, int fd)
{
    char buf[sizeof(struct vfio_irq_set) + sizeof(int)];
    struct vfio_irq_set *is = (struct vfio_irq_set *)buf;
    is->argsz = fd >= 0 ? sizeof buf : sizeof *is;
    is->flags = flags;
    is->index = VFIO_PCI_INTX_IRQ_INDEX;
    is->start = 0;
    is->count = 1;
    if (fd >= 0) memcpy(is->data, &fd, sizeof fd);
    return ioctl(vs.device, VFIO_DEVICE_SET_IRQS, is);
}

static void *irq_thread_main(void *arg)
{
    (void)arg;
    while (vs.irq_running) {
        u64 n;
        if (read(vs.irq_efd, &n, sizeof n) != sizeof n) continue;
        if (!vs.irq_running) break;
        /* INTx arrives masked. The core clears the sources, then we unmask. */
        vs.irq_fn(vs.irq_ctx);
        set_irqs(VFIO_IRQ_SET_DATA_NONE | VFIO_IRQ_SET_ACTION_UNMASK, -1);
    }
    return NULL;
}

int os_irq_hook(os_irq_fn fn, void *ctx)
{
    if (vs.irq_fn) return -1;
    struct vfio_irq_info ii = { .argsz = sizeof ii, .index = VFIO_PCI_INTX_IRQ_INDEX };
    if (ioctl(vs.device, VFIO_DEVICE_GET_IRQ_INFO, &ii) || ii.count == 0) {
        os_err("vfio: no INTx on device");
        return -1;
    }
    vs.irq_efd = eventfd(0, 0);
    if (vs.irq_efd < 0) return -1;
    vs.irq_fn = fn;
    vs.irq_ctx = ctx;
    vs.irq_running = 1;
    if (pthread_create(&vs.irq_thread, NULL, irq_thread_main, NULL)) { vs.irq_fn = NULL; return -1; }
    if (set_irqs(VFIO_IRQ_SET_DATA_EVENTFD | VFIO_IRQ_SET_ACTION_TRIGGER, vs.irq_efd)) {
        os_err("vfio: SET_IRQS trigger: %s", strerror(errno));
        os_irq_unhook();
        return -1;
    }
    set_irqs(VFIO_IRQ_SET_DATA_NONE | VFIO_IRQ_SET_ACTION_UNMASK, -1);
    return 0;
}

void os_irq_unhook(void)
{
    if (!vs.irq_fn) return;
    set_irqs(VFIO_IRQ_SET_DATA_NONE | VFIO_IRQ_SET_ACTION_TRIGGER, -1);
    vs.irq_running = 0;
    u64 one = 1;
    if (write(vs.irq_efd, &one, sizeof one) != sizeof one) { /* best effort wakeup */ }
    pthread_join(vs.irq_thread, NULL);
    close(vs.irq_efd);
    vs.irq_fn = NULL;
}

/* -------------------------------------------------------------- time */

u64 os_time_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000ull + (u64)ts.tv_nsec / 1000;
}

void os_sleep_us(u32 us)
{
    if (us < 50) {
        u64 end = os_time_us() + us;
        while (os_time_us() < end) { }
    } else {
        usleep(us);
    }
}

/* -------------------------------------------------------------- INT 10h */

int os_int10(struct os_int10_regs *r)
{
    (void)r;
    /* No real-mode BIOS from Linux user space. The VBE mode list is taken
     * from the VBIOS image instead (tools/linux: nv50tool vbe-modes parses
     * the ROM with the envytools tables) or from inside the VM. */
    return -1;
}

/* -------------------------------------------------------------- log */

void os_log_set_level(enum os_log_level lvl) { log_level = lvl; }

void os_log(enum os_log_level lvl, const char *fmt, ...)
{
    static const char *tag[] = { "E", "W", "I", "D" };
    if (lvl > log_level) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%s] ", tag[lvl]);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

void os_panic(const char *why)
{
    os_err("PANIC: %s", why);
    abort();
}
