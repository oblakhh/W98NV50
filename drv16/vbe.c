/* SPDX-License-Identifier: MIT */
/*
 * vbe.c - see vbe.h.
 *
 * One 1 KiB DOS-memory buffer (GlobalDosAlloc) serves every call: the
 * 4F00 info block at 0, 4F01 mode info at 512, palette entries at 0.
 * Variables the inline assembly touches are statics: Watcom's 16-bit
 * register convention keeps parameters in registers, which _asm cannot
 * name (docs/toolchain.md "16-bit inline assembly").
 */
#include "vbe.h"
#include <string.h>

/* DPMI 0.9 real-mode call structure (INT 31h AX=0300h). */
#pragma pack(push, 1)
struct rmcs {
    DWORD edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    WORD  flags, es, ds, fs, gs, ip, cs, sp, ss;
};
#pragma pack(pop)
typedef char vbe_rmcs_size_check[sizeof(struct rmcs) == 0x32 ? 1 : -1];

static struct rmcs rm;
static WORD rm_int, dpmi_err, seg_arg, sel_ret;
static WORD dos_seg, dos_sel;

static int simulate_int(BYTE intno)
{
    rm_int = intno;
    rm.flags = 0;
    rm.sp = 0;              /* 0:0 = the DPMI host supplies a real-mode stack */
    rm.ss = 0;
    _asm {
        push    es
        push    di
        push    bx
        push    cx
        mov     ax, ds
        mov     es, ax
        mov     di, offset rm
        mov     bx, rm_int
        xor     cx, cx
        mov     ax, 0300h
        int     31h
        sbb     ax, ax
        mov     dpmi_err, ax
        pop     cx
        pop     bx
        pop     di
        pop     es
    }
    return dpmi_err ? -1 : 0;
}

/* DPMI 0002h: a selector for a real-mode segment (cannot be freed). */
static WORD seg_to_sel(WORD seg)
{
    seg_arg = seg;
    sel_ret = 0;
    _asm {
        push    bx
        mov     bx, seg_arg
        mov     ax, 0002h
        int     31h
        jc      failed
        mov     sel_ret, ax
    failed:
        pop     bx
    }
    return sel_ret;
}

static int vbe_call(WORD ax, WORD bx, WORD cx, WORD dx, WORD di)
{
    _fmemset(&rm, 0, sizeof rm);
    rm.eax = ax;
    rm.ebx = bx;
    rm.ecx = cx;
    rm.edx = dx;
    rm.es = dos_seg;
    rm.edi = di;
    if (simulate_int(0x10)) return -1;
    return (WORD)rm.eax == 0x004F ? 0 : -1;
}

static BYTE FAR *dos_buf(void)
{
    return (BYTE FAR *)MAKELP(dos_sel, 0);
}

#define B8(p, o)  (*(BYTE FAR *)((p) + (o)))
#define W16(p, o) (*(WORD FAR *)((p) + (o)))
#define D32(p, o) (*(DWORD FAR *)((p) + (o)))

