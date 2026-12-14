/* SPDX-License-Identifier: MIT */
/*
 * nv50info.c - NV50INFO.EXE, the card-information package
 * (tools/cardinfo/README.md, docs/plans/tesla.md section 3) under plain
 * DOS: the DOS backend of tools/cardinfo/report.h and a small main.
 *
 *   NV50INFO [/DEV bb:dd.f] [/Q] [/WIN] [/NOPROM] [/FUSE /BARSIZE /DACSENSE /I2C /EDID | /DEEP]
 *
 *   /DEV bb:dd.f  only the card at this PCI address (hex), else every NVIDIA
 *                 display function the PCI BIOS shows, one package each
 *   /Q            no wait for a key at the end (scripts, a PIF)
 *   /WIN          go on in a Windows DOS box (our own tests): REPORT.TXT
 *                 says so, a driver may run on the card and PROM is not read
 *   /NOPROM       no PROM read while the ROM shadow is on: nothing at all is
 *                 written (wr32 and pci_wr32 stay NULL). Without it the
 *                 report clears config 0x50 bit 0 for the PROM read and puts
 *                 it back (report.h); /PROM is accepted and changes nothing
 *   /FUSE ...     report.h's writing switches (wr32 only with them)
 *   /ANY          with /DEV, a display function of any maker: the self-test
 *                 (selftest.sh) reads QEMU's VGA, whose BOOT0 stops the walk
 *
 * The steps:
 *   1  DPMI 0400h and 0006h; INT 2Fh AX=1600h: AL other than 00h or 80h is
 *      Windows' enhanced mode, refused without /WIN; the true DOS version
 *      5.50 (INT 21h AX=3306h) is Windows NT's NTVDM, refused always;
 *   2  the PCI BIOS (INT 1Ah B101h), then every function of every bus up to
 *      the last one the BIOS or a bridge names (B10Ah): the display class
 *      03h of vendor 10DE;
 *   3  2 MiB free on the drive of the program's folder for each card;
 *   4  the VBE facts (4F00h, 4F01h on every mode, 4F03h, INT 10h AH=0Fh)
 *      through 1 KiB of DOS memory (DPMI 0100h), as REPORT.TXT's "Backend"
 *      lines and VBE.TXT. Not under Windows: its display driver owns the
 *      card;
 *   5  per card: BAR0's 16 MiB mapped with DPMI 0800h (rd32), configuration
 *      reads through B10Ah with one dword cached (pci_rd8), the first MiB
 *      of linear memory (sysmem_rd: the copy at C0000h), then ci_report,
 *      which also analyses the VBIOS image here (BIOS.TXT);
 *      NV50INFO\ and NV50INFO.ZIP beside the program (argv[0]'s folder: a
 *      stick or floppy carries them back), the second card's NV50INF2\ and
 *      NV50INF2.ZIP and so on, the images in NV50INFO\FIRMWARE\, outside
 *      the ZIP; INT 21h 0Dh and SMARTDRV's commit (INT 2Fh AX=4A10h BX=1)
 *      after the files;
 *   6  the last screen: where the ZIP is and where to attach it, and that
 *      the card's BIOS stays in FIRMWARE.
 * Every line on the screen and every step also goes to port 0xE9 (QEMU's
 * debugcon in the VM; nothing decodes the port on a PC), as the other DOS
 * tools do, and the core's own log lines go there alone (core_os.c's sink). No loop waits on the card: the report's own waits are bounded,
 * the delay counts port 61h's refresh toggles with a cap.
 *
 * Exit codes: 0 the package is written, 2 a wrong argument, 3 Windows
 * runs, 4 no PCI BIOS or no card, 5 a file could not be written or the
 * disk is too full, 6 DPMI or memory failed.
 *
 * 32-bit DOS, Open Watcom, DOS/32A bound in (build.sh), as tools/dos/lfbtest.
 * u32 is unsigned long under Open Watcom: the screen text goes through
 * ci_printf (pkg.h), whose %u and %x take a u32.
 */
#include "report.h"
#include "pkg.h"
#include "nv50core/version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <conio.h>
#include <direct.h>
#include <dos.h>
#include <i86.h>

#define MAX_CARDS   8u
#define BAR0_SIZE   0x01000000u
#define NEED_KIB    2048u           /* a card's package: the folder and the ZIP, each below 1 MiB */
#define ISSUES      "https://github.com/oblakhh/W98NV50/issues"

#define EXIT_OK     0
#define EXIT_ARGS   2
#define EXIT_WIN    3
#define EXIT_NOCARD 4
#define EXIT_WRITE  5
#define EXIT_DPMI   6

/* ---------------------------------------------------------------- output */

static int e9_bol = 1;
static nv_bool quiet;              /* /Q */

static void e9(const char *s)
{
    for (; *s; s++) {
        if (e9_bol) {
            const char *p = "nv50info: ";
            while (*p) outp(0xE9, *p++);
            e9_bol = 0;
        }
        outp(0xE9, *s);
        if (*s == '\n') e9_bol = 1;
    }
}

/* a step, to port 0xE9 only */
static void mark(const char *fmt, ...)
{
    struct ci_buf b;
    va_list ap;
    ci_buf_init(&b);
    ci_puts(&b, "step: ");
    va_start(ap, fmt);
    ci_vprintf(&b, fmt, ap);
    va_end(ap);
    ci_put(&b, "\n", 2);
    if (!b.oom) e9(b.p);
    ci_buf_free(&b);
}

/* text on the screen and on port 0xE9, in ci_printf's formats */
static void say(const char *fmt, ...)
{
    struct ci_buf b;
    va_list ap;
    ci_buf_init(&b);
    va_start(ap, fmt);
    ci_vprintf(&b, fmt, ap);
    va_end(ap);
    ci_put(&b, "", 1);
    if (!b.oom) {
        fputs(b.p, stdout);
        fflush(stdout);
        e9(b.p);
    }
    ci_buf_free(&b);
}

/* ---------------------------------------------------------------- DPMI */

#pragma pack(push, 1)
struct rmregs {                         /* DPMI 0300h real-mode call structure */
    u32 edi, esi, ebp, rsvd, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
};
#pragma pack(pop)

static u32 ds_base;                     /* linear address of our DS offset 0 */
static u16 dos_seg, dos_sel;            /* 1 KiB of conventional memory for the VBE calls */
static u32 dpmi_ver;

/* a near pointer to linear address `lin` (DS is flat; its base is 0 under
 * DOS/32A's own host, not under Windows' DPMI host) */
static void *lin_ptr(u32 lin)
{
    return (void *)(lin - ds_base);
}

