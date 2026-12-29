/* SPDX-License-Identifier: MIT */
/*
 * disp.h - the native display engine (PDISPLAY, EVO) for modesetting
 * M3/M4 (docs/history/plans/modeset-plan.md): the EVO core channel, the
 * supervisor interrupts with the VBIOS IED scripts, head/SOR programming.
 *
 * Ports (ref/linux/drivers/gpu/drm/nouveau):
 *   nvkm/engine/disp/nv50.c   disp init/oneinit/fini, core channel init,
 *                             dmac push/bind, ior state/power/clock, head
 *                             state, supervisor 1.0/2.x/3.0, intr, IED
 *   nvkm/engine/disp/g84.c    the g84 class this chip uses (same init,
 *                             g84 method mirror table)
 *   nvkm/engine/disp/chan.c   channel ids (core = ctrl 0, user 0)
 *   nvkm/core/ramht.c         the display RAMHT (context = chid << 28 |
 *                             chid | inst offset << 10)
 *   nvkm/engine/dma/usernv50.c  the VRAM ctxdmas (priv US, part 256)
 *   dispnv50/disp.c           nv50_dmac_create/_wait/_kick/_wind (the
 *                             push buffer), nv50_sor_atomic_enable
 *   dispnv50/core507d.c       notifier, UPDATE, GET_CAPABILITIES
 *   dispnv50/head507d.c       HEAD_SET_* methods
 *   dispnv50/head.c           nv50_head_atomic_check_mode (timing math)
 *   dispnv50/sor507d.c, dac507d.c  SOR/DAC_SET_CONTROL
 *   include/nvhw/class/cl507d.h, cl507c.h  method numbers and fields
 *
 * nouveau's copyright and permission notices: core/LICENSE.nouveau.
 *
 * Layout:
 *   core/disp/evo.c   the core channel: instance block, RAMHT, ctxdmas,
 *                     push buffer, notifier, UPDATE, capabilities, the
 *                     method mirror dump
 *   core/disp/disp.c  engine init/fini, interrupts, supervisor, IED
 *                     scripts, IOR power/clock/state
 *   core/disp/mode.c  head/OR methods and the mode set
 *   core/disp/curs.c  the hardware cursor (M8): the cursor PIO channel,
 *                     the head's cursor methods, USER's CURSORSHAPE to
 *                     A8R8G8B8
 *
 * Everything is reached through `struct nv50_core *c` and lives in
 * `c->disp`, allocated by nv50_disp_init. Portable (GCC and Open Watcom,
 * CLAUDE.md rule 2). Every wait has a timeout that logs the PDISPLAY
 * state first (rule 7). From source, verified on the card where
 * docs/history/hardware-2026-12-13.md says so.
 */
#ifndef NV50_DISP_H
#define NV50_DISP_H

#include "nv50core/core.h"
#include "bios/bios.h"
#include "disp/edid.h"

/* dispnv50/disp.h: the ctxdma handles the core channel binds */
#define NV50_DISP_HANDLE_SYNCBUF    0xf0000000u
#define NV50_DISP_HANDLE_VRAM       0xf0000001u

/* nvif/class.h NV_DMA_IN_MEMORY (also pushbuf/nv50_classes.h via fifo.c) */
#define NV50_DISP_DMA_IN_MEMORY     0x003d

#define NV50_DISP_HEADS     2
#define NV50_DISP_DACS      3
#define NV50_DISP_SORS      2
#define NV50_DISP_PIORS     3
#define NV50_DISP_OUTPS     16      /* DCB entries kept */
#define NV50_DISP_RAMHT_OBJ 4       /* ctxdmas bound into the display RAMHT */

/* core507d: the push buffer is 4 KiB; the last 12 dwords and the final
 * one are unusable (nv50_dmac_create). */
#define NV50_EVO_PUSH_SIZE  0x1000
#define NV50_EVO_PUSH_MAX   (NV50_EVO_PUSH_SIZE / 4 - 1 - 12)

enum nv50_ior_type { NV50_IOR_DAC = 0, NV50_IOR_SOR = 1, NV50_IOR_PIOR = 2 };

/* nvkm/engine/disp/ior.h nvkm_ior_proto */
enum nv50_ior_proto {
    NV50_PROTO_UNKNOWN = 0, NV50_PROTO_CRT, NV50_PROTO_TMDS, NV50_PROTO_LVDS, NV50_PROTO_DP
};

/* ior.h struct nvkm_ior_state, read by nv50_{dac,sor,pior}_state */
struct nv50_ior_state {
    int outp;           /* index into disp->outp[], -1 none (nvkm_ior_state.outp) */
    u32 proto_evo;      /* the SET_CONTROL protocol field */
    u32 proto;          /* enum nv50_ior_proto */
    u32 link;           /* SOR: 1 A, 2 B, 3 both */
    u32 head;           /* owner mask: bit h */
    u32 rgdiv;          /* PIOR: 1 */
    u32 depth;          /* LVDS only here (nv50_pior_depth is PIOR) */
};

struct nv50_ior {
    u32 type;           /* enum nv50_ior_type */
    u32 id;
    nv_bool present;
    struct nv50_ior_state arm, asy;
};

/* head.h struct nvkm_head_state, nv50_head_state */
struct nv50_head_state {
    u16 htotal, hblanks, hblanke, hsynce;
    u16 vtotal, vblanks, vblanke, vsynce;
    u32 hz;             /* pixel clock, Hz */
};

struct nv50_head {
    u32 id;
    struct nv50_head_state arm, asy;
};

/* dispnv50/head.h nv50_head_mode: what head507d_mode pushes */
struct nv50_head_mode {
    struct { u16 active, synce, blanke, blanks; } h;
    struct { u16 active, synce, blanke, blanks, blank2s, blank2e, blankus; } v;
    u32 clock;          /* kHz */
    nv_bool interlace;
};

/* struct nv50_disp_timing (a DRM-style mode, the input of
 * nv50_disp_mode_calc) is in disp/edid.h with the EDID's capabilities. */

/* The core channel: nvkm_disp_chan (chid 0) + dispnv50 nv50_dmac */
struct nv50_evo_core {
    struct nv50_bo *push;       /* = mem.push while the channel is set up (nv50_evo_core_init) */
    struct nv50_bo *sync;       /* = mem.sync */
    u32 push_ctrl;              /* 0x610204 value: target | addr >> 8 */
    u32 cur, put;               /* dwords, nv50_dmac.cur/put */
    u32 bgn;                    /* dword where the uncommitted methods start */
    u32 suspend_put;            /* PUT at the last deactivation (nv50_disp_core_fini), restored by the init */
    nv_bool init;               /* nv50_disp_core_init done */
    /* written by the ISR, read by the waiters: single 32-bit values, the
     * only state shared across the interrupt (the VxD's ISR runs under
     * cli, the waiters take os_lock for nothing longer than a load) */
    u32 errored;                /* an ERROR interrupt named this channel */
    u32 err_addr, err_data;     /* the 0x610080/84 record of the last one, decoded by nv50_disp_log_isr */
    /* G4 (docs/history/plans/display-recovery-plan.md): a push that found no
     * room (or GET stuck at 0) for its whole limit latches the channel
     * stalled; nv50_evo_wait refuses at once from then on (every 256th refusal
     * logged) until nv50_evo_core_init, so flips, the cursor and the LUT
     * fail in microseconds instead of 2 s each and the next mode set goes
     * to the ladder instead of pushing into it */
    nv_bool stalled;
    u32 stall_refused;
};

/* The cursor PIO channels (M8): nvkm_disp_chan chid 7 + head
 * (nv50_disp_curs: ctrl 7, user 7, plus the head index, nvkm_disp_chan_new_
 * chid.ctrl = user->ctrl + args->v0.id), nv50_disp_pioc_init/fini; head h's
 * user page is BAR0 0x647000 + h * 0x1000 (NV50_PDISP_USER(7 + h)), written
 * directly: FREE, UPDATE, SET_CURSOR_HOT_SPOT_POINT_OUT (cl507a.h). No push
 * buffer, no RAMHT entry. Head 1's (chid 8) serves the display policy's
 * second screen. */
