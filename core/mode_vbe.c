/* SPDX-License-Identifier: MIT */
/*
 * mode_vbe.c - the api.h display calls: the VBE-backed implementation
 * (phase 2: the picture the VBIOS's 4F02 set, moved through the VGA CRTC
 * mirror, its DAC through the palette mirror) and the dispatch to the
 * native display path (core/disp/native.c, modesetting M7) when that is
 * in use. The VxD cannot do INT 10h (os_int10 returns -1), so MODE_LIST
 * and MODE_SET are native or NV50_ERR_UNSUPP: nv50.drv sets VBE modes by
 * itself (drv16/vbe.c) when the native path is not available.
 */
#include "nv50core/core.h"
#include "disp/disp.h"
#include "hw/nv50_regs_extra.h"

int nv50_mode_list(struct nv50_core *c, const struct nv50_mode_list_in *in, struct nv50_mode_list_out *out)
{
    int r = nv50_native_mode_list(c, in, out);
    if (r != NV50_OK && r != NV50_ERR_NOMEM) {
        os_info("mode: no native display path (%d): MODE_LIST unsupported, the VBE path stays", r);
        return NV50_ERR_UNSUPP;
    }
    return r;
}

int nv50_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out)
{
    if (!nv50_native_settable(c)) {
        os_memset(out, 0, sizeof *out);
        /* a path given up: the native code logs why it stays off */
        if (c->native && c->native->state == NV50_DISPS_FAILED) return nv50_native_mode_set(c, in, out);
        return NV50_ERR_UNSUPP;
    }
    nv50_screen_lost(c, "a native mode set");  /* SCREEN_GET: until nv50.drv reports the mode (screen.c) */
    return nv50_native_mode_set(c, in, out);
}

int nv50_mode_release(struct nv50_core *c, u32 reason, u32 policy)
{
    nv50_screen_lost(c, "the display released for the VBIOS");
    return nv50_native_release(c, reason, policy);
}

/* API 9: a large port number on each screen (native only) */
int nv50_disp_identify(struct nv50_core *c, u32 on)
{
    if (!nv50_native_up(c)) return NV50_ERR_HW;
    return nv50_native_identify(c, on ? NV_TRUE : NV_FALSE);
}

/* API 9: the ports (native only: the VBE path has no probe) */
int nv50_disp_ports(struct nv50_core *c, struct nv50_disp_ports_out *out)
{
    int r = nv50_native_ports(c, out);
    if (r != NV50_OK && r != NV50_ERR_NOMEM) return NV50_ERR_UNSUPP;
    return r;
}

/* API 9: the ports looked at again (native only) */
int nv50_disp_rescan(struct nv50_core *c, struct nv50_disp_rescan_out *out)
{
    return nv50_native_rescan(c, out);
}

/* the hardware cursor (M8) exists only on the native path: the VBE path's
 * display driver keeps the DIB engine's software cursor */
int nv50_cursor_set(struct nv50_core *c, const struct nv50_cursor_set_in *in, const u8 *bits, struct nv50_cursor_set_out *out)
{
    if (!nv50_native_up(c)) {
        os_memset(out, 0, sizeof *out);
        out->mode = NV50_CURSOR_SOFT;
        out->reason = NV50_CURSOR_WHY_NOCHAN;
        return NV50_ERR_UNSUPP;
    }
    return nv50_native_cursor_set(c, in, bits, out);
}

int nv50_cursor_move(struct nv50_core *c, s32 x, s32 y)
{
    if (!nv50_native_up(c)) return NV50_ERR_UNSUPP;
    return nv50_native_cursor_move(c, x, y);
}

/* The head that shows the picture: the first whose timing state is a real
 * mode (the VBIOS leaves placeholders such as 5 x 8 in the unused one). */
static u32 vbe_head(struct nv50_core *c)
{
    u32 h;
    for (h = 0; h < 2; h++)
        if ((nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h)) >> 16) >= 64) return h;
    return 0;
}

static u32 vga_start(struct nv50_core *c)
{
    return (u32)nv_rd08(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_EXT)) << 16 |
           (u32)nv_rd08(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_HI)) << 8 |
           nv_rd08(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_LO));
}

/* The CRTC mirror (0x619400 + index) takes whole dwords: a byte write
 * sets the dword's other three registers to whatever else was on the bus.
 * Seen on the GTS 250 (2026-11-02, docs/history/hardware-2026-12-13.md): two byte writes to
 * CR0D and CR0C left CR0C at an older value 2 times in 20; a byte write of
 * CR35 left CR34 at 0x38, then 0x07, which broke the 8-bpp picture (the
 * DDEx samples showed noise after their first flip; the VBIOS's 4F07,
 * which keeps CR34 at 0, did not). So a register is written as its dword,
 * read-modify-write, and read back so the write lands (posted writes). */
