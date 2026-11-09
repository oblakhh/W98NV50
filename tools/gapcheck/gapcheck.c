/*
 * gapcheck.c - offline analysis of a PsDebug 0x100000 capture
 * (hal32/d3d/capture.c, line formats in hal32/d3d/capfmt.h): the draws
 * with a ps 1.4 bound (3DMark2001 SE's Advanced Pixel Shader water), and
 * the pixels of each picture that no draw covered on the card.
 *
 *   build/gapcheck LOG [--session N] [--rec N | --all | --holes]
 *                      [--snap BITS] [--rule tl|bl] [--nofar] [--cull none|cw|ccw]
 *                      [--ppm FILE] [--max N]
 *   build/gapcheck --selftest
 *
 * LOG is the debugcon log (the "nv50hal: cap ..." lines; anything else is
 * skipped). A session is one Direct3D context (capture.c starts afresh with
 * each); the last one is analysed unless --session says. For each record
 * analysed (default: the full dump and every record whose picture had
 * uncovered runs; --holes: only those; --all: every one; --rec: that one):
 *
 *  1. the vertices of the draw through the vertex shader twice: (a) a
 *     reference evaluation of the vs 1.1 tokens written here from the D3D
 *     rules (independent of shader/: each operation in IEEE single, and
 *     again in double), (b) the program nv50hal compiles from the same
 *     tokens with the same options, run instruction by instruction in the
 *     bit-exact NV50 simulator (shader/backend/nv50/sim, MUL_ZERO_WINS as
 *     the HAL sets it); the largest differences of the clip and screen
 *     positions;
 *  2. the index stream the HAL pushes (hal32/d3d/idx.h, packed as draw.c's
 *     draw_elements packs it) decoded again and compared with the indices;
 *  3. the topology of the mesh: edges used by one triangle (the border, or
 *     cracks), edges used by more than two, T-junctions (a vertex strictly
 *     inside a one-triangle edge, in the position input's space), vertices
 *     at the same position under different indices;
 *  4. the triangles projected with D3D's viewport rules (integer pixel
 *     centres), snapped to 1/2^BITS pixel (default 8, 0: not snapped) and
 *     rasterised with D3D's top-left rule (--rule bl: horizontal edges at
 *     the bottom instead) on the render target's grid, culled as CULLMODE
 *     says (--cull: as given), the near plane clipped, depth outside the
 *     range dropped per pixel (--nofar: kept): the uncovered pixels inside
 *     the mesh (covered ones within 64 rows above and below), as runs; a
 *     gap is a run at most 3 px tall (the card's are 1 px), for (a) and
 *     for (b);
 *  5. for the model's gaps and every run the card left uncovered (cap hr):
 *     how often the model covers the pixel, which triangles contain its
 *     centre in exact arithmetic (unsnapped; cw / ccw: their winding on
 *     screen, D3D's CULL_CCW drops ccw), the nearest edges and how many
 *     triangles use each.
 *
 * --ppm writes the coverage of (b) for the last record analysed with gaps:
 * grey covered once, white twice or more, blue the model's gaps, red the
 * card's.
 */
#include "shader.h"
#include "ir/ir.h"
#include "interp/interp.h"
#include "backend/nv50/sim/sim.h"
#include "d3dasm.h"
#include "d3d/idx.h"
#include "d3d/capfmt.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef long long i64;

#define MAXC     96
#define MAXRS    32
#define NSTREAM  16
#define MAXSLOT  13                     /* oPos oFog oPts oD0 oD1 oT0..oT7 */

/* D3D render state numbers the analysis reads */
#define RS_CULLMODE        22
#define RS_CLIPPLANEENABLE 152

/* ------------------------------------------------------------ the capture */

struct state {                          /* what a record's draw ran with */
    unsigned long op, pt, nprims, ni, istride, lo, hi, nv, recw[8], nrecw;
    unsigned long rt_w, rt_h, vx, vy, vw, vh;
    float zmin, zmax;
    unsigned long rs_id[MAXRS], rs_v[MAXRS], nrs;
    float c[MAXC][4];
};

struct dump {                           /* a full dump's data */
    u32 *decl, ndecl, *vs, nvs, *ps, nps;
    unsigned long stride[NSTREAM], bytes[NSTREAM], avail[NSTREAM];
    int present[NSTREAM];
    u8 *ib;
    unsigned long ib_len, ib_got;
    u8 *vb[NSTREAM];
    unsigned long vb_len[NSTREAM], vb_got[NSTREAM];
    int nodata;
    /* a later draw's block is named by the FNV-1a sums of its indices and
     * vertices (IB.VB), or by number in logs before 2026-11-09 evening (the
     * name then computed from the data); a full dump by the sums of its
     * indices and each stream's vertices (from "cap sum", or computed) */
    long num;                           /* -1: named by its sums */
    u32 kib, kvb;
    u32 sum_ib, sum_vb[NSTREAM], nsum;  /* nsum: vertex sums, one per stream it reads */
    int has_sum;
    int kept;                           /* "cap kept": its data comes later ("cap data REC") */
};

struct run { u32 y, x, len; };

/* a later draw: one after the ps 1.4 draw, on its render target, before the
 * Flip (capture.c later_draw) */
struct later {
    unsigned long k, vs, fvf, ps;
    long blknum;                        /* the block by number (old logs), -1: by its sums kib.kvb */
    u32 kib, kvb;
    const struct dump *bp;              /* the block, found after the logs are read */
    struct state st;                    /* its draw line, and view, states, constants as it ran */
    float ffm[48];                      /* fixed function: WORLD, VIEW, PROJECTION (D3DMATRIX order) */
    int has_ffm, done;
};

struct clearrec { unsigned long w, h, flags, colour, zfmt; float z; };

struct record {
    unsigned long no, seen, tick;
    int full, dump, done;
    int stale;                          /* its indices or vertices changed and were not dumped */
    struct state st;
    struct run *holes;
    u32 nholes, cap_holes;
    unsigned long holes_px;
    int scanned;                        /* 1: the picture was scanned, -1: not scanned */
    char note[80];
    struct later *lat;                  /* the later draws of its picture */
    u32 nlat, caplat;
    int has_clear;                      /* the last clear of its render target before it */
    struct clearrec clear;
    u32 sum_ib, sum_vb[NSTREAM], nsum;  /* "cap frame ... sum": its data's sums, nsum vertex streams */
    int has_sum;
    const struct dump *dp;              /* its full dump, found after the logs are read */
};

struct vsh { unsigned long serial; u32 *decl, ndecl, *code, ncode; };

struct session {
    struct record *rec;
    u32 nrec, caprec;
    struct dump *dumps;
    u32 ndump, capdump;
    struct dump *blks;                  /* the later draws' data blocks, by number */
    u32 nblk;
    struct vsh *vsh;                    /* the later draws' vertex shaders */
    u32 nvsh;
    struct clearrec clears[8];          /* the last clear of each render target size */
    u32 nclears;
};

static struct session *sess;
static u32 nsess, capsess;

static void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) { fprintf(stderr, "gapcheck: out of memory\n"); exit(2); }
    return q;
}

static float f_of(u32 b)
{
    union { u32 u; float f; } x;
    x.u = b;
    return x.f;
}

static u32 b_of(float f)
{
    union { float f; u32 u; } x;
    x.f = f;
    return x.u;
}