#define NV50_DISP_CURS_CHID     7
struct nv50_evo_curs {
    nv_bool init;               /* nv50_curs_chan_init done */
    u32 errored, err_addr, err_data;    /* the ISR's record of an ERROR interrupt naming chid 7 */
    u32 points;                 /* positions written by nv50_curs_point */
    u32 free_waits;             /* ...of which waited for FREE >= 4 */
    u32 free_timeouts;          /* ...and gave up (100 ms) */
};

/* RAMHT slot `co` holds `handle`, bound to the ctxdma object mem.ctxdma[i] */
struct nv50_disp_ramht_ent { u32 co, handle; };

/* The display engine's memory, allocated by the first nv50_disp_init and
 * kept for the core's lifetime (nv50_disp_mem_free at the core's fini),
 * never freed by nv50_disp_fini: after a release the VBIOS keeps using
 * the instance block 0x610010 points at (the DOS-box trace of 2026-11-08
 * showed it running its own mode set over our channel and memory), so
 * nothing here may be reused by another allocation while the engine is
 * down. The next init rewrites the RAMHT and the ctxdmas and starts the
 * push buffer from 0. */
struct nv50_disp_mem {
    struct nv50_gpuobj inst;            /* 64 KiB: RAMHT, then the ctxdmas (disp->inst) */
    struct nv50_gpuobj ramht;           /* 4 KiB at inst + 0 (disp->ramht) */
    struct nv50_gpuobj ctxdma[NV50_DISP_RAMHT_OBJ];     /* the 24-byte dmaobjs inside inst */
    struct nv50_bo *push;               /* 4 KiB VRAM push buffer, CPU mapped */
    struct nv50_bo *sync;               /* 4 KiB VRAM notifier ("disp->sync"), CPU mapped */
};

/* The engine's state. One block per core (c->disp_mem), allocated by the
 * first init; c->disp points at it while the engine is up (init ..
 * fini). Everything after `mem` is cleared by each init. */
struct nv50_disp {
    struct nv50_disp_mem mem;           /* first: survives the fini, see above */
    const struct nv50_bios *bios;       /* the ROM, for IED scripts and PLLs; may be NULL (no scripts then) */
    u32 ramht_bits, ramht_n;
    struct nv50_disp_ramht_ent ramht_ent[NV50_DISP_RAMHT_OBJ];

    struct nv50_head head[NV50_DISP_HEADS];
    struct nv50_ior dac[NV50_DISP_DACS], sor[NV50_DISP_SORS], pior[NV50_DISP_PIORS];
    u32 dac_mask, sor_mask, pior_mask;

    struct nv50_dcb_output outp[NV50_DISP_OUTPS];   /* DCB entries, index = DCB index */
    nv_bool outp_valid[NV50_DISP_OUTPS];
    u32 outp_count;

    struct nv50_evo_core core;
    struct nv50_evo_curs curs;          /* head 0's cursor channel (chid 7) */
    struct nv50_evo_curs curs1;         /* head 1's (chid 8): the second screen's */

    /* interrupts. The ISR (nv50_disp_intr) only records: every field it
     * writes is a single 32-bit value; nothing is logged in interrupt
     * context (COM1 under cli), nv50_disp_log_isr reports it from the
     * poll. */
    u32 super_pending;          /* nv50_disp.super.pending: 0x610024 bits 4-6, acked, not yet run */
    u32 super_busy;             /* nv50_disp_super is running the stages (outside os_lock); a re-entry returns */
    u32 super_seen;             /* supervisor interrupts seen since init */
    u32 super_run;              /* supervisor stages run */
    u32 super_forced;           /* requests acked without a stage: pending in 0x610030 with no interrupt recorded */
    u32 vblank[NV50_DISP_HEADS];
    u32 errors;                 /* ERROR interrupts seen */
    u32 errors_logged;          /* of which nv50_disp_log_isr has reported */
    u32 intr1_unknown, intr1_unknown_n;     /* INTR_1 bits other than vblank/supervisor (8 = the VBIOS handover, 9): acked, counted, not masked */
    u32 intr1_masked;           /* ...unless they storm (NV50_DISP_INTR_STORM): then masked in 0x61002c, recorded here */
    u32 intr0_unknown, intr0_unknown_n, intr0_masked;   /* the same for INTR_0 (other channels' errors/awaken) */
    u32 intr_logged_n;          /* unknown-bit events nv50_disp_log_isr has reported */
    u64 update_us;              /* os_time_us at the last UPDATE kick: the supervisor log shows the stage latency */
    u32 caps[2];                /* GET_CAPABILITIES result: notifier words 1, 2 */
    nv_bool caps_ok;
    nv_bool init_done;
    /* M7: what the init found (the VBIOS's state before we took over), for
     * the log and for nv50_native_release's hand-back: INTR_1 bit 8 was
     * set and the 0x6194e8 handshake ran; 0x610010 as the VBIOS left it. */
    nv_bool vbios_handover;
    u32 vbios_610010;
    /* M7: the engine was released to the VBIOS (nv50_disp_release, from
     * MODE_RELEASE with any policy): its interrupt enables are off, nothing
     * is pending, and until the next init nothing of the engine's is
     * touched: nv50_disp_intr acks nothing (it only re-clears the enables,
     * the VBIOS may poll INTR_1 bit 8 itself), nv50_disp_super runs no
     * stage and writes no ack (a stale stage after the VBIOS's own mode set
     * and an ack with no request latch the engine, docs/history/hardware-2026-12-13.md 2026-11-08).
     * The fini of a released engine is quiet; the init re-arms. */
    nv_bool released;
    u32 released_intr;          /* PDISPLAY interrupts seen while released (the enables re-cleared, nothing acked) */
    u32 stick_bits;             /* nv50_disp_hooks.stick_intr: the INTR_1 supervisor bit(s) left unacked now */
    u32 stick_passes;           /* ...and the interrupt passes that found them */
    /* nv50_disp_watch (G6): ticks in a row the channel was busy with nothing recorded */
    u32 watch_ticks, watch_seen;
    nv_bool watch_fired;
    /* nv50tool --keep only, never the VxD: nv50_disp_fini leaves the
     * channel running, so the picture survives the process (deactivating
     * the core channel on this card resets the head state and the scanout
     * stops, docs/history/hardware-2026-12-13.md 2026-11-08 M7 prep). The next init deactivates it
     * before touching the push address. */
    nv_bool keep_channel;
};

/* an unknown interrupt bit that fires this often is masked (loudly, by the
 * next poll) rather than left to hang the machine */
#define NV50_DISP_INTR_STORM    1000

/* 0x610030 (rnndb UNK30_CTRL): the ack is writing bit 31. "it's essential
 * to always ack a request for clock change, even when no clock change is
 * needed. Otherwise you get a nice lockup." rnndb calls bit 31 PENDING
 * too, but on this card the register never shows it: it reads 0x2a0 idle
 * and with a stage-1 request stalled alike, 0x2b0 at stages 2 and 3. What
 * shows an outstanding request is 0x610200 bit 31 (the channel busy:
 * nv50_disp_core_init waits for it to clear) with nothing recorded by the
 * ISR (docs/history/hardware-2026-12-13.md 2026-11-08 M7 prep). */
#define NV50_DISP_SUPER_ACK     0x80000000u
#define NV50_DISP_CHAN_BUSY     0x80000000u

/* The VBIOS/driver handover register (nv50_disp_init: INTR_1 bit 8 set
 * means the VBIOS owns EVO; the driver acks it, clears bit 0 here and
 * waits for bit 1 to clear). Read 0x803 with the VBIOS driving the
 * desktop in the VM (docs/history/hardware-2026-12-13.md 2026-11-08). */
#define NV50_DISP_VBIOS_HANDOVER 0x006194e8u

/* Test hooks (core/tests, nv50tool --fail-init N / --skip-super N): a
 * global, there is one card. Zero in production. */
