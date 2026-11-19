/* SPDX-License-Identifier: MIT */
/*
 * screen.c - the desktop as nv50.drv reports it (api.h SCREEN_GET and
 * SCREEN_SET; docs/history/plans/opengl-plan.md 4.4, 4.6): where it lies, its
 * format, and whether the display shows it, for clients that write into
 * it without GDI (nv50gl.dll's swap). Ours: nouveau's clients learn the
 * mode from KMS.
 *
 * The VxD learns of a VBE mode set or a full-screen DOS box only from
 * nv50.drv (the VBIOS runs from nv50.drv's DPMI calls and from the DOS
 * box, not through the core), so nv50.drv's report is the state; the
 * core only takes FOREGROUND away when it changes the display itself (a
 * native set, a release for the VBIOS) and checks what it can: the format,
 * the scanout window, a native mode up. Everything under os_lock: the
 * report comes at INT 2Fh time through the PM API, the GET from any
 * process.
 */
#include "nv50core/core.h"
#include "disp/disp.h"

static u32 bytes_pp(u32 bpp)
{
    return bpp == 15 ? 2u : (bpp + 7u) / 8u;
}

static const char *format_refusal(const struct nv50_screen *s)
{
    if (s->bpp != 8 && s->bpp != 15 && s->bpp != 16 && s->bpp != 24 && s->bpp != 32) return "a depth not 8, 15, 16, 24, 32";
    if (!s->width || !s->height || s->width > NV50_SCREEN_MAX || s->height > NV50_SCREEN_MAX) return "a size out of range";
    if (s->pitch < s->width * bytes_pp(s->bpp)) return "a pitch shorter than the line";
    return NULL;
}

/* inside the scanout window, VRAM [0, bar1_ident) at fb_gpu (GET_INFO
 * fb_gpu_size); unknown until the engines are up */
static nv_bool in_window(const struct nv50_core *c, const struct nv50_screen *s)
{
    return c->fb_gpu && c->bar1_ident && (u64)s->fb_offset + (u64)s->pitch * s->height <= c->bar1_ident;
}

static nv_bool is_native_mode(const struct nv50_core *c, const struct nv50_screen *s)
{
    return s->fb_offset == c->fb_offset && s->pitch == c->fb_pitch && s->width == c->fb_width &&
           s->height == c->fb_height && s->bpp == c->fb_bpp;
}

int nv50_screen_set(struct nv50_core *c, const struct nv50_screen *in)
{
    struct nv50_screen *s = &c->screen;
    nv_bool fg = (in->flags & NV50_SCREENF_FOREGROUND) != 0;
    const char *why = NULL;
    u32 gen;
    os_lock();
    gen = ++s->gen;
    if (fg || in->width) why = format_refusal(in);
    if (!why && fg && c->fb_gpu && !in_window(c, in)) why = "outside the scanout window";
    if (!why && fg && nv50_native_up(c) && !is_native_mode(c, in)) why = "not the native mode up";
    if (why) {
        s->flags = 0;
    } else {
        s->flags = fg ? NV50_SCREENF_FOREGROUND : 0;
        s->width = in->width;
        s->height = in->width ? in->height : 0;
        s->bpp = in->width ? in->bpp : 0;
        s->pitch = in->width ? in->pitch : 0;
        s->fb_offset = in->width ? in->fb_offset : 0;
    }
    s->reserved = 0;
    s->fb_gpu = 0;
    os_unlock();
    if (why)
        os_warn("screen: gen %u: report %ux%ux%u pitch %u at VRAM %x%s refused (%s): not Windows' until the next report", gen,
                in->width, in->height, in->bpp, in->pitch, in->fb_offset, fg ? " (Windows')" : "", why);
    else
        os_info("screen: gen %u: %s, %ux%ux%u pitch %u at VRAM %x", gen, fg ? "Windows'" : "not Windows'", s->width,
                s->height, s->bpp, s->pitch, s->fb_offset);
    return why ? NV50_ERR_INVAL : NV50_OK;
}

void nv50_screen_get(struct nv50_core *c, struct nv50_screen *out)
{
    os_lock();
    *out = c->screen;
    out->fb_gpu = c->fb_gpu;
    /* a report taken before the engines were up is checked against the
     * window now; without the window nothing may be written */
    if ((out->flags & NV50_SCREENF_FOREGROUND) && !in_window(c, out)) out->flags &= ~NV50_SCREENF_FOREGROUND;
    if (nv50_native_up(c)) out->flags |= NV50_SCREENF_NATIVE;
    os_unlock();
}

void nv50_screen_lost(struct nv50_core *c, const char *why)
{
    nv_bool was;
    u32 gen;
    os_lock();
    gen = ++c->screen.gen;
    was = (c->screen.flags & NV50_SCREENF_FOREGROUND) != 0;
    c->screen.flags &= ~NV50_SCREENF_FOREGROUND;
    os_unlock();
    if (was) os_info("screen: gen %u: not Windows' (%s) until nv50.drv reports", gen, why);
}
