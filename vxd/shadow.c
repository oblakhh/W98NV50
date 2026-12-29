/* SPDX-License-Identifier: MIT */
/*
 * shadow.c - the shadow framebuffer's Windows side (ShadowLfb, default 1;
 * docs/history/plans/shadowfb-plan.md): while a DOS program is full screen in a
 * VBE mode with the linear framebuffer, the page-table entries of the
 * window it draws into point at ordinary memory. Which pages, and when
 * each is copied to the card, is core/shadowfb.c's business. Here are the
 * entries, the memory, the card view and the events:
 *
 *  - INT 10h before the VBIOS runs (Hook_V86_Int_Chain): a mode set or a
 *    call that draws gets the card as the program left it;
 *  - the mini-VDD functions 47 (a VBE call is done), 39 and 40 (around the
 *    VDD's save and restore), 43 (a switch to the background begins), 6
 *    (the desktop comes back), 48;
 *  - the CRTC trap of minivdd.c: a display start (vxd_shadow_flip) and the
 *    bank registers (vxd_shadow_bank);
 *  - a time-out once a frame: pages the program has begun to use are
 *    taken, and what it drew into the page on show is copied.
 *
 * The DWORD ShadowLfb 0 in the settings key turns all of it off.
 * With 0 no page table is mapped, no function and no interrupt is hooked
 * and no time-out runs. core/shadowfb.c allows no call inside another:
 * sh_busy, which the time-out respects, sees to that.
 */
#include "vxd.h"
#include "vxdlog.h"
#include "shadowfb.h"
#include "disp/disp.h"
#include "hw/nv50_regs_extra.h"

#define SH_TICK_MS      16u         /* about a frame of the VBIOS's 60 Hz rasters */
#define SH_TAKE_US      1500u       /* a tick reads pages from the card no longer than this: at least one */
#define SH_43_TICKS     60u         /* a switch the VDD announced (43) and did not begin (39): forgotten after so many ticks */
#define WIN_PAGES       NV50_SHADOW_PAGES
#define PIECES          (NV50_SHADOW_PAGES / NV50_SHADOW_PIECE)

nv_bool vxd_shadow_on;              /* the hooks do something */
static struct nv50_shadow sh;
static struct nv50_core *sh_core;
static nv_bool sh_ready, sh_failed; /* the page tables are mapped and the hooks are in, or cannot be */
static volatile u32 sh_busy;
static nv_bool sh_off;              /* ShadowLfb 0 came while sh_busy: end() does it */
static u32 sh_kb, sh_test;
static u32 sh_lin;                  /* the window's linear address */
static u32 *sh_pt[5];               /* its page tables */
static u32 sh_piece_lin[PIECES], sh_piece_h[PIECES], sh_pieces;
static u32 sh_timer;
static nv_bool sh_draws;            /* the VM's last INT 10h is one that touches video memory */
static nv_bool sh_away;             /* the desktop is up: the VM is in the background */
static nv_bool sh_back;             /* the VDD has set the mode for the VM's return, the restore follows */
static u8  sh_used[WIN_PAGES / 8u]; /* the pages the program had used when it went to the background */
static u32 sh_wait39;               /* paused by 43: ticks left until that is forgotten */
static u32 sh_first, sh_n;          /* the pages on show */

/* the summary line: since the last arming */
enum { DN_MODE, DN_BIOS, DN_SAVE, DN_DESKTOP, DN_END, DN_FAIL, DN_COUNT };
static nv_bool sh_live;             /* armed, and no summary yet */
static u32 sh_down[DN_COUNT], sh_ticks, sh_skipped, sh_slow, sh_flips, sh_flip_pages, sh_tick_pages, sh_flip_us, sh_tick_us;
static u32 sh_vm;                   /* the VM of the summary */
static u32 sh_arms, sh_checked, sh_wrong, sh_cursor;