struct nv50_disp_hooks {
    u32 fail_init;      /* nv50_disp_init fails after step N: 1 instance memory, 2 the registers, 3 the core channel */
    u32 fail_init_count;    /* ...for the next N inits, then fail_init is cleared (0: while set; DispTest kind 3 uses 1) */
    u32 skip_super;     /* nv50_disp_super drops the next N recorded requests without running or acking them (a lost interrupt) */
    u32 fake_update_done;   /* tests only: nv50_evo_update marks its notifier done itself (the fake card completes nothing) */
    u32 no_curs;            /* nv50_disp_init skips the cursor channel (nv50tool --no-cursor; the M7 behaviour) */
    u32 lose_updates;       /* tests only: the next N notified UPDATEs do not complete, fake_update_done or not (a set that dies once) */
    /* docs/history/plans/display-recovery-plan.md section 9 (the VxD's
     * DispTest, nv50tool's options) */
    u32 stick_intr;         /* the next N supervisor requests: nv50_disp_intr leaves the INTR_1 bit unacked and unrecorded
                             * (a handler that "handles" without making the source drop) until the storm guard trips */
    u32 stuck_passes;       /* the storm guard (core/intr.c) trips after this many passes instead of 1000 (0: 1000) */
    u32 fail_set;           /* the next N nv50_disp_set_heads answer NV50_ERR_TIMEOUT before pushing anything (DispTest kind 1) */
    u32 early_take;         /* the next N core channel inits take the first idle read as up, nouveau's wait (DispTest kind 2) */
    /* not a test: nv50_native_mode_set's give-up B (DispFallback, the
     * plan's M3): 0 the engine initialised again without a mode and
     * released LEAVE; 1 the old FULL release; 2 released LEAVE as it is */
    u32 fallback;
};
extern struct nv50_disp_hooks nv50_disp_hooks;

/* ---------------------------------------------------------------- disp.c */

/* nvkm_disp_oneinit + nvkm_disp_init for the g84 class: heads, IORs,
 * instance memory, the DCB outputs, caps copy, the VBIOS handshake,
 * 0x610010, interrupt enables, IOR power, then the core channel
 * (nv50_evo_core_init) with its ctxdmas and notifier. Needs c->vram_ready
 * and c->instmem_ready; `bios` may be NULL (modes then fail at the IED
 * stage, loudly). Returns NV50_OK; on an error everything is undone
 * (nv50_disp_fini: 0x61002c = 0, a started channel deactivated, the
 * memory freed, c->disp NULL) and the next init starts clean. Not under
 * os_lock: it waits. */
int  nv50_disp_init(struct nv50_core *c, const struct nv50_bios *bios);
/* nv50_disp_fini, in nouveau's order: the core channel deactivated first
 * (nv50_disp_core_fini: 0x610200 bits 4, 1:0 off, state wait, PUT
 * recorded, the channel's error interrupt off; a channel the VBIOS has
 * taken, 0x6194e8 bit 1 or INTR_1 bit 8, is left to it), then the
 * engine's interrupt enables off, a supervisor request still pending
 * acked (not for a released engine: quiet), then c->disp cleared. The
 * memory (nv50_disp_mem) stays allocated. Deactivating the channel blanks
 * the display on this card (docs/history/hardware-2026-12-13.md 2026-11-08). Safe on a
 * half-initialised engine (the init's unwind). Not under os_lock: it
 * waits up to 2 s. */
void nv50_disp_fini(struct nv50_core *c);
/* nv50_disp_release (M7, from MODE_RELEASE with every policy): an UPDATE
 * in flight is drained (100 ms, stages run), then the interrupt enables
 * go off (0x61002c = 0, 0x610028 = 0), super_pending is cleared and the
 * engine is marked released (struct nv50_disp.released): from here on
 * the ISR acks nothing and the supervisor runs nothing until the next
 * init. The channel keeps running (the VBIOS takes it itself). One log
 * line. Not under os_lock. NV_FALSE when the channel was still busy after
 * the drain (logged with the state; the next mode set checks it). */
nv_bool nv50_disp_release(struct nv50_core *c);
/* The PDISPLAY reset (docs/history/plans/display-recovery-plan.md rung 3, for
 * the measurements M1/M2; unmeasured and NOT on the mode set's ladder):
 * nouveau's sequence its script interpreter runs for the POST's INIT_IO
 * on port 0x3c3 (nvkm/subdev/bios/init.c:1640-1651, ours core/bios/init.c
 * init_io): VPLL 0x614100 and 0x614900 parked, 0x00e18c bit 17,
 * PMC_ENABLE bit 30 (PDISPLAY) off, 10 ms, on, the PLL words, 10 ms. The
 * PDISPLAY state is logged before (rule 7), 0x610200, 0x610030, 0x6194e8,
 * 0x610010 and PMC_ENABLE after. Resets the VPLLs under a running raster.
 * c->disp's bookkeeping is not touched: with the engine up the caller
 * finishes it and initialises it again (the plan's rung 1). nv50tool
 * disp-reset runs it alone. */
void nv50_disp_reset(struct nv50_core *c);
/* The core's fini: frees c->disp_mem (instance block, RAMHT, ctxdmas,
 * push buffer, notifier). After nv50_disp_fini, while instmem is up. */
void nv50_disp_mem_free(struct nv50_core *c);

/* nv50_disp_intr: from nv50_intr for PMC bit 0x04000000, in interrupt
 * context: errors acked and recorded (address/data words, the channel
 * marked), vblanks acked, supervisor bits acked and left pending, other
 * bits acked and counted. Nothing is logged here. */
void nv50_disp_intr(struct nv50_core *c);
/* The storm guard (core/intr.c) found PMC's PDISPLAY bit still set after
 * nv50_disp_intr for 1000 passes: logs INTR_0/1, the enables, 0x610030,
 * 0x610200, 0x6194e8 and whether the engine is up or released, in
 * interrupt context. A request the stick_intr hook holds is let go here:
 * the poll takes it from then on. c->disp may be NULL. */
void nv50_disp_log_storm(struct nv50_core *c);
/* nv50_disp_log_isr: reports what the ISR recorded since the last call
 * (the error decoded as nouveau's nv50_disp_intr_error does, the method
 * mirror for an UPDATE error, unknown interrupt bits). From the poll. */
void nv50_disp_log_isr(struct nv50_core *c);
/* nv50_disp_super: runs the pending supervisor stage(s), then writes
 * 0x610030 = 0x80000000. Returns the stages run (0 when nothing pending,
 * or when another caller is in the middle of a stage). Takes os_lock
 * only to claim the pending bits: the IED scripts and the VPLL (hundreds
 * of ms, TIME opcodes) run with interrupts on. */
u32  nv50_disp_super(struct nv50_core *c);
/* nv50_disp_super_poll: the entry point for a timer/DPC (the VxD) and the
 * waiters' loop body: polls the interrupt when there is no IRQ, logs the
 * ISR's records, runs a pending stage. Returns the stages run. */
u32  nv50_disp_super_poll(struct nv50_core *c);
/* nv50_disp_super_recover: when the channel is still busy (0x610200 bit
 * 31) with no supervisor request recorded or on the way (INTR_1 bits 4-6
 * clear), the request's interrupt was lost: ack it without a stage, log
 * the state, super_forced++ (a request left pending locks EVO up). True
 * when it did. For the wait's error exits and the fini, not the periodic
 * poll (a channel is also busy, briefly, on every UPDATE). */
nv_bool nv50_disp_super_recover(struct nv50_core *c, const char *why);
/* Polls (nv50_disp_super_poll) until `done(ctx)` says so or `ms` pass; -1
 * on timeout or when the channel errored (state logged); on either exit a
 * final poll runs a stage recorded meanwhile and nv50_disp_super_recover
 * acks a lost one, so no request stays pending. */
