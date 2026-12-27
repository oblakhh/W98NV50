/* SPDX-License-Identifier: MIT */
/*
 * gl_os.h - what gl/ needs from the system it runs in
 * (docs/history/plans/opengl-plan.md 4.1): memory, a log line, buffer objects,
 * the channel and its fences, time.
 *
 * gl/ has no Windows header and no OS call of its own; the shell fills one
 * struct gl_os: gl32/ (nv50gl.dll, G2) over nv50core.vxd's ioctls, and
 * tools/linux/gl-gpu over the in-process core (VFIO). Host tests fill it
 * with a fake that swallows the pushbuffer (gl/tests).
 *
 * All hooks are called from inside a GL entry of the thread that has the
 * context current; none is called concurrently (4.7).
 */
#ifndef NV50_GL_OS_H
#define NV50_GL_OS_H

#include "nv50core/types.h"

struct pb;
struct gl_drawable;

/* A buffer object as gl/ sees it. */
struct gl_bo {
    u32 handle;                 /* the shell's (api.h handle); 0: none */
    gpu_addr gpu;               /* GPU virtual address */
    void *cpu;                  /* CPU mapping (GL_BO_CPU), else NULL */
    u64 size;
};

#define GL_BO_CPU   1u          /* map for the CPU (write-combined VRAM through BAR1) */
#define GL_BO_COMPRESS 2u       /* compressed (api.h NV50_BO_FLAG_COMPRESS: tag cells, never CPU-mapped; the
                                 * VxD maps it uncompressed when it has no cells left) */
#define GL_BO_SYSMEM 4u         /* system memory (api.h NV50_BO_DOMAIN_SYSMEM: pinned, contiguous for the GPU
                                 * (physically in the guest, in IOVA space on the VFIO host), snooped by the GPU), with GL_BO_CPU the CPU's cached mapping; memtype 0.
                                 * Fails where the core maps no system memory (NV50_COREF_SYSMEM) */

