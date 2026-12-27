/* SPDX-License-Identifier: MIT */
/*
 * shadowfb.h - the bookkeeping of the shadow framebuffer: which pages of
 * the VBE modes' linear framebuffer (the window) point at ordinary memory
 * while a DOS program is full screen, and when each is copied to the card
 * (docs/history/plans/shadowfb-plan.md sections 3 to 8 and 11).
 *
 * A page is direct (its page-table entry holds the window's frame, as VMM
 * made it) or shadowed (it holds a pool page's frame). Everything that
 * touches an entry, the card or the pool's memory is behind struct
 * nv50_shadow_port, so the tests run the whole thing against arrays.
 * Portable (CLAUDE.md rule 2), no OS calls, no C library.
 *
 * What the caller keeps to:
 *  - no call runs inside another (the busy flag of the plan's section 5),
 *    and no program runs during one;
 *  - the pool's memory is freed only when nv50_shadow_pool_release says so;
 *  - nothing depends on where in the frame a call comes.
 *
 * Tests: core/tests/test_shadowfb.c, also built with Open Watcom.
 */
#ifndef NV50CORE_SHADOWFB_H
#define NV50CORE_SHADOWFB_H

#include "nv50core/types.h"

#define NV50_SHADOW_PAGES       4096u       /* the window: 16 MiB */
#define NV50_SHADOW_PIECE       64u         /* the pool grows by 256 KB */
#define NV50_SHADOW_VBIOS_PAGES 64u         /* VRAM the VBIOS owns: never zeroed by the driver */
#define NV50_SHADOW_SYNC_MAX    8u          /* BIOS calls a second that may cost a sync-down */
#define NV50_SHADOW_DIRECT      0xFFFFu     /* slot[]: the page is direct */

#define NV50_PTE_P      0x001u
#define NV50_PTE_RW     0x002u
#define NV50_PTE_US     0x004u
#define NV50_PTE_A      0x020u
#define NV50_PTE_D      0x040u
#define NV50_PTE_FRAME  0xFFFFF000u

/* state */
#define NV50_SHADOW_OFF     0u      /* every page direct */
#define NV50_SHADOW_ARMED   1u      /* pages are taken */
#define NV50_SHADOW_HELD    2u      /* direct until the next mode set */
#define NV50_SHADOW_DEAD    3u      /* direct until the restart */

/* why it was held off (HELD) or switched off for good (DEAD) */
#define NV50_SHADOW_C_NONE      0u
#define NV50_SHADOW_C_PTE       1u  /* DEAD: an entry that holds neither the window's nor its pool page's frame */
#define NV50_SHADOW_C_CARD      2u  /* DEAD: the card view does not show the window */
#define NV50_SHADOW_C_MAPPING   3u  /* DEAD: a second mapping of the window */
#define NV50_SHADOW_C_STOP      4u  /* DEAD: Windows goes down */
#define NV50_SHADOW_C_BANK      5u  /* HELD: the program uses the bank window */
#define NV50_SHADOW_C_BIOS      6u  /* HELD: too many BIOS calls that draw */
#define NV50_SHADOW_C_TIMER     7u  /* HELD: the tick cannot be armed */
#define NV50_SHADOW_C_RESTORE   8u  /* no change of state: pages were still shadowed after the VDD's restore */

/* `page` is a page of the window, `slot` a page of the pool. */
struct nv50_shadow_port {
    void *ctx;
    u32  (*pte_read)(void *ctx, u32 page);
    void (*pte_store)(void *ctx, u32 page, u32 pte);        /* the store and its INVLPG */
    void (*card_read)(void *ctx, u32 page, u32 slot);       /* card -> pool, slow */
    void (*card_write)(void *ctx, u32 page, u32 slot);      /* pool -> card */
    void (*zero)(void *ctx, u32 page, u32 slot);            /* zeroes both */
    void (*drain)(void *ctx);                               /* empties the write-combining buffers */
    /* once for each surprise, for the os_err line: `cause` NV50_SHADOW_C_*,
     * page and pte where an entry is the cause (page NV50_SHADOW_PAGES: none) */
    void (*report)(void *ctx, u32 cause, u32 page, u32 pte);
};

