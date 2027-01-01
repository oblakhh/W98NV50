/* SPDX-License-Identifier: MIT */
/*
 * lfbtest.c - a DOS program in a VBE linear-framebuffer mode, for the
 * full-screen DOS box on the W98NV50 driver (docs/hw/display.md
 * "Framebuffer address" has its result).
 *
 *   LFBTEST [seconds] [mode]   hold the picture `seconds` (default 5, 1-60);
 *                              `mode` (hex, e.g. 112): that VBE mode instead
 *                              of the search below, at 8, 15, 16, 24 or 32 bpp
 *
 * Steps:
 *   1  VBE 4F00h: the mode list; 4F01h on each mode for a 640x480 mode with
 *      the linear framebuffer (attribute bit 7) at 32 bpp, else 24 bpp,
 *      else 8 bpp (0101h on most BIOSes);
 *   2  the card's BARs from the PCI BIOS (INT 1Ah B103h/B10Ah, the first
 *      display controller of vendor 10DE), to say where PhysBasePtr lies:
 *      BAR3 + 16 MiB on the GTS 250;
 *   3  4F02h with bit 14 (linear framebuffer), then DPMI 0800h maps
 *      PhysBasePtr; colour bars inside a white frame, drawn through that
 *      mapping only, read back once, held `seconds`;
 *   4  mode 3 again (INT 10h AX=0003h), and no INT 10h after it.
 * Then it prints what every call answered; C:\LFBTEST.LOG gets the same,
 * appended once before the way back and once at the end. Every step goes
 * to port 0xE9 first (QEMU's debugcon in the VM: the last one before a
 * crash is on the host; nothing decodes the port on a PC). It writes
 * nothing but the mapped framebuffer and that file, and touches no
 * register of the card.
 *
 * The picture: 8 vertical bars, left to right red, green, blue, yellow,
 * cyan, magenta, grey, black, in a 4-pixel white frame (at 8 bpp the 15
 * bars of the default palette, 1-15, as VGATEST draws them). With our
 * driver loaded and BAR3 + 16 MiB not aliasing VRAM 0, the screen shows
 * the VBIOS's cleared framebuffer (black) instead: the bars went into the
 * driver's instance memory.
 *
 * 32-bit DOS, Open Watcom, DOS/32A bound in (build.sh: no second file to
 * ship, and no fixed DPMI memory size needed in the DOS box's PIF).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include <i86.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;              /* 32 bits under wcc386, as %lu/%lx want */

static char rep[4096];
static int rep_n, rep_logged;

static void mark(const char *s)
{
    outp(0xE9, 'l'); outp(0xE9, 'f'); outp(0xE9, 'b'); outp(0xE9, ':'); outp(0xE9, ' ');
    while (*s) outp(0xE9, *s++);
    outp(0xE9, '\n');
}

static void note(const char *fmt, u32 a, u32 b, u32 c, u32 d)
{
    if (rep_n < (int)sizeof rep - 200)
        rep_n += sprintf(rep + rep_n, fmt, a, b, c, d);
}

static void note_s(const char *fmt, const char *str)
{
    if (rep_n < (int)sizeof rep - 200)
        rep_n += sprintf(rep + rep_n, fmt, str);
}

/* ---------------------------------------------------------------- DPMI */

#pragma pack(push, 1)
struct rmregs {                         /* DPMI 0300h real-mode call structure */
    u32 edi, esi, ebp, rsvd, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
};
#pragma pack(pop)

static u32 ds_base;                     /* linear address of our DS offset 0 */
static u16 dos_seg, dos_sel;            /* the conventional-memory buffer */

/* A near pointer to linear address `lin`: DS is flat (limit 4 GiB), its
 * base 0 under DOS/4GW, read from DPMI 0006h all the same. */
static void *lin_ptr(u32 lin)
{
    return (void *)(lin - ds_base);
}

/* INT `n` in real mode through DPMI 0300h; returns 0 or -1 if the DPMI
 * call itself failed. The real-mode flags come back in rm->flags. */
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
    rm->flags = 0x0202;                 /* IF set for the real-mode handler */
    int386x(0x31, &r, &r, &s);
    return r.x.cflag ? -1 : 0;
}

static u16 vbe(u16 ax, u16 bx, u16 cx, u16 di)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = ax;
    rm.ebx = bx;
    rm.ecx = cx;
    rm.es = dos_seg;
    rm.edi = di;
    if (rm_int(0x10, &rm)) return 0xFFFF;
    return (u16)rm.eax;
}

/* ---------------------------------------------------------------- VBE */

#pragma pack(push, 1)
struct vbe_info {
    char sig[4];
    u16 version;
    u32 oem;
    u32 caps;
    u32 modes;                          /* real-mode far pointer */
    u16 total_64k;
    u8 rest[492];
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
    u16 lin_pitch;                      /* LinBytesPerScanLine (VBE 3.0) */
    u8 rest[204];
};
#pragma pack(pop)

