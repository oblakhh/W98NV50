/* SPDX-License-Identifier: MIT */
/*
 * prof.h - nv50hal.dll's profile: where the CPU's time goes and where it
 * waits for the GPU (hal32/design.md "Profile").
 *
 * Off unless HKLM\Software\W98NV50\nv50 Profile (DWORD) is non-zero, read
 * at every ContextCreate (d3d/context.c, like PsDebug). Off, each probe is
 * one load and a branch; on, a probe is an rdtsc and a few adds into the
 * shared accumulators, nothing is logged in the hot path. Every interval
 * (2 s, or Profile's value in ms when it is 500 or more) one summary
 * block goes to the HAL log at the first HAL exit after it, another for
 * the whole context at ContextDestroy (prof.c prof_report).
 *
 * Time is kept per category, exclusive: a category pushed inside another
 * (a wait inside a texture bind, a VxD call inside a flip) is taken out of
 * the outer one, so the categories add up to the time spent inside the
 * HAL. The HAL entry points count inclusive too (prof_entry). Waits for
 * the GPU are categories of their own, one per call site.
 */
#ifndef NV50HAL_PROF_H
#define NV50HAL_PROF_H

/* categories of time: the phases, then one per wait site (PC_WAIT + PW_*) */
enum {
    PC_DP2,         /* DrawPrimitives2 itself: the token walk, state tokens, state blocks */
    PC_SCAN,        /* the walk before it: which vertices the call's tokens use (dp2.c vertices_used) */
    PC_LOOKUP,      /* surface handle lookups and buffer checks (d3d_surface, buffer_of) */
    PC_PREP,        /* draw validation: framebuffer bind, key building, lights (draw.c prepare) */
    PC_PROG,        /* program lookup, compiles, linkage, program binds */
    PC_TEX,         /* texture binds: uploads, samplers, TIC/TSC binds */
    PC_RS,          /* render state and viewport methods */
    PC_CONST,       /* constants: building and pushing them */
    PC_VTX,         /* vertices into the ring (CPU copies) and stream binds */
    PC_IDX,         /* indices: range scans and inline index methods */
    PC_EMIT,        /* the draw methods themselves */
    PC_SUBMIT,      /* kicks: REF fence and IB_PUT (chan_submit) */
    PC_SHADOW,      /* render target shadow copies (emitting them) */
    PC_CPUCOPY,     /* CPU copies of Blt (system memory) and TEXBLT */
    PC_CLEAR,       /* Clear2 / DP2 CLEAR */
    PC_FLIP,        /* Flip itself */
    PC_LOCK,        /* Lock itself */
    PC_BLT,         /* Blt itself */
    PC_OTHER,       /* every other HAL entry */
    PC_VXD,         /* DeviceIoControl into nv50core.vxd */
    PC_LOG,         /* hal_log */
    PC_WAIT         /* + PW_*: waits */
};

/* where the CPU waits for the GPU (or the display) */
enum {
    PW_FLIP_GPU,    /* flip_write: the new picture's GPU work done before its start is written */
    PW_FLIP_LINE,   /* flip_write: not in the 8 lines before the take point */
    PW_FLIP_LEAD,   /* Flip (latest wins): the GPU work of the Flip FLIP_LEAD flips back (flip_lead) */
    PW_ONSCREEN,    /* flip_wait_for: memory still on screen (vsync on) */
    PW_LOCK,        /* Lock: the surface's last fence */
    PW_BLT,         /* Blt: a blit that touches the primary finishes before Blt returns */
    PW_SYSBLT,      /* Blt from system memory: the destination idle */
    PW_GDI,         /* wait_gdi: the GDI channel's last fence */
    PW_RING,        /* the vertex ring: a segment's last use (hw.c seg_take) */
    PW_PB,          /* pushbuffer or IB ring full */
    PW_TEXBLT,      /* TEXBLT: source/destination idle */
    PW_TEXFREE,     /* a texture's copy freed / the TSC table full */
    PW_PROGDROP,    /* a program dropped from the full cache */
    PW_FREE,        /* a surface, flip chain or shadow freed */
    PW_INIT,        /* channel and 3D buffers set up, torn down */
    PW_VBLANK,      /* WaitForVerticalBlank */
    PW_TEXCONV,     /* a converted texture upload (L6V5U5): the level's last writer done */
    PW_HALLOCK,     /* hal_enter: the HAL lock held by another thread (outside the entry's time; passed:
                     * taken at once) */
    PW_N
};
#define PC_N (PC_WAIT + PW_N)

/* HAL entry points, inclusive */
enum { PE_DP2, PE_CLEAR, PE_FLIP, PE_LOCK, PE_BLT, PE_OTHER, PE_N };

