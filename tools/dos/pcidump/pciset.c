/* SPDX-License-Identifier: MIT */
/*
 * pciset.c - write PCI configuration registers from DOS, like Linux's setpci.
 *
 *   PCISET BB:DD.F REG.W VALUE [REG.W VALUE ...] [BB:DD.F ...]
 *
 * REG is hex; .B, .W or .L the width (byte, word, dword; REG aligned to
 * it); VALUE hex. Each write prints the register before and after. Example,
 * the bare-metal PC's PCI slot bridge (00:1E.0) given an I/O window
 * B000-BFFF and a memory window FBC00000-FBCFFFFF:
 *   PCISET 00:1E.0 1C.W B0B0 20.L FBC0FBC0
 * Byte and word writes touch only their bytes (the status registers next to
 * the windows are write-one-to-clear). Open Watcom, 16-bit DOS (build.sh).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include "pciio.h"

static u32 addr(int bus, int dev, int fn, int reg)
{
    return 0x80000000UL | ((u32)bus << 16) | ((u32)dev << 11) | ((u32)fn << 8) | (u32)(reg & 0xFC);
}

static u32 rd(int bus, int dev, int fn, int reg, int w)
{
    u32 v;
    out32(0xCF8, addr(bus, dev, fn, reg));
    v = in32(0xCFC) >> ((reg & 3) * 8);
    return w == 4 ? v : w == 2 ? (v & 0xFFFF) : (v & 0xFF);
}

static void wr(int bus, int dev, int fn, int reg, int w, u32 v)
{
    out32(0xCF8, addr(bus, dev, fn, reg));
    if (w == 4)      out32(0xCFC, v);
    else if (w == 2) outpw(0xCFC + (reg & 2), (unsigned)v);
    else             outp(0xCFC + (reg & 3), (unsigned)v);
}

int main(int argc, char **argv)
{
    int i, bus = -1, dev = 0, fn = 0, errs = 0;
    for (i = 1; i < argc; i++) {
        unsigned b, d, f;
        if (sscanf(argv[i], "%x:%x.%x", &b, &d, &f) == 3 && strchr(argv[i], ':')) {
            if (b > 255 || d > 31 || f > 7) { printf("pciset: bad address %s\n", argv[i]); return 2; }
            bus = (int)b; dev = (int)d; fn = (int)f;
            if ((rd(bus, dev, fn, 0, 2)) == 0xFFFF) {
                printf("pciset: no device at %s\n", argv[i]); return 1;
            }
            continue;
        }
        {
            char *dot = strchr(argv[i], '.');
            int w;
            unsigned long reg, val;
            if (bus < 0 || !dot || i + 1 >= argc) {
                printf("usage: PCISET BB:DD.F REG.W VALUE [REG.W VALUE ...] (W = B, W or L)\n");
                return 2;
            }
            w = (dot[1] == 'L' || dot[1] == 'l') ? 4 : (dot[1] == 'W' || dot[1] == 'w') ? 2 : 1;
            reg = strtoul(argv[i], NULL, 16);
            val = strtoul(argv[++i], NULL, 16);
            if (reg > 0xFF || (reg & (w - 1))) { printf("pciset: register %lx not aligned to %d\n", reg, w); return 2; }
            {
                u32 before = rd(bus, dev, fn, (int)reg, w), after;
                wr(bus, dev, fn, (int)reg, w, val);
                after = rd(bus, dev, fn, (int)reg, w);
                printf("%02x:%02x.%x %02lx.%c: %0*lx -> %0*lx%s\n", bus, dev, fn, reg,
                       w == 4 ? 'L' : w == 2 ? 'W' : 'B', w * 2, before, w * 2, after,
                       after == (val & (w == 4 ? 0xFFFFFFFFUL : w == 2 ? 0xFFFFUL : 0xFFUL)) ? "" : "  (read back differs)");
                if (after != (val & (w == 4 ? 0xFFFFFFFFUL : w == 2 ? 0xFFFFUL : 0xFFUL))) errs++;
            }
        }
    }
    if (bus < 0) { printf("usage: PCISET BB:DD.F REG.W VALUE [REG.W VALUE ...] (W = B, W or L)\n"); return 2; }
    return errs ? 1 : 0;
}