#define VI_OFF 0                        /* in the DOS buffer */
#define VM_OFF 512
#define MAX_MODES 256

static struct vbe_info vi;
static struct vbe_mode vm;
static u16 modes[MAX_MODES];

static u16 get_mode_info(u16 mode)
{
    u16 ax;
    memset(lin_ptr((u32)dos_seg * 16 + VM_OFF), 0, 256);
    ax = vbe(0x4F01, 0, mode, VM_OFF);
    memcpy(&vm, lin_ptr((u32)dos_seg * 16 + VM_OFF), sizeof vm);
    return ax;
}

static int has_lfb(void)
{
    return (vm.attr & 0x0091) == 0x0091;   /* supported, graphics, linear framebuffer */
}

/* 32 bpp, then 24, then 8, each 640x480 with a linear framebuffer */
static int pick_mode(u32 nmodes)
{
    static const u8 want[3] = { 32, 24, 8 };
    u32 w, i;
    for (w = 0; w < 3; w++)
        for (i = 0; i < nmodes; i++) {
            if (get_mode_info(modes[i]) != 0x004F || !has_lfb()) continue;
            if (vm.xres == 640 && vm.yres == 480 && vm.bpp == want[w] && (want[w] == 8 ? vm.model == 4 : vm.model == 6))
                return modes[i];
        }
    return -1;
}

/* ---------------------------------------------------------------- PCI */

static u32 pci_rd(u16 bdf, u16 reg)
{
    struct rmregs rm;
    memset(&rm, 0, sizeof rm);
    rm.eax = 0xB10A;
    rm.ebx = bdf;
    rm.edi = reg;
    if (rm_int(0x1A, &rm) || (rm.flags & 1) || (rm.eax & 0xFF00)) return 0xFFFFFFFFu;
    return rm.ecx;
}

/* the first display controller (class 0300h) of vendor 10DE: its bus,
 * device and function in bdf; 0 if found */
static int find_card(u16 *bdf)
{
    struct rmregs rm;
    u32 i;
    for (i = 0; i < 8; i++) {
        memset(&rm, 0, sizeof rm);
        rm.eax = 0xB103;
        rm.ecx = 0x030000;
        rm.esi = i;
        if (rm_int(0x1A, &rm) || (rm.flags & 1) || (rm.eax & 0xFF00)) return -1;
        if ((pci_rd((u16)rm.ebx, 0) & 0xFFFF) == 0x10DE) {
            *bdf = (u16)rm.ebx;
            return 0;
        }
    }
    return -1;
}

/* ---------------------------------------------------------------- drawing */

static u32 bpp, pitch, xres, yres;
static volatile u8 *fb;

static u32 pack(u32 r, u32 g, u32 b)
{
    return ((r >> (8 - vm.r_size)) << vm.r_pos) | ((g >> (8 - vm.g_size)) << vm.g_pos) |
           ((b >> (8 - vm.b_size)) << vm.b_pos);
}

static u32 colour_at(u32 x, u32 y)
{
    static const u8 rgb[8][3] = {
        { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 },
        { 0, 255, 255 }, { 255, 0, 255 }, { 128, 128, 128 }, { 0, 0, 0 }
    };
    int frame = x < 4 || x >= xres - 4 || y < 4 || y >= yres - 4;
    u32 k;
    if (bpp == 8) return frame ? 15 : 1 + x * 15 / xres;
    if (frame) return pack(255, 255, 255);
    k = x * 8 / xres;
    return pack(rgb[k][0], rgb[k][1], rgb[k][2]);
}

static void put(u32 x, u32 y, u32 c)
{
    volatile u8 *p = fb + y * pitch + x * ((bpp + 7) / 8);
    if (bpp == 32) *(volatile u32 *)p = c;
    else if (bpp == 16 || bpp == 15) *(volatile u16 *)p = (u16)c;
    else if (bpp == 24) { p[0] = (u8)c; p[1] = (u8)(c >> 8); p[2] = (u8)(c >> 16); }
    else *p = (u8)c;
}

static u32 get(u32 x, u32 y)
{
    volatile u8 *p = fb + y * pitch + x * ((bpp + 7) / 8);
    if (bpp == 32) return *(volatile u32 *)p;
    if (bpp == 16 || bpp == 15) return *(volatile u16 *)p;
    if (bpp == 24) return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16;
    return *p;
}

static u32 ticks(void)                  /* BIOS ticks since midnight, 18.2 a second */
{
    return *(volatile u32 *)lin_ptr(0x46C);
}

