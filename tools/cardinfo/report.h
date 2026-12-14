/* SPDX-License-Identifier: MIT */
/*
 * report.h - the card-information package (docs/plans/tesla.md section 3,
 * tools/cardinfo/README.md): what a graphics card of the NV50 family says
 * about itself, read without changing it, for adding a card nobody of us
 * owns.
 *
 * The report code walks the register whitelist of the plan's section 3.1,
 * never touches the ranges of its section 3.3 (a guard refuses and counts
 * such a read), reads the VBIOS images a backend can give without a write
 * (section 3.2) and writes the package through the backend's sink:
 *
 *   NV50INFO/REPORT.TXT   every decoded fact, for people
 *   NV50INFO/REGS.TXT     the registers read, "aaaaaa vvvvvvvv" lines by range
 *   NV50INFO/PCI.TXT      the configuration space of the card and its bridge
 *   NV50INFO/PROM.ROM     the VBIOS image through PROM, when it was read
 *   NV50INFO/C0000.ROM    the copy at C0000h, on the primary VGA card
 *   NV50INFO/EDIDn.BIN    with /EDID: I2C port n's EDID
 *   NV50INFO.ZIP          the folder as a stored ZIP, the one file to send
 *
 * A backend gives the card: nv50tool report over VFIO
 * (tools/linux/report_vfio.c), NV50INFO.EXE under DOS, the fake card of
 * the tests. It never calls nv50_core_open, nv50_bios_load_prom or
 * therm's ROM reader: they write. Without switches nothing is written to
 * the card or its configuration space.
 *
 * Portable C in the Open Watcom subset (CLAUDE.md rule 2), with the C
 * library's malloc and string functions; the core's VBIOS tables
 * (core/bios/tables.c), clock decode (core/clk.c) and fan parser
 * (core/therm.c) link with it, and they need os_log, os_memset, os_lock,
 * os_unlock and os_sleep_us (tools/cardinfo/core_os.c where no core OS
 * layer is linked).
 */
#ifndef CARDINFO_REPORT_H
#define CARDINFO_REPORT_H

#include "nv50core/types.h"

/* The package format: the first line of REPORT.TXT, REGS.TXT and PCI.TXT
 * names it. A change that a parser of the files would notice bumps it. */
#define CI_FORMAT           1u

/* The switches (tools/cardinfo/README.md "The switches"). Without any the
 * report reads the card and writes one thing only: when the POST left the
 * ROM shadow on (config 0x50 bit 0), it clears the bit for the PROM read,
 * puts the old value back and reads it back, as nouveau does at every
 * start. /NOPROM leaves that out: then nothing at all is written. The
 * five writing switches each write more and put the old values back. */
#define CI_SW_FUSE          0x01u   /* /FUSE: the fuses 0x21000-0x21fff, 0x1084 bit 11 set around the read */
#define CI_SW_BARSIZE       0x02u   /* /BARSIZE: all ones into each BAR with the decode off, restored */
#define CI_SW_DACSENSE      0x04u   /* /DACSENSE: nouveau's DAC load detection on each DAC no head owns */
#define CI_SW_I2C           0x08u   /* /I2C: nouveau's monitoring-chip addresses on each bit-banged I2C port */
#define CI_SW_EDID          0x10u   /* /EDID: each output's EDID over its I2C port */
#define CI_SW_ALL           0x1fu   /* /DEEP: the five writing switches */
#define CI_SW_NOPROM        0x20u   /* /NOPROM: no PROM read while the ROM shadow is on: strictly read-only */
/* /PROM is accepted and sets nothing: the PROM read is the default */

/* "/FUSE", "-fuse", "--fuse" (any case) and the others: 1 and its bit
 * ORed into *sw, 0 for an argument that is no switch */
int ci_parse_switch(const char *arg, u32 *sw);
/* the switches as their names, "none" for 0 */
const char *ci_switch_names(u32 sw, char *buf, u32 size);

struct ci_time { u32 year, month, day, hour, minute, second; };     /* year 0: unknown */

/* A file the backend adds to the package (the DOS program's VBE.TXT) */
struct ci_file { const char *name; const u8 *data; u32 len; };

