/* SPDX-License-Identifier: MIT */
/* shadowfb.c - the shadow framebuffer's bookkeeping (shadowfb.h). */
#include "shadowfb.h"

#define NO_PAGE NV50_SHADOW_PAGES

/* how pages leave the shadow */
#define DOWN_SYNC       0u      /* dirty pages go to the card first */
#define DOWN_DISCARD    1u      /* nothing is written */

static u32 rd(const struct nv50_shadow *s, u32 page)
{
    return s->port.pte_read(s->port.ctx, page);
}

static void st(struct nv50_shadow *s, u32 page, u32 pte)
{
    s->port.pte_store(s->port.ctx, page, pte);
}

static nv_bool holds(u32 pte, u32 frame)
{
    return (pte & NV50_PTE_P) && (pte & NV50_PTE_FRAME) == frame ? NV_TRUE : NV_FALSE;
}

static u32 window_frame(const struct nv50_shadow *s, u32 page)
{
    return s->window + (page << 12);
}

static u32 clip(u32 first, u32 n)       /* the end of a range inside the window */
{
    if (first >= NV50_SHADOW_PAGES) return first;
    return n > NV50_SHADOW_PAGES - first ? NV50_SHADOW_PAGES : first + n;
}

/* Every shadowed page back to the card's frame. An entry that no longer
 * holds its pool page is left as it is: whoever changed it owns it now.
 * Its pool page may still be in use somewhere, so the pool stays allocated
 * for good. NV_FALSE: there was such an entry (*bad, *bad_pte the first). */
static nv_bool take_down(struct nv50_shadow *s, u32 how, u32 *bad, u32 *bad_pte)
{
    u32 page, slot, pte;
    nv_bool ok = NV_TRUE, wrote = NV_FALSE;
    s->fresh = NV_FALSE;
    if (!s->count) return NV_TRUE;
    s->n_down++;
    for (page = 0; page < NV50_SHADOW_PAGES && s->count; page++) {
        slot = s->slot[page];
        if (slot == NV50_SHADOW_DIRECT) continue;
        pte = rd(s, page);
        if (holds(pte, s->frame[slot])) {
            /* the entry first: a write after this goes to the card */
            st(s, page, s->saved[page]);
            if (how == DOWN_SYNC && (pte & NV50_PTE_D)) {
                s->port.card_write(s->port.ctx, page, slot);
                s->n_copied++;
                wrote = NV_TRUE;
            }
            s->free_slot[s->nfree++] = (u16)slot;
        } else {
            if (ok) {
                *bad = page;
                *bad_pte = pte;
            }
            ok = NV_FALSE;
            s->keep_pool = NV_TRUE;
            /* the dirty bit is lost with the entry. The pool page is the
             * newest the driver knows, unless the program is back on the card */
            if (how == DOWN_SYNC && !holds(pte, window_frame(s, page))) {
                s->port.card_write(s->port.ctx, page, slot);
                s->n_copied++;
                wrote = NV_TRUE;
            }
        }
        s->slot[page] = NV50_SHADOW_DIRECT;
        s->count--;
    }
    if (wrote) s->port.drain(s->port.ctx);
    return ok;
}

static void die(struct nv50_shadow *s, u32 cause, u32 page, u32 pte)
{
    s->state = NV50_SHADOW_DEAD;
    s->cause = cause;
    s->pend_vm = 0;
    s->port.report(s->port.ctx, cause, page, pte);
}

/* A surprise in an entry: all of it down, and off until the restart. */
static void bad_entry(struct nv50_shadow *s, u32 page, u32 pte)
{
    u32 p = 0, v = 0;
    take_down(s, DOWN_SYNC, &p, &v);
    die(s, NV50_SHADOW_C_PTE, page, pte);
}

/* NV_FALSE: it met a changed entry and the shadow is off until the restart. */
static nv_bool down(struct nv50_shadow *s, u32 how)
{
    u32 page = NO_PAGE, pte = 0;
    if (take_down(s, how, &page, &pte)) return NV_TRUE;
    if (s->state != NV50_SHADOW_DEAD) die(s, NV50_SHADOW_C_PTE, page, pte);
    return NV_FALSE;
}

/* Every entry must be the window's; then no page counts as used. */
static nv_bool clear_used(struct nv50_shadow *s)
{
    u32 page, pte;
    for (page = 0; page < NV50_SHADOW_PAGES; page++) {
        pte = rd(s, page);
        if (!holds(pte, window_frame(s, page))) {
            bad_entry(s, page, pte);
            return NV_FALSE;
        }
    }
    for (page = 0; page < NV50_SHADOW_PAGES; page++) {
        pte = rd(s, page);
        if (pte & (NV50_PTE_A | NV50_PTE_D)) st(s, page, pte & ~(NV50_PTE_A | NV50_PTE_D));
    }
    return NV_TRUE;
}

