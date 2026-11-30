/* SPDX-License-Identifier: MIT */
/*
 * vgatest.c - a DOS program in graphics modes, for the full-screen DOS box
 * on the nvlegacy driver (docs/open-points.md, "DOS boxes": programs in
 * mode 13h and VBE modes had not been tried beyond the MS-DOS Prompt).
 *
 *   VGATEST [seconds] [13]     each phase held `seconds` (default 4, 1-60);
 *                              `13`: mode 13h only, no VBE phase
 *
 * Phases, each held for the given time:
 *   1  mode 13h (INT 10h AH=00h AL=13h, 320x200x256): 15 vertical colour
 *      bars (the default palette's 1-15) inside a white frame;
 *   2  VBE mode 0101h (640x480x256, banked through window A, 4F05h), when
 *      4F00h/4F01h say the BIOS has it: the same picture;
 *   3  the mode it started in, set again (AH=00h).
 * Then it prints what every INT 10h call answered and appends the same to
 * C:\VGATEST.LOG. It writes nothing but video memory and that file.
 *
 * Under Windows 98 the program's own mode set makes a windowed DOS box go
 * full screen; the test is whether the picture shows in each phase (the
 * capture card) and Windows' desktop comes back afterwards (nv50core's
 * MODE_SET results in the log). Open Watcom, 16-bit DOS (build.sh).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>
#include <i86.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

static char rep[2048];
static int rep_n;

/* each step also to port 0xE9 before it runs: QEMU's debugcon in the VM
 * (nothing traps the port in a DOS box), so the last one before a crash
 * is on the host; on a PC nothing decodes the port */
static void mark(const char *s)
{
    outp(0xE9, 'v'); outp(0xE9, 'g'); outp(0xE9, 'a'); outp(0xE9, ':'); outp(0xE9, ' ');
    while (*s) outp(0xE9, *s++);
    outp(0xE9, '\n');
}

static void note(const char *fmt, u32 a, u32 b, u32 c)
{
    if (rep_n < (int)sizeof rep - 160)
        rep_n += sprintf(rep + rep_n, fmt, a, b, c);
}

static u32 ticks(void)                  /* BIOS ticks since midnight, 18.2 a second */
{
    return *(u32 __far *)MK_FP(0x0040, 0x006C);
}

static void hold(int seconds)
{
    u32 t0 = ticks(), want = (u32)seconds * 182UL / 10UL;
    while (ticks() - t0 < want && ticks() >= t0) {
        union REGS r;
        r.x.ax = 0x1680;                /* give the time slice back (Windows, DPMI hosts) */
        int86(0x2F, &r, &r);
    }
}

static int bar_colour(int x, int width)
{
    int k = x * 15 / width;
    return k + 1;                       /* 1..15 of the default palette */
}

/* Each row through a far pointer built from the segment and the row's
 * offset. A single MK_FP(0xA000, 0) indexed by y * 320 + x compiled
 * (wcl -ox, Open Watcom 2) to an lds whose segment word was never
 * stored: the first build wrote the bars through whatever DS held and
 * trashed the DOS box's low memory (fatal exception 06 at 051E:007B on
 * the test PC, a hung VM, 2026-11-15). The disassembly is checked for 0A000h. */
static void draw13(void)
{
    unsigned x, y;
    for (y = 0; y < 200; y++) {
        u8 __far *row = (u8 __far *)MK_FP(0xA000, y * 320u);
        for (x = 0; x < 320; x++)
            row[x] = (u8)((x < 2 || x >= 318 || y < 2 || y >= 198) ? 15 : bar_colour((int)x, 320));
    }
}

#pragma pack(push, 1)
struct vbe_info {
    char sig[4];
    u16 version;
    u32 oem;
    u32 caps;
    u32 modes;
    u16 total_64k;
    u8 rest[492];
};
struct vbe_mode {
    u16 attr;
    u8 win_a, win_b;
    u16 gran_kb, size_kb, seg_a, seg_b;
    u32 win_func;
    u16 pitch, xres, yres;
    u8 rest[238];
};
#pragma pack(pop)

static struct vbe_info vi;
static struct vbe_mode vm;

static u16 vbe(u16 ax, u16 bx, u16 cx, u16 dx, void __far *buf)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    r.x.ax = ax;
    r.x.bx = bx;
    r.x.cx = cx;
    r.x.dx = dx;
    if (buf) {
        s.es = FP_SEG(buf);
        r.x.di = FP_OFF(buf);
    }
    int86x(0x10, &r, &r, &s);
    return r.x.ax;
}