/* ------------------------------------------------------------ the CPU */
u32 sh_cr3(void);
#pragma aux sh_cr3 = "mov eax, cr3" value [eax] modify exact [eax];
void sh_invlpg(u32 lin);
#pragma aux sh_invlpg = "invlpg [eax]" parm [eax] modify exact [];
void sh_movsd(u32 dst, u32 src, u32 dwords);
#pragma aux sh_movsd = "cld" "rep movsd" parm [edi] [esi] [ecx] modify exact [edi esi ecx];
void sh_stosd(u32 dst, u32 v, u32 dwords);
#pragma aux sh_stosd = "cld" "rep stosd" parm [edi] [eax] [ecx] modify exact [edi ecx];

/* Hook_V86_Int_Chain (VMM 0041h): EAX = the interrupt, ESI = the hook;
 * carry when it is refused */
u32 sh_hook_v86(u32 n, void (*proc)(void));
#pragma aux sh_hook_v86 = 0xCD 0x20 0x41 0x00 0x01 0x00 0x0F 0x92 0xC0 0x0F 0xB6 0xC0 parm [eax] [esi] value [eax] \
    modify exact [eax];

/* ------------------------------------------------------------ the port */
static u32 *entry_of(u32 page)
{
    u32 l = sh_lin + (page << 12);
    return &sh_pt[(l >> 22) - (sh_lin >> 22)][(l >> 12) & 0x3FFu];
}

static u32 card_at(u32 page) { return (u32)sh_core->bar1.cpu + (page << 12); }
static u32 pool_at(u32 slot) { return sh_piece_lin[slot / NV50_SHADOW_PIECE] + ((slot % NV50_SHADOW_PIECE) << 12); }

static u32 p_pte_read(void *ctx, u32 page) { (void)ctx; return *(volatile u32 *)entry_of(page); }

static void p_pte_store(void *ctx, u32 page, u32 pte)
{
    (void)ctx;
    *(volatile u32 *)entry_of(page) = pte;
    sh_invlpg(sh_lin + (page << 12));
}

static void p_card_read(void *ctx, u32 page, u32 slot) { (void)ctx; sh_movsd(pool_at(slot), card_at(page), 1024); }
static void p_card_write(void *ctx, u32 page, u32 slot) { (void)ctx; sh_movsd(card_at(page), pool_at(slot), 1024); }

static void p_zero(void *ctx, u32 page, u32 slot)
{
    (void)ctx;
    sh_stosd(pool_at(slot), 0, 1024);
    sh_stosd(card_at(page), 0, 1024);
}

static void p_drain(void *ctx) { (void)ctx; os_wmb(); }

static void p_report(void *ctx, u32 cause, u32 page, u32 pte)
{
    static const char *const why[9] = {
        "?", "an entry holds neither the window's page nor the driver's", "the card view does not show the window",
        "a second mapping of the window", "Windows goes down", "the program uses the bank window",
        "too many BIOS calls that draw", "the time-out was refused", "pages were still shadowed after the VDD's restore"
    };
    (void)ctx;
    if (cause == NV50_SHADOW_C_STOP) return;
    if (page < WIN_PAGES) {
        os_err("shadow: page %u, entry %08x: %s", page, pte, why[cause < 9 ? cause : 0]);
    } else if (cause == NV50_SHADOW_C_BANK || cause == NV50_SHADOW_C_BIOS) {
        os_warn("shadow: vm %08x: %s: direct until its next mode set", sh.vm, why[cause]);
    } else {
        os_err("shadow: %s (%u)", why[cause < 9 ? cause : 0], pte);
    }
    if (sh.state == NV50_SHADOW_DEAD) os_err("shadow: off until the restart");
}

/* ------------------------------------------------------------ the pool */

/* The whole limit at once: the mode set that clears memory is the one
 * moment to take pages without reading them (the plan's 3.4). */