/* G6, from the VxD's 20 ms tick after nv50_disp_super_poll (and
 * nv50tool's polls): when the core channel has been busy (0x610200 bit
 * 31) at NV50_DISP_WATCH_TICKS ticks in a row with no supervisor request
 * recorded, raised (INTR_1 bits 4-6) or seen since, and no stage running,
 * the request's interrupt was lost: the state is logged once and
 * nv50_disp_super_recover acks it once, or says why not. Not again until
 * the channel has been idle or a request has come. A flip's UPDATE that
 * loses its stage interrupt is loud within 2 s instead of at the next
 * mode set. Nothing for a released engine, nothing while the VBIOS holds
 * EVO (0x6194e8 bit 1, INTR_1 bit 8 seen or pending). */
#define NV50_DISP_WATCH_TICKS   100u    /* 2 s of 20 ms ticks (plan G6) */
void nv50_disp_watch(struct nv50_core *c);
typedef nv_bool (*nv50_disp_done_fn)(struct nv50_core *c, void *ctx);
int  nv50_disp_wait(struct nv50_core *c, nv50_disp_done_fn done, void *ctx, u32 ms);

/* ---- the time budget (docs/history/plans/display-recovery-plan.md G2, G3)
 * Every wait on the display path takes its limit from nv50_disp_ms and
 * reports its timeout through nv50_disp_timeout. Inside an attempt (one
 * try at a mode set, an init, a fini, a release: one goal that either
 * works or is given up) the limits do not add up: the first timeout gets
 * the wait's own limit, every later one NV50_DISP_LATE_MS, and past the
 * attempt's NV50_DISP_ATTEMPT_MS every wait is one read; the PDISPLAY
 * state is logged at the first timeout and the later ones point at it.
 * Outside an attempt each wait has its own limit and logs the state.
 * nv50_disp_init, _fini and _release open one when none is open;
 * nv50_native_mode_set one per rung of its ladder. */
/* unmeasured default (plan section 7 G3): an init is 20-50 ms and a set
 * under 100 ms when they work; the 4 s notifier limit and one 2 s
 * register limit fit */
#define NV50_DISP_ATTEMPT_MS    8000u
/* unmeasured default (plan G3, section 15): the measured waits that
 * succeed take up to 32 ms (an idle channel's deactivation) */
#define NV50_DISP_LATE_MS       50u
/* Opens an attempt: full limits, the budget from now, the state not yet
 * logged. `fresh` NV_FALSE keeps one already open (a fini inside an
 * init's unwind, a release inside a mode set's give-up): NV_FALSE then,
 * and the caller does not end it. NV_TRUE when this call opened one. */
nv_bool nv50_disp_attempt_begin(struct nv50_core *c, nv_bool fresh, const char *why);
void nv50_disp_attempt_end(struct nv50_core *c);
/* the limit for a wait of `ms` in the attempt open now (ms when none) */
u32  nv50_disp_ms(struct nv50_core *c, u32 ms);
/* after a wait's own line: counts the timeout, logs the PDISPLAY state
 * unless this attempt has (then one line pointing at it) */
void nv50_disp_timeout(struct nv50_core *c, const char *what);
/* the state before a write that follows no timeout (rule 7), once per
 * attempt as above; not counted */
void nv50_disp_state_once(struct nv50_core *c, const char *why);

/* state readers (nv50_head_state, nv50_sor_state, ...) */
void nv50_disp_read_state(struct nv50_core *c);
/* Logs 0x610020/24/28/2c/30, the core channel registers and the method
 * mirror (rule 7); `why` names the caller. */
void nv50_disp_log_state(struct nv50_core *c, const char *why);
void nv50_disp_log_mthd(struct nv50_core *c);        /* nv50_disp_chan_mthd for the core, g84 lists */

/* nv50_sor_power / nv50_dac_power / nv50_pior_power */
void nv50_ior_power(struct nv50_core *c, struct nv50_ior *ior, nv_bool normal, nv_bool pu,
                    nv_bool data, nv_bool vsync, nv_bool hsync);
void nv50_sor_clock(struct nv50_core *c, u32 sor, u32 link);     /* nv50_sor_clock */
void nv50_head_rgclk(struct nv50_core *c, u32 head, u32 div);   /* nv50_head_rgclk */
/* nv50_dac_sense (M5): nouveau's DAC load detection. The DAC's "not
 * attached" power state is brought up for a ~10 ms test with `loadval`
 * (the VBIOS's BIT A value, nv50_bios_dactestval, or
 * NV50_DAC_LOADVAL_DEFAULT) and powered off again. Returns -1 when the
 * test never completed (bit 31 clear), else bits 29:27 of 0x61a00c: 0 no
 * load, non-zero a monitor's termination on R/G/B. Only for a DAC no head
 * owns (it drives the test level out of the output); works without the
 * engine (c->disp NULL: the IOR is described locally). One log line. The
 * owner's analog monitor is not seen by it under nouveau (docs/history/hardware-2026-12-13.md
 * 2026-11-01): never a condition for enabling the DAC. */
int  nv50_dac_sense(struct nv50_core *c, u32 dac, u32 loadval);
#define NV50_DAC_LOADVAL_DEFAULT    340u    /* dispnv50/disp.c nv50_dac_detect when the VBIOS has none */

/* ---------------------------------------------------------------- evo.c */

/* nv50_disp_core_init + the ctxdmas + core507d_init (SET_CONTEXT_DMA_NOTIFIER) */
int  nv50_evo_core_init(struct nv50_core *c);
/* nv50_disp_core_fini + nv50_disp_chan_intr(false): deactivate (0x610200
 * bits 4 then 1:0 off), wait for the state bits 0x001e0000 to clear or
 * for the state nouveau's core_init unsticks ((ctrl & 0x009f0000) ==
 * 0x00020000: what the channel the VBIOS leaves reads, 0x0d020008 after
 * the deactivation; the bits never clear there), record PUT in
 * suspend_put, the channel's error interrupt off. `foreign`: the channel
 * was the VBIOS's (the init's pre-deactivation): the wait is capped at
 * 100 ms, ours waits 2 s; both through nv50_disp_ms and, at a timeout,
 * nv50_disp_timeout (rule 7). The scanout keeps running. */
void nv50_evo_core_fini(struct nv50_core *c, nv_bool foreign);
/* The mode set's rung 2 (plan 8.2): the drain of a busy core channel
 * (the stages run, 2 s), at its timeout the state and one
 * nv50_disp_super_recover (E4), and when that acked, the drain again in an
 * attempt of its own (no second forced ack). NV_TRUE when the channel is
 * idle at the end; NV_FALSE is E5, busy for good. */
nv_bool nv50_evo_core_drain(struct nv50_core *c, const char *why);
/* the display memory block (struct nv50_disp_mem) allocated on first use,
 * the RAMHT, push buffer and notifier cleared on every call */
int  nv50_evo_mem_init(struct nv50_core *c);
void nv50_evo_mem_free(struct nv50_core *c);
/* nv50_dmac_wait: room for `dwords` (header included); -1 on timeout, on
 * an errored or uninitialised channel, or (logged) for a request larger
 * than the buffer */
int  nv50_evo_wait(struct nv50_core *c, u32 dwords);
void nv50_evo_mthd(struct nv50_core *c, u32 mthd, u32 count, const u32 *data);
void nv50_evo_mthd1(struct nv50_core *c, u32 mthd, u32 data);
/* nv50_dmac_kick: flush, then PUT */
void nv50_evo_kick(struct nv50_core *c);
/* core507d_ntfy_init + core507d_update(ntfy) + core507d_ntfy_wait_done;
 * runs supervisors while waiting. */
int  nv50_evo_update(struct nv50_core *c, nv_bool ntfy, u32 ms);
/* core507d_caps_init: fills disp->caps */
int  nv50_evo_read_caps(struct nv50_core *c, u32 ms);
/* pure helpers for tests: the 507c DMA encoding */
u32  nv50_evo_hdr(u32 mthd, u32 count);     /* METHOD opcode */
u32  nv50_evo_jump(u32 offset);             /* JUMP opcode, byte offset */
u32  nv50_evo_get(struct nv50_core *c);     /* GET pointer, dwords */
/* the ctxdma words nv50_dmaobj_bind writes for nv50_dmac_create's
 * TARGET_VRAM + ACCESS_RDWR with no class data: flags0 0x0019003d, flags5
 * 0x00010000 (evo.c has the derivation) */