static int hexval(int ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

/* hex digits of p into buf at off (bounded by len); returns the bytes taken */
static unsigned long put_hex(u8 *buf, unsigned long len, unsigned long off, const char *p)
{
    unsigned long n = 0;
    while (p[0] && p[1] && hexval(p[0]) >= 0 && hexval(p[1]) >= 0) {
        if (off + n < len) buf[off + n] = (u8)(hexval(p[0]) << 4 | hexval(p[1]));
        n++;
        p += 2;
    }
    return n;
}

static void put_tokens(u32 *t, u32 n, unsigned long off, const char *p)
{
    char *e;
    while (*p) {
        unsigned long v = strtoul(p, &e, 16);
        if (e == p) break;
        if (off < n) t[off] = (u32)v;
        off++;
        p = e;
    }
}

static struct session *cur_sess(void) { return nsess ? &sess[nsess - 1] : NULL; }

static struct record *new_record(struct session *S)
{
    struct record *r;
    if (S->nrec == S->caprec) {
        S->caprec = S->caprec ? 2 * S->caprec : 256;
        S->rec = (struct record *)xrealloc(S->rec, S->caprec * sizeof *S->rec);
    }
    r = &S->rec[S->nrec++];
    memset(r, 0, sizeof *r);
    return r;
}

static struct record *find_record(struct session *S, unsigned long no)
{
    u32 k;
    if (!S) return NULL;
    for (k = S->nrec; k-- > 0;)
        if (S->rec[k].no == no) return &S->rec[k];
    return NULL;
}

static void add_run(struct record *r, u32 y, u32 x, u32 len)
{
    if (r->nholes == r->cap_holes) {
        r->cap_holes = r->cap_holes ? 2 * r->cap_holes : 64;
        r->holes = (struct run *)xrealloc(r->holes, r->cap_holes * sizeof *r->holes);
    }
    r->holes[r->nholes].y = y;
    r->holes[r->nholes].x = x;
    r->holes[r->nholes].len = len;
    r->nholes++;
}

/* the state the lines describe so far, per session */
static struct state cur;
static struct record *open_rec;         /* between begin/frame and end/fend */
static int file_start;                  /* read_log: no line of this file parsed yet */
static long data_dump = -1;             /* between "cap data REC" and "cap dend": that record's dump */
static struct later *open_lat;          /* between later and lend */

/* a block's name: "IB.VB" (two hex sums) or a number (older logs) */
static int blk_name(const char *q, long *num, u32 *kib, u32 *kvb, const char **end)
{
    char *e;
    unsigned long a = strtoul(q, &e, 16);
    if (e != q && *e == '.') {
        const char *r = e + 1;
        unsigned long b = strtoul(r, &e, 16);
        if (e == r) return -1;
        *num = -1;
        *kib = (u32)a;
        *kvb = (u32)b;
    } else {
        a = strtoul(q, &e, 10);
        if (e == q) return -1;
        *num = (long)a;
        *kib = *kvb = 0;
    }
    if (end) *end = e;
    return 0;
}

static struct dump *blk_find(struct session *S, long num, u32 kib, u32 kvb, int add)
{
    u32 k;
    for (k = 0; k < S->nblk; k++)
        if (num >= 0 ? S->blks[k].num == num : (S->blks[k].num < 0 && S->blks[k].kib == kib && S->blks[k].kvb == kvb))
            return &S->blks[k];
    if (!add) return NULL;
    S->blks = (struct dump *)xrealloc(S->blks, (S->nblk + 1) * sizeof *S->blks);
    memset(&S->blks[S->nblk], 0, sizeof *S->blks);
    S->blks[S->nblk].num = num;
    S->blks[S->nblk].kib = kib;
    S->blks[S->nblk].kvb = kvb;
    return &S->blks[S->nblk++];
}

static struct vsh *vsh_get(struct session *S, unsigned long serial, int add)
{
    u32 k;
    for (k = 0; k < S->nvsh; k++)
        if (S->vsh[k].serial == serial) return &S->vsh[k];
    if (!add) return NULL;
    S->vsh = (struct vsh *)xrealloc(S->vsh, (S->nvsh + 1) * sizeof *S->vsh);
    memset(&S->vsh[S->nvsh], 0, sizeof *S->vsh);
    S->vsh[S->nvsh].serial = serial;
    return &S->vsh[S->nvsh++];
}

/* the draw line of a later draw: "ldraw REC K op ..." */
static void parse_draw(const char *q, struct state *st)
{
    const char *r = strstr(q, " rec ");
    st->nrecw = 0;
    sscanf(q, "op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu", &st->op, &st->pt, &st->nprims, &st->ni,
           &st->istride, &st->lo, &st->hi, &st->nv);
    if (r) {
        char *e;
        r += 5;
        while (st->nrecw < 8) {
            unsigned long v = strtoul(r, &e, 16);
            if (e == r) break;
            st->recw[st->nrecw++] = v;
            r = e;
        }
    }
}

static struct session *new_session(void)
{
    if (nsess == capsess) {
        capsess = capsess ? 2 * capsess : 4;
        sess = (struct session *)xrealloc(sess, capsess * sizeof *sess);
    }
    memset(&sess[nsess++], 0, sizeof *sess);
    memset(&cur, 0, sizeof cur);
    open_rec = NULL;
    open_lat = NULL;
    data_dump = -1;
    return cur_sess();
}

static void parse_line(const char *line)
{
    const char *p = strstr(line, "cap ");
    struct session *S = cur_sess();
    struct dump *D = S && data_dump >= 0 && (u32)data_dump < S->ndump ? &S->dumps[data_dump] :
                     S && S->ndump ? &S->dumps[S->ndump - 1] : NULL;
    unsigned long a, b, c2, d;
    char w[64];
    if (file_start) {                   /* every log its own sessions (--data) */
        file_start = 0;
        S = new_session();
        D = NULL;
        if (strstr(line, "cap: capture on")) return;
    }
    if (strstr(line, "cap: capture on")) {  /* ContextCreate with the capture on: a session starts */
        if (!S || S->nrec || S->nclears) new_session();
        return;
    }
    if (!p) return;
    p += 4;
    if (sscanf(p, "%63s", w) != 1) return;
    if (!strcmp(w, "begin")) {
        unsigned long no, seen, tick;
        if (sscanf(p, "begin %lu draw %lu tick %lu", &no, &seen, &tick) != 3) return;
        if (!S || (no == 1 && S->nrec)) S = new_session();     /* (older logs: no "capture on" line) */
        if (S->ndump == S->capdump) {
            S->capdump = S->capdump ? 2 * S->capdump : 4;
            S->dumps = (struct dump *)xrealloc(S->dumps, S->capdump * sizeof *S->dumps);
        }
        memset(&S->dumps[S->ndump], 0, sizeof *S->dumps);
        S->dumps[S->ndump++].num = -1;
        open_rec = new_record(S);
        open_rec->no = no;
        open_rec->seen = seen;
        open_rec->tick = tick;
        open_rec->full = 1;
        open_rec->dump = (int)S->ndump - 1;
        return;
    }
    if (!S) return;
    if (!strcmp(w, "frame")) {
        unsigned long no, seen, tick;
        if (sscanf(p, "frame %lu draw %lu tick %lu", &no, &seen, &tick) != 3) return;
        open_rec = new_record(S);
        open_rec->no = no;
        open_rec->seen = seen;
        open_rec->tick = tick;
        open_rec->dump = S->ndump ? (int)S->ndump - 1 : -1;
        if (strstr(p, " sum ")) {        /* its data is found by these sums (capture.c data_now) */
            const char *q = strstr(p, " sum ") + 5;
            char *e;
            open_rec->sum_ib = (u32)strtoul(q, &e, 16);
            for (q = e; open_rec->nsum < NSTREAM; q = e) {
                unsigned long v = strtoul(q, &e, 16);
                if (e == q) break;
                open_rec->sum_vb[open_rec->nsum++] = (u32)v;
            }
            open_rec->has_sum = 1;
        } else if (strstr(p, "changed")) {
            open_rec->stale = 1;
            snprintf(open_rec->note, sizeof open_rec->note, "data changed, not dumped");
        }
        return;
    }
    if (!strcmp(w, "end") || !strcmp(w, "fend")) {
        if (open_rec) {
            u32 k;
            open_rec->st = cur;
            open_rec->done = 1;
            if (open_rec->full && D && D->has_sum) {  /* a full record is found by its sums too (--data) */
                open_rec->sum_ib = D->sum_ib;
                memcpy(open_rec->sum_vb, D->sum_vb, sizeof D->sum_vb);
                open_rec->nsum = D->nsum;
                open_rec->has_sum = 1;
            }
            for (k = 0; k < S->nclears; k++)        /* the last clear of a target this size */
                if (S->clears[k].w == cur.rt_w && S->clears[k].h == cur.rt_h) {
                    open_rec->has_clear = 1;
                    open_rec->clear = S->clears[k];
                }
        }
        open_rec = NULL;
        return;
    }
    if (!strcmp(w, "clear")) {
        struct clearrec c;
        unsigned long zb;
        u32 k;
        if (sscanf(p, "clear %*u rt %lu %lu flags %lx colour %lx z %lx zfmt %lx", &c.w, &c.h, &c.flags, &c.colour, &zb,
                   &c.zfmt) != 6)
            return;
        c.z = f_of((u32)zb);
        for (k = 0; k < S->nclears && !(S->clears[k].w == c.w && S->clears[k].h == c.h); k++) {}
        if (k == S->nclears) {
            if (S->nclears == 8) k = 7;
            else S->nclears++;
        }
        if (!(c.flags & 2) && k < S->nclears && S->clears[k].w == c.w) c.z = S->clears[k].z;  /* no depth cleared */
        S->clears[k] = c;
        return;
    }
    if (!strcmp(w, "later")) {
        unsigned long rec, k, vs, fvf, ps;
        long num;
        u32 kib, kvb;
        const char *q;
        struct record *r;
        open_lat = NULL;
        if (sscanf(p, "later %lu %lu vs %lu fvf %lx ps %lu", &rec, &k, &vs, &fvf, &ps) != 5 || !(q = strstr(p, " blk ")) ||
            blk_name(q + 5, &num, &kib, &kvb, NULL))
            return;
        if (!(r = find_record(S, rec))) return;
        if (r->nlat == r->caplat) {
            r->caplat = r->caplat ? 2 * r->caplat : 16;
            r->lat = (struct later *)xrealloc(r->lat, r->caplat * sizeof *r->lat);
        }
        open_lat = &r->lat[r->nlat++];
        memset(open_lat, 0, sizeof *open_lat);
        open_lat->k = k;
        open_lat->vs = vs;
        open_lat->fvf = fvf;
        open_lat->ps = ps;
        open_lat->blknum = num;
        open_lat->kib = kib;
        open_lat->kvb = kvb;
        return;
    }
    if (!strcmp(w, "ldraw")) {
        const char *q = strstr(p, " op ");
        if (open_lat && q) parse_draw(q + 1, &open_lat->st);
        return;
    }
    if (!strcmp(w, "ffm")) {
        char *e;
        const char *q;
        u32 k;
        if (!open_lat) return;
        strtoul(p + 3, &e, 10);
        strtoul(e, &e, 10);
        for (q = e, k = 0; k < 48; k++) {
            unsigned long v = strtoul(q, &e, 16);
            if (e == q) break;
            open_lat->ffm[k] = f_of((u32)v);
            q = e;
        }
        open_lat->has_ffm = k == 48;
        return;
    }
    if (!strcmp(w, "lend")) {
        if (open_lat) {
            struct state keep = open_lat->st;
            open_lat->st = cur;             /* view, states, constants as the draw ran */
            open_lat->st.op = keep.op; open_lat->st.pt = keep.pt; open_lat->st.nprims = keep.nprims;
            open_lat->st.ni = keep.ni; open_lat->st.istride = keep.istride; open_lat->st.lo = keep.lo;
            open_lat->st.hi = keep.hi; open_lat->st.nv = keep.nv; open_lat->st.nrecw = keep.nrecw;
            memcpy(open_lat->st.recw, keep.recw, sizeof keep.recw);
            open_lat->done = 1;
        }
        open_lat = NULL;
        return;
    }
    if (!strcmp(w, "blkib")) {
        struct dump *B;
        long num;
        u32 kib, kvb;
        const char *q;
        if (blk_name(p + 6, &num, &kib, &kvb, &q) || sscanf(q, " bytes %lu istride %lu", &b, &c2) != 2 ||
            !(B = blk_find(S, num, kib, kvb, 1)))
            return;
        B->ib = (u8 *)xrealloc(B->ib, b ? b : 1);
        memset(B->ib, 0, b ? b : 1);
        B->ib_len = b;
        return;
    }
    if (!strcmp(w, "blkibx")) {
        char *e;
        long num;
        u32 kib, kvb;
        const char *q;
        unsigned long off;
        struct dump *B;
        if (blk_name(p + 7, &num, &kib, &kvb, &q) || !(B = blk_find(S, num, kib, kvb, 0))) return;
        off = strtoul(q, &e, 10);
        while (*e == ' ') e++;
        if (B->ib) B->ib_got += put_hex(B->ib, B->ib_len, off, e);
        return;
    }
    if (!strcmp(w, "blkvb")) {
        struct dump *B;
        long num;
        u32 kib, kvb;
        const char *q;
        if (blk_name(p + 6, &num, &kib, &kvb, &q) || sscanf(q, " stream %lu stride %lu bytes %lu", &b, &c2, &d) != 3 ||
            b >= NSTREAM || !(B = blk_find(S, num, kib, kvb, 1)))
            return;
        B->present[b] = 1;
        B->stride[b] = c2;
        B->vb[b] = (u8 *)xrealloc(B->vb[b], d ? d : 1);
        memset(B->vb[b], 0, d ? d : 1);
        B->vb_len[b] = d;
        return;
    }
    if (!strcmp(w, "blkvbx")) {
        char *e;
        long num;
        u32 kib, kvb;
        const char *q;
        unsigned long st, off;
        struct dump *B;
        if (blk_name(p + 7, &num, &kib, &kvb, &q) || !(B = blk_find(S, num, kib, kvb, 0))) return;
        st = strtoul(q, &e, 10);
        off = strtoul(e, &e, 10);
        while (*e == ' ') e++;
        if (st < NSTREAM && B->vb[st]) B->vb_got[st] += put_hex(B->vb[st], B->vb_len[st], off, e);
        return;
    }
    if (!strcmp(w, "vsh")) {
        struct vsh *V;
        if (sscanf(p, "vsh %lu decl %lu code %lu", &a, &b, &c2) != 3 || b > 65536 || c2 > 65536) return;
        V = vsh_get(S, a, 1);
        V->decl = (u32 *)xrealloc(V->decl, (b ? b : 1) * sizeof(u32));
        V->code = (u32 *)xrealloc(V->code, (c2 ? c2 : 1) * sizeof(u32));
        memset(V->decl, 0, (b ? b : 1) * sizeof(u32));
        memset(V->code, 0, (c2 ? c2 : 1) * sizeof(u32));
        V->ndecl = (u32)b;
        V->ncode = (u32)c2;
        return;
    }
    if (!strcmp(w, "vshd") || !strcmp(w, "vshc")) {
        char *e;
        unsigned long serial = strtoul(p + 4, &e, 10), off = strtoul(e, &e, 10);
        struct vsh *V = vsh_get(S, serial, 0);
        if (V) {
            if (w[3] == 'd') put_tokens(V->decl, V->ndecl, off, e);
            else put_tokens(V->code, V->ncode, off, e);
        }
        return;
    }
    if (!strcmp(w, "draw")) {
        const char *q = strstr(p, " rec ");
        cur.nrecw = 0;
        sscanf(p, "draw %*u op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu", &cur.op, &cur.pt,
               &cur.nprims, &cur.ni, &cur.istride, &cur.lo, &cur.hi, &cur.nv);
        if (q) {
            char *e;
            q += 5;
            while (cur.nrecw < 8) {
                unsigned long v = strtoul(q, &e, 16);
                if (e == q) break;
                cur.recw[cur.nrecw++] = v;
                q = e;
            }
        }
        return;
    }
    if (!strcmp(w, "view")) {
        unsigned long z0, z1;
        if (sscanf(p, "view %*u rt %lu %lu vp %lu %lu %lu %lu z %lx %lx", &cur.rt_w, &cur.rt_h, &cur.vx, &cur.vy, &cur.vw,
                   &cur.vh, &z0, &z1) == 8) {
            cur.zmin = f_of((u32)z0);
            cur.zmax = f_of((u32)z1);
        }
        return;
    }
    if (!strcmp(w, "rs")) {
        const char *q = p + 2;
        char *e;
        strtoul(q + 1, &e, 10);         /* the record number */
        q = e;
        cur.nrs = 0;
        while (cur.nrs < MAXRS) {
            unsigned long id, v;
            id = strtoul(q, &e, 10);
            if (e == q || *e != '=') break;
            q = e + 1;
            v = strtoul(q, &e, 16);
            if (e == q) break;
            cur.rs_id[cur.nrs] = id;
            cur.rs_v[cur.nrs++] = v;
            q = e;
        }
        return;
    }
    if (!strcmp(w, "c")) {
        unsigned long i, x, y, z, ww;
        if (sscanf(p, "c %lu %lx %lx %lx %lx", &i, &x, &y, &z, &ww) == 5 && i < MAXC) {
            cur.c[i][0] = f_of((u32)x);
            cur.c[i][1] = f_of((u32)y);
            cur.c[i][2] = f_of((u32)z);
            cur.c[i][3] = f_of((u32)ww);
        }
        return;
    }
    if (!strcmp(w, "data")) {           /* the data of full record REC, kept until now */
        struct record *r;
        data_dump = -1;
        if (sscanf(p, "data %lu", &a) == 1 && (r = find_record(S, a)) != NULL && r->full && r->dump >= 0)
            data_dump = r->dump;
        return;
    }
    if (!strcmp(w, "dend")) {
        data_dump = -1;
        return;
    }
    if (!strcmp(w, "hr")) {
        char *e;
        unsigned long no = strtoul(p + 2, &e, 10);
        struct record *r = find_record(S, no);
        const char *q = e;
        while (r && *q) {
            unsigned long y, x, len;
            y = strtoul(q, &e, 10);
            if (e == q || *e != ':') break;
            x = strtoul(e + 1, &e, 10);
            if (*e != '+') break;
            len = strtoul(e + 1, &e, 10);
            add_run(r, (u32)y, (u32)x, (u32)len);
            q = e;
        }
        return;
    }
    if (!strcmp(w, "holes")) {
        unsigned long no, colour, runs, px;
        struct record *r;
        if (sscanf(p, "holes %lu", &no) != 1 || !(r = find_record(S, no))) return;
        if (sscanf(p, "holes %lu colour %lx runs %lu px %lu", &no, &colour, &runs, &px) == 4) {
            r->scanned = 1;
            r->holes_px = px;
        } else {
            r->scanned = -1;
            snprintf(r->note, sizeof r->note, "picture not scanned");
        }
        return;
    }
    /* the rest belongs to a full dump */
    if (!D) return;
    if (!strcmp(w, "strm")) {
        if (sscanf(p, "strm %lu stride %lu bytes %lu avail %lu", &a, &b, &c2, &d) == 4 && a < NSTREAM) {
            D->present[a] = 1;
            D->stride[a] = b;
            D->bytes[a] = c2;
            D->avail[a] = d;
        }
        return;
    }
    if (!strcmp(w, "decl") || !strcmp(w, "vs") || !strcmp(w, "ps")) {
        u32 **t = w[0] == 'd' ? &D->decl : w[0] == 'v' ? &D->vs : &D->ps;
        u32 *n = w[0] == 'd' ? &D->ndecl : w[0] == 'v' ? &D->nvs : &D->nps;
        if (sscanf(p + strlen(w), "%lu", &a) != 1 || a > 65536) return;
        *t = (u32 *)xrealloc(*t, (a ? a : 1) * sizeof(u32));
        memset(*t, 0, (a ? a : 1) * sizeof(u32));
        *n = (u32)a;
        return;
    }
    if (!strcmp(w, "declt") || !strcmp(w, "vst") || !strcmp(w, "pst")) {
        u32 *t = w[0] == 'd' ? D->decl : w[0] == 'v' ? D->vs : D->ps;
        u32 n = w[0] == 'd' ? D->ndecl : w[0] == 'v' ? D->nvs : D->nps;
        char *e;
        const char *q = p + strlen(w);
        unsigned long off = strtoul(q, &e, 10);
        if (t) put_tokens(t, n, off, e);
        return;
    }
    if (!strcmp(w, "ib")) {
        if (sscanf(p, "ib %lu bytes", &a) == 1) {
            D->ib = (u8 *)xrealloc(D->ib, a ? a : 1);
            memset(D->ib, 0, a ? a : 1);
            D->ib_len = a;
        }
        return;
    }
    if (!strcmp(w, "ibx")) {
        char *e;
        unsigned long off = strtoul(p + 3, &e, 10);
        while (*e == ' ') e++;
        if (D->ib) D->ib_got += put_hex(D->ib, D->ib_len, off, e);
        return;
    }
    if (!strcmp(w, "vb")) {
        if (sscanf(p, "vb %lu %lu bytes", &a, &b) == 2 && a < NSTREAM) {
            D->vb[a] = (u8 *)xrealloc(D->vb[a], b ? b : 1);
            memset(D->vb[a], 0, b ? b : 1);
            D->vb_len[a] = b;
        }
        return;
    }
    if (!strcmp(w, "vbx")) {
        char *e;
        unsigned long s = strtoul(p + 3, &e, 10), off;
        off = strtoul(e, &e, 10);
        while (*e == ' ') e++;
        if (s < NSTREAM && D->vb[s]) D->vb_got[s] += put_hex(D->vb[s], D->vb_len[s], off, e);
        return;
    }
    if (!strcmp(w, "sum")) {           /* a full dump's sums: "sum ib X vb Y .." */
        const char *q = strstr(p, " vb ");
        char *e;
        u32 n = 0;
        if (sscanf(p, "sum ib %lx", &a) != 1 || !q) return;
        D->sum_ib = (u32)a;
        for (q += 4; n < NSTREAM; q = e) {
            unsigned long v = strtoul(q, &e, 16);
            if (e == q) break;
            D->sum_vb[n++] = (u32)v;
        }
        D->nsum = n;
        D->has_sum = 1;
        return;
    }
    if (!strcmp(w, "nodata")) {
        D->nodata = 1;
        return;
    }
    if (!strcmp(w, "kept")) {
        D->kept = 1;
        return;
    }
}

static int read_log(const char *path)
{
    FILE *f = fopen(path, "r");
    static char line[1 << 16];
    if (!f) { perror(path); return -1; }
    file_start = 1;
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (strstr(line, "cap ") || strstr(line, "cap: capture on")) parse_line(line);
    }
    fclose(f);
    return 0;
}

/* a full dump's data is in the logs (a kept one's once "cap data" came) */
static int dump_data(const struct dump *D)
{
    u32 st;
    if (D->nodata) return 0;
    for (st = 0; st < NSTREAM; st++)
        if (D->vb[st]) return 1;
    return 0;
}

