/* SPDX-License-Identifier: MIT */
/*
 * report.h - the card-information package (docs/plans/tesla.md section 3,
 * tools/cardinfo/README.md): what a graphics card of the NV50 family says
 * about itself, read without changing it, for adding a card nobody of us
 * owns.
 *
 * The report code walks the register whitelist of the plan's section 3.1,
 * never touches the ranges of its section 3.3 (a guard refuses and counts
 * such a read), reads the VBIOS images a backend can give (section 3.2),
 * analyses the image where it was read (biosinfo.c) and writes the
 * package through the backend's sink:
 *
 *   NV50INFO/REPORT.TXT   every decoded fact, for people
 *   NV50INFO/REGS.TXT     the registers read, "aaaaaa vvvvvvvv" lines by range
 *   NV50INFO/PCI.TXT      the configuration space of the card and its bridge
 *   NV50INFO/BIOS.TXT     the VBIOS image analysed: its tables decoded and as
 *                         their own bytes, the init scripts walked
 *   NV50INFO/EDIDn.BIN    with /EDID: I2C port n's EDID
 *   NV50INFO.ZIP          those files as a stored ZIP, the one file to send
 *
 * and, outside the ZIP, the card's firmware for its owner to keep:
 *
 *   NV50INFO/FIRMWARE/PROM.ROM    the VBIOS image through PROM, when it was read
 *   NV50INFO/FIRMWARE/C0000.ROM   the copy at C0000h, on the primary VGA card
 *   NV50INFO/FIRMWARE/README.TXT  what they are and why they are not in the ZIP
 *
 * A backend gives the card: nv50tool report over VFIO
 * (tools/linux/report_vfio.c), NV50INFO.EXE under DOS, the fake card of
 * the tests. It never calls nv50_core_open, nv50_bios_load_prom or
 * therm's ROM reader: they write. Without switches nothing is written to
 * the card or its configuration space but the two writes of config 0x50
 * around the PROM read, and none at all when its bit 0 is clear or a
 * driver runs.
 *
 * Portable C in the Open Watcom subset (CLAUDE.md rule 2), with the C
 * library's malloc and string functions; the core's VBIOS tables
 * (core/bios/tables.c), its init-script interpreter (core/bios/init.c with
 * devinit.c and core/disp/i2c.c, which a dry run never lets touch a card),
 * clock decode (core/clk.c) and fan parser (core/therm.c) link with it, and
 * they need os_log, os_memset, os_lock, os_unlock and os_sleep_us
 * (tools/cardinfo/core_os.c where no core OS layer is linked).
 */
#ifndef CARDINFO_REPORT_H
#define CARDINFO_REPORT_H

#include "nv50core/types.h"

/* The package format: the first line of REPORT.TXT, REGS.TXT, PCI.TXT and
 * BIOS.TXT names it. A change that a parser of the files would notice
 * bumps it. Format 1 carried the images in the ZIP and had no BIOS.TXT. */
#define CI_FORMAT           2u

/* The switches (tools/cardinfo/README.md "The switches"). Without any the
 * report reads the card and writes one thing only: when the POST left the
 * ROM shadow on (config 0x50 bit 0), it clears the bit for the PROM read,
 * puts the old value back and reads it back, as nouveau does at every
 * start. Under a driver (driver_running) PROM is not read and nothing is
 * written. The five writing switches each write more and put the old
 * values back. */