/* gl_os.options: the shell's switches (gl32: HKLM\Software\W98NV50\nv50) */
#define GL_OPT_CLAMP_SPEC 1u    /* GlClampSpec = 1: GL_CLAMP to GL 1.1's letter, the border colour blended in
                                 * at the edge; without it GL_CLAMP is clamp-to-edge (the plan's D3) */
#define GL_OPT_EXT_TEST   2u    /* the extensions gl/caps.c has implemented but does not report yet
                                 * (their test has not passed on the card and in the guest, rule 1)
                                 * hand out their functions and accept their enums, so that gl-gpu and
                                 * the host tests can run that test; GL_EXTENSIONS stays as it is. Not
                                 * a switch of gl32 (the guest tests a build with the caps row) */
#define GL_OPT_CORE_ONLY  4u    /* no extension row at all: GL_EXTENSIONS empty, no extension's entries or
                                 * enums, so that a version's features are shown to be taken by the
                                 * version alone (test_gl_scenes' core12/version and core13/version,
                                 * docs/history/plans/gl13-plan.md WP8). Not a switch of gl32 */
#define GL_OPT_PAL        8u    /* PalTextures = 1: GL_EXT_paletted_texture and GL_EXT_shared_texture_palette
                                 * (caps.c's rows, docs/history/plans/paletted.md 3.2); without it neither row is in
                                 * force, also under GL_OPT_EXT_TEST */

struct gl_os {
    void *ctx;                  /* passed back to every hook */
    /* zeroed memory; NULL when there is none */
    void *(*mem_alloc)(void *ctx, u32 bytes);
    void  (*mem_free)(void *ctx, void *p);
    /* one log line without the newline, already prefixed "gl: " by gl/. The
     * text is formatted by gl/ itself (gl_int.h gl_log), so the shell needs
     * no printf. */
    void  (*log)(void *ctx, const char *line);
    /* VRAM (system memory with GL_BO_SYSMEM), `size` bytes, PTE kind
     * `memtype` (0: pitch-linear; a block-linear kind, core/msaa.h
     * nv50_ms_kind) with GL_BO_* flags; the BO belongs to the process (the
     * VxD: BO_OWN). 0, or non-zero with out cleared. */
    int   (*bo_alloc)(void *ctx, u64 size, u32 memtype, u32 flags, struct gl_bo *out);
    /* only after the GPU is done with it: gl/ waits for the fence of its
     * last use first */
    void  (*bo_free)(void *ctx, struct gl_bo *bo);
    /* the process's channel: a pushbuffer writer with its ring-space wait
     * (which times out loudly, rule 7) and the hardware context bound
     * (pushbuf/pb_nv50.c pb_nv50_hwctx done). 0, or non-zero. */
    int   (*chan_open)(void *ctx, struct pb **pb);
    void  (*chan_close)(void *ctx);
    /* a fence after everything emitted so far, then the kick: the fence's
     * sequence number (never 0), or 0 if the channel is gone */
    u32   (*kick)(void *ctx);
    /* waits until fence `seq` has passed: 0. After about 2 s the shell
     * logs the PGRAPH and PFIFO state (rule 7) and returns non-zero; gl/
     * then marks the channel lost. */
    int   (*wait)(void *ctx, u32 seq);
    /* has fence `seq` passed? (no wait) */
    int   (*passed)(void *ctx, u32 seq);
    /* microseconds, monotonic */
    u64   (*time_us)(void *ctx);
    /* glFlush or glFinish while the draw buffer is the front one and
     * something was sent since the last time: the shell shows the
     * drawable (gl_drv_present to where its window is; 4.5, 4.6). May be
     * NULL (the card runner: nothing is shown). */
    void  (*front)(void *ctx, struct gl_drawable *dr);
    /* the driver's forced anisotropic filtering (the tab's setting, api.h
     * nv50_settings.aniso: 0 = the application's, else 2, 4, 8 or 16),
     * asked once a batch, at the first textured draw: the shell keeps it
     * fresh as nv50hal.dll does (SETTINGS_GET at most every 250 ms). May
     * be NULL: nothing is forced */
    u32   (*aniso)(void *ctx);
    /* the driver's forced full-scene antialiasing (the tab's setting, api.h
     * nv50_settings.fsaa: 0 = the application's, else 2, 4 or 8 samples a
     * pixel), asked when a drawable's buffers are made (created or
     * resized): the shell reads the settings afresh. May be NULL: nothing
     * is forced (G11, fb.c) */
    u32   (*fsaa)(void *ctx);
    /* the driver's transparency antialiasing (the tab's switch, api.h
     * nv50_settings.flags NV50_FLAG_TAA: non-zero on), asked once a batch
     * as aniso is: the shell keeps it fresh (SETTINGS_GET at most every
     * 250 ms). May be NULL: off (docs/history/plans/transparency-aa-plan.md TD7) */
    u32   (*taa)(void *ctx);
    /* the VRAM a drawable's multisampled buffers may still take, in bytes
     * (gl32: the VxD's heap less every buffer object that exists now and
     * a margin), or ~0 when the shell cannot tell; asked before a forced
     * level's buffers are made. May be NULL: unknown (G11) */
    u64   (*vram_free)(void *ctx);
    u32   options;              /* GL_OPT_*, read at gl_drv_open */
    /* the most texture units GL takes and GL_MAX_TEXTURE_UNITS reports (gl32:
     * GlTexUnits, 2 to 4, for an A/B run of a program on fewer units;
     * gl_int.h gl_units): 0 or 1, every unit the limit row gives */
    u32   tex_units;
    /* transparency antialiasing's variant (gl32: TaaVariant, read at load;
     * core/msaa.h NV50_TAA_VARIANT_*): 0 the default, the sharpened alpha */
    u32   taa_variant;
    /* the card's PCI vendor and device ID (gl32: GET_INFO pci_id), for
     * GL_RENDERER's board name (core/board.c): 0, the GeForce GTS 250 */
    u32   pci_id;
};

#endif /* NV50_GL_OS_H */