/* counts */
enum {
    PK_FRAMES,      /* accepted flips */
    PK_DP2,         /* DrawPrimitives2 calls */
    PK_DRAWS,       /* draws emitted */
    PK_DRAWSKIP,    /* draws prepare() refused */
    PK_KICKS,       /* submits (each with a REF_CNT, which waits for the engine to idle) */
    PK_FREADS,      /* fence (REF) reads: an uncached read of the control page each */
    PK_TEXFLUSH,    /* texture cache flushes (TIC/TSC flush, GRAPH_SERIALIZE) */
    PK_TEXUP,       /* texture levels copied into their block-linear copy */
    PK_TEXBIND,     /* d3dtex_bind calls */
    PK_TEXBINDHW,   /* of those, TIC/TSC binds emitted */
    PK_PROGBIND,    /* program pairs bound (g3d_programs) */
    PK_COMPILE,     /* programs compiled */
    PK_RS,          /* render state blocks emitted */
    PK_VP,          /* viewports emitted */
    PK_VSCONST,     /* vertex constant sets built (and sent as a difference) */
    PK_PSCONST,     /* pixel constant sets built */
    PK_STREAMS,     /* vertex stream binds */
    PK_LOOKUP,      /* surface handle table lookups */
    PK_LOOKSTEP,    /* entries those lookups compared (hash chain) */
    PK_VXD,         /* VxD calls */
    PK_RESOLVE,     /* shadow -> linear copies */
    PK_SHUP,        /* linear -> shadow copies */
    PK_FLIPSTILL,   /* Flip answered WASSTILLDRAWING */
    PK_BLTSTILL,    /* GetBltStatus answered WASSTILLDRAWING */
    PK_VTXREUSE,    /* DX8 draws whose vertices an earlier copy of the call held (vtx.h) */
    PK_BINDKEPT,    /* stream bindings kept: the draw's were the ones bound */
    PK_PALCONV,     /* P8 texture levels converted with their palette (d3d/texture.c) */
    PK_N
};

/* bytes */
enum {
    PB_VTX,         /* vertices the CPU copied into the ring (VRAM through BAR1) */
    PB_IDX,         /* indices pushed inline */
    PB_CONST,       /* constant data pushed (CB_DATA words; only those that changed) */
    PB_PUSH,        /* pushbuffer submitted, all of it */
    PB_CPUCOPY,     /* Blt from system memory and TEXBLT, by the CPU */
    PB_SCAN,        /* indices read on the CPU for their range (dp2.c index_range, vertices_used) */
    PB_GPUCOPY,     /* 2D-engine copies: shadows, texture uploads (GPU side) */
    PB_N
};

extern DWORD prof_on;

void prof_enable(DWORD v);              /* the registry value (context.c, at ContextCreate) */
void prof_context(DWORD id, BOOL created);  /* ContextCreate (the context total restarts) / ContextDestroy (its report) */
void prof_push_(int cat);
void prof_pop_(int cat);
void prof_entry_(int ent);              /* retags the entry hal_enter pushed */
void prof_enter_(void);                 /* hal_enter / hal_leave */
void prof_leave_(void);
void prof_wait_check_(int site);        /* a wait site was reached and had nothing to wait for */
void prof_ring_wait_(DWORD polls);      /* pb.c's wait callback (no push: it ends when pb_space returns) */
void prof_flip_still_(BOOL still);      /* Flip refused (TRUE) or accepted (FALSE) */
void prof_vxd_(DWORD code, unsigned long long ticks);
void prof_lock_wait_(unsigned long long ticks);     /* hal_enter, with the lock taken: waited that long (0: not) */
void prof_reset_stack(void);                        /* hal_recover: the categories another thread left open */
extern DWORD prof_k[PK_N];
extern unsigned long long prof_b[PB_N];

#define PROF_PUSH(c)        do { if (prof_on) prof_push_(c); } while (0)
#define PROF_POP(c)         do { if (prof_on) prof_pop_(c); } while (0)
#define PROF_ENTRY(e)       do { if (prof_on) prof_entry_(e); } while (0)
#define PROF_COUNT(k, n)    do { if (prof_on) prof_k[k] += (DWORD)(n); } while (0)
#define PROF_BYTES(b, n)    do { if (prof_on) prof_b[b] += (unsigned long long)(n); } while (0)
/* a wait at site s: PROF_WAIT_BEGIN when it is going to spin, END after */
#define PROF_WAIT_CHECK(s)  do { if (prof_on) prof_wait_check_(s); } while (0)
#define PROF_WAIT_BEGIN(s)  PROF_PUSH(PC_WAIT + (s))
#define PROF_WAIT_END(s)    PROF_POP(PC_WAIT + (s))

static __inline unsigned long long prof_tsc(void)
{
    DWORD lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((unsigned long long)hi << 32) | lo;
}

#endif