#define CI_SW_FUSE          0x01u   /* /FUSE: the fuses 0x21000-0x21fff, 0x1084 bit 11 set around the read */
#define CI_SW_BARSIZE       0x02u   /* /BARSIZE: all ones into each BAR with the decode off, restored */
#define CI_SW_DACSENSE      0x04u   /* /DACSENSE: nouveau's DAC load detection on each DAC no head owns */
#define CI_SW_I2C           0x08u   /* /I2C: nouveau's monitoring-chip addresses on each bit-banged I2C port */
#define CI_SW_EDID          0x10u   /* /EDID: each output's EDID over its I2C port */
#define CI_SW_ALL           0x1fu   /* /DEEP: the five writing switches */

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
     * "NV50INFO/REGS.TXT" (the folder is NV50INFO, '/' its separator),
     * "NV50INFO/FIRMWARE/PROM.ROM" (a folder in it, made by the sink) or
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
     * also the PROM read (config 0x50), so a backend gives it unless a
     * driver runs; without it the ROM shadow stays on and PROM is not
     * read */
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
    u32 writes;         /* BAR0 and configuration writes made (2 for the PROM read with the shadow on, else 0 without switches) */
    u32 files;          /* files handed to the sink */
    u32 boot0, chipset;
    nv_bool stopped;    /* BOOT0 0, ffffffff or outside the NV50 family: no register past it read */
    nv_bool cold;       /* not POSTed (PFB off in PMC_ENABLE): PMC and PTIMER's time read, nothing else */
    nv_bool prom, c0000;    /* the images in the package */
    int sink_error;     /* a file the sink refused */
    /* config 0x50 read back after the PROM read put it back differs from
     * what it was: REPORT.TXT says so at its top, the backend on its last
     * screen. cfg50_was and cfg50_now are set whenever the bit was cleared */
    nv_bool cfg50_cleared, cfg50_differs;
    u32 cfg50_was, cfg50_now;
};

/* The VBIOS's tables (DCB outputs, connectors, I2C ports, GPIO, external
 * devices, thermal table, the fan as the driver sees it, VPLL limits, and
 * ci_vbios_more's performance levels, PLL limits, display scripts and RAM
 * configurations) as BIOS.TXT's [tables] lists them, for an image without
 * its card: nv50tool dcb --rom, and check on the image rebuilt from
 * BIOS.TXT's [hex]. `runtime`: the image is the copy at C0000h, whose
 * thermal and performance tables the POST reuses or cuts off
 * (docs/hw/basics.md "Image"): those read "not judged: runtime copy". */
struct nv50_bios;
struct ci_buf;
void ci_vbios_tables(const struct nv50_bios *b, struct ci_buf *out, nv_bool runtime);
void ci_vbios_more(const struct nv50_bios *b, struct ci_buf *out, nv_bool runtime);
#define CI_NOT_JUDGED   "not judged: runtime copy"

/* REPORT.TXT's lines NV50INFO shows on its screen, each indented by two
 * and as they are in the file, into `out` (NV50INFO wraps them for the
 * screen with ci_wrap) */
void ci_screen_summary(const u8 *report, u32 len, struct ci_buf *out);

/* BIOS.TXT (biosinfo.c, tools/cardinfo/README.md "BIOS.TXT"): the image
 * analysed where it was read, so that the package needs no image. PROM is
 * analysed when there is one; the copy at C0000h alone has its intact
 * tables decoded, its thermal and performance tables and its scripts
 * marked as not judged. */
struct ci_bios_src {
    const u8 *prom, *c0;            /* the images read, NULL when not */
    u32 prom_len, c0_len;
    const char *prom_why, *c0_why;  /* why one was not read */
    const char *prom_name;          /* "PROM", or "file" (nv50tool bios-info) */
    u32 chipset;                    /* BOOT0's: the PLL map */
    const char *tool;               /* the program, for the second line */
    /* the card's config dwords 0 and 0x2c (0 unknown): a board nouveau
     * repairs the DCB of has its tables listed repaired, then the ROM's
     * (core/bios/bios.h nv50_bios_set_board) */
    u32 pci_id, subsys;
};
struct ci_bios_sum {
    nv_bool decoded;                /* an image's tables were decoded */
    nv_bool analysed;               /* its scripts were walked */
    const char *source;             /* "PROM", "C0000h", "file" or "none" */
    u32 scripts, ops, distinct, unported, stopped;
    nv_bool hex_same;               /* the tables decode the same from BIOS.TXT's hex */
};
/* BIOS.TXT into `txt`, REPORT.TXT's lines on it into `rep`; 0, or -1 out of memory */
int ci_bios_txt(const struct ci_bios_src *src, struct ci_buf *txt, struct ci_buf *rep, struct ci_bios_sum *sum);

/* core_os.c (where no core OS layer is linked): the core's log lines go to
 * `fn` instead of stderr, NULL puts stderr back */
void ci_os_log_sink(void (*fn)(const char *line));

/* The package through be->file. 0 on success, -1 when a file could not be
 * made or written (out of memory, the sink). A card that stops the walk
 * still gives a package: PCI.TXT and a REPORT.TXT that says why. */
int ci_report(const struct ci_backend *be, u32 switches, struct ci_result *res);

#endif /* CARDINFO_REPORT_H */
