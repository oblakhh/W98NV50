/*
 * mode_vbe.c - VBE-backed modes (phase 2). The INT 10h call itself is
 * os_int10(); this file parses the VBE info block (4F00) and mode info
 * blocks (4F01) and filters to linear-framebuffer modes at 8/16/32 bpp.
 * Native modesetting (core/disp/) replaces nv50_mode_set later and sets
 * NV50_MODEF_NATIVE.
 */
#include "nv50core/core.h"

int nv50_mode_list(struct nv50_core *c, struct nv50_mode_list_out *out)
{ (void)c; os_memset(out, 0, sizeof *out); return NV50_ERR_UNSUPP; }

int nv50_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out)
{ (void)c; (void)in; (void)out; return NV50_ERR_UNSUPP; }

int nv50_scanout_base(struct nv50_core *c, u32 vram_offset, nv_bool wait_vblank)
{ (void)c; (void)vram_offset; (void)wait_vblank; return NV50_ERR_UNSUPP; }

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

