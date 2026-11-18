/* SPDX-License-Identifier: MIT */
/* pciio.h - 32-bit port I/O from 16-bit Open Watcom code, for the DOS PCI tools. */
#ifndef PCIIO_H
#define PCIIO_H
typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned long  u32;

/* the library's inpd/outpd exist for 32-bit targets only */
u32 in32(u16 port);
#pragma aux in32 = \
    ".386" \
    "in eax, dx" \
    "mov edx, eax" \
    "shr edx, 16" \
    __parm [__dx] __value [__dx __ax] __modify [__ax __dx];
void out32(u16 port, u32 val);
#pragma aux out32 = \
    ".386" \
    "shl ecx, 16" \
    "mov cx, bx" \
    "mov eax, ecx" \
    "out dx, eax" \
    __parm [__dx] [__cx __bx] __modify [__ax __cx];

#endif
