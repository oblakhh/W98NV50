/* SPDX-License-Identifier: MIT */
/*
 * tlog16.h - common/tlog.h for the Win16 test tools (Open Watcom, small
 * model): their result lines go where nv50.drv's go (api.h "log";
 * drv16/dbgprint.c is the reference).
 *
 * On first use: the VxD's PM API entry (INT 2Fh AX=1684h BX=4E35h, api.h
 * "16-bit callers") and an empty LOG_WRITE through it for the targets,
 * once. Then each line goes to port 0xE9 (NV50_LOGT_PORT), into the
 * VxD's ring with LOG_WRITE (NV50_LOGT_RING; the text's linear address is
 * GetSelectorBase plus the offset), or both. No entry (the VxD not
 * loaded), an older VxD that refuses the code, or no target: the port, as
 * before. Lines are whole lines ending in '\n'; the tools' lines are far
 * below NV50_LOG_WRITE_MAX, longer text is sent in pieces.
 *
 * The asm operands are statics: Watcom's 16-bit register convention
 * passes parameters in registers, which inline assembly cannot address.
 */
#ifndef NVLEGACY_TOOLS_TLOG16_H
#define NVLEGACY_TOOLS_TLOG16_H

#include <windows.h>
#include <conio.h>
#include <i86.h>
#include "nv50core/api.h"

#ifndef ERROR_INVALID_FUNCTION
#define ERROR_INVALID_FUNCTION 1ul      /* winerror.h: not in Win16's headers */
#endif
#ifndef ERROR_NOT_SUPPORTED
#define ERROR_NOT_SUPPORTED 50ul
#endif

static u32 tlog16_entry;                /* 16:16 API entry, 0 none */
static u16 tlog16_sel, tlog16_off;
static u32 tlog16_a_code, tlog16_a_in, tlog16_a_out, tlog16_a_ret;
static u16 tlog16_targets;              /* NV50_LOGT_PORT | NV50_LOGT_RING; 0 until asked */
static struct nv50_log_write_in tlog16_in;
static struct nv50_log_write_out tlog16_out;

static u32 tlog16_write(u32 lin, u32 n)
{
    tlog16_in.text_lin = lin;
    tlog16_in.len = n;
    tlog16_in.flags = 0;
    tlog16_in.reserved = 0;
    tlog16_a_code = NV50_IOCTL_LOG_WRITE;
    tlog16_a_in = ((u32)FP_SEG((void __far *)&tlog16_in) << 16) | FP_OFF((void __far *)&tlog16_in);
    tlog16_a_out = ((u32)FP_SEG((void __far *)&tlog16_out) << 16) | FP_OFF((void __far *)&tlog16_out);
    _asm {
        push    eax
        push    ecx
        push    edx
        mov     eax, tlog16_a_code
        mov     ecx, tlog16_a_in
        mov     edx, tlog16_a_out
        call    dword ptr [tlog16_entry]
        mov     tlog16_a_ret, eax
        pop     edx
        pop     ecx
        pop     eax
    }
    return tlog16_a_ret;
}

static u16 tlog16_route(void)
{
    if (tlog16_targets) return tlog16_targets;
    tlog16_targets = NV50_LOGT_PORT;
    tlog16_sel = tlog16_off = 0;
    _asm {
        push    es
        push    di
        push    bx
        xor     di, di
        mov     es, di
        mov     ax, 1684h
        mov     bx, 4E35h
        int     2Fh
        mov     tlog16_off, di
        mov     tlog16_sel, es
        pop     bx
        pop     di
        pop     es
    }
    tlog16_entry = ((u32)tlog16_sel << 16) | tlog16_off;
    if (tlog16_entry) {
        tlog16_out.targets = 0;
        /* an older VxD refuses the code: the port, as before */
        if (!tlog16_write(0, 0) && (tlog16_out.targets & (NV50_LOGT_PORT | NV50_LOGT_RING)))
            tlog16_targets = (u16)(tlog16_out.targets & (NV50_LOGT_PORT | NV50_LOGT_RING));
    }
    return tlog16_targets;
}

/* A 0-terminated string of whole lines. */
static void tlog16_line(const char *s)
{
    const char __far *f = (const char __far *)s;
    u32 lin, n = 0, k, e;
    u16 t = tlog16_route();
    const char *p;
    for (p = s; *p; p++) n++;
    if (t & NV50_LOGT_PORT)
        for (p = s; *p; p++) outp(0xE9, *p);
    if (!(t & NV50_LOGT_RING)) return;
    lin = GetSelectorBase(FP_SEG(f)) + FP_OFF(f);
    while (n) {
        k = n > NV50_LOG_WRITE_MAX ? NV50_LOG_WRITE_MAX : n;
        e = tlog16_write(lin, k);
        if (e == ERROR_NOT_SUPPORTED || e == ERROR_INVALID_FUNCTION) {
            tlog16_targets = NV50_LOGT_PORT;    /* an older VxD after all */
            if (!(t & NV50_LOGT_PORT))      /* the rest */
                for (p = s + (u16)(lin - (GetSelectorBase(FP_SEG(f)) + FP_OFF(f))); *p; p++) outp(0xE9, *p);
            return;
        }
        lin += k;
        n -= k;
    }
}

#endif