static void vga_cr_write(struct nv50_core *c, u32 index, u8 v)
{
    u32 off = NV_PDISPLAY_VGA_CR(index) & ~3u, sh = (NV_PDISPLAY_VGA_CR(index) & 3u) * 8;
    u32 w = nv_rd32(c, off);
    nv_wr32(c, off, (w & ~(0xffu << sh)) | (u32)v << sh);
    (void)nv_rd32(c, off);
}

/* CR0C and CR0D share a dword (with CR0E/CR0F, the cursor location, kept
 * as read): both in one write, so the display never takes half of a new
 * start. */
static void vga_start_lo_write(struct nv50_core *c, u32 u)
{
    u32 v = nv_rd32(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_HI));
    nv_wr32(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_HI), (v & 0xffff0000u) | ((u >> 8) & 0xffu) | (u & 0xffu) << 8);
    (void)nv_rd32(c, NV_PDISPLAY_VGA_CR(NV_VGA_CR_START_HI));
}

/* VBE modes: the VGA CRTC's start address (nv50_regs_extra.h), as VBE
 * 4F07 sets it, in 4-byte units: CR0D bits 7:0, CR0C 15:8, CR35 23:16.
 * Verified after writing, and written again if it does not read back.
 * The display takes it at the next frame; waiting for that is the
 * caller's (SCANOUT_STATUS). Native modes: HEAD_SET_OFFSET + UPDATE. */
int nv50_scanout_base(struct nv50_core *c, u32 vram_offset, nv_bool wait_vblank)
{
    u32 u = vram_offset >> 2, got = 0, tries;
    /* inside the window and never below the framebuffer's base (0 on the
     * VBE path, NV50_NATIVE_FB_OFFSET on the native one: rule 6) */
    if (wait_vblank || (vram_offset & 3) || !c->bar1_ident || vram_offset < c->fb_offset || vram_offset >= c->bar1_ident)
        return NV50_ERR_INVAL;
    if (nv50_native_up(c)) return nv50_native_scanout_base(c, vram_offset);
    os_lock();
    for (tries = 0; tries < 3; tries++) {
        vga_cr_write(c, NV_VGA_CR_START_EXT, (u8)(u >> 16));
        vga_start_lo_write(c, u);
        if ((got = vga_start(c)) == (u & 0xffffff)) break;
    }
    os_unlock();
    if (tries) os_warn("scanout: start %x read back as %x, %u tries", vram_offset, got << 2, tries + (tries < 3));
    return tries < 3 ? NV50_OK : NV50_ERR_HW;
}

int nv50_scanout_status(struct nv50_core *c, struct nv50_scanout_status_out *out)
{
    u32 h;
    if (nv50_native_up(c)) return nv50_native_scanout_status(c, out);
    h = vbe_head(c);
    os_memset(out, 0, sizeof *out);
    out->head = h;
    out->line = nv_rd32(c, NV_PDISPLAY_HEAD_RG_VLINE(h)) & 0xffff;
    out->total = nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h)) >> 16;
    out->active_first = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_END(h)) >> 16;
    out->active_end = nv_rd32(c, NV_PDISPLAY_HEAD_VBLANK_START(h)) >> 16;
    out->sync_end = nv_rd32(c, NV_PDISPLAY_HEAD_SYNC_END(h)) >> 16;
    out->base = vga_start(c) << 2;
    /* The display takes a new start when the line counter reaches the
     * picture's height (counted from sync, not from the first visible
     * line): white written at line 475 of 640x480 showed, at 480 not; at
     * 1024x768 at 766 it showed, at 770 not (2026-11-02, webcam video,
     * docs/history/hardware-2026-12-13.md). That is active_first lines before the blank:
     * the display evidently fetches a frame from line 0 and shows it from
     * active_first on, so the start is taken when the fetch is done. */
    out->take_line = out->active_end > out->active_first ? out->active_end - out->active_first : 0;
    {
        /* htotal * vtotal / clock without 64-bit arithmetic (the VxD) */
        u32 khz = nv_rd32(c, NV_PDISPLAY_HEAD_CLOCK(h)) & 0x3fffff;
        u32 px = (nv_rd32(c, NV_PDISPLAY_HEAD_TOTAL(h)) & 0xffff) * out->total;
        out->frame_us = khz ? px / khz * 1000 + px % khz * 1000 / khz : 0;
    }
    /* the VBE picture fills the active lines (the VBIOS scales it itself
     * when the sink's timing is not the mode's: GetScanLine then counts
     * the sink's lines, as it did before API 4) */
    out->pic_first = out->active_first;
    out->pic_lines = out->src_lines = out->active_end > out->active_first ? out->active_end - out->active_first : 0;
    return NV50_OK;
}