struct nv50_shadow {
    struct nv50_shadow_port port;
    u32 window;                     /* the window's physical address */
    u32 state, cause;
    u32 vm;                         /* the VM it is armed or held off for; 0: none */
    nv_bool paused;                 /* the VDD saves or restores: no page is taken */
    nv_bool fresh;                  /* a mode set that clears, and nothing has run since */
    nv_bool keep_pool;              /* an entry is in doubt: the pool is never freed */
    nv_bool pool_full;              /* an allocation failed: no more until the next mode set */
    u32 pend_vm, pend_mode;         /* the 4F02h that is with the VBIOS; pend_vm 0: none */
    u32 count;                      /* entries that hold a pool page's frame */
    u32 limit, pool, nfree;         /* pages: the pool's limit, its size, its free ones */
    u32 bios_ms, bios_n;
    /* for the summary line, since the last arming */
    u32 n_read, n_zero, n_copied, n_down;
    u32 saved[NV50_SHADOW_PAGES];   /* the direct entry of a shadowed page */
    u32 frame[NV50_SHADOW_PAGES];   /* the physical address of a pool page */
    u16 slot[NV50_SHADOW_PAGES];    /* the pool page of a window page */
    u16 free_slot[NV50_SHADOW_PAGES];
};

/* limit_kb: ShadowLfbKB, cut to the window's size. */
void nv50_shadow_init(struct nv50_shadow *s, const struct nv50_shadow_port *port, u32 window_phys, u32 limit_kb);

/* ---- events */

/* INT 10h of a VM, before the VBIOS runs. Leaves the card right for
 * whatever the call does: 4F02h and AH=00h sync down, a call that draws
 * syncs down, 4F05h holds the VM off. ax, bx: the program's. ms: any clock. */
void nv50_shadow_int10(struct nv50_shadow *s, u32 vm, u32 ax, u32 bx, u32 ms);

/* A call that touches no video memory (section 8.1 of the plan). */
nv_bool nv50_shadow_int10_passes(u32 ax);

/* A 4F02h has returned (mini-VDD function 47), the VM owns the display;
 * ok: AX was 004Fh. Arms for a mode with the linear framebuffer. NV_TRUE:
 * newly armed, and this is the moment for nv50_shadow_take_zero. The
 * second notice of one mode set changes nothing. */
nv_bool nv50_shadow_mode_done(struct nv50_shadow *s, u32 vm, nv_bool ok);

/* Around the VDD's save and restore (functions 39 and 40). */
void nv50_shadow_pause(struct nv50_shadow *s);
void nv50_shadow_resume(struct nv50_shadow *s);

/* The VM ended, the switch went off, the desktop comes back. card_newer:
 * the VM no longer owns the display, its pages must not go to the card. */
void nv50_shadow_disarm(struct nv50_shadow *s, nv_bool card_newer);

/* Section 11, for causes the caller finds: down, then HELD or DEAD as the
 * cause says. C_CARD and C_STOP write nothing to the card. */
void nv50_shadow_fail(struct nv50_shadow *s, u32 cause);

/* ---- the pool */

/* Pages the pool may grow by: NV50_SHADOW_PIECE, less at the limit, or 0. */
u32 nv50_shadow_pool_want(const struct nv50_shadow *s);
/* `n` locked pages at these physical addresses. They get the slots from
 * the pool's old size on. Returns the pages accepted (all, or 0). */
u32 nv50_shadow_pool_add(struct nv50_shadow *s, const u32 *frames, u32 n);
/* The allocation failed. */
void nv50_shadow_pool_none(struct nv50_shadow *s);
/* NV_TRUE: no entry holds a pool page (counted, and looked up in all of
 * them), the pool is forgotten and the caller frees it. NV_FALSE: it must
 * stay allocated. */
nv_bool nv50_shadow_pool_release(struct nv50_shadow *s);

/* ---- pages. Each returns the pages it took or copied. */

/* Takes up to `max` direct pages the program has used, reading each from
 * the card. */
u32 nv50_shadow_take_used(struct nv50_shadow *s, u32 max);
/* Takes the direct pages of a range, used or not, reading each. */
u32 nv50_shadow_take_read(struct nv50_shadow *s, u32 first, u32 n);
/* Takes the direct pages of a range without reading: zeroes the page on
 * the card and in the pool. Does nothing unless the mode set just done
 * clears the memory; leaves out the VBIOS's 256 KB and any page whose
 * accessed bit is set. */
u32 nv50_shadow_take_zero(struct nv50_shadow *s, u32 first, u32 n);
/* Copies the dirty shadowed pages of a range to the card and checks every
 * entry of it. The card has the bytes on return. */
u32 nv50_shadow_clean(struct nv50_shadow *s, u32 first, u32 n);

/* The pages a picture touches: `start` in bytes, `pitch` bytes a line,
 * `height` lines. The whole window when a value is implausible. */
void nv50_shadow_range(u32 start, u32 pitch, u32 height, u32 *first, u32 *n);

/* Every invariant, read only: NULL, or what is wrong. */
const char *nv50_shadow_check(const struct nv50_shadow *s);

#endif
