/* SPDX-License-Identifier: MIT */
/*
 * fake.h - a struct gl_os for the host tests (gl/tests): memory from the C
 * library, buffer objects in host memory at made-up GPU addresses, and a
 * channel whose submissions are decoded on the spot.
 *
 * The decoder keeps, per subchannel, the last value written to each method
 * and a log of every (subchannel, method, value) in order. Three
 * operations are carried out on the buffers, so clears and read-backs can
 * be checked end to end without a card: the 3D class's CLEAR_BUFFERS on
 * colour target 0 (the colour channels named, inside SCREEN_SCISSOR,
 * block-linear tile mode 0, BGRA8 or B5G6R5, the float to unorm conversion
 * rounding) and on the Z32_S8_X24_FLOAT zeta buffer (the depth float and
 * the stencil byte, laid out as gl/fb.c reads them), the 2D engine's
 * unscaled blit (pitch-linear or block-linear tile mode 0 on either side;
 * a slice of a block-linear 3D level through DEPTH and LAYER, GL 1.2's 3D
 * textures) and M2MF's copies (G9; a 3D level's slice through POSITION_Z); G11: the clears reach every sample of a
 * multisampled target (MULTISAMPLE_MODE's block per pixel) whose bit
 * MSAA_MASK(0) has (docs/history/plans/msaa-plan.md WP2: not measured on the card,
 * where gl/ and the HAL clear under every sample), and the 2D
 * engine's bilinear blit (the multisample resolve, and GL 1.4's 2:1
 * mipmap reduction of RGBA8, RGBX8, R8 and R32_FLOAT levels: 32.32 steps
 * and origin, corner origin, the four nearest texel centres weighted,
 * clamped at the edges, an 8-bit channel at weights of quarters by the
 * card's rounding, a float the mean rounded to a float, docs/hw/2d.md
 * "Stretched blits"; RG8 refused as the card refuses it) is carried out,
 * and GL 1.4's depth copy (a Z32_S8_X24 element as RG32_FLOAT into an
 * R32_FLOAT level: its depth float, H5). Nothing else is drawn; but every draw's vertex fetch is
 * carried out (fake_draw): what each of the 16 attributes delivers for
 * each vertex the draw takes, from the arrays and constants the methods
 * bound, as docs/hw/3d.md and Mesa's nv50_vbo.c describe the fetch.
 */
#ifndef NV50_GL_FAKE_H
#define NV50_GL_FAKE_H

#include "gl_os.h"

struct fake_rec { u8 subc; u16 mthd; u32 val; };

/* the last draw's vertices (VERTEX_BEGIN_GL .. VERTEX_END_GL): the index
 * of each (VB_ELEMENT_U32/U16 as sent, or VERTEX_BUFFER_FIRST + k) and
 * its 16 attributes: VERTEX_ARRAY_ATTRIB's format at array FETCH/START
 * + index * stride + offset, components the format lacks (0, 0, 0, 1),
 * a CONST attribute its VTX_ATTR value */
struct fake_draw {
    u32 prim, n;
    u32 *index;
    float (*attr)[16][4];
    u32 cap;
    u32 oob;                        /* fetches past an array's LIMIT (read as 0) */
    u32 off;                        /* fetches of an array whose FETCH is not enabled */
    u32 badfmt;                     /* formats the model does not know */
    u32 draws;                      /* draws carried out since fake_init */
};

struct fake {
    struct gl_os os;
    u32 last[8][0x2000 / 4];        /* the last value of each method, by subchannel */
    struct fake_rec *log;
    u32 nlog, caplog;
    u32 seq;                        /* fences handed out */
    u32 kicks;
    u32 bad_headers;                /* method headers the decoder did not understand */
    u32 lines;                      /* gl's log lines */
    char last_line[256];
    u32 rback_lines;                /* those naming the read-back buffer */
    int echo;                       /* print gl's log lines */
    int fail_bo;                    /* bo_alloc fails from this call on (0: never) */
    u32 nbo_calls;
    u32 blits, bad_blits;           /* 2D blits carried out; refused (no memory behind an address, formats differ) */
    u32 m2mf;                       /* M2MF copies carried out (bad ones count in bad_blits) */
    struct fake_draw draw;          /* the last draw's vertex fetch */
    u32 aniso;                      /* what gl_os.aniso answers: the driver's forced anisotropy */
    u32 fsaa;                       /* what gl_os.fsaa answers: the driver's forced FSAA (G11) */
    u32 taa;                        /* what gl_os.taa answers: the driver's transparency antialiasing */
    u64 vram_free;                  /* what gl_os.vram_free answers; 0: ~0 (unknown) */
    u32 vram_asked;                 /* how often gl_os.vram_free was asked */
    u32 fail_kind;                  /* bo_alloc of this PTE kind fails (0: none) */
    u32 fail_flags;                 /* bo_alloc with any of these GL_BO_* flags fails (GL_BO_SYSMEM: no
                                     * read-back buffer; 0: none) */
    u32 bilinear;                   /* bilinear 2D blits carried out (G11's resolves) */
    int in_draw;
    /* GP0: the words the channel was given (the IB entries' lengths); a GPU
     * that lags when `lag` is set: a fence has passed once done_seq reaches
     * it, gl_os.wait finishes up to its fence and moves the clock
     * (gl_os.time_us: now_us) on by wait_us */
    u64 words;
    int lag;
    u32 done_seq, waits;
    u64 now_us;
    u32 wait_us;
    /* GP1: called at the end of each draw the vertex fetch carried out
     * (draw holds its vertices), NULL: none */
    void (*on_draw)(struct fake *f);
};

void fake_init(struct fake *f);
void fake_fini(struct fake *f);
/* clears the method log */
void fake_log_reset(struct fake *f);
/* how often method m of subchannel s was written since the last reset, and
 * the value of its n-th write (counting from 0; ~0u if none) */
u32  fake_count(const struct fake *f, u32 subc, u32 mthd);
u32  fake_nth(const struct fake *f, u32 subc, u32 mthd, u32 n);
/* the host memory behind a GPU address */
void *fake_cpu(struct fake *f, gpu_addr a);
/* where texel (x, y) of a block-linear surface of `pitch` bytes a row and
 * Mesa's tile_mode lies, in bytes from its start (the model the blits use) */
u64  fake_surf_off(u32 pitch, u32 bpp, u32 tile_mode, u32 x, u32 y);
/* the same for slice z of a level of a block-linear 3D texture: tile_mode
 * with its depth bits (8-11), `height` the level's rows of texels; from
 * the level's start (Mesa's layout_3d, written independently of
 * pushbuf/g3d_tex.c) */
u64  fake_surf_off3d(u32 pitch, u32 bpp, u32 tile_mode, u32 height, u32 x, u32 y, u32 z);
/* the live buffer objects (BO_FREE not yet called) */
u32  fake_live_bos(void);
/* the live buffer object at GPU address a: its kind, GL_BO_* flags and
 * size; 0, or non-zero (none) */
int  fake_bo_info(gpu_addr a, u32 *kind, u32 *flags, u64 *size);

#endif
