/* SPDX-License-Identifier: MIT */
/*
 * prof.c - the HAL's profile (prof.h): accumulators, the rdtsc clock
 * calibrated once against QueryPerformanceCounter, the summary blocks.
 *
 * The accumulators are the DLL's shared data like everything else here
 * (the HAL lock serialises the entries, hal.h), so the stack of open
 * categories is one for the whole system; only the lock's owner touches
 * it (hal_log checks hal_inside). A pop finds its category on the
 * stack, so an early return that skips a pop costs accuracy, never the
 * stack (what lies above is closed with it); a pop with nothing to match
 * is ignored.
 */
#include "hal.h"

DWORD prof_on;
DWORD prof_k[PK_N];
unsigned long long prof_b[PB_N];

typedef unsigned long long u64t;

typedef struct {
    u64t t[PC_N];               /* ticks, exclusive */
    DWORD n[PC_N];              /* pushes (for waits: the times the CPU waited) */
    u64t te[PE_N];              /* ticks, inclusive, outermost entries only */
    DWORD ne[PE_N];
    DWORD chk[PW_N];            /* wait sites reached with nothing to wait for */
    u64t held;                  /* ticks from Flip's first WASSTILLDRAWING to the flip taken (the runtime's spin) */
    DWORD nheld;
    u64t tv[8];                 /* VxD calls by code (vxd_slot) */
    DWORD nv[8];
    DWORD k[PK_N];
    u64t b[PB_N];
    u64t t0, t1;                /* rdtsc at the start and the end */
} ACC;

static ACC iv, run;             /* this interval; the context's whole run */
static double tsc_hz;
static DWORD interval_ms = 2000, run_ctx, n_reports;
static u64t interval_ticks, held_since;

#define DEPTH 32
static struct { int cat, ent; u64t t0, child; } st[DEPTH];
static int depth;

static const char *const vxd_names[8] = { "status", "base", "settings", "fence", "alloc", "free", "clocks", "other" };
static int vxd_slot(DWORD code)
{
    switch (code) {
    case NV50_IOCTL_SCANOUT_STATUS: return 0;
    case NV50_IOCTL_SCANOUT_BASE: return 1;
    case NV50_IOCTL_SETTINGS_GET: return 2;
    case NV50_IOCTL_FENCE_WAIT: return 3;
    case NV50_IOCTL_BO_ALLOC: return 4;
    case NV50_IOCTL_BO_FREE: return 5;
    case NV50_IOCTL_CLOCKS_GET: return 6;
    }
    return 7;
}

/* ------------------------------------------------------------ the stack */

static void close_top(u64t now)
{
    int i = --depth;
    u64t dur = now - st[i].t0, self = dur > st[i].child ? dur - st[i].child : 0;
    iv.t[st[i].cat] += self;
    if (st[i].ent >= 0 && i == 0) {
        iv.te[st[i].ent] += dur;
        iv.ne[st[i].ent]++;
    }
    if (i > 0) st[i - 1].child += dur;
}

void prof_push_(int cat)
{
    if (depth >= DEPTH) return;
    st[depth].cat = cat;
    st[depth].ent = -1;
    st[depth].child = 0;
    iv.n[cat]++;
    st[depth].t0 = prof_tsc();
    depth++;
}

void prof_pop_(int cat)
{
    u64t now = prof_tsc();
    int i;
    for (i = depth - 1; i >= 0 && st[i].cat != cat; i--)
        ;
    if (i < 0) return;
    while (depth > i) close_top(now);
}

void prof_entry_(int ent)
{
    static const int cat[PE_N] = { PC_DP2, PC_CLEAR, PC_FLIP, PC_LOCK, PC_BLT, PC_OTHER };
    if (!depth || st[depth - 1].ent < 0) return;
    iv.n[st[depth - 1].cat]--;
    st[depth - 1].cat = cat[ent];
    st[depth - 1].ent = ent;
    iv.n[cat[ent]]++;
}

void prof_enter_(void)
{
    prof_push_(PC_OTHER);
    if (depth) st[depth - 1].ent = PE_OTHER;
}

static void report(const ACC *a, const char *what);
static void flush_interval(void);

void prof_leave_(void)
{
    int i;
    for (i = depth - 1; i >= 0 && st[i].ent < 0; i--)
        ;
    if (i < 0) return;
    {
        u64t now = prof_tsc();
        while (depth > i) close_top(now);
        if (!depth && now - iv.t0 >= interval_ticks) flush_interval();
    }
}

void prof_wait_check_(int site)
{
    iv.chk[site]++;
}

