/* SPDX-License-Identifier: MIT */
/*
 * test_screen.c - the desktop as nv50.drv reports it (api.h SCREEN_GET /
 * SCREEN_SET, core/screen.c; docs/history/plans/opengl-plan.md step G4: an
 * OpenGL swap writes the desktop only while the display is Windows'), no
 * hardware. The native mode's own check (a report must be the mode up)
 * runs in test_native.c, which can set one.
 *
 * What is checked is ours: a report with FOREGROUND is taken only with a
 * format the swap can write and inside the scanout window (when the
 * window is known: else SCREEN_GET holds FOREGROUND back until it is); a
 * refused report leaves the display not Windows' with the geometry kept;
 * without FOREGROUND, width 0 clears the geometry; unknown flag bits and
 * SET's NATIVE are ignored; every report, refused or not, every native
 * MODE_SET and every MODE_RELEASE adds 1 to gen, a GET nothing; a release
 * takes FOREGROUND away, a MODE_SET refused before it touches anything
 * (no native path) does not.
 */
#include "testcore.h"
#include <stddef.h>

static struct nv50_core core;

static int set(u32 flags, u32 w, u32 h, u32 bpp, u32 pitch, u32 off)
{
    struct nv50_screen s;
    memset(&s, 0xa5, sizeof s);         /* gen, reserved and fb_gpu are ignored */
    s.flags = flags;
    s.width = w;
    s.height = h;
    s.bpp = bpp;
    s.pitch = pitch;
    s.fb_offset = off;
    return nv50_screen_set(&core, &s);
}

static struct nv50_screen get(void)
{
    struct nv50_screen s;
    memset(&s, 0xa5, sizeof s);
    nv50_screen_get(&core, &s);
    return s;
}