void nv50_evo_dmaobj_vram(struct nv50_core *c, struct nv50_gpuobj *o, u64 start, u64 limit);

/* ---------------------------------------------------------------- mode.c */

/* nv50_head_atomic_check_mode: DRM timing -> head507d values */
void nv50_disp_mode_calc(const struct nv50_disp_timing *t, struct nv50_head_mode *m);

struct nv50_disp_fb {
    u64 vram_offset;    /* 256-byte aligned; in the scanout window [0, bar1_ident) or above the VBIOS head */
    u32 width, height;  /* pixels: the source (desktop) size, scaled onto the timing */
    u32 pitch;          /* bytes, 256-byte multiple, >= width * bpp / 8 */
    u32 bpp;            /* 8 (I8 through the LUT), 16 (R5G6B5) or 32 (A8R8G8B8) */
    u64 lut_offset;     /* 8 bpp, or lut_mode HIRES: VRAM offset of the LUT (head507d_olut layout), 256-byte aligned */
    u32 lut_mode;       /* 16/32 bpp: NV50_DISP_LUT_HIRES shows the picture through the LUT (a gamma
                         * ramp), anything else leaves it off; 8 bpp is always LORES (the palette) */
};

/* Scaling of the source onto the output timing (M6). The DRM scaling
 * modes as nv50_head_atomic_check_view treats them, with one difference:
 * nouveau's NONE runs the head at the source timing and leaves the
 * scaling to the sink; here the output timing is always the sink's
 * (EDID preferred, or CEA 1080p60), so NONE and CENTRE are the same
 * thing, a 1:1 picture centred in a black border (and, as in nouveau's
 * CENTER, a source larger than the output is scaled down). */
enum nv50_disp_scale {
    NV50_DISP_SCALE_NONE = 0,
    NV50_DISP_SCALE_CENTRE,
    NV50_DISP_SCALE_FULL,       /* stretch to the whole output */
    NV50_DISP_SCALE_ASPECT      /* keep the proportions: letter/pillarbox */
};

/* nv50_head_atom.view: what HEAD_SET_VIEWPORT_SIZE_IN/OUT get. The
 * hardware centres the out viewport in the active area (no POINT_OUT
 * method exists in 507d); VIEWPORT_POINT_IN stays 0. */
struct nv50_disp_view {
    u32 iw, ih;         /* viewport in: the source */
    u32 ow, oh;         /* viewport out: the picture on the timing */
};

/* HEAD_SET_OVERSCAN_COLOR: the colour of the border around the out
 * viewport, 0x00RRGGBB (10-bit fields, 8-bit values shifted). Default
 * 0x010101, not nouveau's 0: a pure black border of certain widths makes
 * the MS2130 capture card lose the picture (mode.c, docs/history/hardware-2026-12-13.md 2026-11-08
 * M6). A tunable for M7 (the driver tab) and for sink experiments. */
extern u32 nv50_disp_overscan_color;

/* nv50_head_atomic_check_view without the overscan compensation (an HDMI
 * connector property; the sink is driven as DVI). Pure. */
void nv50_disp_view_calc(u32 src_w, u32 src_h, u32 out_w, u32 out_h, u32 scale, struct nv50_disp_view *v);

/* What one head is to do in a mode set (nv50_disp_set_heads) */
#define NV50_HEADCFG_KEEP   0u      /* not touched (its ORs, surface and cursor stay as they are) */
#define NV50_HEADCFG_OFF    1u      /* its ORs detached, no surface (ISO ctxdma 0), cursor and LUT off */
#define NV50_HEADCFG_ON     2u      /* the timing, scaler, surface, LUT and cursor below, driving `outps` */
struct nv50_disp_head_cfg {
    u32 state;                      /* NV50_HEADCFG_* */
    u32 outps;                      /* DCB mask */
    struct nv50_disp_timing t;      /* the head's own timing */
    u32 scale;                      /* nv50_disp_scale */
    const struct nv50_disp_cursor *cur;     /* NULL = off */
};
/* The mode set on both heads in one UPDATE (the display policy: head 0
 * the primary screen, head 1 the secondary, each with its own timing,
 * scaler and ORs, both scanning `fb`): each head's methods in
 * nv50_head_flush_set order, a head turned off cleared
 * (head507d_core_clr/curs_clr/olut_clr), every OR a head takes attached to
 * it and every other OR armed on a touched head detached, then UPDATE with
 * the notifier and the supervisor stages (each stage serves every head
 * that changed; disp.c runs a head's scripts and VPLL by the SUPERVISOR
 * bits). Checks the armed state per touched head afterwards. Errors as
 * nv50_disp_set_mode, plus NV50_ERR_INVAL for an OR two heads ask for or
 * no head left on. */
int  nv50_disp_set_heads(struct nv50_core *c, const struct nv50_disp_head_cfg *cfg /* [NV50_DISP_HEADS] */,
                         const struct nv50_disp_fb *fb);

/* The whole mode set on head `head` driving the DCB outputs in `outps`
 * (bit i = DCB entry i; TMDS entries: SOR_SET_CONTROL SINGLE_TMDS_A/B by
 * link; ANALOG entries: DAC_SET_CONTROL OWNER + RGB_CRT and the polarity;
 * two or more = clone, one timing, M5): head mode/view/core/base/ovly/
 * dither/procamp, LUT off, the cursor (`cur`, NULL = off), every other
 * DAC or SOR the hardware shows on this head detached, then UPDATE with
 * the notifier, running the supervisor stages (IED scripts, VPLL, clocks,
 * for each OR) until it completes. `t` is the output timing, `fb` the
 * source surface, `scale` an nv50_disp_scale. NV50_ERR_INVAL for an empty
 * mask, an unknown entry or two entries on one OR; NV50_ERR_UNSUPP for a
 * type other than TMDS/ANALOG. */
struct nv50_disp_cursor;
int  nv50_disp_set_mode(struct nv50_core *c, u32 head, u32 outps, const struct nv50_disp_timing *t,
                        const struct nv50_disp_fb *fb, u32 scale, const struct nv50_disp_cursor *cur);

/* The CEA 1920x1080p60 timing (the MS2130's preferred mode, and the
 * fixed output timing when a sink has no usable EDID) */
void nv50_disp_timing_1080p60(struct nv50_disp_timing *t);
/* The VESA DMT 60 Hz timing of a desktop size (640x480, 800x600, 1024x768,
 * 1280x1024, 1600x1200, 1920x1080 (CEA), 1920x1200 reduced blanking): the
 * output timing for an analog monitor without an EDID (M5). -1 for a size
 * not in the table. */
int  nv50_disp_timing_dmt(u32 w, u32 h, struct nv50_disp_timing *t);

/* The output timing of an analog screen (the display policy): VESA DMT
 * at the desktop size and refresh when DMT has it (normal blanking;
 * 1920x1080@60 is CEA's): 0; else GTF (nv50_disp_timing_gtf): 1, for a
 * screen that declares GTF only (nv50_edid_caps.gtf); -1 for a size or
 * rate GTF cannot do either. */
int  nv50_disp_timing_std(u32 w, u32 h, u32 hz, struct nv50_disp_timing *t);
int  nv50_disp_timing_gtf(u32 w, u32 h, u32 hz, struct nv50_disp_timing *t);

/* Pushes HEAD_SET_OFFSET for every head in `heads` (bit h) and one UPDATE
 * without a notifier (a flip: the display takes it at the next vertical
 * blank). Nothing waits. */
int  nv50_disp_set_offset(struct nv50_core *c, u32 heads, u64 vram_offset);
/* The head's output LUT (head507d_olut / head827d_olut_set): off, LORES
 * (256 entries indexed by the I8 pixel: the 8 bpp palette) or HIRES (each
 * colour component of a direct-colour pixel looked up and interpolated
 * between 257 entries: nouveau's mode for every cpp but 1, used for a
 * gamma ramp at 16/32 bpp; with the LUT off those depths go out as they
 * are). BASE_LUT_LO bit 31 ENABLE, bit 30 MODE (cl827d.h). */