static u32 banks_set;

static int draw101(void)
{
    u16 gran = vm.gran_kb ? vm.gran_kb : 64, seg = vm.seg_a ? vm.seg_a : 0xA000;
    u32 win = 65536UL, bank_bytes = (u32)gran * 1024UL;
    long cur = -1;
    int x, y;
    for (y = 0; y < 480; y++)
        for (x = 0; x < 640; x++) {
            u32 off = (u32)y * vm.pitch + (u32)x;
            long bank = (long)(off / bank_bytes);
            u32 in = off % bank_bytes;
            if (bank != cur) {
                if (vbe(0x4F05, 0, 0, (u16)bank, NULL) != 0x004F) return 0;
                cur = bank;
                banks_set++;
            }
            if (in < win) {
                u8 __far *p = (u8 __far *)MK_FP(seg, (u16)in);
                *p = (u8)((x < 3 || x >= 637 || y < 3 || y >= 477) ? 15 : bar_colour(x, 640));
            }
        }
    return 1;
}

int main(int argc, char **argv)
{
    union REGS r;
    int secs = argc > 1 ? atoi(argv[1]) : 4, start_mode, have101 = 0, only13 = argc > 2 && !strcmp(argv[2], "13");
    u16 ax;
    FILE *f;
    if (secs < 1 || secs > 60) secs = 4;

    mark("start: AH=0Fh");
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    start_mode = r.h.al & 0x7F;
    note("vgatest: start mode %02lx, %lu s a phase\n", start_mode, secs, 0);

    /* 1: mode 13h */
    mark("AX=0013h");
    r.x.ax = 0x0013;
    int86(0x10, &r, &r);
    mark("AH=0Fh after 13h");
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    note("mode 13h: AH=0Fh reads mode %02lx, %lu columns\n", r.h.al & 0x7F, r.h.ah, 0);
    mark("drawing 13h");
    draw13();
    mark("holding (INT 2Fh 1680h)");
    hold(secs);
    mark("4F00h");

    /* 2: VBE 0101h, banked */
    memset(&vi, 0, sizeof vi);
    memcpy(vi.sig, "VBE2", 4);
    ax = only13 ? 0xFFFF : vbe(0x4F00, 0, 0, 0, &vi);
    note("4F00h: AX %04lx, VBE %lx.%lx", ax, vi.version >> 8, vi.version & 0xFF);
    note(", %lu KB of video memory\n", (u32)vi.total_64k * 64UL, 0, 0);
    if (ax == 0x004F) {
        memset(&vm, 0, sizeof vm);
        mark("4F01h");
        ax = vbe(0x4F01, 0, 0x0101, 0, &vm);
        note("4F01h 0101h: AX %04lx, attributes %04lx, %lu bytes a line", ax, vm.attr, vm.pitch);
        note(", window A at %04lx, %lu KB granularity", vm.seg_a, vm.gran_kb, 0);
        note(", %lux%lu\n", vm.xres, vm.yres, 0);
        have101 = ax == 0x004F && (vm.attr & 1) && vm.pitch >= 640;
    }
    if (have101) {
        mark("4F02h 0101h");
        ax = vbe(0x4F02, 0x0101, 0, 0, NULL);
        note("4F02h 0101h: AX %04lx\n", ax, 0, 0);
        if (ax == 0x004F) {
            ax = vbe(0x4F03, 0, 0, 0, NULL);
            note("4F03h: AX %04lx\n", ax, 0, 0);
            mark("drawing 0101h (4F05h)");
            if (draw101()) note("drawn: all of it, %lu bank switches\n", banks_set, 0, 0);
            else note("drawn: 4F05h failed after %lu bank switches\n", banks_set, 0, 0);
            hold(secs);
        }
    } else {
        note("VBE 0101h not offered: phase 2 skipped\n", 0, 0, 0);
    }

    /* 3: back */
    mark("back: AH=00h");
    r.h.ah = 0x00;
    r.h.al = (u8)start_mode;
    int86(0x10, &r, &r);
    mark("back: AH=0Fh");
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    note("back: mode %02lx (asked %02lx)\n", r.h.al & 0x7F, start_mode, 0);

    mark("the log");
    f = fopen("C:\\VGATEST.LOG", "a");
    if (f) {
        fputs(rep, f);
        fputs("\n", f);
        fclose(f);
    }
    mark("the report");
    fputs(rep, stdout);
    mark("done");
    return 0;
}