int main(void)
{
    struct nv50_screen s;
    struct nv50_mode_set_in mi;
    struct nv50_mode_set_out mo;
    u32 gen, win;
    const u32 FG = NV50_SCREENF_FOREGROUND;

    CHECK_EQ(NV50_IOCTL_SCREEN_GET, 0x004D);
    CHECK_EQ(NV50_IOCTL_SCREEN_SET, 0x004E);
    CHECK_EQ(sizeof(struct nv50_screen), 40);
    CHECK_EQ(offsetof(struct nv50_screen, fb_gpu), 32);
    CHECK_EQ(NV50CORE_API_VERSION, 10);  /* new calls only: no bump */

    CHECK(test_bringup(&core, NULL, 2) == NV50_OK);
    fake_log_clear();

    /* nothing reported yet */
    s = get();
    CHECK_EQ(s.gen, 0); CHECK_EQ(s.flags, 0); CHECK_EQ(s.width, 0); CHECK_EQ(s.fb_gpu, 0); CHECK_EQ(s.reserved, 0);

    /* Enable's first mode set on the VBE path, before the engines map the
     * window (nv50.drv reports before its GDI channel exists): taken, but
     * not answered as Windows' until the window is there */
    CHECK_EQ(set(0, 0, 0, 0, 0, 0), NV50_OK);           /* the bracket before the set: no mode yet */
    CHECK_EQ(set(FG, 1024, 768, 32, 4096, 0), NV50_OK);
    s = get();
    CHECK_EQ(s.gen, 2);
    CHECK_EQ(s.flags, 0);
    CHECK_EQ(s.width, 1024); CHECK_EQ(s.height, 768); CHECK_EQ(s.bpp, 32); CHECK_EQ(s.pitch, 4096);
    CHECK_EQ(s.fb_offset, 0);
    CHECK_EQ(nv50_scanout_map(&core), NV50_OK);
    CHECK(core.fb_gpu != 0);
    s = get();
    CHECK_EQ(s.flags, FG);
    CHECK_EQ(s.fb_gpu, core.fb_gpu);
    CHECK_EQ(s.gen, 2);                                 /* a GET changes nothing */
    CHECK_EQ(get().gen, 2);

    /* SwitchToBgnd: not Windows', the geometry stays (it is the desktop
     * the DOS box returns to) */
    CHECK_EQ(set(0, 1024, 768, 32, 4096, 0), NV50_OK);
    s = get();
    CHECK_EQ(s.gen, 3); CHECK_EQ(s.flags, 0); CHECK_EQ(s.width, 1024);
    /* no mode (width 0 without FOREGROUND): the geometry cleared */
    CHECK_EQ(set(0, 0, 0, 0, 0, 0), NV50_OK);
    s = get();
    CHECK_EQ(s.width, 0); CHECK_EQ(s.height, 0); CHECK_EQ(s.bpp, 0); CHECK_EQ(s.pitch, 0);

    /* every depth the VBE list offers (vbe.c: 8, 15, 16, 24, 32) */
    CHECK_EQ(set(FG, 800, 600, 8, 832, 0), NV50_OK);    /* 4F06's longer line */
    CHECK_EQ(get().flags, FG);
    CHECK_EQ(set(FG, 800, 600, 15, 1600, 0), NV50_OK);
    CHECK_EQ(set(FG, 640, 480, 24, 1920, 0), NV50_OK);
    CHECK_EQ(set(FG, 800, 600, 16, 1600, 0), NV50_OK);
    s = get();
    CHECK_EQ(s.flags, FG); CHECK_EQ(s.bpp, 16); CHECK_EQ(s.pitch, 1600);
    gen = s.gen;

    /* refused: FOREGROUND cleared, the geometry kept, gen moves anyway */
    CHECK_EQ(set(FG, 800, 600, 12, 1600, 0), NV50_ERR_INVAL);   /* no such depth */
    s = get();
    CHECK_EQ(s.flags, 0); CHECK_EQ(s.gen, gen + 1);
    CHECK_EQ(s.width, 800); CHECK_EQ(s.bpp, 16); CHECK_EQ(s.pitch, 1600);
    CHECK_EQ(fake_log_count("refused"), 1);
    CHECK_EQ(set(FG, 800, 600, 16, 1598, 0), NV50_ERR_INVAL);   /* shorter than a line */
    CHECK_EQ(set(FG, 0, 600, 16, 1600, 0), NV50_ERR_INVAL);     /* Windows' needs a mode */
    CHECK_EQ(set(FG, NV50_SCREEN_MAX + 1, 4, 8, 16384, 0), NV50_ERR_INVAL);
    CHECK_EQ(set(0, 800, 600, 0, 1600, 0), NV50_ERR_INVAL);     /* not Windows', but not a mode either */
    s = get();
    CHECK_EQ(s.flags, 0); CHECK_EQ(s.gen, gen + 5); CHECK_EQ(s.width, 800);

    /* the scanout window, VRAM [0, bar1_ident): up to its last byte */
    win = (u32)core.bar1_ident;
    CHECK(win >= (16u << 20));
    CHECK_EQ(set(FG, 1024, win / 4096, 32, 4096, 0), NV50_OK);
    CHECK_EQ(get().flags, FG);
    CHECK_EQ(set(FG, 1024, 768, 32, 4096, win - 4096 * 767), NV50_ERR_INVAL);
    CHECK_EQ(get().flags, 0);
    CHECK_EQ(set(FG, 1024, 768, 32, 4096, win - 4096 * 768), NV50_OK);
    CHECK_EQ(get().flags, FG);
    CHECK_EQ(set(FG, 1024, 768, 32, 0x80000000u, 0), NV50_ERR_INVAL);  /* no 32-bit wrap */

    /* flag bits: unknown ones and SET's NATIVE ignored, no native mode here */
    CHECK_EQ(set(FG | 0x80u, 1024, 768, 32, 4096, 0), NV50_OK);
    CHECK_EQ(get().flags, FG);
    CHECK_EQ(set(NV50_SCREENF_NATIVE, 1024, 768, 32, 4096, 0), NV50_OK);
    CHECK_EQ(get().flags, 0);

    /* the core's own changes: a MODE_SET without a native path is refused
     * before anything is touched (FOREGROUND and gen stay); a release for
     * the VBIOS takes FOREGROUND away and says so once */
    CHECK_EQ(set(FG, 1024, 768, 32, 4096, 0), NV50_OK);
    gen = get().gen;
    memset(&mi, 0, sizeof mi);
    CHECK_EQ(nv50_mode_set(&core, &mi, &mo), NV50_ERR_UNSUPP);
    s = get();
    CHECK_EQ(s.flags, FG); CHECK_EQ(s.gen, gen);
    fake_log_clear();
    CHECK_EQ(nv50_mode_release(&core, NV50_RELEASE_SWITCH, NV50_PARK_DEFAULT), NV50_OK);
    s = get();
    CHECK_EQ(s.flags, 0); CHECK_EQ(s.gen, gen + 1); CHECK_EQ(s.width, 1024);
    CHECK_EQ(fake_log_count("not Windows' (the display released for the VBIOS)"), 1);
    nv50_screen_lost(&core, "again");                   /* already not Windows': gen only, no line */
    CHECK_EQ(get().gen, gen + 2);
    CHECK_EQ(fake_log_count("again"), 0);
    /* the return from the DOS box: the bracket, the set, Windows' again */
    CHECK_EQ(set(0, 1024, 768, 32, 4096, 0), NV50_OK);
    CHECK_EQ(set(FG, 1024, 768, 32, 4096, 0), NV50_OK);
    s = get();
    CHECK_EQ(s.flags, FG); CHECK_EQ(s.gen, gen + 4);

    CHECK_EQ(fake_lock_depth(), 0);
    nv50_core_close(&core);
    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    printf("ok\n");
    return 0;
}