static void pool_fill(void)
{
    static u32 frames[NV50_SHADOW_PIECE];
    u32 n, i, lin;
    while ((n = nv50_shadow_pool_want(&sh)) == NV50_SHADOW_PIECE && sh_pieces < PIECES) {
        unsigned long long r = vmm_page_allocate(n, PG_SYS, 0, 0, 0, 0, NULL, PAGEFIXED);
        lin = (u32)(r >> 32);
        if (!(u32)r || !lin) break;
        if (!vmm_copy_page_table(lin >> 12, n, frames, 0)) n = 0;
        for (i = 0; i < n; i++) {
            if (!(frames[i] & NV50_PTE_P)) n = 0;
            frames[i] &= NV50_PTE_FRAME;
        }
        sh_piece_lin[sh_pieces] = lin;
        sh_piece_h[sh_pieces] = (u32)r;
        if (!n || nv50_shadow_pool_add(&sh, frames, n) != n) {
            os_err("shadow: the frames of the pool's piece at %08x are not usable (first %08x)", lin, frames[0]);
            vmm_page_free((u32)r, 0);
            break;
        }
        sh_pieces++;
    }
    if (sh.pool < sh.limit) {
        nv50_shadow_pool_none(&sh);
        os_warn("shadow: %u of %u KB of memory: the pages beyond stay direct", sh.pool * 4u, sh.limit * 4u);
    }
}

/* Not from a time-out: _PageFree. */
static void pool_free(void)
{
    if (!sh_pieces || sh.state == NV50_SHADOW_ARMED || sh.state == NV50_SHADOW_HELD) return;
    if (!nv50_shadow_pool_release(&sh)) return;
    while (sh_pieces) {
        sh_pieces--;
        vmm_page_free(sh_piece_h[sh_pieces], 0);
    }
}

/* ------------------------------------------------------------ ShadowLfbTest
 * Compares clean shadowed pages with the card: `max` of them from where the
 * last look ended. A page the program has written since is not looked at. */
static void verify(u32 first, u32 n, u32 max)
{
    u32 k, i, page, slot;
    if (first >= WIN_PAGES || !n) return;
    if (n > WIN_PAGES - first) n = WIN_PAGES - first;
    for (k = 0; k < n && max; k++) {
        page = first + (sh_cursor + k) % n;
        slot = sh.slot[page];
        if (slot == NV50_SHADOW_DIRECT || (*entry_of(page) & NV50_PTE_D)) continue;
        max--;
        sh_checked++;
        for (i = 0; i < 1024; i++) {
            u32 a = ((volatile u32 *)pool_at(slot))[i], b = ((volatile u32 *)card_at(page))[i];
            if (a == b) continue;
            if (sh_wrong++ < 8u)
                os_err("shadow: TEST: page %u differs at %03x: the shadow %08x, the card %08x", page, i * 4u, a, b);
            break;
        }
    }
    sh_cursor += k;
}

/* ------------------------------------------------------------ the summary */
static void summary(const char *why)
{
    if (!sh_live) return;
    sh_live = NV_FALSE;
    os_info("shadow: vm %08x: ended (%s): %u KB of memory; pages zeroed %u, read %u, copied %u; taken back %u times (mode set "
            "%u, BIOS call %u, save %u, desktop %u, end %u, trouble %u)", sh_vm, why, sh.pool * 4u, sh.n_zero, sh.n_read,
            sh.n_copied, sh.n_down, sh_down[DN_MODE], sh_down[DN_BIOS], sh_down[DN_SAVE], sh_down[DN_DESKTOP], sh_down[DN_END],
            sh_down[DN_FAIL]);
    os_info("shadow: %u flips copied %u pages, the longest copy %u us; %u ticks copied %u pages, the longest %u us, %u over 2 "
            "ms, %u left out", sh_flips, sh_flip_pages, sh_flip_us, sh_ticks, sh_tick_pages, sh_tick_us, sh_slow, sh_skipped);
    if (sh_test) os_info("shadow: TEST: %u pages compared with the card, %u wrong", sh_checked, sh_wrong);
}