int vbe_init(struct vbe_state *vs)
{
    static WORD list[128];
    BYTE FAR *buf;
    DWORD vmp;
    WORD FAR *src;
    WORD n = 0, i;

    _fmemset(vs, 0, sizeof *vs);
    if (!dos_sel) {
        DWORD d = GlobalDosAlloc(1024);
        if (!d) return -1;
        dos_seg = HIWORD(d);
        dos_sel = LOWORD(d);
    }
    buf = dos_buf();
    _fmemset(buf, 0, 1024);
    _fmemcpy(buf, "VBE2", 4);                  /* ask for the VBE 2.0+ block */
    if (vbe_call(0x4F00, 0, 0, 0, 0) || _fmemcmp(buf, "VESA", 4)) return -1;
    vs->version = W16(buf, 0x04);
    vs->total_memory = (DWORD)W16(buf, 0x12) << 16;

    /* VideoModePtr (seg:off at 0x0E); copy the list before 4F01 reuses buf */
    vmp = D32(buf, 0x0E);
    if (HIWORD(vmp) == dos_seg && LOWORD(vmp) < 1024) {
        src = (WORD FAR *)(buf + LOWORD(vmp));
    } else {
        WORD sel = seg_to_sel(HIWORD(vmp));
        if (!sel) return -1;
        src = (WORD FAR *)MAKELP(sel, LOWORD(vmp));
    }
    while (n < sizeof list / sizeof list[0] && src[n] != 0xFFFF) {
        list[n] = src[n];
        n++;
    }

    for (i = 0; i < n && vs->count < VBE_MAX_MODES; i++) {
        BYTE FAR *mi = buf + 512;
        WORD attr, model, bpp;
        struct vbe_mode *m;
        _fmemset(mi, 0, 256);
        if (vbe_call(0x4F01, 0, list[i], 0, 512)) continue;
        attr = W16(mi, 0x00);
        model = B8(mi, 0x1B);
        bpp = B8(mi, 0x19);
        if ((attr & 0x0091) != 0x0091) continue;          /* supported, graphics, LFB */
        if (!((model == 4 && bpp == 8) || (model == 6 && bpp >= 15))) continue;
        if (bpp == 16 && B8(mi, 0x1F) + B8(mi, 0x21) + B8(mi, 0x23) == 15) bpp = 15;
        m = &vs->modes[vs->count++];
        m->number = list[i] & 0x01FF;
        m->width = W16(mi, 0x12);
        m->height = W16(mi, 0x14);
        m->bpp = bpp;
        m->pitch = vs->version >= 0x0300 && W16(mi, 0x32) ? W16(mi, 0x32) : W16(mi, 0x10);
        m->lfb_phys = D32(mi, 0x28);
    }
    return vs->count ? 0 : -1;
}

const struct vbe_mode *vbe_find(const struct vbe_state *vs, WORD width, WORD height, WORD bpp)
{
    WORD i;
    for (i = 0; i < vs->count; i++)
        if (vs->modes[i].width == width && vs->modes[i].height == height && vs->modes[i].bpp == bpp)
            return &vs->modes[i];
    return NULL;
}

WORD vbe_set_mode(WORD number, BOOL keep_memory)
{
    vbe_call(0x4F02, number | 0x4000 | (keep_memory ? 0x8000 : 0), 0, 0, 0);
    return (WORD)rm.eax;
}

WORD vbe_set_scanline(WORD pixels)
{
    if (vbe_call(0x4F06, 0x0000, pixels, 0, 0)) return 0;
    return (WORD)rm.ebx;
}

/* VBE 4F07, display start: bl 0x00 set, 0x80 set during vertical retrace,
 * 0x01 get (returned in *x, *y). Returns AX (0x004F = done). */
WORD vbe_display_start(WORD bl, WORD FAR *x, WORD FAR *y)
{
    vbe_call(0x4F07, bl, *x, *y, 0);
    if (bl == 0x01 && (WORD)rm.eax == 0x004F) {
        *x = (WORD)rm.ecx;
        *y = (WORD)rm.edx;
    }
    return (WORD)rm.eax;
}

void vbe_text_mode(void)
{
    _fmemset(&rm, 0, sizeof rm);
    rm.eax = 0x0003;
    simulate_int(0x10);
}

#ifdef VBE_DDC
/* 4F15h (VBE/DDC 1.0): BL=0 the capabilities (BX into *caps), BL=1 EDID
 * block `block` of controller 0 into out (128 bytes). Returns AX. Only
 * the test tools build it (vbetest). */
WORD vbe_ddc(WORD bl, WORD block, WORD FAR *caps, BYTE FAR *out)
{
    BYTE FAR *buf = dos_buf();
    if (!dos_sel) return 0;
    _fmemset(buf, 0, 128);
    vbe_call(0x4F15, bl, 0, block, 0);
    if (caps) *caps = (WORD)rm.ebx;
    if (out && bl == 1) _fmemcpy(out, buf, 128);
    return (WORD)rm.eax;
}
#endif

WORD vbe_set_palette(WORD first, WORD count, const RGBQUAD FAR *entries)
{
    BYTE FAR *buf = dos_buf();
    WORD i;
    if (!dos_sel || count > 256) return 0;
    for (i = 0; i < count; i++) {               /* 4F09 order is B, G, R, pad: RGBQUAD's */
        buf[i * 4 + 0] = entries[i].rgbBlue >> 2;
        buf[i * 4 + 1] = entries[i].rgbGreen >> 2;
        buf[i * 4 + 2] = entries[i].rgbRed >> 2;
        buf[i * 4 + 3] = 0;
    }
    vbe_call(0x4F09, 0x0000, count, first, 0);
    return (WORD)rm.eax;
}