static void hold(int seconds)
{
    u32 t0 = ticks(), want = (u32)seconds * 182u / 10u;
    while (ticks() - t0 < want && ticks() >= t0) {
        union REGS r;
        memset(&r, 0, sizeof r);
        r.w.ax = 0x1680;                /* give the time slice back (Windows, DPMI hosts) */
        int386(0x2F, &r, &r);
    }
}

/* ---------------------------------------------------------------- main */

static void text_mode(void)
{
    struct rmregs rm;
    mark("back: AX=0003h");
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x0003;
    rm_int(0x10, &rm);
}

/* Appends what the log does not have yet: before the way back to text
 * mode too, so a program that dies there (the VM's ROM shadow after a
 * DOS box's return, docs/environment.md 5.7) leaves its answers. */
static void log_flush(void)
{
    FILE *f;
    mark("the log");
    f = fopen("C:\\LFBTEST.LOG", "a");
    if (f) {
        fputs(rep + rep_logged, f);
        fclose(f);
        rep_logged = rep_n;
    }
}

static void finish(int code)
{
    note("lfbtest: exit %lu\n\n", (u32)code, 0, 0, 0);
    log_flush();
    mark("the report");
    fputs(rep, stdout);
    mark("done");
    exit(code);
}

int main(int argc, char **argv)
{
    union REGS r;
    struct SREGS s;
    struct rmregs rm;
    u32 nmodes = 0, x, y, bad, size, lin = 0, ml;
    int secs = argc > 1 ? atoi(argv[1]) : 5, mode = -1, forced = argc > 2;
    u16 ax, bdf;

    if (secs < 1 || secs > 60) secs = 5;
    if (forced) mode = (int)strtoul(argv[2], NULL, 16);

    mark("start: DPMI 0400h, 0006h");
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0400;
    int386(0x31, &r, &r);
    note("lfbtest: %lu s; DPMI %lu.%02lu, flags %04lx", (u32)secs, r.h.ah, r.h.al, r.w.bx);
    segread(&s);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0006;
    r.w.bx = s.ds;
    int386(0x31, &r, &r);
    ds_base = r.x.cflag ? 0 : ((u32)r.w.cx << 16 | r.w.dx);
    note(", DS %04lx base %08lx", s.ds, ds_base, 0, 0);
    memset(&rm, 0, sizeof rm);
    rm.eax = 0x1600;                    /* Windows enhanced mode? */
    rm_int(0x2F, &rm);
    if ((rm.eax & 0x7F) == 0)
        note(", no Windows\n", 0, 0, 0, 0);
    else
        note(", Windows %lu.%02lu\n", rm.eax & 0xFF, (rm.eax >> 8) & 0xFF, 0, 0);

    mark("DPMI 0100h: 1 KiB of DOS memory");
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0100;
    r.w.bx = 1024 / 16;
    int386(0x31, &r, &r);
    if (r.x.cflag) {
        note("DPMI 0100h failed: AX %04lx\n", r.w.ax, 0, 0, 0);
        finish(2);
    }
    dos_seg = r.w.ax;
    dos_sel = r.w.dx;

    /* 1: the mode */
    mark("4F00h");
    memset(lin_ptr((u32)dos_seg * 16), 0, 1024);
    memcpy(lin_ptr((u32)dos_seg * 16 + VI_OFF), "VBE2", 4);
    ax = vbe(0x4F00, 0, 0, VI_OFF);
    memcpy(&vi, lin_ptr((u32)dos_seg * 16 + VI_OFF), sizeof vi);
    {
        char sig[5];
        memcpy(sig, vi.sig, 4);
        sig[4] = 0;
        note("4F00h: AX %04lx", ax, 0, 0, 0);
        note_s(", '%s'", sig);
    }
    note(", VBE %lx.%lx, %lu KB of video memory\n", vi.version >> 8, vi.version & 0xFF, (u32)vi.total_64k * 64u, 0);
    if (ax != 0x004F || memcmp(vi.sig, "VESA", 4)) finish(3);
    {
        u16 *list = (u16 *)lin_ptr((vi.modes >> 16) * 16 + (vi.modes & 0xFFFF));
        while (nmodes < MAX_MODES && list[nmodes] != 0xFFFF) {
            modes[nmodes] = list[nmodes];
            nmodes++;
        }
    }
    note("mode list at %04lx:%04lx: %lu modes\n", vi.modes >> 16, vi.modes & 0xFFFF, nmodes, 0);
    mark(forced ? "4F01h on the given mode" : "4F01h on every mode");
    if (!forced) mode = pick_mode(nmodes);
    if (mode >= 0) ax = get_mode_info((u16)mode);
    if (mode < 0 || ax != 0x004F || !has_lfb()) {
        if (mode >= 0)
            note("mode %03lx: 4F01h AX %04lx, attributes %04lx: no linear framebuffer\n", (u32)mode, ax, vm.attr, 0);
        else
            note("no 640x480 mode at 32, 24 or 8 bpp with a linear framebuffer\n", 0, 0, 0, 0);
        finish(4);
    }
    bpp = vm.bpp;
    xres = vm.xres;
    yres = vm.yres;
    pitch = vi.version >= 0x0300 && vm.lin_pitch ? vm.lin_pitch : vm.pitch;
    note("mode %03lx: %lux%lu", (u32)mode, xres, yres, 0);
    note("x%lu, memory model %lu, attributes %04lx, %lu bytes a line", bpp, vm.model, vm.attr, pitch);
    note(", PhysBasePtr %08lx\n", vm.phys, 0, 0, 0);
    if (bpp != 32 && bpp != 24 && bpp != 16 && bpp != 15 && bpp != 8) {
        note("%lu bpp: not drawn\n", bpp, 0, 0, 0);
        finish(4);
    }
    if (bpp != 8) note("colour fields: red %lu@%lu, green %lu@%lu", vm.r_size, vm.r_pos, vm.g_size, vm.g_pos);
    if (bpp != 8) note(", blue %lu@%lu\n", vm.b_size, vm.b_pos, 0, 0);

    /* 2: where PhysBasePtr lies */
    mark("PCI BIOS: B103h, B10Ah");
    if (find_card(&bdf) == 0) {
        u32 bar1 = pci_rd(bdf, 0x14) & ~0xFu, bar3 = pci_rd(bdf, 0x1C) & ~0xFu, id = pci_rd(bdf, 0);
        note("card %02lx:%02lx.%lx, id %08lx", bdf >> 8, (bdf >> 3) & 0x1F, bdf & 7, id);
        note(": BAR1 %08lx, BAR3 %08lx", bar1, bar3, 0, 0);
        if (vm.phys >= bar3 && vm.phys - bar3 < (64u << 20))
            note("; PhysBasePtr = BAR3 + %lx\n", vm.phys - bar3, 0, 0, 0);
        else if (vm.phys >= bar1 && vm.phys - bar1 < (256u << 20))
            note("; PhysBasePtr = BAR1 + %lx\n", vm.phys - bar1, 0, 0, 0);
        else
            note("; PhysBasePtr in neither\n", 0, 0, 0, 0);
    } else {
        note("no display controller of vendor 10DE through the PCI BIOS\n", 0, 0, 0, 0);
    }

    /* 3: set it, map it, draw */
    size = (pitch * yres + 0xFFFu) & ~0xFFFu;
    mark("4F02h with bit 14");
    ax = vbe(0x4F02, (u16)(mode | 0x4000), 0, 0);
    note("4F02h %04lx: AX %04lx", (u32)(mode | 0x4000), ax, 0, 0);
    if (ax != 0x004F) {
        note("\n", 0, 0, 0, 0);
        text_mode();
        finish(5);
    }
    ax = vbe(0x4F03, 0, 0, 0);
    note(", 4F03h: AX %04lx\n", ax, 0, 0, 0);
    mark("DPMI 0800h on PhysBasePtr");
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0800;
    r.w.bx = (u16)(vm.phys >> 16);
    r.w.cx = (u16)vm.phys;
    r.w.si = (u16)(size >> 16);
    r.w.di = (u16)size;
    int386(0x31, &r, &r);
    if (r.x.cflag) {
        ml = r.w.ax;
        text_mode();
        note("DPMI 0800h %08lx, %lu bytes: failed, AX %04lx\n", vm.phys, size, ml, 0);
        finish(6);
    }
    lin = (u32)r.w.bx << 16 | r.w.cx;
    note("DPMI 0800h %08lx, %lu bytes: linear %08lx\n", vm.phys, size, lin, 0);
    fb = (volatile u8 *)lin_ptr(lin);
    mark("drawing");
    for (y = 0; y < yres; y++)
        for (x = 0; x < xres; x++)
            put(x, y, colour_at(x, y));
    mark("reading back");
    for (y = bad = 0; y < yres; y++)
        for (x = 0; x < xres; x++)
            if (get(x, y) != colour_at(x, y)) bad++;
    note("drawn %lux%lu through the mapping; read back: %lu of %lu pixels differ\n", xres, yres, bad, xres * yres);
    log_flush();
    mark("holding (INT 2Fh 1680h)");
    hold(secs);

    /* 4: back; no INT 10h after it (the VM's ROM shadow, log_flush) */
    text_mode();
    note("back: AX=0003h\n", 0, 0, 0, 0);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0801;
    r.w.bx = (u16)(lin >> 16);
    r.w.cx = (u16)lin;
    int386(0x31, &r, &r);
    note_s("DPMI 0801h: %s\n", r.x.cflag ? "failed (a DPMI 0.9 host may not have it)" : "freed");
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0101;
    r.w.dx = dos_sel;
    int386(0x31, &r, &r);
    finish(0);
    return 0;
}
