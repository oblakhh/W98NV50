/* SPDX-License-Identifier: MIT */
/*
 * gl_gpu.c - gl/ on the card from Linux (docs/history/plans/opengl-plan.md
 * 4.1, G1): the GL implementation linked with the in-process core over VFIO,
 * as build/shader-gpu links the shader compiler, and the conformance scenes
 * of gl/tests/scenes.c run through it, read back with glReadPixels.
 *
 *   build/gl-gpu [group|group/name ...]   the scenes (basic, xform, raster,
 *                                         read (since G9 with depth and
 *                                         stencil), tex, G8's arrays, cva,
 *                                         mtex, envadd, clip, stencil, bgra,
 *                                         G9's lists and compat, G10's fog,
 *                                         fogdist, aniso, G21's light, material,
 *                                         texgen, texmat, cube; none: all) in three
 *                                         configurations, then `present`;
 *                                         with tex, tex/wrap once more with
 *                                         GL_OPT_CLAMP_SPEC (gl32's
 *                                         GlClampSpec: GL_CLAMP to the letter),
 *                                         with tex13 its border-clampspec,
 *                                         with s3tc its border, with tex14
 *                                         its mirror;
 *                                         with aniso (G10), the aniso group
 *                                         once more with the driver's
 *                                         anisotropy forced to 16 (gl_os.aniso),
 *                                         with s3tc that group so too;
 *                                         with tex4, mtex and tex14 (their
 *                                         crossbar) once more at two units
 *                                         (gl_os.tex_units 2, gl32's
 *                                         GlTexUnits; docs/history/plans/gl14-plan.md
 *                                         WP9);
 *                                         G11: every group once more under the
 *                                         driver's forced FSAA at 2x, 4x and
 *                                         8x (gl_os.fsaa), in 64x48 bgra8 and
 *                                         67x53 b5g6r5, the models covering
 *                                         each sample; with arguments the
 *                                         named groups so when `fsaa` is
 *                                         among them
 *                                         docs/history/plans/msaa-plan.md WP2: every
 *                                         group once more on a pixel format's
 *                                         2, 4 and 8 samples (desc.samples,
 *                                         gl_os.fsaa answering 0) in 64x48
 *                                         bgra8 and 67x53 b5g6r5, and on 2x
 *                                         beside the tab's 8x (the format
 *                                         wins), the models covering each
 *                                         sample (gls.app_ms); with arguments
 *                                         the named groups so when `msaa` is
 *                                         among them
 *                                         transparency antialiasing
 *                                         (docs/history/plans/transparency-aa-plan.md
 *                                         TA3): the taa, basic, attrib,
 *                                         pixel and depth groups once more
 *                                         with gl_os.taa answering 1 at
 *                                         forced 2x, 4x, 8x, 4x B5G6R5, a
 *                                         format's 4x and 1x (the default:
 *                                         the alpha sharpened by its
 *                                         derivatives), the plain alpha
 *                                         (gl_os.taa_variant 2) at 4x, 8x and
 *                                         4x B5G6R5, and TaaVariant 3's
 *                                         widths 4 and 8; with
 *                                         arguments the named groups so when
 *                                         `taa` is among them
 *   build/gl-gpu fsaa:N [group ...]     the named groups (none: all) at
 *                                         forced N (2, 4, 8) only
 *   build/gl-gpu msaa:N [group ...]     the named groups (none: all) on a
 *                                         pixel format's N samples only
 *   build/gl-gpu msprobe [N] [part]     only the multisample probe
 *                                         (msprobe.c: A1-A7 of the plan's
 *                                         section 8, per sample)
 *   build/gl-gpu g3d3d [fmt=F] [path=P] [size=N] [deep] [srclayer]
 *                                         only the 3D texture storage probe
 *                                         (g3d3d.c: pushbuf/'s 3D chains, no
 *                                         GL), which a run without arguments
 *                                         starts with
 *   build/gl-gpu gdxt [fmt=F] [path=P] [size=N] [tables] [dump=DIR]
 *                                         only the S3TC storage probe
 *                                         (gdxt.c: pushbuf/'s DXT chains and
 *                                         gl/'s decoder, no GL), which a run
 *                                         without arguments runs second
 *   build/gl-gpu gdepth [part=P]          only the depth texture and compare
 *                                         probe (gdepth.c: G3D_TF_Z32F, the
 *                                         TSC's compare, the IR's shadow
 *                                         lookup against the interpreter, the
 *                                         2D engine's copy of a depth buffer;
 *                                         no GL), which a run without
 *                                         arguments runs third
 *   build/gl-gpu ggenmip [fmt=F] [mode=M] [time]
 *                                         only the 2D engine's 2:1 bilinear
 *                                         reduction probe (ggenmip.c: H8,
 *                                         gl/'s mipmap generation; no GL),
 *                                         which a run without arguments
 *                                         runs fourth
 *   build/gl-gpu gmtime                   only the timing of GL 1.4's
 *                                         mipmap generation through gl/
 *                                         (images and sub-images with and
 *                                         without GL_GENERATE_MIPMAP; info
 *                                         lines)
 *   build/gl-gpu texspeed                 only the speed of texture
 *                                         uploads (gl/tests/scenes_texspeed.c,
 *                                         as gltest texspeed runs it in the
 *                                         guest; info lines)
 *   build/gl-gpu readspeed                only the speed of read-backs
 *                                         (gl/tests/scenes_readspeed.c, as
 *                                         gltest readspeed runs it in the
 *                                         guest; info lines)
 *
 * The GL is opened with GL_OPT_EXT_TEST (gl/gl_os.h): the extensions
 * caps.c has implemented but does not report yet give their entries and
 * enums, so their scenes run here before their rows are added (rule 1).
 * GL_OPT_PAL (gl32's PalTextures on) puts the paletted textures' rows in
 * force beside them.
 *
 * The struct gl_os here is the in-process core's: buffer objects from
 * nv50_bo_alloc (VRAM, block-linear kinds for the drawables; pinned host
 * memory mapped through VFIO for GL_BO_SYSMEM, the read-back buffer), the channel
 * from tools/linux/bringup.c (pb_nv50_hwctx done, its ring-space wait
 * times out loudly) with every submission behind a BAR flush, fences
 * from the 3D class's query (pb_fence) waited for with nv50_fence_wait,
 * which dumps PGRAPH/PFIFO after 2 s (rule 7).
 *
 * Output: "gl-gpu: ok   ..." / "gl-gpu: FAIL ..." a check, "gl-gpu:
 * info ..." lines, gl/'s own "gl: ..." log, and last "gl-gpu: done: N
 * failure(s)" (docs/testing.md 3.1). Needs the card bound to vfio-pci and
 * the Win98 VM off (make hw-test).
 */