#define NV50_DISP_LUT_OFF       0u
#define NV50_DISP_LUT_LORES     1u
#define NV50_DISP_LUT_HIRES     2u
/* Pushes HEAD_SET_BASE_LUT_LO/HI and CONTEXT_DMA_LUT for a new LUT location
 * and mode on every head in `heads` and one UPDATE (nouveau's
 * double-buffered olut: the new table is written first); OFF ignores the
 * offset. */
int  nv50_disp_set_lut(struct nv50_core *c, u32 heads, u64 lut_offset, u32 mode);
/* head507d_olut_load's entry format: 257 entries of 4 u16 (R, G, B, pad),
 * 11 significant bits << 3 (0x3ff8 full scale); entry 256 repeats entry 255
 * for the interpolating modes. `lut` is the CPU mapping.
 * nv50_disp_lut_write: 8-bit 0x00RRGGBB values, each << 6 (the palette's
 * format since M7). nv50_disp_lut_entry16: one entry from 16-bit values
 * (a GDI/DirectDraw gamma ramp's), drm_color_lut_extract(v, 11) << 3 as
 * nouveau loads its gamma_lut; nv50_disp_lut_repeat_last fills entry 256. */
void nv50_disp_lut_write(volatile u16 *lut, u32 first, u32 count, const u32 *rgb);
void nv50_disp_lut_entry16(volatile u16 *lut, u32 i, u32 r, u32 g, u32 b);
void nv50_disp_lut_repeat_last(volatile u16 *lut);
u16  nv50_disp_lut_extract11(u32 v);    /* drm_color_lut_extract(v, 11) << 3 */
#define NV50_DISP_LUT_BYTES     (257u * 8u)

/* ---------------------------------------------------------------- curs.c (M8)
 * The hardware cursor: nvkm/engine/disp/nv50.c nv50_disp_pioc_init/_fini
 * (chid 7), dispnv50/curs507a.c (the point and update writes),
 * dispnv50/head827d.c head827d_curs_set/_clr (CONTROL_CURSOR,
 * OFFSET_CURSOR, CONTEXT_DMA_CURSOR), and the conversion of USER's
 * CURSORSHAPE (api.h CURSOR_SET) into A8R8G8B8. */

/* both heads' cursor PIO channels up (0x610270 + h * 0x10 = 0x2000, wait;
 * = 1, wait for state 1) with their error interrupts (0x610028 bits 23,
 * 24), as nvkm_disp_chan_init; after the core channel. NV50_ERR_TIMEOUT
 * when head 0's state never arrives (logged); the engine then runs without
 * a hardware cursor. Head 1's failing leaves the second screen without
 * one (logged). */
int  nv50_curs_chan_init(struct nv50_core *c);
/* the channels deactivated (bit 0 off, state wait) and their interrupts
 * off; before the core channel goes down */
void nv50_curs_chan_fini(struct nv50_core *c);
/* SET_CURSOR_HOT_SPOT_POINT_OUT + UPDATE through head 0's user page: the
 * image's top-left in desktop pixels, signed (the head's hot spot is
 * programmed 0). Waits for FREE >= 4 first (100 ms, logged once). Under no
 * lock. nv50_curs_point_head: the same on head `head`'s channel. */
int  nv50_curs_point(struct nv50_core *c, s32 x, s32 y);
int  nv50_curs_point_head(struct nv50_core *c, u32 head, s32 x, s32 y);
/* the channel record of head h (curs, curs1) */
struct nv50_evo_curs *nv50_curs_of(struct nv50_disp *d, u32 head);

/* What the head shows (head827d_curs_set/_clr): nv50_disp_set_mode takes
 * it with the mode, nv50_disp_set_cursor pushes it alone with an UPDATE. */
struct nv50_disp_cursor {
    nv_bool enable;
    u32 size;           /* 32 or 64 (W32_H32 / W64_H64); the image rows are 256 bytes either way (curs.c) */
    u32 comp;           /* NV50_CURSOR_COMP_* (api.h): ALPHA_BLEND, PREMULT, XOR */
    u64 vram_offset;    /* the A8R8G8B8 image, 256-byte rows, 256-byte aligned, read through the VRAM ctxdma */
};
#define NV50_CURS_IMAGE_BYTES   (64u * 64u * 4u)
/* the three head methods (3 dwords + 3 headers = 6), in the caller's
 * reservation */
void nv50_disp_head_cursor(struct nv50_core *c, u32 head, const struct nv50_disp_cursor *cur);
#define NV50_DISP_HEAD_CURSOR_DWORDS    6
/* the methods and an UPDATE without a notifier (taken at the vertical
 * blank); nv50_disp_set_cursor_heads: on every head in `heads` (bit h),
 * one UPDATE */
int  nv50_disp_set_cursor(struct nv50_core *c, u32 head, const struct nv50_disp_cursor *cur);
int  nv50_disp_set_cursor_heads(struct nv50_core *c, u32 heads, const struct nv50_disp_cursor *cur);

/* The conversion (pure): the masks of a CURSORSHAPE as api.h CURSOR_SET
 * describes them into `argb` (64 x 64 words, 256-byte rows, the shape at
 * the top-left, the rest transparent; the engine reads 256-byte rows for
 * the 32x32 size too, so every image is 64x64), and the verdict. `palette` colours an 8 bpp colour cursor (256 x 0x00RRGGBB,
 * NULL: a grey ramp). Returns NV50_CURSOR_HW/SOFT/OFF (api.h) with `out`
 * filled (comp, size, reason). */
struct nv50_cursor_conv {
    u32 mode, comp, size, reason;
    u32 n_opaque, n_invert, n_clear;    /* pixel counts, for the log and the tests */
};
u32  nv50_cursor_convert(const struct nv50_cursor_set_in *in, const u8 *bits, const u32 *palette, u32 *argb,
                         struct nv50_cursor_conv *out);

/* ---------------------------------------------------------------- native.c (M7, the display policy)
 * The api.h display calls when the native path is in use: the probe (ROM,
 * DCB, the ports' EDIDs and the DAC load detect), the fixed mode table
 * with each mode's verdict for the primary screen, MODE_SET with the
 * engine init on first use, SCANOUT_BASE/STATUS and PALETTE_SET on the
 * core channel, and MODE_RELEASE, which parks the engine for the VBIOS.
 * State in c->native (struct nv50_native, allocated by the probe, freed by
 * nv50_native_fini), which outlives the engine (c->disp) across a release.
 * The policy (docs/display-policy.md) is the caller's: mode_list_in and
 * mode_set_in carry the primary port, the secondary switch and the
 * per-port scaling (nv50.drv takes them from the settings). */

/* the fixed desktop mode table, independent of the screens (pure) */
void nv50_native_mode_table(struct nv50_mode_list_out *out);
/* the probe, once (its result is kept, also a failure): the ROM from PROM,
 * the DCB's two connectors as ports 1 and 2, each port's EDID over its
 * DDC lines and the load detect on its DAC; the screen type from the
 * EDID's input byte, else ANALOG when the load detect saw one. NV50_OK
 * (state AVAIL) or an error (state FAILED). Needs c->vram_ready and
 * instmem_ready (the engine init will). */
int  nv50_native_probe(struct nv50_core *c);
int  nv50_native_mode_list(struct nv50_core *c, const struct nv50_mode_list_in *in, struct nv50_mode_list_out *out);
int  nv50_native_mode_set(struct nv50_core *c, const struct nv50_mode_set_in *in, struct nv50_mode_set_out *out);
int  nv50_native_release(struct nv50_core *c, u32 reason, u32 policy);
int  nv50_native_scanout_base(struct nv50_core *c, u32 vram_offset);
int  nv50_native_scanout_status(struct nv50_core *c, struct nv50_scanout_status_out *out);
int  nv50_native_palette_set(struct nv50_core *c, u32 first, u32 count, const u32 *rgb);
/* api.h GAMMA_SET/GET/LUT on the native path (`ramp`: 768 words, red,
 * green, blue). Set: NV50_ERR_HW without a native mode up. Reset: the
 * identity again on the heads up (a no-op when it is already), `why` for
 * the log. */
