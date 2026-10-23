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