#include "gl_drv.h"
#include "gl_int.h"                     /* gl_scr: the taa variant and its batch */
#include "gen/gl_entries.h"
#include "scenes.h"
#include "bringup.h"
#include "g3d3d.h"
#include "gdxt.h"
#include "gdepth.h"
#include "ggenmip.h"
#include "msprobe.h"
#include "nv50core/core.h"
#include "os/os.h"
#include "hw/nv50_defs.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct nv50_core core;
static struct bringup_chan bc;
static unsigned fails, checks;

/* ------------------------------------------------------------ gl_os over the core */

static void *mem_alloc(void *ctx, u32 bytes) { (void)ctx; return calloc(1, bytes ? bytes : 1); }
static void mem_free(void *ctx, void *p) { (void)ctx; free(p); }
static void log_line(void *ctx, const char *line) { (void)ctx; printf("%s\n", line); fflush(stdout); }

static int bo_alloc(void *ctx, u64 size, u32 memtype, u32 flags, struct gl_bo *out)
{
    struct nv50_bo_alloc_in in;
    struct nv50_bo_alloc_out o;
    struct nv50_bo *b;
    (void)ctx;
    memset(out, 0, sizeof *out);
    memset(&in, 0, sizeof in);
    in.size = size;
    in.align = 4096;
    in.domain = (flags & GL_BO_SYSMEM) ? NV50_BO_DOMAIN_SYSMEM : NV50_BO_DOMAIN_VRAM;
    in.memtype = memtype;
    in.layout = memtype ? NV50_BO_LAYOUT_BLOCK : NV50_BO_LAYOUT_PITCH;
    in.flags = ((flags & GL_BO_CPU) ? NV50_BO_FLAG_CPU_MAP : 0) | ((flags & GL_BO_SYSMEM) ? NV50_BO_FLAG_CONTIG : 0);
    if (nv50_bo_alloc(&core, &in, 0, &o) != NV50_OK || !(b = nv50_bo_lookup(&core, o.handle))) return 1;
    if ((flags & GL_BO_CPU) && !b->cpu) {
        nv50_bo_free(&core, o.handle, 0, 0);
        return 1;
    }
    out->handle = o.handle;
    out->gpu = b->gpu;
    out->cpu = (flags & GL_BO_CPU) ? b->cpu : NULL;
    out->size = size;
    return 0;
}

static void bo_free(void *ctx, struct gl_bo *b)
{
    (void)ctx;
    nv50_bo_free(&core, b->handle, 0, 0);
}

/* CPU writes through BAR1 (code, vertices) land before the GPU fetches
 * them: g84_bar_flush before every submission, as gpu3d.c flushes before
 * its draws */
static int submit(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct bringup_chan *c = (struct bringup_chan *)ctx;
    u32 cur;
    nv50_bar_flush(c->core);
    if (nv50_chan_submit(c->core, p->chan, first, count, &cur) != NV50_OK) {
        printf("gl-gpu: submit FAILED, entries %u+%u\n", first, count);
        return 1;
    }
    return 0;
}

static int chan_open(void *ctx, struct pb **pb)
{
    (void)ctx;
    if (bringup_chan_open_ex(&core, &bc, 1u << 20, 2048)) return 1;   /* 4.3: 1 MiB, 2048 IB entries */
    bc.pb.submit = submit;
    *pb = &bc.pb;
    return 0;
}

static void chan_close(void *ctx)
{
    (void)ctx;
    bringup_chan_close(&core, &bc);
}

static u32 kick(void *ctx)
{
    u32 seq;
    (void)ctx;
    if ((seq = pb_fence(&bc.pb)) == 0 || pb_kick(&bc.pb)) return 0;
    return seq;
}

static int wait(void *ctx, u32 seq)
{
    (void)ctx;
    return nv50_fence_wait(&core, bc.out.chan, seq, 2000) != NV50_OK;
}

static int passed(void *ctx, u32 seq)
{
    (void)ctx;
    return (s32)(nv50_fence_current(&core, bc.out.chan) - seq) >= 0;
}

static u64 time_us(void *ctx) { (void)ctx; return os_time_us(); }

/* ------------------------------------------------------------ the scenes */

static void print(void *ctx, const char *line)
{
    (void)ctx;
    printf("gl-gpu: %s\n", line);
    fflush(stdout);
}

static gl_proc proc(void *ctx, const char *name)
{
    u32 i;
    (void)ctx;
    for (i = 0; i < GL_E_COUNT; i++)
        if (!strcmp(gl_entry_names[i], name)) return gl_entry_table[i];
    return NULL;
}