/* Around every event: count what it took back, and say so when it ended the shadow. */
static u32 ev_down;
/* SETTINGS_SET can come in where an event gives up the CPU: function 47
 * allocates the memory. The switch then waits for the event's end, or the
 * program would draw into memory that nothing copies to the card. */
static void switch_off(void);
static void begin(void) { sh_busy++; ev_down = sh.n_down; }
static void end(u32 dn, const char *why)
{
    if (sh_live && sh.n_down != ev_down) sh_down[dn] += sh.n_down - ev_down;
    if (sh_live && sh.state != NV50_SHADOW_ARMED) summary(why);
    sh_busy--;
    if (sh_off && !sh_busy) switch_off();
}

/* ------------------------------------------------------------ the pages on show */
static u32 mirror(u32 index) { return (nv_rd32(sh_core, 0x619400u + (index & ~3u)) >> ((index & 3u) * 8u)) & 0xFFu; }

/* start: in bytes. The pitch is CR13's, its upper bits CR3B's. The height is the mode's (CR12 with
 * its two bits in CR07) or the picture's in head 0's raster, whichever is
 * more: the VBIOS may scale either way. */
static void visible(u32 start)
{
    u32 pitch = (mirror(0x13) | mirror(0x3B) << 8) * 8u;
    u32 h = (nv_rd32(sh_core, NV_PDISPLAY_HEAD_VBLANK_START(0) + 4) >> 16) - (nv_rd32(sh_core, NV_PDISPLAY_HEAD_VBLANK_END(0) + 4) >> 16);
    u32 cr7 = mirror(0x07), v = (mirror(0x12) | (cr7 & 0x02u) << 7 | (cr7 & 0x40u) << 3) + 1u;
    if (h < v || h > 0x2000u) h = v;
    nv50_shadow_range(start, pitch, h, &sh_first, &sh_n);
}

static u32 start_on_card(void)
{
    return (mirror(0x0C) << 8 | mirror(0x0D) | mirror(0x35) << 16) * 4u;
}

/* ------------------------------------------------------------ the tick */
static void tick_entry(void);

static nv_bool tick_arm(void)
{
    if (!sh_timer) sh_timer = vmm_set_global_time_out(SH_TICK_MS, 0, tick_entry);
    return sh_timer ? NV_TRUE : NV_FALSE;
}

/* the VM is inside its video BIOS (V86 mode, segment C000h and up) */
static nv_bool in_bios(u32 vm)
{
    const struct client_regs *r = (const struct client_regs *)((const u32 *)vm)[2];     /* CB_Client_Pointer */
    return (r->eflags & 0x20000u) && r->cs >= 0xC000u ? NV_TRUE : NV_FALSE;
}

void __cdecl nv50vxd_shadow_tick(void);
void __cdecl nv50vxd_shadow_tick(void)
{
    u64 t0;
    u32 us;
    sh_timer = 0;
    if (!vxd_shadow_on || sh.state != NV50_SHADOW_ARMED || sh_away) return;
    if (!sh_busy && sh_wait39 && !--sh_wait39 && sh.paused) {       /* the switch did not come */
        os_info("shadow: a switch to the background was announced and did not come");
        sh_busy++;
        nv50_shadow_resume(&sh);
        sh_busy--;
    }
    if (sh_busy || sh.paused || (sh_draws && in_bios(sh.vm))) {
        if (!sh_skipped++ && !sh_busy && !sh.paused) {
            const struct client_regs *r = (const struct client_regs *)((const u32 *)sh.vm)[2];
            os_info("shadow: the first tick inside the BIOS: %04x:%04x eax %08x", r->cs, r->eip & 0xFFFFu, r->eax);
        }
    } else if (vxd_minivdd_crtc_vm() != sh.vm) {
        os_err("shadow: vm %08x lost the display and no call said so", sh.vm);
        begin();
        nv50_shadow_pause(&sh);
        sh_away = NV_TRUE;
        end(DN_FAIL, "the display was lost");
        return;
    } else {
        begin();
        t0 = os_time_us();
        while (nv50_shadow_take_used(&sh, 1) && (u32)(os_time_us() - t0) < SH_TAKE_US) ;
        visible(start_on_card());
        sh_tick_pages += nv50_shadow_clean(&sh, sh_first, sh_n);
        us = (u32)(os_time_us() - t0);
        sh_ticks++;
        if (us > 2000u) sh_slow++;
        if (us > sh_tick_us) sh_tick_us = us;
        if (sh_test) verify(sh_first, sh_n, sh_test);
        end(DN_FAIL, "trouble at a tick");
    }
    if (sh.state == NV50_SHADOW_ARMED && !tick_arm()) {
        begin();
        nv50_shadow_fail(&sh, NV50_SHADOW_C_TIMER);
        end(DN_FAIL, "no time-out");
    }
}
__declspec(naked) static void tick_entry(void)
{
    _asm { pushad } _asm { call nv50vxd_shadow_tick } _asm { popad } _asm { ret }
}