/* INT `n` in real mode through DPMI 0300h: 0, or -1 when the DPMI call
 * failed. The real-mode flags come back in rm->flags. */
static int rm_int(u8 n, struct rmregs *rm)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    s.es = s.ds;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0300;
    r.h.bl = n;
    r.h.bh = 0;
    r.w.cx = 0;
    r.x.edi = (unsigned)rm;
    rm->ss = rm->sp = 0;                /* the host's stack */
    rm->flags = 0x0202;
    int386x(0x31, &r, &r, &s);
    return r.x.cflag ? -1 : 0;
}

static void dpmi_init(void)
{
    union REGS r;
    struct SREGS s;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0400;
    int386(0x31, &r, &r);
    dpmi_ver = (u32)r.h.ah << 8 | r.h.al;
    segread(&s);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0006;
    r.w.bx = s.ds;
    int386(0x31, &r, &r);
    ds_base = r.x.cflag ? 0 : ((u32)r.w.cx << 16 | r.w.dx);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0100;                    /* 1 KiB of DOS memory */
    r.w.bx = 1024 / 16;
    int386(0x31, &r, &r);
    if (!r.x.cflag) {
        dos_seg = r.w.ax;
        dos_sel = r.w.dx;
    }
}

static void dpmi_fini(void)
{
    union REGS r;
    if (!dos_sel) return;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0101;
    r.w.dx = dos_sel;
    int386(0x31, &r, &r);
    dos_sel = 0;
}

/* ---------------------------------------------------------------- DOS and Windows */

static u32 dos_major, dos_minor, dos_oem, true_major, true_minor;
static u32 win_major, win_minor;        /* win_major 0: no Windows */
static nv_bool ntvdm;

static void check_system(void)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x3000;
    if (rm_int(0x21, &rm) == 0) {
        dos_major = rm.eax & 0xFFu;
        dos_minor = (rm.eax >> 8) & 0xFFu;
        dos_oem = (rm.ebx >> 8) & 0xFFu;
    }
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x3306;                    /* the true version: 5.50 in Windows NT's NTVDM */
    if (rm_int(0x21, &rm) == 0 && (rm.eax & 0xFFu) != 0xFFu) {
        true_major = rm.ebx & 0xFFu;
        true_minor = (rm.ebx >> 8) & 0xFFu;
        if (true_major == 5u && true_minor == 50u) ntvdm = NV_TRUE;
    }
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x1600;                    /* Windows' enhanced mode: AL 00h or 80h when absent */
    if (rm_int(0x2F, &rm) == 0) {
        u32 al = rm.eax & 0xFFu, ah = (rm.eax >> 8) & 0xFFu;
        if (al == 0x01u || al == 0xFFu) { win_major = 2; win_minor = 0; }
        else if (al != 0x00u && al != 0x80u) { win_major = al; win_minor = ah; }
    }
}

static const char *dos_name(void)
{
    if (ntvdm) return "Windows NT's NTVDM";
    switch (dos_oem) {
    case 0x00: return "PC DOS";
    case 0xFD: return "FreeDOS";
    case 0xFF: return "MS-DOS";
    default:   return "DOS";
    }
}

/* the files' last bytes out of the DOS buffers and a disk cache */
static void flush_disks(void)
{
    union REGS r;
    struct rmregs rm;
    memset(&r, 0, sizeof r);
    r.h.ah = 0x0D;
    int386(0x21, &r, &r);
    if (win_major) return;              /* Windows' own cache */
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x4A10;                    /* SMARTDRV 4+: commit the cache (no-op without it) */
    rm.ebx = 0x0001;
    rm_int(0x2F, &rm);
}

/* KiB free on drive `drive` (1 = A:), 0xffffffff when DOS does not say */
static u32 free_kib(u32 drive)
{
    struct diskfree_t df;
    u64 b;
    if (_dos_getdiskfree((unsigned)drive, &df)) return 0xFFFFFFFFu;
    b = (u64)df.avail_clusters * df.sectors_per_cluster * df.bytes_per_sector;
    b >>= 10;
    return b > 0xFFFFFFFEu ? 0xFFFFFFFEu : (u32)b;
}

/* ---------------------------------------------------------------- PCI BIOS */

static u32 pci_ver, pci_mech, pci_last;
static u32 cache_key = 0xFFFFFFFFu, cache_val;

static int pci_init(void)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0xB101;
    if (rm_int(0x1A, &rm) || (rm.flags & 1u) || ((rm.eax >> 8) & 0xFFu) || rm.edx != 0x20494350u) return -1;
    pci_mech = rm.eax & 0xFFu;
    pci_ver = rm.ebx & 0xFFFFu;
    pci_last = rm.ecx & 0xFFu;
    return 0;
}

/* a configuration dword (B10Ah); the last one read is kept, since the
 * report reads the space a byte at a time */
static int cfg_rd32(u32 bus, u32 dev, u32 fn, u32 off, u32 *v)
{
    struct rmregs rm;
    u32 key = bus << 16 | dev << 11 | fn << 8 | (off & 0xFCu);
    if (key == cache_key) {
        *v = cache_val;
        return 0;
    }
    memset(&rm, 0, sizeof rm);
    rm.eax = 0xB10A;
    rm.ebx = bus << 8 | dev << 3 | fn;
    rm.edi = off & 0xFCu;
    if (rm_int(0x1A, &rm) || (rm.flags & 1u) || ((rm.eax >> 8) & 0xFFu)) return -1;
    cache_key = key;
    cache_val = rm.ecx;
    *v = rm.ecx;
    return 0;
}

struct card {
    u32 bus, dev, fn, id, cls, sub;
    nv_bool nvidia;
};

static struct card cards[MAX_CARDS], others[MAX_CARDS];
static u32 ncards, nothers;

/* every function of every bus up to the last one the BIOS or a bridge
 * names: the display class 03h, NVIDIA's into cards[], the others' into
 * others[] (with `any` into cards[] too) */
