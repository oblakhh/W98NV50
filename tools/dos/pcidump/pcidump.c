/* SPDX-License-Identifier: MIT */
/*
 * pcidump.c - what the BIOS left in PCI configuration space, from DOS.
 *
 *   PCIDUMP > C:\PCI.TXT        (F8 > "Command prompt only", or a boot floppy)
 *
 * For the bare-metal PC: run it before Windows touches anything, so the
 * values are the BIOS's own. It prints
 *   - every PCI function (configuration mechanism #1, ports CF8/CFC): IDs,
 *     class, command/status, interrupt line and pin, the BARs as found (no
 *     sizing: nothing is written), and for bridges the bus numbers, the
 *     I/O / memory / prefetchable windows and the bridge control register;
 *   - the full 256 bytes of the LPC bridge (00:1F.0), of every PCI-to-PCI
 *     bridge, and of every function behind a bridge (the cards);
 *   - the PCI IRQ routing table ($PIR) in F000:0000-FFFF, decoded, with its
 *     checksum and the checks Windows 98's PCI.VXD makes;
 *   - the same table as the PCI BIOS returns it (INT 1Ah B10Eh, "Get PCI
 *     Interrupt Routing Options", Windows 98's "Real Mode PCIBIOS 2.1 call").
 * Nothing is written to any device. Open Watcom, 16-bit DOS (build.sh).
 */
#include <stdio.h>
#include <string.h>
#include <conio.h>
#include <dos.h>
#include <i86.h>

#include "pciio.h"

static u32 cfg_rd(int bus, int dev, int fn, int reg)
{
    out32(0xCF8, 0x80000000UL | ((u32)bus << 16) | ((u32)dev << 11) |
                 ((u32)fn << 8) | (u32)(reg & 0xFC));
    return in32(0xCFC);
}

static u8 cfg_rd8(int bus, int dev, int fn, int reg)
{
    return (u8)(cfg_rd(bus, dev, fn, reg) >> ((reg & 3) * 8));
}

static void dump256(int bus, int dev, int fn)
{
    int r, i;
    for (r = 0; r < 256; r += 16) {
        printf("    %02x:", r);
        for (i = 0; i < 16; i += 4)
            printf(" %08lx", cfg_rd(bus, dev, fn, r + i));
        printf("\n");
    }
}

static void bars(int bus, int dev, int fn, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        u32 v = cfg_rd(bus, dev, fn, 0x10 + 4 * i);
        if (!v) { printf("  %02x:%02x.%x BAR%d 00000000 (unset or unused)\n", bus, dev, fn, i); continue; }
        if (v & 1)
            printf("  %02x:%02x.%x BAR%d %08lx I/O at %04lx%s\n", bus, dev, fn, i, v, v & 0xFFFCUL,
                   (v & 0xFFFCUL) < 0x100 ? "  <-- in the legacy system range" : "");
        else
            printf("  %02x:%02x.%x BAR%d %08lx memory at %08lx%s%s\n", bus, dev, fn, i, v, v & 0xFFFFFFF0UL,
                   (v & 6) == 4 ? " (64-bit, next BAR is the high half)" : "",
                   v & 8 ? " prefetchable" : "");
        if (!(v & 1) && (v & 6) == 4) i++;
    }
}

static void bridge(int bus, int dev, int fn)
{
    u32 b18 = cfg_rd(bus, dev, fn, 0x18);
    u32 b1c = cfg_rd(bus, dev, fn, 0x1C);
    u32 b20 = cfg_rd(bus, dev, fn, 0x20);
    u32 b24 = cfg_rd(bus, dev, fn, 0x24);
    u32 b30 = cfg_rd(bus, dev, fn, 0x30);
    u32 b3c = cfg_rd(bus, dev, fn, 0x3C);
    u32 iob = ((b1c & 0xF0UL) << 8) | ((b30 & 0xFFFFUL) << 16);
    u32 iol = (b1c & 0xF000UL) | 0xFFFUL | ((b30 >> 16) << 16);
    u32 mb = (b20 & 0xFFF0UL) << 16, ml = (b20 & 0xFFF00000UL) | 0xFFFFFUL;
    u32 pb = (b24 & 0xFFF0UL) << 16, pl = (b24 & 0xFFF00000UL) | 0xFFFFFUL;
    u16 bc = (u16)(b3c >> 16);
    printf("  %02x:%02x.%x buses: primary %02lx secondary %02lx subordinate %02lx\n", bus, dev, fn,
           b18 & 0xFF, (b18 >> 8) & 0xFF, (b18 >> 16) & 0xFF);
    if (iob > iol) printf("  %02x:%02x.%x I/O window: closed (base %05lx > limit %05lx)\n", bus, dev, fn, iob, iol);
    else           printf("  %02x:%02x.%x I/O window: %05lx-%05lx\n", bus, dev, fn, iob, iol);
    if (mb > ml)   printf("  %02x:%02x.%x memory window: closed\n", bus, dev, fn);
    else           printf("  %02x:%02x.%x memory window: %08lx-%08lx\n", bus, dev, fn, mb, ml);
    if (pb > pl)   printf("  %02x:%02x.%x prefetchable window: closed\n", bus, dev, fn);
    else           printf("  %02x:%02x.%x prefetchable window: %08lx-%08lx (upper %08lx/%08lx)\n", bus, dev, fn,
                          pb, pl, cfg_rd(bus, dev, fn, 0x28), cfg_rd(bus, dev, fn, 0x2C));
    printf("  %02x:%02x.%x bridge control %04x:%s%s%s%s\n", bus, dev, fn, bc,
           bc & 0x04 ? " ISA-enable" : "", bc & 0x08 ? " VGA-enable" : "",
           bc & 0x02 ? " SERR" : "", bc & 0x01 ? " parity" : "");
}