/* ------------------------------------------------------------ the CRTC trap (minivdd.c) */

/* the display start is about to be written: its picture goes to the card first */
void vxd_shadow_flip(u32 vm, u32 start)
{
    u64 t0;
    u32 us;
    if (sh_busy || sh.state != NV50_SHADOW_ARMED || vm != sh.vm || sh.paused) return;
    begin();
    t0 = os_time_us();
    visible(start * 4u);
    sh_flip_pages += nv50_shadow_clean(&sh, sh_first, sh_n);
    us = (u32)(os_time_us() - t0);
    sh_flips++;
    if (us > sh_flip_us) sh_flip_us = us;
    if (sh_test) verify(sh_first, sh_n, sh_test);
    end(DN_FAIL, "trouble at a flip");
}

/* CR1C to CR1F, the bank of the A0000h window. The VBIOS's own writes come
 * with an INT 10h the hook below has seen. */
void vxd_shadow_bank(u32 vm)
{
    if (sh_busy || sh.state != NV50_SHADOW_ARMED || vm != sh.vm || sh.paused || sh.pend_vm || in_bios(vm)) return;
    begin();
    nv50_shadow_fail(&sh, NV50_SHADOW_C_BANK);
    end(DN_FAIL, "the bank window");
}

/* ------------------------------------------------------------ INT 10h */
void __cdecl nv50vxd_shadow_int10(u32 vm, struct client_regs *r);
void __cdecl nv50vxd_shadow_int10(u32 vm, struct client_regs *r)
{
    u32 ax = r->eax & 0xFFFFu;
    if (!vxd_shadow_on || sh_busy) return;
    if (vm == sh.vm || ax == 0x4F02u) sh_draws = !nv50_shadow_int10_passes(ax);
    begin();
    nv50_shadow_int10(&sh, vm, ax, r->ebx & 0xFFFFu, (u32)(os_time_us() / 1000u));
    end(ax == 0x4F02u || ax < 0x100u ? DN_MODE : DN_BIOS, ax < 0x100u ? "a mode set" : "a BIOS call");
}
/* carry set: the next hook and the VM's own handler run as without this */
__declspec(naked) static void int10_entry(void)
{
    _asm {
        pushad
        push    ebp
        push    ebx
        call    nv50vxd_shadow_int10
        add     esp, 8
        popad
        stc
        ret
    }
}

/* ------------------------------------------------------------ the mini-VDD functions */

/* Before the VDD's save: which pages the program has used, since its own
 * mode set (it may go twice before it comes back). After its
 * restore they are read back in one go, about a second for a game of seven
 * pages. By use, a few a tick, it would be slow for ten. */
static void used_note(void)
{
    u32 i;
    for (i = 0; i < WIN_PAGES; i++)
        if (sh.slot[i] != NV50_SHADOW_DIRECT && (*entry_of(i) & NV50_PTE_A)) sh_used[i >> 3] |= (u8)(1u << (i & 7u));
}