static void scan(nv_bool any)
{
    u32 bus, dev, fn, last = pci_last, v, hdr, cls, sub;
    for (bus = 0; bus <= last && bus < 256u; bus++)
        for (dev = 0; dev < 32u; dev++)
            for (fn = 0; fn < 8u; fn++) {
                if (cfg_rd32(bus, dev, fn, 0, &v) || (v & 0xFFFFu) == 0xFFFFu || (v & 0xFFFFu) == 0) {
                    if (!fn) break;
                    continue;
                }
                hdr = 0;
                cfg_rd32(bus, dev, fn, 0x0C, &hdr);
                hdr = (hdr >> 16) & 0xFFu;
                if ((hdr & 0x7Fu) == 1u) {
                    u32 b;
                    if (!cfg_rd32(bus, dev, fn, 0x18, &b) && ((b >> 16) & 0xFFu) > last) last = (b >> 16) & 0xFFu;
                }
                if (!cfg_rd32(bus, dev, fn, 0x08, &cls) && (cls >> 24) == 0x03u) {
                    nv_bool nv = (v & 0xFFFFu) == 0x10DEu;
                    struct card *c = NULL;
                    sub = 0;
                    if ((hdr & 0x7Fu) == 0) cfg_rd32(bus, dev, fn, 0x2C, &sub);
                    if ((nv || any) && ncards < MAX_CARDS) c = &cards[ncards++];
                    else if (!nv && nothers < MAX_CARDS) c = &others[nothers++];
                    if (c) {
                        c->bus = bus; c->dev = dev; c->fn = fn;
                        c->id = v; c->cls = cls; c->sub = sub;
                        c->nvidia = nv;
                    }
                }
                if (!fn && !(hdr & 0x80u)) break;
            }
}

/* "bb:dd.f" in hex */
static int parse_bdf(const char *s, u32 *bus, u32 *dev, u32 *fn)
{
    char *e;
    unsigned long b, d, f;
    b = strtoul(s, &e, 16);
    if (e == s || *e != ':') return -1;
    s = e + 1;
    d = strtoul(s, &e, 16);
    if (e == s || *e != '.') return -1;
    s = e + 1;
    f = strtoul(s, &e, 16);
    if (e == s || *e || b > 255 || d > 31 || f > 7) return -1;
    *bus = (u32)b; *dev = (u32)d; *fn = (u32)f;
    return 0;
}

/* ---------------------------------------------------------------- VBE */

#pragma pack(push, 1)
struct vbe_info {
    char sig[4];
    u16 version;
    u32 oem;
    u32 caps;
    u32 modes;                          /* real-mode far pointers from here */
    u16 total_64k;
    u16 oem_rev;
    u32 vendor, product, product_rev;
    u8 rest[478];
};
struct vbe_mode {
    u16 attr;
    u8 win_a, win_b;
    u16 gran_kb, size_kb, seg_a, seg_b;
    u32 win_func;
    u16 pitch, xres, yres;
    u8 xchar, ychar, planes, bpp, banks, model, bank_kb, pages, rsvd0;
    u8 r_size, r_pos, g_size, g_pos, b_size, b_pos, x_size, x_pos, dc_info;
    u32 phys;                           /* PhysBasePtr (VBE 2.0) */
    u32 offscreen;
    u16 offscreen_kb;
    u16 lin_pitch;
    u8 rest[204];
};
#pragma pack(pop)

#define VI_OFF 0                        /* in the DOS buffer */
#define VM_OFF 512
#define MAX_MODES 256u

struct vbe_facts {
    nv_bool asked;
    u32 ax, version, mem_kib, caps, oem_rev;
    char oem[64], vendor[64], product[64], product_rev[64];
    u32 nmodes, nlfb, phys, phys_differ;
    u32 cur_ax, cur_mode, int10_mode, int10_cols;
    struct ci_buf txt;                  /* VBE.TXT */
    const char *why;                    /* why not asked */
};

static struct vbe_facts vbe;

static u32 vbe_call(u32 ax, u32 bx, u32 cx, u32 di, u32 *bx_out)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = ax;
    rm.ebx = bx;
    rm.ecx = cx;
    rm.es = dos_seg;
    rm.edi = di;
    if (rm_int(0x10, &rm)) return 0xFFFFu;
    if (bx_out) *bx_out = rm.ebx & 0xFFFFu;
    return rm.eax & 0xFFFFu;
}

/* a string the BIOS points to (a real-mode far pointer), printable ASCII */
static void rm_string(u32 fp, char *out, u32 size)
{
    u32 lin = (fp >> 16) * 16u + (fp & 0xFFFFu), i;
    const u8 *p;
    out[0] = 0;
    if (!fp || lin >= 0x100000u - size) {
        strcpy(out, "?");
        return;
    }
    p = (const u8 *)lin_ptr(lin);
    for (i = 0; i + 1u < size && p[i]; i++) out[i] = p[i] >= 0x20 && p[i] < 0x7F && p[i] != '"' ? (char)p[i] : '?';
    out[i] = 0;
    while (i && out[i - 1] == ' ') out[--i] = 0;
}

