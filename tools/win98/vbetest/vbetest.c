/* SPDX-License-Identifier: MIT */
/*
 * vbetest.c - drv16/vbe.c's mode enumeration from a Win16 app, i.e. the
 * same 16-bit protected-mode context nv50.drv runs in: INT 10h 4F00/4F01
 * through DPMI 0300h with a GlobalDosAlloc buffer. Lists the modes where
 * nv50.drv logs (common/tlog16.h: port 0xE9 in the VM,
 * $VM_DIR/debugcon.log; the VxD's ring on a PC); sets none.
 */
#include <windows.h>
#include <conio.h>
#include "vbe.h"
#include "../common/tlog16.h"

static void say(const char *s)
{
    tlog16_line(s);                     /* port 0xE9 or the VxD's ring (common/tlog16.h) */
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static struct vbe_state vs;
    static char buf[128];
    WORD i;
    (void)inst; (void)prev; (void)cmd; (void)show;
    if (vbe_init(&vs)) {
        say("vbetest: vbe_init failed\n");
        return 1;
    }
    wsprintf(buf, "vbetest: VBE %x.%02x, %lu KiB, %u LFB modes\n", vs.version >> 8, vs.version & 0xFF,
             vs.total_memory >> 10, vs.count);
    say(buf);
    for (i = 0; i < vs.count; i++) {
        const struct vbe_mode *m = &vs.modes[i];
        wsprintf(buf, "vbetest: %03x %ux%ux%u pitch %u lfb %08lx\n", m->number, m->width, m->height, m->bpp,
                 m->pitch, m->lfb_phys);
        say(buf);
    }
    return 0;
}
