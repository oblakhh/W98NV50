/*
 * disp.h - the native display engine (PDISPLAY, EVO) for modesetting
 * M3/M4 (docs/modeset-plan.md): the EVO core channel, the supervisor
 * interrupts with the VBIOS IED scripts, head/SOR programming.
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
 * Layout:
 *   core/disp/evo.c   the core channel: instance block, RAMHT, ctxdmas,
 *                     push buffer, notifier, UPDATE, capabilities, the
 *                     method mirror dump
 *   core/disp/disp.c  engine init/fini, interrupts, supervisor, IED
 *                     scripts, IOR power/clock/state
 *   core/disp/mode.c  head/OR methods and the mode set
 *
 * Everything is reached through `struct nv50_core *c` and lives in
 * `c->disp`, allocated by nv50_disp_init. Portable (GCC and Open Watcom,
 * CLAUDE.md rule 2). Every wait has a timeout that logs the PDISPLAY
 * state first (rule 7). From source, verified on the card where
 * docs/hw/STATUS.md says so.
 */
#ifndef NV50_DISP_H
#define NV50_DISP_H

#include "nv50core/core.h"
#include "bios/bios.h"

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

/* A mode as DRM describes it (drm_display_mode crtc_* fields), the input
 * of nv50_disp_mode_calc. */
struct nv50_disp_timing {
    u32 clock;          /* kHz */
    u16 hdisplay, hsync_start, hsync_end, htotal;
    u16 vdisplay, vsync_start, vsync_end, vtotal;
    nv_bool nhsync, nvsync;     /* negative sync polarity */
};

/* The core channel: nvkm_disp_chan (chid 0) + dispnv50 nv50_dmac */
struct nv50_evo_core {
    struct nv50_bo *push;       /* 4 KiB VRAM, CPU mapped */
    struct nv50_bo *sync;       /* 4 KiB VRAM notifier ("disp->sync"), CPU mapped */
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
};

struct nv50_disp_ramht_ent { u32 co, handle; struct nv50_gpuobj inst; };

struct nv50_disp {
    const struct nv50_bios *bios;       /* the ROM, for IED scripts and PLLs; may be NULL (no scripts then) */
    struct nv50_gpuobj inst;            /* 64 KiB: RAMHT, then the ctxdmas (disp->inst) */
    struct nv50_gpuobj ramht;           /* 4 KiB at inst + 0 (disp->ramht) */
    u32 ramht_bits, ramht_n;
    struct nv50_disp_ramht_ent ramht_ent[NV50_DISP_RAMHT_OBJ];

    struct nv50_head head[NV50_DISP_HEADS];
    struct nv50_ior dac[NV50_DISP_DACS], sor[NV50_DISP_SORS], pior[NV50_DISP_PIORS];
    u32 dac_mask, sor_mask, pior_mask;

    struct nv50_dcb_output outp[NV50_DISP_OUTPS];   /* DCB entries, index = DCB index */
    nv_bool outp_valid[NV50_DISP_OUTPS];
    u32 outp_count;

    struct nv50_evo_core core;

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
    /* nv50tool --keep only, never the VxD: nv50_disp_fini releases our
     * memory but leaves the channel running, so the picture survives the
     * process (deactivating the core channel on this card resets the head
     * state and the scanout stops, STATUS.md 2026-11-08 M7 prep). The next
     * init deactivates it before touching the push address. */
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
 * ISR (STATUS.md 2026-11-08 M7 prep). */
#define NV50_DISP_SUPER_ACK     0x80000000u
#define NV50_DISP_CHAN_BUSY     0x80000000u

/* Test hooks (core/tests, nv50tool --fail-init N / --skip-super N): a
 * global, there is one card. Zero in production. */
struct nv50_disp_hooks {
    u32 fail_init;      /* nv50_disp_init fails after step N: 1 instance memory, 2 the registers, 3 the core channel */
    u32 skip_super;     /* nv50_disp_super drops the next N recorded requests without running or acking them (a lost interrupt) */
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
 * recorded, the channel's error interrupt off), then the engine's
 * interrupt enables off, a supervisor request still pending acked, then
 * the instance memory, RAMHT, ctxdmas, push buffer and notifier freed and
 * c->disp cleared. Leaves "channel off, scanout on": the picture stays,
 * the state the VBIOS leaves for VBE (0x48000008; ours reads 0x490e0008,
 * STATUS.md 2026-11-08). Safe on a half-initialised engine (the init's
 * unwind). Not under os_lock: it waits up to 2 s. */
void nv50_disp_fini(struct nv50_core *c);

/* nv50_disp_intr: from nv50_intr for PMC bit 0x04000000, in interrupt
 * context: errors acked and recorded (address/data words, the channel
 * marked), vblanks acked, supervisor bits acked and left pending, other
 * bits acked and counted. Nothing is logged here. */
void nv50_disp_intr(struct nv50_core *c);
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
typedef nv_bool (*nv50_disp_done_fn)(struct nv50_core *c, void *ctx);
int  nv50_disp_wait(struct nv50_core *c, nv50_disp_done_fn done, void *ctx, u32 ms);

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

/* ---------------------------------------------------------------- evo.c */

/* nv50_disp_core_init + the ctxdmas + core507d_init (SET_CONTEXT_DMA_NOTIFIER) */
int  nv50_evo_core_init(struct nv50_core *c);
/* nv50_disp_core_fini + nv50_disp_chan_intr(false): deactivate (0x610200
 * bits 4 then 1:0 off), wait up to 2 s for the state bits 0x001e0000 to
 * clear (on this card they never do: logged in full and passed over, as
 * nouveau does), record PUT in suspend_put, the channel's error interrupt
 * off. The scanout keeps running. */
void nv50_evo_core_fini(struct nv50_core *c);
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
    u64 vram_offset;    /* 256-byte aligned */
    u32 width, height;  /* pixels: the source (desktop) size, scaled onto the timing */
    u32 pitch;          /* bytes, 256-byte multiple */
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
 * the MS2130 capture card lose the picture (mode.c, STATUS.md 2026-11-08
 * M6). A tunable for M7 (the driver tab) and for sink experiments. */
extern u32 nv50_disp_overscan_color;

/* nv50_head_atomic_check_view without the overscan compensation (an HDMI
 * connector property; the sink is driven as DVI). Pure. */
void nv50_disp_view_calc(u32 src_w, u32 src_h, u32 out_w, u32 out_h, u32 scale, struct nv50_disp_view *v);

/* The whole mode set on head `head` driving DCB output `outp` (a TMDS
 * entry: SINGLE_TMDS_A/B by link, SOR by the DCB or mask): head mode/view/
 * core/base/ovly/dither/procamp, LUT off, DACs owning the head detached,
 * SOR_SET_CONTROL, then UPDATE with the notifier, running the supervisor
 * stages (IED scripts, VPLL, clocks) until it completes. `t` is the
 * output timing, `fb` the source surface, `scale` an nv50_disp_scale. */
int  nv50_disp_set_mode(struct nv50_core *c, u32 head, u32 outp, const struct nv50_disp_timing *t,
                        const struct nv50_disp_fb *fb, u32 scale);

/* The CEA 1920x1080p60 timing (the MS2130's preferred mode, and the
 * fixed output timing when a sink has no usable EDID) */
void nv50_disp_timing_1080p60(struct nv50_disp_timing *t);

#endif /* NV50_DISP_H */