/* the extension entries, as DrvGetProcAddress gives them */
static gl_proc xproc(void *ctx, const char *name)
{
    (void)ctx;
    return gl_drv_get_proc(name);
}

/* the driver's forced anisotropy (gl_os.aniso; gl32: the tab's setting):
 * 0, and 16 for aniso's forced configuration */
static u32 forced_aniso;
static u32 aniso(void *ctx) { (void)ctx; return forced_aniso; }

/* the driver's forced FSAA (gl_os.fsaa; gl32: the tab's setting): 0, and
 * 2, 4, 8 for the forced configurations. The VRAM free is not known here
 * (gl_os.vram_free NULL): the core's heap refuses what does not fit */
static u32 forced_fsaa;
static u32 fsaa(void *ctx) { (void)ctx; return forced_fsaa; }

/* the driver's transparency antialiasing (gl_os.taa; gl32: the tab's switch)
 * and its variant (gl_os.taa_variant; gl32: TaaVariant), per configuration */
static u32 forced_taa, forced_taa_variant;
static u32 taa(void *ctx) { (void)ctx; return forced_taa; }

static void say(int ok, const char *what)
{
    checks++;
    if (!ok) fails++;
    printf("gl-gpu: %s %s\n", ok ? "ok  " : "FAIL", what);
}