/* What a backend gives. The ones marked optional may be NULL. */
struct ci_backend {
    void *ctx;
    const char *tool;           /* the program: "nv50tool report", "NV50INFO.EXE" */
    const char *environment;    /* the OS and the access path, no user or machine name */
    struct ci_time time;        /* now, for the report and the ZIP's dates; year 0 unknown */
    u32 bus, dev, fn;           /* the card's PCI address (domain 0) */
    /* a vendor driver runs on the card while the report is made (a Windows
     * program): PROM is not read and config 0x50 not written (section 3.3) */
    nv_bool driver_running;
    /* the VBE linear framebuffer's PhysBasePtr the BIOS reports (4F01h),
     * 0 when unknown */
    u32 vbe_physbase;
    /* whether the card is the primary VGA, when the backend knows (Linux:
     * sysfs boot_vga); without it the report takes the bridge's VGA
     * forwarding (bridge control bit 3), which is what the PC's BIOS set up
     * in plain DOS */
    nv_bool primary_known, primary_vga;

    /* required: a BAR0 register; the report reads no other BAR */
    u32  (*rd32)(void *ctx, u32 off);
    /* required: a configuration-space byte of any device, 0 on success */
    int  (*pci_rd8)(void *ctx, u32 bus, u32 dev, u32 fn, u32 off, u8 *v);
    /* required: the sink. `name` is relative to the output place,
     * "NV50INFO/REGS.TXT" (the folder is NV50INFO, '/' its separator) or
     * "NV50INFO.ZIP" (beside the folder); 0 on success */
    int  (*file)(void *ctx, const char *name, const u8 *data, u32 len);

    /* optional: physical memory below 1 MiB (the C0000h copy), 0 on success */
    int  (*sysmem_rd)(void *ctx, u32 phys, u8 *buf, u32 len);
    /* optional: a BAR's size without a write (index 0-5, 6 the ROM BAR),
     * 0 on success */
    int  (*bar_size)(void *ctx, u32 index, u64 *size);
    /* optional, needed by /DACSENSE, /I2C and /EDID */
    void (*sleep_us)(void *ctx, u32 us);
    /* optional: the writers. wr32 only the writing switches use; pci_wr32
     * also the PROM read (config 0x50), so a backend gives it unless the
     * run is /NOPROM alone; without it the ROM shadow stays on and PROM
     * is not read */
    void (*wr32)(void *ctx, u32 off, u32 v);
    int  (*pci_wr32)(void *ctx, u32 off, u32 v);   /* the card's configuration space */

    /* optional: lines for REPORT.TXT's "Backend" section (the DOS
     * program's VBE facts), and files to add to the package */
    const char *extra_text;
    const struct ci_file *extra_files;
    u32 n_extra_files;
};

/* What a run did, for the caller and the tests */
struct ci_result {
    u32 reads;          /* BAR0 reads made */
    u32 refused;        /* reads the section 3.3 guard refused (0 unless the code is wrong) */
    u32 writes;         /* BAR0 and configuration writes made (0 with /NOPROM alone) */
    u32 files;          /* files handed to the sink */
    u32 boot0, chipset;
    nv_bool stopped;    /* BOOT0 0, ffffffff or outside the NV50 family: no register past it read */
    nv_bool prom, c0000;    /* the images in the package */
    int sink_error;     /* a file the sink refused */
    /* config 0x50 read back after the PROM read put it back differs from
     * what it was: REPORT.TXT says so at its top, the backend on its last
     * screen. cfg50_was and cfg50_now are set whenever the bit was cleared */
    nv_bool cfg50_cleared, cfg50_differs;
    u32 cfg50_was, cfg50_now;
};

/* The VBIOS's tables (DCB outputs, connectors, I2C ports, GPIO, external
 * devices, thermal table, the fan as the driver sees it, VPLL limits) as
 * REPORT.TXT lists them, for an image without its card (nv50tool dcb
 * --rom). */
struct nv50_bios;
struct ci_buf;
void ci_vbios_tables(const struct nv50_bios *b, struct ci_buf *out);

/* The package through be->file. 0 on success, -1 when a file could not be
 * made or written (out of memory, the sink). A card that stops the walk
 * still gives a package: PCI.TXT and a REPORT.TXT that says why. */
int ci_report(const struct ci_backend *be, u32 switches, struct ci_result *res);

#endif /* CARDINFO_REPORT_H */