static void used_take(void)
{
    u32 i, n = 0;
    u64 t0 = os_time_us();
    for (i = 0; i < WIN_PAGES; i++) if (sh_used[i >> 3] & (1u << (i & 7u))) n += nv50_shadow_take_read(&sh, i, 1);
    os_info("shadow: vm %08x is back: %u pages read in %u us", sh.vm, n, (u32)(os_time_us() - t0));
}

/* the card view: a few words of direct pages through the window and BAR1 */
static nv_bool view_ok(void)
{
    u32 page, i;
    os_wmb();
    for (page = 0; page < WIN_PAGES; page += 511u)
        for (i = 0; i < 1024u; i += 341u)
            if (((volatile u32 *)(sh_lin + (page << 12)))[i] != ((volatile u32 *)card_at(page))[i]) return NV_FALSE;
    return NV_TRUE;
}

static void mode_done(u32 vm, nv_bool ok)
{
    u32 mode = sh.pend_mode, used = 0, i;
    nv_bool back = sh_away && sh.vm == vm && (mode & 0x8000u) ? NV_TRUE : NV_FALSE;     /* the VDD's own, for the return */
    u64 t0;
    if (sh.pend_vm != vm) return;                       /* the second notice, or none of ours */
    if (ok && vxd_minivdd_flip_vm() != vm) {            /* not on the display yet: what comes later is not the first notice */
        sh.pend_mode |= 0x8000u;
        return;
    }
    if (sh_live) summary("another mode set");
    if (!nv50_shadow_mode_done(&sh, vm, ok)) return;
    t0 = os_time_us();
    ev_down = sh.n_down;                                /* counted from 0 again */
    sh_live = NV_TRUE;
    sh_vm = vm;
    sh_back = back;
    if (!back) os_memset(sh_used, 0, sizeof sh_used);
    sh_away = NV_FALSE;
    sh_wait39 = 0;
    os_memset(sh_down, 0, sizeof sh_down);
    sh_ticks = sh_skipped = sh_slow = sh_flips = sh_flip_pages = sh_tick_pages = sh_flip_us = sh_tick_us = 0;
    sh_checked = sh_wrong = sh_cursor = 0;
    if (!view_ok()) {
        nv50_shadow_fail(&sh, NV50_SHADOW_C_CARD);
        return;
    }
    /* the words just read set the accessed bits of nine pages: the program did not */
    for (i = 0; i < WIN_PAGES; i += 511u) p_pte_store(NULL, i, *entry_of(i) & ~(NV50_PTE_A | NV50_PTE_D));
    pool_fill();
    if (sh.fresh) {
        for (i = 0; i < WIN_PAGES; i++) if (*entry_of(i) & NV50_PTE_A) used++;
        nv50_shadow_take_read(&sh, 0, NV50_SHADOW_VBIOS_PAGES);
        nv50_shadow_take_zero(&sh, 0, WIN_PAGES);
    }
    visible(start_on_card());
    if (sh_arms++ < 16u)
        os_info("shadow: vm %08x mode %04x: on, %u KB of memory, pages zeroed %u, read %u, in use already %u, in %u us; on show "
                "%u pages from %u (CR13 %02x CR3B %02x CR12 %02x CR07 %02x)", vm, mode, sh.pool * 4u, sh.n_zero, sh.n_read, used,
                (u32)(os_time_us() - t0), sh_n, sh_first, mirror(0x13), mirror(0x3B), mirror(0x12), mirror(0x07));
    if (!tick_arm()) nv50_shadow_fail(&sh, NV50_SHADOW_C_TIMER);
}