/* samples: the pixel format's (desc.samples; docs/history/plans/msaa-plan.md WP2) */
struct config { u32 w, h, color, depth, stencil; const char *name; int clamp_spec; u32 aniso; u32 fsaa; u32 samples; };
static const struct config configs[] = {
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8", 0, 0, 0, 0 },
    { 67, 53, GL_DRV_COLOR_BGRA8, 24, 8, "67x53 bgra8 d24s8", 0, 0, 0, 0 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16", 0, 0, 0, 0 },
};
static const struct config clamp_config = { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 GlClampSpec", 1, 0, 0, 0 };
static const struct config aniso_config = { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 aniso forced 16", 0, 16, 0, 0 };
static const struct config units_config = { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 GlTexUnits 2", 0, 0, 0, 0 };
/* G11: the driver's forced FSAA */
static const struct config fsaa_configs[6] = {
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 2x", 0, 0, 2, 0 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 fsaa forced 2x", 0, 0, 2, 0 },
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 4x", 0, 0, 4, 0 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 fsaa forced 4x", 0, 0, 4, 0 },
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 8x", 0, 0, 8, 0 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 fsaa forced 8x", 0, 0, 8, 0 },
};
/* docs/history/plans/msaa-plan.md WP2: a pixel format's samples, the tab's level
 * not asked (gl_os.fsaa answering 0), and 2x beside the tab's 8x (P-D3) */
#define N_MSAA 7
static const struct config msaa_configs[N_MSAA] = {
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 msaa 2x", 0, 0, 0, 2 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 msaa 2x", 0, 0, 0, 2 },
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 msaa 4x", 0, 0, 0, 4 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 msaa 4x", 0, 0, 0, 4 },
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 msaa 8x", 0, 0, 0, 8 },
    { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 msaa 8x", 0, 0, 0, 8 },
    { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 msaa 2x, forced 8x", 0, 0, 8, 2 },
};

/* transparency antialiasing (docs/history/plans/transparency-aa-plan.md TA3,
 * TA5b): gl_os.taa answering 1 with the default variant (the alpha
 * sharpened by its derivatives) at forced 2x (not taken), 4x and 8x, at
 * 4x on B5G6R5, on a pixel format's 4x and at 1x; the plain alpha
 * (TaaVariant 2) at 4x, 8x and 4x on B5G6R5; TaaVariant 3's constant
 * widths 4 and 8 */
#define N_TAA 11
static const struct { struct config k; u32 variant; } taa_configs[N_TAA] = {
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 2x taa", 0, 0, 2, 0 }, 0 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 4x taa", 0, 0, 4, 0 }, 0 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 8x taa", 0, 0, 8, 0 }, 0 },
    { { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 fsaa forced 4x taa", 0, 0, 4, 0 }, 0 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 msaa 4x taa", 0, 0, 0, 4 }, 0 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 taa (1x)", 0, 0, 0, 0 }, 0 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 4x taa plain", 0, 0, 4, 0 }, 2 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 8x taa plain", 0, 0, 8, 0 }, 2 },
    { { 67, 53, GL_DRV_COLOR_B5G6R5, 16, 0, "67x53 b5g6r5 d16 fsaa forced 4x taa plain", 0, 0, 4, 0 }, 2 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 4x taa sharp 4", 0, 0, 4, 0 }, 0x403 },
    { { 64, 48, GL_DRV_COLOR_BGRA8, 24, 8, "64x48 bgra8 d24s8 fsaa forced 8x taa sharp 8", 0, 0, 8, 0 }, 0x803 },
};

static int run_config(const struct config *k, const char *const *only, unsigned nonly)
{
    struct gl_drawable_desc d;
    struct gl_context *c;
    struct gl_drawable *dr;
    struct gls e;
    d.width = k->w;
    d.height = k->h;
    d.color = k->color;
    d.depth_bits = k->depth;
    d.stencil_bits = k->stencil;
    d.samples = k->samples;             /* a pixel format's samples, or 0: forced FSAA through gl_os.fsaa */
    forced_fsaa = k->fsaa;              /* asked when the drawable's buffers are made (not for a format's samples) */
    if (!(c = gl_drv_context_create()) || !(dr = gl_drv_drawable_create(&d)) || gl_drv_make_current(c, dr)) {
        forced_fsaa = 0;
        say(0, "a context and a drawable");
        return 1;
    }
    forced_fsaa = 0;
    memset(&e, 0, sizeof e);
    if (gls_bind(&e, proc, NULL)) say(0, "every entry the scenes call");
    if (gls_bind_ext(&e, xproc, NULL)) say(0, "every extension entry the scenes call (GL_OPT_EXT_TEST)");
    e.core = gl_drv_core();             /* the version built runs before it is reported (GL_OPT_EXT_TEST) */
    e.dxt_card = 1;                     /* the s3tc models decode as the card */
    e.w = (int)k->w;
    e.h = (int)k->h;
    e.config = k->name;
    e.print = print;
    e.SwapIntervalEXT = (int (GLAPIENTRY *)(int))gl_drv_get_proc("wglSwapIntervalEXT");
    e.GetSwapIntervalEXT = (int (GLAPIENTRY *)(void))gl_drv_get_proc("wglGetSwapIntervalEXT");
    e.clamp_spec = k->clamp_spec;
    e.aniso_force = (int)k->aniso;
    forced_aniso = k->aniso;
    e.ms = (int)gl_drv_drawable_samples(dr);
    e.app_ms = gl_drv_drawable_app_ms(dr);
    e.taa = (int)forced_taa;
    e.taa_variant = (int)forced_taa_variant;
    gl_scr.os.taa_variant = forced_taa_variant;
    gl_scr.taa_batch = 0;               /* gl_os.taa asked again at the next draw */
    if (k->samples) {
        if ((u32)e.ms != k->samples || !e.app_ms) say(0, "the drawable at its pixel format's samples (the tab not asked)");
    } else if (k->fsaa && ((u32)e.ms != k->fsaa || e.app_ms)) {
        say(0, "the drawable at the forced FSAA level");
    }
    gls_run(&e, only, nonly);
    forced_aniso = 0;
    checks += e.checks;
    fails += e.fails;
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(dr);
    gl_drv_context_destroy(c);
    return 0;
}

/* The copy out for the swap (4.6; U9's third item): the drawable's
 * block-linear back buffer copied by the 2D engine into a pitch-linear
 * surface at an offset, three rectangles, one clipped by the destination.
 * The reference is the same picture read back with glReadPixels (which
 * the read scenes check against the model). */
/* `gmtime`: what GL 1.4's mipmap generation costs through gl/ (genmip.c;
 * docs/history/plans/gl14-plan.md WP6): glTexImage2D of each size and storage, and
 * two 16 x 16 glTexSubImage2D into its base level, without and with
 * GL_GENERATE_MIPMAP, each timed to glFinish (the least of three; the
 * first sub-image after an S3TC glTexImage2D makes the whole chain, the
 * second only its footprint); info lines, nothing judged */
static void genmip_time(void)
{
    static const struct { GLint internal; GLenum fmt; u32 nc; const char *name; } fm[4] = {
        { GL_RGBA8, GL_RGBA, 4, "RGBA8 (2D engine)" },
        { GL_LUMINANCE8_ALPHA8, GL_LUMINANCE_ALPHA, 2, "LA8 (CPU)" },
        { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_RGBA, 4, "DXT5 (CPU, encoded)" },
        { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_RGB, 3, "RGB DXT1 (CPU, encoded)" },
    };
    static const u32 sides[3] = { 256, 512, 1024 };
    gl_pfn_TexImage2D TexImage2D = (gl_pfn_TexImage2D)gl_entry_table[GL_E_TexImage2D];
    gl_pfn_TexSubImage2D TexSubImage2D = (gl_pfn_TexSubImage2D)gl_entry_table[GL_E_TexSubImage2D];
    gl_pfn_TexParameteri TexParameteri = (gl_pfn_TexParameteri)gl_entry_table[GL_E_TexParameteri];
    gl_pfn_BindTexture BindTexture = (gl_pfn_BindTexture)gl_entry_table[GL_E_BindTexture];
    gl_pfn_Finish Finish = (gl_pfn_Finish)gl_entry_table[GL_E_Finish];
    gl_pfn_PixelStorei PixelStorei = (gl_pfn_PixelStorei)gl_entry_table[GL_E_PixelStorei];
    struct gl_drawable_desc d;
    struct gl_context *c;
    struct gl_drawable *dr;
    u8 *img;
    u32 f, s, i, on, r;
    memset(&d, 0, sizeof d);
    d.width = 64;
    d.height = 48;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    if (!(c = gl_drv_context_create()) || !(dr = gl_drv_drawable_create(&d)) || gl_drv_make_current(c, dr) ||
        !(img = (u8 *)malloc(1024u * 1024u * 4u))) {
        say(0, "gmtime: a context, a drawable, an image");
        return;
    }
    for (i = 0; i < 1024u * 1024u * 4u; i++) img[i] = (u8)((i * 2654435761u) >> 24 ^ (i >> 12));
    PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (f = 0; f < 4; f++)
        for (s = 0; s < 3; s++) {
            u64 best[2][3] = { { ~0ull, ~0ull, ~0ull }, { ~0ull, ~0ull, ~0ull } };
            for (on = 0; on < 2; on++)
                for (r = 0; r < 3 && !gl_drv_lost(); r++) {
                    u64 t0;
                    BindTexture(GL_TEXTURE_2D, 900 + f * 8 + s * 2 + on);
                    TexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, on ? GL_TRUE : GL_FALSE);
                    Finish();
                    t0 = os_time_us();
                    TexImage2D(GL_TEXTURE_2D, 0, fm[f].internal, (GLsizei)sides[s], (GLsizei)sides[s], 0, fm[f].fmt,
                               GL_UNSIGNED_BYTE, img);
                    Finish();
                    if (os_time_us() - t0 < best[on][0]) best[on][0] = os_time_us() - t0;
                    t0 = os_time_us();
                    TexSubImage2D(GL_TEXTURE_2D, 0, 16, 16, 16, 16, fm[f].fmt, GL_UNSIGNED_BYTE, img);
                    Finish();
                    if (os_time_us() - t0 < best[on][1]) best[on][1] = os_time_us() - t0;
                    t0 = os_time_us();
                    TexSubImage2D(GL_TEXTURE_2D, 0, 48, 32, 16, 16, fm[f].fmt, GL_UNSIGNED_BYTE, img + 4096);
                    Finish();
                    if (os_time_us() - t0 < best[on][2]) best[on][2] = os_time_us() - t0;
                }
            printf("gl-gpu: info gmtime %s %ux%u: glTexImage2D %u us, with GL_GENERATE_MIPMAP %u us; a 16x16 "
                   "glTexSubImage2D %u us, with it %u us; a second %u us, with it %u us (to glFinish, the least of "
                   "three)\n", fm[f].name, sides[s], sides[s], (u32)best[0][0], (u32)best[1][0], (u32)best[0][1],
                   (u32)best[1][1], (u32)best[0][2], (u32)best[1][2]);
        }
    free(img);
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(dr);
    gl_drv_context_destroy(c);
}

