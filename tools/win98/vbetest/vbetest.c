/* SPDX-License-Identifier: MIT */
/*
 * vbetest.c - drv16/vbe.c's mode enumeration from a Win16 app, i.e. the
 * same 16-bit protected-mode context nv50.drv runs in: INT 10h 4F00/4F01
 * through DPMI 0300h with a GlobalDosAlloc buffer. Lists the modes where
 * nv50.drv logs (common/tlog16.h: port 0xE9 in the VM,
 * $VM_DIR/debugcon.log; the VxD's ring on a PC); sets none. Then the
 * VBE/DDC read the VBIOS offers (4F15h): its capabilities and EDID block
 * 0 as the VBIOS reads it now (header, maker, product, checksum, the
 * descriptors' names and the preferred timing), so a list that changed
 * can be set against what the VBIOS sees on the DDC lines.
 *
 *   vbetest          the list, then the DDC read
 *   vbetest list     the list only
 *   vbetest ddc      the DDC read only
 */
#include <windows.h>
#include <conio.h>
#include "vbe.h"
#include "../common/tlog16.h"

static void say(const char *s)
{
    tlog16_line(s);                     /* port 0xE9 or the VxD's ring (common/tlog16.h) */
}

static char buf[160];

static void ddc(void)
{
    static BYTE e[128];
    static const BYTE hdr[8] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    WORD caps = 0, ax, i, d;
    BYTE sum = 0;
    BOOL head = TRUE;
    ax = vbe_ddc(0, 0, &caps, NULL);
    /* Win16 wsprintf: %s takes a far pointer, %u a WORD */
    wsprintf(buf, "vbetest: ddc: 4F15h BL=0 -> AX %04x, BX %04x (DDC1 %s, DDC2 %s, %u s a block)\n", ax, caps,
             (LPSTR)((caps & 1) ? "yes" : "no"), (LPSTR)((caps & 2) ? "yes" : "no"), (WORD)((caps >> 8) & 0xFF));
    say(buf);
    ax = vbe_ddc(1, 0, NULL, e);
    for (i = 0; i < 128; i++) sum = (BYTE)(sum + e[i]);
    for (i = 0; i < 8; i++) if (e[i] != hdr[i]) head = FALSE;
    wsprintf(buf, "vbetest: ddc: 4F15h BL=1 block 0 -> AX %04x: header %s, checksum %s, EDID %u.%u, maker %c%c%c "
             "product %04x, input %02x\n", ax, (LPSTR)(head ? "ok" : "BAD"), (LPSTR)(sum ? "BAD" : "ok"), (WORD)e[18],
             (WORD)e[19], (WORD)('@' + ((e[8] >> 2) & 0x1F)), (WORD)('@' + (((e[8] & 3) << 3) | (e[9] >> 5))),
             (WORD)('@' + (e[9] & 0x1F)), (WORD)(e[10] | (e[11] << 8)), (WORD)e[20]);
    say(buf);
    wsprintf(buf, "vbetest: ddc: bytes 0-15 %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
             e[0], e[1], e[2], e[3], e[4], e[5], e[6], e[7], e[8], e[9], e[10], e[11], e[12], e[13], e[14], e[15]);
    say(buf);
    if (!head || sum) return;
    for (d = 54; d < 126; d += 18) {
        if (e[d] || e[d + 1]) {
            WORD clk = e[d] | (e[d + 1] << 8);
            WORD ha = e[d + 2] | ((e[d + 4] & 0xF0) << 4), va = e[d + 5] | ((e[d + 7] & 0xF0) << 4);
            wsprintf(buf, "vbetest: ddc: timing %ux%u at %u0 kHz\n", ha, va, clk);
            say(buf);
        } else if (e[d + 3] == 0xFC || e[d + 3] == 0xFF || e[d + 3] == 0xFE) {
            char s[14];
            for (i = 0; i < 13 && e[d + 5 + i] != 0x0A; i++) s[i] = (char)e[d + 5 + i];
            s[i] = 0;
            wsprintf(buf, "vbetest: ddc: descriptor %02x \"%s\"\n", e[d + 3], (LPSTR)s);
            say(buf);
        } else if (e[d + 3] == 0xFD) {
            wsprintf(buf, "vbetest: ddc: range %u-%u Hz, %u-%u kHz, %u0 MHz\n", e[d + 5], e[d + 6], e[d + 7], e[d + 8],
                     e[d + 9]);
            say(buf);
        }
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static struct vbe_state vs;
    WORD i;
    BOOL list = TRUE, dd = TRUE;
    (void)inst; (void)prev; (void)show;
    if (cmd && cmd[0] == 'l') dd = FALSE;
    if (cmd && cmd[0] == 'd') list = FALSE;
    if (vbe_init(&vs)) {
        say("vbetest: vbe_init failed\n");
        if (dd) ddc();
        say("vbetest: done\n");
        return 1;
    }
    if (list) {
        wsprintf(buf, "vbetest: VBE %x.%02x, %lu KiB, %u LFB modes\n", vs.version >> 8, vs.version & 0xFF,
                 vs.total_memory >> 10, vs.count);
        say(buf);
        for (i = 0; i < vs.count; i++) {
            const struct vbe_mode *m = &vs.modes[i];
            wsprintf(buf, "vbetest: %03x %ux%ux%u pitch %u lfb %08lx\n", m->number, m->width, m->height, m->bpp,
                     m->pitch, m->lfb_phys);
            say(buf);
        }
    }
    if (dd) ddc();
    say("vbetest: done\n");
    return 0;
}