/* pb.c calls its wait callback once per poll, polls 0 first; the time
 * between polls is the wait's, taken out of whatever category is open */
void prof_ring_wait_(DWORD polls)
{
    static u64t last;
    u64t now = prof_tsc();
    if (!polls) {
        iv.n[PC_WAIT + PW_PB]++;
    } else {
        u64t d = now - last;
        iv.t[PC_WAIT + PW_PB] += d;
        if (depth) st[depth - 1].child += d;
    }
    last = now;
}

void prof_flip_still_(BOOL still)
{
    u64t now = prof_tsc();
    if (still) {
        if (!held_since) held_since = now;
    } else if (held_since) {
        iv.held += now - held_since;
        iv.nheld++;
        held_since = 0;
    }
}

/* hal_recover: what another thread left open on the stack is gone */
void prof_reset_stack(void)
{
    depth = 0;
    held_since = 0;
}

void prof_lock_wait_(u64t ticks)
{
    if (!ticks) {
        iv.chk[PW_HALLOCK]++;
        return;
    }
    iv.n[PC_WAIT + PW_HALLOCK]++;
    iv.t[PC_WAIT + PW_HALLOCK] += ticks;
}

void prof_vxd_(DWORD code, u64t ticks)
{
    int s = vxd_slot(code);
    iv.tv[s] += ticks;
    iv.nv[s]++;
}

/* ------------------------------------------------------------ on and off */

static void calibrate(void)
{
    LARGE_INTEGER f, a, b;
    u64t t0, t1;
    tsc_hz = 0;
    if (!QueryPerformanceFrequency(&f) || !f.QuadPart) return;
    QueryPerformanceCounter(&a);
    t0 = prof_tsc();
    do QueryPerformanceCounter(&b); while ((b.QuadPart - a.QuadPart) * 1000 < f.QuadPart * 50);  /* 50 ms */
    t1 = prof_tsc();
    tsc_hz = (double)(t1 - t0) * (double)f.QuadPart / (double)(b.QuadPart - a.QuadPart);
}

static void acc_zero(ACC *a)
{
    ZeroMemory(a, sizeof *a);
    a->t0 = a->t1 = prof_tsc();
}

void prof_enable(DWORD v)
{
    DWORD ms = v >= 500 ? v : 2000;
    if (!v) {
        if (prof_on) {
            prof_on = 0;
            hal_log("profile off");
        }
        return;
    }
    if (prof_on && ms == interval_ms) return;
    if (!tsc_hz) calibrate();
    if (tsc_hz < 1e6) {
        hal_log("profile: rdtsc could not be calibrated against QueryPerformanceCounter: stays off");
        prof_on = 0;
        return;
    }
    interval_ms = ms;
    interval_ticks = (u64t)(tsc_hz * (double)ms / 1000.0);
    depth = 0;
    held_since = 0;
    ZeroMemory(prof_k, sizeof prof_k);
    ZeroMemory(prof_b, sizeof prof_b);
    acc_zero(&iv);
    acc_zero(&run);
    hal_log("profile on: rdtsc %lu.%03lu MHz against QueryPerformanceCounter, a summary every %lu ms",
            (DWORD)(tsc_hz / 1e6), (DWORD)(tsc_hz / 1e3) % 1000, ms);
    prof_on = 1;
}

/* ------------------------------------------------------------ summaries */

static void acc_add(ACC *d, const ACC *s)
{
    int i;
    for (i = 0; i < PC_N; i++) { d->t[i] += s->t[i]; d->n[i] += s->n[i]; }
    for (i = 0; i < PE_N; i++) { d->te[i] += s->te[i]; d->ne[i] += s->ne[i]; }
    for (i = 0; i < PW_N; i++) d->chk[i] += s->chk[i];
    for (i = 0; i < 8; i++) { d->tv[i] += s->tv[i]; d->nv[i] += s->nv[i]; }
    for (i = 0; i < PK_N; i++) d->k[i] += s->k[i];
    for (i = 0; i < PB_N; i++) d->b[i] += s->b[i];
    d->held += s->held;
    d->nheld += s->nheld;
    d->t1 = s->t1;
}

/* v with one decimal below a million, whole above, in millions ("M")
 * from 4e9 (wvsprintf has no %f) */
static char *f1(char *o, double v)
{
    DWORD x;
    if (v < 0) { *o++ = '-'; v = -v; }
    if (v >= 4e9) return o + wsprintfA(o, "%luM", (DWORD)(v < 4e15 ? v / 1e6 : 4e9));
    if (v >= 1e6) return o + wsprintfA(o, "%lu", (DWORD)(v + 0.5));
    x = (DWORD)(v * 10.0 + 0.5);
    return o + wsprintfA(o, "%lu.%lu", x / 10, x % 10);
}