void nv50_shadow_init(struct nv50_shadow *s, const struct nv50_shadow_port *port, u32 window_phys, u32 limit_kb)
{
    u32 i;
    s->port = *port;
    s->window = window_phys;
    s->state = NV50_SHADOW_OFF;
    s->cause = NV50_SHADOW_C_NONE;
    s->vm = s->pend_vm = s->pend_mode = 0;
    s->paused = s->fresh = s->keep_pool = s->pool_full = NV_FALSE;
    s->count = s->pool = s->nfree = 0;
    s->limit = limit_kb / 4u;
    if (s->limit > NV50_SHADOW_PAGES) s->limit = NV50_SHADOW_PAGES;
    s->bios_ms = s->bios_n = 0;
    s->n_read = s->n_zero = s->n_copied = s->n_down = 0;
    for (i = 0; i < NV50_SHADOW_PAGES; i++) {
        s->saved[i] = s->frame[i] = 0;
        s->slot[i] = NV50_SHADOW_DIRECT;
        s->free_slot[i] = 0;
    }
}

/* ------------------------------------------------------------ events */

void nv50_shadow_fail(struct nv50_shadow *s, u32 cause)
{
    nv_bool dead = cause < NV50_SHADOW_C_BANK ? NV_TRUE : NV_FALSE;
    if (s->state == NV50_SHADOW_DEAD) return;
    if (cause == NV50_SHADOW_C_STOP) s->keep_pool = NV_TRUE;
    if (!down(s, cause == NV50_SHADOW_C_CARD || cause == NV50_SHADOW_C_STOP ? DOWN_DISCARD : DOWN_SYNC)) return;
    if (dead) {
        die(s, cause, NO_PAGE, 0);
    } else if (s->state == NV50_SHADOW_ARMED) {
        s->state = NV50_SHADOW_HELD;
        s->cause = cause;
        s->port.report(s->port.ctx, cause, NO_PAGE, 0);
    }
}

void nv50_shadow_disarm(struct nv50_shadow *s, nv_bool card_newer)
{
    s->pend_vm = 0;
    s->paused = NV_FALSE;
    if (!down(s, card_newer ? DOWN_DISCARD : DOWN_SYNC) || s->state == NV50_SHADOW_DEAD) return;
    s->state = NV50_SHADOW_OFF;
    s->vm = 0;
}

/* Calls that touch no video memory (section 8.1 of the plan). */
static nv_bool int10_passes(u32 ax)
{
    u32 ah = (ax >> 8) & 0xFFu, al = ax & 0xFFu;
    if (ah == 0x4Fu)
        return al == 0x00u || al == 0x01u || al == 0x03u || al == 0x04u || (al >= 0x07u && al <= 0x0Au) ? NV_TRUE : NV_FALSE;
    return (ah >= 0x01u && ah <= 0x03u) || ah == 0x0Fu || ah == 0x10u || ah == 0x12u || ah == 0x1Au ? NV_TRUE : NV_FALSE;
}

void nv50_shadow_int10(struct nv50_shadow *s, u32 vm, u32 ax, u32 bx, u32 ms)
{
    ax &= 0xFFFFu;
    if (s->state == NV50_SHADOW_DEAD) return;
    if (ax == 0x4F02u) {
        if (!down(s, DOWN_SYNC)) return;
        s->pend_vm = vm;
        s->pend_mode = bx & 0xFFFFu;
        return;
    }
    if (vm != s->vm || !vm) return;
    if (ax < 0x0100u) {                         /* AH=00h: a text or VGA mode */
        nv50_shadow_disarm(s, NV_FALSE);
        return;
    }
    /* the VDD's own calls while it saves and restores: every page is direct */
    if (s->state != NV50_SHADOW_ARMED || s->paused || int10_passes(ax)) return;
    if (ax == 0x4F05u) {
        nv50_shadow_fail(s, NV50_SHADOW_C_BANK);
        return;
    }
    s->fresh = NV_FALSE;
    if (!s->count) return;
    if (!down(s, DOWN_SYNC)) return;
    if (!s->bios_n || ms - s->bios_ms >= 1000u) {
        s->bios_ms = ms;
        s->bios_n = 0;
    }
    if (++s->bios_n > NV50_SHADOW_SYNC_MAX) nv50_shadow_fail(s, NV50_SHADOW_C_BIOS);
}

