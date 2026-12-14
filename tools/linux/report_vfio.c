/* SPDX-License-Identifier: MIT */
/*
 * report_vfio.c - nv50tool report: the card-information package
 * (tools/cardinfo/report.h) over VFIO, the first backend.
 *
 *   nv50tool report [--out DIR] [/NOPROM] [/FUSE /BARSIZE /DACSENSE /I2C /EDID | /DEEP]
 *
 * The card is opened with os_device_open_report (core/os/linux_vfio.c): no
 * bus-master enable, BAR0 mapped for reading only unless a writing switch
 * asks for writes, configuration writes refused with /NOPROM alone (the
 * PROM read clears config 0x50 bit 0 when it is set: over VFIO it reads
 * clear, so nothing is written). Never nv50_core_open: it
 * writes PMC_INTR_EN and the BAR modes. The card's configuration space
 * comes through VFIO, other devices' (the bridge above the card) from
 * sysfs `config` (64 bytes without root), the BAR sizes from sysfs
 * `resource` (no write needed), C0000h not at all (the host's own
 * graphics is the primary VGA here; a sysfs backend would read the
 * boot VGA card's `rom`). The package goes to DIR/NV50INFO/ and
 * DIR/NV50INFO.ZIP (DIR defaults to the current directory).
 */
#include "nv50core/core.h"
#include "report.h"
#include "report_vfio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/utsname.h>

struct vbe {
    struct os_bar_map bar0;
    unsigned dom, bus, dev, fn;
    const char *out;
    char bdf[32];
};

static u32 v_rd32(void *ctx, u32 off)
{
    struct vbe *v = (struct vbe *)ctx;
    return os_rd32(&v->bar0, off);
}

static void v_wr32(void *ctx, u32 off, u32 val)
{
    struct vbe *v = (struct vbe *)ctx;
    os_wr32(&v->bar0, off, val);
}

static int v_pci_rd8(void *ctx, u32 bus, u32 dev, u32 fn, u32 off, u8 *val)
{
    struct vbe *v = (struct vbe *)ctx;
    char path[96];
    int fd, n;
    if (off > 255) return -1;
    if (bus == v->bus && dev == v->dev && fn == v->fn) {
        *val = (u8)(os_pci_read32(off & ~3u) >> ((off & 3u) * 8u));
        return 0;
    }
    snprintf(path, sizeof path, "/sys/bus/pci/devices/%04x:%02x:%02x.%x/config", v->dom, bus, dev, fn);
    fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    n = (int)pread(fd, val, 1, off);
    close(fd);
    return n == 1 ? 0 : -1;
}

static int v_pci_wr32(void *ctx, u32 off, u32 val)
{
    (void)ctx;
    os_pci_write32(off, val);
    return 0;
}

/* sysfs `resource`: "start end flags" a line, BARs 0-5 then the ROM */
static int v_bar_size(void *ctx, u32 index, u64 *size)
{
    struct vbe *v = (struct vbe *)ctx;
    char path[96];
    unsigned long long start, end, flags;
    u32 i;
    FILE *f;
    snprintf(path, sizeof path, "/sys/bus/pci/devices/%s/resource", v->bdf);
    if (!(f = fopen(path, "r"))) return -1;
    for (i = 0; i <= index; i++)
        if (fscanf(f, "%llx %llx %llx", &start, &end, &flags) != 3) { fclose(f); return -1; }
    fclose(f);
    *size = end > start ? (u64)(end - start + 1) : 0;
    return 0;
}

static void v_sleep(void *ctx, u32 us)
{
    (void)ctx;
    os_sleep_us(us);
}

static int mkdir_p(const char *dir)
{
    char tmp[512];
    size_t i, n = strlen(dir);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, dir, n + 1);
    for (i = 1; i <= n; i++)
        if (tmp[i] == '/' || tmp[i] == 0) {
            char c = tmp[i];
            tmp[i] = 0;
            if (mkdir(tmp, 0755) && errno != EEXIST) return -1;
            tmp[i] = c;
        }
    return 0;
}

static int v_file(void *ctx, const char *name, const u8 *data, u32 len)
{
    struct vbe *v = (struct vbe *)ctx;
    char path[600], dir[600];
    const char *slash = strrchr(name, '/');
    FILE *f;
    /* NV50INFO/, and NV50INFO/FIRMWARE/ for the images */
    snprintf(dir, sizeof dir, "%s/%.*s", v->out, slash ? (int)(slash - name) : 8, slash ? name : "NV50INFO");
    if (mkdir_p(dir)) { fprintf(stderr, "report: cannot make %s: %s\n", dir, strerror(errno)); return -1; }
    snprintf(path, sizeof path, "%s/%s", v->out, name);
    if (!(f = fopen(path, "wb"))) { fprintf(stderr, "report: %s: %s\n", path, strerror(errno)); return -1; }
    if (len && fwrite(data, 1, len, f) != len) { fclose(f); return -1; }
    if (fclose(f)) return -1;
    printf("report: wrote %s (%u bytes)\n", path, len);
    return 0;
}