/* $PIR (Microsoft's PCI IRQ Routing Table Specification 1.0) */
static void pir_entries(u8 far *e, int n)
{
    int i, k;
    for (i = 0; i < n; i++, e += 16) {
        printf("    bus %02x dev %02x slot %2u:", e[0], e[1] >> 3, e[14]);
        for (k = 0; k < 4; k++) {
            u8 link = e[2 + 3 * k];
            u16 map = *(u16 far *)(e + 3 + 3 * k);
            printf("  INT%c link %02x irqs %04x", 'A' + k, link, map);
        }
        printf("\n");
    }
}

static void pir_scan(void)
{
    u16 off;
    int found = 0;
    for (off = 0; ; off += 16) {
        u8 far *p = (u8 far *)MK_FP(0xF000, off);
        if (p[0] == '$' && p[1] == 'P' && p[2] == 'I' && p[3] == 'R') {
            u16 ver = *(u16 far *)(p + 4), size = *(u16 far *)(p + 6);
            u8 sum = 0;
            u16 i;
            int n = size >= 32 ? (size - 32) / 16 : 0;
            for (i = 0; i < size; i++) sum += p[i];
            found = 1;
            printf("$PIR at F000:%04x: version %04x, size %u (%d entries%s), checksum %s\n",
                   off, ver, size, n, (size - 32) % 16 ? ", size not 32+16n" : "",
                   sum ? "BAD" : "ok");
            printf("    router %02x:%02x.%x, exclusive PCI IRQs %04x, compatible router %04x:%04x, miniport %08lx\n",
                   p[8], p[9] >> 3, p[9] & 7, *(u16 far *)(p + 10),
                   *(u16 far *)(p + 12), *(u16 far *)(p + 14), *(u32 far *)(p + 16));
            pir_entries(p + 32, n);
        }
        if (off == 0xFFF0) break;
    }
    if (!found) printf("$PIR: not found in F000:0000-FFFF\n");
}

/* INT 1Ah B10Eh: the PCI BIOS's routing options */
static u8 rbuf[2048];
static struct { u16 size; void far *data; } ropt;

static void pir_bios(void)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    ropt.size = sizeof rbuf;
    ropt.data = (void far *)rbuf;
    r.x.ax = 0xB10E;
    r.x.bx = 0;
    r.x.di = FP_OFF((void far *)&ropt);
    s.es = FP_SEG((void far *)&ropt);
    s.ds = 0xF000;
    int86x(0x1A, &r, &r, &s);
    if (r.h.ah != 0) {
        printf("INT 1Ah B10Eh: error %02x (needed %u bytes)\n", r.h.ah, ropt.size);
        return;
    }
    printf("INT 1Ah B10Eh: %u bytes, %u entries, exclusive PCI IRQs %04x\n",
           ropt.size, ropt.size / 16, r.x.bx);
    pir_entries((u8 far *)rbuf, ropt.size / 16);
}

int main(void)
{
    int bus, dev, fn;
    union REGS r;

    r.x.ax = 0xB101;                 /* PCI BIOS present? */
    int86(0x1A, &r, &r);
    printf("pcidump: PCI BIOS %s, version %x.%02x, last bus %u, mechanism bits %02x\n",
           r.x.cflag || r.x.dx != 0x4350 ? "not found" : "present",
           r.h.bh, r.h.bl, r.h.cl, r.h.al);

    for (bus = 0; bus < 256; bus++)
        for (dev = 0; dev < 32; dev++)
            for (fn = 0; fn < 8; fn++) {
                u32 id = cfg_rd(bus, dev, fn, 0);
                u32 cc, hd, cs, il;
                int type;
                if ((id & 0xFFFF) == 0xFFFF || (id & 0xFFFF) == 0) {
                    if (fn == 0) break;
                    continue;
                }
                cc = cfg_rd(bus, dev, fn, 8);
                hd = cfg_rd(bus, dev, fn, 0x0C);
                cs = cfg_rd(bus, dev, fn, 4);
                il = cfg_rd(bus, dev, fn, 0x3C);
                type = (int)((hd >> 16) & 0x7F);
                printf("%02x:%02x.%x %04lx:%04lx class %06lx rev %02lx hdr %02lx cmd %04lx sts %04lx irq line %lu pin %lu",
                       bus, dev, fn, id & 0xFFFF, id >> 16, cc >> 8, cc & 0xFF,
                       (hd >> 16) & 0xFF, cs & 0xFFFF, cs >> 16, il & 0xFF, (il >> 8) & 0xFF);
                if (type == 0) printf(" subsys %08lx", cfg_rd(bus, dev, fn, 0x2C));
                printf("\n");
                if (type == 0) bars(bus, dev, fn, 6);
                else if (type == 1) { bars(bus, dev, fn, 2); bridge(bus, dev, fn); }
                if (type == 1 || bus != 0 || (dev == 0x1F && fn == 0)) dump256(bus, dev, fn);
                if (fn == 0 && !(hd & 0x800000UL)) break;   /* single-function */
            }

    if (cfg_rd8(0, 0x1F, 0, 0) != 0xFF) {
        int i;
        printf("LPC 00:1F.0 PIRQ routing (0x60-63 A-D, 0x68-6B E-H; bit 7 = not routed to the PIC):");
        for (i = 0; i < 8; i++) {
            u8 v = cfg_rd8(0, 0x1F, 0, (i < 4 ? 0x60 : 0x64) + i);
            printf(" %c=%02x", 'A' + i, v);
        }
        printf("\n");
    }
    pir_scan();
    pir_bios();
    printf("pcidump: done\n");
    return 0;
}