static u32 fnv32(u32 h, const u8 *p, unsigned long n)
{
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

/* the names of the data in the logs (capture.c's FNV-1a sums), for logs
 * that do not give them: a full dump's index sum and its vertex sums per
 * stream; a numbered block's IB.VB */
static void name_data(void)
{
    u32 k, d, st;
    for (k = 0; k < nsess; k++) {
        struct session *S = &sess[k];
        for (d = 0; d < S->ndump; d++) {
            struct dump *D = &S->dumps[d];
            u32 n = 0;
            if (D->has_sum || !dump_data(D)) continue;
            D->sum_ib = D->ib && D->ib_len ? fnv32(2166136261u, D->ib, D->ib_len) : 0;
            for (st = 0; st < NSTREAM; st++)
                if (D->vb[st]) D->sum_vb[n++] = fnv32(2166136261u, D->vb[st], D->vb_len[st]);
            D->nsum = n;
            D->has_sum = 1;
        }
        for (d = 0; d < S->nblk; d++) {
            struct dump *B = &S->blks[d];
            u32 h = 2166136261u;
            if (B->num < 0) continue;
            B->kib = B->ib && B->ib_len ? fnv32(2166136261u, B->ib, B->ib_len) : 0;
            for (st = 0; st < NSTREAM; st++)
                if (B->vb[st]) h = fnv32(h ^ st, B->vb[st], B->vb_len[st]);
            B->kvb = h;
        }
    }
}

static int dump_has(const struct dump *D, const struct record *R)
{
    u32 st;
    if (!D->has_sum || !dump_data(D) || !D->vs || D->sum_ib != R->sum_ib || D->nsum != R->nsum) return 0;
    for (st = 0; st < R->nsum; st++)
        if (D->sum_vb[st] != R->sum_vb[st]) return 0;
    return 1;
}

/* a record's full dump: by its sums (its own session first, then any, the
 * --data logs' too), or the one before it (logs without sums) */
static const struct dump *find_dump(const struct session *S, const struct record *R)
{
    u32 k, d;
    if (!R->has_sum) return R->dump >= 0 && (u32)R->dump < S->ndump ? &S->dumps[R->dump] : NULL;
    for (d = 0; d < S->ndump; d++)
        if (dump_has(&S->dumps[d], R)) return &S->dumps[d];
    for (k = 0; k < nsess; k++)
        for (d = 0; d < sess[k].ndump; d++)
            if (dump_has(&sess[k].dumps[d], R)) return &sess[k].dumps[d];
    return NULL;
}

/* a later draw's block: by number in its session (older logs), or by its
 * name in any session */
static const struct dump *find_blk(const struct session *S, const struct later *L)
{
    u32 k, d;
    if (L->blknum >= 0) {
        for (d = 0; d < S->nblk; d++)
            if (S->blks[d].num == L->blknum) return &S->blks[d];
        return NULL;
    }
    for (d = 0; d < S->nblk; d++)
        if (S->blks[d].kib == L->kib && S->blks[d].kvb == L->kvb) return &S->blks[d];
    for (k = 0; k < nsess; k++)
        for (d = 0; d < sess[k].nblk; d++)
            if (sess[k].blks[d].kib == L->kib && sess[k].blks[d].kvb == L->kvb) return &sess[k].blks[d];
    return NULL;
}

static void resolve_all(void)
{
    u32 k, r, l;
    name_data();
    for (k = 0; k < nsess; k++)
        for (r = 0; r < sess[k].nrec; r++) {
            struct record *R = &sess[k].rec[r];
            R->dp = find_dump(&sess[k], R);
            for (l = 0; l < R->nlat; l++) R->lat[l].bp = find_blk(&sess[k], &R->lat[l]);
        }
}

static unsigned long rs_get(const struct state *st, unsigned long id, unsigned long dflt)
{
    unsigned long k;
    for (k = 0; k < st->nrs; k++)
        if (st->rs_id[k] == id) return st->rs_v[k];
    return dflt;
}

/* --------------------------------------------- the vertex declaration */

struct elem { int present; u32 stream, offset, type; };

/* DX8 declaration tokens (D3DVSD_*): STREAM, STREAMDATA REG/SKIP, CONSTMEM, EXT, END */
static int parse_decl(const u32 *t, u32 n, struct elem *el, float (*cmem)[4])
{
    static const u8 dsize[8] = { 4, 8, 12, 16, 4, 4, 4, 8 };
    u32 i, stream = 0, off = 0;
    memset(el, 0, 16 * sizeof *el);
    for (i = 0; i < n; i++) {
        u32 tok = t[i], type = tok >> 29;
        if (tok == 0xFFFFFFFFu) break;
        switch (type) {
        case 0: break;
        case 1: stream = tok & 0xF; off = 0; break;
        case 2:
            if (tok & (1u << 28)) { off += 4 * ((tok >> 16) & 0xF); break; }
            {
                u32 reg = tok & 0x1F, dt = (tok >> 16) & 0xF;
                if (dt > 7 || reg >= 16) return -1;
                el[reg].present = 1;
                el[reg].stream = stream;
                el[reg].offset = off;
                el[reg].type = dt;
                off += dsize[dt];
            }
            break;
        case 3: return -1;              /* tessellator */
        case 4: {                       /* CONSTMEM: count vec4 from address */
            u32 cnt = (tok >> 25) & 0xF, addr = tok & 0x7F, k;
            for (k = 0; k < cnt && i + 4 * (k + 1) < n; k++)
                if (addr + k < MAXC && cmem) {
                    cmem[addr + k][0] = f_of(t[i + 1 + 4 * k]);
                    cmem[addr + k][1] = f_of(t[i + 2 + 4 * k]);
                    cmem[addr + k][2] = f_of(t[i + 3 + 4 * k]);
                    cmem[addr + k][3] = f_of(t[i + 4 + 4 * k]);
                }
            i += 4 * cnt;
            break;
        }
        case 5: i += (tok >> 24) & 0x1F; break;
        default: return -1;
        }
    }
    return 0;
}

/* one input register of vertex k from the dumped bytes, D3D's defaults for
 * missing components; bytes past the dump read 0 (as the HAL's copy) */
static void fetch(const struct dump *D, const struct elem *e, u32 k, float out[4])
{
    u8 b[16];
    u32 i, n;
    unsigned long at;
    static const u8 dsize[8] = { 4, 8, 12, 16, 4, 4, 4, 8 };
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    if (!e->present) return;
    n = dsize[e->type];
    at = (unsigned long)k * D->stride[e->stream] + e->offset;
    for (i = 0; i < n; i++)
        b[i] = D->vb[e->stream] && at + i < D->vb_len[e->stream] ? D->vb[e->stream][at + i] : 0;
    switch (e->type) {
    case 0: case 1: case 2: case 3:
        for (i = 0; i < e->type + 1; i++) {
            u32 w;
            memcpy(&w, b + 4 * i, 4);
            out[i] = f_of(w);
        }
        break;
    case 4:                             /* D3DCOLOR: bytes B G R A */
        out[0] = b[2] / 255.0f;
        out[1] = b[1] / 255.0f;
        out[2] = b[0] / 255.0f;
        out[3] = b[3] / 255.0f;
        break;
    case 5:                             /* UBYTE4 */
        for (i = 0; i < 4; i++) out[i] = (float)b[i];
        break;
    case 6: case 7:                     /* SHORT2 / SHORT4 */
        for (i = 0; i < (e->type == 6 ? 2u : 4u); i++) {
            short s;
            memcpy(&s, b + 2 * i, 2);
            out[i] = (float)s;
        }
        break;
    }
}

/* ------------------------------------- (a) the vs 1.1 reference evaluation */

/* Output slots: 0 oPos, 1 oFog, 2 oPts, 3-4 oD0-1, 5-12 oT0-7. Each
 * operation rounded to IEEE single when fl, else double throughout.
 * D3D rules: mov a0.x floors (vs 1.x), relative constants outside c0..c95
 * read 0, scalar operations take the source's fourth swizzled component
 * (a replicate swizzle's component), rcp/rsq of 0 give +inf, log of 0 -inf. */
struct ref_io {
    double v[16][4];
    double c[MAXC][4];
    double o[MAXSLOT][4];
    u32 written[MAXSLOT];
};

static double rd(double x, int fl) { return fl ? (double)(float)x : x; }

static int vs_nsrc(u32 op)
{
    switch (op) {
    case 0: return 0;                   /* nop */
    case 1: case 6: case 7: case 14: case 15: case 16: case 19: case 78: case 79: return 1;
    case 2: case 3: case 5: case 8: case 9: case 10: case 11: case 12: case 13: case 17:
    case 20: case 21: case 22: case 23: case 24: return 2;
    case 4: return 3;
    }
    return -1;
}

static int ref_run(const u32 *tok, u32 n, struct ref_io *io, int fl, char *err, size_t errlen)
{
    double r[12][4], dst[4], s[3][4];
    int a0 = 0;
    u32 i = 1, k;
    memset(r, 0, sizeof r);
    memset(io->o, 0, sizeof io->o);
    memset(io->written, 0, sizeof io->written);
    for (k = 0; k < MAXSLOT; k++) io->o[k][3] = 0.0;
    if (n < 2 || (tok[0] & 0xFFFF0000u) != 0xFFFE0000u) { snprintf(err, errlen, "not a vertex shader"); return -1; }
    while (i < n) {
        u32 t = tok[i], op = t & 0xFFFF, d, typ, num, mask, j, c;
        int ns;
        if (op == 0xFFFF) return 0;
        if (op == 0xFFFE) { i += 1 + ((t >> 16) & 0x7FFF); continue; }
        if (op == 0x51) {               /* def c#, x, y, z, w */
            if (i + 5 >= n) break;
            num = tok[i + 1] & 0x7FF;
            if (num < MAXC)
                for (c = 0; c < 4; c++) io->c[num][c] = f_of(tok[i + 2 + c]);
            i += 6;
            continue;
        }
        ns = vs_nsrc(op);
        if (ns < 0 || i + 1 + (u32)ns >= n) { snprintf(err, errlen, "token %u: opcode %u", (unsigned)i, (unsigned)op); return -1; }
        if (op == 0) { i++; continue; }
        d = tok[i + 1];
        for (j = 0; j < (u32)ns; j++) {
            u32 st = tok[i + 2 + j], sn = st & 0x7FF, sty = ((st >> 28) & 7) | ((st >> 8) & 0x18);
            const double *src;
            double zero[4] = { 0, 0, 0, 0 };
            if (sty == 0) src = sn < 12 ? r[sn] : zero;
            else if (sty == 1) src = sn < 16 ? io->v[sn] : zero;
            else if (sty == 2) {        /* (mNxM read the rows after it themselves, below) */
                int idx = (int)sn + ((st & (1u << 13)) ? a0 : 0);
                src = idx >= 0 && idx < MAXC ? io->c[idx] : zero;
            } else { snprintf(err, errlen, "token %u: source type %u", (unsigned)(i + 2 + j), (unsigned)sty); return -1; }
            for (c = 0; c < 4; c++) {
                u32 sw = (st >> (16 + 2 * c)) & 3;
                s[j][c] = src[sw];
                if (((st >> 24) & 0xF) == 1) s[j][c] = -s[j][c];
            }
        }
        typ = ((d >> 28) & 7) | ((d >> 8) & 0x18);
        num = d & 0x7FF;
        mask = (d >> 16) & 0xF;
        for (c = 0; c < 4; c++) dst[c] = 0;
        switch (op) {
        case 1: for (c = 0; c < 4; c++) dst[c] = s[0][c]; break;
        case 2: for (c = 0; c < 4; c++) dst[c] = rd(s[0][c] + s[1][c], fl); break;
        case 3: for (c = 0; c < 4; c++) dst[c] = rd(s[0][c] - s[1][c], fl); break;
        case 4: for (c = 0; c < 4; c++) dst[c] = rd(rd(s[0][c] * s[1][c], fl) + s[2][c], fl); break;
        case 5: for (c = 0; c < 4; c++) dst[c] = rd(s[0][c] * s[1][c], fl); break;
        case 6: {                       /* rcp */
            double x = s[0][3], v = x == 1.0 ? 1.0 : x == 0.0 ? HUGE_VAL : rd(1.0 / x, fl);
            for (c = 0; c < 4; c++) dst[c] = v;
            break;
        }
        case 7: {                       /* rsq of |x| */
            double x = fabs(s[0][3]), v = x == 1.0 ? 1.0 : x == 0.0 ? HUGE_VAL : rd(1.0 / sqrt(x), fl);
            for (c = 0; c < 4; c++) dst[c] = v;
            break;
        }
        case 8: case 9: {
            double p = rd(s[0][0] * s[1][0], fl);
            for (c = 1; c < (op == 8 ? 3u : 4u); c++) p = rd(p + rd(s[0][c] * s[1][c], fl), fl);
            for (c = 0; c < 4; c++) dst[c] = p;
            break;
        }
        case 10: for (c = 0; c < 4; c++) dst[c] = s[0][c] < s[1][c] ? s[0][c] : s[1][c]; break;
        case 11: for (c = 0; c < 4; c++) dst[c] = s[0][c] >= s[1][c] ? s[0][c] : s[1][c]; break;
        case 12: for (c = 0; c < 4; c++) dst[c] = s[0][c] < s[1][c] ? 1.0 : 0.0; break;
        case 13: for (c = 0; c < 4; c++) dst[c] = s[0][c] >= s[1][c] ? 1.0 : 0.0; break;
        case 14: {                      /* exp, full precision */
            double v = rd(pow(2.0, s[0][3]), fl);
            for (c = 0; c < 4; c++) dst[c] = v;
            break;
        }
        case 15: {                      /* log2 of |x| */
            double x = fabs(s[0][3]), v = x == 0.0 ? -HUGE_VAL : rd(log2(x), fl);
            for (c = 0; c < 4; c++) dst[c] = v;
            break;
        }
        case 16: {                      /* lit */
            double x = s[0][0], y = s[0][1], p = s[0][3];
            if (p < -128.0) p = -128.0;
            if (p > 128.0) p = 128.0;
            dst[0] = 1.0;
            dst[1] = x > 0.0 ? x : 0.0;
            dst[2] = x > 0.0 ? (y > 0.0 ? rd(pow(y, p), fl) : (p == 0.0 ? 1.0 : 0.0)) : 0.0;
            dst[3] = 1.0;
            break;
        }
        case 17: dst[0] = 1.0; dst[1] = rd(s[0][1] * s[1][1], fl); dst[2] = s[0][2]; dst[3] = s[1][3]; break;
        case 19: for (c = 0; c < 4; c++) dst[c] = rd(s[0][c] - floor(s[0][c]), fl); break;
        case 20: case 21: case 22: case 23: case 24: {
            /* mNxM dst, src0, c[n]: row q is the constant register after
             * the one source 1 names (relative: the same offset) */
            u32 rows = op == 20 || op == 22 ? 4 : op == 24 ? 2 : 3, cols = op == 20 || op == 21 ? 4 : 3, q;
            u32 st = tok[i + 3], sn = st & 0x7FF;
            int base = (int)sn + ((st & (1u << 13)) ? a0 : 0);
            for (q = 0; q < rows; q++) {
                const double *row = base + (int)q >= 0 && base + (int)q < MAXC ? io->c[base + q] : NULL;
                double p = row ? rd(s[0][0] * row[0], fl) : 0.0;
                for (c = 1; c < cols; c++) p = rd(p + (row ? rd(s[0][c] * row[c], fl) : 0.0), fl);
                dst[q] = p;
            }
            break;
        }
        case 78: {                      /* expp: (2^floor(x), x - floor(x), 2^x, 1) */
            double x = s[0][3], f = floor(x);
            dst[0] = rd(pow(2.0, f), fl);
            dst[1] = rd(x - f, fl);
            dst[2] = rd(pow(2.0, x), fl);
            dst[3] = 1.0;
            break;
        }
        case 79: {                      /* logp: (exponent, mantissa, log2|x|, 1) */
            double x = fabs(s[0][3]);
            int e;
            if (x == 0.0) { dst[0] = -HUGE_VAL; dst[1] = 1.0; dst[2] = -HUGE_VAL; }
            else { double m = frexp(x, &e); dst[0] = e - 1; dst[1] = 2.0 * m; dst[2] = rd(log2(x), fl); }
            dst[3] = 1.0;
            break;
        }
        default:
            snprintf(err, errlen, "token %u: opcode %u not in vs 1.1", (unsigned)i, (unsigned)op);
            return -1;
        }
        /* the destination */
        if (typ == 3) {                 /* a0.x: floor */
            a0 = (int)floor(dst[0]);
        } else {
            double *o = NULL;
            u32 slot = 0;
            if (typ == 0 && num < 12) o = r[num];
            else if (typ == 4 && num < 3) slot = num;
            else if (typ == 5 && num < 2) slot = 3 + num;
            else if (typ == 6 && num < 8) slot = 5 + num;
            else { snprintf(err, errlen, "token %u: destination type %u", (unsigned)(i + 1), (unsigned)typ); return -1; }
            if (!o) {
                o = io->o[slot];
                io->written[slot] |= mask;
            }
            for (c = 0; c < 4; c++)
                if (mask & (1u << c)) o[c] = dst[c];
        }
        i += 2 + (u32)ns;
    }
    snprintf(err, errlen, "no END token");
    return -1;
}

/* --------------------------------------------------- the analysis */

static int quiet;                       /* the self-test: failures only */
static int n_data_logs;                 /* --data logs read */

static void say(const char *fmt, ...)
{
    va_list ap;
    if (quiet) return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

struct opts {
    int snap_bits;                      /* 0: no snapping (doubles) */
    int rule_bl;
    int nofar;
    int cull;                           /* -1: CULLMODE as captured, else D3DCULL_* (1 none, 2 cw, 3 ccw) */
    u32 max_report;
    const char *ppm;
};

struct tri { u32 v[3]; };

struct cover {
    u32 w, h;
    u8 *n;                              /* triangles covering the pixel (saturating) */
    u32 *first;                         /* the first of them + 1 */
};

struct run4 { u32 y, x, len, h; };      /* an uncovered run; h: the tallest uncovered span through it */

struct result {
    u32 gaps_a, gaps_b, px_a, px_b;     /* uncovered runs at most GAP_H tall, in (a) and (b) */
    u32 tall_px_b;                      /* uncovered pixels inside the mesh in taller spans, (b) */
    u32 index_mismatch, sim_fail, card_runs, card_seen_b;
    double max_px;                      /* largest screen distance between (a) and (b) */
    u32 mgap_px, mgap_covered;          /* the water's cracks in the model where the card had none, and how many a later
                                         * draw covers */
    /* the picture after the water, at the card's gap pixels */
    u32 gap_px, lat_draws, lat_covered; /* gap pixels, later draws modelled, gap pixels a later draw passes at */
    u32 ev[4];                          /* later draws' events there: EV_PASS, EV_DEPTH, EV_ZRANGE, EV_CULLED */
};

#define GAP_H   3u                      /* a gap: an uncovered span at most this tall */
#define SPAN_K  64u                     /* inside the mesh: covered within this many rows above and below */

static void project(const struct state *st, const double *c, double *x, double *y, double *z)
{
    double w = c[3];
    *x = (double)st->vx + (c[0] / w + 1.0) * (double)st->vw * 0.5;
    *y = (double)st->vy + (1.0 - c[1] / w) * (double)st->vh * 0.5;
    *z = (double)st->zmin + c[2] / w * ((double)st->zmax - (double)st->zmin);
}

/* D3D's top-left rule for an edge of a triangle with positive area in
 * y-down screen coordinates (interior on the left of each edge's
 * direction... i.e. edge functions positive inside): a top edge runs
 * left to right, a left edge upwards. bl: horizontal edges at the bottom
 * instead of the top. */
static int top_left(int sdx, int sdy, int bl)
{
    return bl ? ((sdy == 0 && sdx < 0) || sdy < 0) : ((sdy == 0 && sdx > 0) || sdy < 0);
}

static int sgn_i(i64 v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
static int sgn_d(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

/* one projected triangle (pixels, depth) into cov */
static void raster_tri(struct cover *cov, const struct state *st, const struct opts *o, const double *px, const double *py,
                       const double *pz, u32 id, int cull, u32 *culled)
{
    double qx[3], qy[3], qz[3], sc = o->snap_bits ? (double)(1 << o->snap_bits) : 1.0, den, za, zb;
    i64 X[3], Y[3], area;
    int tl[3], k;
    long x0, x1, y0, y1, x, y;
    for (k = 0; k < 3; k++) {
        qx[k] = px[k];
        qy[k] = py[k];
        qz[k] = pz[k];
        X[k] = o->snap_bits ? (i64)llround(px[k] * sc) : 0;
        Y[k] = o->snap_bits ? (i64)llround(py[k] * sc) : 0;
    }
    if (o->snap_bits) {
        area = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
        for (k = 0; k < 3; k++) { qx[k] = (double)X[k] / sc; qy[k] = (double)Y[k] / sc; }
    } else
        area = sgn_d((px[1] - px[0]) * (py[2] - py[0]) - (py[1] - py[0]) * (px[2] - px[0]));
    if (area == 0) return;
    if ((cull == 3 && area < 0) || (cull == 2 && area > 0)) {
        (*culled)++;
        return;
    }
    if (area < 0) {                     /* one orientation from here on: inside is positive */
        i64 t;
        double d;
        t = X[1]; X[1] = X[2]; X[2] = t;
        t = Y[1]; Y[1] = Y[2]; Y[2] = t;
        d = qx[1]; qx[1] = qx[2]; qx[2] = d;
        d = qy[1]; qy[1] = qy[2]; qy[2] = d;
        d = qz[1]; qz[1] = qz[2]; qz[2] = d;
    }
    for (k = 0; k < 3; k++) {
        int n2 = (k + 1) % 3;
        tl[k] = o->snap_bits ? top_left(sgn_i(X[n2] - X[k]), sgn_i(Y[n2] - Y[k]), o->rule_bl)
                             : top_left(sgn_d(qx[n2] - qx[k]), sgn_d(qy[n2] - qy[k]), o->rule_bl);
    }
    x0 = (long)ceil(fmin(qx[0], fmin(qx[1], qx[2])));
    x1 = (long)floor(fmax(qx[0], fmax(qx[1], qx[2])));
    y0 = (long)ceil(fmin(qy[0], fmin(qy[1], qy[2])));
    y1 = (long)floor(fmax(qy[0], fmax(qy[1], qy[2])));
    if (x0 < (long)st->vx) x0 = (long)st->vx;
    if (y0 < (long)st->vy) y0 = (long)st->vy;
    if (x1 > (long)(st->vx + st->vw) - 1) x1 = (long)(st->vx + st->vw) - 1;
    if (y1 > (long)(st->vy + st->vh) - 1) y1 = (long)(st->vy + st->vh) - 1;
    if (x1 > (long)cov->w - 1) x1 = (long)cov->w - 1;
    if (y1 > (long)cov->h - 1) y1 = (long)cov->h - 1;
    /* depth over the screen (z / w is affine there) */
    den = (qx[1] - qx[0]) * (qy[2] - qy[0]) - (qy[1] - qy[0]) * (qx[2] - qx[0]);
    za = den != 0 ? ((qz[1] - qz[0]) * (qy[2] - qy[0]) - (qy[1] - qy[0]) * (qz[2] - qz[0])) / den : 0;
    zb = den != 0 ? ((qx[1] - qx[0]) * (qz[2] - qz[0]) - (qz[1] - qz[0]) * (qx[2] - qx[0])) / den : 0;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            int in = 1;
            for (k = 0; k < 3 && in; k++) {
                int n2 = (k + 1) % 3;
                if (o->snap_bits) {
                    i64 PX = (i64)x << o->snap_bits, PY = (i64)y << o->snap_bits;
                    i64 e = (X[n2] - X[k]) * (PY - Y[k]) - (Y[n2] - Y[k]) * (PX - X[k]);
                    in = e > 0 || (e == 0 && tl[k]);
                } else {
                    double e = (qx[n2] - qx[k]) * ((double)y - qy[k]) - (qy[n2] - qy[k]) * ((double)x - qx[k]);
                    in = e > 0 || (e == 0 && tl[k]);
                }
            }
            if (!in) continue;
            if (!o->nofar) {
                double z = qz[0] + za * ((double)x - qx[0]) + zb * ((double)y - qy[0]);
                if (z > (double)st->zmax + 1e-6 || z < (double)st->zmin - 1e-6) continue;
            }
            {
                u32 at = (u32)y * cov->w + (u32)x;
                if (cov->n[at] < 255) cov->n[at]++;
                if (!cov->first[at]) cov->first[at] = id + 1;
            }
        }
}

/* the clip-space triangle against D3D's near plane z >= 0: up to 4
 * vertices. The new vertex is computed from the inside end of the edge,
 * so the two triangles sharing an edge get the same point. */
static u32 clip_near(const double (*in)[4], double (*out)[4])
{
    u32 k, n = 0, c;
    for (k = 0; k < 3; k++) {
        const double *a = in[k], *b = in[(k + 1) % 3];
        int ia = a[2] >= 0.0 && a[3] > 0.0, ib = b[2] >= 0.0 && b[3] > 0.0;
        if (ia) memcpy(out[n++], a, sizeof out[0]);
        if (ia != ib) {
            const double *p = ia ? a : b, *q = ia ? b : a;
            double t = p[2] / (p[2] - q[2]);
            for (c = 0; c < 4; c++) out[n][c] = p[c] + t * (q[c] - p[c]);
            if (out[n][3] <= 0.0) out[n][3] = 1e-30;
            n++;
        }
    }
    return n;
}

#define BIG_PX 1048576.0                /* 2^20 pixels: the integer test's range */

/* every triangle into a fresh grid; *nclip: triangles through the near
 * plane, *nbig: with a vertex beyond BIG_PX (clamped: off screen anyway) */
static void raster_all(struct cover *cov, const struct state *st, const struct opts *o, const struct tri *tr, u32 nt,
                       const double (*clip)[4], u32 *nclip, u32 *nbig, u32 *nculled)
{
    u32 t, k;
    int cull = o->cull >= 0 ? o->cull : (int)rs_get(st, RS_CULLMODE, 3);
    memset(cov->n, 0, (size_t)cov->w * cov->h);
    memset(cov->first, 0, (size_t)cov->w * cov->h * sizeof *cov->first);
    *nclip = *nbig = *nculled = 0;
    for (t = 0; t < nt; t++) {
        double in[3][4], poly[4][4], px[4], py[4], pz[4];
        u32 n, big = 0;
        if (tr[t].v[0] == tr[t].v[1] || tr[t].v[1] == tr[t].v[2] || tr[t].v[0] == tr[t].v[2]) continue;
        for (k = 0; k < 3; k++) memcpy(in[k], clip[tr[t].v[k]], sizeof in[k]);
        if (in[0][2] >= 0 && in[0][3] > 0 && in[1][2] >= 0 && in[1][3] > 0 && in[2][2] >= 0 && in[2][3] > 0) {
            memcpy(poly, in, sizeof in);
            n = 3;
        } else {
            n = clip_near((const double (*)[4])in, poly);
            (*nclip)++;
            if (n < 3) continue;
        }
        for (k = 0; k < n; k++) {
            project(st, poly[k], &px[k], &py[k], &pz[k]);
            if (fabs(px[k]) > BIG_PX || fabs(py[k]) > BIG_PX) big = 1;
            px[k] = fmax(-BIG_PX, fmin(BIG_PX, px[k]));
            py[k] = fmax(-BIG_PX, fmin(BIG_PX, py[k]));
        }
        if (big) (*nbig)++;
        for (k = 1; k + 1 < n; k++) {   /* a fan over the clipped polygon */
            double fx[3], fy[3], fz[3];
            fx[0] = px[0]; fy[0] = py[0]; fz[0] = pz[0];
            fx[1] = px[k]; fy[1] = py[k]; fz[1] = pz[k];
            fx[2] = px[k + 1]; fy[2] = py[k + 1]; fz[2] = pz[k + 1];
            raster_tri(cov, st, o, fx, fy, fz, t, cull, nculled);
        }
    }
}

/* Uncovered pixels inside the mesh: covered pixels within SPAN_K rows
 * above and below. Runs per row; h is the tallest uncovered span through
 * the run (1: the one-pixel gap the card shows). */
static void find_uncovered(const struct cover *cov, const struct state *st, struct run4 **out, u32 *nout)
{
    u32 x, y, n = 0, cap = 0, y0 = st->vy, y1 = st->vy + st->vh, x1 = st->vx + st->vw;
    u32 *up, *dn;                       /* per pixel: the nearest covered row above / below, ~0 none */
    struct run4 *r = NULL;
    if (y1 > cov->h) y1 = cov->h;
    if (x1 > cov->w) x1 = cov->w;
    up = (u32 *)xrealloc(NULL, (size_t)cov->w * cov->h * sizeof(u32));
    dn = (u32 *)xrealloc(NULL, (size_t)cov->w * cov->h * sizeof(u32));
    for (x = st->vx; x < x1; x++) {
        u32 last = ~0u;
        for (y = y0; y < y1; y++) {
            if (cov->n[y * cov->w + x]) last = y;
            up[y * cov->w + x] = last;
        }
        last = ~0u;
        for (y = y1; y-- > y0;) {
            if (cov->n[y * cov->w + x]) last = y;
            dn[y * cov->w + x] = last;
        }
    }
    for (y = y0; y < y1; y++) {
        x = st->vx;
        while (x < x1) {
            u32 at = y * cov->w + x, x0, h = 0;
#define INSIDE(a) (!cov->n[a] && up[a] != ~0u && dn[a] != ~0u && y - up[a] <= SPAN_K && dn[a] - y <= SPAN_K)
            if (!INSIDE(at)) { x++; continue; }
            for (x0 = x; x < x1; x++) {
                at = y * cov->w + x;
                if (!INSIDE(at)) break;
                if (dn[at] - up[at] - 1 > h) h = dn[at] - up[at] - 1;
            }
#undef INSIDE
            if (n == cap) {
                cap = cap ? 2 * cap : 64;
                r = (struct run4 *)xrealloc(r, cap * sizeof *r);
            }
            r[n].y = y;
            r[n].x = x0;
            r[n].len = x - x0;
            r[n].h = h;
            n++;
        }
    }
    free(up);
    free(dn);
    *out = r;
    *nout = n;
}

/* ------------------------------------------------------------ topology */

struct edge { u32 a, b, n, t[2]; };

struct topo {
    u32 *pos_id;                        /* vertex -> the first vertex with the same position bits */
    struct edge *e;
    u32 cap, mask, ne;
    u32 boundary, nonmanifold, dup_groups, dup_vertices;
    u32 *tj_v, *tj_e, ntj;              /* T-junctions: vertex on a one-triangle edge */
};

static u32 ehash(u32 a, u32 b, u32 mask) { return ((a * 2654435761u) ^ (b * 40503u)) & mask; }

static struct edge *edge_get(struct topo *T, u32 a, u32 b, int add)
{
    u32 h, lo = a < b ? a : b, hi = a < b ? b : a;
    for (h = ehash(lo, hi, T->mask);; h = (h + 1) & T->mask) {
        struct edge *e = &T->e[h];
        if (e->n == 0) {
            if (!add) return NULL;
            e->a = lo;
            e->b = hi;
            T->ne++;
            return e;
        }
        if (e->a == lo && e->b == hi) return e;
    }
}

static int same_pos(const double *a, const double *b)
{
    return b_of((float)a[0]) == b_of((float)b[0]) && b_of((float)a[1]) == b_of((float)b[1]) &&
           b_of((float)a[2]) == b_of((float)b[2]);
}

static void topo_build(struct topo *T, const struct tri *tr, u32 nt, const double (*pin)[4], u32 nv)
{
    u32 t, k, v, w, hm = 1, *head, *next, cap = 0;
    memset(T, 0, sizeof *T);
    T->pos_id = (u32 *)xrealloc(NULL, (nv ? nv : 1) * sizeof(u32));
    while (hm < 2 * nv) hm <<= 1;
    head = (u32 *)xrealloc(NULL, hm * sizeof(u32));
    next = (u32 *)xrealloc(NULL, (nv ? nv : 1) * sizeof(u32));
    for (k = 0; k < hm; k++) head[k] = ~0u;
    for (v = 0; v < nv; v++) {          /* vertices at the same position, bit for bit */
        u32 h = ((b_of((float)pin[v][0]) * 73856093u) ^ (b_of((float)pin[v][1]) * 19349663u) ^
                 (b_of((float)pin[v][2]) * 83492791u)) & (hm - 1);
        T->pos_id[v] = v;
        for (w = head[h]; w != ~0u; w = next[w])
            if (same_pos(pin[v], pin[w])) { T->pos_id[v] = T->pos_id[w]; break; }
        if (T->pos_id[v] != v) T->dup_vertices++;
        next[v] = head[h];
        head[h] = v;
    }
    free(head);
    free(next);
    for (v = 0; v < nv; v++)
        if (T->pos_id[v] == v)
            for (w = v + 1; w < nv; w++)
                if (T->pos_id[w] == v) { T->dup_groups++; break; }
    T->cap = 1;
    while (T->cap < 4 * nt + 16) T->cap <<= 1;
    T->mask = T->cap - 1;
    T->e = (struct edge *)xrealloc(NULL, T->cap * sizeof *T->e);
    memset(T->e, 0, T->cap * sizeof *T->e);
    for (t = 0; t < nt; t++) {          /* edges between positions */
        u32 p[3];
        for (k = 0; k < 3; k++) p[k] = T->pos_id[tr[t].v[k]];
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
        for (k = 0; k < 3; k++) {
            struct edge *e = edge_get(T, p[k], p[(k + 1) % 3], 1);
            if (e->n < 2) e->t[e->n] = t;
            e->n++;
        }
    }
    for (k = 0; k < T->cap; k++) {
        if (T->e[k].n == 1) T->boundary++;
        if (T->e[k].n > 2) T->nonmanifold++;
    }
    for (k = 0; k < T->cap; k++) {      /* T-junctions: a position strictly inside a one-triangle edge */
        const struct edge *e = &T->e[k];
        const double *A, *B;
        double dx, dy, dz, len2;
        if (e->n != 1) continue;
        A = pin[e->a];
        B = pin[e->b];
        dx = B[0] - A[0];
        dy = B[1] - A[1];
        dz = B[2] - A[2];
        len2 = dx * dx + dy * dy + dz * dz;
        if (len2 <= 0) continue;
        for (v = 0; v < nv; v++) {
            const double *P = pin[v];
            double ax = P[0] - A[0], ay = P[1] - A[1], az = P[2] - A[2], tp, cx, cy, cz;
            if (T->pos_id[v] != v || v == e->a || v == e->b) continue;
            tp = (ax * dx + ay * dy + az * dz) / len2;
            if (tp <= 1e-6 || tp >= 1 - 1e-6) continue;
            cx = ay * dz - az * dy;
            cy = az * dx - ax * dz;
            cz = ax * dy - ay * dx;
            if ((cx * cx + cy * cy + cz * cz) / len2 > 1e-8 * len2) continue;
            if (T->ntj == cap) {
                cap = cap ? 2 * cap : 64;
                T->tj_v = (u32 *)xrealloc(T->tj_v, cap * sizeof(u32));
                T->tj_e = (u32 *)xrealloc(T->tj_e, cap * sizeof(u32));
            }
            T->tj_v[T->ntj] = v;
            T->tj_e[T->ntj] = k;
            T->ntj++;
        }
    }
}

static void topo_free(struct topo *T)
{
    free(T->pos_id);
    free(T->e);
    free(T->tj_v);
    free(T->tj_e);
    memset(T, 0, sizeof *T);
}

/* ------------------------------------------------------------- per record */

/* distance of p to segment a-b, and the signed distance to its line
 * (positive on the inner side of an edge of a positive-area triangle) */
static double seg_dist(double px, double py, double ax, double ay, double bx, double by, double *side)
{
    double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy, t;
    if (l2 <= 0) { *side = 0; return hypot(px - ax, py - ay); }
    *side = (dx * (py - ay) - dy * (px - ax)) / sqrt(l2);
    t = ((px - ax) * dx + (py - ay) * dy) / l2;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return hypot(px - (ax + t * dx), py - (ay + t * dy));
}

/* what lies at pixel centre (x, y): the model's cover, the triangles that
 * contain the centre in exact arithmetic (unsnapped), the nearest edges */
static void probe(const struct state *st, const struct cover *cov, const struct tri *tr, u32 nt, const double (*clip)[4],
                  struct topo *T, u32 x, u32 y)
{
    struct near { double d, side; u32 t, k; } nb[4];
    u32 t, k, nin = 0, nn = 0, at = y * cov->w + x;
    say("    pixel %u,%u: the model covers it %u time(s)", x, y, cov->n[at]);
    if (cov->first[at]) {
        const struct tri *q = &tr[cov->first[at] - 1];
        say(" (triangle %u: %u %u %u)", cov->first[at] - 1, q->v[0], q->v[1], q->v[2]);
    }
    say("\n");
    for (t = 0; t < nt; t++) {
        double sx[3], sy[3], sz[3], a2, s[3], d[3];
        int ok = 1;
        for (k = 0; k < 3; k++) {
            if (clip[tr[t].v[k]][3] <= 0) { ok = 0; break; }
            project(st, clip[tr[t].v[k]], &sx[k], &sy[k], &sz[k]);
        }
        if (!ok) continue;
        a2 = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
        if (a2 == 0) continue;
        for (k = 0; k < 3; k++) {
            d[k] = seg_dist(x, y, sx[k], sy[k], sx[(k + 1) % 3], sy[(k + 1) % 3], &s[k]);
            if (a2 < 0) s[k] = -s[k];
        }
        if (s[0] >= 0 && s[1] >= 0 && s[2] >= 0 && nin++ < 3)
            say("      contains the centre (exact): triangle %u (%u %u %u, %s), edge distances %.6f %.6f %.6f px, "
                   "screen (%.4f, %.4f) (%.4f, %.4f) (%.4f, %.4f), w %.4g %.4g %.4g\n", t, tr[t].v[0], tr[t].v[1],
                   tr[t].v[2], a2 > 0 ? "cw" : "ccw", s[0], s[1], s[2], sx[0], sy[0], sx[1], sy[1], sx[2], sy[2],
                   clip[tr[t].v[0]][3], clip[tr[t].v[1]][3], clip[tr[t].v[2]][3]);
        for (k = 0; k < 3; k++) {       /* the four nearest edges within 2 px */
            u32 j, worst = 0;
            if (d[k] > 2.0) continue;
            if (nn < 4) j = nn++;
            else {
                for (j = 1; j < 4; j++) if (nb[j].d > nb[worst].d) worst = j;
                if (d[k] >= nb[worst].d) continue;
                j = worst;
            }
            nb[j].d = d[k];
            nb[j].side = s[k];
            nb[j].t = t;
            nb[j].k = k;
        }
    }
    if (!nin) say("      no triangle contains the centre in exact arithmetic: a crack or a hole in the geometry\n");
    for (k = 0; k < nn; k++) {
        const struct tri *q = &tr[nb[k].t];
        u32 a = q->v[nb[k].k], b = q->v[(nb[k].k + 1) % 3];
        const struct edge *e = edge_get(T, T->pos_id[a], T->pos_id[b], 0);
        double za, zb, wa = clip[a][3], wb = clip[b][3], xa, ya, xb, yb;
        project(st, clip[a], &xa, &ya, &za);
        project(st, clip[b], &xb, &yb, &zb);
        say("      edge %u-%u of triangle %u: %.6f px away, %s; used by %u triangle(s); depth %.7f .. %.7f, w %.4g .. %.4g\n",
            a, b, nb[k].t, nb[k].d, nb[k].side >= 0 ? "centre on its inner side" : "centre outside", e ? e->n : 0, za, zb,
            wa, wb);
    }
}

static void write_ppm(const char *path, const struct cover *cov, const struct record *R, const struct run4 *g, u32 ng)
{
    u8 *img = (u8 *)xrealloc(NULL, (size_t)cov->w * cov->h * 3);
    u32 i, x;
    FILE *f;
    for (i = 0; i < cov->w * cov->h; i++)
        img[3 * i] = img[3 * i + 1] = img[3 * i + 2] = cov->n[i] == 0 ? 0 : cov->n[i] == 1 ? 128 : 255;
    for (i = 0; i < ng; i++)                    /* the model's uncovered runs: blue */
        for (x = g[i].x; x < g[i].x + g[i].len; x++) {
            u8 *p = img + 3 * ((size_t)g[i].y * cov->w + x);
            p[0] = 0; p[1] = 0; p[2] = 255;
        }
    for (i = 0; i < R->nholes; i++)             /* the card's: red (magenta where both) */
        for (x = R->holes[i].x; x < R->holes[i].x + R->holes[i].len && x < cov->w && R->holes[i].y < cov->h; x++) {
            u8 *p = img + 3 * ((size_t)R->holes[i].y * cov->w + x);
            p[0] = 255; p[1] = 0; p[2] = p[2] == 255 && p[1] == 0 && p[0] == 0 ? 255 : 0;
        }
    f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%u %u\n255\n", cov->w, cov->h);
        fwrite(img, 1, (size_t)cov->w * cov->h * 3, f);
        fclose(f);
        say("  coverage written to %s (grey once, white more, blue the model's gaps, red the card's)\n", path);
    }
    free(img);
}

/* ------------------------------------------- the picture after the water */

/* D3D render state numbers of the depth model */
#define RS_ZENABLE          7
#define RS_ZWRITEENABLE     14
#define RS_ALPHATESTENABLE  15
#define RS_SRCBLEND         19
#define RS_DESTBLEND        20
#define RS_ZFUNC            23
#define RS_ALPHABLENDENABLE 27
#define RS_COLORWRITEENABLE 168

/* the clear, the water and the later draws of one picture into a depth
 * buffer as ours holds it (Z32_FLOAT), D3D's rules: what each draw does at
 * the pixels the card left uncovered */
struct fmodel {
    u32 w, h;
    float *z;                           /* the depth buffer */
    u16 *who;                           /* the last draw that hid the pixel: 0 the clear, 1 the water, 1 + k later draw k */
    int hide;                           /* the draw being drawn hides what is below (draw_hides) */
    int *gap;                           /* index of the card's gap pixel, -1 */
    struct evt { u32 gap; u16 draw; u8 kind; float z, zbuf; } *ev;
    u32 nev, capev;
};

enum { EV_PASS, EV_DEPTH, EV_ZRANGE, EV_CULLED };
static const char *const ev_name[] = { "passes the depth test", "fails the depth test", "outside the depth range",
                                       "culled" };

static void add_ev(struct fmodel *fm, u32 at, u16 draw, u8 kind, float z)
{
    if (fm->nev == fm->capev) {
        fm->capev = fm->capev ? 2 * fm->capev : 256;
        fm->ev = (struct evt *)xrealloc(fm->ev, fm->capev * sizeof *fm->ev);
    }
    fm->ev[fm->nev].gap = (u32)fm->gap[at];
    fm->ev[fm->nev].draw = draw;
    fm->ev[fm->nev].kind = kind;
    fm->ev[fm->nev].z = z;
    fm->ev[fm->nev].zbuf = fm->z[at];
    fm->nev++;
}

static int zcmp(unsigned long func, float z, float buf)
{
    switch (func) {
    case 1: return 0;
    case 2: return z < buf;
    case 3: return z == buf;
    case 4: return z <= buf;
    case 5: return z > buf;
    case 6: return z != buf;
    case 7: return z >= buf;
    default: return 1;
    }
}

/* whether a draw that passes hides the colour below it: not blended (or
 * blended ONE, ZERO) and writing red, green and blue. A blended draw (the
 * full-screen fade of 3DMark2001: DESTCOLOR, ZERO) changes the pixel but
 * leaves the clear colour showing through: it does not cover a gap. */
static int draw_hides(const struct state *st)
{
    if ((rs_get(st, RS_COLORWRITEENABLE, 0xF) & 7) != 7) return 0;
    if (!rs_get(st, RS_ALPHABLENDENABLE, 0)) return 1;
    return rs_get(st, RS_SRCBLEND, 2) == 2 && rs_get(st, RS_DESTBLEND, 1) == 1;
}

/* one projected triangle into the depth model: raster_tri's coverage, then
 * the depth range, the depth test and the writes; a culled triangle is
 * still tested at the gap pixels (for the record) */
static void raster_depth(struct fmodel *fm, const struct state *st, const struct opts *o, const double *px,
                         const double *py, const double *pz, u16 id, int cull, u32 *written)
{
    double qx[3], qy[3], qz[3], sc = (double)(1 << (o->snap_bits ? o->snap_bits : 8)), den, za, zb;
    i64 X[3], Y[3], area;
    int tl[3], k, culled = 0;
    long x0, x1, y0, y1, x, y;
    unsigned long zen = rs_get(st, RS_ZENABLE, 1), zfunc = rs_get(st, RS_ZFUNC, 4), zwr = rs_get(st, RS_ZWRITEENABLE, 1);
    for (k = 0; k < 3; k++) {
        X[k] = (i64)llround(px[k] * sc);
        Y[k] = (i64)llround(py[k] * sc);
        qx[k] = (double)X[k] / sc;
        qy[k] = (double)Y[k] / sc;
        qz[k] = pz[k];
    }
    area = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
    if (area == 0) return;
    if ((cull == 3 && area < 0) || (cull == 2 && area > 0)) culled = 1;
    if (area < 0) {
        i64 t;
        double d;
        t = X[1]; X[1] = X[2]; X[2] = t;
        t = Y[1]; Y[1] = Y[2]; Y[2] = t;
        d = qx[1]; qx[1] = qx[2]; qx[2] = d;
        d = qy[1]; qy[1] = qy[2]; qy[2] = d;
        d = qz[1]; qz[1] = qz[2]; qz[2] = d;
    }
    for (k = 0; k < 3; k++) {
        int n2 = (k + 1) % 3;
        tl[k] = top_left(sgn_i(X[n2] - X[k]), sgn_i(Y[n2] - Y[k]), o->rule_bl);
    }
    x0 = (long)ceil(fmin(qx[0], fmin(qx[1], qx[2])));
    x1 = (long)floor(fmax(qx[0], fmax(qx[1], qx[2])));
    y0 = (long)ceil(fmin(qy[0], fmin(qy[1], qy[2])));
    y1 = (long)floor(fmax(qy[0], fmax(qy[1], qy[2])));
    if (x0 < (long)st->vx) x0 = (long)st->vx;
    if (y0 < (long)st->vy) y0 = (long)st->vy;
    if (x1 > (long)(st->vx + st->vw) - 1) x1 = (long)(st->vx + st->vw) - 1;
    if (y1 > (long)(st->vy + st->vh) - 1) y1 = (long)(st->vy + st->vh) - 1;
    if (x1 > (long)fm->w - 1) x1 = (long)fm->w - 1;
    if (y1 > (long)fm->h - 1) y1 = (long)fm->h - 1;
    den = (qx[1] - qx[0]) * (qy[2] - qy[0]) - (qy[1] - qy[0]) * (qx[2] - qx[0]);
    za = den != 0 ? ((qz[1] - qz[0]) * (qy[2] - qy[0]) - (qy[1] - qy[0]) * (qz[2] - qz[0])) / den : 0;
    zb = den != 0 ? ((qx[1] - qx[0]) * (qz[2] - qz[0]) - (qz[1] - qz[0]) * (qx[2] - qx[0])) / den : 0;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            u32 at = (u32)y * fm->w + (u32)x;
            int in = 1;
            float z;
            if (culled && fm->gap[at] < 0) continue;
            for (k = 0; k < 3 && in; k++) {
                int n2 = (k + 1) % 3;
                i64 PX = (i64)x << (o->snap_bits ? o->snap_bits : 8), PY = (i64)y << (o->snap_bits ? o->snap_bits : 8);
                i64 e = (X[n2] - X[k]) * (PY - Y[k]) - (Y[n2] - Y[k]) * (PX - X[k]);
                in = e > 0 || (e == 0 && tl[k]);
            }
            if (!in) continue;
            z = (float)(qz[0] + za * ((double)x - qx[0]) + zb * ((double)y - qy[0]));
            if (culled) { add_ev(fm, at, id, EV_CULLED, z); continue; }
            if (!o->nofar && (z > st->zmax || z < st->zmin)) {
                if (fm->gap[at] >= 0) add_ev(fm, at, id, EV_ZRANGE, z);
                continue;
            }
            if (zen && !zcmp(zfunc, z, fm->z[at])) {
                if (fm->gap[at] >= 0) add_ev(fm, at, id, EV_DEPTH, z);
                continue;
            }
            if (fm->gap[at] >= 0) add_ev(fm, at, id, EV_PASS, z);
            if (zen && zwr) fm->z[at] = z;
            if (fm->hide) fm->who[at] = id;
            (*written)++;
        }
}

/* every triangle of a draw into the depth model (raster_all's clipping) */
static void raster_draw(struct fmodel *fm, const struct state *st, const struct opts *o, const struct tri *tr, u32 nt,
                        const double (*clip)[4], u16 id, int cull, u32 *written)
{
    u32 t, k;
    *written = 0;
    for (t = 0; t < nt; t++) {
        double in[3][4], poly[4][4], px[4], py[4], pz[4];
        u32 n;
        if (tr[t].v[0] == tr[t].v[1] || tr[t].v[1] == tr[t].v[2] || tr[t].v[0] == tr[t].v[2]) continue;
        for (k = 0; k < 3; k++) memcpy(in[k], clip[tr[t].v[k]], sizeof in[k]);
        if (in[0][2] >= 0 && in[0][3] > 0 && in[1][2] >= 0 && in[1][3] > 0 && in[2][2] >= 0 && in[2][3] > 0) {
            memcpy(poly, in, sizeof in);
            n = 3;
        } else if ((n = clip_near((const double (*)[4])in, poly)) < 3)
            continue;
        for (k = 0; k < n; k++) {
            project(st, poly[k], &px[k], &py[k], &pz[k]);
            px[k] = fmax(-BIG_PX, fmin(BIG_PX, px[k]));
            py[k] = fmax(-BIG_PX, fmin(BIG_PX, py[k]));
        }
        for (k = 1; k + 1 < n; k++) {
            double fx[3], fy[3], fz[3];
            fx[0] = px[0]; fy[0] = py[0]; fz[0] = pz[0];
            fx[1] = px[k]; fy[1] = py[k]; fz[1] = pz[k];
            fx[2] = px[k + 1]; fy[2] = py[k + 1]; fz[2] = pz[k + 1];
            raster_depth(fm, st, o, fx, fy, fz, id, cull, written);
        }
    }
}

/* a draw's triangles in D3D's order, as vertex numbers from its first
 * vertex (lo); *bad: references past nv */
static u32 build_tris(const struct state *st, const struct dump *D, u32 nv, struct tri **out, u32 *bad)
{
    u32 i, np = (u32)st->nprims, ni = (u32)st->ni, nt = 0, *idx = NULL;
    struct tri *tr = (struct tri *)xrealloc(NULL, (np ? np : 1) * sizeof *tr);
    *bad = 0;
    if (st->istride == 2 || st->istride == 4) {
        if (!D->ib || D->ib_len < ni * st->istride) { *out = tr; return 0; }
        idx = (u32 *)xrealloc(NULL, (ni ? ni : 1) * sizeof(u32));
        for (i = 0; i < ni; i++) {
            u32 x;
            if (st->istride == 2) { u16 h; memcpy(&h, D->ib + 2 * i, 2); x = h; }
            else memcpy(&x, D->ib + 4 * i, 4);
            idx[i] = x - (u32)st->lo;
        }
    }
    for (i = 0; i < np; i++) {
        u32 a, b, c, q;
        if (st->pt == 4) { a = 3 * i; b = 3 * i + 1; c = 3 * i + 2; }
        else if (st->pt == 5) { a = (i & 1) ? i + 1 : i; b = (i & 1) ? i : i + 1; c = i + 2; }
        else if (st->pt == 6) { a = i + 1; b = i + 2; c = 0; }
        else break;
        if (idx && (a >= ni || b >= ni || c >= ni)) break;
        tr[nt].v[0] = idx ? idx[a] : a;
        tr[nt].v[1] = idx ? idx[b] : b;
        tr[nt].v[2] = idx ? idx[c] : c;
        if (st->pt == 6) { q = tr[nt].v[2]; tr[nt].v[2] = tr[nt].v[1]; tr[nt].v[1] = tr[nt].v[0]; tr[nt].v[0] = q; }
        if (tr[nt].v[0] >= nv || tr[nt].v[1] >= nv || tr[nt].v[2] >= nv) { (*bad)++; continue; }
        nt++;
    }
    free(idx);
    *out = tr;
    return nt;
}

/* the clip positions of a later draw's vertices: its vertex shader in the
 * simulator (what the card runs), or fixed function: XYZRHW as given,
 * XYZ through WORLD * VIEW * PROJECTION. *rhw: XYZRHW (depth as given). */
static int later_positions(const struct session *S, const struct later *L, const struct dump *B, double (*clip)[4],
                           u32 nv, int *rhw, char *why, size_t whylen)
{
    const struct state *st = &L->st;
    u32 v, c, k;
    *rhw = 0;
    if (L->vs) {
        const struct vsh *V = NULL;
        struct elem el[16];
        struct sh_parse_opts po;
        struct sh_program prog;
        struct sh_diag dg;
        static float cons[256][4];
        static struct nv50_sim_io sio;
        u32 pos_slot = ~0u;
        char err[256];
        for (k = 0; k < S->nvsh; k++) if (S->vsh[k].serial == L->vs) V = &S->vsh[k];
        if (!V) { snprintf(why, whylen, "vertex shader %lu not in the log", L->vs); return -1; }
        if (parse_decl(V->decl, V->ndecl, el, NULL)) { snprintf(why, whylen, "declaration not understood"); return -1; }
        sh_parse_opts_init(&po);
        po.level = SH_LEVEL_SM1;
        po.vs_clip_mask = (u32)(rs_get(st, RS_CLIPPLANEENABLE, 0) & 0xFF);
        memset(&prog, 0, sizeof prog);
        if (sh_compile_tokens_opts(V->code, V->ncode, &po, &prog, &dg) != SH_OK) {
            snprintf(why, whylen, "vertex shader: %s", dg.msg);
            return -1;
        }
        for (k = 0; k < prog.nv50.noutput; k++)
            if (prog.nv50.out[k].sem == IR_SEM_POSITION) pos_slot = prog.nv50.out[k].ir_slot;
        memset(cons, 0, sizeof cons);
        memcpy(cons, st->c, sizeof st->c);
        for (v = 0; v < nv; v++) {
            float in[16][4];
            u32 r;
            for (r = 0; r < 16; r++) fetch(B, &el[r], v, in[r]);
            memset(&sio, 0, sizeof sio);
            for (k = 0; k < prog.nv50.ninput; k++) {
                const struct sh_nv50_varying *iv = &prog.nv50.in[k];
                if (iv->sem_index < 16) memcpy(sio.inputs[iv->ir_slot], in[iv->sem_index], sizeof sio.inputs[0]);
            }
            sio.consts = (const float (*)[4])cons;
            sio.nconst = 256;
            sio.zero_wins = 1;
            if (pos_slot == ~0u || nv50_sim_run_program(&prog, &sio, err, sizeof err)) {
                snprintf(why, whylen, "simulator: %s", pos_slot == ~0u ? "no position output" : err);
                sh_program_free(&prog);
                return -1;
            }
            for (c = 0; c < 4; c++) clip[v][c] = sio.outputs[pos_slot][c];
        }
        sh_program_free(&prog);
        return 0;
    }
    /* fixed function: the position is stream 0's first element */
    for (v = 0; v < nv; v++) {
        float p[4] = { 0, 0, 0, 1 };
        unsigned long at = (unsigned long)v * B->stride[0];
        u32 n = (L->fvf & 0xE) == 0x4 ? 4 : 3;
        for (c = 0; c < n; c++)
            if (B->vb[0] && at + 4 * c + 4 <= B->vb_len[0]) {
                u32 w;
                memcpy(&w, B->vb[0] + at + 4 * c, 4);
                p[c] = f_of(w);
            }
        if (n == 4) {                   /* XYZRHW: screen x, y, depth z, 1 / w */
            double w = p[3] != 0.0f ? 1.0 / p[3] : 1.0;
            double nx = ((double)p[0] - (double)st->vx) / ((double)st->vw * 0.5) - 1.0;
            double ny = 1.0 - ((double)p[1] - (double)st->vy) / ((double)st->vh * 0.5);
            clip[v][0] = nx * w;
            clip[v][1] = ny * w;
            clip[v][2] = (double)p[2] * w;
            clip[v][3] = w;
            *rhw = 1;
        } else if (L->has_ffm) {        /* v * WORLD * VIEW * PROJECTION, row vectors */
            double a[4], b[4];
            u32 m, i, j;
            for (i = 0; i < 4; i++) a[i] = p[i];
            for (m = 0; m < 3; m++) {
                for (j = 0; j < 4; j++) {
                    b[j] = 0;
                    for (i = 0; i < 4; i++) b[j] += a[i] * (double)L->ffm[16 * m + 4 * i + j];
                }
                memcpy(a, b, sizeof a);
            }
            for (c = 0; c < 4; c++) clip[v][c] = a[c];
        } else {
            snprintf(why, whylen, "fixed function without its matrices");
            return -1;
        }
    }
    return 0;
}

/* The picture as D3D draws it: the clear, the water (its clip positions
 * clip_w, triangles tw), then the later draws, each through its own
 * transform, culling and depth state; what each does at the card's gap
 * pixels. */
/* the nearest triangle of a draw to pixel centre (x, y), in exact arithmetic
 * (unsnapped, either winding; triangles with every w > 0): its number, the
 * distance (0 inside) and its depth there */
static double nearest_tri(const struct state *st, const struct tri *tr, u32 nt, const double (*clip)[4], double x, double y,
                          u32 *best, double *zat, int *inside)
{
    double bestd = 1e30;
    u32 t, k;
    *best = ~0u;
    *inside = 0;
    for (t = 0; t < nt; t++) {
        double sx[3], sy[3], sz[3], a2, sd[3], d = 1e30;
        int ok = 1;
        for (k = 0; k < 3 && ok; k++) {
            if (clip[tr[t].v[k]][3] <= 0) ok = 0;
            else project(st, clip[tr[t].v[k]], &sx[k], &sy[k], &sz[k]);
        }
        if (!ok) continue;
        a2 = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
        if (a2 == 0) continue;
        for (k = 0; k < 3; k++) {
            double e = seg_dist(x, y, sx[k], sy[k], sx[(k + 1) % 3], sy[(k + 1) % 3], &sd[k]);
            if (a2 < 0) sd[k] = -sd[k];
            if (e < d) d = e;
        }
        if (sd[0] >= 0 && sd[1] >= 0 && sd[2] >= 0) d = 0;
        if (d < bestd) {
            bestd = d;
            *best = t;
            *inside = d == 0;
            *zat = sz[0] + ((sz[1] - sz[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sz[2] - sz[0])) / a2 * (x - sx[0]) +
                   ((sx[1] - sx[0]) * (sz[2] - sz[0]) - (sz[1] - sz[0]) * (sx[2] - sx[0])) / a2 * (y - sy[0]);
        }
    }
    return bestd;
}

struct ldraw { struct state st; double (*clip)[4]; struct tri *tr; u32 nt; int ok; };

static void frame_model(const struct session *S, const struct record *R, const struct opts *o, const struct tri *tw,
                        u32 ntw, const double (*clip_w)[4], const struct run4 *mg, u32 nmg, struct result *res)
{
    struct fmodel fm;
    u32 i, x, ngap = 0, ncard, written, covered = 0, covered_m = 0, k;
    u32 *gx = NULL, *gy = NULL;
    float *zw;                          /* the water's depth where it drew, else 0 */
    struct ldraw *ld = (struct ldraw *)xrealloc(NULL, (R->nlat ? R->nlat : 1) * sizeof *ld);
    float zclear = R->has_clear && (R->clear.flags & 2) ? R->clear.z : 1.0f;
    memset(&fm, 0, sizeof fm);
    fm.w = (u32)R->st.rt_w;
    fm.h = (u32)R->st.rt_h;
    fm.z = (float *)xrealloc(NULL, (size_t)fm.w * fm.h * sizeof(float));
    fm.who = (u16 *)xrealloc(NULL, (size_t)fm.w * fm.h * sizeof(u16));
    fm.gap = (int *)xrealloc(NULL, (size_t)fm.w * fm.h * sizeof(int));
    for (i = 0; i < fm.w * fm.h; i++) { fm.z[i] = zclear; fm.who[i] = 0; fm.gap[i] = -1; }
    for (i = 0; i < R->nholes; i++)
        for (x = R->holes[i].x; x < R->holes[i].x + R->holes[i].len && x < fm.w && R->holes[i].y < fm.h; x++) {
            gx = (u32 *)xrealloc(gx, (ngap + 1) * sizeof(u32));
            gy = (u32 *)xrealloc(gy, (ngap + 1) * sizeof(u32));
            gx[ngap] = x;
            gy[ngap] = R->holes[i].y;
            fm.gap[R->holes[i].y * fm.w + x] = (int)ngap++;
        }
    ncard = ngap;
    for (i = 0; i < nmg; i++)           /* then the water's own cracks in the model, where the card had none */
        for (x = mg[i].x; x < mg[i].x + mg[i].len && x < fm.w && mg[i].y < fm.h; x++) {
            if (mg[i].h > GAP_H || fm.gap[mg[i].y * fm.w + x] >= 0) continue;
            gx = (u32 *)xrealloc(gx, (ngap + 1) * sizeof(u32));
            gy = (u32 *)xrealloc(gy, (ngap + 1) * sizeof(u32));
            gx[ngap] = x;
            gy[ngap] = mg[i].y;
            fm.gap[mg[i].y * fm.w + x] = (int)ngap++;
        }
    say("  the picture after the water: clear %s (flags %lx, depth %.9g, zfmt %lx), %u later draw(s); the card's %u "
        "gap pixel(s), %u more where the water-only model has cracks:\n", R->has_clear ? "logged" : "not logged, assumed",
        R->has_clear ? R->clear.flags : 0ul, (double)zclear, R->has_clear ? R->clear.zfmt : 0ul, R->nlat, ncard,
        ngap - ncard);
    fm.hide = 1;                        /* the water: where it draws, it is what the picture shows */
    raster_draw(&fm, &R->st, o, tw, ntw, clip_w, 1, (int)rs_get(&R->st, RS_CULLMODE, 3), &written);
    zw = (float *)xrealloc(NULL, (size_t)fm.w * fm.h * sizeof(float));
    for (i = 0; i < fm.w * fm.h; i++) zw[i] = fm.who[i] == 1 ? fm.z[i] : 0.0f;
    for (k = 0; k < R->nlat; k++) {
        const struct later *L = &R->lat[k];
        const struct dump *B = L->bp;
        u32 nv = (u32)L->st.nv, nt, bad, n;
        double (*clip)[4];
        struct tri *tr = NULL;
        struct state st = L->st;
        char why[320];
        int rhw;
        u32 pass = 0, fail = 0, zr = 0, cul = 0;
        float zlo = 1e30f, zhi = -1e30f;
        memset(&ld[k], 0, sizeof ld[k]);
        if (!L->done || !B || !nv) {
            say("    later draw %lu: no data in the log\n", L->k);
            continue;
        }
        clip = (double (*)[4])xrealloc(NULL, (size_t)nv * sizeof *clip);
        if (later_positions(S, L, B, clip, nv, &rhw, why, sizeof why)) {
            say("    later draw %lu: %s\n", L->k, why);
            free(clip);
            continue;
        }
        if (rhw) { st.zmin = 0.0f; st.zmax = 1.0f; }
        nt = build_tris(&st, B, nv, &tr, &bad);
        n = fm.nev;
        fm.hide = draw_hides(&st);
        raster_draw(&fm, &st, o, tr, nt, (const double (*)[4])clip, (u16)(1 + L->k), (int)rs_get(&st, RS_CULLMODE, 3),
                    &written);
        res->lat_draws++;
        for (i = n; i < fm.nev; i++) {
            res->ev[fm.ev[i].kind]++;
            if (fm.ev[i].kind == EV_PASS) pass++;
            else if (fm.ev[i].kind == EV_DEPTH) fail++;
            else if (fm.ev[i].kind == EV_ZRANGE) zr++;
            else cul++;
            if (fm.ev[i].z < zlo) zlo = fm.ev[i].z;
            if (fm.ev[i].z > zhi) zhi = fm.ev[i].z;
        }
        say("    later draw %lu: %s%lx%s, %u triangles (pt %lu), z %s %lu write %lu, cull %lu%s%s: %u pixels written; at the "
            "gap pixels %u pass, %u fail the depth test, %u outside the depth range, %u culled", L->k,
            L->vs ? "vs serial 0x" : "fixed function, FVF 0x", L->vs ? L->vs : L->fvf, rhw ? " (XYZRHW)" : "", nt, st.pt,
            rs_get(&st, RS_ZENABLE, 1) ? "func" : "off, func", rs_get(&st, RS_ZFUNC, 4),
            rs_get(&st, RS_ZWRITEENABLE, 1), rs_get(&st, RS_CULLMODE, 3),
            rs_get(&st, RS_ALPHATESTENABLE, 0) ? ", alpha test" : "",
            fm.hide ? "" : rs_get(&st, RS_ALPHABLENDENABLE, 0) ? ", blended (hides nothing)" : ", colour writes off",
            written, pass, fail, zr, cul);
        if (n < fm.nev) say(" (z there %.9g .. %.9g)", (double)zlo, (double)zhi);
        say("%s\n", bad ? " (indices past the vertices)" : "");
        ld[k].st = st;
        ld[k].clip = clip;
        ld[k].tr = tr;
        ld[k].nt = nt;
        ld[k].ok = 1;
    }
    for (i = 0; i < ngap; i++)
        if (fm.who[gy[i] * fm.w + gx[i]] > 1) {
            if (i < ncard) covered++;
            else covered_m++;
        }
    res->gap_px = ncard;
    res->lat_covered = covered;
    res->mgap_px = ngap - ncard;
    res->mgap_covered = covered_m;
    say("  the model draws %u of the card's %u gap pixels with a later draw, and %u of the %u other pixels of the "
        "water's cracks\n", covered, ncard, covered_m, ngap - ncard);
    for (i = 0; i < ngap && i < o->max_report; i++) {
        u32 e, at = gy[i] * fm.w + gx[i];
        float za = gy[i] > 0 ? zw[at - fm.w] : 0.0f, zb = gy[i] + 1 < fm.h ? zw[at + fm.w] : 0.0f;
        say("    %s pixel %u,%u (the water above %.7f, below %.7f): depth buffer at the end %.9g, last written by %s",
            i < ncard ? "the card's gap" : "a crack of the model", gx[i], gy[i], (double)za, (double)zb,
            (double)fm.z[gy[i] * fm.w + gx[i]], fm.who[gy[i] * fm.w + gx[i]] == 0 ? "the clear" :
            fm.who[gy[i] * fm.w + gx[i]] == 1 ? "the water" : "a later draw");
        if (fm.who[gy[i] * fm.w + gx[i]] > 1) say(" (%u)", fm.who[gy[i] * fm.w + gx[i]] - 1u);
        say("\n");
        for (e = 0; e < fm.nev; e++)
            if (fm.ev[e].gap == i)
                say("      %s %u: z %.9g (0x%08x) against %.9g: %s\n", fm.ev[e].draw == 1 ? "the water" : "later draw",
                    fm.ev[e].draw == 1 ? 0u : fm.ev[e].draw - 1u, (double)fm.ev[e].z, (unsigned)b_of(fm.ev[e].z),
                    (double)fm.ev[e].zbuf, ev_name[fm.ev[e].kind]);
        for (k = 0; k < R->nlat; k++) {     /* what of each later draw lies nearest, exactly */
            u32 t;
            double zat = 0, d;
            int inside;
            if (!ld[k].ok) continue;
            d = nearest_tri(&ld[k].st, ld[k].tr, ld[k].nt, (const double (*)[4])ld[k].clip, gx[i], gy[i], &t, &zat, &inside);
            if (d > 8.0 || t == ~0u) continue;
            say("      later draw %lu, exactly: %s triangle %u (%u %u %u), depth there %.9g\n", R->lat[k].k,
                inside ? "inside" : "nearest", t, ld[k].tr[t].v[0], ld[k].tr[t].v[1], ld[k].tr[t].v[2], zat);
            if (!inside) say("        %.4f px away\n", d);
        }
    }
    for (k = 0; k < R->nlat; k++) {
        free(ld[k].clip);
        free(ld[k].tr);
    }
    free(ld);
    free(zw);
    free(fm.z);
    free(fm.who);
    free(fm.gap);
    free(fm.ev);
    free(gx);
    free(gy);
}

static int analyse(const struct session *S, const struct record *R, const struct opts *o, struct topo *T,
                   const struct dump **topo_for, struct result *res)
{
    const struct state *st = &R->st;
    const struct dump *D;
    struct elem el[16];
    struct sh_parse_opts po;
    struct sh_program prog;
    struct sh_diag dg;
    float cm[MAXC][4];
    double (*clip_a)[4] = NULL, (*clip_d)[4] = NULL, (*clip_b)[4] = NULL, (*pin)[4] = NULL;
    u32 nv = (u32)st->nv, ni = (u32)st->ni, v, k, nt = 0, *idx = NULL, bad_idx = 0;
    struct tri *tr = NULL;
    struct cover cov;
    struct run4 *gb_keep = NULL;        /* the water-only model's uncovered runs, for frame_model */
    u32 ngb_keep = 0;
    char err[256];
    int ret = 0;
    memset(res, 0, sizeof *res);
    memset(&cov, 0, sizeof cov);
    memset(&prog, 0, sizeof prog);
    if (!R->done) { say("record %lu: incomplete in the log\n", R->no); return -1; }
    if (!R->dp) {
        const struct dump *own = R->dump >= 0 && (u32)R->dump < S->ndump ? &S->dumps[R->dump] : NULL;
        say("\n== record %lu: no indices and vertices for it in the log%s (sums %08x ...)%s\n", R->no,
            n_data_logs ? " or the --data logs" : "", (unsigned)R->sum_ib,
            own && own->kept && !dump_data(own) ? "; the capture kept them for the log, which never got them "
                                                  "(no ContextDestroy?)" : "");
        return -1;
    }
    if (R->stale) {
        say("\n== record %lu: its indices or vertices changed after the last full dump, not analysed (CapSkip to dump "
            "it)\n", R->no);
        return -1;
    }
    D = R->dp;
    say("\n== record %lu (%s, ps 1.4 draw %lu, tick %lu)%s%s\n", R->no, R->full ? "full dump" : "frame", R->seen, R->tick,
           R->note[0] ? ": " : "", R->note);
    say("  draw: op %lu pt %lu nprims %lu ni %lu istride %lu lo %lu hi %lu nv %lu; target %lux%lu, viewport %lu,%lu "
           "%lux%lu z %g..%g; cull %lu, clip planes %lx\n", st->op, st->pt, st->nprims, st->ni, st->istride, st->lo,
           st->hi, st->nv, st->rt_w, st->rt_h, st->vx, st->vy, st->vw, st->vh, st->zmin, st->zmax,
           rs_get(st, RS_CULLMODE, 3), rs_get(st, RS_CLIPPLANEENABLE, 0));
    if (R->scanned > 0) say("  the card: %u uncovered run(s), %lu px\n", R->nholes, R->holes_px);
    else if (R->scanned < 0) say("  the card: picture not scanned\n");
    if (D->nodata || !D->vs || !nv || !st->rt_w || !st->rt_h || (st->istride && !D->ib)) {
        say("  nothing to analyse (vertex shader %s, %u vertices, data %s)\n", D->vs ? "dumped" : "missing", nv,
               D->nodata ? "not dumped" : "dumped");
        return -1;
    }
    if (D->ib_got < D->ib_len) say("  warning: %lu of %lu index bytes in the log\n", D->ib_got, D->ib_len);
    for (k = 0; k < NSTREAM; k++)
        if (D->present[k] && D->vb_got[k] < D->vb_len[k])
            say("  warning: stream %u: %lu of %lu bytes in the log\n", k, D->vb_got[k], D->vb_len[k]);
    /* the constants as the draw had them: the declaration's CONSTMEM went
     * into them at SETVERTEXSHADER (dp2.c vs_bind) and may have been set
     * over since, so it is not applied again here */
    memcpy(cm, st->c, sizeof cm);
    if (parse_decl(D->decl, D->ndecl, el, NULL)) { say("  declaration not understood\n"); return -1; }
    /* (b): the program nv50hal compiles (draw.c user_prog's options) */
    sh_parse_opts_init(&po);
    po.level = SH_LEVEL_SM1;
    po.vs_clip_mask = (u32)(rs_get(st, RS_CLIPPLANEENABLE, 0) & 0xFF);
    if (sh_compile_tokens_opts(D->vs, D->nvs, &po, &prog, &dg) != SH_OK) {
        say("  the vertex shader does not compile: %s\n", dg.msg);
        return -1;
    }
    say("  vertex shader: %u tokens; the card's program: %u instructions, %u gprs\n", D->nvs, prog.nv50.instructions,
           prog.nv50.gpr_count);
    clip_a = (double (*)[4])xrealloc(NULL, (size_t)nv * sizeof *clip_a);
    clip_d = (double (*)[4])xrealloc(NULL, (size_t)nv * sizeof *clip_d);
    clip_b = (double (*)[4])xrealloc(NULL, (size_t)nv * sizeof *clip_b);
    pin = (double (*)[4])xrealloc(NULL, (size_t)nv * sizeof *pin);
    {
        double maxrel[4] = { 0, 0, 0, 0 }, maxs = 0, maxsd = 0, sc = (double)(1 << (o->snap_bits ? o->snap_bits : 8));
        u32 worst = 0, worst_d = 0, nsnap = 0, pos_slot = ~0u, c, r, nscreen = 0, nfar = 0;
        static struct ref_io io;
        static struct nv50_sim_io sio;
        static float cons[256][4];
        memset(cons, 0, sizeof cons);
        memcpy(cons, cm, sizeof cm);
        for (k = 0; k < prog.nv50.noutput; k++)
            if (prog.nv50.out[k].sem == IR_SEM_POSITION) pos_slot = prog.nv50.out[k].ir_slot;
        for (v = 0; v < nv; v++) {
            float in[16][4];
            double xa, ya, xb, yb, xd, yd, z;
            for (r = 0; r < 16; r++) fetch(D, &el[r], v, in[r]);
            for (c = 0; c < 4; c++) pin[v][c] = in[0][c];
            for (r = 0; r < 16; r++) for (c = 0; c < 4; c++) io.v[r][c] = in[r][c];
            for (r = 0; r < MAXC; r++) for (c = 0; c < 4; c++) io.c[r][c] = cm[r][c];
            if (ref_run(D->vs, D->nvs, &io, 1, err, sizeof err)) { say("  reference: %s\n", err); ret = -1; goto out; }
            memcpy(clip_a[v], io.o[0], sizeof clip_a[v]);
            for (r = 0; r < MAXC; r++) for (c = 0; c < 4; c++) io.c[r][c] = cm[r][c];
            if (ref_run(D->vs, D->nvs, &io, 0, err, sizeof err)) { say("  reference: %s\n", err); ret = -1; goto out; }
            memcpy(clip_d[v], io.o[0], sizeof clip_d[v]);
            memset(&sio, 0, sizeof sio);
            for (k = 0; k < prog.nv50.ninput; k++) {
                const struct sh_nv50_varying *iv = &prog.nv50.in[k];
                if (iv->sem_index < 16) memcpy(sio.inputs[iv->ir_slot], in[iv->sem_index], sizeof sio.inputs[0]);
            }
            sio.consts = (const float (*)[4])cons;
            sio.nconst = 256;
            sio.zero_wins = 1;
            if (pos_slot == ~0u || nv50_sim_run_program(&prog, &sio, err, sizeof err)) {
                if (res->sim_fail++ < 3) say("  simulator, vertex %u: %s\n", v, pos_slot == ~0u ? "no position output" : err);
                memcpy(clip_b[v], clip_a[v], sizeof clip_b[v]);
            } else
                for (c = 0; c < 4; c++) clip_b[v][c] = sio.outputs[pos_slot][c];
            for (c = 0; c < 4; c++) {
                double d = fabs(clip_a[v][c] - clip_b[v][c]) / fmax(1.0, fabs(clip_a[v][c]));
                if (d > maxrel[c]) maxrel[c] = d;
            }
            if (clip_a[v][3] > 0 && clip_b[v][3] > 0 && clip_d[v][3] > 0) {
                project(st, clip_a[v], &xa, &ya, &z);
                project(st, clip_b[v], &xb, &yb, &z);
                project(st, clip_d[v], &xd, &yd, &z);
                /* on screen or near it: elsewhere (w near 0) a pixel means nothing */
                if (xb < (double)st->vx - 256 || xb > (double)(st->vx + st->vw) + 256 || yb < (double)st->vy - 256 ||
                    yb > (double)(st->vy + st->vh) + 256)
                    continue;
                nscreen++;
                if (hypot(xa - xb, ya - yb) > maxs) { maxs = hypot(xa - xb, ya - yb); worst = v; }
                if (hypot(xd - xb, yd - yb) > maxsd) { maxsd = hypot(xd - xb, yd - yb); worst_d = v; }
                if (llround(xa * sc) != llround(xb * sc) || llround(ya * sc) != llround(yb * sc)) nsnap++;
                if (hypot(xd - xb, yd - yb) > 0.25) nfar++;
            }
        }
        res->max_px = maxs;
        say("  positions, (a) the tokens in single vs (b) the card's program: largest relative clip difference x %.3g "
               "y %.3g z %.3g w %.3g; of the %u vertices within 256 px of the viewport, the largest distance %.7f px "
               "(vertex %u), %u on another 1/%.0f px grid point; (b) vs the tokens in double: %.7f px (vertex %u), %u "
               "vertices more than 1/4 px apart%s\n", maxrel[0], maxrel[1], maxrel[2], maxrel[3], nscreen, maxs, worst,
               nsnap, sc, maxsd, worst_d, nfar, res->sim_fail ? "; THE SIMULATOR FAILED on some vertices" : "");
        if (maxsd > 0.25) {             /* where single and double precision part: the noise's lattice choices */
            double xb, yb, xd, yd, z;
            project(st, clip_b[worst_d], &xb, &yb, &z);
            project(st, clip_d[worst_d], &xd, &yd, &z);
            say("    vertex %u: input (%.7g %.7g %.7g), (b) at (%.4f, %.4f) w %.6g, double at (%.4f, %.4f) w %.6g\n", worst_d,
                   pin[worst_d][0], pin[worst_d][1], pin[worst_d][2], xb, yb, clip_b[worst_d][3], xd, yd, clip_d[worst_d][3]);
        }
    }
    /* the indices, and the words the HAL pushes for them (draw.c draw_elements) */
    if (st->istride == 2 || st->istride == 4) {
        u32 *words, nw = 0, i, sub = (u32)st->lo, odd = 0;
        idx = (u32 *)xrealloc(NULL, (ni ? ni : 1) * sizeof(u32));
        for (i = 0; i < ni; i++) {
            u32 x;
            if (st->istride == 2) { u16 h; memcpy(&h, D->ib + 2 * i, 2); x = h; }
            else memcpy(&x, D->ib + 4 * i, 4);
            if (x < st->lo || x > st->hi) bad_idx++;
            idx[i] = x - sub;
        }
        words = (u32 *)xrealloc(NULL, (ni + 2) * sizeof(u32));
        if (st->istride == 2) {
            const u16 *x16 = (const u16 *)D->ib;
            i = 0;
            if (ni & 1) { words[nw++] = (u32)x16[0] - sub; i = 1; odd = 1; }   /* VB_ELEMENT_U32 */
            while (i < ni) {                                                    /* VB_ELEMENT_U16 packets */
                u32 kk = (ni - i) / 2 < 2047 ? (ni - i) / 2 : 2047;
                idx_pack16(words + nw, x16 + i, kk, sub);
                nw += kk;
                i += 2 * kk;
            }
            for (i = 0; i < ni; i++) {
                u32 got, j = i - odd;
                got = odd && i == 0 ? words[0] : (j & 1) ? words[odd + j / 2] >> 16 : words[odd + j / 2] & 0xFFFF;
                if (got != idx[i]) res->index_mismatch++;
            }
        } else {
            idx_pack32(words, (const u32 *)D->ib, ni, sub);
            for (i = 0; i < ni; i++) if (words[i] != idx[i]) res->index_mismatch++;
        }
        say("  indices: %u (%lu..%lu), %u outside the scanned range; the words the HAL pushes decode to %s\n", ni,
               st->lo, st->hi, bad_idx, res->index_mismatch ? "OTHER indices" : "the same indices");
        free(words);
    }
    /* triangles in D3D's order */
    {
        u32 i, np = (u32)st->nprims;
        tr = (struct tri *)xrealloc(NULL, (np ? np : 1) * sizeof *tr);
        for (i = 0; i < np; i++) {
            u32 a, b, c, q;
            if (st->pt == 4) { a = 3 * i; b = 3 * i + 1; c = 3 * i + 2; }
            else if (st->pt == 5) { a = (i & 1) ? i + 1 : i; b = (i & 1) ? i : i + 1; c = i + 2; }
            else if (st->pt == 6) { a = i + 1; b = i + 2; c = 0; }
            else { say("  primitive type %lu not analysed\n", st->pt); ret = -1; goto out; }
            if (idx && (a >= ni || b >= ni || c >= ni)) break;
            tr[nt].v[0] = idx ? idx[a] : a;
            tr[nt].v[1] = idx ? idx[b] : b;
            tr[nt].v[2] = idx ? idx[c] : c;
            if (st->pt == 6) { q = tr[nt].v[2]; tr[nt].v[2] = tr[nt].v[1]; tr[nt].v[1] = tr[nt].v[0]; tr[nt].v[0] = q; }
            if (tr[nt].v[0] >= nv || tr[nt].v[1] >= nv || tr[nt].v[2] >= nv) { bad_idx++; continue; }
            nt++;
        }
    }
    if (*topo_for != D) {               /* the mesh, once per dump */
        if (*topo_for) topo_free(T);
        topo_build(T, tr, nt, (const double (*)[4])pin, nv);
        *topo_for = D;
        say("  mesh: %u triangles over %u vertices (%u share a position with another index, %u groups); %u edges, "
               "%u used by one triangle, %u by more than two; %u T-junction(s)\n", nt, nv, T->dup_vertices,
               T->dup_groups, T->ne, T->boundary, T->nonmanifold, T->ntj);
        for (k = 0; k < T->ntj && k < o->max_report; k++) {
            const struct edge *e = &T->e[T->tj_e[k]];
            say("    T-junction: vertex %u (%.5f %.5f %.5f) on edge %u-%u of triangle %u\n", T->tj_v[k],
                   pin[T->tj_v[k]][0], pin[T->tj_v[k]][1], pin[T->tj_v[k]][2], e->a, e->b, e->t[0]);
        }
    }
    /* coverage of (a) and (b) */
    cov.w = (u32)st->rt_w;
    cov.h = (u32)st->rt_h;
    cov.n = (u8 *)xrealloc(NULL, (size_t)cov.w * cov.h);
    cov.first = (u32 *)xrealloc(NULL, (size_t)cov.w * cov.h * sizeof(u32));
    {
        struct run4 *ga = NULL, *gb = NULL;
        u32 nga = 0, ngb = 0, nclip, nbig, nculled, i, over = 0, shown = 0;
        u8 *cov_a = (u8 *)xrealloc(NULL, (size_t)cov.w * cov.h);
        raster_all(&cov, st, o, tr, nt, (const double (*)[4])clip_a, &nclip, &nbig, &nculled);
        find_uncovered(&cov, st, &ga, &nga);
        memcpy(cov_a, cov.n, (size_t)cov.w * cov.h);
        raster_all(&cov, st, o, tr, nt, (const double (*)[4])clip_b, &nclip, &nbig, &nculled);
        find_uncovered(&cov, st, &gb, &ngb);
        for (i = 0; i < cov.w * cov.h; i++) if (cov.n[i] > 1) over++;
        for (i = 0; i < nga; i++) if (ga[i].h <= GAP_H) { res->gaps_a++; res->px_a += ga[i].len; }
        for (i = 0; i < ngb; i++) {
            if (gb[i].h <= GAP_H) { res->gaps_b++; res->px_b += gb[i].len; }
            else res->tall_px_b += gb[i].len;
        }
        char snap[32];
        if (o->snap_bits) snprintf(snap, sizeof snap, "snapped to 1/%d px", 1 << o->snap_bits);
        else snprintf(snap, sizeof snap, "not snapped");
        say("  model (%s, %s rule%s): %u triangles culled, %u through the near plane, %u reach past "
               "2^20 px; gaps up to %u px tall: (a) %u run(s) %u px, (b) %u run(s) %u px; (b) also %u px in taller "
               "uncovered spans inside the mesh, %u px covered twice or more\n", snap,
               o->rule_bl ? "bottom-left" : "top-left", o->nofar ? ", depth kept" : "",
               nculled, nclip, nbig, GAP_H, res->gaps_a, res->px_a, res->gaps_b, res->px_b, res->tall_px_b, over);
        for (i = 0; i < ngb && shown < o->max_report; i++) {
            if (gb[i].h > GAP_H) continue;
            shown++;
            say("  model gap (b) %u:%u+%u, %u px tall%s\n", gb[i].y, gb[i].x, gb[i].len, gb[i].h,
                   cov_a[gb[i].y * cov.w + gb[i].x] ? ", (a) covers it" : ", in (a) too");
            probe(st, &cov, tr, nt, (const double (*)[4])clip_b, T, gb[i].x + gb[i].len / 2, gb[i].y);
        }
        res->card_runs = R->nholes;
        for (i = 0; i < R->nholes; i++) {
            const struct run *h = &R->holes[i];
            u32 x, unc = 0;
            for (x = h->x; x < h->x + h->len && x < cov.w; x++)
                if (h->y < cov.h && !cov.n[h->y * cov.w + x]) unc++;
            if (unc) res->card_seen_b++;
            if (i < o->max_report) {
                say("  the card's gap %u:%u+%u: uncovered in the model (b) at %u of its %u pixels\n", h->y, h->x, h->len,
                       unc, h->len);
                if (h->y < cov.h && h->x + h->len / 2 < cov.w)
                    probe(st, &cov, tr, nt, (const double (*)[4])clip_b, T, h->x + h->len / 2, h->y);
            }
        }
        if (R->nholes)
            say("  the card's %u gap run(s): %u uncovered in the model (b) too, %u covered there\n", R->nholes,
                   res->card_seen_b, R->nholes - res->card_seen_b);
        if (o->ppm && (R->nholes || res->gaps_b)) write_ppm(o->ppm, &cov, R, gb, ngb);
        free(ga);
        gb_keep = gb;
        ngb_keep = ngb;
        free(cov_a);
    }
    if (R->nlat) frame_model(S, R, o, tr, nt, (const double (*)[4])clip_b, gb_keep, ngb_keep, res);
out:
    free(gb_keep);
    free(cov.n);
    free(cov.first);
    free(clip_a);
    free(clip_d);
    free(clip_b);
    free(pin);
    free(idx);
    free(tr);
    sh_program_free(&prog);
    return ret;
}

/* ------------------------------------------------------------ self-test */

static u32 st_rng = 12345;
static float st_rand(void)              /* [-0.5, 0.5) */
{
    st_rng = st_rng * 1664525u + 1013904223u;
    return (float)(st_rng >> 8) / 16777216.0f - 0.5f;
}

/* Synthetic captures in capture.c's line formats (capfmt.h): a jittered
 * grid of quads in the plane y = -1 under m4x4 oPos, v0, c0 (clip = (x,
 * y + 0.25, z / 2, z)), every triangle clockwise on screen, the same grid
 * in every session. Four sessions:
 *   ST_WHOLE  the grid whole, one full record with its data;
 *   ST_OLD    one triangle left out, and the picture after it as the logs
 *             before 2026-11-09 evening have it (every clear logged, the
 *             data inside the full record, blocks numbered and logged as
 *             seen): a full-screen quad at depth 0.999 that must fill the
 *             missing triangle's pixels, one at 1 + 2^-23 that must not,
 *             and a quad behind the grid through the vertex shader that
 *             must;
 *   ST_LATE   the same as today's capture writes it: the full record
 *             without its data ("kept"), a frame record by its sums, the
 *             later draws naming their blocks, and the data of both at the
 *             end ("cap flush", ContextDestroy). The quad at 0.999 and the
 *             one through the vertex shader are blended (DESTCOLOR, ZERO,
 *             3DMark2001's fade): they pass but must not cover the gap;
 *   ST_ELSE   a frame record and its later draws with no data in the
 *             session at all: found in ST_LATE's by the sums (as with
 *             --data).
 * The card's gap is put at the missing triangle's centre. */
enum { ST_WHOLE, ST_OLD, ST_LATE, ST_ELSE };

static void st_quad(float (*q)[5], float z, int vsquad)
{
    u32 i;
    for (i = 0; i < 4; i++) {
        if (vsquad) {                   /* in the plane z = 7 behind the grid, through the shader */
            q[i][0] = (i & 1) ? 50.0f : -50.0f;
            q[i][1] = (i & 2) ? -50.0f : 50.0f;
            q[i][2] = 7.0f;
            q[i][3] = q[i][4] = 0.0f;
        } else {                        /* XYZRHW, full screen */
            q[i][0] = (i & 1) ? 1024.0f : 0.0f;
            q[i][1] = (i & 2) ? 768.0f : 0.0f;
            q[i][2] = z;
            q[i][3] = 1.0f;
            q[i][4] = f_of(0xff808080u);
        }
    }
}

/* the self-test's later draws k = 1, 2, 3: their quads and block names */
static void st_lquad(float (*q)[5], unsigned long k)
{
    st_quad(q, k == 1 ? 0.999f : k == 2 ? f_of(0x3f800001u) : 0.0f, k == 3);
}

static void st_blkname(char *name, size_t n, int kind, unsigned long k)
{
    float q[4][5];
    st_lquad(q, k);
    if (kind == ST_OLD) snprintf(name, n, "%lu", k - 1);
    else snprintf(name, n, "%08x.%08x", 0u, (unsigned)fnv32(2166136261u ^ 0u, (const u8 *)q, sizeof q));
}

/* raw bytes as capture.c's log_bytes writes them */
static void st_bytes(FILE *f, const char *tag, const u8 *p, unsigned long n)
{
    char line[2 * 240 + 1], *o;
    unsigned long i, j, m;
    for (i = 0; i < n; i += 240) {
        m = n - i < 240 ? n - i : 240;
        for (o = line, j = 0; j < m; j++) o += sprintf(o, "%02x", p[i + j]);
        fprintf(f, "nv50hal: " CAPF_BYTES "\n", tag, i, line);
    }
}

/* later draw k's block: its data lines */
static void st_block(FILE *f, int kind, unsigned long k)
{
    float q[4][5];
    char name[40], tag[64];
    st_lquad(q, k);
    st_blkname(name, sizeof name, kind, k);
    fprintf(f, "nv50hal: cap blkib %s bytes 0 istride 0\n", name);
    fprintf(f, "nv50hal: cap blkvb %s stream 0 stride 20 bytes %u\n", name, (unsigned)sizeof q);
    snprintf(tag, sizeof tag, "blkvbx %s 0", name);
    st_bytes(f, tag, (const u8 *)q, sizeof q);
}

/* later draw k of record rec: through vertex shader serial 7 (k 3; its
 * tokens with the session's first record) or fixed function FVF 0x44;
 * depth test LESSEQUAL, no culling; ST_LATE / ST_ELSE: 1 and 3 blended */
static void st_later(FILE *f, int kind, unsigned long rec, unsigned long k, const u32 *vs, u32 nvs)
{
    char line[1024], *o, name[40];
    u32 i;
    int vsquad = k == 3, blend = (kind == ST_LATE || kind == ST_ELSE) && k != 2;
    st_blkname(name, sizeof name, kind, k);
    if (vsquad && rec == 1) {
        fprintf(f, "nv50hal: " CAPF_VSH "\n", 7ul, 4ul, (unsigned long)nvs);
        fprintf(f, "nv50hal: " CAPF_TOKENS "\n", "vshd 7", 0ul, "20000000 40020000 40010001 ffffffff ");
        for (o = line, i = 0; i < nvs; i++) o += sprintf(o, "%08x ", (unsigned)vs[i]);
        fprintf(f, "nv50hal: " CAPF_TOKENS "\n", "vshc 7", 0ul, line);
    }
    if (kind == ST_OLD) st_block(f, kind, k);  /* the older logs: the data as seen */
    fprintf(f, "nv50hal: cap later %lu %lu vs %lu fvf %lx ps 0 blk %s\n", rec, k, vsquad ? 7ul : 0ul,
            vsquad ? 0ul : 0x44ul, name);
    fprintf(f, "nv50hal: " CAPF_LDRAW "\n", rec, k, 52ul, 5ul, 2ul, 0ul, 0ul, 0ul, 0ul, 4ul, "00000005 00000000 00000002 ");
    snprintf(line, sizeof line, " 22=1 7=1 23=4 14=%d 152=0%s", vsquad, blend ? " 27=1 19=9 20=1" : "");
    fprintf(f, "nv50hal: " CAPF_RS "\n", rec, line);
    fprintf(f, "nv50hal: " CAPF_LEND "\n", rec, k);
}

static void st_session(FILE *f, const u32 *vs, u32 nvs, int kind)
{
    enum { GX = 48, GZ = 24 };
    unsigned long nv = (GX + 1) * (GZ + 1), nprims = 0, i, j, k, gx = 0, gy = 0, r, nr = kind == ST_LATE ? 2 : 1;
    long skip = kind == ST_WHOLE ? -1 : 600;
    static float vb[(GX + 1) * (GZ + 1)][5];
    static u16 ib[6 * GX * GZ];
    static const float c[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0.25f }, { 0, 0, 0.5f, 0 }, { 0, 0, 1, 0 } };
    char line[4096], *o;
    u32 sib, svb;
    st_rng = 12345;
    for (j = 0; j <= GZ; j++)
        for (i = 0; i <= GX; i++) {
            float *v = vb[j * (GX + 1) + i];
            float jit = i > 0 && i < GX && j > 0 && j < GZ ? 1.0f : 0.0f;
            v[0] = -3.0f + 6.0f * ((float)i + 0.4f * jit * st_rand()) / GX;
            v[1] = -1.0f;
            v[2] = 2.0f + 4.0f * ((float)j + 0.4f * jit * st_rand()) / GZ;
            v[3] = (float)i;
            v[4] = (float)j;
        }
    for (k = 0, j = 0; j < GZ; j++)
        for (i = 0; i < GX; i++) {
            u16 a = (u16)(j * (GX + 1) + i), b = (u16)(a + 1), cc = (u16)(a + GX + 1), d = (u16)(cc + 1);
            if ((long)nprims != skip) { ib[k++] = a; ib[k++] = cc; ib[k++] = b; }
            else {                      /* the missing triangle's centre on screen (clip = (x, y + 0.25, z / 2, z)) */
                double sx = 0, sy = 0;
                const u16 t3[3] = { a, cc, b };
                u32 q;
                for (q = 0; q < 3; q++) {
                    sx += 512.0 + 512.0 * vb[t3[q]][0] / vb[t3[q]][2];
                    sy += 384.0 * (1.0 + 0.75 / vb[t3[q]][2]);
                }
                gx = (unsigned long)floor(sx / 3 + 0.5);
                gy = (unsigned long)floor(sy / 3 + 0.5);
            }
            nprims++;
            if ((long)nprims != skip) { ib[k++] = b; ib[k++] = cc; ib[k++] = d; }
            nprims++;
        }
    nprims = k / 3;
    sib = fnv32(2166136261u, (const u8 *)ib, 6 * nprims);
    svb = fnv32(2166136261u, (const u8 *)vb, nv * 20);
    if (kind >= ST_LATE) fprintf(f, "nv50hal: cap: capture on, CapSkip 0, CapDataMs 0\n");
    else fprintf(f, "nv50hal: cap: capture on, CapSkip 0\n");
    if (kind == ST_OLD)                 /* the older logs: every clear, numbered by the record before it */
        fprintf(f, "nv50hal: " CAPF_CLEAR "\n", 0ul, 1024ul, 768ul, 7ul, 0x00ff00fful, (unsigned long)b_of(1.0f), 0x0aul);
    for (r = 1; r <= nr; r++) {
        int full = kind != ST_ELSE && r == 1;
        if (kind >= ST_LATE)            /* today's: the target's clears since the record before, with its number */
            fprintf(f, "nv50hal: " CAPF_CLEAR "\n", r, 1024ul, 768ul, 3ul, 0x00ff00fful, (unsigned long)b_of(1.0f), 0x19ul);
        if (full)
            fprintf(f, "nv50hal: " CAPF_BEGIN "\n", r, r, 1000ul * r, 0x100000ul, 0ul, 1ul);
        else {
            snprintf(line, sizeof line, "%08x ", (unsigned)svb);
            fprintf(f, "nv50hal: " CAPF_FRAMESUM "\n", r, r, 1000ul * r, (unsigned long)sib, line);
        }
        fprintf(f, "nv50hal: " CAPF_DRAW "\n", r, 3ul, 4ul, nprims, 3 * nprims, 2ul, 0ul, nv - 1, nv,
                "00000004 00000000 00000000 00000000 00000000 00000000 ");
        fprintf(f, "nv50hal: " CAPF_RS "\n", r, " 22=3 7=1 23=4 152=0");   /* the later draws changed them */
        if (r == 1) {                   /* what differs from the log so far: everything, the first time */
            fprintf(f, "nv50hal: " CAPF_VIEW "\n", r, 1024ul, 768ul, 0ul, 0ul, 1024ul, 768ul, (unsigned long)b_of(0.0f),
                    (unsigned long)b_of(1.0f));
            for (k = 0; k < 4; k++)
                fprintf(f, "nv50hal: " CAPF_CONST "\n", k, (unsigned long)b_of(c[k][0]), (unsigned long)b_of(c[k][1]),
                        (unsigned long)b_of(c[k][2]), (unsigned long)b_of(c[k][3]));
        }
        if (full) {
            fprintf(f, "nv50hal: " CAPF_STRM "\n", 0ul, 20ul, nv * 20, 0xFFFFFFFFul, 59ul, "");
            fprintf(f, "nv50hal: cap decl 4\n");
            fprintf(f, "nv50hal: " CAPF_TOKENS "\n", "declt", 0ul, "20000000 40020000 40010001 ffffffff ");
            fprintf(f, "nv50hal: cap vs %u\n", (unsigned)nvs);
            for (o = line, k = 0; k < nvs; k++) o += sprintf(o, "%08x ", (unsigned)vs[k]);
            fprintf(f, "nv50hal: " CAPF_TOKENS "\n", "vst", 0ul, line);
            if (kind == ST_LATE)        /* kept for the log, logged at the end */
                fprintf(f, "nv50hal: " CAPF_KEPT "\n", 6 * nprims + nv * 20);
            else {
                fprintf(f, "nv50hal: cap ib %lu bytes\n", 6 * nprims);
                st_bytes(f, "ibx", (const u8 *)ib, 6 * nprims);
                fprintf(f, "nv50hal: cap vb 0 %lu bytes\n", nv * 20);
                st_bytes(f, "vbx 0", (const u8 *)vb, nv * 20);
            }
            fprintf(f, "nv50hal: cap sum ib %08x vb %08x \n", (unsigned)sib, (unsigned)svb);
            fprintf(f, "nv50hal: " CAPF_END "\n", r);
        } else
            fprintf(f, "nv50hal: " CAPF_FEND "\n", r);
        if (kind != ST_WHOLE)
            for (k = 1; k <= 3; k++) st_later(f, kind, r, k, vs, nvs);
        if (kind == ST_WHOLE) {
            fprintf(f, "nv50hal: " CAPF_HR "\n", r, " 5:5+1 6:7+2");
            fprintf(f, "nv50hal: " CAPF_HOLES "\n", r, 0xff00fful, 2ul, 3ul, "");
        } else if (r == 1) {
            snprintf(line, sizeof line, " %lu:%lu+1", gy, gx);
            fprintf(f, "nv50hal: " CAPF_HR "\n", r, line);
            fprintf(f, "nv50hal: " CAPF_HOLES "\n", r, 0xff00fful, 1ul, 1ul, kind >= ST_LATE ? ", 1 px scaled" : "");
        } else
            fprintf(f, "nv50hal: " CAPF_HOLES "\n", r, 0xff00fful, 0ul, 0ul, ", 0 px scaled");
    }
    if (kind == ST_LATE) {              /* ContextDestroy: what was kept */
        fprintf(f, "nv50hal: " CAPF_FLUSH "\n", 4ul, 6 * nprims + nv * 20 + 3 * 80ul);
        fprintf(f, "nv50hal: " CAPF_DATA "\n", 1ul);
        fprintf(f, "nv50hal: cap ib %lu bytes\n", 6 * nprims);
        st_bytes(f, "ibx", (const u8 *)ib, 6 * nprims);
        fprintf(f, "nv50hal: cap vb 0 %lu bytes\n", nv * 20);
        st_bytes(f, "vbx 0", (const u8 *)vb, nv * 20);
        fprintf(f, "nv50hal: " CAPF_DEND "\n", 1ul);
        for (k = 1; k <= 3; k++) st_block(f, kind, k);
        fprintf(f, "nv50hal: " CAPF_FLEND "\n", 12ul);
    }
}

/* The jittered grid whole must rasterise without a single uncovered pixel
 * (the model is watertight, ties included), the reference and the
 * simulator must agree, the pushed index words must decode to the
 * indices, the card's runs must parse; with one triangle left out the
 * model must show its pixels uncovered, and the picture after the water
 * must fill them with opaque draws only, in the older logs and in today's,
 * whose records find their data at the end of the log, or in another
 * session, by the sums. */
static int selftest(void)
{
    static const char vsasm[] = "vs_1_1\nm4x4 oPos, v0, c0\nmov oT0, v1\n";
    const char *path = "/tmp/gapcheck-selftest.log";
    u32 vs[64], nvs, s;
    char err[256];
    FILE *f;
    struct opts op;
    int fails = 0;
    if (d3dasm(vsasm, vs, 64, &nvs, err, sizeof err)) { printf("selftest: assembler: %s\n", err); return 1; }
    f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    for (s = ST_WHOLE; s <= ST_ELSE; s++) st_session(f, vs, nvs, (int)s);
    fclose(f);
    if (read_log(path) || nsess != 4) { printf("selftest: the capture does not parse (%u sessions)\n", nsess); return 1; }
    resolve_all();
    if (!getenv("GAPCHECK_KEEP")) remove(path);    /* GAPCHECK_KEEP=1: keep the synthetic capture */
    memset(&op, 0, sizeof op);
    op.snap_bits = 8;
    op.cull = -1;
    op.max_report = 2;
    quiet = 1;
    for (s = ST_WHOLE; s <= ST_ELSE; s++) {
        struct session *S = &sess[s];
        const struct record *R = S->nrec ? &S->rec[0] : NULL;
        /* ST_ELSE: any session's dump of the same data (ST_OLD's and ST_LATE's are) */
        const struct dump *want = s == ST_ELSE ? (R && R->dp && dump_has(R->dp, R) ? R->dp : NULL) :
                                  S->ndump ? &S->dumps[0] : NULL;
        struct result res;
        struct topo T;
        const struct dump *topo_for = NULL;
        u32 l, nb = 0, want_cov = s == ST_OLD ? 1u : 0u;
        int r;
        if (R) for (l = 0; l < R->nlat; l++) nb += R->lat[l].bp != NULL;
        if (!R || S->nrec != (s == ST_LATE ? 2u : 1u) || !R->done || R->nholes != (s ? 1u : 2u) || R->scanned != 1 ||
            R->nlat != (s ? 3u : 0u) || nb != R->nlat || R->has_clear != (s != ST_WHOLE) || !want || R->dp != want ||
            (s == ST_LATE && S->rec[1].dp != want)) {
            printf("selftest: session %u: records (%u, holes %u, later %u with data %u, clear %d, data %s)\n", s + 1,
                   S->nrec, R ? R->nholes : 0, R ? R->nlat : 0, nb, R ? R->has_clear : 0,
                   !R || !R->dp ? "none" : R->dp == want ? "found" : "the wrong one");
            fails++;
            continue;
        }
        memset(&T, 0, sizeof T);
        memset(&res, 0, sizeof res);
        r = analyse(S, R, &op, &T, &topo_for, &res);
        if (r) { printf("selftest: session %u: analysis failed\n", s + 1); fails++; }
        if (res.sim_fail || res.max_px > 1e-3) { printf("selftest: session %u: (a) and (b) differ by %g px\n", s + 1, res.max_px); fails++; }
        if (res.index_mismatch) { printf("selftest: session %u: index words\n", s + 1); fails++; }
        if (s == ST_WHOLE && (res.gaps_b || res.tall_px_b || res.gaps_a)) {
            printf("selftest: the whole grid has uncovered pixels in the model\n");
            fails++;
        }
        if (s != ST_WHOLE && !(res.gaps_b + res.tall_px_b)) {
            printf("selftest: session %u: the missing triangle is covered\n", s + 1);
            fails++;
        }
        if (s != ST_WHOLE && (res.gap_px != 1 || res.lat_draws != 3 || res.lat_covered != want_cov || res.ev[EV_PASS] != 2 ||
                              res.ev[EV_ZRANGE] != 1 || res.card_seen_b != 1)) {
            printf("selftest: session %u: the picture after the water: %u gap px, %u later draws, %u covered (want %u), "
                   "events %u %u %u %u, card gaps seen %u\n", s + 1, res.gap_px, res.lat_draws, res.lat_covered, want_cov,
                   res.ev[0], res.ev[1], res.ev[2], res.ev[3], res.card_seen_b);
            fails++;
        }
        if (s != ST_WHOLE && topo_for && T.boundary != 2 * (48 + 24) + 3) {
            printf("selftest: session %u: one-triangle edges %u, expected %u\n", s + 1, T.boundary, 2 * (48 + 24) + 3);
            fails++;
        }
        if (topo_for) topo_free(&T);
    }
    if (fails) { printf("selftest: %d failure(s)\n", fails); return 1; }
    printf("ok\n");
    return 0;
}

/* --------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    struct opts op;
    const char *log = NULL, *data[8];
    long want_sess = -1, want_rec = -1;
    int all = 0, holes_only = 0, a, nbad = 0, ndata = 0;
    const struct dump *topo_for = NULL;
    struct topo T;
    struct session *S;
    struct result res;
    u32 k, nrec = 0, nmod = 0, ncard = 0, nseen = 0, ngpx = 0, ncov = 0, nlatrec = 0, first, last, nmain, nmg = 0, nmgcov = 0;
    memset(&op, 0, sizeof op);
    memset(&T, 0, sizeof T);
    op.snap_bits = 8;
    op.cull = -1;
    op.max_report = 12;
    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--selftest")) return selftest();
        else if (!strcmp(argv[a], "--session") && a + 1 < argc) want_sess = atol(argv[++a]);
        else if (!strcmp(argv[a], "--rec") && a + 1 < argc) want_rec = atol(argv[++a]);
        else if (!strcmp(argv[a], "--all")) all = 1;
        else if (!strcmp(argv[a], "--holes")) holes_only = 1;
        else if (!strcmp(argv[a], "--snap") && a + 1 < argc) op.snap_bits = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--rule") && a + 1 < argc) op.rule_bl = !strcmp(argv[++a], "bl");
        else if (!strcmp(argv[a], "--nofar")) op.nofar = 1;
        else if (!strcmp(argv[a], "--cull") && a + 1 < argc) {
            a++;
            op.cull = !strcmp(argv[a], "none") ? 1 : !strcmp(argv[a], "cw") ? 2 : !strcmp(argv[a], "ccw") ? 3 : -1;
        }
        else if (!strcmp(argv[a], "--ppm") && a + 1 < argc) op.ppm = argv[++a];
        else if (!strcmp(argv[a], "--max") && a + 1 < argc) op.max_report = (u32)atol(argv[++a]);
        else if (!strcmp(argv[a], "--data") && a + 1 < argc && ndata < 8) data[ndata++] = argv[++a];
        else if (argv[a][0] != '-' && !log) log = argv[a];
        else {
            fprintf(stderr, "usage: gapcheck LOG [--data OTHERLOG].. [--session N] [--rec N | --all | --holes] [--snap BITS] "
                            "[--rule tl|bl] [--nofar] [--cull none|cw|ccw] [--ppm FILE] [--max N]\n"
                            "       gapcheck --selftest\n");
            return 2;
        }
    }
    if (op.snap_bits < 0 || op.snap_bits > 12) op.snap_bits = 8;
    if (!log) { fprintf(stderr, "gapcheck: no log given\n"); return 2; }
    /* other captures first: only their indices and vertices are used, found
     * by their sums (the same static meshes in another run) */
    for (a = 0; a < ndata; a++)
        if (read_log(data[a])) return 2;
    n_data_logs = ndata;
    first = nsess;
    if (read_log(log)) return 2;
    resolve_all();
    nmain = nsess - first;
    if (!nmain) { printf("no capture in %s (PsDebug 0x100000 set before the application started?)\n", log); return 1; }
    printf("%u capture session(s) in %s%s\n", nmain, log, ndata ? " (and data from the --data logs)" : "");
    last = first;
    for (k = first; k < nsess; k++) {
        u32 r, withholes = 0, nodata = 0;
        unsigned long px = 0;
        for (r = 0; r < sess[k].nrec; r++) {
            if (sess[k].rec[r].nholes) { withholes++; px += sess[k].rec[r].holes_px; }
            if (!sess[k].rec[r].dp) nodata++;
        }
        if (sess[k].nrec) last = k;     /* by default the last session with records */
        printf("  session %u: %u record(s), %u full dump(s), %u picture(s) with uncovered pixels (%lu px)%s", k - first + 1,
               sess[k].nrec, sess[k].ndump, withholes, px, nodata ? "," : "\n");
        if (nodata) printf(" %u record(s) without data\n", nodata);
    }
    S = &sess[want_sess > 0 && (u32)want_sess <= nmain ? first + (u32)want_sess - 1 : last];
    for (k = 0; k < S->nrec; k++) {
        const struct record *R = &S->rec[k];
        int pick = want_rec >= 0 ? (long)R->no == want_rec : all ? 1 : holes_only ? R->nholes > 0 : (R->full || R->nholes > 0);
        if (!pick) continue;
        nrec++;
        if (analyse(S, R, &op, &T, &topo_for, &res)) { nbad++; continue; }
        if (res.gaps_b) nmod++;
        ncard += res.card_runs;
        nseen += res.card_seen_b;
        if (res.lat_draws) {
            nlatrec++;
            ngpx += res.gap_px;
            ncov += res.lat_covered;
            nmg += res.mgap_px;
            nmgcov += res.mgap_covered;
        }
    }
    printf("\nsummary: %u record(s) analysed (%d failed), %u with gaps in the model (b); the card's gap runs: %u, of which "
           "%u uncovered in the model (b) too\n", nrec, nbad, nmod, ncard, nseen);
    if (nlatrec)
        printf("  with their later draws (%u record(s)): D3D's picture in the model draws %u of the card's %u gap pixels, "
               "and %u of the %u other pixels of the water's own cracks (%u left to the clear colour)\n", nlatrec, ncov,
               ngpx, nmgcov, nmg, nmg - nmgcov);
    if (topo_for) topo_free(&T);
    return nbad ? 1 : 0;
}
