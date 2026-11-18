/* SPDX-License-Identifier: MIT */
/* test_scanout.c - SCANOUT_BASE / SCANOUT_STATUS in the VBE modes
 * (core/mode_vbe.c) against the fake BAR0: which bytes of the VGA CRTC
 * mirror get written, and what the status reads back. The register
 * meanings are the ones measured on the GTS 250 (hw/nv50_regs_extra.h). */
#include "testcore.h"
#include "hw/nv50_regs_extra.h"

static u8 cr(u32 i)
{
    u32 off = NV_PDISPLAY_VGA_CR(i);
    return (u8)(fake_reg(off & ~3u) >> ((off & 3) * 8));
}

int main(void)
{
    struct nv50_core c;
    struct nv50_scanout_status_out st;
    u32 u;

    memset(&c, 0, sizeof c);
    CHECK(test_bringup(&c, NULL, 2) == NV50_OK);
    CHECK(c.bar1_ident != 0);

    /* CR0E/CR0F (cursor location) share the dword with CR0C/CR0D: kept */
    fake_set_reg(NV_PDISPLAY_VGA_CR(0x0c), 0xa5b60000u);
    fake_set_reg(NV_PDISPLAY_VGA_CR(0x34), 0x11220033u);

    /* 0x2abcd4 bytes = 0xaaf35 units: CR0D 0x35, CR0C 0xaf, CR35 0x0a */
    CHECK(nv50_scanout_base(&c, 0x2abcd4, NV_FALSE) == NV50_OK);
    CHECK_EQ(cr(0x0d), 0x35);
    CHECK_EQ(cr(0x0c), 0xaf);
    CHECK_EQ(cr(0x35), 0x0a);
    CHECK_EQ(cr(0x0e), 0xb6);
    CHECK_EQ(cr(0x0f), 0xa5);
    CHECK_EQ(cr(0x34), 0x33);
    CHECK_EQ(cr(0x36), 0x22);
    CHECK_EQ(cr(0x37), 0x11);
    CHECK(fake_lock_depth() == 0);

    /* refused: unaligned, outside the VBE window, a vblank wait */
    CHECK(nv50_scanout_base(&c, 0x2abcd6, NV_FALSE) == NV50_ERR_INVAL);
    CHECK(nv50_scanout_base(&c, (u32)c.bar1_ident, NV_FALSE) == NV50_ERR_INVAL);
    CHECK(nv50_scanout_base(&c, 0, NV_TRUE) == NV50_ERR_INVAL);
    CHECK_EQ(cr(0x0d), 0x35);

    /* status: head 0 as the VBIOS left it at 1024x768@60 on the card */
    fake_set_reg(NV_PDISPLAY_HEAD_TOTAL(0), 0x03260540u);
    fake_set_reg(NV_PDISPLAY_HEAD_VBLANK_END(0), 0x0021012fu);
    fake_set_reg(NV_PDISPLAY_HEAD_VBLANK_START(0), 0x0321052fu);
    fake_set_reg(NV_PDISPLAY_HEAD_SYNC_END(0), 0x00050087u);
    fake_set_reg(NV_PDISPLAY_HEAD_TOTAL(1), 0x00050008u);
    fake_set_reg(NV_PDISPLAY_HEAD_RG_VLINE(0), 0x00000123u);
    fake_set_reg(NV_PDISPLAY_HEAD_CLOCK(0), 0x0280fde8u);    /* 65000 kHz, as read on the card */
    CHECK(nv50_scanout_status(&c, &st) == NV50_OK);
    CHECK_EQ(st.head, 0);
    CHECK_EQ(st.line, 0x123);
    CHECK_EQ(st.total, 806);
    CHECK_EQ(st.active_first, 33);
    CHECK_EQ(st.active_end, 801);
    CHECK_EQ(st.sync_end, 5);
    u = 0x2abcd4;
    CHECK_EQ(st.base, u);
    CHECK_EQ(st.frame_us, 16665);           /* 1344 * 806 / 65 MHz = 16665.6 us */
    CHECK_EQ(st.take_line, 768);            /* the picture's height (measured on the card) */

    /* head 1 when head 0 holds the placeholders */
    fake_set_reg(NV_PDISPLAY_HEAD_TOTAL(0), 0x00050008u);
    fake_set_reg(NV_PDISPLAY_HEAD_TOTAL(1), 0x03260540u);
    fake_set_reg(NV_PDISPLAY_HEAD_RG_VLINE(1), 0x00000042u);
    CHECK(nv50_scanout_status(&c, &st) == NV50_OK);
    CHECK_EQ(st.head, 1);
    CHECK_EQ(st.line, 0x42);

    /* palette: 6-bit B/G/R into the mirror, the top byte kept */
    {
        u32 rgb[2] = { 0x00ff8040u, 0x00030201u };
        fake_set_reg(NV_PDISPLAY_VGA_PAL(7), 0x5a000000u);
        CHECK(nv50_palette_set(&c, 7, 2, rgb) == NV50_OK);
        CHECK_EQ(fake_reg(NV_PDISPLAY_VGA_PAL(7)), 0x5a3f2010u);
        CHECK_EQ(fake_reg(NV_PDISPLAY_VGA_PAL(8)), 0x00000000u);
        CHECK(nv50_palette_set(&c, 255, 2, rgb) == NV50_ERR_INVAL);
        CHECK(nv50_palette_set(&c, 255, 1, rgb) == NV50_OK);
    }

    if (fails) return 1;
    printf("test_scanout: ok\n");
    return 0;
}