int  nv50_native_gamma_set(struct nv50_core *c, const u16 *ramp);
void nv50_native_gamma_get(struct nv50_core *c, struct nv50_gamma *out);
void nv50_native_gamma_lut(struct nv50_core *c, struct nv50_gamma_lut_out *out);
void nv50_native_gamma_reset(struct nv50_core *c, const char *why);
nv_bool nv50_gamma_is_identity(const u16 *ramp);    /* every entry's high byte its index */
/* The gamma rule's two hooks (core/owner.c, core/disp/design.md
 * section 10): keep arms the next native mode set to load the ramp up into
 * the new mode's LUT (HIRES at 16/32 bpp, the palette through it at 8)
 * instead of the identity, once; is_on: a native mode is up and shows a
 * ramp other than the identity. */
void nv50_native_gamma_keep(struct nv50_core *c, nv_bool keep);
nv_bool nv50_native_gamma_is_on(struct nv50_core *c);
/* API 9: DISP_PORTS (probes first) and DISP_IDENTIFY: on, every head up
 * shows a picture of its port's number (a buffer per head, the desktop's
 * size and format, white on dark grey; one UPDATE); off, the desktop
 * again (the last SCANOUT_BASE). A mode set, SCANOUT_BASE and a release
 * end it too. NV50_ERR_HW without a native mode up. */
int  nv50_native_ports(struct nv50_core *c, struct nv50_disp_ports_out *out);
/* DISP_RESCAN: the screens looked at again on every port but the primary's
 * (native.c "the rescan"). NV50_OK also when there was nothing to do. */
int  nv50_native_rescan(struct nv50_core *c, struct nv50_disp_rescan_out *out);
int  nv50_native_identify(struct nv50_core *c, nv_bool on);
/* the digit picture (pure, for tests): port number `digit` (1, 2) into a
 * w x h surface of `bpp` with `pitch`, the colours as pixel values */
void nv50_native_ident_draw(u8 *pix, u32 w, u32 h, u32 pitch, u32 bpp, u32 digit, u32 fg, u32 bg);
/* M8: CURSOR_SET (the shape converted into the other half of the cursor
 * BO and shown, or hidden; the result as api.h says) and CURSOR_MOVE (the
 * hot spot's position, through the cursor channel). `bits` is the mapped
 * mask data (in->bits_lin resolved by the caller). */
int  nv50_native_cursor_set(struct nv50_core *c, const struct nv50_cursor_set_in *in, const u8 *bits,
                            struct nv50_cursor_set_out *out);
int  nv50_native_cursor_move(struct nv50_core *c, s32 x, s32 y);
/* the cursor channel's user page as the CPU sees it, 0 when it is not up (GET_INFO curs_lin) */
u32  nv50_native_curs_lin(const struct nv50_core *c);
nv_bool nv50_native_up(const struct nv50_core *c);       /* a native mode is up: the scanout calls go native */
nv_bool nv50_native_avail(const struct nv50_core *c);    /* the probe succeeded: MODE_SET goes native */
/* MODE_SET is served: the path is available, or FAILED by give-up B with
 * a retry left (the state stays FAILED until a retry brings a mode up) */
nv_bool nv50_native_settable(const struct nv50_core *c);
#define NV50_NATIVE_RETRIES 2       /* retries of the native path after give-up B, a session (the owner, 2026-12-03) */
void nv50_native_get_info(const struct nv50_core *c, struct nv50_info *out);   /* core_flags and the disp_* words */
void nv50_native_fini(struct nv50_core *c);              /* core close: the ROM and the state freed (the engine first) */
void nv50_native_edid_test(struct nv50_core *c);         /* every port's EDID read again and logged (the VxD's EdidTest) */

/* Test hooks (core/tests): the EDID each port's DDC lines answer with
 * (the fake card's I2C answers nothing), whether they answer the address
 * probe without one (a screen whose EDID does not read; a hooked EDID
 * answers too), and the DAC load detect's result per port
 * (NV50_DACLOAD_*; 0 = run it). NULL / 0 in production. */
#define NV50_NATIVE_PORTS   3       /* DCB connectors 0 .. 2 (api.h NV50_PORT_MAX) */
struct nv50_native_hooks {
    const u8 *edid[NV50_NATIVE_PORTS];
    u32 edid_len[NV50_NATIVE_PORTS];
    u32 ddc_ack[NV50_NATIVE_PORTS];
    u32 load[NV50_NATIVE_PORTS];
};
extern struct nv50_native_hooks nv50_native_hooks;

/* the fixed table's dimensions (also for tests) */
#define NV50_NATIVE_SIZES   7
#define NV50_NATIVE_DEPTHS  3
#define NV50_NATIVE_MODES   (NV50_NATIVE_SIZES * NV50_NATIVE_DEPTHS)

/* Where the native desktop framebuffer starts in VRAM: 1 MiB, above the
 * VBIOS's head (rule 6: the first 256 KB hold its VGA planes, font and
 * its own EVO instance block, 0x610010 = 1 at boot). The desktop at VRAM
 * 0 overwrote them (docs/history/hardware-2026-12-13.md 2026-11-08: the "comb" on the return from a
 * DOS box; likely the DOS VM crashes). Every client takes the offset from
 * the API (GET_INFO fb_offset, mode_set_out.fb_offset); the scanout
 * window stays [0, bar1_ident) at BAR1 0 / fb_gpu with its first MiB
 * unused: 32 MiB (NV50_BAR1_IDENT_DEFAULT) hold three 1920x1200x32 frames
 * (9024 KiB each) from here, a triple-buffered flip chain of the largest
 * mode (test_native.c test_window). The VBE path keeps 0 (the VBIOS's own
 * modes scan out from VRAM 0). */
#define NV50_NATIVE_FB_OFFSET   0x00100000u

/* What the card itself can send (pixel clock, kHz): the DAC's RAMDAC
 * limit, and single-link TMDS (dual link is untested here: a digital
 * screen whose preferred timing needs it gets its largest listed timing
 * that fits one link) */
#define NV50_NATIVE_DAC_MAX     400000u
#define NV50_NATIVE_TMDS_MAX    165000u

/* A port: one of the card's connectors (DCB connector 0 = port 1, 1 =
 * port 2, 2 = port 3) with its analog and digital DCB entries (both on a
 * DVI-I socket, one on a VGA or an HDMI socket, none on a connector the
 * board does not have) and what the probe found on it. */
struct nv50_port {
    u32 id;                         /* 1, 2, 3 */
    u32 dac_outp, tmds_outp;        /* the connector's DCB entries, ~0 none */
    u32 i2c;                        /* its DDC port (the entries' DCB I2C index), ~0 none */
    u32 screen;                     /* NV50_SCREEN_* */
    u32 load;                       /* NV50_DACLOAD_* of its DAC */
    struct nv50_edid_caps caps;     /* caps.valid NV_FALSE: no EDID (the no-EDID cap) */
    char name[24];                  /* "ENC EV2436W", "no EDID", "nothing" */
    u32 dac_or;                     /* the ANALOG entry's OR mask (the DAC the load detect tests) */
    u32 tmds_or, tmds_link;         /* the TMDS entry's OR mask and its links (1 A, 2 B, 3 both) */
    u32 socket;                     /* NV50_SOCKET_* (nv50_native_sockets) */
    u32 hpd;                        /* the HDMI socket's hotplug function in the GPIO table, 0 none or another socket */
    /* the rescan's rule for a screen found with an EDID (core/disp/design.md 14) */
    u32 ddc_silent;                 /* rescans in a row in which its DDC lines answered nothing */
    u32 edid_misses;                /* rescans in a row in which its EDID did not read */
    nv_bool assumed;                /* an analog screen only because the VBIOS drives the DAC: not load-tested */
    nv_bool pulled;                 /* taken away by that rule: a head still on the DAC is no screen */
};
#define NV50_NATIVE_DDC_GONE    2u  /* rescans in a row without an answer that take an EDID screen away */