static void vbe_read(void)
{
    struct vbe_info vi;
    struct vbe_mode vm;
    static u16 modes[MAX_MODES];
    u32 i, ax, bx;
    struct rmregs rm;

    ci_buf_init(&vbe.txt);
    if (win_major) { vbe.why = "not asked under Windows: its display driver owns the card"; return; }
    if (!dos_seg) { vbe.why = "no DOS memory for the calls (DPMI 0100h failed)"; return; }
    vbe.asked = NV_TRUE;
    mark("VBE 4F00h");
    memset(lin_ptr((u32)dos_seg * 16u), 0, 1024);
    memcpy(lin_ptr((u32)dos_seg * 16u + VI_OFF), "VBE2", 4);
    vbe.ax = vbe_call(0x4F00, 0, 0, VI_OFF, NULL);
    memcpy(&vi, lin_ptr((u32)dos_seg * 16u + VI_OFF), sizeof vi);
    ci_printf(&vbe.txt, "# NV50INFO VBE format 1\n");
    ci_printf(&vbe.txt, "# 4F00h: AX %04x, signature %c%c%c%c\n", vbe.ax, (int)vi.sig[0], (int)vi.sig[1],
              (int)vi.sig[2], (int)vi.sig[3]);
    if (vbe.ax != 0x004Fu || memcmp(vi.sig, "VESA", 4)) {
        vbe.why = "4F00h did not answer";
        vbe.asked = NV_FALSE;
        return;
    }
    vbe.version = vi.version;
    vbe.mem_kib = (u32)vi.total_64k * 64u;
    vbe.caps = vi.caps;
    rm_string(vi.oem, vbe.oem, sizeof vbe.oem);
    if (vi.version >= 0x0200u) {
        vbe.oem_rev = vi.oem_rev;
        rm_string(vi.vendor, vbe.vendor, sizeof vbe.vendor);
        rm_string(vi.product, vbe.product, sizeof vbe.product);
        rm_string(vi.product_rev, vbe.product_rev, sizeof vbe.product_rev);
    }
    ci_printf(&vbe.txt, "version %04x, %u KiB, capabilities %08x, OEM \"%s\"", vbe.version, vbe.mem_kib, vbe.caps, vbe.oem);
    if (vi.version >= 0x0200u)
        ci_printf(&vbe.txt, ", software %04x, vendor \"%s\", product \"%s\", revision \"%s\"", vbe.oem_rev, vbe.vendor,
                  vbe.product, vbe.product_rev);
    ci_puts(&vbe.txt, "\n");
    {
        u32 lin = (vi.modes >> 16) * 16u + (vi.modes & 0xFFFFu);
        const u16 *list = (const u16 *)lin_ptr(lin);
        if (lin && lin < 0x100000u - 2u * MAX_MODES)
            while (vbe.nmodes < MAX_MODES && list[vbe.nmodes] != 0xFFFFu) {
                modes[vbe.nmodes] = list[vbe.nmodes];
                vbe.nmodes++;
            }
    }
    mark("VBE 4F01h on %u modes", vbe.nmodes);
    for (i = 0; i < vbe.nmodes; i++) {
        memset(lin_ptr((u32)dos_seg * 16u + VM_OFF), 0, 256);
        ax = vbe_call(0x4F01, 0, modes[i], VM_OFF, NULL);
        memcpy(&vm, lin_ptr((u32)dos_seg * 16u + VM_OFF), sizeof vm);
        ci_printf(&vbe.txt, "mode %04x: 4F01h AX %04x, attributes %04x, %ux%u, %u bpp, model %u, %u bytes a line",
                  (u32)modes[i], ax, (u32)vm.attr, (u32)vm.xres, (u32)vm.yres, (u32)vm.bpp, (u32)vm.model,
                  (u32)vm.pitch);
        if (ax == 0x004Fu && (vm.attr & 0x0080u) && vm.phys) {
            ci_printf(&vbe.txt, ", PhysBasePtr %08x", vm.phys);
            if (!vbe.nlfb) vbe.phys = vm.phys;
            else if (vm.phys != vbe.phys) vbe.phys_differ++;
            vbe.nlfb++;
        }
        ci_puts(&vbe.txt, "\n");
    }
    mark("VBE 4F03h, INT 10h AH=0Fh");
    bx = 0;
    vbe.cur_ax = vbe_call(0x4F03, 0, 0, 0, &bx);
    vbe.cur_mode = bx;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x0F00;
    if (rm_int(0x10, &rm) == 0) {
        vbe.int10_mode = rm.eax & 0xFFu;
        vbe.int10_cols = (rm.eax >> 8) & 0xFFu;
    }
    ci_printf(&vbe.txt, "the mode in use: 4F03h AX %04x BX %04x, INT 10h AH=0Fh mode %02x, %u columns\n", vbe.cur_ax,
              vbe.cur_mode, vbe.int10_mode, vbe.int10_cols);
}

/* ---------------------------------------------------------------- the backend */

struct run {
    const struct card *card;
    volatile u8 *bar0;
    u32 bar0_phys, bar0_lin, page;
    const char *bar0_why;
    /* the sink */
    char dir[144];                      /* the program's folder, with its backslash */
    char folder[9];                     /* NV50INFO, NV50INF2, ... */
    u32 drive;                          /* 1 = A: */
    nv_bool made, fw;                   /* the folder, its FIRMWARE folder */
    u32 zip_len, bytes;
    struct ci_buf summary;              /* REPORT.TXT's lines for the screen */
    nv_bool driver_state;
    u32 writes;
    nv_bool cfg50_differs;              /* config 0x50 did not read back as it was */
    u32 cfg50_was, cfg50_now;
};

static u32 b_rd32(void *ctx, u32 off)
{
    struct run *r = (struct run *)ctx;
    if (!r->bar0 || off > BAR0_SIZE - 4u) return 0xFFFFFFFFu;
    if ((off >> 12) != r->page) {
        r->page = off >> 12;
        mark("BAR0 %06x", off);
    }
    return *(volatile u32 *)(r->bar0 + off);
}

static void b_wr32(void *ctx, u32 off, u32 v)
{
    struct run *r = (struct run *)ctx;
    if (!r->bar0 || off > BAR0_SIZE - 4u) return;
    *(volatile u32 *)(r->bar0 + off) = v;
}

static int b_pci_rd8(void *ctx, u32 bus, u32 dev, u32 fn, u32 off, u8 *v)
{
    u32 d;
    (void)ctx;
    if (bus > 255u || dev > 31u || fn > 7u || off > 255u) return -1;
    if (cfg_rd32(bus, dev, fn, off, &d)) return -1;
    *v = (u8)(d >> ((off & 3u) * 8u));
    return 0;
}

static int b_pci_wr32(void *ctx, u32 off, u32 v)
{
    struct run *r = (struct run *)ctx;
    struct rmregs rm;
    cache_key = 0xFFFFFFFFu;
    if (off > 255u) return -1;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0xB10D;
    rm.ebx = r->card->bus << 8 | r->card->dev << 3 | r->card->fn;
    rm.edi = off & 0xFCu;
    rm.ecx = v;
    if (rm_int(0x1A, &rm) || (rm.flags & 1u) || ((rm.eax >> 8) & 0xFFu)) return -1;
    return 0;
}

static int b_sysmem_rd(void *ctx, u32 phys, u8 *buf, u32 len)
{
    (void)ctx;
    if (phys >= 0x100000u || len > 0x100000u - phys) return -1;
    memcpy(buf, lin_ptr(phys), len);
    return 0;
}

/* port 61h bit 4 toggles every 15 us (the refresh request): counted, with
 * a cap on the reads where it does not toggle */
static void b_sleep(void *ctx, u32 us)
{
    u32 toggles = (us + 14u) / 15u, n = 0, reads = 0, cap;
    unsigned last = inp(0x61) & 0x10u;
    (void)ctx;
    if (!toggles) toggles = 1;
    cap = toggles * 64u + 64u;
    while (n < toggles && reads < cap) {
        unsigned v = inp(0x61) & 0x10u;
        reads++;
        if (v != last) { last = v; n++; }
    }
}

