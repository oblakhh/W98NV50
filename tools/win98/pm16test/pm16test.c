/*
 * pm16test.c - D0 test (drv16/README.md): a 16-bit protected-mode caller
 * reaches nv50core.vxd the way nv50.drv will (api.h "16-bit callers"):
 * INT 2Fh AX=1684h BX=NV50CORE_VXD_ID for the entry point, then GET_INFO
 * and REG_PEEK(PMC_BOOT_0) with 16:16 pointers.
 *
 * The VxD must be loaded first: run "start /m nvinfo /hold" (keeps it
 * loaded for 60 s), then this. Win16 app (Open Watcom); results
 * where nv50.drv logs (common/tlog16.h: port 0xE9 in the VM,
 * ~/win98/debugcon.log; the VxD's ring on a PC) and a message box.
 */
#include <windows.h>
#include <conio.h>
#include <i86.h>
#include <string.h>
#include "nv50core/api.h"
#include "../common/tlog16.h"

static void say(const char *s)
{
    tlog16_line(s);                     /* port 0xE9 or the VxD's ring (common/tlog16.h) */
}

static u32 entry;               /* 16:16 API entry, 0 if the VxD is not loaded */

static u16 e_sel, e_off;        /* not "seg"/"off": SEG is an assembler operator */

static void get_entry(void)
{
    _asm {
        push    es
        push    di
        xor     di, di
        mov     es, di
        mov     ax, 1684h
        mov     bx, 4E35h
        int     2Fh
        mov     e_off, di
        mov     e_sel, es
        pop     di
        pop     es
    }
    entry = ((u32)e_sel << 16) | e_off;
}

/* EAX = code, ECX = in, EDX = out; returns EAX (0 or Win32 error). The
 * asm operands are statics: Watcom's 16-bit register convention passes
 * the parameters in registers, which inline assembly cannot address. */
static u32 a_code, a_in, a_out, a_ret;

static u32 call_vxd(u32 ioc, void far *in, void far *out)
{
    a_code = ioc;
    a_in = in ? ((u32)FP_SEG(in) << 16) | FP_OFF(in) : 0;
    a_out = out ? ((u32)FP_SEG(out) << 16) | FP_OFF(out) : 0;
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
    return a_ret;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static struct nv50_info info;
    static struct nv50_reg_in rin;
    static struct nv50_reg_out rout;
    static char buf[256];
    u32 e1, e2;
    (void)inst; (void)prev; (void)cmd; (void)show;

    get_entry();
    if (!entry) {
        say("pm16test: no API entry for VxD id 4E35 (load it with \"nvinfo /hold\" first)\n");
        MessageBox(NULL, "nv50core.vxd not loaded", "pm16test", MB_OK);
        return 1;
    }
    memset(&info, 0, sizeof info);
    e1 = call_vxd(NV50_IOCTL_GET_INFO, NULL, &info);
    rin.offset = 0;
    rin.value = 0;
    rout.value = 0;
    e2 = call_vxd(NV50_IOCTL_REG_PEEK, &rin, &rout);
    wsprintf(buf, "pm16test: entry %04x:%04x; GET_INFO %lu: api %lu chipset NV%lx boot0 %08lx VRAM %lu MB "
             "BAR1 %08lx; REG_PEEK(0) %lu: %08lx\n", (unsigned)(entry >> 16), (unsigned)entry, e1,
             info.api_version, info.chipset, info.boot0, (u32)(info.vram_size >> 20), info.bar1_lin, e2, rout.value);
    say(buf);
    MessageBox(NULL, buf, "pm16test", MB_OK);
    return e1 || e2 || info.api_version != NV50CORE_API_VERSION;
}