/* `texspeed`: the speed of texture uploads (gl/tests/scenes_texspeed.c,
 * the code gltest's texspeed runs in the guest); info lines, nothing
 * judged */
static unsigned long long ts_us(void *ctx) { (void)ctx; return os_time_us(); }

static void texspeed(void)
{
    struct gl_drawable_desc d;
    struct gl_context *c;
    struct gl_drawable *dr;
    struct gls e;
    unsigned char *img;
    u32 i;
    memset(&d, 0, sizeof d);
    d.width = 64;
    d.height = 48;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    if (!(c = gl_drv_context_create()) || !(dr = gl_drv_drawable_create(&d)) || gl_drv_make_current(c, dr) ||
        !(img = (unsigned char *)malloc(2048u * 2048u * 4u))) {
        say(0, "texspeed: a context, a drawable, an image");
        return;
    }
    for (i = 0; i < 2048u * 2048u * 4u; i++) img[i] = (u8)((i * 2654435761u) >> 24 ^ (i >> 12));
    memset(&e, 0, sizeof e);
    if (gls_bind(&e, proc, NULL)) say(0, "every entry the scenes call");
    gls_bind_ext(&e, xproc, NULL);
    e.w = 64;
    e.h = 48;
    e.config = "64x48 bgra8 d24s8";
    e.print = print;
    gls_texspeed(&e, img, ts_us, NULL);
    free(img);
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(dr);
    gl_drv_context_destroy(c);
}

/* `readspeed`: the speed of read-backs (gl/tests/scenes_readspeed.c, the
 * code gltest's readspeed runs in the guest) from a 512 x 512 drawable;
 * info lines, nothing judged */
static void readspeed(void)
{
    struct gl_drawable_desc d;
    struct gl_context *c;
    struct gl_drawable *dr;
    struct gls e;
    unsigned char *buf;
    memset(&d, 0, sizeof d);
    d.width = 512;
    d.height = 512;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    if (!(c = gl_drv_context_create()) || !(dr = gl_drv_drawable_create(&d)) || gl_drv_make_current(c, dr) ||
        !(buf = (unsigned char *)malloc(512u * 512u * 4u))) {
        say(0, "readspeed: a context, a drawable, a buffer");
        return;
    }
    memset(&e, 0, sizeof e);
    if (gls_bind(&e, proc, NULL)) say(0, "every entry the scenes call");
    gls_bind_ext(&e, xproc, NULL);
    e.w = 512;
    e.h = 512;
    e.config = "512x512 bgra8 d24s8";
    e.print = print;
    gls_readspeed(&e, buf, ts_us, NULL);
    free(buf);
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(dr);
    gl_drv_context_destroy(c);
}