/* The policy's decisions for one port, pure (core/tests/test_native.c):
 * the timing the port's screen gets for a w x h desktop at `hz` (a digital
 * screen: its preferred timing whatever hz says; analog, or `blind` (no
 * screen found, both signals): the mode's own DMT/GTF timing at hz, inside
 * the EDID's limits or the no-EDID cap, and the card's). 0, or -1 with the
 * NV50_EDID_WHY_* bits in *why (NV50_NATIVE_WHY_* for the card's own
 * limits and a timing that does not exist). */
#define NV50_NATIVE_WHY_CARD    (1u << 8)   /* above what the DAC / one TMDS link sends */
#define NV50_NATIVE_WHY_NOTIME  (1u << 9)   /* no DMT/GTF timing for that size and rate, or no usable DTD */
int  nv50_native_port_timing(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 hz, struct nv50_disp_timing *t,
                             u32 *why);
/* The NV50_REFRESH_RATE(i) a port's screen takes for w x h (bit i), and
 * the rate MODE_SET takes for refresh 0 (*def; 0 when nothing fits): 60
 * when it fits, else the highest that does; a digital screen's mask is its
 * preferred timing's rate (when it is one of the list; *def that rate). */
u32  nv50_native_port_rates(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 *def);
/* The rate MODE_SET uses for a request: 0 the default; NV50_REFRESH_OPTIMAL
 * (the primary's "Optimal", and always for the secondary) the highest
 * fitting rate at or below the EDID preferred timing's rate (that rate at
 * the preferred size), the lowest fitting one when all are above it, the
 * highest without a preferred timing; else the request when it fits, else
 * the highest fitting rate below it, else the lowest above it; 0 when
 * nothing fits. A digital screen: its preferred timing's rate. */
u32  nv50_native_pick_hz(const struct nv50_port *p, nv_bool blind, u32 w, u32 h, u32 req);
/* The primary port's index among `ports` (NV50_NATIVE_PORTS of them): the
 * only screen, or with more the preferred port (`pref`, 1 to 3) when it has
 * one, else the lowest port with one; 0 with none (a card with no screen
 * found drives nv50_native.blind_port instead). */
u32  nv50_native_primary(const struct nv50_port *ports, u32 pref);
/* The second screen's: the lowest port other than `prim` with a screen,
 * NV50_NATIVE_NOPORT when there is none. A third screen stays dark. */
#define NV50_NATIVE_NOPORT  (~0u)
u32  nv50_native_second(const struct nv50_port *ports, u32 prim);
/* The ports' sockets (port.socket) from the VBIOS's connector table and
 * the ports' DCB entries: a table that names DVI, VGA and HDMI at most once
 * each says which kinds the board has, and a port is the kind its entries
 * make it (analog and digital DVI, analog alone VGA, digital alone HDMI, or
 * a DVI-D socket on a board without HDMI). The table's order is not used:
 * the GeForce 9800 GT's entries 0 and 1 are the other way round from its
 * DCB's connectors. A kind the table names twice, or that two ports would
 * be, leaves every such port unnamed. */
void nv50_native_sockets(const struct nv50_bios *b, struct nv50_port *ports);

/* what head h shows */
struct nv50_native_head {
    nv_bool on;
    u32 port;                       /* index into ports[] */
    u32 outps;                      /* DCB mask */
    struct nv50_disp_timing t;
    u32 scale;                      /* NV50_SCALE_* in effect (analog: CENTRE, 1:1 anyway) */
    struct nv50_disp_view view;
};

struct nv50_native {
    u8 *rom;                        /* the PROM image (os_malloc), NV50_NATIVE_ROM_SIZE */
    struct nv50_bios bios;
    nv_bool bios_ok;
    u32 state;                      /* NV50_DISPS_* (api.h) */
    struct nv50_port port[NV50_NATIVE_PORTS];
    u32 screens;                    /* ports with a screen */
    nv_bool blind;                  /* no screen found: blind_port, all its signals, the no-EDID cap */
    u32 blind_port;                 /* index: the port the VBIOS drove at takeover, else the first the board has */
    /* The session's primary: the port head 0 drove at the last set and the
     * request's `primary` that chose it. While requests name the same
     * `primary`, head 0 stays on that port whatever a rescan found since
     * (nv50_native_rescan): a screen plugged in later never moves the
     * desktop by itself. */
    nv_bool prim_held;
    u32 prim_port, prim_pref;
    nv_bool stale;                  /* a rescan found other screens than the mode up was set with */
    u32 rescans, rescan_changes;    /* statistics for the log */
    /* the policy of the mode up (mode_set_in) */
    u32 pol_primary, pol_secondary, pol_scale[NV50_NATIVE_PORTS];
    struct nv50_native_head head[NV50_DISP_HEADS];
    u32 sec_why;                    /* NV50_SEC_* of the last set */
    u32 refresh;                    /* the primary's rate, Hz */
    struct nv50_mode cur;           /* the mode up (id ~0: none) */
    struct nv50_disp_fb fb;
    struct nv50_bo *lut;            /* 8 bpp: two LUT tables (NV50_DISP_LUT_BYTES each, 4 KiB apart), both heads */
    u32 lut_half;                   /* the table the heads show now, 0 or 1 */
    u32 palette[256];               /* the palette as set (0x00RRGGBB) */
    /* the gamma ramp (api.h GAMMA_SET): red, green, blue, 256 each; the
     * identity (i * 257) until a client sets another, and again after
     * every release, give-up and mode set but one with gamma_keep */
    u16 gamma[768];
    nv_bool gamma_on;               /* not the identity: the LUT carries it (HIRES at 16/32 bpp) */
    nv_bool gamma_keep;             /* the next mode set loads the ramp into its LUT (nv50_native_gamma_keep; taken by it) */
    u32 gamma_sets, gamma_resets, gamma_kept;   /* statistics for the log */
    u32 scan_base;                  /* the last SCANOUT_BASE */
    u32 sets, releases, inits;      /* statistics for the log */
    u32 set_retries;                /* mode sets that failed once and were tried again (nv50_native_mode_set's rung 1) */
    nv_bool released_busy;          /* the last release found the core channel still busy (the next mode set checks first) */
    /* the last give-up (native.c GIVE_UP_*, 0 none) and the session's
     * retries of the native path after one: a MODE_SET after give-up B
     * runs the ladder again, NV50_NATIVE_RETRIES times a session */
    u32 gave_up;
    u32 path_retries;
    u64 ladder_t0;                  /* os_time_us at the ladder's start (the safe set's time limit) */
    u32 safe_sets;                  /* mode sets that went to the safe set (statistics) */
    /* M8: the hardware cursor. The image BO holds two 16 KiB images (a
     * shape change writes the other one and switches: the engine may still
     * read the old one until the vertical blank); `hwcur` is what the
     * heads show (re-pushed by every mode set, so the shape survives a
     * mode change and a release); `shape` is the last CURSOR_SET's verdict. */
    struct nv50_bo *curs_bo;        /* 2 x NV50_CURS_IMAGE_BYTES, 256-byte aligned */
    u32 curs_half;                  /* the image the heads show now, 0 or 1 */
    struct nv50_disp_cursor hwcur;
    struct nv50_cursor_set_out shape;
    u32 curs_hot_x, curs_hot_y;     /* the shape's hot spot (CURSOR_MOVE subtracts it) */
    s32 curs_x, curs_y;             /* the last CURSOR_MOVE (hot spot position), re-sent after a mode set */
    nv_bool curs_pos_known;
    u32 curs_sets, curs_moves;      /* statistics */
    /* API 9: DISP_IDENTIFY's pictures, one per head (the desktop's size
     * and format), kept until the next mode set or release */
    struct nv50_bo *ident_bo[NV50_DISP_HEADS];
    nv_bool ident_on;
};
#define NV50_NATIVE_ROM_SIZE    0x10000

#endif /* NV50_DISP_H */