int cmd_report(int argc, char **argv)
{
    struct ci_backend be;
    struct ci_result res;
    struct vbe v;
    struct utsname un;
    char env[160], sw[96];
    const char *bdf;
    time_t now = time(NULL);
    struct tm tm;
    u32 switches = 0;
    nv_bool cfg_writes;
    int i, r;

    memset(&v, 0, sizeof v);
    v.out = ".";
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) v.out = argv[++i];
        else if (!ci_parse_switch(argv[i], &switches)) {
            fprintf(stderr, "report: unknown argument %s (--out DIR, /NOPROM /FUSE /BARSIZE /DACSENSE /I2C /EDID /DEEP)\n", argv[i]);
            return 2;
        }
    }
    cfg_writes = (switches & CI_SW_ALL) || !(switches & CI_SW_NOPROM);
    bdf = os_device_open_report((switches & CI_SW_ALL) ? NV_TRUE : NV_FALSE, cfg_writes);
    if (!bdf) return 1;
    snprintf(v.bdf, sizeof v.bdf, "%s", bdf);
    if (sscanf(v.bdf, "%x:%x:%x.%x", &v.dom, &v.bus, &v.dev, &v.fn) != 4 || v.dom) {
        fprintf(stderr, "report: cannot use the PCI address %s (domain 0 only)\n", v.bdf);
        os_device_close();
        return 1;
    }
    if (os_bar_map(OS_BAR0_MMIO, 0, &v.bar0)) {
        os_device_close();
        return 1;
    }

    memset(&be, 0, sizeof be);
    be.ctx = &v;
    be.tool = "nv50tool report";
    if (uname(&un)) snprintf(un.release, sizeof un.release, "?");
    snprintf(env, sizeof env, "Linux %s, the card on vfio-pci (%s)", un.release,
             (switches & CI_SW_ALL) ? "BAR0 mapped for reading and writing: switches" : "BAR0 mapped for reading only");
    be.environment = env;
    if (localtime_r(&now, &tm)) {
        be.time.year = (u32)tm.tm_year + 1900u;
        be.time.month = (u32)tm.tm_mon + 1u;
        be.time.day = (u32)tm.tm_mday;
        be.time.hour = (u32)tm.tm_hour;
        be.time.minute = (u32)tm.tm_min;
        be.time.second = (u32)tm.tm_sec;
    }
    {
        /* sysfs boot_vga: the firmware's primary VGA; the bridge's VGA
         * forwarding follows Linux's VGA arbiter here, not the boot */
        char path[96];
        unsigned bv;
        FILE *f;
        snprintf(path, sizeof path, "/sys/bus/pci/devices/%s/boot_vga", v.bdf);
        if ((f = fopen(path, "r")) != NULL) {
            if (fscanf(f, "%u", &bv) == 1) {
                be.primary_known = NV_TRUE;
                be.primary_vga = bv ? NV_TRUE : NV_FALSE;
            }
            fclose(f);
        }
    }
    be.bus = v.bus;
    be.dev = v.dev;
    be.fn = v.fn;
    be.rd32 = v_rd32;
    be.pci_rd8 = v_pci_rd8;
    be.file = v_file;
    be.bar_size = v_bar_size;
    be.sleep_us = v_sleep;
    if (switches & CI_SW_ALL) be.wr32 = v_wr32;
    if (cfg_writes) be.pci_wr32 = v_pci_wr32;
    r = ci_report(&be, switches, &res);
    printf("report: %s, switches %s: %u BAR0 reads, %u refused, %u writes, %u files%s%s\n", v.bdf,
           ci_switch_names(switches, sw, sizeof sw), res.reads, res.refused, res.writes, res.files,
           res.stopped ? ", STOPPED at BOOT0" : "", r ? ", FAILED" : "");
    if (res.cfg50_differs)
        fprintf(stderr, "report: WARNING: config 0x50 was %08x and reads %08x after the PROM read put it back\n",
                res.cfg50_was, res.cfg50_now);
    os_bar_unmap(&v.bar0);
    os_device_close();
    return r || res.refused ? 1 : 0;
}