/* ours: map the VBE scanout window, VRAM [0, bar1_ident), into the shared
 * GPU VM once, so 2D clients can draw on the visible framebuffer
 * (GET_INFO fb_gpu). The window is kept out of the VRAM heap (bo.c) and is
 * what BAR1's identity mapping covers (bar.c); in VBE modes the scanout
 * starts at VRAM 0, inside the VBIOS's 256 KB "VGA memory" head: writing
 * pixels there is what the VBE driver does anyway, nothing else may.
 * Pitch-linear (memtype 0), 64 KiB pages (bar1_ident is 64 KiB aligned).
 * Called by nv50core.vxd after nv50_core_init; nv50tool does not. */
int nv50_scanout_map(struct nv50_core *c)
{
    int r;
    if (c->fb_gpu) return NV50_OK;
    if (!c->mmu_ready || !c->bar1_ident) return NV50_ERR_HW;
    os_lock();
    r = nv50_mmu_map(c, NV50_BO_DOMAIN_VRAM, 0, c->bar1_ident, 0, 16, &c->fb_gpu);
    os_unlock();
    if (r != NV50_OK) {
        c->fb_gpu = 0;
        return r;
    }
    os_info("scanout: VRAM [0, %llu KiB) at GPU %llx", (unsigned long long)(c->bar1_ident >> 10),
            (unsigned long long)c->fb_gpu);
    return NV50_OK;
}

void nv50_scanout_unmap(struct nv50_core *c)
{
    if (!c->fb_gpu) return;
    os_lock();
    nv50_mmu_unmap(c, c->fb_gpu, c->bar1_ident, 16);
    c->fb_gpu = 0;
    os_unlock();
}

/* The VGA DAC through the display engine's mirror (nv50_regs_extra.h):
 * one dword per entry, so nothing depends on the DAC's index register,
 * which nv50.drv uses through the ports. 6 bits per colour, as the VBE
 * modes run the DAC; bits 31:24 kept as read. Native 8 bpp modes: the
 * head's LUT (native.c). */
int nv50_palette_set(struct nv50_core *c, u32 first, u32 count, const u32 *rgb)
{
    u32 i;
    if (first > 256 || count > 256 - first) return NV50_ERR_INVAL;
    if (nv50_native_up(c)) return nv50_native_palette_set(c, first, count, rgb);
    os_lock();
    for (i = 0; i < count; i++) {
        u32 v = rgb[i], off = NV_PDISPLAY_VGA_PAL(first + i);
        nv_wr32(c, off, (nv_rd32(c, off) & 0xff000000u) | (v >> 2 & 0x3f0000u) | (v >> 2 & 0x3f00u) |
                        (v >> 2 & 0x3fu));
    }
    os_unlock();
    return NV50_OK;
}

/* api.h GAMMA_SET/GET/LUT: the native path's (disp/native.c); the VBE
 * path takes the identity and nothing else (its DAC is bypassed at 16/32
 * bpp, and the VBIOS's display state is not ours to change) */
static void gamma_unpack(const struct nv50_gamma *in, u16 *ramp)
{
    u32 i;
    for (i = 0; i < 384; i++) {
        ramp[2 * i] = (u16)(in->ramp[i] & 0xffffu);
        ramp[2 * i + 1] = (u16)(in->ramp[i] >> 16);
    }
}

int nv50_gamma_set(struct nv50_core *c, const struct nv50_gamma *in)
{
    static u16 ramp[768];               /* 1.5 KiB: not on the VxD stack (one caller at a time: task time) */
    if (in->flags || in->heads) return NV50_ERR_INVAL;
    gamma_unpack(in, ramp);
    if (nv50_native_up(c)) return nv50_native_gamma_set(c, ramp);
    return nv50_gamma_is_identity(ramp) ? NV50_OK : NV50_ERR_UNSUPP;
}

int nv50_gamma_get(struct nv50_core *c, struct nv50_gamma *out)
{
    nv50_native_gamma_get(c, out);
    return NV50_OK;
}

int nv50_gamma_lut(struct nv50_core *c, struct nv50_gamma_lut_out *out)
{
    nv50_native_gamma_lut(c, out);
    return NV50_OK;
}

void nv50_gamma_reset(struct nv50_core *c, const char *why)
{
    nv50_native_gamma_reset(c, why);
}