nv_bool nv50_shadow_mode_done(struct nv50_shadow *s, u32 vm, nv_bool ok)
{
    u32 mode = s->pend_mode;
    if (s->state == NV50_SHADOW_DEAD || !vm || s->pend_vm != vm) return NV_FALSE;
    s->pend_vm = 0;
    if (!ok || !(mode & 0x4000u) || (mode & 0x1FFu) < 0x100u) {
        nv50_shadow_disarm(s, NV_FALSE);
        return NV_FALSE;
    }
    if (!down(s, DOWN_SYNC) || !clear_used(s)) return NV_FALSE;
    s->state = NV50_SHADOW_ARMED;
    s->cause = NV50_SHADOW_C_NONE;
    s->vm = vm;
    s->paused = s->pool_full = NV_FALSE;
    s->fresh = (mode & 0x8000u) ? NV_FALSE : NV_TRUE;
    s->bios_n = 0;
    s->n_read = s->n_zero = s->n_copied = s->n_down = 0;
    return NV_TRUE;
}

void nv50_shadow_pause(struct nv50_shadow *s)
{
    s->paused = NV_TRUE;
    down(s, DOWN_SYNC);
}

void nv50_shadow_resume(struct nv50_shadow *s)
{
    s->paused = NV_FALSE;
    if (s->count) {                             /* cannot be: no page is taken while paused */
        s->port.report(s->port.ctx, NV50_SHADOW_C_RESTORE, NO_PAGE, s->count);
        if (!down(s, DOWN_DISCARD)) return;
    }
    s->fresh = NV_FALSE;
    if (s->state == NV50_SHADOW_ARMED) clear_used(s);
}

/* ------------------------------------------------------------ the pool */

u32 nv50_shadow_pool_want(const struct nv50_shadow *s)
{
    if (s->state != NV50_SHADOW_ARMED || s->paused || s->pool_full) return 0;
    if (s->nfree >= NV50_SHADOW_PIECE || s->pool >= s->limit) return 0;
    return NV_MIN(NV50_SHADOW_PIECE, s->limit - s->pool);
}

u32 nv50_shadow_pool_add(struct nv50_shadow *s, const u32 *frames, u32 n)
{
    u32 i;
    if (n > s->limit || s->pool > s->limit - n) return 0;
    for (i = 0; i < n; i++)                     /* a page of the window as a pool page would hide itself */
        if ((frames[i] & 0xFFFu) || !frames[i] || frames[i] - s->window < (NV50_SHADOW_PAGES << 12)) return 0;
    /* the lowest slot is handed out first */
    for (i = s->nfree; i > 0; i--) s->free_slot[i - 1 + n] = s->free_slot[i - 1];
    for (i = 0; i < n; i++) {
        s->frame[s->pool + i] = frames[i];
        s->free_slot[n - 1 - i] = (u16)(s->pool + i);
    }
    s->pool += n;
    s->nfree += n;
    return n;
}

void nv50_shadow_pool_none(struct nv50_shadow *s)
{
    s->pool_full = NV_TRUE;
}

nv_bool nv50_shadow_pool_release(struct nv50_shadow *s)
{
    u32 page;
    if (s->count || s->keep_pool || s->nfree != s->pool) return NV_FALSE;
    if (!s->pool) return NV_TRUE;
    for (page = 0; page < NV50_SHADOW_PAGES; page++) {
        u32 pte = rd(s, page);
        if (!holds(pte, window_frame(s, page))) {
            s->keep_pool = NV_TRUE;
            if (s->state != NV50_SHADOW_DEAD) die(s, NV50_SHADOW_C_PTE, page, pte);
            return NV_FALSE;
        }
    }
    s->pool = s->nfree = 0;
    return NV_TRUE;
}

/* ------------------------------------------------------------ pages */

static nv_bool may_take(const struct nv50_shadow *s)
{
    return s->state == NV50_SHADOW_ARMED && !s->paused && s->nfree ? NV_TRUE : NV_FALSE;
}

/* The pool page has the card's content: point the entry at it. */
static void swap_in(struct nv50_shadow *s, u32 page, u32 pte, u32 slot)
{
    s->saved[page] = pte & ~(NV50_PTE_A | NV50_PTE_D);
    s->slot[page] = (u16)slot;
    s->nfree--;
    s->count++;                                 /* before the store: never too low */
    st(s, page, s->frame[slot] | (pte & (NV50_PTE_P | NV50_PTE_RW | NV50_PTE_US)));
}

#define TAKE_USED   0u
#define TAKE_ALL    1u
#define TAKE_ZERO   2u

