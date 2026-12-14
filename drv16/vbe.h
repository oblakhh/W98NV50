/* SPDX-License-Identifier: MIT */
/*
 * vbe.h - VESA BIOS Extensions from nv50.drv: INT 10h through DPMI's
 * "simulate real-mode interrupt" (INT 31h AX=0300h) with a DOS-memory
 * buffer, as docs/architecture.md section 4.1 says (VBEMP does the same).
 *
 * Offsets in the VBE info and mode info blocks are those of the VBE 3.0
 * specification (VESA, 1998).
 */
#ifndef NV50_DRV16_VBE_H
#define NV50_DRV16_VBE_H

#include <windows.h>

#define VBE_MAX_MODES 64

struct vbe_mode {
    WORD  number;           /* VBE mode number (without the LFB bit) */
    WORD  width, height;
    WORD  bpp;              /* 8, 15, 16, 24, 32 */
    WORD  pitch;            /* bytes per scanline in linear mode */
    DWORD lfb_phys;         /* PhysBasePtr */
};

struct vbe_state {
    WORD  version;          /* BCD, 0x0300 = 3.0 */
    DWORD total_memory;     /* bytes (TotalMemory * 64 KiB) */
    WORD  count;
    struct vbe_mode modes[VBE_MAX_MODES];
};

/* 4F00 + 4F01 for every listed mode; keeps linear-framebuffer graphics
 * modes in packed-pixel (8 bpp) or direct-colour (15/16/24/32 bpp) memory
 * models. Returns 0 on success. */
int  vbe_init(struct vbe_state *vs);

/* The mode for width x height x bpp, or NULL. */
const struct vbe_mode *vbe_find(const struct vbe_state *vs, WORD width, WORD height, WORD bpp);

/* 4F02 with the linear-framebuffer bit; keep_memory skips the BIOS clear.
 * Returns the VBE status (0x004F on success). */
WORD vbe_set_mode(WORD number, BOOL keep_memory);

/* INT 10h AX=0003h: 80x25 text, what Windows expects to find on exit. */
void vbe_text_mode(void);
/* 4F06 BL=0: logical scanline length in pixels for the current mode;
 * returns the bytes per scanline the BIOS set, 0 on failure. */
WORD vbe_set_scanline(WORD pixels);
WORD vbe_display_start(WORD bl, WORD FAR *x, WORD FAR *y);   /* 4F07; returns AX */

/* 4F09: count palette entries from first, entries as B, G, R, 0 bytes in
 * 6-bit DAC format unless the DAC was switched to 8 bits. VBE status. */
WORD vbe_set_palette(WORD first, WORD count, const RGBQUAD FAR *entries);

#ifdef VBE_DDC
/* 4F15h: BL=0 capabilities (BX), BL=1 EDID block (128 bytes); returns AX */
WORD vbe_ddc(WORD bl, WORD block, WORD FAR *caps, BYTE FAR *out);
#endif

#endif