/* minivdd.c, after its own part of each function */
void vxd_shadow_minivdd(u32 fn, u32 vm, const struct client_regs *r, u32 edx)
{
    if (!vxd_shadow_on || sh_busy) return;
    begin();
    switch (fn) {
    case MINIVDD_VESA_CALL_POST_PROCESSING:
        if ((edx & 0xFFFFu) == 0x4F02u && r) mode_done(vm, (r->eax & 0xFFFFu) == 0x004Fu ? NV_TRUE : NV_FALSE);
        end(DN_MODE, "a mode set");
        pool_free();
        return;
    case MINIVDD_CHECK_SCREEN_SWITCH_OK:
        /* the VDD's own 4F05h follows, before 39 */
        if (vm == sh.vm && sh.state == NV50_SHADOW_ARMED && !sh_away) {
            used_note();
            nv50_shadow_pause(&sh);
            sh_wait39 = SH_43_TICKS;
        }
        end(DN_SAVE, "a switch");
        return;
    case MINIVDD_PRE_HIRES_SAVE_RESTORE:
        if (vm == sh.vm) {
            used_note();
            nv50_shadow_pause(&sh);
            sh_wait39 = 0;
        }
        end(DN_SAVE, "the VDD's save");
        return;
    case MINIVDD_POST_HIRES_SAVE_RESTORE:
        if (vm == sh.vm && !sh_away) {
            nv50_shadow_resume(&sh);
            if (sh_back) used_take();
            sh_back = NV_FALSE;
        }
        end(DN_SAVE, "the VDD's restore");
        return;
    case MINIVDD_PRE_VGA_TO_HIRES:
        if (sh.count) os_warn("shadow: the desktop comes back and %u pages are still shadowed", sh.count);
        nv50_shadow_pause(&sh);
        sh_away = NV_TRUE;
        end(DN_DESKTOP, "the desktop");
        pool_free();
        return;
    case MINIVDD_PRE_INT_10_MODE_SET:
        if (vm == sh.vm) nv50_shadow_disarm(&sh, NV_FALSE);
        end(DN_MODE, "a mode set");
        pool_free();
        return;
    default:
        end(DN_FAIL, "?");
        return;
    }
}

/* minivdd.c: the VM ended, or its trap is off for another reason */
void vxd_shadow_vm_gone(u32 vm, const char *why)
{
    u32 i, wrong = 0;
    if (!sh_ready || !vm || vm != sh.vm || sh_busy) return;
    begin();
    nv50_shadow_disarm(&sh, sh_away || vxd_minivdd_crtc_vm() != vm ? NV_TRUE : NV_FALSE);
    end(DN_END, why);
    for (i = 0; i < WIN_PAGES; i++) if ((*entry_of(i) & (NV50_PTE_FRAME | NV50_PTE_P)) != (sh.window + (i << 12) | NV50_PTE_P)) wrong++;
    if (wrong) os_err("shadow: vm %08x is gone and %u entries do not hold the window", vm, wrong);
    else os_info("shadow: vm %08x: all %u entries hold the window again", vm, WIN_PAGES);
    pool_free();
}

static void switch_off(void)
{
    sh_off = NV_FALSE;
    vxd_shadow_on = NV_FALSE;
    vxd_shadow_vm_gone(sh.vm, "ShadowLfb 0");
    os_info("shadow: ShadowLfb 0: off");
}

/* main.c: Windows goes down */
void vxd_shadow_stop(void)
{
    if (!sh_ready) return;
    vxd_shadow_on = NV_FALSE;
    begin();
    nv50_shadow_fail(&sh, NV50_SHADOW_C_STOP);
    end(DN_END, "Windows goes down");
}