static u32 take(struct nv50_shadow *s, u32 first, u32 end, u32 max, u32 how)
{
    u32 page, pte, slot, n = 0;
    if (!may_take(s)) return 0;
    for (page = first; page < end && n < max && s->nfree; page++) {
        if (s->slot[page] != NV50_SHADOW_DIRECT) continue;
        pte = rd(s, page);
        if (!holds(pte, window_frame(s, page))) {
            bad_entry(s, page, pte);
            return n;
        }
        if (how == TAKE_USED && !(pte & NV50_PTE_A)) continue;
        if (how == TAKE_ZERO && (pte & NV50_PTE_A)) continue;
        /* what was written through the window may still wait in a
         * write-combining buffer, which the card view does not see */
        if (!n) s->port.drain(s->port.ctx);
        slot = s->free_slot[s->nfree - 1];
        if (how == TAKE_ZERO) s->port.zero(s->port.ctx, page, slot);
        else s->port.card_read(s->port.ctx, page, slot);
        swap_in(s, page, pte, slot);
        n++;
    }
    if (how == TAKE_ZERO) {
        s->n_zero += n;
        if (n) s->port.drain(s->port.ctx);
    } else {
        s->n_read += n;
    }
    return n;
}

u32 nv50_shadow_take_used(struct nv50_shadow *s, u32 max)
{
    s->fresh = NV_FALSE;                        /* a sync point: the program has run */
    return take(s, 0, NV50_SHADOW_PAGES, max, TAKE_USED);
}

u32 nv50_shadow_take_read(struct nv50_shadow *s, u32 first, u32 n)
{
    return take(s, first, clip(first, n), NV50_SHADOW_PAGES, TAKE_ALL);
}

u32 nv50_shadow_take_zero(struct nv50_shadow *s, u32 first, u32 n)
{
    u32 end = clip(first, n);
    if (!s->fresh) return 0;
    if (first < NV50_SHADOW_VBIOS_PAGES) first = NV50_SHADOW_VBIOS_PAGES;
    return take(s, first, end, NV50_SHADOW_PAGES, TAKE_ZERO);
}

u32 nv50_shadow_clean(struct nv50_shadow *s, u32 first, u32 n)
{
    u32 page, end = clip(first, n), pte, slot, done = 0;
    s->fresh = NV_FALSE;
    if (s->state != NV50_SHADOW_ARMED || s->paused) return 0;
    for (page = first; page < end; page++) {
        slot = s->slot[page];
        pte = rd(s, page);
        if (!holds(pte, slot == NV50_SHADOW_DIRECT ? window_frame(s, page) : s->frame[slot])) {
            if (done) s->port.drain(s->port.ctx);
            bad_entry(s, page, pte);            /* the rest is copied on the way down */
            return done;
        }
        if (slot == NV50_SHADOW_DIRECT || !(pte & NV50_PTE_D)) continue;
        /* the bit before the copy: a write after this sets it again */
        st(s, page, pte & ~NV50_PTE_D);
        s->port.card_write(s->port.ctx, page, slot);
        s->n_copied++;
        done++;
    }
    if (done) s->port.drain(s->port.ctx);
    return done;
}

void nv50_shadow_range(u32 start, u32 pitch, u32 height, u32 *first, u32 *n)
{
    u32 size = NV50_SHADOW_PAGES << 12, bytes;
    *first = 0;
    *n = NV50_SHADOW_PAGES;
    if (!pitch || !height || pitch > 0x8000u || height > 0x2000u || start >= size) return;
    bytes = pitch * height;
    if (bytes > size - start) return;
    *first = start >> 12;
    *n = ((start + bytes - 1u) >> 12) - *first + 1u;
}

const char *nv50_shadow_check(const struct nv50_shadow *s)
{
    u32 page, i, n = 0;
    for (page = 0; page < NV50_SHADOW_PAGES; page++) {
        u32 pte = rd(s, page), slot = s->slot[page];
        if (slot == NV50_SHADOW_DIRECT) {
            if (!holds(pte, window_frame(s, page))) return "a direct page's entry does not hold the window's frame";
            continue;
        }
        n++;
        if (slot >= s->pool) return "a shadowed page has no pool page";
        if (!holds(pte, s->frame[slot])) return "a shadowed page's entry does not hold its pool page's frame";
        if (!holds(s->saved[page], window_frame(s, page))) return "a saved entry does not hold the window's frame";
    }
    if (n != s->count) return "the count of shadowed pages is wrong";
    if (s->pool > s->limit) return "the pool is above its limit";
    if (!s->keep_pool && n + s->nfree != s->pool) return "a pool page is lost";
    for (i = 0; i < s->nfree; i++)
        if (s->free_slot[i] >= s->pool) return "a free pool page is outside the pool";
    if (n && (s->state != NV50_SHADOW_ARMED || s->paused)) return "pages are shadowed while none may be";
    return NULL;
}