typedef struct { char buf[1000], *o; } LINE;
static void ln_start(LINE *l, const char *head) { l->o = l->buf + wsprintfA(l->buf, "%s", head); }
static void ln_s(LINE *l, const char *s)
{
    while (*s && l->o < l->buf + sizeof l->buf - 40) *l->o++ = *s++;
    *l->o = 0;
}
static void ln_f(LINE *l, double v) { if (l->o < l->buf + sizeof l->buf - 40) l->o = f1(l->o, v); *l->o = 0; }

static const char *const cat_names[PC_WAIT] = {
    "walk", "scan", "lookup", "prep", "prog", "tex", "rs", "const", "vtx", "idx", "emit", "submit", "shadow",
    "cpucopy", "clear", "flip", "lock", "blt", "other", "vxd", "log"
};
static const char *const wait_names[PW_N] = {
    "flip_gpu", "flip_line", "flip_lead", "onscreen", "lock", "blt", "sysblt", "gdi", "ring", "pb", "texblt", "texfree",
    "progreset", "free", "init", "vblank", "texconv", "hallock"
};
static const char *const ent_names[PE_N] = { "dp2", "clear", "flip", "lock", "blt", "other" };
static const char *const k_names[PK_N] = {
    "frames", "dp2", "draws", "skipped", "kicks", "fence reads", "tex flushes", "tex uploads", "tex binds",
    "tex binds emitted", "program binds", "compiles", "rs", "viewports", "vs const", "ps const", "stream binds",
    "lookups", "lookup steps", "vxd", "resolves", "shadow uploads", "flip still", "blt still", "vertex reuses",
    "binds kept", "P8 conversions"
};
static const char *const b_names[PB_N] = { "vertices", "indices", "constants", "pushbuffer", "cpu copies",
                                           "index scan", "gpu copies" };