/* REPORT.TXT's lines the screen shows */
static void keep_summary(struct run *r, const u8 *data, u32 len)
{
    static const char *const want[] = {
        "Card: ", "In the driver's INF: ", "BOOT0: ", "STOPPED: ", "State: ", "VRAM ", "Context program: ",
        "PROM: ", "C0000h: ", "ROM shadow: ", "WARNING: ", "Init scripts", "Thermal input: ",
    };
    u32 i = 0, k;
    while (i < len) {
        u32 j = i;
        while (j < len && data[j] != '\n') j++;
        for (k = 0; k < NV_ARRAY_SIZE(want); k++) {
            u32 n = (u32)strlen(want[k]);
            if (j - i >= n && !memcmp(data + i, want[k], n)) {
                ci_puts(&r->summary, "  ");
                ci_put(&r->summary, data + i, j - i);
                ci_puts(&r->summary, "\n");
                if (k == 4 && j - i > 20u) {
                    u32 m;
                    for (m = i; m + 16u <= j; m++)
                        if (!memcmp(data + m, "a driver has run", 16)) r->driver_state = NV_TRUE;
                }
            }
        }
        i = j + 1;
    }
}

static void path_of(const struct run *r, const char *leaf, nv_bool in_folder, char *out)
{
    strcpy(out, r->dir);
    strcat(out, r->folder);
    if (in_folder) {
        strcat(out, "\\");
        strcat(out, leaf);
    } else {
        strcat(out, leaf);
    }
}

static int b_file(void *ctx, const char *name, const u8 *data, u32 len)
{
    /* an earlier run's files, the images of format 1 at the top among them */
    static const char *const old[] = {
        "REPORT.TXT", "REGS.TXT", "PCI.TXT", "BIOS.TXT", "PROM.ROM", "C0000.ROM", "VBE.TXT",
        "FIRMWARE\\PROM.ROM", "FIRMWARE\\C0000.ROM", "FIRMWARE\\README.TXT",
    };
    struct run *r = (struct run *)ctx;
    char path[200], leaf[24];
    FILE *f;
    u32 fk, i;

    if (!strncmp(name, "NV50INFO/", 9) && strlen(name + 9) < sizeof leaf &&
        (strlen(name + 9) <= 12u || (!strncmp(name + 9, "FIRMWARE/", 9) && strlen(name + 18) <= 12u))) {
        strcpy(leaf, name + 9);
        if (leaf[8] == '/') leaf[8] = '\\';
        if (!r->made) {
            /* the folder, emptied of an earlier run's package */
            path_of(r, "", NV_FALSE, path);
            mkdir(path);
            for (i = 0; i < NV_ARRAY_SIZE(old); i++) {
                path_of(r, old[i], NV_TRUE, path);
                remove(path);
            }
            for (i = 0; i < 16u; i++) {
                char e[11];
                strcpy(e, "EDID0.BIN");
                e[4] = "0123456789ABCDEF"[i];
                path_of(r, e, NV_TRUE, path);
                remove(path);
            }
            r->made = NV_TRUE;
        }
        if (leaf[8] == '\\' && !r->fw) {
            path_of(r, "FIRMWARE", NV_TRUE, path);
            mkdir(path);
            r->fw = NV_TRUE;
        }
        path_of(r, leaf, NV_TRUE, path);
        if (!strcmp(leaf, "REPORT.TXT")) keep_summary(r, data, len);
    } else if (!strcmp(name, "NV50INFO.ZIP")) {
        path_of(r, ".ZIP", NV_FALSE, path);
        r->zip_len = len;
    } else {
        return -1;
    }
    fk = free_kib(r->drive);
    if (fk != 0xFFFFFFFFu && fk < len / 1024u + 64u) {
        say("Not enough room for %s: drive %c: has %u KiB free.\n", path, (int)('A' + r->drive - 1u), fk);
        return -1;
    }
    mark("writing %s", path);
    f = fopen(path, "wb");
    if (!f) {
        say("Cannot create %s: the disk may be write-protected or its folder full.\n", path);
        return -1;
    }
    if (len && fwrite(data, 1, len, f) != len) {
        fclose(f);
        say("Cannot write %s: the disk may be full.\n", path);
        return -1;
    }
    if (fclose(f)) {
        say("Cannot finish %s: the disk may be full.\n", path);
        return -1;
    }
    r->bytes += len;
    say("  %s, %u bytes\n", path, len);
    return 0;
}

/* BAR0 through DPMI 0800h; NULL and r->bar0_why when it cannot be */
static void map_bar0(struct run *r)
{
    const struct card *c = r->card;
    union REGS g;
    u32 cmd = 0, bar = 0, hi = 0;
    cfg_rd32(c->bus, c->dev, c->fn, 0x04, &cmd);
    cfg_rd32(c->bus, c->dev, c->fn, 0x10, &bar);
    if (bar & 1u) { r->bar0_why = "BAR0 is an I/O BAR"; return; }
    if ((bar & 6u) == 4u) cfg_rd32(c->bus, c->dev, c->fn, 0x14, &hi);
    if (hi) { r->bar0_why = "BAR0 lies above 4 GiB"; return; }
    bar &= ~0xFu;
    if (!bar) { r->bar0_why = "the PC's BIOS gave BAR0 no address"; return; }
    if (!(cmd & 2u)) { r->bar0_why = "the card's memory decode is off (the PC's BIOS did not switch it on)"; return; }
    memset(&g, 0, sizeof g);
    g.w.ax = 0x0800;
    g.w.bx = (unsigned short)(bar >> 16);
    g.w.cx = (unsigned short)bar;
    g.w.si = (unsigned short)(BAR0_SIZE >> 16);
    g.w.di = (unsigned short)BAR0_SIZE;
    int386(0x31, &g, &g);
    if (g.x.cflag) { r->bar0_why = "DPMI 0800h did not map it"; return; }
    r->bar0_phys = bar;
    r->bar0_lin = (u32)g.w.bx << 16 | g.w.cx;
    r->bar0 = (volatile u8 *)lin_ptr(r->bar0_lin);
}

static void unmap_bar0(struct run *r)
{
    union REGS g;
    if (!r->bar0) return;
    memset(&g, 0, sizeof g);
    g.w.ax = 0x0801;
    g.w.bx = (unsigned short)(r->bar0_lin >> 16);
    g.w.cx = (unsigned short)r->bar0_lin;
    int386(0x31, &g, &g);
    r->bar0 = NULL;
}

/* the C0000h image's PCI ID (PCIR), 0 when there is none: the video BIOS
 * INT 10h runs is this card's when it matches */
static u32 c0000_id(void)
{
    const u8 *p = (const u8 *)lin_ptr(0xC0000u);
    u32 o;
    if (p[0] != 0x55 || p[1] != 0xAA) return 0;
    o = (u32)p[0x18] | (u32)p[0x19] << 8;
    if (o + 8u > 0x10000u || memcmp(p + o, "PCIR", 4)) return 0;
    return (u32)p[o + 4] | (u32)p[o + 5] << 8 | (u32)p[o + 6] << 16 | (u32)p[o + 7] << 24;
}