static void present(void)
{
    static GLubyte rd[64 * 48 * 4];
    struct gl_drawable_desc d;
    struct gl_context *c;
    struct gl_drawable *dr;
    struct nv50_bo *dst;
    struct gl_present pr;
    struct gl_rect r[3];
    gl_pfn_Begin Begin = (gl_pfn_Begin)gl_entry_table[GL_E_Begin];
    gl_pfn_End End = (gl_pfn_End)gl_entry_table[GL_E_End];
    gl_pfn_Color4ub Color4ub = (gl_pfn_Color4ub)gl_entry_table[GL_E_Color4ub];
    gl_pfn_Vertex2f Vertex2f = (gl_pfn_Vertex2f)gl_entry_table[GL_E_Vertex2f];
    gl_pfn_ReadPixels ReadPixels = (gl_pfn_ReadPixels)gl_entry_table[GL_E_ReadPixels];
    gl_pfn_MatrixMode MatrixMode = (gl_pfn_MatrixMode)gl_entry_table[GL_E_MatrixMode];
    gl_pfn_Ortho Ortho = (gl_pfn_Ortho)gl_entry_table[GL_E_Ortho];
    u32 seq, x, y, pitch = 256, bad = 0, w = 64, h = 48;
    char what[160];
    d.width = w;
    d.height = h;
    d.color = GL_DRV_COLOR_BGRA8;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.samples = 0;
    if (!(c = gl_drv_context_create()) || !(dr = gl_drv_drawable_create(&d)) || gl_drv_make_current(c, dr) ||
        !(dst = nv50_bo_new_kernel(&core, (u64)pitch * 64, 0)) || !dst->cpu) {
        say(0, "present: a context, a drawable, a destination");
        return;
    }
    MatrixMode(GL_PROJECTION);
    Ortho(0.0, w, 0.0, h, -1.0, 1.0);
    MatrixMode(GL_MODELVIEW);
    Begin(GL_POINTS);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            Color4ub((GLubyte)(x * 4), (GLubyte)(y * 5), (GLubyte)(x ^ y), (GLubyte)(255 - x));
            Vertex2f(x + 0.5f, y + 0.5f);
        }
    End();
    ReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, rd);
    memset(dst->cpu, 0xee, (size_t)pitch * 64);
    nv50_bar_flush(&core);
    r[0].x0 = 0; r[0].y0 = 0; r[0].x1 = 20; r[0].y1 = 10;
    r[1].x0 = 30; r[1].y0 = 20; r[1].x1 = 64; r[1].y1 = 48;          /* clipped at the destination's right */
    r[2].x0 = 5; r[2].y0 = 40; r[2].x1 = 9; r[2].y1 = 70;            /* past the drawable's bottom */
    pr.dst = dst->gpu;
    pr.pitch = pitch;
    pr.width = 60;
    pr.height = 64;
    pr.color = GL_DRV_COLOR_BGRA8;
    pr.dx = 3;
    pr.dy = 7;
    pr.nrect = 3;
    pr.rect = r;
    if (gl_drv_present(dr, &pr, &seq) || nv50_fence_wait(&core, bc.out.chan, seq, 2000) != NV50_OK) {
        say(0, "present: the copy");
        return;
    }
    for (y = 0; y < 64; y++)
        for (x = 0; x < 60; x++) {
            int sx = (int)x - 3, sy = (int)y - 7;       /* drawable pixel, rows from the top */
            int in = (sx >= 0 && sx < 20 && sy >= 0 && sy < 10) || (sx >= 30 && sx < 64 && sy >= 20 && sy < 48) ||
                     (sx >= 5 && sx < 9 && sy >= 40 && sy < 48);
            const u8 *p = (const u8 *)dst->cpu + y * pitch + x * 4;
            if (in) {
                const GLubyte *q = rd + ((h - 1 - (u32)sy) * w + (u32)sx) * 4;   /* GL row from the bottom */
                if (p[0] != q[2] || p[1] != q[1] || p[2] != q[0] || p[3] != q[3]) bad++;
            } else if (p[0] != 0xee || p[1] != 0xee || p[2] != 0xee || p[3] != 0xee) {
                bad++;
            }
        }
    snprintf(what, sizeof what, "present (64x48 bgra8): 3 rectangles, block-linear to pitch at +3,+7, clipped: "
             "%u of %u pixels wrong", bad, 60u * 64u);
    say(bad == 0, what);
    nv50_bo_free(&core, dst->handle, 0, 0);
    gl_drv_make_current(NULL, NULL);
    gl_drv_drawable_destroy(dr);
    gl_drv_context_destroy(c);
}

/* vfio-pci maps BAR1 uncached, and on uncached memory `rep movsb` and
 * `rep stosb` move a byte at a time (docs/hw/basics.md "BAR1
 * write-combining"). glibc's memcpy and memset take them above a size
 * (2048 bytes on the reference host's CPU), so gl/'s copies into the
 * vertex ring of more than that (texture rows wider than 512 RGBA8
 * texels, vertex ranges) ran at 25 MB/s against about 400 MB/s for the
 * vector loop's 16-byte stores, and reads out of the staging buffer
 * likewise: a 1024 x 1024 RGBA8 glTexImage2D took 165 ms, 10 ms without.
 * gl-gpu runs itself again, once, with glibc's thresholds for them out of
 * reach (GLIBC_TUNABLES; a value the caller gave is kept). The guest has
 * no such step: nv50gl.dll's memcpy is hal32/crt.c's loop of 32-bit words
 * into a write-combined BAR1 */
static void uncached_copies(char **argv)
{
    static const char want[] = "glibc.cpu.x86_rep_movsb_threshold=1073741824:"
                               "glibc.cpu.x86_rep_stosb_threshold=1073741824";
    static char tun[1024];
    const char *t = getenv("GLIBC_TUNABLES");
    if (t && strstr(t, "x86_rep_movsb_threshold")) return;     /* run again already, or the caller's choice */
    snprintf(tun, sizeof tun, "%s%s%s", t ? t : "", t && *t ? ":" : "", want);
    if (setenv("GLIBC_TUNABLES", tun, 1)) return;
    execv("/proc/self/exe", argv);
    fprintf(stderr, "gl-gpu: not run again with GLIBC_TUNABLES (%s): copies through BAR1 keep the C library's "
            "rep movsb\n", strerror(errno));
}

