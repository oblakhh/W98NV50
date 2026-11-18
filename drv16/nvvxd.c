/* SPDX-License-Identifier: MIT */
/*
 * nvvxd.c - see nvvxd.h. The inline assembly addresses statics only
 * (docs/toolchain.md "16-bit inline assembly").
 */
#include "nvvxd.h"
#include <i86.h>

static DWORD entry;
WORD nvvxd_busy;                    /* inside nvvxd_call (dbgprint.c's ring path waits) */
static WORD e_sel, e_off;
static DWORD a_code, a_in, a_out, a_ret;

BOOL nvvxd_connect(void)
{
    if (entry) return TRUE;
    e_sel = e_off = 0;
    _asm {
        push    es
        push    di
        push    bx
        xor     di, di
        mov     es, di
        mov     ax, 1684h
        mov     bx, 4E35h
        int     2Fh
        mov     e_off, di
        mov     e_sel, es
        pop     bx
        pop     di
        pop     es
    }
    entry = ((DWORD)e_sel << 16) | e_off;
    return entry != 0;
}

DWORD nvvxd_call(DWORD code, void FAR *in, void FAR *out)
{
    if (!entry) return 0xFFFFFFFFul;
    nvvxd_busy++;
    a_code = code;
    a_in = in ? ((DWORD)FP_SEG(in) << 16) | FP_OFF(in) : 0;
    a_out = out ? ((DWORD)FP_SEG(out) << 16) | FP_OFF(out) : 0;
    _asm {
        push    eax
        push    ecx
        push    edx
        mov     eax, a_code
        mov     ecx, a_in
        mov     edx, a_out
        call    dword ptr [entry]
        mov     a_ret, eax
        pop     edx
        pop     ecx
        pop     eax
    }
    nvvxd_busy--;
    return a_ret;
}