/* ---------------------------------------------------------------- main */

static void usage(void)
{
    say("Usage: NV50INFO [/DEV bb:dd.f] [/Q] [/WIN] [/NOPROM] [/FUSE] [/BARSIZE]\n"
        "                [/DACSENSE] [/I2C] [/EDID] [/DEEP]\n"
        "\n"
        "Run it in plain DOS: Windows 98's \"Restart in MS-DOS mode\", the F8\n"
        "menu's \"Command prompt only\", a boot disk or a DOS boot stick. It\n"
        "reads the NVIDIA graphics card and writes NV50INFO.ZIP and the folder\n"
        "NV50INFO beside NV50INFO.EXE. Attach NV50INFO.ZIP to an issue at\n"
        ISSUES ". The card's BIOS\n"
        "goes to NV50INFO\\FIRMWARE, not into the ZIP: keep it there.\n"
        "\n"
        "  /DEV bb:dd.f  only the card at this PCI address (hex), for example\n"
        "                /DEV 01:00.0. Without it every NVIDIA card is read.\n"
        "  /Q            do not wait for a key at the end\n"
        "  /WIN          run in a DOS box under Windows anyway (for tests)\n"
        "  /NOPROM       leave out the copy of the card's BIOS chip: then\n"
        "                NV50INFO writes nothing at all to the card\n"
        "  /FUSE /BARSIZE /DACSENSE /I2C /EDID /DEEP\n"
        "                more facts, for which NV50INFO writes to the card and\n"
        "                puts the old values back. Use them only when asked to.\n"
        "NV50INFO reads the card. For the copy of the card's BIOS chip it\n"
        "switches one setting of the card off and back on, as Linux does at\n"
        "every start.\n");
}

static nv_bool no_wait;             /* /? and a wrong argument: from a prompt, nothing to keep open */

static void finish(int code)
{
    mark("exit %u", (u32)code);
    dpmi_fini();
    if (!quiet && !no_wait) {
        say("Press a key to end.\n");
        getch();
    }
    exit(code);
}

static const char *const refuse_win =
    "NV50INFO needs plain DOS, without Windows: under Windows a driver owns the\n"
    "graphics card. In Windows 98 choose Start > Shut Down > \"Restart in\n"
    "MS-DOS mode\" and run NV50INFO there, or press F8 while the PC starts and\n"
    "choose \"Command prompt only\".\n";

static const char *const refuse_nt =
    "This is a DOS box of Windows NT, 2000 or XP: NV50INFO cannot reach the\n"
    "graphics card from there. Start the PC from a DOS boot stick (FreeDOS,\n"
    "https://www.freedos.org) and run NV50INFO from it.\n";