static void report(const ACC *a, const char *what)
{
    struct nv50_clocks ck;
    LINE l;
    double us = 1e6 / tsc_hz, secs = (double)(a->t1 - a->t0) / tsc_hz, per, hal = 0, waits = 0;
    const char *unit;
    int i;
    BOOL frames = a->k[PK_FRAMES] != 0;
    char head[64];
    if (secs <= 0) secs = 1e-6;
    per = frames ? (double)a->k[PK_FRAMES] : secs;
    unit = frames ? "fr" : "s";
    for (i = 0; i < PE_N; i++) hal += (double)a->te[i];
    for (i = 0; i < PW_N; i++) waits += (double)a->t[PC_WAIT + i];
    ZeroMemory(&ck, sizeof ck);
    wsprintfA(head, "prof %s ", what);

    ln_start(&l, head);
    ln_f(&l, secs);
    ln_s(&l, " s: ");
    l.o += wsprintfA(l.o, "%lu frames (", a->k[PK_FRAMES]);
    ln_f(&l, a->k[PK_FRAMES] / secs);
    ln_s(&l, " fps), dp2 ");
    ln_f(&l, a->k[PK_DP2] / per);
    ln_s(&l, "/"); ln_s(&l, unit); ln_s(&l, ", draws ");
    ln_f(&l, a->k[PK_DRAWS] / per);
    ln_s(&l, "/"); ln_s(&l, unit); ln_s(&l, " (refused ");
    ln_f(&l, a->k[PK_DRAWSKIP] / per);
    ln_s(&l, "); in the HAL ");
    ln_f(&l, hal * us / per);
    ln_s(&l, " us/"); ln_s(&l, unit); ln_s(&l, " of ");
    ln_f(&l, (double)(a->t1 - a->t0) * us / per);
    ln_s(&l, " ("); ln_f(&l, 100.0 * hal / (double)(a->t1 - a->t0 ? a->t1 - a->t0 : 1)); ln_s(&l, " %), waiting ");
    ln_f(&l, waits * us / per);
    ln_s(&l, " us/"); ln_s(&l, unit);
    if (vxd_call(NV50_IOCTL_CLOCKS_GET, NULL, 0, &ck, sizeof ck) == 0 && ck.flags)
        l.o += wsprintfA(l.o, "; clocks core %lu shader %lu memory %lu MHz", (DWORD)(ck.core / 1000), (DWORD)(ck.shader / 1000),
                         (DWORD)(ck.memory / 1000));
    hal_log("%s", l.buf);

    /* exclusive time per category (they add up to the HAL's time) */
    ln_start(&l, head);
    ln_s(&l, "us/"); ln_s(&l, unit); ln_s(&l, ":");
    for (i = 0; i < PC_WAIT; i++) {
        if (!a->t[i]) continue;
        ln_s(&l, " "); ln_s(&l, cat_names[i]); ln_s(&l, " ");
        ln_f(&l, (double)a->t[i] * us / per);
    }
    ln_s(&l, " | wait "); ln_f(&l, waits * us / per);
    ln_s(&l, " | entries (calls x us)");
    for (i = 0; i < PE_N; i++) {
        if (!a->ne[i]) continue;
        ln_s(&l, " "); ln_s(&l, ent_names[i]); ln_s(&l, " ");
        ln_f(&l, a->ne[i] / per); ln_s(&l, "x"); ln_f(&l, a->ne[i] ? (double)a->te[i] * us / a->ne[i] : 0);
    }
    hal_log("%s", l.buf);

    /* the waits by site: times waited x average us (sites reached with nothing to wait for) */
    ln_start(&l, head);
    ln_s(&l, "waits/"); ln_s(&l, unit); ln_s(&l, ":");
    for (i = 0; i < PW_N; i++) {
        if (!a->n[PC_WAIT + i] && !a->chk[i]) continue;
        ln_s(&l, " "); ln_s(&l, wait_names[i]); ln_s(&l, " ");
        ln_f(&l, a->n[PC_WAIT + i] / per); ln_s(&l, "x");
        ln_f(&l, a->n[PC_WAIT + i] ? (double)a->t[PC_WAIT + i] * us / a->n[PC_WAIT + i] : 0);
        ln_s(&l, "us (passed "); ln_f(&l, a->chk[i] / per); ln_s(&l, ")");
    }
    if (a->nheld) {
        ln_s(&l, "; Flip held by WASSTILLDRAWING (the runtime spins, outside the HAL) ");
        ln_f(&l, a->nheld / per); ln_s(&l, "x"); ln_f(&l, (double)a->held * us / a->nheld); ln_s(&l, "us");
    }
    hal_log("%s", l.buf);

    hal_lock_report(what);

    ln_start(&l, head);
    ln_s(&l, "counts/"); ln_s(&l, unit); ln_s(&l, ":");
    for (i = PK_KICKS; i < PK_N; i++) {
        if (!a->k[i]) continue;
        ln_s(&l, " "); ln_s(&l, k_names[i]); ln_s(&l, " ");
        ln_f(&l, a->k[i] / per);
    }
    hal_log("%s", l.buf);

    ln_start(&l, head);
    ln_s(&l, "bytes/"); ln_s(&l, unit); ln_s(&l, ":");
    for (i = 0; i < PB_N; i++) {
        if (!a->b[i]) continue;
        ln_s(&l, " "); ln_s(&l, b_names[i]); ln_s(&l, " ");
        ln_f(&l, (double)a->b[i] / per);
    }
    ln_s(&l, "; vxd calls (x us):");
    for (i = 0; i < 8; i++) {
        if (!a->nv[i]) continue;
        ln_s(&l, " "); ln_s(&l, vxd_names[i]); ln_s(&l, " ");
        ln_f(&l, a->nv[i] / per); ln_s(&l, "x"); ln_f(&l, (double)a->tv[i] * us / a->nv[i]);
    }
    hal_log("%s", l.buf);
}

/* the interval into the run's totals, reported when anything was drawn
 * or flipped; called with no category open */
static void flush_interval(void)
{
    DWORD on = prof_on;
    int i;
    for (i = 0; i < PK_N; i++) iv.k[i] = prof_k[i];
    for (i = 0; i < PB_N; i++) iv.b[i] = prof_b[i];
    iv.t1 = prof_tsc();
    prof_on = 0;                        /* the report's own VxD call and log lines are not counted */
    if (iv.k[PK_DP2] || iv.k[PK_FRAMES]) {
        char what[16];
        wsprintfA(what, "#%lu", ++n_reports);
        report(&iv, what);
    }
    prof_on = on;
    acc_add(&run, &iv);
    acc_zero(&iv);
    ZeroMemory(prof_k, sizeof prof_k);
    ZeroMemory(prof_b, sizeof prof_b);
}

void prof_context(DWORD id, BOOL created)
{
    DWORD on = prof_on;
    if (!prof_on) return;
    if (created) {
        flush_interval();
        acc_zero(&run);
        run_ctx = id;
        return;
    }
    flush_interval();
    prof_on = 0;
    if (run.k[PK_DP2] || run.k[PK_FRAMES]) {
        char what[32];
        wsprintfA(what, "ctx %lu total", id);
        report(&run, what);
    }
    prof_on = on;
    acc_zero(&run);
}