int main(int argc, char **argv)
{
    struct gl_os os;
    unsigned i;
    int r;
    uncached_copies(argv);
    if (getenv("NV50_DEBUG")) os_log_set_level(OS_LOG_DBG);
    if ((r = nv50_core_open(&core)) != NV50_OK) {
        fprintf(stderr, "gl-gpu: core open failed (%d)\n", r);
        return 1;
    }
    if (bringup_init(&core)) {
        nv50_core_close(&core);
        return 1;
    }
    /* the 3D texture storage probe (g3d3d.c): pushbuf/ on its own channel, before the GL opens */
    if (argc < 2 || !strcmp(argv[1], "g3d3d")) {
        g3d3d_run(&core, argc > 2 ? argc - 2 : 0, argv + 2, &checks, &fails);
        if (argc >= 2) {
            nv50_core_close(&core);
            printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
            return fails ? 1 : 0;
        }
    }
    /* the S3TC storage probe (gdxt.c, docs/history/plans/s3tc-plan.md T1-T5): likewise */
    if (argc < 2 || !strcmp(argv[1], "gdxt")) {
        gdxt_run(&core, argc > 2 ? argc - 2 : 0, argv + 2, &checks, &fails);
        if (argc >= 2) {
            nv50_core_close(&core);
            printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
            return fails ? 1 : 0;
        }
    }
    /* the depth texture and compare probe (gdepth.c, docs/history/plans/gl14-plan.md H4, H5): likewise */
    if (argc < 2 || !strcmp(argv[1], "gdepth")) {
        gdepth_run(&core, argc > 2 ? argc - 2 : 0, argv + 2, &checks, &fails);
        if (argc >= 2) {
            nv50_core_close(&core);
            printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
            return fails ? 1 : 0;
        }
    }
    /* the 2D engine's 2:1 reduction probe (ggenmip.c, docs/history/plans/gl14-plan.md H8): likewise */
    if (argc < 2 || !strcmp(argv[1], "ggenmip")) {
        ggenmip_run(&core, argc > 2 ? argc - 2 : 0, argv + 2, &checks, &fails);
        if (argc >= 2) {
            nv50_core_close(&core);
            printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
            return fails ? 1 : 0;
        }
    }
    memset(&os, 0, sizeof os);
    os.mem_alloc = mem_alloc;
    os.mem_free = mem_free;
    os.log = log_line;
    os.bo_alloc = bo_alloc;
    os.bo_free = bo_free;
    os.chan_open = chan_open;
    os.chan_close = chan_close;
    os.kick = kick;
    os.wait = wait;
    os.passed = passed;
    os.time_us = time_us;
    os.aniso = aniso;
    os.fsaa = fsaa;
    os.taa = taa;
    os.options = GL_OPT_EXT_TEST | GL_OPT_PAL;   /* the pending extensions' scenes (caps.c), PalTextures on */
    if (gl_drv_open(&os)) {
        printf("gl-gpu: FAIL gl_drv_open\n");
        nv50_core_close(&core);
        return 1;
    }
    /* the multisample probe (msprobe.c, docs/history/plans/msaa-plan.md section 8) */
    if (argc >= 2 && !strcmp(argv[1], "msprobe")) {
        msprobe_run(argc - 2, argv + 2, &checks, &fails, &forced_fsaa);
        if (gl_drv_lost()) say(0, "the channel hung (the hang dump is above)");
        gl_drv_close();
        nv50_core_close(&core);
        printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
        return fails ? 1 : 0;
    }
    /* gmtime: the mipmap generation's cost (genmip_time) */
    if (argc >= 2 && !strcmp(argv[1], "gmtime")) {
        genmip_time();
        gl_drv_close();
        nv50_core_close(&core);
        printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
        return fails ? 1 : 0;
    }
    /* texspeed: the texture uploads' speed (texspeed) */
    if (argc >= 2 && !strcmp(argv[1], "texspeed")) {
        texspeed();
        gl_drv_close();
        nv50_core_close(&core);
        printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
        return fails ? 1 : 0;
    }
    /* readspeed: the read-backs' speed (readspeed) */
    if (argc >= 2 && !strcmp(argv[1], "readspeed")) {
        readspeed();
        gl_drv_close();
        nv50_core_close(&core);
        printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
        return fails ? 1 : 0;
    }
    /* fsaa:N: the named groups at forced N only; msaa:N on a pixel format's N samples */
    if (argc >= 2 && (!strncmp(argv[1], "fsaa:", 5) || !strncmp(argv[1], "msaa:", 5))) {
        u32 n = (u32)atoi(argv[1] + 5);
        int app = argv[1][0] == 'm';
        for (i = 0; i < (app ? N_MSAA : 6u) && !gl_drv_lost(); i++)
            if (app ? msaa_configs[i].samples == n : fsaa_configs[i].fsaa == n) {
                run_config(app ? &msaa_configs[i] : &fsaa_configs[i], (const char *const *)(argv + 2), (unsigned)(argc - 2));
            }
        if (gl_drv_lost()) say(0, "the channel hung (the hang dump is above)");
        gl_drv_close();
        nv50_core_close(&core);
        printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
        return fails ? 1 : 0;
    }
    for (i = 0; i < sizeof configs / sizeof configs[0] && !gl_drv_lost(); i++)
        run_config(&configs[i], (const char *const *)(argv + 1), (unsigned)(argc - 1));
    if (!gl_drv_lost() && (argc < 2 || !strcmp(argv[1], "present"))) present();
    /* the driver's forced FSAA (G11): every group, or the named groups if fsaa is among them
     * (before GL_OPT_CLAMP_SPEC below: the models take GL_CLAMP as clamp-to-edge) */
    {
        int named = 0;
        for (i = 1; i < (unsigned)argc; i++)
            if (!strcmp(argv[i], "fsaa") || !strncmp(argv[i], "fsaa/", 5)) named = 1;
        for (i = 0; i < 6 && !gl_drv_lost() && (argc < 2 || named); i++)
            run_config(&fsaa_configs[i], (const char *const *)(argv + 1), (unsigned)(argc - 1));
    }
    /* a pixel format's samples (docs/history/plans/msaa-plan.md WP2): every group, or
     * the named groups if msaa is among them */
    {
        int named = 0;
        for (i = 1; i < (unsigned)argc; i++)
            if (!strcmp(argv[i], "msaa") || !strncmp(argv[i], "msaa/", 5)) named = 1;
        for (i = 0; i < N_MSAA && !gl_drv_lost() && (argc < 2 || named); i++)
            run_config(&msaa_configs[i], (const char *const *)(argv + 1), (unsigned)(argc - 1));
    }
    /* transparency antialiasing (docs/history/plans/transparency-aa-plan.md TA3): the
     * taa group and the groups whose scenes use the alpha test, or the
     * named groups if taa is among them, in the taa configurations */
    {
        static const char *const tg[5] = { "taa", "basic", "attrib", "pixel", "depth" };
        int named = 0;
        for (i = 1; i < (unsigned)argc; i++)
            if (!strcmp(argv[i], "taa") || !strncmp(argv[i], "taa/", 4)) named = 1;
        for (i = 0; i < N_TAA && !gl_drv_lost() && (argc < 2 || named); i++) {
            forced_taa = 1;
            forced_taa_variant = taa_configs[i].variant;
            run_config(&taa_configs[i].k, argc < 2 ? tg : (const char *const *)(argv + 1), argc < 2 ? 5u : (unsigned)(argc - 1));
            forced_taa = 0;
            forced_taa_variant = 0;
            gl_scr.os.taa_variant = 0;
        }
    }
    /* GL_CLAMP to GL 1.1's letter: the GL opened again with the option, for
     * tex/wrap, tex13/border-clampspec (the border colour by base format),
     * s3tc/border (GL_CLAMP on the S3TC storages) and tex14/mirror
     * (GL_CLAMP beside GL_MIRRORED_REPEAT) */
    {
        static const char *const all[4] = { "tex/wrap", "tex13/border-clampspec", "s3tc/border", "tex14/mirror" };
        const char *spec[4];
        unsigned n = 0;
        for (i = 0; i < 4; i++) {
            unsigned a, gl = (unsigned)strcspn(all[i], "/");
            int named = argc < 2;
            for (a = 1; a < (unsigned)argc; a++)
                if (!strcmp(argv[a], all[i]) || (strlen(argv[a]) == gl && !strncmp(argv[a], all[i], gl))) named = 1;
            if (named) spec[n++] = all[i];
        }
        if (n && !gl_drv_lost()) {
            gl_drv_close();
            os.options = GL_OPT_CLAMP_SPEC | GL_OPT_EXT_TEST | GL_OPT_PAL;
            if (gl_drv_open(&os)) say(0, "gl_drv_open with GL_OPT_CLAMP_SPEC");
            else run_config(&clamp_config, spec, n);
        }
    }
    /* the driver's forced anisotropy (the tab's aniso 16): the aniso group
     * once more, and s3tc (anisotropy on the S3TC storages,
     * docs/history/plans/s3tc-plan.md T7); each when named or a group of it named */
    {
        static const char *const all[2] = { "aniso", "s3tc" };
        const char *an[8];
        unsigned n = 0, a;
        for (a = 1; a < (unsigned)argc && n < 8; a++)
            for (i = 0; i < 2; i++)
                if (!strncmp(argv[a], all[i], strlen(all[i])) &&
                    (argv[a][strlen(all[i])] == 0 || argv[a][strlen(all[i])] == '/'))
                    an[n++] = argv[a];
        if (argc < 2)
            for (i = 0; i < 2; i++) an[n++] = all[i];
        if (n && !gl_drv_lost() && (os.options & GL_OPT_CLAMP_SPEC)) {
            gl_drv_close();             /* GL_CLAMP as before for s3tc/border's model */
            os.options = GL_OPT_EXT_TEST | GL_OPT_PAL;
            if (gl_drv_open(&os)) {
                say(0, "gl_drv_open without GL_OPT_CLAMP_SPEC");
                n = 0;
            }
        }
        if (n && !gl_drv_lost()) run_config(&aniso_config, an, n);
    }
    /* two texture units (gl_os.tex_units 2: gl32's GlTexUnits, the A/B
     * runs of docs/history/plans/gl14-plan.md WP9): tex4 (its refusals at two
     * units, the four-unit scenes not offered), mtex and the crossbar
     * once more; each when named or a group of it named */
    {
        static const char *const all[3] = { "tex4", "mtex", "tex14/crossbar" };
        const char *un[8];
        unsigned n = 0, a;
        for (a = 1; a < (unsigned)argc && n < 8; a++)
            if (!strcmp(argv[a], "tex14") || !strcmp(argv[a], all[2])) un[n++] = all[2];
            else if (!strncmp(argv[a], "tex4", 4) && (argv[a][4] == 0 || argv[a][4] == '/')) un[n++] = argv[a];
            else if (!strncmp(argv[a], "mtex", 4) && (argv[a][4] == 0 || argv[a][4] == '/')) un[n++] = argv[a];
        if (argc < 2)
            for (i = 0; i < 3; i++) un[n++] = all[i];
        if (n && !gl_drv_lost()) {
            gl_drv_close();
            os.options = GL_OPT_EXT_TEST | GL_OPT_PAL;
            os.tex_units = 2;
            if (gl_drv_open(&os)) say(0, "gl_drv_open with two texture units");
            else run_config(&units_config, un, n);
            os.tex_units = 0;
        }
    }
    if (gl_drv_lost()) say(0, "the channel hung (the hang dump is above)");
    gl_drv_close();
    nv50_core_close(&core);
    printf("gl-gpu: done: %u failure(s) of %u checks\n", fails, checks);
    return fails ? 1 : 0;
}