int main(int argc, char **argv)
{
    static struct run runs[MAX_CARDS];
    struct ci_backend be;
    struct ci_result res;
    struct dosdate_t dd;
    struct dostime_t dt;
    struct ci_buf env, extra;
    struct ci_file xf[1];
    u32 switches = 0, i, n, dbus = 0, ddev = 0, dfn = 0, fk, need, c0id, done = 0, wrote = 0;
    nv_bool want_win = NV_FALSE, any = NV_FALSE, have_dev = NV_FALSE, help = NV_FALSE, bad = NV_FALSE;
    int a, rc = EXIT_OK;
    char dir[144], sw[96];

    mark("start");
    ci_os_log_sink(e9);
    for (a = 1; a < argc; a++) {
        const char *s = argv[a];
        if ((s[0] == '/' || s[0] == '-') && (!stricmp(s + 1, "?") || !stricmp(s + 1, "H") || !stricmp(s + 1, "HELP"))) help = NV_TRUE;
        else if ((s[0] == '/' || s[0] == '-') && !stricmp(s + 1, "Q")) quiet = NV_TRUE;
        else if ((s[0] == '/' || s[0] == '-') && !stricmp(s + 1, "WIN")) want_win = NV_TRUE;
        else if ((s[0] == '/' || s[0] == '-') && !stricmp(s + 1, "ANY")) any = NV_TRUE;
        else if ((s[0] == '/' || s[0] == '-') && !strnicmp(s + 1, "DEV", 3)) {
            const char *v = s[4] == ':' || s[4] == '=' ? s + 5 : s[4] == 0 && a + 1 < argc ? argv[++a] : "";
            if (parse_bdf(v, &dbus, &ddev, &dfn)) {
                say("NV50INFO: /DEV wants a PCI address bus:device.function in hex, for example /DEV 01:00.0.\n");
                bad = NV_TRUE;
            }
            have_dev = NV_TRUE;
        } else if (!ci_parse_switch(s, &switches)) {
            say("NV50INFO: unknown argument \"%s\".\n", s);
            bad = NV_TRUE;
        }
    }
    say("NV50INFO %s, the card-information tool of W98NV50\n", W98NV50_VERSION_STR);
    if (help || bad) {
        no_wait = NV_TRUE;
        say("\n");
        usage();
        finish(bad ? EXIT_ARGS : EXIT_OK);
    }
    if (any && !have_dev) {
        no_wait = NV_TRUE;
        say("NV50INFO: /ANY needs /DEV.\n");
        finish(EXIT_ARGS);
    }

    /* 1: DPMI, DOS, Windows */
    mark("DPMI 0400h, 0006h, 0100h; INT 21h 3000h, 3306h; INT 2Fh 1600h");
    dpmi_init();
    check_system();
    if (ntvdm) {
        say("%s", refuse_nt);
        finish(EXIT_WIN);
    }
    if (win_major) {
        say("Windows %u.%u runs.\n", win_major, win_minor);
        if (!want_win) {
            say("%s", refuse_win);
            finish(EXIT_WIN);
        }
        say("/WIN: going on in its DOS box. The report says so, and it reads no\n"
            "VBIOS through the card (a driver may use it).\n");
    } else {
        say("%s %u.%02u, no Windows.\n", dos_name(), dos_major, dos_minor);
    }

    /* 2: the cards */
    mark("PCI BIOS B101h");
    if (pci_init()) {
        say("This PC's BIOS has no PCI BIOS (INT 1Ah B101h). NV50INFO needs it to\n"
            "find the graphics card.\n");
        finish(EXIT_NOCARD);
    }
    mark("PCI scan, buses 0 to %u", pci_last);
    scan(any);
    for (i = 0; i < nothers; i++)
        say("Graphics %02x:%02x.%u, ID %04x:%04x, is not an NVIDIA card: not read.\n", others[i].bus, others[i].dev,
            others[i].fn, others[i].id & 0xFFFFu, others[i].id >> 16);
    if (have_dev) {
        for (i = 0; i < ncards; i++)
            if (cards[i].bus == dbus && cards[i].dev == ddev && cards[i].fn == dfn) break;
        if (i == ncards) {
            say("No %sgraphics card at %02x:%02x.%u.\n", any ? "" : "NVIDIA ", dbus, ddev, dfn);
            for (i = 0; i < ncards; i++)
                say("NVIDIA graphics: %02x:%02x.%u\n", cards[i].bus, cards[i].dev, cards[i].fn);
            finish(EXIT_NOCARD);
        }
        cards[0] = cards[i];
        ncards = 1;
    }
    if (!ncards) {
        say("No NVIDIA graphics card on the PCI bus (vendor 10DE, class 03h).\n");
        finish(EXIT_NOCARD);
    }
    for (i = 0; i < ncards; i++)
        say("%s graphics %02x:%02x.%u: ID %04x:%04x, subsystem %04x:%04x, class %06x.\n",
            cards[i].nvidia ? "NVIDIA" : "Other (/ANY)", cards[i].bus,
            cards[i].dev, cards[i].fn, cards[i].id & 0xFFFFu, cards[i].id >> 16, cards[i].sub & 0xFFFFu,
            cards[i].sub >> 16, cards[i].cls >> 8);

    /* 3: the program's folder and its room */
    dir[0] = 0;
    if (argc > 0 && argv[0] && _fullpath(dir, argv[0], sizeof dir)) {
        char *e = strrchr(dir, '\\');
        if (e) e[1] = 0;
        else dir[0] = 0;
    }
    if (!dir[0] && getcwd(dir, sizeof dir - 1)) {
        if (dir[0] && dir[strlen(dir) - 1] != '\\') strcat(dir, "\\");
    }
    if (strlen(dir) < 3 || dir[1] != ':' || strlen(dir) > 100u) {
        say("NV50INFO cannot tell its own folder (\"%s\").\n", dir);
        finish(EXIT_WRITE);
    }
    dir[0] = (char)toupper((unsigned char)dir[0]);
    need = NEED_KIB * ncards;
    fk = free_kib((u32)(dir[0] - 'A' + 1));
    if (fk != 0xFFFFFFFFu && fk < need) {
        say("Drive %c: has %u KiB free, NV50INFO needs %u KiB for its files. Copy\n"
            "NV50INFO.EXE to a disk with more room and run it there.\n", (int)dir[0], fk, need);
        finish(EXIT_WRITE);
    }

    /* 4: the VBE facts */
    vbe_read();
    c0id = c0000_id();
    if (vbe.asked)
        say("VBE %u.%u: \"%s\", %u KiB, %u modes, %u with a linear framebuffer.\n", vbe.version >> 8,
            vbe.version & 0xFFu, vbe.oem, vbe.mem_kib, vbe.nmodes, vbe.nlfb);

    /* 5: each card */
    for (n = 0; n < ncards; n++) {
        struct run *r = &runs[n];
        const struct card *c = &cards[n];
        nv_bool own_vbe = vbe.asked && c0id && c0id == c->id;

        memset(r, 0, sizeof *r);
        r->card = c;
        r->page = 0xFFFFFFFFu;
        strcpy(r->dir, dir);
        strcpy(r->folder, "NV50INFO");
        if (n) r->folder[7] = (char)('1' + n);
        r->drive = (u32)(dir[0] - 'A' + 1);
        ci_buf_init(&r->summary);
        ci_buf_init(&env);
        ci_buf_init(&extra);

        map_bar0(r);
        if (win_major) ci_printf(&env, "Windows %u.%u's DOS box (/WIN): a driver may run on the card, ", win_major, win_minor);
        ci_printf(&env, "%s %u.%02u", dos_name(), dos_major, dos_minor);
        ci_printf(&env, ", DOS/32A on DPMI %u.%u, PCI BIOS %u.%02x, BAR0 %s", dpmi_ver >> 8, dpmi_ver & 0xFFu,
                  pci_ver >> 8, pci_ver & 0xFFu, r->bar0 ? "through DPMI 0800h" : "not mapped");
        ci_put(&env, "", 1);

        if (win_major)
            ci_printf(&extra, "Run in Windows %u.%u's DOS box with /WIN: a driver may run on the card, PROM was not read\n",
                      win_major, win_minor);
        ci_printf(&extra, "DOS: %s %u.%02u (true version %u.%02u, OEM %02x), DPMI %u.%u\n", dos_name(), dos_major,
                  dos_minor, true_major, true_minor, dos_oem, dpmi_ver >> 8, dpmi_ver & 0xFFu);
        ci_printf(&extra, "PCI BIOS: version %u.%02x, mechanism %02x, last bus %u\n", pci_ver >> 8, pci_ver & 0xFFu,
                  pci_mech, pci_last);
        if (r->bar0) ci_printf(&extra, "BAR0: %08x, 16 MiB mapped by DPMI 0800h\n", r->bar0_phys);
        else ci_printf(&extra, "BAR0: not mapped: %s\n", r->bar0_why);
        ci_printf(&extra, "Video BIOS at C0000h: %s", c0id ? "PCIR ID " : "no PCI ROM image");
        if (c0id) ci_printf(&extra, "%04x:%04x (%s)", c0id & 0xFFFFu, c0id >> 16, c0id == c->id ? "this card's" :
                            "another card's");
        ci_puts(&extra, "\n");
        if (!vbe.asked) {
            ci_printf(&extra, "VBE: %s\n", vbe.why ? vbe.why : "?");
        } else {
            ci_printf(&extra, "VBE: 4F00h AX %04x, version %u.%u, OEM \"%s\", %u KiB, capabilities %08x\n", vbe.ax,
                      vbe.version >> 8, vbe.version & 0xFFu, vbe.oem, vbe.mem_kib, vbe.caps);
            if (vbe.version >= 0x0200u)
                ci_printf(&extra, "VBE: software %04x, vendor \"%s\", product \"%s\", revision \"%s\"\n", vbe.oem_rev,
                          vbe.vendor, vbe.product, vbe.product_rev);
            ci_printf(&extra, "VBE: %u modes, %u with a linear framebuffer", vbe.nmodes, vbe.nlfb);
            if (vbe.nlfb) ci_printf(&extra, ", PhysBasePtr %08x%s", vbe.phys, vbe.phys_differ ? " (others differ)" : " (all)");
            ci_puts(&extra, "; each in VBE.TXT\n");
            ci_printf(&extra, "VBE: the mode in use: 4F03h AX %04x BX %04x, INT 10h mode %02x\n", vbe.cur_ax,
                      vbe.cur_mode, vbe.int10_mode);
            ci_printf(&extra, "VBE: %s\n", own_vbe ? "the video BIOS is this card's" :
                      "the video BIOS is another card's: its PhysBasePtr is not compared");
        }
        ci_put(&extra, "", 1);
        if (env.oom || extra.oom) {
            say("Out of memory.\n");
            finish(EXIT_DPMI);
        }

        memset(&be, 0, sizeof be);
        be.ctx = r;
        be.tool = "NV50INFO.EXE";
        be.environment = env.p;
        _dos_getdate(&dd);
        _dos_gettime(&dt);
        be.time.year = dd.year;
        be.time.month = dd.month;
        be.time.day = dd.day;
        be.time.hour = dt.hour;
        be.time.minute = dt.minute;
        be.time.second = dt.second;
        be.bus = c->bus;
        be.dev = c->dev;
        be.fn = c->fn;
        be.driver_running = win_major ? NV_TRUE : NV_FALSE;
        be.vbe_physbase = own_vbe && vbe.nlfb ? vbe.phys : 0;
        be.rd32 = b_rd32;
        be.pci_rd8 = b_pci_rd8;
        be.file = b_file;
        be.sysmem_rd = b_sysmem_rd;
        be.sleep_us = b_sleep;
        /* the writers: BAR0 only for the writing switches; the
         * configuration space also for the PROM read, unless /NOPROM or a
         * Windows DOS box (the report reads no PROM under a driver) */
        if (switches & CI_SW_ALL) {
            be.wr32 = b_wr32;
            be.pci_wr32 = b_pci_wr32;
        } else if (!(switches & CI_SW_NOPROM) && !win_major) {
            be.pci_wr32 = b_pci_wr32;
        }
        be.extra_text = extra.p;
        if (vbe.asked && !vbe.txt.oom && vbe.txt.len) {
            xf[0].name = "VBE.TXT";
            xf[0].data = (const u8 *)vbe.txt.p;
            xf[0].len = vbe.txt.len;
            be.extra_files = xf;
            be.n_extra_files = 1;
        }

        say("\nReading card %02x:%02x.%u. ", c->bus, c->dev, c->fn);
        if (switches & CI_SW_ALL) say("The switches %s write to it and put the old values back.\n",
                                      ci_switch_names(switches & CI_SW_ALL, sw, sizeof sw));
        else if (!be.pci_wr32) say("NV50INFO only reads: nothing on the card changes.\n");
        else say("For the copy of its BIOS NV50INFO may switch\n"
                 "one setting off and back on.\n");
        if (!r->bar0) say("Its registers cannot be read: %s.\n", r->bar0_why);
        mark("ci_report %02x:%02x.%u", c->bus, c->dev, c->fn);
        cache_key = 0xFFFFFFFFu;
        if (ci_report(&be, switches, &res)) {
            if (!res.sink_error) say("Out of memory while making the package.\n");
            rc = EXIT_WRITE;
        }
        unmap_bar0(r);
        flush_disks();
        say("Register reads: %u, refused: %u, writes: %u.\n", res.reads, res.refused, res.writes);
        if (res.refused) say("The report refused %u reads: please say so in the issue.\n", res.refused);
        r->writes = res.writes;
        r->cfg50_differs = res.cfg50_differs;
        r->cfg50_was = res.cfg50_was;
        r->cfg50_now = res.cfg50_now;
        if (res.cfg50_differs)
            say("\nWARNING: the card's setting 0x50 reads %08x, it was %08x. NV50INFO\n"
                "could not put it back after the BIOS copy.\n", res.cfg50_now, res.cfg50_was);
        if (r->summary.len) {
            ci_put(&r->summary, "", 1);
            if (!r->summary.oom) say("%s", r->summary.p);
        }
        if (!rc) done++;
        ci_buf_free(&env);
        ci_buf_free(&extra);
        if (rc) break;
    }

    /* 6: the last screen */
    say("\n");
    if (rc) {
        say("NV50INFO could not finish its package. Copy NV50INFO.EXE to a disk\n"
            "with %u KiB free that you can write to (C:, a USB stick) and run it\n"
            "there again.\n", need);
        finish(rc);
    }
    for (n = 0; n < done; n++) {
        char p[200];
        path_of(&runs[n], ".ZIP", NV_FALSE, p);
        say("The package of card %02x:%02x.%u is %s (%u KiB).\n", runs[n].card->bus, runs[n].card->dev,
            runs[n].card->fn, p, (runs[n].zip_len + 1023u) / 1024u);
    }
    say("Please attach %s to an issue at\n%s\n", done > 1 ? "each ZIP" : "it", ISSUES);
    say("(\"New graphics card\"). The folder of the same name beside %s holds the\n"
        "same files: its REPORT.TXT lists what NV50INFO found.\n", done > 1 ? "each ZIP" : "it");
    for (n = 0; n < done; n++)
        if (runs[n].fw) {
            say("\nYour card's BIOS is in the folder's FIRMWARE, not in the ZIP: keep it,\n"
                "we may ask you for it in your issue.\n");
            break;
        }
    for (n = 0; n < done; n++)
        if (runs[n].driver_state) {
            say("\nCard %02x:%02x.%u holds a driver's state (Windows ran on it). Better still, run\n"
                "NV50INFO once more right after the PC starts (F8, \"Command prompt only\")\n"
                "and attach that package too.\n", runs[n].card->bus, runs[n].card->dev, runs[n].card->fn);
            break;
        }
    for (n = 0; n < done; n++)
        if (runs[n].cfg50_differs) {
            say("\nWARNING: card %02x:%02x.%u: its setting 0x50 reads %08x, it was %08x.\n"
                "NV50INFO switched it for the copy of the card's BIOS and could not\n"
                "put it back. Restart the PC before you use the card, and say so in\n"
                "the issue.\n", runs[n].card->bus, runs[n].card->dev, runs[n].card->fn, runs[n].cfg50_now,
                runs[n].cfg50_was);
        }
    for (n = 0; n < done; n++) wrote += runs[n].writes;
    if (switches & CI_SW_ALL) say("NV50INFO wrote to the card for %s and put the old values back.\n",
                                  ci_switch_names(switches & CI_SW_ALL, sw, sizeof sw));
    else if (wrote) say("NV50INFO read the card. It switched one setting off for the copy of\n"
                     "the card's BIOS and back on.\n");
    else say("NV50INFO only read the card: nothing on it was changed.\n");
    finish(EXIT_OK);
    return 0;
}