/* ------------------------------------------------------------ the start */
static nv_bool start(struct nv50_core *c)
{
    static const struct nv50_shadow_port port = { NULL, p_pte_read, p_pte_store, p_card_read, p_card_write, p_zero, p_drain,
                                                  p_report };
    u32 pd, i, l, pde, phys = (u32)c->bar3.phys + (u32)NV50_BAR3_VBE_OFFSET;
    sh_core = c;
    sh_lin = (u32)c->bar3.cpu + (u32)NV50_BAR3_VBE_OFFSET;
    if (!c->bar1.cpu || !c->bar3.cpu || c->bar3.size < (u32)NV50_BAR3_VBE_OFFSET + (WIN_PAGES << 12) || c->bar1.size < (WIN_PAGES << 12)) {
        os_err("shadow: the card's windows are too small");
        return NV_FALSE;
    }
    pd = vmm_map_phys_to_linear(sh_cr3() & ~0xFFFu, 4096, 0);
    if (pd == 0xFFFFFFFFu) return NV_FALSE;
    for (i = 0; i < 5u; i++) {
        l = (sh_lin & ~0x3FFFFFu) + (i << 22);
        if (l >= sh_lin + (WIN_PAGES << 12)) break;
        pde = ((volatile u32 *)pd)[l >> 22];
        if ((pde & 0x81u) != 1u) {
            os_err("shadow: PDE %08x for %08x is no page table", pde, l);
            return NV_FALSE;
        }
        l = vmm_map_phys_to_linear(pde & ~0xFFFu, 4096, 0);
        if (l == 0xFFFFFFFFu) return NV_FALSE;
        sh_pt[i] = (u32 *)l;
    }
    for (i = 0; i < WIN_PAGES; i++) {
        l = *entry_of(i);
        if (!(l & NV50_PTE_P) || (l & NV50_PTE_FRAME) != phys + (i << 12)) {
            os_err("shadow: entry %08x of page %u does not map the window", l, i);
            return NV_FALSE;
        }
    }
    nv50_shadow_init(&sh, &port, phys, sh_kb);
    if (sh_hook_v86(0x10, int10_entry)) {
        os_err("shadow: the INT 10h hook was refused");
        return NV_FALSE;
    }
    return NV_TRUE;
}

static nv_bool sh_needs_logged;     /* said once: this is read at every MODE_SET */

/* minivdd.c: with the other switches, task time. need: MiniVDD and DosFlip
 * are on and the card is open. NV_TRUE: the functions 39 and 43 are wanted. */
nv_bool vxd_shadow_switches(struct vxd_state *v, nv_bool need)
{
    u32 on = 1, kb = 8192, test = 0;
    if (vxd_reg_number("ShadowLfb", &on)) on = 1;       /* absent: on */
    if (!on && !sh_ready) return NV_FALSE;
    if (vxd_reg_number("ShadowLfbKB", &kb)) kb = 8192;
    if (vxd_reg_number("ShadowLfbTest", &test)) test = 0;
    if (on && !need) {
        if (sh_ready || !sh_needs_logged) os_info("shadow: ShadowLfb %u needs MiniVDD 1 and DosFlip 1: off", on);
        sh_needs_logged = NV_TRUE;
        on = 0;
    }
    if (on && !sh_ready && !sh_failed) {
        sh_kb = kb & ~(NV50_SHADOW_PIECE * 4u - 1u);
        sh_ready = start(&v->core);
        sh_failed = !sh_ready;
        if (sh_ready)
            os_info("shadow: ShadowLfb 1: a DOS program's linear framebuffer (%08x) is kept in up to %u KB of memory; the "
                    "bookkeeping %u bytes", sh.window, sh.limit * 4u, (u32)sizeof sh);
    }
    if (sh_test != test && sh_ready) {
        sh_test = test;
        if (test) os_warn("shadow: ShadowLfbTest %u: TEST HOOK: that many pages a flip and a tick are compared with the card", test);
    }
    on = on && sh_ready ? 1u : 0u;
    sh_off = !on && vxd_shadow_on ? NV_TRUE : NV_FALSE;
    if (sh_off) {
        if (!sh_busy) switch_off();
    } else if (on && !vxd_shadow_on) {
        vxd_shadow_on = NV_TRUE;
        if (sh_kb != (kb & ~(NV50_SHADOW_PIECE * 4u - 1u))) os_info("shadow: another ShadowLfbKB applies from the restart on");
    }
    return on ? NV_TRUE : NV_FALSE;
}
